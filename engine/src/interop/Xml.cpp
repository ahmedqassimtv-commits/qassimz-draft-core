// Draft Core engine (EffectDraft Suite) - XML DOM implementation.
#include "qd/interop/Xml.h"

#include <cstring>
#include <fstream>
#include <iterator>

#include <zlib.h>

#include "qcore/base/input_limits.hpp"

namespace qd::xml {

const std::string* Element::attr(std::string_view key) const {
    for (const auto& [k, v] : attrs)
        if (k == key) return &v;
    return nullptr;
}
std::string Element::attrOr(std::string_view key, std::string def) const {
    const std::string* v = attr(key);
    return v ? *v : def;
}
const Element* Element::child(std::string_view n) const {
    for (const auto& c : children)
        if (c->name == n) return c.get();
    return nullptr;
}
std::vector<const Element*> Element::childrenNamed(std::string_view n) const {
    std::vector<const Element*> out;
    for (const auto& c : children)
        if (c->name == n) out.push_back(c.get());
    return out;
}
std::string Element::childText(std::string_view n, std::string def) const {
    const Element* c = child(n);
    return c ? trim(c->text) : def;
}
const Element* Element::path(std::string_view p) const {
    const Element* cur = this;
    while (cur && !p.empty()) {
        size_t slash = p.find('/');
        cur = cur->child(p.substr(0, slash));
        p = slash == std::string_view::npos ? std::string_view{} : p.substr(slash + 1);
    }
    return cur;
}
Element& Element::add(std::string childName) {
    auto e = std::make_unique<Element>();
    e->name = std::move(childName);
    e->parent = this;
    children.push_back(std::move(e));
    return *children.back();
}
Element& Element::set(std::string key, std::string value) {
    for (auto& [k, v] : attrs)
        if (k == key) { v = std::move(value); return *this; }
    attrs.emplace_back(std::move(key), std::move(value));
    return *this;
}
Element& Element::addText(std::string childName, std::string value) {
    Element& e = add(std::move(childName));
    e.text = std::move(value);
    return e;
}

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\n' || s[a] == '\r' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\n' || s[b - 1] == '\r' || s[b - 1] == '\t')) --b;
    return std::string(s.substr(a, b - a));
}

namespace {

void appendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
}

std::string decodeEntities(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out += s[i]; continue; }
        size_t semi = s.find(';', i);
        if (semi == std::string_view::npos || semi - i > 12) { out += '&'; continue; }
        std::string_view ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            uint32_t c = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                             ? uint32_t(std::strtoul(std::string(ent.substr(2)).c_str(), nullptr, 16))
                             : uint32_t(std::strtoul(std::string(ent.substr(1)).c_str(), nullptr, 10));
            appendUtf8(out, c);
        } else {
            out.append(s.substr(i, semi - i + 1));
            i = semi;
            continue;
        }
        i = semi;
    }
    return out;
}

bool isNameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == ':' ||
           static_cast<unsigned char>(c) >= 0x80;
}

} // namespace

Result<Document> parse(std::string_view s) {
    Document doc;
    Element* cur = nullptr;
    size_t i = 0;
    int depth = 0;          // open elements, which is what a nested document grows
    size_t elements = 0;
    if (s.size() >= 3 && uint8_t(s[0]) == 0xEF && uint8_t(s[1]) == 0xBB && uint8_t(s[2]) == 0xBF) i = 3;  // BOM
    auto err = [&](const std::string& m) { return makeError("XML: " + m + " at offset " + std::to_string(i)); };
    while (i < s.size()) {
        if (s[i] != '<') {
            size_t j = s.find('<', i);
            if (j == std::string_view::npos) j = s.size();
            if (cur) cur->text += decodeEntities(s.substr(i, j - i));
            i = j;
            continue;
        }
        if (s.compare(i, 4, "<!--") == 0) {
            size_t j = s.find("-->", i + 4);
            if (j == std::string_view::npos) return err("unterminated comment");
            i = j + 3;
        } else if (s.compare(i, 9, "<![CDATA[") == 0) {
            size_t j = s.find("]]>", i + 9);
            if (j == std::string_view::npos) return err("unterminated CDATA");
            if (cur) cur->text.append(s.substr(i + 9, j - i - 9));
            i = j + 3;
        } else if (s.compare(i, 2, "<?") == 0) {
            size_t j = s.find("?>", i + 2);
            if (j == std::string_view::npos) return err("unterminated processing instruction");
            i = j + 2;
        } else if (s.compare(i, 2, "<!") == 0) {  // DOCTYPE (with optional internal subset)
            int depth = 0;
            size_t j = i + 2;
            for (; j < s.size(); ++j) {
                if (s[j] == '[') ++depth;
                else if (s[j] == ']') --depth;
                else if (s[j] == '>' && depth <= 0) break;
            }
            i = j + 1;
        } else if (s.compare(i, 2, "</") == 0) {
            size_t j = s.find('>', i);
            if (j == std::string_view::npos) return err("unterminated end tag");
            std::string name = trim(s.substr(i + 2, j - i - 2));
            if (!cur || cur->name != name) return err("mismatched </" + name + ">");
            cur = cur->parent;
            --depth;
            i = j + 1;
        } else {
            size_t j = i + 1;
            while (j < s.size() && isNameChar(s[j])) ++j;
            auto el = std::make_unique<Element>();
            el->name = std::string(s.substr(i + 1, j - i - 1));
            if (el->name.empty()) return err("bad tag");
            if (++elements > qcore::base::kMaxXmlElements)
                return err("more than " + std::to_string(qcore::base::kMaxXmlElements) + " elements");
            bool selfClose = false;
            while (j < s.size()) {
                while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (j >= s.size()) return err("unterminated tag");
                if (s[j] == '>') { ++j; break; }
                if (s[j] == '/' && j + 1 < s.size() && s[j + 1] == '>') { selfClose = true; j += 2; break; }
                size_t k = j;
                while (k < s.size() && isNameChar(s[k])) ++k;
                std::string key(s.substr(j, k - j));
                if (key.empty()) return err("bad attribute");
                while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
                if (k >= s.size() || s[k] != '=') return err("attribute without value");
                ++k;
                while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
                if (k >= s.size() || (s[k] != '"' && s[k] != '\'')) return err("unquoted attribute");
                const char q = s[k];
                size_t e = s.find(q, k + 1);
                if (e == std::string_view::npos) return err("unterminated attribute");
                el->attrs.emplace_back(std::move(key), decodeEntities(s.substr(k + 1, e - k - 1)));
                j = e + 1;
            }
            Element* raw = el.get();
            if (cur) {
                el->parent = cur;
                cur->children.push_back(std::move(el));
            } else if (!doc.root) {
                doc.root = std::move(el);
            } else {
                return err("more than one root element");
            }
            if (!selfClose) {
                // A document nested past the limit overflows the stack in this parser, in the Document destructor
                // and in every recursive walk of the tree, so it is refused here rather than entered.
                if (++depth > qcore::base::kMaxXmlDepth)
                    return err("nested deeper than " + std::to_string(qcore::base::kMaxXmlDepth) + " elements");
                cur = raw;
            }
            i = j;
        }
    }
    if (!doc.root) return makeError("XML: no root element");
    if (cur) return makeError("XML: unclosed <" + cur->name + ">");
    return doc;
}

Result<Document> parseFile(const std::string& path) {
    std::string data;
    std::string readError;
    if (!qcore::base::read_file_whole(path, qcore::base::kMaxInterchangeBytes, data, readError))
        return makeError(readError);
    if (data.size() > 2 && uint8_t(data[0]) == 0x1F && uint8_t(data[1]) == 0x8B) {  // gzip
        z_stream zs{};
        if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) return makeError("gzip init failed");
        zs.next_in = reinterpret_cast<Bytef*>(data.data());
        zs.avail_in = uInt(data.size());
        std::string out;
        char buf[1 << 16];
        int r = Z_OK;
        while (r != Z_STREAM_END) {
            zs.next_out = reinterpret_cast<Bytef*>(buf);
            zs.avail_out = sizeof(buf);
            r = inflate(&zs, Z_NO_FLUSH);
            if (r != Z_OK && r != Z_STREAM_END) { inflateEnd(&zs); return makeError("gzip data is corrupt: " + path); }
            out.append(buf, sizeof(buf) - zs.avail_out);
            if (out.size() > qcore::base::kMaxInterchangeBytes) { inflateEnd(&zs); return makeError("file too large"); }
        }
        inflateEnd(&zs);
        data.swap(out);
    }
    return parse(data);
}

std::string escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

namespace {
void writeEl(const Element& e, std::string& out, int depth) {
    out.append(size_t(depth) * 2, ' ');
    out += '<' + e.name;
    for (const auto& [k, v] : e.attrs) out += ' ' + k + "=\"" + escape(v) + '"';
    if (e.children.empty() && e.text.empty()) { out += "/>\n"; return; }
    out += '>';
    if (e.children.empty()) {
        out += escape(e.text) + "</" + e.name + ">\n";
        return;
    }
    out += '\n';
    if (!e.text.empty()) { out.append(size_t(depth + 1) * 2, ' '); out += escape(e.text) + '\n'; }
    for (const auto& c : e.children) writeEl(*c, out, depth + 1);
    out.append(size_t(depth) * 2, ' ');
    out += "</" + e.name + ">\n";
}
} // namespace

std::string write(const Element& root, bool declaration) {
    std::string out = declaration ? "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" : "";
    writeEl(root, out, 0);
    return out;
}

} // namespace qd::xml

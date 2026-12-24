#include "qd/core/Json.h"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace qd {

namespace {
const std::string kEmptyString;
const Json::Array kEmptyArray;
const Json::Object kEmptyObject;
const Json kNull;

void escapeString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

struct Parser {
    std::string_view s;
    size_t i = 0;
    std::string err;
    int depth = 0;

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i; }
    bool fail(const char* msg) { if (err.empty()) err = std::string(msg) + " at offset " + std::to_string(i); return false; }

    bool parseHex4(uint32_t& out) {
        if (i + 4 > s.size()) return fail("bad \\u escape");
        out = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= c - '0';
            else if (c >= 'a' && c <= 'f') out |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') out |= c - 'A' + 10;
            else return fail("bad hex digit");
        }
        return true;
    }

    bool parseString(std::string& out) {
        if (s[i] != '"') return fail("expected string");
        ++i;
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i >= s.size()) break;
                char e = s[i++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                            i += 2;
                            uint32_t lo = 0;
                            if (!parseHex4(lo)) return false;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: return fail("bad escape");
                }
            } else {
                out += c;
            }
        }
        return fail("unterminated string");
    }

    bool parseValue(Json& out) {
        if (++depth > 256) return fail("nesting too deep");
        ws();
        if (i >= s.size()) return fail("unexpected end");
        char c = s[i];
        bool ok = true;
        if (c == '{') {
            ++i;
            Json::Object obj;
            ws();
            if (i < s.size() && s[i] == '}') { ++i; }
            else {
                for (;;) {
                    ws();
                    std::string key;
                    if (i >= s.size() || !parseString(key)) return fail("expected key");
                    ws();
                    if (i >= s.size() || s[i] != ':') return fail("expected ':'");
                    ++i;
                    Json v;
                    if (!parseValue(v)) return false;
                    obj[std::move(key)] = std::move(v);
                    ws();
                    if (i < s.size() && s[i] == ',') { ++i; continue; }
                    if (i < s.size() && s[i] == '}') { ++i; break; }
                    return fail("expected ',' or '}'");
                }
            }
            out = Json(std::move(obj));
        } else if (c == '[') {
            ++i;
            Json::Array arr;
            ws();
            if (i < s.size() && s[i] == ']') { ++i; }
            else {
                for (;;) {
                    Json v;
                    if (!parseValue(v)) return false;
                    arr.push_back(std::move(v));
                    ws();
                    if (i < s.size() && s[i] == ',') { ++i; continue; }
                    if (i < s.size() && s[i] == ']') { ++i; break; }
                    return fail("expected ',' or ']'");
                }
            }
            out = Json(std::move(arr));
        } else if (c == '"') {
            std::string str;
            ok = parseString(str);
            out = Json(std::move(str));
        } else if (s.substr(i, 4) == "true") { i += 4; out = Json(true); }
        else if (s.substr(i, 5) == "false") { i += 5; out = Json(false); }
        else if (s.substr(i, 4) == "null") { i += 4; out = Json(); }
        else {
            size_t start = i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-' || s[i] == '+' ||
                                    s[i] == '.' || s[i] == 'e' || s[i] == 'E')) ++i;
            if (start == i) return fail("unexpected character");
            std::string num(s.substr(start, i - start));
            char* end = nullptr;
            double d = std::strtod(num.c_str(), &end);
            if (end != num.c_str() + num.size()) return fail("bad number");
            out = Json(d);
        }
        --depth;
        return ok;
    }
};
} // namespace

uint64_t Json::asU64(uint64_t def) const {
    if (isString()) {
        uint64_t v = 0;
        const auto& str = std::get<std::string>(m_v);
        auto [p, ec] = std::from_chars(str.data(), str.data() + str.size(), v);
        return ec == std::errc() ? v : def;
    }
    if (isNumber()) return static_cast<uint64_t>(std::get<double>(m_v));
    return def;
}

const std::string& Json::asString() const& { return isString() ? std::get<std::string>(m_v) : kEmptyString; }
const Json::Array& Json::asArray() const& { return isArray() ? std::get<Array>(m_v) : kEmptyArray; }
const Json::Object& Json::asObject() const& { return isObject() ? std::get<Object>(m_v) : kEmptyObject; }
Json::Array& Json::asArray() & { if (!isArray()) m_v = Array{}; return std::get<Array>(m_v); }
Json::Object& Json::asObject() & { if (!isObject()) m_v = Object{}; return std::get<Object>(m_v); }

Json& Json::operator[](const std::string& key) { return asObject()[key]; }

const Json& Json::at(const std::string& key) const& {
    if (!isObject()) return kNull;
    const auto& o = std::get<Object>(m_v);
    auto it = o.find(key);
    return it == o.end() ? kNull : it->second;
}

bool Json::contains(const std::string& key) const {
    return isObject() && std::get<Object>(m_v).count(key) > 0;
}

void Json::push(Json v) { asArray().push_back(std::move(v)); }

size_t Json::size() const {
    if (isArray()) return std::get<Array>(m_v).size();
    if (isObject()) return std::get<Object>(m_v).size();
    return 0;
}

void Json::dumpTo(std::string& out, int indent, int depth) const {
    auto newline = [&](int d) {
        if (indent <= 0) return;
        out += '\n';
        out.append(static_cast<size_t>(d * indent), ' ');
    };
    if (isNull()) out += "null";
    else if (isBool()) out += std::get<bool>(m_v) ? "true" : "false";
    else if (isNumber()) {
        double d = std::get<double>(m_v);
        if (!std::isfinite(d)) { out += "null"; return; }
        char buf[64];
        if (d == std::floor(d) && std::fabs(d) < 1e15) std::snprintf(buf, sizeof(buf), "%.0f", d);
        else std::snprintf(buf, sizeof(buf), "%.17g", d);
        out += buf;
    } else if (isString()) escapeString(out, std::get<std::string>(m_v));
    else if (isArray()) {
        const auto& a = std::get<Array>(m_v);
        out += '[';
        for (size_t k = 0; k < a.size(); ++k) {
            if (k) out += ',';
            newline(depth + 1);
            a[k].dumpTo(out, indent, depth + 1);
        }
        if (!a.empty()) newline(depth);
        out += ']';
    } else {
        const auto& o = std::get<Object>(m_v);
        out += '{';
        size_t k = 0;
        for (const auto& [key, val] : o) {
            if (k++) out += ',';
            newline(depth + 1);
            escapeString(out, key);
            out += indent > 0 ? ": " : ":";
            val.dumpTo(out, indent, depth + 1);
        }
        if (!o.empty()) newline(depth);
        out += '}';
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dumpTo(out, indent, 0);
    return out;
}

Result<Json> Json::parse(std::string_view text) {
    Parser p{text, 0, {}, 0};
    Json v;
    if (!p.parseValue(v)) return makeError("JSON parse error: " + p.err);
    p.ws();
    if (p.i != text.size()) return makeError("JSON parse error: trailing characters");
    return v;
}

} // namespace qd

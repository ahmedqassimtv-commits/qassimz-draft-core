#include "qd/interop/PsdDescriptor.h"

#include <bit>
#include <cstdint>
#include <span>
#include <string>
#include <utility>

namespace qd::psd {
namespace {

class DescriptorReader {
public:
    DescriptorReader(std::span<const uint8_t> b, bool classes) : m_b(b), m_classes(classes) {}

    Json object(int depth) {
        Json out = Json::object();
        if (depth > 64) { m_ok = false; return out; }
        (void)text();  // the class's name
        std::string cls = key();  // and its id
        if (m_classes) out["_class"] = Json(std::move(cls));
        const uint32_t n = u32();
        for (uint32_t i = 0; i < n && m_ok; ++i) {
            const std::string k = key();
            out[k] = value(depth + 1);
        }
        return out;
    }
    bool ok() const { return m_ok; }

private:
    bool has(size_t n) {
        if (n > m_b.size() - m_at) m_ok = false;
        return m_ok;
    }
    uint32_t u32() {
        if (!has(4)) return 0;
        const uint32_t v = uint32_t{m_b[m_at]} << 24 | uint32_t{m_b[m_at + 1]} << 16 | uint32_t{m_b[m_at + 2]} << 8 | m_b[m_at + 3];
        m_at += 4;
        return v;
    }
    double f64() {
        const uint64_t hi = u32();
        return std::bit_cast<double>(hi << 32 | u32());
    }
    std::string raw(size_t n) {
        if (!has(n)) return {};
        std::string s(reinterpret_cast<const char*>(m_b.data() + m_at), n);
        m_at += n;
        return s;
    }
    std::string key() {  // a length and that many letters, or four letters when the length is 0
        const uint32_t n = u32();
        std::string k = raw(n ? n : 4);
        while (!k.empty() && k.back() == ' ') k.pop_back();
        return k;
    }
    std::string text() {
        const uint32_t n = u32();
        if (n > (m_b.size() - m_at) / 2) { m_ok = false; return {}; }
        std::string out;
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t c = uint32_t{m_b[m_at]} << 8 | m_b[m_at + 1];
            m_at += 2;
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) {
                const uint32_t lo = uint32_t{m_b[m_at]} << 8 | m_b[m_at + 1];
                if (lo >= 0xDC00 && lo < 0xE000) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    m_at += 2;
                    ++i;
                }
            }
            if (c == 0) continue;
            if (c < 0x80) out += static_cast<char>(c);
            else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
            else if (c < 0x10000) { out += static_cast<char>(0xE0 | c >> 12); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
            else { out += static_cast<char>(0xF0 | c >> 18); out += static_cast<char>(0x80 | (c >> 12 & 63)); out += static_cast<char>(0x80 | (c >> 6 & 63)); out += static_cast<char>(0x80 | (c & 63)); }
        }
        return out;
    }
    Json value(int depth) {
        const std::string type = raw(4);
        if (type == "Objc" || type == "GlbO") return object(depth);
        if (type == "VlLs") {
            Json list = Json::array();
            const uint32_t n = u32();
            for (uint32_t i = 0; i < n && m_ok; ++i) list.push(value(depth + 1));
            return list;
        }
        if (type == "doub") return Json(f64());
        if (type == "UntF") { (void)raw(4); return Json(f64()); }
        if (type == "TEXT") return Json(text());
        if (type == "enum") { (void)key(); return Json(key()); }
        if (type == "long") return Json(static_cast<double>(static_cast<int32_t>(u32())));
        if (type == "comp") { const double hi = static_cast<int32_t>(u32()); return Json(hi * 4294967296.0 + u32()); }
        if (type == "bool") { const std::string b = raw(1); return Json(!b.empty() && b[0] != 0); }
        if (type == "type" || type == "GlbC") { (void)text(); (void)key(); return {}; }
        if (type == "tdta") return Json(raw(u32()));  // bytes as they are
        if (type == "alis" || type == "Pth ") { (void)raw(u32()); return {}; }
        if (type == "UnFl") { (void)raw(4); const uint32_t n = u32(); if (n > m_b.size() / 8) m_ok = false; else (void)raw(size_t{n} * 8); return {}; }
        m_ok = false;  // the length of anything else is not known, so nothing after it can be read
        return {};
    }

    std::span<const uint8_t> m_b;
    size_t m_at = 0;
    bool m_ok = true, m_classes;
};

} // namespace

Result<Json> readDescriptor(std::span<const uint8_t> bytes, bool classes) {
    DescriptorReader r(bytes, classes);
    Json j = r.object(0);
    if (!r.ok()) return makeError("the descriptor is damaged or holds something unknown");
    return j;
}

} // namespace qd::psd

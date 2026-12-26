#pragma once
// Named, typed values as .psd files write them: what psd::readDescriptor reads, the other way round.
#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "qd/photo/Compositor.h"

namespace qd::photo {

// Blend modes as those values name them ("Mltp", and in newer files "multiply"); EffectsPsd.cpp has the table.
Blend blendFromPsdWord(const std::string& word);
std::string blendPsdWord(Blend mode);

class PsdOut {
public:
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u32(uint32_t v) { for (int s = 24; s >= 0; s -= 8) u8(static_cast<uint8_t>(v >> s)); }
    void u16(uint32_t v) { u8(static_cast<uint8_t>(v >> 8)); u8(static_cast<uint8_t>(v)); }
    void raw(std::string_view s) { b.insert(b.end(), s.begin(), s.end()); }
    void f64(double v) { const auto n = std::bit_cast<uint64_t>(v); u32(static_cast<uint32_t>(n >> 32)); u32(static_cast<uint32_t>(n)); }
    void key(std::string k) {  // up to four letters are padded and need no length
        if (k.size() <= 4) { k.resize(4, ' '); u32(0); } else u32(static_cast<uint32_t>(k.size()));
        raw(k);
    }
    void text(std::string_view utf8) {
        std::vector<uint16_t> w;
        for (size_t i = 0; i < utf8.size();) {
            const auto c = static_cast<unsigned char>(utf8[i++]);
            const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
            uint32_t v = more == 3 ? c & 7u : more == 2 ? c & 15u : more == 1 ? c & 31u : c;
            for (int k = 0; k < more && i < utf8.size(); ++k) v = v << 6 | (static_cast<unsigned char>(utf8[i++]) & 63u);
            if (v >= 0x10000) { v -= 0x10000; w.push_back(static_cast<uint16_t>(0xD800 | (v >> 10 & 0x3FF))); w.push_back(static_cast<uint16_t>(0xDC00 | (v & 0x3FF))); }
            else w.push_back(static_cast<uint16_t>(v));
        }
        u32(static_cast<uint32_t>(w.size()) + 1);
        for (const uint16_t c : w) u16(c);
        u16(0);
    }
    void open(const std::string& cls, uint32_t items) { text(""); key(cls); u32(items); }
    void object(const char* k, const std::string& cls, uint32_t items) { key(k); raw("Objc"); open(cls, items); }
    void list(const char* k, uint32_t items) { key(k); raw("VlLs"); u32(items); }
    void item(const std::string& cls, uint32_t items) { raw("Objc"); open(cls, items); }
    void flag(const char* k, bool v) { key(k); raw("bool"); u8(v); }
    void real(const char* k, double v) { key(k); raw("doub"); f64(v); }
    void whole(const char* k, int v) { key(k); raw("long"); u32(static_cast<uint32_t>(v)); }
    void unit(const char* k, const char* u, double v) { key(k); raw("UntF"); raw(u); f64(v); }
    void choice(const char* k, const char* type, const std::string& v) { key(k); raw("enum"); key(type); key(v); }
    void words(const char* k, std::string_view v) { key(k); raw("TEXT"); text(v); }
    void data(const char* k, std::string_view v) { key(k); raw("tdta"); u32(static_cast<uint32_t>(v.size())); raw(v); }
};

} // namespace qd::photo

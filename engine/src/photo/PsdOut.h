#pragma once
// Named, typed values as .psd files write them: what psd::readDescriptor reads, the other way round.
#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace qd::photo {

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
    void text(std::string_view ascii) {  // other letters are left as question marks: only our own names are written here
        u32(static_cast<uint32_t>(ascii.size()) + 1);
        for (const char c : ascii) { u8(0); u8(static_cast<unsigned char>(c) < 0x80 ? static_cast<uint8_t>(c) : uint8_t{'?'}); }
        u8(0); u8(0);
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

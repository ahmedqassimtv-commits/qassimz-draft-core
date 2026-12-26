#include "qd/photo/CubeProfile.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "PsdOut.h"

namespace qd::photo {
namespace {

struct View {
    std::span<const uint8_t> b;
    bool has(size_t at, size_t n) const { return at <= b.size() && n <= b.size() - at; }
    uint32_t u16(size_t at) const { return has(at, 2) ? static_cast<uint32_t>(b[at] << 8 | b[at + 1]) : 0; }
    uint32_t u32(size_t at) const { return u16(at) << 16 | u16(at + 2); }
    std::string_view word(size_t at) const { return has(at, 4) ? std::string_view(reinterpret_cast<const char*>(b.data() + at), 4) : std::string_view(); }
    View from(size_t at, size_t n) const { return has(at, n) ? View{b.subspan(at, n)} : View{}; }
};

// Three curves in a row that leave everything as it is.
bool straight(View v, size_t at) {
    for (int c = 0; c < 3; ++c) {
        size_t size = 0;
        if (v.word(at) == "curv") {
            const uint32_t n = v.u32(at + 8);
            if (n > 4096 || !v.has(at + 12, size_t{n} * 2)) return false;
            if (n == 1 && v.u16(at + 12) != 256) return false;
            for (uint32_t i = 0; n > 1 && i < n; ++i) if (std::fabs(v.u16(at + 12 + size_t{i} * 2) - 65535.0 * i / (n - 1)) > 2) return false;
            size = 12 + size_t{n} * 2;
        } else if (v.word(at) == "para") {
            if (v.u16(at + 8) != 0 || v.u32(at + 12) != 65536) return false;
            size = 16;
        } else return false;
        at += (size + 3) / 4 * 4;
    }
    return true;
}

} // namespace

std::optional<Cube> cubeFromProfile(std::span<const uint8_t> icc) {
    const View v{icc};
    if (!v.has(0, 132) || v.word(12) != "link" || v.word(16) != "RGB " || v.word(20) != "RGB ") return std::nullopt;
    const uint32_t tags = std::min(v.u32(128), 100u);
    for (uint32_t i = 0; i < tags; ++i) {
        const size_t tag = 132 + size_t{i} * 12;
        if (v.word(tag) != "A2B0") continue;
        const View t = v.from(v.u32(tag + 4), v.u32(tag + 8));
        if (t.word(0) != "mAB " || !t.has(0, 32) || t.b[8] != 3 || t.b[9] != 3) return std::nullopt;
        const size_t out = t.u32(12), matrix = t.u32(16), middle = t.u32(20), table = t.u32(24), in = t.u32(28);
        if (!table || (out && !straight(t, out)) || (middle && !straight(t, middle)) || (in && !straight(t, in))) return std::nullopt;
        for (size_t k = 0; matrix && k < 12; ++k) if (t.u32(matrix + k * 4) != (k < 9 && k % 4 == 0 ? 65536u : 0u)) return std::nullopt;
        if (!t.has(table, 20)) return std::nullopt;
        const int n = t.b[table], wide = t.b[table + 16];
        if (n < 2 || t.b[table + 1] != n || t.b[table + 2] != n || (wide != 1 && wide != 2)) return std::nullopt;
        const size_t steps = static_cast<size_t>(n), count = steps * steps * steps * 3;
        if (!t.has(table + 20, count * static_cast<size_t>(wide))) return std::nullopt;
        Cube c;
        c.size = n;
        c.rgb.resize(count);
        for (size_t r = 0; r < steps; ++r) for (size_t g = 0; g < steps; ++g) for (size_t b = 0; b < steps; ++b) for (size_t k = 0; k < 3; ++k) {
            const size_t from = ((r * steps + g) * steps + b) * 3 + k;  // blue the fastest here
            c.rgb[((b * steps + g) * steps + r) * 3 + k] = wide == 1 ? static_cast<float>(t.b[table + 20 + from]) / 255.0f : static_cast<float>(t.u16(table + 20 + from * 2)) / 65535.0f;
        }
        return c;
    }
    return std::nullopt;
}

std::string cubeToProfile(const Cube& c) {
    const size_t steps = static_cast<size_t>(c.size);
    PsdOut table;  // the tag with the colours: curves that do nothing round it
    const auto plain = [&] { for (int i = 0; i < 3; ++i) { table.raw("curv"); table.u32(0); table.u32(0); } };
    table.raw("mAB "); table.u32(0); table.u8(3); table.u8(3); table.u16(0);
    const uint32_t colours = static_cast<uint32_t>(steps * steps * steps * 6), padded = (colours + 3) / 4 * 4;
    table.u32(32); table.u32(68); table.u32(116); table.u32(152); table.u32(172 + padded);
    plain();
    for (int k = 0; k < 12; ++k) table.u32(k < 9 && k % 4 == 0 ? 65536 : 0);
    plain();
    for (int k = 0; k < 16; ++k) table.u8(k < 3 ? static_cast<uint8_t>(c.size) : uint8_t{0});
    table.u8(2); table.u8(0); table.u16(0);
    for (size_t r = 0; r < steps; ++r) for (size_t g = 0; g < steps; ++g) for (size_t b = 0; b < steps; ++b) for (size_t k = 0; k < 3; ++k)
        table.u16(static_cast<uint32_t>(std::lround(std::clamp(c.rgb[((b * steps + g) * steps + r) * 3 + k], 0.0f, 1.0f) * 65535)));
    for (uint32_t k = colours; k < padded; ++k) table.u8(0);
    plain();

    const auto words = [](std::string_view s) {
        PsdOut o;
        o.raw("mluc"); o.u32(0); o.u32(1); o.u32(12); o.raw("enUS"); o.u32(static_cast<uint32_t>(s.size()) * 2); o.u32(28);
        for (const char ch : s) o.u16(static_cast<unsigned char>(ch) < 0x80 ? static_cast<uint32_t>(ch) : uint32_t{'?'});
        while (o.b.size() % 4) o.u8(0);
        return o.b;
    };
    PsdOut both;  // the two ends of the link
    both.raw("pseq"); both.u32(0); both.u32(2);
    for (int i = 0; i < 2; ++i) {
        for (int k = 0; k < 5; ++k) both.u32(0);
        for (int k = 0; k < 2; ++k) { both.raw("mluc"); both.u32(0); both.u32(0); both.u32(12); }
    }
    const std::pair<const char*, std::vector<uint8_t>> tags[] = {{"desc", words(c.name.empty() ? "Color Lookup" : c.name)}, {"cprt", words("No copyright, use freely")}, {"pseq", std::move(both.b)}, {"A2B0", std::move(table.b)}};
    PsdOut o;
    uint32_t at = 132 + 12 * 4, size = at;
    for (const auto& t : tags) size += static_cast<uint32_t>(t.second.size());
    o.u32(size); o.u32(0); o.u32(0x04000000); o.raw("linkRGB RGB ");
    for (const uint32_t v : {2026, 1, 1, 0, 0, 0}) o.u16(v);
    o.raw("acsp");
    for (int k = 0; k < 7; ++k) o.u32(0);
    o.u32(0xF6D6); o.u32(0x10000); o.u32(0xD32D);  // the white every profile is written against
    while (o.b.size() < 128) o.u8(0);
    o.u32(4);
    for (const auto& [name, bytes] : tags) { o.raw(name); o.u32(at); o.u32(static_cast<uint32_t>(bytes.size())); at += static_cast<uint32_t>(bytes.size()); }
    for (const auto& t : tags) o.b.insert(o.b.end(), t.second.begin(), t.second.end());
    return {o.b.begin(), o.b.end()};
}

} // namespace qd::photo

#pragma once
// A file that says it holds filters for Photoshop, made in memory: what tests read where there is no Windows.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace plugin_file {
using Bytes = std::vector<std::uint8_t>;
inline void put(Bytes& b, std::size_t at, std::uint32_t v, int n = 4) { if (b.size() < at + static_cast<std::size_t>(n)) b.resize(at + static_cast<std::size_t>(n)); for (int i = 0; i < n; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i)); }
constexpr std::uint32_t key(const char (&s)[5]) { return static_cast<std::uint32_t>(s[0]) << 24 | static_cast<std::uint32_t>(s[1]) << 16 | static_cast<std::uint32_t>(s[2]) << 8 | static_cast<std::uint32_t>(s[3]); }
struct Says { std::uint32_t kind = key("8BFM"); std::string name = "Glow\x99", category = "Maker", entry = "Main", cases = {}; };
inline Bytes described(const Says& s) {
    Bytes b;
    std::uint32_t n = 0;
    put(b, 0, 1, 2);
    put(b, 2, 0);
    put(b, 6, 0);
    const auto property = [&](std::uint32_t k, const std::string& v) { std::size_t at = b.size(); put(b, at, key("8BIM")); put(b, at + 4, k); put(b, at + 8, 0); put(b, at + 12, static_cast<std::uint32_t>(v.size())); b.insert(b.end(), v.begin(), v.end()); while ((b.size() - 10) % 4) b.push_back(0); ++n; };
    std::string kind(4, '\0');
    for (std::size_t i = 0; i < 4; ++i) kind[i] = static_cast<char>(s.kind >> (8 * i));
    property(key("kind"), kind);
    property(key("name"), static_cast<char>(s.name.size()) + s.name);
    property(key("catg"), static_cast<char>(s.category.size()) + s.category);
    if (!s.entry.empty()) property(key("8664"), s.entry + '\0');
    if (!s.cases.empty()) property(key("fici"), s.cases);
    put(b, 6, n);
    return b;
}
// The least a Windows program file can be and still hold resources.
inline Bytes program(const std::vector<Says>& all, std::uint32_t machine = 0x8664) {
    Bytes b(0x400, 0);
    put(b, 0, 0x5A4D, 2);
    put(b, 0x3C, 0x40);
    put(b, 0x40, 0x4550);
    put(b, 0x44, machine, 2);
    put(b, 0x46, 1, 2);
    put(b, 0x54, 240, 2);
    put(b, 0x58, machine == 0x14C ? 0x10B : 0x20B, 2);
    put(b, 0x58 + (machine == 0x14C ? 96 : 112) + 16, 0x1000);
    const std::size_t section = 0x58 + 240;
    put(b, section + 8, 0x4000); put(b, section + 12, 0x1000); put(b, section + 16, 0x4000); put(b, section + 20, 0x400);
    const std::size_t r = 0x400;
    const auto n = static_cast<std::uint32_t>(all.size());
    put(b, r + 12, 1, 2); put(b, r + 14, 0, 2);
    put(b, r + 16, 0x80000200); put(b, r + 20, 0x80000020);           // the kind, by name
    put(b, r + 0x200, 4, 2);
    for (std::size_t i = 0; i < 4; ++i) put(b, r + 0x202 + i * 2, static_cast<std::uint32_t>("PiPL"[i]), 2);
    put(b, r + 0x20 + 14, n, 2); put(b, r + 0x20 + 12, 0, 2);
    std::size_t data = r + 0x800;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t language = 0x300 + i * 0x20, leaf = 0x500 + i * 0x10;
        put(b, r + 0x30 + i * 8, 16000 + i); put(b, r + 0x34 + i * 8, 0x80000000 | language);
        put(b, r + language + 14, 1, 2); put(b, r + language + 12, 0, 2);
        put(b, r + language + 16, 1033); put(b, r + language + 20, leaf);
        const Bytes d = described(all[i]);
        put(b, r + leaf, static_cast<std::uint32_t>(0x1000 + data - r)); put(b, r + leaf + 4, static_cast<std::uint32_t>(d.size()));
        if (b.size() < data + d.size()) b.resize(data + d.size());
        std::ranges::copy(d, b.begin() + static_cast<std::ptrdiff_t>(data));
        data += (d.size() + 15) / 16 * 16;
    }
    b.resize(std::max(b.size(), std::size_t{0x4400}));
    return b;
}
}  // namespace plugin_file

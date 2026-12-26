// A small file as a camera writes it (DNG), made here, so that no photograph of anybody's is in the repository.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace raw_file {
using Bytes = std::vector<uint8_t>;
struct Sensor {
    int w = 96, h = 64;
    std::vector<uint16_t> px;
    std::array<double, 3> neutral{0.5, 1, 0.625};
    int black = 512, white = 15872;
};
// `scene` is light, 1 = as bright as green can be told; the sensor's colours are red, green, blue as they are in sRGB.
inline Sensor sensor(int w, int h, const std::function<std::array<double, 3>(int, int)>& scene, const std::array<double, 3>& neutral = {0.5, 1, 0.625}) {
    Sensor s{w, h, std::vector<uint16_t>(static_cast<size_t>(w) * h), neutral};
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const size_t c = static_cast<size_t>(y % 2 + x % 2);
        s.px[static_cast<size_t>(y) * w + x] = static_cast<uint16_t>(std::clamp(scene(x, y)[c] * neutral[c], 0.0, 1.0) * (s.white - s.black) + s.black + 0.5);
    }
    return s;
}
inline Bytes packedJpeg(const Sensor& s) {  // without loss: two numbers beside each other as two colours, each guessed from the one before
    Bytes o{0xFF, 0xD8, 0xFF, 0xC4, 0, 2 + 17 + 16, 0, 0, 0, 0, 15, 2};
    for (int i = 0; i < 11; ++i) o.push_back(0);
    o[5] = 2 + 17 + 17;
    for (int i = 0; i < 17; ++i) o.push_back(static_cast<uint8_t>(i));
    const auto u16 = [&](int v) { o.push_back(static_cast<uint8_t>(v >> 8)); o.push_back(static_cast<uint8_t>(v)); };
    o.insert(o.end(), {0xFF, 0xC3}); u16(8 + 6); o.push_back(16); u16(s.h); u16(s.w / 2); o.insert(o.end(), {2, 0, 0x11, 0, 1, 0x11, 0});
    o.insert(o.end(), {0xFF, 0xDA}); u16(6 + 4); o.insert(o.end(), {2, 0, 0, 1, 0, 1, 0, 0});
    uint64_t bits = 0;
    int have = 0;
    const auto put = [&](uint32_t v, int n) { bits = bits << n | v; have += n; while (have >= 8) { const auto b = static_cast<uint8_t>(bits >> (have - 8)); o.push_back(b); if (b == 0xFF) o.push_back(0); have -= 8; } };
    for (int y = 0; y < s.h; ++y) for (int x = 0; x < s.w; ++x) {
        const auto at = [&](int i, int j) { return static_cast<int>(s.px[static_cast<size_t>(j) * s.w + i]); };
        const int guess = x >= 2 ? at(x - 2, y) : y ? at(x, y - 1) : 32768, d = static_cast<int16_t>(at(x, y) - guess);
        int n = 0;
        while (std::abs(d) >> n) ++n;
        // Fifteen codes of four bits, two of five.
        if (n < 15) put(static_cast<uint32_t>(n), 4); else put(static_cast<uint32_t>(30 + n - 15), 5);
        if (n && n < 16) put(static_cast<uint32_t>(d > 0 ? d : d + (1 << n) - 1), n);
    }
    put(0xFF, 8);
    o.insert(o.end(), {0xFF, 0xD9});
    return o;
}
enum class How { Plain, Packed12, Jpeg };
inline Bytes dng(const Sensor& s, How how = How::Plain, int turned = 1) {
    Bytes data;
    if (how == How::Jpeg) data = packedJpeg(s);
    else if (how == How::Plain) for (const uint16_t v : s.px) { data.push_back(static_cast<uint8_t>(v)); data.push_back(static_cast<uint8_t>(v >> 8)); }
    else for (size_t i = 0; i + 1 < s.px.size(); i += 2) { const int a = s.px[i] >> 4, b = s.px[i + 1] >> 4; data.insert(data.end(), {static_cast<uint8_t>(a >> 4), static_cast<uint8_t>(a << 4 | b >> 8), static_cast<uint8_t>(b)}); }
    struct Tag { uint16_t type; uint32_t count; Bytes value; };
    std::map<uint16_t, Tag> tags;
    const auto whole = [&](uint16_t id, uint16_t type, const std::vector<uint32_t>& v) { Tag t{type, static_cast<uint32_t>(v.size()), {}}; for (const uint32_t q : v) for (int i = 0; i < (type == 1 ? 1 : type == 3 ? 2 : 4); ++i) t.value.push_back(static_cast<uint8_t>(q >> (i * 8))); tags[id] = t; };
    const auto parts = [&](uint16_t id, const std::vector<double>& v) { Tag t{10, static_cast<uint32_t>(v.size()), {}}; for (const double q : v) for (const int32_t n : {static_cast<int32_t>(q * 100000 + (q < 0 ? -0.5 : 0.5)), 100000}) for (int i = 0; i < 4; ++i) t.value.push_back(static_cast<uint8_t>(static_cast<uint32_t>(n) >> (i * 8))); tags[id] = t; };
    const auto words = [&](uint16_t id, const char* v) { Tag t{2, 0, {}}; for (const char* p = v; *p; ++p) t.value.push_back(static_cast<uint8_t>(*p)); t.value.push_back(0); t.count = static_cast<uint32_t>(t.value.size()); tags[id] = t; };
    const int down = how == How::Packed12 ? 16 : 1;
    whole(0xFE, 4, {0}); whole(0x100, 4, {static_cast<uint32_t>(s.w)}); whole(0x101, 4, {static_cast<uint32_t>(s.h)});
    whole(0x102, 3, {how == How::Packed12 ? 12u : 16u}); whole(0x103, 3, {how == How::Jpeg ? 7u : 1u}); whole(0x106, 3, {32803});
    words(0x10F, "Draft"); words(0x110, "Test One");
    whole(0x111, 4, {8}); whole(0x112, 3, {static_cast<uint32_t>(turned)}); whole(0x115, 3, {1}); whole(0x116, 4, {static_cast<uint32_t>(s.h)}); whole(0x117, 4, {static_cast<uint32_t>(data.size())});
    whole(0x828D, 3, {2, 2}); whole(0x828E, 1, {0, 1, 1, 2}); whole(0xC612, 1, {1, 4, 0, 0});
    whole(0xC61A, 4, {static_cast<uint32_t>(s.black / down)}); whole(0xC61D, 4, {static_cast<uint32_t>(s.white / down)});
    parts(0xC621, {3.2404542, -1.5371385, -0.4985314, -0.9692660, 1.8760108, 0.0415560, 0.0556434, -0.2040259, 1.0572252});
    whole(0xC65A, 3, {21}); parts(0xC628, {s.neutral[0], s.neutral[1], s.neutral[2]});
    Bytes out{'I', 'I', 42, 0, 0, 0, 0, 0};
    out.insert(out.end(), data.begin(), data.end());
    if (out.size() % 2) out.push_back(0);
    const auto start = static_cast<uint32_t>(out.size());
    const auto put = [&](size_t at, uint32_t v, int n) { for (int i = 0; i < n; ++i) out[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (i * 8)); };
    put(4, start, 4);
    size_t at = start;
    out.resize(out.size() + 2 + tags.size() * 12 + 4);
    put(at, static_cast<uint32_t>(tags.size()), 2);
    at += 2;
    for (auto& [id, t] : tags) {
        put(at, id, 2); put(at + 2, t.type, 2); put(at + 4, t.count, 4);
        if (t.value.size() <= 4) std::copy(t.value.begin(), t.value.end(), out.begin() + static_cast<std::ptrdiff_t>(at + 8));
        else { put(at + 8, static_cast<uint32_t>(out.size()), 4); out.insert(out.end(), t.value.begin(), t.value.end()); if (out.size() % 2) out.push_back(0); }
        at += 12;
    }
    return out;
}
}  // namespace raw_file

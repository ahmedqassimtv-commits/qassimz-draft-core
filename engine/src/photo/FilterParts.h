#pragma once
// What the filters are made of: pixels taken and put back, chances that depend on the place alone, and the soft picture.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/photo/Filters.h"
#include "qd/photo/Paint.h"

namespace qd::photo::parts {
constexpr float kPi = std::numbers::pi_v<float>;
using Px = std::array<float, 4>;  // premultiplied, 0..255

inline uint8_t to8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f); }
inline int whole(double v) { return static_cast<int>(std::lround(v)); }
inline float lum(const uint8_t* p) { return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]; }

// A number that depends on where and nothing else: rows may be done in any order, on any machine, and come out alike.
inline uint32_t mixed(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 0x9E3779B1u ^ (y + 0x7F4A7C15u) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
inline float chance(int x, int y, uint32_t seed) { return static_cast<float>(mixed(static_cast<uint32_t>(x), static_cast<uint32_t>(y), seed) >> 8) / 16777216.0f; }  // 0 .. 1

template <typename Fn>
void rows(int h, Fn&& fn) {
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t from, size_t to) {
        for (size_t y = from; y < to; ++y) fn(static_cast<int>(y));
    });
}

inline Px load(const uint8_t* p) { const float a = p[3] / 255.0f; return {p[0] * a, p[1] * a, p[2] * a, float(p[3])}; }
inline void store(const Px& c, uint8_t* o) {
    if (c[3] <= 0.25f) { o[3] = 0; return; }
    for (size_t i = 0; i < 3; ++i) o[i] = to8(c[i] * 255 / c[3]);
    o[3] = to8(c[3]);
}
inline void add(Px& to, const Px& c, float k = 1) { for (size_t i = 0; i < 4; ++i) to[i] += c[i] * k; }

enum class Edge : uint8_t { Repeat, Wrap };
inline int kept(int v, int from, int size, Edge e) {
    if (e == Edge::Wrap) return from + ((v - from) % size + size) % size;
    return std::clamp(v, from, from + size - 1);
}
// Between four pixels, at a point measured from pixel middles; what falls outside `r` comes from its edge or its other side.
inline Px between(const Source& in, const Rect& r, float x, float y, Edge e) {
    const float fx = std::floor(x), fy = std::floor(y), kx = x - fx, ky = y - fy;
    const auto x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const auto one = [&](int px, int py) { return load(in.at(kept(px, r.x, r.w, e), kept(py, r.y, r.h, e))); };
    if (kx < 1e-4f && ky < 1e-4f) return one(x0, y0);
    Px s{};
    add(s, one(x0, y0), (1 - kx) * (1 - ky));
    add(s, one(x0 + 1, y0), kx * (1 - ky));
    add(s, one(x0, y0 + 1), (1 - kx) * ky);
    add(s, one(x0 + 1, y0 + 1), kx * ky);
    return s;
}

// ---- noise that is smooth from one point to the next, 0 .. 1
inline float smoothNoise(float x, float y, uint32_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    float kx = x - fx, ky = y - fy;
    kx = kx * kx * (3 - 2 * kx);
    ky = ky * ky * (3 - 2 * ky);
    const auto ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    const float a = chance(ix, iy, seed), b = chance(ix + 1, iy, seed), c = chance(ix, iy + 1, seed), d = chance(ix + 1, iy + 1, seed);
    return (a + (b - a) * kx) * (1 - ky) + (c + (d - c) * kx) * ky;
}
template <typename Fn>  // fn(in, x, y, p, o): one pixel by itself; o starts as a copy
void each(const Source& in, const Rect& r, std::span<uint8_t> out, Fn&& fn) {
    rows(r.h, [&](int y) {
        uint8_t* o = out.data() + static_cast<size_t>(y) * r.w * 4;
        for (int x = 0; x < r.w; ++x, o += 4) {
            const uint8_t* p = in.at(r.x + x, r.y + y);
            std::copy_n(p, 4, o);
            fn(r.x + x, r.y + y, p, o);
        }
    });
}

inline std::vector<uint8_t> gaussian(const Source& in, const Rect& r, float radius) {
    const int pad = std::min(3000, static_cast<int>(std::ceil(radius * 3)) + 2);
    const Rect wide{r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad};
    std::vector<uint8_t> px(static_cast<size_t>(wide.w) * wide.h * 4);
    for (int y = 0; y < wide.h; ++y)
        for (int x = 0; x < wide.w; ++x) std::copy_n(in.at(wide.x + x, wide.y + y), 4, px.data() + (static_cast<size_t>(y) * wide.w + x) * 4);
    const std::vector<uint8_t> soft = blurred(px, wide.w, wide.h, radius);
    std::vector<uint8_t> out(static_cast<size_t>(r.w) * r.h * 4);
    for (int y = 0; y < r.h; ++y) std::copy_n(soft.data() + (static_cast<size_t>(y + pad) * wide.w + pad) * 4, static_cast<size_t>(r.w) * 4, out.data() + static_cast<size_t>(y) * r.w * 4);
    return out;
}


}  // namespace qd::photo::parts

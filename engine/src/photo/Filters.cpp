#include "qd/photo/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/photo/Paint.h"

namespace qd::photo {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
using Px = std::array<float, 4>;  // premultiplied, 0..255

uint8_t to8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f); }
int whole(double v) { return static_cast<int>(std::lround(v)); }
float lum(const uint8_t* p) { return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]; }

// A number that depends on where and nothing else: rows may be done in any order, on any machine, and come out alike.
uint32_t mixed(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 0x9E3779B1u ^ (y + 0x7F4A7C15u) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
float chance(int x, int y, uint32_t seed) { return static_cast<float>(mixed(static_cast<uint32_t>(x), static_cast<uint32_t>(y), seed) >> 8) / 16777216.0f; }  // 0 .. 1

template <typename Fn>
void rows(int h, Fn&& fn) {
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t from, size_t to) {
        for (size_t y = from; y < to; ++y) fn(static_cast<int>(y));
    });
}

Px load(const uint8_t* p) { const float a = p[3] / 255.0f; return {p[0] * a, p[1] * a, p[2] * a, float(p[3])}; }
void store(const Px& c, uint8_t* o) {
    if (c[3] <= 0.25f) { o[3] = 0; return; }
    for (size_t i = 0; i < 3; ++i) o[i] = to8(c[i] * 255 / c[3]);
    o[3] = to8(c[3]);
}
void add(Px& to, const Px& c, float k = 1) { for (size_t i = 0; i < 4; ++i) to[i] += c[i] * k; }

enum class Edge : uint8_t { Repeat, Wrap };
int kept(int v, int from, int size, Edge e) {
    if (e == Edge::Wrap) return from + ((v - from) % size + size) % size;
    return std::clamp(v, from, from + size - 1);
}
// Between four pixels, at a point measured from pixel middles; what falls outside `r` comes from its edge or its other side.
Px between(const Source& in, const Rect& r, float x, float y, Edge e) {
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

// ---- moving pixels: every pixel of the area asks where it comes from
template <typename Fn>  // fn(x, y) -> {x, y}, in document coordinates of pixel middles
void warp(const Source& in, const Rect& r, std::span<uint8_t> out, Edge e, Fn&& from) {
    rows(r.h, [&](int y) {
        uint8_t* o = out.data() + static_cast<size_t>(y) * r.w * 4;
        for (int x = 0; x < r.w; ++x, o += 4) {
            const Point p = from(static_cast<float>(r.x + x), static_cast<float>(r.y + y));
            store(between(in, r, p.x, p.y, e), o);
        }
    });
}
template <typename Fn>  // the same round the middle: fn(dx, dy, radius) with the edge at 1; outside it nothing moves
void round(const Source& in, const Rect& r, std::span<uint8_t> out, Fn&& from) {
    const float hw = r.w / 2.0f, hh = r.h / 2.0f, cx = r.x + hw - 0.5f, cy = r.y + hh - 0.5f;
    warp(in, r, out, Edge::Repeat, [&](float x, float y) -> Point {
        const float dx = (x - cx) / hw, dy = (y - cy) / hh, d = std::sqrt(dx * dx + dy * dy);
        if (d >= 1 || d < 1e-6f) return {x, y};
        const Point p = from(dx, dy, d);
        return {cx + p.x * hw, cy + p.y * hh};
    });
}
Point turned(float dx, float dy, float by) { const float c = std::cos(by), s = std::sin(by); return {dx * c - dy * s, dx * s + dy * c}; }

// ---- windows that slide along a row: what is in them is counted, so a wide one costs little more than a narrow one
struct Counts { std::array<std::array<int, 256>, 3> n{}; int all = 0; };
template <typename Fn>  // fn(counts, pixel) -> three values; clear pixels are not counted and stay as they are
void sliding(const Source& in, const Rect& r, int radius, std::span<uint8_t> out, Fn&& pick) {
    rows(r.h, [&](int y) {
        Counts c;
        const auto column = [&](int x, int by) {
            for (int j = -radius; j <= radius; ++j) {
                const uint8_t* p = in.at(x, r.y + y + j);
                if (!p[3]) continue;
                for (size_t k = 0; k < 3; ++k) c.n[k][p[k]] += by;
                c.all += by;
            }
        };
        for (int i = -radius; i < radius; ++i) column(r.x + i, 1);
        uint8_t* o = out.data() + static_cast<size_t>(y) * r.w * 4;
        for (int x = 0; x < r.w; ++x, o += 4) {
            column(r.x + x + radius, 1);
            const uint8_t* p = in.at(r.x + x, r.y + y);
            std::copy_n(p, 4, o);
            if (p[3] && c.all > 0) {
                const std::array<float, 3> v = pick(c, p);
                for (size_t k = 0; k < 3; ++k) o[k] = to8(v[k]);
            }
            column(r.x + x - radius, -1);
        }
    });
}
float middleOf(const std::array<int, 256>& n, int all) {
    int seen = 0, v = 0;
    while (v < 255 && (seen += n[static_cast<size_t>(v)]) * 2 <= all) ++v;
    return static_cast<float>(v);
}

// ---- squares and other cells that take one colour
struct Sum { std::array<double, 4> c{}; double n = 0; };
void gather(Sum& s, const uint8_t* p) { const Px c = load(p); for (size_t i = 0; i < 4; ++i) s.c[i] += c[i]; ++s.n; }
Px mean(const Sum& s) { Px c{}; if (s.n > 0) for (size_t i = 0; i < 4; ++i) c[i] = static_cast<float>(s.c[i] / s.n); return c; }

// Seeds strewn over a grid, one in every square of it: which is the nearest to a pixel, and how far.
struct Strewn {
    int cell;
    uint32_t seed;
    std::array<float, 2> of(int gx, int gy) const {
        return {(static_cast<float>(gx) + 0.1f + 0.8f * chance(gx, gy, seed)) * static_cast<float>(cell), (static_cast<float>(gy) + 0.1f + 0.8f * chance(gx, gy, seed + 77)) * static_cast<float>(cell)};
    }
    std::array<int, 2> nearest(int x, int y, float& far) const {
        const int gx = floorDiv(x, cell), gy = floorDiv(y, cell);
        std::array<int, 2> best{gx, gy};
        far = 1e30f;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                const auto s = of(gx + i, gy + j);
                const float dx = s[0] - static_cast<float>(x), dy = s[1] - static_cast<float>(y), d = dx * dx + dy * dy;
                if (d < far) { far = d; best = {gx + i, gy + j}; }
            }
        far = std::sqrt(far);
        return best;
    }
};

// ---- noise that is smooth from one point to the next, 0 .. 1
float smoothNoise(float x, float y, uint32_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    float kx = x - fx, ky = y - fy;
    kx = kx * kx * (3 - 2 * kx);
    ky = ky * ky * (3 - 2 * ky);
    const auto ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    const float a = chance(ix, iy, seed), b = chance(ix + 1, iy, seed), c = chance(ix, iy + 1, seed), d = chance(ix + 1, iy + 1, seed);
    return (a + (b - a) * kx) * (1 - ky) + (c + (d - c) * kx) * ky;
}
float cloud(float x, float y, uint32_t seed) {
    float v = 0, size = 0.5f, scale = 1.0f / 256;
    for (uint32_t i = 0; i < 8; ++i, size /= 2, scale *= 2) v += smoothNoise(x * scale, y * scale, seed + i * 101) * size;
    return std::clamp((v - 0.5f) * 1.9f + 0.5f, 0.0f, 1.0f);
}

// ---- how fast a channel changes at a pixel
float slope(const Source& in, int x, int y, size_t c) {
    const auto v = [&](int i, int j) { return static_cast<float>(in.at(x + i, y + j)[c]); };
    const float gx = v(1, -1) + 2 * v(1, 0) + v(1, 1) - v(-1, -1) - 2 * v(-1, 0) - v(-1, 1);
    const float gy = v(-1, 1) + 2 * v(0, 1) + v(1, 1) - v(-1, -1) - 2 * v(0, -1) - v(1, -1);
    return std::sqrt(gx * gx + gy * gy);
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

// The largest or the least of a window, one line at a time: a queue keeps only what can still win.
void extreme(std::vector<uint8_t>& line, std::vector<uint8_t>& out, int radius, bool most, std::vector<int>& queue) {
    const auto n = static_cast<int>(line.size());
    const auto better = [&](uint8_t a, uint8_t b) { return most ? a >= b : a <= b; };
    queue.resize(line.size());
    int head = 0, tail = 0;
    for (int i = 0; i < n + radius; ++i) {
        if (i < n) {
            while (tail > head && better(line[static_cast<size_t>(i)], line[static_cast<size_t>(queue[static_cast<size_t>(tail - 1)])])) --tail;
            queue[static_cast<size_t>(tail++)] = i;
        }
        const int at = i - radius;
        if (at < 0) continue;
        while (queue[static_cast<size_t>(head)] < at - radius) ++head;
        if (at < n) out[static_cast<size_t>(at)] = line[static_cast<size_t>(queue[static_cast<size_t>(head)])];
    }
}

// ---- the list

using V = FilterValue;
const std::vector<V::Choice> kUndefined{{"wrap", "Wrap around"}, {"repeat", "Repeat edge pixels"}};

const std::vector<FilterType>& list() {
    static const std::vector<FilterType> all{
        {"average", "Average", {}},
        {"gaussian", "Gaussian Blur", {{"radius", "Radius", 0.1, 1000, 8, "px", {}}}},
        {"box", "Box Blur", {{"radius", "Radius", 1, 2000, 10, "px", {}}}},
        {"motion", "Motion Blur", {{"angle", "Angle", -360, 360, 0, "\u00B0", {}}, {"distance", "Distance", 1, 2000, 10, "px", {}}}},
        {"radial", "Radial Blur", {{"amount", "Amount", 1, 100, 10, "", {}}, {"method", "Blur method", 0, 0, 0, "", {{"spin", "Spin"}, {"zoom", "Zoom"}}}, {"quality", "Quality", 0, 0, 0, "", {{"good", "Good"}, {"draft", "Draft"}, {"best", "Best"}}}, {"x", "Centre across", 0, 100, 50, "%", {}}, {"y", "Centre down", 0, 100, 50, "%", {}}}, true},
        {"smart", "Smart Blur", {{"radius", "Radius", 1, 100, 3, "px", {}}, {"threshold", "Threshold", 1, 100, 25, "", {}}, {"mode", "Mode", 0, 0, 0, "", {{"normal", "Normal"}, {"edges", "Edge only"}, {"overlay", "Overlay edge"}}}}},
        {"surface", "Surface Blur", {{"radius", "Radius", 1, 100, 5, "px", {}}, {"threshold", "Threshold", 2, 255, 15, "levels", {}}}},
        {"pinch", "Pinch", {{"amount", "Amount", -100, 100, 50, "%", {}}}, true},
        {"polar", "Polar Coordinates", {{"way", "Convert", 0, 0, 0, "", {{"toPolar", "Rectangular to polar"}, {"toRectangle", "Polar to rectangular"}}}}, true},
        {"ripple", "Ripple", {{"amount", "Amount", -999, 999, 100, "%", {}}, {"size", "Size", 0, 0, 0, "", {{"medium", "Medium"}, {"small", "Small"}, {"large", "Large"}}}}, true},
        {"spherize", "Spherize", {{"amount", "Amount", -100, 100, 100, "%", {}}, {"mode", "Mode", 0, 0, 0, "", {{"normal", "Normal"}, {"across", "Horizontal only"}, {"down", "Vertical only"}}}}, true},
        {"twirl", "Twirl", {{"angle", "Angle", -999, 999, 50, "\u00B0", {}}}, true},
        {"wave", "Wave", {{"generators", "Number of generators", 1, 999, 5, "", {}}, {"minLength", "Wavelength, least", 1, 999, 10, "px", {}}, {"maxLength", "Wavelength, most", 1, 999, 120, "px", {}}, {"minHeight", "Amplitude, least", 1, 999, 5, "px", {}}, {"maxHeight", "Amplitude, most", 1, 999, 35, "px", {}}, {"across", "Scale across", 0, 100, 100, "%", {}}, {"down", "Scale down", 0, 100, 100, "%", {}}, {"shape", "Type", 0, 0, 0, "", {{"sine", "Sine"}, {"triangle", "Triangle"}, {"square", "Square"}}}, {"pattern", "Random pattern", 1, 999, 1, "", {}}, {"outside", "Undefined areas", 0, 0, 0, "", {{"repeat", "Repeat edge pixels"}, {"wrap", "Wrap around"}}}}, true},
        {"zigzag", "ZigZag", {{"amount", "Amount", -100, 100, 10, "", {}}, {"ridges", "Ridges", 0, 20, 5, "", {}}, {"style", "Style", 0, 0, 0, "", {{"pond", "Pond ripples"}, {"out", "Out from center"}, {"around", "Around center"}}}}, true},
        {"addNoise", "Add Noise", {{"amount", "Amount", 0.1, 400, 12.5, "%", {}}, {"spread", "Distribution", 0, 0, 0, "", {{"uniform", "Uniform"}, {"gaussian", "Gaussian"}}}, {"mono", "Monochromatic", 0, 1, 0, "on", {}}}},
        {"despeckle", "Despeckle", {}},
        {"dust", "Dust & Scratches", {{"radius", "Radius", 1, 100, 1, "px", {}}, {"threshold", "Threshold", 0, 255, 0, "levels", {}}}},
        {"median", "Median", {{"radius", "Radius", 1, 100, 1, "px", {}}}},
        {"halftone", "Color Halftone", {{"radius", "Max. radius", 4, 127, 8, "px", {}}, {"angle1", "Angle, channel 1", 0, 360, 108, "\u00B0", {}}, {"angle2", "Angle, channel 2", 0, 360, 162, "\u00B0", {}}, {"angle3", "Angle, channel 3", 0, 360, 90, "\u00B0", {}}}, true},
        {"crystallize", "Crystallize", {{"cell", "Cell size", 3, 300, 10, "px", {}}}},
        {"facet", "Facet", {}},
        {"fragment", "Fragment", {}},
        {"mezzotint", "Mezzotint", {{"kind", "Type", 0, 0, 0, "", {{"fineDots", "Fine dots"}, {"mediumDots", "Medium dots"}, {"grainyDots", "Grainy dots"}, {"coarseDots", "Coarse dots"}, {"shortLines", "Short lines"}, {"mediumLines", "Medium lines"}, {"longLines", "Long lines"}, {"shortStrokes", "Short strokes"}, {"mediumStrokes", "Medium strokes"}, {"longStrokes", "Long strokes"}}}}},
        {"mosaic", "Mosaic", {{"cell", "Cell size", 2, 200, 10, "px", {}}}, true},
        {"pointillize", "Pointillize", {{"cell", "Cell size", 3, 300, 5, "px", {}}}},
        {"clouds", "Clouds", {}, true},
        {"differenceClouds", "Difference Clouds", {}, true},
        {"fibers", "Fibers", {{"variance", "Variance", 1, 64, 16, "", {}}, {"strength", "Strength", 1, 64, 4, "", {}}, {"pattern", "Random pattern", 1, 999, 1, "", {}}}, true},
        {"sharpenEdges", "Sharpen Edges", {}},
        {"diffuse", "Diffuse", {{"mode", "Mode", 0, 0, 0, "", {{"normal", "Normal"}, {"darken", "Darken only"}, {"lighten", "Lighten only"}, {"anisotropic", "Anisotropic"}}}}},
        {"emboss", "Emboss", {{"angle", "Angle", -360, 360, 135, "\u00B0", {}}, {"height", "Height", 1, 100, 3, "px", {}}, {"amount", "Amount", 1, 500, 100, "%", {}}}},
        {"findEdges", "Find Edges", {}},
        {"solarize", "Solarize", {}},
        {"tiles", "Tiles", {{"count", "Number of tiles", 1, 99, 10, "", {}}, {"offset", "Maximum offset", 1, 99, 10, "%", {}}, {"fill", "Fill empty area with", 0, 0, 0, "", {{"back", "Background color"}, {"front", "Foreground color"}, {"inverse", "Inverse image"}, {"same", "Unaltered image"}}}}, true},
        {"contour", "Trace Contour", {{"level", "Level", 0, 255, 128, "", {}}, {"edge", "Edge", 0, 0, 0, "", {{"upper", "Upper"}, {"lower", "Lower"}}}}},
        {"wind", "Wind", {{"method", "Method", 0, 0, 0, "", {{"wind", "Wind"}, {"blast", "Blast"}, {"stagger", "Stagger"}}}, {"from", "Direction", 0, 0, 0, "", {{"right", "From the right"}, {"left", "From the left"}}}}},
        {"highPass", "High Pass", {{"radius", "Radius", 0.1, 1000, 10, "px", {}}}},
        {"maximum", "Maximum", {{"radius", "Radius", 1, 500, 1, "px", {}}, {"keep", "Preserve", 0, 0, 0, "", {{"square", "Squareness"}, {"round", "Roundness"}}}}},
        {"minimum", "Minimum", {{"radius", "Radius", 1, 500, 1, "px", {}}, {"keep", "Preserve", 0, 0, 0, "", {{"square", "Squareness"}, {"round", "Roundness"}}}}},
        {"offset", "Offset", {{"across", "Horizontal", -30000, 30000, 0, "px", {}}, {"down", "Vertical", -30000, 30000, 0, "px", {}}, {"outside", "Undefined areas", 0, 0, 0, "", {{"wrap", "Wrap around"}, {"repeat", "Repeat edge pixels"}, {"clear", "Set to transparent"}}}}, true},
    };
    return all;
}

// ---- the ones that need more than a line

void boxBlur(const Source& in, const Rect& r, int radius, std::span<uint8_t> out) {
    // Across, then down: running sums, so any radius costs the same.
    const Rect tall{r.x, r.y - radius, r.w, r.h + 2 * radius};
    std::vector<Px> half(static_cast<size_t>(tall.w) * tall.h);
    const float n = static_cast<float>(2 * radius + 1);
    rows(tall.h, [&](int y) {
        std::array<double, 4> s{};
        const auto push = [&](int x, double k) { const Px c = load(in.at(x, tall.y + y)); for (size_t i = 0; i < 4; ++i) s[i] += c[i] * k; };
        for (int i = -radius; i < radius; ++i) push(r.x + i, 1);
        Px* o = half.data() + static_cast<size_t>(y) * tall.w;
        for (int x = 0; x < tall.w; ++x) {
            push(r.x + x + radius, 1);
            for (size_t i = 0; i < 4; ++i) o[x][i] = static_cast<float>(s[i]) / n;
            push(r.x + x - radius, -1);
        }
    });
    rows(r.w, [&](int x) {
        std::array<double, 4> s{};
        const auto push = [&](int y, double k) { const Px& c = half[static_cast<size_t>(y) * tall.w + x]; for (size_t i = 0; i < 4; ++i) s[i] += c[i] * k; };
        for (int i = 0; i < 2 * radius; ++i) push(i, 1);
        for (int y = 0; y < r.h; ++y) {
            push(y + 2 * radius, 1);
            Px c;
            for (size_t i = 0; i < 4; ++i) c[i] = static_cast<float>(s[i]) / n;
            store(c, out.data() + (static_cast<size_t>(y) * r.w + x) * 4);
            push(y, -1);
        }
    });
}

void extremes(const Source& in, const Rect& r, int radius, bool most, bool disc, std::span<uint8_t> out) {
    each(in, r, out, [](int, int, const uint8_t*, uint8_t*) {});
    if (disc) {
        std::vector<int> half(static_cast<size_t>(radius) + 1);
        for (int j = 0; j <= radius; ++j) half[static_cast<size_t>(j)] = static_cast<int>(std::sqrt((radius + 0.5) * (radius + 0.5) - j * j));
        rows(r.h, [&](int y) {
            std::vector<uint8_t> line, best;
            std::vector<int> queue;
            uint8_t* o = out.data() + static_cast<size_t>(y) * r.w * 4;
            for (size_t c = 0; c < 4; ++c)
                for (int j = -radius; j <= radius; ++j) {
                    const int w = half[static_cast<size_t>(std::abs(j))];
                    line.resize(static_cast<size_t>(r.w + 2 * w));
                    best.resize(line.size());
                    for (int x = 0; x < r.w + 2 * w; ++x) line[static_cast<size_t>(x)] = in.at(r.x - w + x, r.y + y + j)[c];
                    extreme(line, best, w, most, queue);
                    for (int x = 0; x < r.w; ++x) {
                        uint8_t& v = o[static_cast<size_t>(x) * 4 + c];
                        v = most ? std::max(v, best[static_cast<size_t>(x + w)]) : std::min(v, best[static_cast<size_t>(x + w)]);
                    }
                }
        });
        return;
    }
    const Rect tall{r.x, r.y - radius, r.w, r.h + 2 * radius};
    std::vector<uint8_t> half(static_cast<size_t>(tall.w) * tall.h * 4);
    rows(tall.h, [&](int y) {
        std::vector<uint8_t> line(static_cast<size_t>(r.w + 2 * radius)), best(line.size());
        std::vector<int> queue;
        for (size_t c = 0; c < 4; ++c) {
            for (size_t x = 0; x < line.size(); ++x) line[x] = in.at(r.x - radius + static_cast<int>(x), tall.y + y)[c];
            extreme(line, best, radius, most, queue);
            for (int x = 0; x < r.w; ++x) half[(static_cast<size_t>(y) * tall.w + x) * 4 + c] = best[static_cast<size_t>(x + radius)];
        }
    });
    rows(r.w, [&](int x) {
        std::vector<uint8_t> line(static_cast<size_t>(tall.h)), best(line.size());
        std::vector<int> queue;
        for (size_t c = 0; c < 4; ++c) {
            for (size_t y = 0; y < line.size(); ++y) line[y] = half[(y * tall.w + x) * 4 + c];
            extreme(line, best, radius, most, queue);
            for (int y = 0; y < r.h; ++y) out[(static_cast<size_t>(y) * r.w + x) * 4 + c] = best[static_cast<size_t>(y + radius)];
        }
    });
}

void radialBlur(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const float cx = r.x + static_cast<float>(f.number("x") / 100) * r.w - 0.5f, cy = r.y + static_cast<float>(f.number("y") / 100) * r.h - 0.5f;
    const float amount = static_cast<float>(f.number("amount"));
    const bool spin = f.word("method") == "spin", draft = f.word("quality") == "draft";
    const int most = draft ? 12 : f.word("quality") == "best" ? 512 : 48;
    rows(r.h, [&](int y) {
        for (int x = 0; x < r.w; ++x) {
            const float dx = r.x + x - cx, dy = r.y + y - cy, far = std::sqrt(dx * dx + dy * dy);
            const float arc = spin ? amount * 0.5f * kPi / 180 : amount / 200;  // the whole turn, or how much of the way in and out
            const int n = std::clamp(static_cast<int>(std::ceil(far * arc)) + 1, 1, most);
            const float shake = draft ? chance(r.x + x, r.y + y, f.seed) - 0.5f : 0.0f;
            Px s{};
            for (int i = 0; i < n; ++i) {
                const float k = n == 1 ? 0 : ((static_cast<float>(i) + shake) / static_cast<float>(n - 1) - 0.5f) * arc;
                const Point p = spin ? turned(dx, dy, k) : Point{dx * (1 + k), dy * (1 + k)};
                add(s, between(in, r, cx + p.x, cy + p.y, Edge::Repeat), 1.0f / static_cast<float>(n));
            }
            store(s, out.data() + (static_cast<size_t>(y) * r.w + x) * 4);
        }
    });
}

void waves(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const int n = whole(f.number("generators"));
    const auto pattern = static_cast<uint32_t>(f.number("pattern"));
    const float l0 = static_cast<float>(f.number("minLength")), l1 = std::max(l0, static_cast<float>(f.number("maxLength"))), h0 = static_cast<float>(f.number("minHeight")), h1 = std::max(h0, static_cast<float>(f.number("maxHeight")));
    const std::string_view shape = f.word("shape");
    const auto wave = [&](float t) {
        t -= std::floor(t);
        if (shape == "square") return t < 0.5f ? 1.0f : -1.0f;
        if (shape == "triangle") return 1 - 4 * std::fabs(t - 0.5f);
        return std::sin(2 * kPi * t);
    };
    // Sideways moves depend on the row alone and up and down ones on the column, so each is worked out once.
    const auto moves = [&](int size, float scale, uint32_t which) {
        std::vector<float> m(static_cast<size_t>(size));
        for (int g = 0; g < n; ++g) {
            const float length = l0 + (l1 - l0) * chance(g, 1, pattern + which), high = h0 + (h1 - h0) * chance(g, 2, pattern + which), start = chance(g, 3, pattern + which);
            for (int i = 0; i < size; ++i) m[static_cast<size_t>(i)] += wave(static_cast<float>(i) / length + start) * high * scale / static_cast<float>(n);
        }
        return m;
    };
    const auto dx = moves(r.h, static_cast<float>(f.number("across") / 100), 0), dy = moves(r.w, static_cast<float>(f.number("down") / 100), 5000);
    warp(in, r, out, f.word("outside") == "wrap" ? Edge::Wrap : Edge::Repeat, [&](float x, float y) -> Point {
        return {x + dx[static_cast<size_t>(static_cast<int>(y) - r.y)], y + dy[static_cast<size_t>(static_cast<int>(x) - r.x)]};
    });
}

void halftone(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    // A dot in every square of a turned grid: its size is how dark the channel is there. At its largest it reaches the
    // corners of the square, so black is solid.
    const float most = static_cast<float>(f.number("radius")), cell = most * std::numbers::sqrt2_v<float>;
    std::array<float, 3> c{}, s{};
    for (size_t i = 0; i < 3; ++i) {
        const float a = static_cast<float>(f.number(i == 0 ? "angle1" : i == 1 ? "angle2" : "angle3")) * kPi / 180;
        c[i] = std::cos(a);
        s[i] = std::sin(a);
    }
    std::vector<uint8_t> soft(static_cast<size_t>(r.w) * r.h * 4);
    boxBlur(in, r, std::max(1, static_cast<int>(cell / 2)), soft);
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        if (!p[3]) return;
        const float px = static_cast<float>(x - r.x), py = static_cast<float>(y - r.y);
        for (size_t k = 0; k < 3; ++k) {
            const float u = (px * c[k] + py * s[k]) / cell, v = (py * c[k] - px * s[k]) / cell;
            float ink = 0;
            for (int j = -1; j <= 1; ++j)  // the dots beside it may be large enough to reach it
                for (int i = -1; i <= 1; ++i) {
                    const float gu = std::floor(u) + 0.5f + static_cast<float>(i), gv = std::floor(v) + 0.5f + static_cast<float>(j);
                    const float qx = (gu * c[k] - gv * s[k]) * cell, qy = (gu * s[k] + gv * c[k]) * cell;
                    const int sx = std::clamp(static_cast<int>(std::lround(qx)), 0, r.w - 1), sy = std::clamp(static_cast<int>(std::lround(qy)), 0, r.h - 1);
                    const float dark = 1 - soft[(static_cast<size_t>(sy) * r.w + sx) * 4 + k] / 255.0f, size = cell * std::sqrt(dark / kPi) * (1 + 0.2533f * dark * dark * dark * dark);  // as much of the square as it is dark, and all of it at black
                    if (size > 0.3f) ink = std::max(ink, std::clamp(size - std::hypot(px - qx, py - qy) + 0.5f, 0.0f, 1.0f));
                }
            o[k] = to8(255 * (1 - ink));
        }
    });
}

void crystals(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out, bool dots) {
    const int cell = whole(f.number("cell"));
    const Strewn seeds{cell, f.seed};
    const int gx0 = floorDiv(r.x, cell) - 1, gy0 = floorDiv(r.y, cell) - 1, gw = floorDiv(r.right(), cell) + 2 - gx0, gh = floorDiv(r.bottom(), cell) + 2 - gy0;
    std::vector<uint32_t> of(static_cast<size_t>(r.w) * r.h);
    std::vector<float> far(dots ? of.size() : 0);
    rows(r.h, [&](int y) {
        for (int x = 0; x < r.w; ++x) {
            float d = 0;
            const auto g = seeds.nearest(r.x + x, r.y + y, d);
            const size_t i = static_cast<size_t>(y) * r.w + x;
            of[i] = static_cast<uint32_t>((g[1] - gy0) * gw + g[0] - gx0);
            if (dots) far[i] = d;
        }
    });
    std::vector<Sum> sums(static_cast<size_t>(gw) * gh);
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) gather(sums[of[static_cast<size_t>(y) * r.w + x]], in.at(r.x + x, r.y + y));
    const float size = static_cast<float>(cell) * 0.56f;
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        const size_t i = static_cast<size_t>(y - r.y) * r.w + (x - r.x);
        const Px c = mean(sums[of[i]]);
        if (!dots) { store(c, o); return; }
        if (!p[3]) return;
        // A dab of the colour there, a little lighter or darker than its neighbours, on the background colour.
        const float k = std::clamp(size - far[i] + 0.5f, 0.0f, 1.0f), shade = (static_cast<float>(mixed(of[i], 9, f.seed) >> 24) / 255.0f - 0.5f) * 24;
        for (size_t j = 0; j < 3; ++j) o[j] = to8(f.back[j] + ((c[3] > 0 ? c[j] * 255 / c[3] : 0) + shade - f.back[j]) * k);
    });
}

void mosaic(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const int cell = whole(f.number("cell")), down = (r.h + cell - 1) / cell;
    rows(down, [&](int row) {
        const int y0 = row * cell, y1 = std::min(r.h, y0 + cell);
        for (int x0 = 0; x0 < r.w; x0 += cell) {
            const int x1 = std::min(r.w, x0 + cell);
            Sum s;
            for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) gather(s, in.at(r.x + x, r.y + y));
            const Px c = mean(s);
            for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) store(c, out.data() + (static_cast<size_t>(y) * r.w + x) * 4);
        }
    });
}

void tiles(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const std::string_view fill = f.word("fill");
    each(in, r, out, [&](int, int, const uint8_t*, uint8_t* o) {
        if (fill == "same") return;
        for (size_t k = 0; k < 3; ++k) o[k] = fill == "inverse" ? static_cast<uint8_t>(255 - o[k]) : fill == "front" ? f.front[k] : f.back[k];
        if (fill != "inverse") o[3] = 255;
    });
    const int size = std::max(1, r.h / whole(f.number("count"))), far = whole(size * f.number("offset") / 100);
    for (int ty = 0; ty * size < r.h; ++ty)
        for (int tx = 0; tx * size < r.w; ++tx) {
            const int dx = whole((chance(tx, ty, f.seed) * 2 - 1) * static_cast<float>(far)), dy = whole((chance(tx, ty, f.seed + 9) * 2 - 1) * static_cast<float>(far));
            for (int y = ty * size; y < std::min(r.h, (ty + 1) * size); ++y)
                for (int x = tx * size; x < std::min(r.w, (tx + 1) * size); ++x)
                    if (x + dx >= 0 && x + dx < r.w && y + dy >= 0 && y + dy < r.h) std::copy_n(in.at(r.x + x, r.y + y), 4, out.data() + (static_cast<size_t>(y + dy) * r.w + x + dx) * 4);
        }
}

void wind(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const std::string_view how = f.word("method");
    const int way = f.word("from") == "right" ? -1 : 1;  // where it blows to
    rows(r.h, [&](int y) {
        uint8_t* line = out.data() + static_cast<size_t>(y) * r.w * 4;
        for (int x = 0; x < r.w; ++x) std::copy_n(in.at(r.x + x, r.y + y), 4, line + static_cast<size_t>(x) * 4);
        for (int i = 0; i < r.w; ++i) {
            const int x = way < 0 ? i : r.w - 1 - i;
            const uint8_t *p = in.at(r.x + x, r.y + y), *next = in.at(r.x + x + way, r.y + y);
            // It takes colour off the edges it blows over: from a pixel to a darker, or clearer, one.
            if (lum(p) * p[3] / 255 - lum(next) * next[3] / 255 < 24) continue;
            const float luck = chance(r.x + x, r.y + y, f.seed);
            const int length = how == "blast" ? 12 + static_cast<int>(luck * 60) : how == "stagger" ? static_cast<int>(luck * luck * 40) : static_cast<int>(luck * luck * 32);
            for (int k = 1; k <= length; ++k) {
                const int at = x + way * k;
                if (at < 0 || at >= r.w) break;
                const float fade = how == "blast" ? 0.9f * (1 - static_cast<float>(k) / static_cast<float>(length + 1) * 0.6f) : how == "stagger" ? (k % 7 < 4 ? 0.8f : 0.15f) : 1 - static_cast<float>(k) / static_cast<float>(length + 1);
                uint8_t* o = line + static_cast<size_t>(at) * 4;
                Px c{};
                add(c, load(o), 1 - fade);
                add(c, load(p), fade);
                if (c[0] + c[1] + c[2] + c[3] > o[3] * (o[0] + o[1] + o[2]) / 255.0f + o[3]) store(c, o);
            }
        }
    });
}

void mezzotint(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const std::string_view kind = f.word("kind");
    const bool lines = kind.ends_with("Lines"), strokes = kind.ends_with("Strokes");
    const int length = kind.starts_with("short") ? 10 : kind.starts_with("medium") ? 24 : 60;
    const int dot = kind == "coarseDots" ? 3 : kind == "grainyDots" ? 2 : 1;
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        if (!p[3]) return;
        for (size_t k = 0; k < 3; ++k) {
            const auto seed = f.seed + static_cast<uint32_t>(k) * 31;
            float t;
            if (lines || strokes) {  // the same chance along a line, which starts somewhere else in every row
                const int row = strokes ? y + x : y, along = strokes ? x - y : x;
                t = chance(floorDiv(along + static_cast<int>(chance(row, 0, seed) * static_cast<float>(length)), length), row, seed);
            } else {
                t = chance(floorDiv(x, dot), floorDiv(y, dot), seed);
                if (kind == "mediumDots") t = (t + chance(x + 1, y, seed)) / 2;
            }
            o[k] = p[k] > t * 254 ? 255 : 0;
        }
    });
}

void surface(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out, bool hard) {
    const auto t = static_cast<float>(f.number("threshold")) * (hard ? 2.55f : 2.5f);
    const std::string_view mode = hard ? f.word("mode") : std::string_view();
    if (mode == "edges" || mode == "overlay") {
        const bool alone = mode == "edges";
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (!p[3]) return;
            const bool edge = std::max({slope(in, x, y, 0), slope(in, x, y, 1), slope(in, x, y, 2)}) > t * 2;
            if (edge) o[0] = o[1] = o[2] = 255;
            else if (alone) o[0] = o[1] = o[2] = 0;
        });
        return;
    }
    // What is near in tone counts, less the further it is; what is further than the threshold does not.
    sliding(in, r, whole(f.number("radius")), out, [&](const Counts& c, const uint8_t* p) {
        std::array<float, 3> v{};
        for (size_t k = 0; k < 3; ++k) {
            const int lo = std::max(0, static_cast<int>(std::floor(p[k] - t))), hi = std::min(255, static_cast<int>(std::ceil(p[k] + t)));
            float sum = 0, all = 0;
            for (int i = lo; i <= hi; ++i) {
                const float w = hard ? 1.0f : std::max(0.0f, 1 - std::fabs(static_cast<float>(i - p[k])) / t);
                const float n = w * static_cast<float>(c.n[k][static_cast<size_t>(i)]);
                sum += n * static_cast<float>(i);
                all += n;
            }
            v[k] = all > 0 ? sum / all : p[k];
        }
        return v;
    });
}

std::vector<uint8_t> gaussian(const Source& in, const Rect& r, float radius) {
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

} // namespace

std::span<const FilterType> filterTypes() { return list(); }
const FilterType* filterType(std::string_view id) {
    const auto it = std::ranges::find(list(), id, &FilterType::id);
    return it == list().end() ? nullptr : &*it;
}
double Filter::number(std::string_view name) const {
    const FilterType* t = filterType(type);
    if (!t) return 0;
    const auto spec = std::ranges::find(t->values, name, &FilterValue::name);
    if (spec == t->values.end()) return 0;
    const auto it = numbers.find(name);
    return it == numbers.end() || !std::isfinite(it->second) ? spec->start : std::clamp(it->second, spec->min, spec->max);
}
std::string_view Filter::word(std::string_view name) const {
    const FilterType* t = filterType(type);
    if (!t) return {};
    const auto spec = std::ranges::find(t->values, name, &FilterValue::name);
    if (spec == t->values.end() || spec->choices.empty()) return {};
    const auto it = words.find(name);
    if (it != words.end())
        for (const auto& c : spec->choices) if (c.id == it->second) return c.id;
    return spec->choices.front().id;
}

const uint8_t* Source::at(int x, int y) const noexcept {
    x = std::clamp(x, have.x, have.right() - 1) - have.x;
    y = std::clamp(y, have.y, have.bottom() - 1) - have.y;
    return rgba.data() + (static_cast<size_t>(y) * have.w + x) * 4;
}

int filterReach(const Filter& f) {
    const auto n = [&](const char* k) { return static_cast<int>(std::ceil(f.number(k))); };
    const std::string& t = f.type;
    if (t == "box" || t == "smart" || t == "surface" || t == "dust" || t == "median" || t == "maximum" || t == "minimum") return n("radius") + 1;
    if (t == "motion") return n("distance") / 2 + 2;
    if (t == "emboss") return n("height") + 2;
    if (t == "crystallize" || t == "pointillize") return n("cell") * 2;
    if (t == "highPass" || t == "gaussian") return std::min(3000, n("radius") * 3 + 2);
    if (t == "halftone") return n("radius") * 2;
    if (t == "wind") return 72;
    if (t == "fragment") return 5;
    return 2;
}

void runFilter(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    if (r.empty() || in.have.empty() || out.size() < static_cast<size_t>(r.w) * r.h * 4) return;
    const std::string& t = f.type;
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    if (t == "average") {
        Sum s;
        for (int y = 0; y < r.h; ++y) for (int x = 0; x < r.w; ++x) if (const uint8_t* p = in.at(r.x + x, r.y + y); p[3]) gather(s, p);
        const Px c = mean(s);
        each(in, r, out, [&](int, int, const uint8_t* p, uint8_t* o) { if (p[3] && c[3] > 0) for (size_t k = 0; k < 3; ++k) o[k] = to8(c[k] * 255 / c[3]); });
    } else if (t == "gaussian") {
        std::ranges::copy(gaussian(in, r, n("radius")), out.begin());
    } else if (t == "box") {
        boxBlur(in, r, whole(n("radius")), out);
    } else if (t == "motion") {
        const float a = n("angle") * kPi / 180, dx = std::cos(a), dy = -std::sin(a), far = n("distance");
        const int count = std::clamp(static_cast<int>(std::ceil(far)) + 1, 2, 401);
        rows(r.h, [&](int y) {
            for (int x = 0; x < r.w; ++x) {
                Px s{};
                for (int i = 0; i < count; ++i) {
                    const float k = (static_cast<float>(i) / static_cast<float>(count - 1) - 0.5f) * far;
                    add(s, between(in, in.have, static_cast<float>(r.x + x) + dx * k, static_cast<float>(r.y + y) + dy * k, Edge::Repeat), 1.0f / static_cast<float>(count));
                }
                store(s, out.data() + (static_cast<size_t>(y) * r.w + x) * 4);
            }
        });
    } else if (t == "radial") {
        radialBlur(f, in, r, out);
    } else if (t == "smart" || t == "surface") {
        surface(f, in, r, out, t == "smart");
    } else if (t == "pinch") {
        const float k = n("amount") / 100;
        round(in, r, out, [&](float dx, float dy, float d) -> Point { const float by = std::pow(std::sin(kPi / 2 * d), -k); return {dx * by, dy * by}; });
    } else if (t == "polar") {
        const float hw = r.w / 2.0f, hh = r.h / 2.0f, cx = r.x + hw - 0.5f, cy = r.y + hh - 0.5f;
        // The top edge becomes the middle, and the left edge meets the right one straight up from it.
        if (f.word("way") == "toPolar") warp(in, r, out, Edge::Repeat, [&](float x, float y) -> Point {
            const float dx = (x - cx) / hw, dy = (y - cy) / hh;
            float a = std::atan2(-dx, -dy) / (2 * kPi);
            if (a < 0) a += 1;
            return {r.x + a * r.w - 0.5f, r.y + std::sqrt(dx * dx + dy * dy) * r.h - 0.5f};
        });
        else warp(in, r, out, Edge::Repeat, [&](float x, float y) -> Point {
            const float a = (x - r.x + 0.5f) / r.w * 2 * kPi, d = (y - r.y + 0.5f) / r.h;
            return {cx - std::sin(a) * d * hw, cy - std::cos(a) * d * hh};
        });
    } else if (t == "ripple") {
        const std::string_view size = f.word("size");
        const float length = size == "small" ? 7.0f : size == "medium" ? 15.0f : 38.0f, high = n("amount") / 100 * length * 0.11f;
        warp(in, r, out, Edge::Repeat, [&](float x, float y) -> Point {
            const float loose = smoothNoise(x / (length * 3), y / (length * 3), f.seed) * 6;
            return {x + high * std::sin(2 * kPi * (y + x * 0.35f) / length + loose), y + high * std::sin(2 * kPi * (x * 0.8f - y * 0.3f) / length + loose)};
        });
    } else if (t == "spherize") {
        const float k = n("amount") / 100;
        const auto bend = [&](float d) { const float a = std::fabs(d), to = k >= 0 ? 2 / kPi * std::asin(std::min(1.0f, a)) : std::sin(a * kPi / 2); return std::copysign(a + (to - a) * std::fabs(k), d); };
        const std::string_view mode = f.word("mode");
        if (mode == "normal") round(in, r, out, [&](float dx, float dy, float d) -> Point { const float by = bend(d) / d; return {dx * by, dy * by}; });
        else warp(in, r, out, Edge::Repeat, [&](float x, float y) -> Point {
            const float hw = r.w / 2.0f, hh = r.h / 2.0f, cx = r.x + hw - 0.5f, cy = r.y + hh - 0.5f;
            return mode == "across" ? Point{cx + bend((x - cx) / hw) * hw, y} : Point{x, cy + bend((y - cy) / hh) * hh};
        });
    } else if (t == "twirl") {
        const float a = n("angle") * kPi / 180, wide = static_cast<float>(r.w) / static_cast<float>(r.h);
        round(in, r, out, [&](float dx, float dy, float d) -> Point { const Point p = turned(dx * wide, dy, -a * (1 - d) * (1 - d)); return {p.x / wide, p.y}; });
    } else if (t == "wave") {
        waves(f, in, r, out);
    } else if (t == "zigzag") {
        const float k = n("amount") / 100, ridges = n("ridges");
        const std::string_view style = f.word("style");
        round(in, r, out, [&](float dx, float dy, float d) -> Point {
            const float w = std::sin(d * ridges * kPi) * k * (1 - d);
            if (style == "around") return turned(dx, dy, w * kPi / 4);
            if (style == "out") { const float by = 1 + w * 0.25f; return {dx * by, dy * by}; }
            return {dx + w * 0.12f, dy + w * 0.12f};
        });
    } else if (t == "addNoise") {
        const float k = n("amount") / 100 * 127.5f;
        const bool one = f.number("mono") >= 0.5, bell = f.word("spread") == "gaussian";
        const auto roll = [&](int x, int y, uint32_t c) {
            if (!bell) return (chance(x, y, f.seed + c) * 2 - 1) * k;
            return std::sqrt(-2 * std::log(std::max(1e-6f, chance(x, y, f.seed + c)))) * std::cos(2 * kPi * chance(x, y, f.seed + c + 50)) * k * 0.7f;
        };
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (!p[3]) return;
            const float same = one ? roll(x, y, 0) : 0;
            for (uint32_t c = 0; c < 3; ++c) o[c] = to8(p[c] + (one ? same : roll(x, y, c)));
        });
    } else if (t == "despeckle") {
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (!p[3] || std::max({slope(in, x, y, 0), slope(in, x, y, 1), slope(in, x, y, 2)}) > 90) return;  // an edge stays
            Px s{};
            for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) add(s, load(in.at(x + i, y + j)), 1.0f / 9);
            store(s, o);
            o[3] = p[3];
        });
    } else if (t == "dust" || t == "median") {
        const float least = t == "dust" ? n("threshold") : -1;
        sliding(in, r, whole(n("radius")), out, [&](const Counts& c, const uint8_t* p) {
            std::array<float, 3> m{middleOf(c.n[0], c.all), middleOf(c.n[1], c.all), middleOf(c.n[2], c.all)};
            if (std::max({std::fabs(m[0] - p[0]), std::fabs(m[1] - p[1]), std::fabs(m[2] - p[2])}) <= least) return std::array<float, 3>{float(p[0]), float(p[1]), float(p[2])};
            return m;
        });
    } else if (t == "halftone") {
        halftone(f, in, r, out);
    } else if (t == "crystallize" || t == "pointillize") {
        crystals(f, in, r, out, t == "pointillize");
    } else if (t == "facet") {
        // The calmest of the four corners round a pixel gives it its colour, so like colours close into patches.
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (!p[3]) return;
            float best = 1e30f;
            std::array<float, 3> take{};
            for (const auto& [sx, sy] : {std::pair{-2, -2}, {0, -2}, {-2, 0}, {0, 0}}) {
                std::array<float, 3> m{}, q{};
                for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) { const uint8_t* s = in.at(x + sx + i, y + sy + j); for (size_t c = 0; c < 3; ++c) { m[c] += s[c]; q[c] += float(s[c]) * s[c]; } }
                float loose = 0;
                for (size_t c = 0; c < 3; ++c) { m[c] /= 9; loose += q[c] / 9 - m[c] * m[c]; }
                if (loose < best) { best = loose; take = m; }
            }
            for (size_t c = 0; c < 3; ++c) o[c] = to8(take[c]);
        });
    } else if (t == "fragment") {
        each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
            Px s{};
            for (const auto& [dx, dy] : {std::pair{-4, -4}, {4, -4}, {-4, 4}, {4, 4}}) add(s, load(in.at(x + dx, y + dy)), 0.25f);
            store(s, o);
        });
    } else if (t == "mezzotint") {
        mezzotint(f, in, r, out);
    } else if (t == "mosaic") {
        mosaic(f, in, r, out);
    } else if (t == "clouds" || t == "differenceClouds") {
        const bool difference = t == "differenceClouds";
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            const float v = cloud(static_cast<float>(x), static_cast<float>(y), f.seed);
            for (size_t k = 0; k < 3; ++k) { const float c = f.front[k] + (float(f.back[k]) - f.front[k]) * v; o[k] = to8(difference ? std::fabs(p[k] - c) : c); }
            if (!difference) o[3] = 255;
        });
    } else if (t == "fibers") {
        const float long_ = 3 + (64 - n("variance")) * 1.6f, hard = 0.6f + n("strength") / 10;
        const auto seed = static_cast<uint32_t>(n("pattern"));
        each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
            const float fx = static_cast<float>(x), fy = static_cast<float>(y);
            float v = smoothNoise(fx * 0.9f, fy / long_, seed) * 0.4f + smoothNoise(fx * 0.4f, fy / (long_ * 1.7f), seed + 7) * 0.35f + smoothNoise(fx * 0.12f, fy / (long_ * 3), seed + 13) * 0.25f;
            v = std::clamp((v - 0.5f) * 2 * hard + 0.5f, 0.0f, 1.0f);
            for (size_t k = 0; k < 3; ++k) o[k] = to8(f.front[k] + (float(f.back[k]) - f.front[k]) * v);
            o[3] = 255;
        });
    } else if (t == "sharpenEdges") {
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            const float edge = std::max({slope(in, x, y, 0), slope(in, x, y, 1), slope(in, x, y, 2)});
            const float k = std::clamp((edge - 60) / 120, 0.0f, 1.0f);
            if (!p[3] || k <= 0) return;
            Px s{};
            for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) add(s, load(in.at(x + i, y + j)), 1.0f / 9);
            if (s[3] > 1) for (size_t c = 0; c < 3; ++c) o[c] = to8(p[c] + (p[c] - s[c] * 255 / s[3]) * k);
        });
    } else if (t == "diffuse") {
        const std::string_view mode = f.word("mode");
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (mode == "anisotropic") {  // along the way in which it changes least
                float best = 1e30f;
                std::array<int, 2> way{1, 0};
                for (const auto& [dx, dy] : {std::pair{1, 0}, {0, 1}, {1, 1}, {1, -1}}) {
                    const uint8_t *a = in.at(x + dx, y + dy), *b = in.at(x - dx, y - dy);
                    float d = 0;
                    for (size_t c = 0; c < 3; ++c) d += std::fabs(float(a[c]) - p[c]) + std::fabs(float(b[c]) - p[c]);
                    if (d < best) { best = d; way = {dx, dy}; }
                }
                Px s{};
                for (int i = -2; i <= 2; ++i) add(s, load(in.at(x + way[0] * i, y + way[1] * i)), 0.2f);
                store(s, o);
                return;
            }
            const uint8_t* q = in.at(x + static_cast<int>(chance(x, y, f.seed) * 2.999f) - 1, y + static_cast<int>(chance(x, y, f.seed + 3) * 2.999f) - 1);
            if (mode == "normal" || (mode == "darken" ? lum(q) < lum(p) : lum(q) > lum(p))) std::copy_n(q, 4, o);
        });
    } else if (t == "emboss") {
        const float a = n("angle") * kPi / 180, far = n("height") / 2, dx = std::cos(a) * far, dy = -std::sin(a) * far, k = n("amount") / 200;
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (!p[3]) return;
            const Px toward = between(in, in.have, static_cast<float>(x) + dx, static_cast<float>(y) + dy, Edge::Repeat), away = between(in, in.have, static_cast<float>(x) - dx, static_cast<float>(y) - dy, Edge::Repeat);
            for (size_t c = 0; c < 3; ++c) o[c] = to8(128 + (away[c] - toward[c]) * k);
        });
    } else if (t == "findEdges") {
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) { if (p[3]) for (size_t c = 0; c < 3; ++c) o[c] = to8(255 - slope(in, x, y, c)); });
    } else if (t == "solarize") {
        each(in, r, out, [&](int, int, const uint8_t* p, uint8_t* o) { for (size_t c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::min<int>(p[c], 255 - p[c])); });
    } else if (t == "tiles") {
        tiles(f, in, r, out);
    } else if (t == "contour") {
        const int level = whole(n("level"));
        const bool upper = f.word("edge") == "upper";
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            if (!p[3]) return;
            for (size_t c = 0; c < 3; ++c) {
                const bool high = p[c] >= level;
                bool line = false;
                if (high == upper) for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) line = line || (in.at(x + dx, y + dy)[c] >= level) != high;
                o[c] = line ? 0 : 255;
            }
        });
    } else if (t == "wind") {
        wind(f, in, r, out);
    } else if (t == "highPass") {
        const std::vector<uint8_t> soft = gaussian(in, r, n("radius"));
        each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
            const uint8_t* s = soft.data() + (static_cast<size_t>(y - r.y) * r.w + (x - r.x)) * 4;
            for (size_t c = 0; c < 3; ++c) o[c] = to8(128.0f + p[c] - s[c]);
        });
    } else if (t == "maximum" || t == "minimum") {
        extremes(in, r, whole(n("radius")), t == "maximum", f.word("keep") == "round", out);
    } else if (t == "offset") {
        const int dx = whole(n("across")), dy = whole(n("down"));
        const std::string_view rest = f.word("outside");
        each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
            const int sx = x - dx, sy = y - dy;
            if (rest == "clear" && (sx < r.x || sx >= r.right() || sy < r.y || sy >= r.bottom())) { std::fill_n(o, 4, uint8_t{0}); return; }
            const Edge e = rest == "wrap" ? Edge::Wrap : Edge::Repeat;
            std::copy_n(in.at(kept(sx, r.x, r.w, e), kept(sy, r.y, r.h, e)), 4, o);
        });
    }
}

} // namespace qd::photo

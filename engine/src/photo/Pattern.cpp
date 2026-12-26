#include "qd/photo/Pattern.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#ifndef __wasm__
#include <mutex>
#endif
#include <numbers>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {
#ifdef __wasm__  // the browser's build has one thread, and a library without locks
struct Lock { explicit Lock(int&) {} };
int g_mutex = 0;
#else
using Lock = std::lock_guard<std::mutex>;
std::mutex g_mutex;
#endif
// The ones the program comes with, drawn here: nobody's pictures, and nothing to install.
std::vector<PatternPtr> ours() {
    std::vector<PatternPtr> list;
    const auto add = [&](const char* id, const char* name, int w, int h, auto&& at) {  // at: how dark a pixel is, 0..1
        auto p = std::make_shared<Pattern>(Pattern{std::string("effectdraft-") + id, name, w, h, {}});
        p->rgba.reserve(static_cast<size_t>(w) * h * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const auto v = static_cast<uint8_t>(std::lround(255 * (1 - std::clamp(at(x, y), 0.0, 1.0))));
                p->rgba.insert(p->rgba.end(), {v, v, v, 255});
            }
        list.push_back(std::move(p));
    };
    const auto noise = [](int x, int y) { uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return static_cast<double>((h ^ (h >> 16)) & 0xffffu) / 65535; };
    add("checks", "Checks", 32, 32, [](int x, int y) { return (x < 16) == (y < 16) ? 0.75 : 0.25; });
    add("dots", "Dots", 24, 24, [](int x, int y) { return 6.5 - std::hypot(x - 11.5, y - 11.5); });
    add("stripes", "Diagonal Stripes", 24, 24, [](int x, int y) { return (x + y) % 24 < 12 ? 0.7 : 0.15; });
    add("grid", "Grid", 32, 32, [](int x, int y) { return x == 0 || y == 0 ? 0.8 : 0.0; });
    add("bricks", "Bricks", 48, 24, [](int x, int y) { return y % 12 == 0 || (x + (y / 12) * 24) % 48 == 0 ? 0.1 : 0.6; });
    add("weave", "Weave", 16, 16, [](int x, int y) { return ((x / 8 + y / 8) % 2 ? 0.25 : 0.5) + 0.25 * std::fabs(((x / 8 + y / 8) % 2 ? x % 8 : y % 8) - 3.5) / 3.5; });
    add("paper", "Paper", 128, 128, [&](int x, int y) { double v = 0; for (int k = 0; k < 4; ++k) v += noise((x >> k) % (128 >> k), (y >> k) % (128 >> k)) / 4; return 0.15 + 0.4 * v; });
    add("grain", "Fine Grain", 128, 128, [&](int x, int y) { return 0.2 + 0.5 * noise(x, y); });
    return list;
}
std::vector<PatternPtr>& all() { static std::vector<PatternPtr> list = ours(); return list; }

// The pixels along one side that make each pixel of the result, and how much each counts.
int blockOf(double scale) {
    int b = 1;
    while (scale * b * 2 <= 1.0 + 1e-9 && b < 4096) b *= 2;
    return b;
}
std::vector<std::vector<std::pair<int, float>>> taps(int size, int origin, int count, double anchor, double scale) {
    const int block = blockOf(scale);
    std::vector<std::vector<std::pair<int, float>>> out(static_cast<size_t>(count));
    const auto wrapped = [&](double v) { const auto i = static_cast<int64_t>(v) % size; return static_cast<int>(i < 0 ? i + size : i); };
    const double period = static_cast<double>(size) * block;  // blocks need not divide the tile
    for (int i = 0; i < count; ++i) {
        double at = std::fmod((origin + i - anchor) / scale, period);
        if (at < 0) at += period;
        const double first = std::floor(at / block), weight = at / block - first;
        for (int k = 0; k < 2; ++k) {
            const double w = k ? weight : 1 - weight;
            if (w <= 1e-6) continue;
            for (int n = 0; n < block; ++n) out[static_cast<size_t>(i)].emplace_back(wrapped((first + k) * block + n), static_cast<float>(w / block));
        }
    }
    return out;
}
} // namespace

void keepPattern(PatternPtr p) {
    if (!p || p->id.empty() || p->width < 1 || p->height < 1 || p->rgba.size() != static_cast<size_t>(p->width) * p->height * 4) return;
    const Lock lock(g_mutex);
    if (std::ranges::none_of(all(), [&](const PatternPtr& q) { return q->id == p->id; })) all().push_back(std::move(p));
}
PatternPtr patternOf(std::string_view id) {
    const Lock lock(g_mutex);
    const auto it = std::ranges::find_if(all(), [&](const PatternPtr& q) { return q->id == id; });
    return it == all().end() ? nullptr : *it;
}
std::vector<PatternPtr> knownPatterns() {
    const Lock lock(g_mutex);
    return all();
}

Raster tiled(const Pattern& p, const Rect& area, double x, double y, float scaled, float angle) {
    Raster out(4);
    if (area.empty() || p.rgba.empty()) return out;
    const double scale = std::max(0.01, static_cast<double>(scaled));
    if (scale == 1.0) { x = std::floor(x + 0.5); y = std::floor(y + 0.5); }
    std::vector<uint8_t> px(static_cast<size_t>(area.w) * area.h * 4);
    const auto put = [](uint8_t* o, const std::array<float, 4>& v) {  // colours come weighted by their opacity
        o[3] = static_cast<uint8_t>(std::clamp(v[3], 0.0f, 255.0f) + 0.5f);
        for (size_t c = 0; c < 3; ++c) o[c] = v[3] > 0 ? static_cast<uint8_t>(std::clamp(v[c] / v[3] * 255, 0.0f, 255.0f) + 0.5f) : 0;
    };
    const auto pixel = [&](int tx, int ty) { return p.rgba.data() + (static_cast<size_t>(ty) * p.width + tx) * 4; };
    angle = std::fmod(angle, 360.0f);
    if (angle == 0) {
        const auto across = taps(p.width, area.x, area.w, x, scale), down = taps(p.height, area.y, area.h, y, scale);
        // Every row of the tile stretched along first, then the rows mixed.
        std::vector<std::array<float, 4>> wide(static_cast<size_t>(area.w) * p.height);
        JobSystem::instance().parallelFor(0, static_cast<size_t>(p.height), 8, [&](size_t from, size_t to) {
            for (size_t ty = from; ty < to; ++ty)
                for (size_t i = 0; i < across.size(); ++i) {
                    std::array<float, 4> v{};
                    for (const auto& [tx, w] : across[i]) {
                        const uint8_t* s = pixel(tx, static_cast<int>(ty));
                        const float a = s[3] * w;
                        for (size_t c = 0; c < 3; ++c) v[c] += s[c] * a / 255;
                        v[3] += a;
                    }
                    wide[ty * across.size() + i] = v;
                }
        });
        JobSystem::instance().parallelFor(0, static_cast<size_t>(area.h), 8, [&](size_t from, size_t to) {
            for (size_t j = from; j < to; ++j)
                for (size_t i = 0; i < across.size(); ++i) {
                    std::array<float, 4> v{};
                    for (const auto& [ty, w] : down[j]) { const auto& s = wide[static_cast<size_t>(ty) * across.size() + i]; for (size_t c = 0; c < 4; ++c) v[c] += s[c] * w; }
                    put(px.data() + (j * across.size() + i) * 4, v);
                }
        });
    } else {
        const double t = angle * std::numbers::pi / 180;
        const bool square = std::fmod(angle, 90.0f) == 0;
        const double c = square ? std::round(std::cos(t)) : std::cos(t), s = square ? std::round(std::sin(t)) : std::sin(t);
        const int block = blockOf(scale);
        const auto read = [&](double u, double v, std::array<float, 4>& into, float w) {
            const double fu = std::floor(u), fv = std::floor(v);
            const auto wrap = [](double k, int size) { const auto i = static_cast<int64_t>(k) % size; return static_cast<int>(i < 0 ? i + size : i); };
            const auto du = static_cast<float>(u - fu), dv = static_cast<float>(v - fv);
            for (int k = 0; k < 4; ++k) {
                const float m = w * (k & 1 ? du : 1 - du) * (k & 2 ? dv : 1 - dv);
                if (m <= 0) continue;
                const uint8_t* q = pixel(wrap(fu + (k & 1), p.width), wrap(fv + (k >> 1), p.height));
                for (size_t n = 0; n < 3; ++n) into[n] += q[n] * q[3] * m / 255;
                into[3] += q[3] * m;
            }
        };
        JobSystem::instance().parallelFor(0, static_cast<size_t>(area.h), 8, [&](size_t from, size_t to) {
            for (size_t j = from; j < to; ++j)
                for (int i = 0; i < area.w; ++i) {
                    const double X = area.x + i + 0.5 - x, Y = area.y + static_cast<double>(j) + 0.5 - y;
                    const double u = (c * X - s * Y) / scale - 0.5, v = (s * X + c * Y) / scale - 0.5;
                    std::array<float, 4> sum{};
                    for (int b = 0; b < block; ++b) for (int a = 0; a < block; ++a) read(u + a - (block - 1) / 2.0, v + b - (block - 1) / 2.0, sum, 1.0f / static_cast<float>(block * block));
                    put(px.data() + (j * static_cast<size_t>(area.w) + i) * 4, sum);
                }
        });
    }
    out.write(area, px.data());
    return out;
}

} // namespace qd::photo

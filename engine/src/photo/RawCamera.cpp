// From the numbers of a sensor to a picture: black and white, the colours between, the light, and the look. The colours
// of a camera whose file does not say how it sees are learnt from the small picture the camera itself put in the file.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/core/Result.h"
#include "qd/photo/Files.h"
#include "qd/photo/Raster.h"
#include "qd/photo/RawFile.h"

namespace qd::photo {
namespace {
using M3 = std::array<float, 9>;
using V3 = std::array<float, 3>;

template <typename Fn>
void rows(int h, Fn&& fn) { JobSystem::instance().parallelFor(0, static_cast<size_t>(std::max(0, h)), 8, [&](size_t a, size_t b) { for (size_t y = a; y < b; ++y) fn(static_cast<int>(y)); }); }
float linear(float v) { return v <= 0 ? 0 : v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float encoded(float v) { return v <= 0 ? 0 : v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }
float smooth(float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
V3 mul(const M3& m, const V3& v) { return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]}; }
M3 mul(const M3& a, const M3& b) { M3 o{}; for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) for (size_t k = 0; k < 3; ++k) o[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j]; return o; }
std::optional<M3> inverse(const M3& m) {
    const float a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6], d = m[0] * a + m[1] * b + m[2] * c;
    if (std::fabs(d) < 1e-6f) return std::nullopt;
    return M3{a / d, (m[2] * m[7] - m[1] * m[8]) / d, (m[1] * m[5] - m[2] * m[4]) / d, b / d, (m[0] * m[8] - m[2] * m[6]) / d, (m[2] * m[3] - m[0] * m[5]) / d, c / d, (m[1] * m[6] - m[0] * m[7]) / d, (m[0] * m[4] - m[1] * m[3]) / d};
}
constexpr M3 kToXyz{0.4124564f, 0.3575761f, 0.1804375f, 0.2126729f, 0.7151522f, 0.0721750f, 0.0193339f, 0.1191920f, 0.9503041f};  // sRGB, D65
// A sensor like most of them, balanced, to sRGB: for a file that says nothing and holds no picture to learn from.
constexpr M3 kUsual{1.62f, -0.50f, -0.12f, -0.18f, 1.50f, -0.32f, 0.02f, -0.46f, 1.44f};

// ---- the look of film: points of light as it was, and as it is on the page
struct Look { std::vector<std::pair<float, float>> at; };  // both linear, rising
float lookAt(const Look& l, float v) {
    if (v <= l.at.front().first) return l.at.front().second * (l.at.front().first > 0 ? v / l.at.front().first : 1);
    const auto it = std::ranges::upper_bound(l.at, v, {}, &std::pair<float, float>::first);
    if (it == l.at.end()) return l.at.back().second;
    const auto& [x1, y1] = *it;
    const auto& [x0, y0] = *(it - 1);
    return y0 + (y1 - y0) * (v - x0) / std::max(1e-9f, x1 - x0);
}
Look usualLook() {  // lifted by most of a stop, a soft foot and a long shoulder
    Look l;
    for (int i = 0; i <= 200; ++i) {
        const float e = static_cast<float>(i) / 100, v = linear(e), x = v * 1.75f;
        const float t = x <= 0.18f ? x * std::pow(x / 0.18f, 0.12f) : 0.18f + (1 - 0.18f) * (1 - std::exp(-(x - 0.18f) / 0.62f)) / (1 - std::exp(-(1.75f * 1.25f - 0.18f) / 0.62f));
        l.at.emplace_back(v, std::min(1.0f, t));
    }
    return l;
}
std::vector<float> bendOf(const Look& l) {
    std::vector<float> t(4097);
    for (size_t i = 0; i < t.size(); ++i) t[i] = std::clamp(encoded(lookAt(l, linear(static_cast<float>(i) / 4096 * kRawTop))), 0.0f, 1.0f);
    for (size_t i = 1; i < t.size(); ++i) t[i] = std::max(t[i], t[i - 1]);
    return t;
}

// ---- learnt from what the camera made
struct Learnt { M3 to; Look look; V3 balance; float off = 0; };  // how far it is from what the camera made
struct Pair { V3 raw, made; };
std::vector<Pair> pairsOf(const SensorPicture& p, const SeenSmall& s) {
    // The camera's picture may be cut to another shape; then it is the middle.
    const double k = std::min(static_cast<double>(p.seen.w) / s.w, static_cast<double>(p.seen.h) / s.h), cw = s.w * k, ch = s.h * k, x0 = p.seen.x + (p.seen.w - cw) / 2, y0 = p.seen.y + (p.seen.h - ch) / 2;
    const int gw = 96, gh = std::max(8, static_cast<int>(std::lround(96.0 * s.h / s.w)));
    std::vector<Pair> all(static_cast<size_t>(gw) * gh);
    std::vector<uint8_t> good(all.size(), 0);
    rows(gh, [&](int gy) {
        for (int gx = 0; gx < gw; ++gx) {
            Pair q{};
            V3 n{};
            bool full = false;
            const int ax = static_cast<int>(x0 + cw * gx / gw), bx = static_cast<int>(x0 + cw * (gx + 1) / gw), ay = static_cast<int>(y0 + ch * gy / gh), by = static_cast<int>(y0 + ch * (gy + 1) / gh);
            for (int y = ay; y < by; ++y) for (int x = ax; x < bx; ++x) {
                const size_t at = static_cast<size_t>(y) * p.w + x, c4 = static_cast<size_t>(y % 2 * 2 + x % 2);
                if (p.planes == 3) for (size_t c = 0; c < 3; ++c) { q.raw[c] += (static_cast<float>(p.px[at * 3 + c]) - p.black[0]) / (p.white - p.black[0]); ++n[c]; }
                else { const float v = (static_cast<float>(p.px[at]) - p.black[c4]) / (p.white - p.black[c4]); full = full || v > 0.97f; q.raw[p.colours[c4]] += v; ++n[p.colours[c4]]; }
            }
            for (size_t c = 0; c < 3; ++c) q.raw[c] = n[c] > 0 ? std::max(0.0f, q.raw[c] / n[c]) : 0;
            float m = 0;
            int least = 255, most = 0;
            for (int y = s.h * gy / gh; y < s.h * (gy + 1) / gh; ++y) for (int x = s.w * gx / gw; x < s.w * (gx + 1) / gw; ++x) { const uint8_t* o = s.rgba.data() + (static_cast<size_t>(y) * s.w + x) * 4; for (size_t c = 0; c < 3; ++c) { q.made[c] += linear(o[c] / 255.0f); most = std::max<int>(most, o[c]); } least = std::min({least, static_cast<int>(o[0]), static_cast<int>(o[1]), static_cast<int>(o[2])}); ++m; }
            for (float& v : q.made) v /= std::max(1.0f, m);
            all[static_cast<size_t>(gy) * gw + gx] = q;
            good[static_cast<size_t>(gy) * gw + gx] = !full && most < 252 && most > 6;
        }
    });
    std::vector<Pair> kept;
    for (size_t i = 0; i < all.size(); ++i) if (good[i]) kept.push_back(all[i]);
    return kept;
}
std::optional<Learnt> learn(const SensorPicture& p, const SeenSmall& s, std::optional<M3> known) {
    if (s.w < 100 || s.h < 60) return std::nullopt;
    std::vector<Pair> all = pairsOf(p, s);
    if (all.size() < 300) return std::nullopt;
    Learnt out;
    out.balance = p.balance;
    if (out.balance[0] <= 0) {  // what grey was: in the camera's picture its three colours are alike
        double r = 0, g = 0, b = 0;
        for (const Pair& q : all) { const float hi = std::max({q.made[0], q.made[1], q.made[2]}), lo = std::min({q.made[0], q.made[1], q.made[2]}); const double k = std::pow(lo / std::max(1e-4f, hi), 6.0); r += q.raw[0] * k; g += q.raw[1] * k; b += q.raw[2] * k; }
        if (r <= 0 || b <= 0) return std::nullopt;
        out.balance = {static_cast<float>(std::clamp(g / r, 0.3, 8.0)), 1, static_cast<float>(std::clamp(g / b, 0.3, 8.0))};
    }
    double colour = 0;
    for (Pair& q : all) { for (size_t c = 0; c < 3; ++c) q.raw[c] *= out.balance[c]; const float hi = std::max({q.made[0], q.made[1], q.made[2]}); colour += (hi - std::min({q.made[0], q.made[1], q.made[2]})) / std::max(1e-4f, hi); }
    const bool grey = colour / static_cast<double>(all.size()) < 0.02;  // it was set to black and white: that says nothing of colours
    out.to = known.value_or(kUsual);
    constexpr size_t kBins = 48;
    std::vector<float> dots;
    for (int turn = 0; turn < (known || grey ? 1 : 10); ++turn) {
        // The bend, with these colours: how light each came out, by how light it was.
        dots.clear();
        for (const Pair& q : all) { const V3 v = mul(out.to, q.raw); for (size_t c = 0; c < 3; ++c) if (v[c] > 1e-4f) dots.push_back(v[c]); }
        std::ranges::sort(dots);
        out.look.at.clear();
        // As many as are lighter in one as in the other, for a lens that is straightened moves what is where.
        std::vector<float> light;
        for (const Pair& q : all) { const V3 v = mul(out.to, q.raw); for (size_t c = 0; c < 3; ++c) if (v[c] > 1e-4f) light.push_back(q.made[c]); }
        std::ranges::sort(light);
        for (size_t b = 0; b < kBins; ++b) {
            const size_t i = dots.size() * b / kBins, e = dots.size() * (b + 1) / kBins;
            if (i >= e) continue;
            double x = 0, y = 0;
            for (size_t k = i; k < e; ++k) { x += dots[k]; y += light[k]; }
            out.look.at.emplace_back(static_cast<float>(x / static_cast<double>(e - i)), static_cast<float>(y / static_cast<double>(e - i)));
        }
        for (size_t i = 1; i < out.look.at.size(); ++i) out.look.at[i].second = std::max(out.look.at[i].second, out.look.at[i - 1].second + 1e-5f);
        if (known || grey) break;
        // And the colours, with this bend taken off again. A grey stays grey: each row comes to one.
        const auto back = [&](float y) {
            const auto& l = out.look.at;
            const auto it = std::ranges::lower_bound(l, y, {}, &std::pair<float, float>::second);
            if (it == l.begin()) return l.front().first * y / std::max(1e-6f, l.front().second);
            if (it == l.end()) return l.back().first * (1 + (y - l.back().second));
            const auto a = *(it - 1);
            return a.first + (it->first - a.first) * (y - a.second) / std::max(1e-9f, it->second - a.second);
        };
        for (size_t c = 0; c < 3; ++c) {
            // Two unknowns, how much of the other two colours: least squares, held a little to what is usual.
            const size_t o1 = (c + 1) % 3, o2 = (c + 2) % 3;
            double a11 = 0, a12 = 0, a22 = 0, b1 = 0, b2 = 0;
            for (const Pair& q : all) {
                if (q.made[c] > 0.85f || q.made[c] < 0.002f) continue;
                const double t = back(q.made[c]) - q.raw[c], u = q.raw[o1] - q.raw[c], v = q.raw[o2] - q.raw[c], w = 1 / (0.03 + q.raw[c]) / (0.03 + q.raw[c]);
                a11 += w * u * u; a12 += w * u * v; a22 += w * v * v; b1 += w * u * t; b2 += w * v * t;
            }
            const double hold = 0.25 * static_cast<double>(all.size());
            a11 += hold; a22 += hold; b1 += hold * kUsual[c * 3 + o1]; b2 += hold * kUsual[c * 3 + o2];
            const double d = a11 * a22 - a12 * a12;
            if (std::fabs(d) < 1e-9) continue;
            const double k1 = std::clamp((b1 * a22 - b2 * a12) / d, kUsual[c * 3 + o1] - 0.3, kUsual[c * 3 + o1] + 0.3), k2 = std::clamp((b2 * a11 - b1 * a12) / d, kUsual[c * 3 + o2] - 0.3, kUsual[c * 3 + o2] + 0.3);
            out.to[c * 3 + o1] = static_cast<float>(k1); out.to[c * 3 + o2] = static_cast<float>(k2); out.to[c * 3 + c] = static_cast<float>(1 - k1 - k2);
        }
    }
    for (const Pair& q : all) { const V3 v = mul(out.to, q.raw); for (size_t c = 0; c < 3; ++c) out.off += std::fabs(encoded(lookAt(out.look, v[c])) - encoded(q.made[c])); }
    out.off /= static_cast<float>(all.size() * 3);
    // Past the lightest place that was not full: on to white, as it was going.
    auto& l = out.look.at;
    std::vector<std::pair<float, float>> even;
    for (size_t i = 0; i < l.size(); ++i) { float y = 0, n = 0; for (int d = -2; d <= 2; ++d) if (const auto j = static_cast<std::ptrdiff_t>(i) + d; j >= 0 && j < static_cast<std::ptrdiff_t>(l.size())) { const float w = 3.0f - static_cast<float>(std::abs(d)); y += w * l[static_cast<size_t>(j)].second / std::max(1e-5f, l[static_cast<size_t>(j)].first); n += w; } even.emplace_back(l[i].first, l[i].first * y / n); }
    for (size_t i = 1; i < even.size(); ++i) even[i].second = std::max(even[i].second, even[i - 1].second);
    l = std::move(even);
    if (l.size() < 8) return std::nullopt;
    const Look usual = usualLook();
    const auto [ex, ey] = l.back();
    // The usual look, shifted so that it goes through the last point.
    float lo = 0.2f, hi = 8;
    for (int i = 0; i < 40; ++i) { const float m = (lo + hi) / 2; if (lookAt(usual, ex * m) < ey) lo = m; else hi = m; }
    for (float x = ex * 1.1f; x < 5; x *= 1.1f) l.emplace_back(x, std::max(l.back().second, lookAt(usual, x * lo)));
    return out;
}

// ---- the two colours that each pixel lacks
struct Plane { int w = 0, h = 0; std::vector<float> v; float at(int x, int y) const { return v[static_cast<size_t>(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; } };
float middle9(std::array<float, 9>& a) {  // the fewest swaps that find the middle of nine
    const auto s = [&](size_t i, size_t j) { const float lo = std::min(a[i], a[j]); a[j] = std::max(a[i], a[j]); a[i] = lo; };
    s(1, 2); s(4, 5); s(7, 8); s(0, 1); s(3, 4); s(6, 7); s(1, 2); s(4, 5); s(7, 8); s(0, 3); s(5, 8); s(4, 7); s(3, 6); s(1, 4); s(2, 5); s(4, 7); s(4, 2); s(6, 4); s(4, 2);
    return a[4];
}
// `cell` reads the balanced number of a pixel of what is seen, mirrored outside; `colour` says which it is.
void between(const SensorPicture& p, const V3& balance, Plane& red, Plane& green, Plane& blue) {
    const int w = p.seen.w, h = p.seen.h, ox = p.seen.x, oy = p.seen.y;
    const auto colour = [&](int x, int y) { return p.colours[static_cast<size_t>(((y + oy) & 1) * 2 + ((x + ox) & 1))]; };
    Plane cell{w, h, std::vector<float>(static_cast<size_t>(w) * h)};
    rows(h, [&](int y) { for (int x = 0; x < w; ++x) { const auto c4 = static_cast<size_t>(((y + oy) & 1) * 2 + ((x + ox) & 1)); cell.v[static_cast<size_t>(y) * w + x] = (static_cast<float>(p.px[static_cast<size_t>(y + oy) * p.w + x + ox]) - p.black[c4]) / (p.white - p.black[c4]) * balance[p.colours[c4]]; } });
    const auto fold = [](int i, int n) { return i < 0 ? -i : i >= n ? 2 * n - 2 - i : i; };
    const auto at = [&](int x, int y) { return cell.v[static_cast<size_t>(fold(y, h)) * w + fold(x, w)]; };
    // Green first, along whichever way the picture changes less.
    green = {w, h, std::vector<float>(cell.v.size())};
    rows(h, [&](int y) {
        const bool edgeY = y < 4 || y >= h - 4;
        const auto cross = [&](int x, auto&& g) {
            const float c = g(x, y), l = g(x - 1, y), r = g(x + 1, y), u = g(x, y - 1), d = g(x, y + 1), across = 2 * c - g(x - 2, y) - g(x + 2, y), down = 2 * c - g(x, y - 2) - g(x, y + 2);
            const float dx = std::fabs(l - r) + std::fabs(across) + 0.5f * (std::fabs(g(x - 1, y - 1) - g(x + 1, y - 1)) + std::fabs(g(x - 1, y + 1) - g(x + 1, y + 1))) + 0.5f * (std::fabs(l - g(x - 3, y)) + std::fabs(r - g(x + 3, y)));
            const float dy = std::fabs(u - d) + std::fabs(down) + 0.5f * (std::fabs(g(x - 1, y - 1) - g(x - 1, y + 1)) + std::fabs(g(x + 1, y - 1) - g(x + 1, y + 1))) + 0.5f * (std::fabs(u - g(x, y - 3)) + std::fabs(d - g(x, y + 3)));
            const auto held = [](float v, float a, float b) { const float lo = std::min(a, b), hi = std::max(a, b), room = (hi - lo) * 0.5f + 0.004f + hi * 0.06f; return std::clamp(v, lo - room, hi + room); };
            const float gx = held((l + r) / 2 + across / 4, l, r), gy = held((u + d) / 2 + down / 4, u, d);
            const float ax = dx * dx * dx * dx + 1e-12f, ay = dy * dy * dy * dy + 1e-12f;
            return (gx * ay + gy * ax) / (ax + ay);
        };
        float* o = green.v.data() + static_cast<size_t>(y) * w;
        const float* c = cell.v.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            if (colour(x, y) == 1) { o[x] = c[x]; continue; }
            o[x] = edgeY || x < 4 || x >= w - 4 ? cross(x, at) : cross(x, [&](int i, int j) { return cell.v[static_cast<size_t>(j) * w + i]; });
        }
    });
    // Then how far red and blue are from it, which changes slowly.
    red = {w, h, std::vector<float>(cell.v.size())};
    blue = {w, h, std::vector<float>(cell.v.size())};
    const auto apart = [&](int x, int y) { x = fold(x, w); y = fold(y, h); const size_t i = static_cast<size_t>(y) * w + x; return cell.v[i] - green.v[i]; };
    rows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const uint8_t c = colour(x, y);
            if (c == 1) {
                const float a = (apart(x - 1, y) + apart(x + 1, y)) / 2, b = (apart(x, y - 1) + apart(x, y + 1)) / 2;
                const bool redBeside = colour(x + 1, y) == 0;
                red.v[i] = redBeside ? a : b;
                blue.v[i] = redBeside ? b : a;
            } else {
                const float g = green.v[i];
                const auto gg = [&](int dx, int dy) { return green.v[static_cast<size_t>(fold(y + dy, h)) * w + fold(x + dx, w)]; };
                const float w0 = 1 / (1e-3f + std::fabs(gg(-1, -1) - g)), w1 = 1 / (1e-3f + std::fabs(gg(1, -1) - g)), w2 = 1 / (1e-3f + std::fabs(gg(-1, 1) - g)), w3 = 1 / (1e-3f + std::fabs(gg(1, 1) - g));
                const float far_ = (apart(x - 1, y - 1) * w0 + apart(x + 1, y - 1) * w1 + apart(x - 1, y + 1) * w2 + apart(x + 1, y + 1) * w3) / (w0 + w1 + w2 + w3), own = cell.v[i] - g;
                red.v[i] = c == 0 ? own : far_;
                blue.v[i] = c == 0 ? far_ : own;
            }
        }
    });
    // A colour that stands alone among its neighbours was never there. The number the sensor did measure stays.
    for (Plane* q : {&red, &blue}) {
        const std::vector<float> was = q->v;
        rows(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (y == 0 || x == 0 || y == h - 1 || x == w - 1) { q->v[i] = was[i] + green.v[i]; continue; }
                const auto s = static_cast<size_t>(w);
                std::array<float, 9> a{was[i - s - 1], was[i - s], was[i - s + 1], was[i - 1], was[i], was[i + 1], was[i + s - 1], was[i + s], was[i + s + 1]};
                q->v[i] = middle9(a) + green.v[i];
            }
        });
        const uint8_t mine = q == &red ? 0 : 2;
        rows(h, [&](int y) { for (int x = 0; x < w; ++x) if (colour(x, y) == mine) { const size_t i = static_cast<size_t>(y) * w + x; const float d = q->v[i] - cell.v[i]; q->v[i] = cell.v[i]; green.v[i] = std::max(0.0f, green.v[i] - d * 0.5f); } });
    }
}
std::vector<uint16_t> turned(std::vector<uint16_t> px, int& w, int& h, int how) {
    if (how <= 1 || how > 8) return px;
    const bool swap = how >= 5;
    const int nw = swap ? h : w, nh = swap ? w : h;
    std::vector<uint16_t> out(px.size());
    rows(nh, [&](int y) {
        for (int x = 0; x < nw; ++x) {
            int sx = 0, sy = 0;
            switch (how) {
            case 2: sx = w - 1 - x; sy = y; break;
            case 3: sx = w - 1 - x; sy = h - 1 - y; break;
            case 4: sx = x; sy = h - 1 - y; break;
            case 5: sx = y; sy = x; break;
            case 6: sx = y; sy = h - 1 - x; break;
            case 7: sx = w - 1 - y; sy = h - 1 - x; break;
            default: sx = w - 1 - y; sy = x; break;
            }
            std::copy_n(px.data() + (static_cast<size_t>(sy) * w + sx) * 4, 4, out.data() + (static_cast<size_t>(y) * nw + x) * 4);
        }
    });
    w = nw;
    h = nh;
    return out;
}
// Of two by two pixels two are green, and in a smooth place they are alike: whether those are the first and the last.
bool greens(const SensorPicture& p) {
    double first = 0, second = 0;
    for (int y = (p.seen.y | 1) + 1; y + 2 < p.seen.bottom(); y += 6) for (int x = (p.seen.x | 1) + 1; x + 2 < p.seen.right(); x += 6) {
        const uint16_t* a = p.px.data() + static_cast<size_t>(y) * p.w + x;
        const double q0 = a[0] - p.black[0], q1 = a[1] - p.black[1], q2 = a[p.w] - p.black[2], q3 = a[p.w + 1] - p.black[3], all = std::fabs(q0) + std::fabs(q1) + std::fabs(q2) + std::fabs(q3) + 50;
        first += std::fabs(q0 - q3) / all;
        second += std::fabs(q1 - q2) / all;
    }
    return first < second;
}
SeenSmall laid(const SeenSmall& s, int turned) {  // as the sensor saw it, from one that stands
    SeenSmall o{s.h, s.w, std::vector<uint8_t>(s.rgba.size())};
    for (int y = 0; y < o.h; ++y) for (int x = 0; x < o.w; ++x) { const int sx = turned == 6 ? s.w - 1 - y : y, sy = turned == 6 ? x : s.h - 1 - x; std::copy_n(s.rgba.data() + (static_cast<size_t>(sy) * s.w + sx) * 4, 4, o.rgba.data() + (static_cast<size_t>(y) * o.w + x) * 4); }
    return o;
}
}  // namespace

Result<RawSource> developCamera(SensorPicture p, const SeenSmall* made) {
    for (const float b : p.black) if (!(p.white > b + 1)) return makeError("black and white in this file cannot be right");
    if (p.seen.w < 16 || p.seen.h < 16) return makeError("the picture in this file is too small");
    auto camera = std::make_shared<RawCamera>();
    std::optional<M3> known;
    const bool told = std::ranges::any_of(p.matrix, [](float v) { return v != 0; });
    if (told) {  // from XYZ to the sensor: turned round, with grey left grey
        M3 m = mul(p.matrix, kToXyz);
        for (size_t i = 0; i < 3; ++i) { const float s = m[i * 3] + m[i * 3 + 1] + m[i * 3 + 2]; if (s > 0.01f) for (size_t k = 0; k < 3; ++k) m[i * 3 + k] /= s; }
        known = inverse(m);
    }
    std::optional<Learnt> learnt;
    if (!p.told && p.planes == 1) p.colours = greens(p) ? std::array<uint8_t, 4>{1, 2, 0, 1} : std::array<uint8_t, 4>{0, 1, 1, 2};
    if (made) {
        // What the file does not say is what makes it most like the camera's own picture: red or blue first, and how it was turned.
        std::vector<SeenSmall> ways;
        std::vector<int> how;
        if ((made->w > made->h) == (p.seen.w > p.seen.h) || p.turned != 1) ways.push_back(*made);
        else for (const int t : {6, 8}) { ways.push_back(laid(*made, t)); how.push_back(t); }
        const auto colours = p.colours;
        auto best = colours;
        for (size_t i = 0; i < ways.size(); ++i) for (int swapped = 0; swapped < (p.told ? 1 : 2); ++swapped) {
            p.colours = colours;
            if (swapped) for (uint8_t& c : p.colours) c = static_cast<uint8_t>(2 - c);
            auto l = learn(p, ways[i], known);
            if (!l || (learnt && l->off >= learnt->off)) continue;
            learnt = std::move(l);
            best = p.colours;
            if (!how.empty()) p.turned = how[i];
        }
        p.colours = best;
    }
    if (learnt) p.balance = learnt->balance;
    if (p.balance[0] <= 0) {  // nobody says: all of it together is grey
        std::array<double, 3> sum{}, n{};
        for (int y = p.seen.y; y < p.seen.bottom(); y += 3) for (int x = p.seen.x; x < p.seen.right(); ++x) { const auto c4 = static_cast<size_t>(y % 2 * 2 + x % 2); if (p.planes == 3) { p.balance = {1, 1, 1}; break; } sum[p.colours[c4]] += p.px[static_cast<size_t>(y) * p.w + x] - p.black[c4]; ++n[p.colours[c4]]; }
        if (p.planes == 1) for (size_t c = 0; c < 3; ++c) p.balance[c] = static_cast<float>(std::clamp((sum[1] / std::max(1.0, n[1])) / std::max(1e-3, sum[c] / std::max(1.0, n[c])), 0.3, 8.0));
    }
    camera->toPicture = learnt ? learnt->to : known.value_or(kUsual);
    const float lift = std::exp2(p.brighter);
    Look look = learnt ? learnt->look : usualLook();
    if (!learnt) for (auto& [x, y] : look.at) x /= lift;
    camera->bend = bendOf(look);
    camera->balance = p.balance;
    if (told) camera->fromXyz = p.matrix;
    else {  // as it would be under the light of day, at which most sensors ask for about this
        const M3 back = inverse(camera->toPicture).value_or(M3{1, 0, 0, 0, 1, 0, 0, 0, 1});
        camera->fromXyz = mul(back, inverse(kToXyz).value());
        for (size_t k = 0; k < 3; ++k) { camera->fromXyz[k] /= 2.15f; camera->fromXyz[6 + k] /= 1.5f; }
    }
    camera->seen = rawLight(*camera, p.balance);
    const auto real = [](const auto& all) { return std::ranges::all_of(all, [](float v) { return std::isfinite(v); }); };
    if (!real(camera->toPicture) || !real(camera->fromXyz) || !real(camera->bend) || !real(camera->balance) || !real(camera->seen)) return makeError("the colours in this file cannot be right");

    int w = p.seen.w, h = p.seen.h;
    Plane r, g, b;
    if (p.planes == 3) {
        for (Plane* q : {&r, &g, &b}) *q = {w, h, std::vector<float>(static_cast<size_t>(w) * h)};
        rows(h, [&](int y) { for (int x = 0; x < w; ++x) { const uint16_t* s = p.px.data() + (static_cast<size_t>(y + p.seen.y) * p.w + x + p.seen.x) * 3; const size_t i = static_cast<size_t>(y) * w + x; const float k = 1 / (p.white - p.black[0]); r.v[i] = (s[0] - p.black[0]) * k * p.balance[0]; g.v[i] = (s[1] - p.black[0]) * k * p.balance[1]; b.v[i] = (s[2] - p.black[0]) * k * p.balance[2]; } });
    } else between(p, p.balance, r, g, b);
    p.px = {};
    // A colour of the sensor that is full is as bright as the others say; where all are, there is no colour left.
    std::vector<uint16_t> out(static_cast<size_t>(w) * h * 4);
    const V3 full = p.balance;
    std::vector<uint16_t> code(65537);  // from light to what is kept, by its root
    const float most = linear(kRawTop);
    for (size_t i = 0; i < code.size(); ++i) { const float t = static_cast<float>(i) / 65536; code[i] = static_cast<uint16_t>(std::clamp(encoded(t * t * most) / kRawTop, 0.0f, 1.0f) * 65535 + 0.5f); }
    rows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            V3 v{r.v[i], g.v[i], b.v[i]};
            const V3 k{smooth(0.9f, 0.99f, v[0] / full[0]), smooth(0.9f, 0.99f, v[1] / full[1]), smooth(0.9f, 0.99f, v[2] / full[2])};
            if (k[0] + k[1] + k[2] > 0) {
                const V3 was = v;
                for (size_t c = 0; c < 3; ++c) if (k[c] > 0) { const float o = (was[(c + 1) % 3] + was[(c + 2) % 3]) / 2; v[c] += (std::max(was[c], o) - was[c]) * k[c]; }
                const float all = k[0] * k[1] * k[2] + (1 - k[0] * k[1] * k[2]) * std::max({k[0] * k[1], k[1] * k[2], k[0] * k[2]}) * 0.7f, hi = std::max({v[0], v[1], v[2]});
                for (float& q : v) q += (hi - q) * all;
            }
            v = mul(camera->toPicture, v);
            uint16_t* o = out.data() + i * 4;
            for (size_t c = 0; c < 3; ++c) o[c] = code[static_cast<size_t>(std::sqrt(std::clamp(v[c] / most, 0.0f, 1.0f)) * 65536 + 0.5f)];
            o[3] = 65535;
        }
    });
    r = g = b = {};
    out = turned(std::move(out), w, h, p.turned);
    return RawSource(std::move(out), {0, 0, w, h}, std::move(camera));
}

namespace {
// The camera's own picture, opened as any JPEG is; without what it says of its turning, for the sensor was not turned.
std::optional<SeenSmall> smallOf(std::span<const uint8_t> jpeg) {
    std::vector<uint8_t> bare(jpeg.begin(), jpeg.begin() + 2);
    size_t at = 2;
    while (at + 4 < jpeg.size() && jpeg[at] == 0xFF && jpeg[at + 1] != 0xDA) { const size_t n = 2 + (static_cast<size_t>(jpeg[at + 2]) << 8 | jpeg[at + 3]); if (jpeg[at + 1] < 0xE1 || jpeg[at + 1] > 0xEF) bare.insert(bare.end(), jpeg.begin() + static_cast<std::ptrdiff_t>(at), jpeg.begin() + static_cast<std::ptrdiff_t>(std::min(jpeg.size(), at + n))); at += n; }
    bare.insert(bare.end(), jpeg.begin() + static_cast<std::ptrdiff_t>(std::min(at, jpeg.size())), jpeg.end());
    static std::atomic<unsigned> count{0};
    std::error_code e;
    const auto path = std::filesystem::temp_directory_path(e) / ("fotodraft-raw-" + std::to_string(std::random_device{}()) + "-" + std::to_string(++count) + ".jpg");
    if (e) return std::nullopt;
    { std::ofstream out(path, std::ios::binary | std::ios::trunc); out.write(reinterpret_cast<const char*>(bare.data()), static_cast<std::streamsize>(bare.size())); if (!out.flush()) return std::nullopt; }
    std::optional<SeenSmall> seen;
    const auto u8 = path.u8string();
    if (auto o = openFile(std::string(u8.begin(), u8.end())); o && !o->state.layers.empty() && o->state.layers.front().pixels) {
        seen = SeenSmall{o->state.width, o->state.height, {}};
        seen->rgba = o->state.layers.front().pixels->read({0, 0, seen->w, seen->h});
    }
    std::filesystem::remove(path, e);
    return seen;
}
}  // namespace

Result<RawSource> openCamera(const std::string& path, SensorPicture* about) {
    std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary | std::ios::ate);
    if (!in) return makeError("the file cannot be opened");
    const auto size = static_cast<std::streamoff>(in.tellg());
    if (size < 1000 || size > (std::streamoff{1} << 30)) return makeError("this is not a file of a camera");
    std::vector<uint8_t> file(static_cast<size_t>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(file.data()), size);
    if (!in) return makeError("the file cannot be read");
    auto p = readCamera(file);
    if (!p) return p.error();
    std::optional<SeenSmall> made;
    if (p->previewSize) made = smallOf(std::span(file).subspan(p->previewAt, p->previewSize));
    if (about) { auto px = std::move(p->px); p->px = {}; *about = *p; p->px = std::move(px); }
    return developCamera(std::move(*p), made ? &*made : nullptr);
}

}  // namespace qd::photo

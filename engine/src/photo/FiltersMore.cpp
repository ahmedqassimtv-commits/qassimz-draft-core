#include "FiltersMore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "FilterParts.h"

namespace qd::photo::parts {
namespace {
using V = FilterValue;
const std::vector<V::Choice> kOutside{{"repeat", "Repeat edge pixels"}, {"wrap", "Wrap around"}};

float eased(float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
float mix(float a, float b, float k) { return a + (b - a) * k; }

struct Sheet {  // premultiplied pixels of a piece of the page
    Rect at;
    std::vector<Px> px;
    Px of(int x, int y) const { x = std::clamp(x - at.x, 0, at.w - 1); y = std::clamp(y - at.y, 0, at.h - 1); return px[static_cast<size_t>(y) * at.w + x]; }
    Px between(float x, float y) const {
        const float fx = std::floor(x), fy = std::floor(y), kx = x - fx, ky = y - fy;
        const auto i = static_cast<int>(fx), j = static_cast<int>(fy);
        Px s{};
        add(s, of(i, j), (1 - kx) * (1 - ky)); add(s, of(i + 1, j), kx * (1 - ky)); add(s, of(i, j + 1), (1 - kx) * ky); add(s, of(i + 1, j + 1), kx * ky);
        return s;
    }
};
Sheet sheetOf(const Source& in, const Rect& r) {
    Sheet s{r, std::vector<Px>(static_cast<size_t>(r.w) * r.h)};
    rows(r.h, [&](int y) { for (int x = 0; x < r.w; ++x) s.px[static_cast<size_t>(y) * r.w + x] = load(in.at(r.x + x, r.y + y)); });
    return s;
}
Sheet halved(const Sheet& a) {
    Sheet b{{a.at.x / 2, a.at.y / 2, std::max(1, a.at.w / 2), std::max(1, a.at.h / 2)}, {}};
    b.px.resize(static_cast<size_t>(b.at.w) * b.at.h);
    rows(b.at.h, [&](int y) { for (int x = 0; x < b.at.w; ++x) { Px s{}; for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) add(s, a.px[static_cast<size_t>(std::min(a.at.h - 1, y * 2 + j)) * a.at.w + std::min(a.at.w - 1, x * 2 + i)], 0.25f); b.px[static_cast<size_t>(y) * b.at.w + x] = s; } });
    return b;
}

// ---- the hole of a lens: for every row of it, from where to where
struct Iris { std::vector<std::array<int, 2>> span; int radius = 0; float all = 0; };
Iris irisOf(float radius, int blades, float curved, float turn) {
    Iris k;
    k.radius = std::max(0, static_cast<int>(std::ceil(radius)));
    for (int y = -k.radius; y <= k.radius; ++y) {
        int from = 1, to = 0;
        for (int x = -k.radius; x <= k.radius; ++x) {
            const float d = std::hypot(static_cast<float>(x), static_cast<float>(y));
            float edge = radius;
            if (blades > 2 && d > 0) {  // how far the straight side is in this direction, and the circle through its corners
                const float step = 2 * kPi / static_cast<float>(blades);
                float a = std::fmod(std::atan2(static_cast<float>(y), static_cast<float>(x)) - turn, step);
                if (a < 0) a += step;
                edge = mix(radius * std::cos(step / 2) / std::cos(a - step / 2), radius, curved);
            }
            if (d <= edge + 0.3f) { if (from > to) from = x; to = x; }
        }
        k.span.push_back({from, to});
        k.all += static_cast<float>(std::max(0, to - from + 1));
    }
    return k;
}
// The mean of what the hole lets through, by running sums along the rows.
Sheet through(const Sheet& a, const Iris& k) {
    if (k.radius == 0) return a;
    const int w = a.at.w, h = a.at.h;
    std::vector<Px> sums(static_cast<size_t>(w + 1) * h);
    rows(h, [&](int y) { Px* s = sums.data() + static_cast<size_t>(y) * (w + 1); const Px* p = a.px.data() + static_cast<size_t>(y) * w; for (int x = 0; x < w; ++x) for (size_t c = 0; c < 4; ++c) s[x + 1][c] = s[x][c] + p[x][c]; });
    Sheet out{a.at, std::vector<Px>(a.px.size())};
    rows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            Px t{};
            for (int j = -k.radius; j <= k.radius; ++j) {
                const auto [from, to] = k.span[static_cast<size_t>(j + k.radius)];
                if (from > to) continue;
                const int row = std::clamp(y + j, 0, h - 1), l = x + from, r = x + to, l0 = std::clamp(l, 0, w), r0 = std::clamp(r + 1, 0, w);
                const Px* s = sums.data() + static_cast<size_t>(row) * (w + 1);
                const Px* p = a.px.data() + static_cast<size_t>(row) * w;
                for (size_t c = 0; c < 4; ++c) t[c] += s[r0][c] - s[l0][c];
                if (l < 0) add(t, p[0], static_cast<float>(std::min(-l, to - from + 1)));  // past the edge is the edge again
                if (r >= w) add(t, p[w - 1], static_cast<float>(std::min(r - w + 1, to - from + 1)));
            }
            for (size_t c = 0; c < 4; ++c) t[c] /= k.all;
            out.px[static_cast<size_t>(y) * w + x] = t;
        }
    });
    return out;
}
// The same for a wide hole on a smaller picture, for what it leaves holds nothing fine.
Sheet lens(const Sheet& a, float radius, int blades, float curved, float turn) {
    if (radius < 0.35f) return a;
    if (radius <= 14 || a.at.w < 8 || a.at.h < 8) return through(a, irisOf(radius, blades, curved, turn));
    const Sheet small_ = lens(halved(a), radius / 2, blades, curved, turn);
    Sheet out{a.at, std::vector<Px>(a.px.size())};
    rows(a.at.h, [&](int y) { for (int x = 0; x < a.at.w; ++x) out.px[static_cast<size_t>(y) * a.at.w + x] = small_.between(static_cast<float>(small_.at.x) + (static_cast<float>(x) + 0.5f) / 2 - 0.5f, static_cast<float>(small_.at.y) + (static_cast<float>(y) + 0.5f) / 2 - 0.5f); });
    return out;
}

// How soft each place is, from nought to all of `most`: pictures of a few softnesses, and between them.
template <typename Fn>
void unevenly(const Source& in, const Rect& r, float most, std::span<uint8_t> out, Fn&& share) {
    const Sheet clear = sheetOf(in, r);
    constexpr std::array<float, 6> at{0, 0.06f, 0.18f, 0.4f, 0.7f, 1};
    std::array<Sheet, 6> soft;
    for (size_t i = 1; i < at.size(); ++i) soft[i] = lens(clear, most * at[i], 0, 1, 0);
    each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
        const float k = std::clamp(share(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f), 0.0f, 1.0f);
        if (k <= 0) return;
        size_t i = 0;
        while (i + 2 < at.size() && k > at[i + 1]) ++i;
        const size_t n = static_cast<size_t>(y - r.y) * r.w + (x - r.x);
        const Px &a = i ? soft[i].px[n] : clear.px[n], &b = soft[i + 1].px[n];
        const float t = (k - at[i]) / (at[i + 1] - at[i]);
        Px c{};
        for (size_t q = 0; q < 4; ++q) c[q] = mix(a[q], b[q], t);
        store(c, o);
    });
}

void lensBlur(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const std::string_view shape = f.word("shape");
    const int blades = shape == "triangle" ? 3 : shape == "square" ? 4 : shape == "pentagon" ? 5 : shape == "heptagon" ? 7 : shape == "octagon" ? 8 : 6;
    const float bright = n("brightness") / 100 * 8, limit = n("threshold");
    const auto pad = static_cast<int>(std::ceil(n("radius"))) + 2;
    Sheet a = sheetOf(in, {r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad});
    if (bright > 0) for (Px& p : a.px) if (const float v = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]; v >= limit) for (size_t c = 0; c < 3; ++c) p[c] *= 1 + bright;  // a small light is far lighter than it can be written
    const Sheet soft = lens(a, n("radius"), blades, n("curvature") / 100, n("rotation") * kPi / 180);
    const float noise = n("noise") / 100 * 127.5f;
    const bool one = f.number("mono") >= 0.5, bell = f.word("spread") == "gaussian";
    each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
        store(soft.of(x, y), o);
        if (noise <= 0) return;
        const auto roll = [&](uint32_t c) { return bell ? std::sqrt(-2 * std::log(std::max(1e-6f, chance(x, y, f.seed + c)))) * std::cos(2 * kPi * chance(x, y, f.seed + c + 50)) * noise * 0.7f : (chance(x, y, f.seed + c) * 2 - 1) * noise; };
        const float same = one ? roll(0) : 0;
        for (uint32_t c = 0; c < 3; ++c) o[c] = to8(o[c] + (one ? same : roll(c)));
    });
}

// ---- sharper by what blurred it: what the blur would do to the guess is compared with the picture, and the guess mended
void smartSharpen(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const float amount = n("amount") / 100, radius = n("radius"), calm = n("noise") / 100;
    const std::string_view what = f.word("remove");
    const int pad = std::min(400, static_cast<int>(std::ceil(radius * 3)) * 2 + 4);
    const Rect wide{r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad};
    const auto w = static_cast<size_t>(wide.w), count = w * static_cast<size_t>(wide.h);
    std::vector<float> light(count), guess;
    rows(wide.h, [&](int y) { for (int x = 0; x < wide.w; ++x) light[static_cast<size_t>(y) * w + static_cast<size_t>(x)] = lum(in.at(wide.x + x, wide.y + y)); });
    guess = light;
    const auto at = [&](const std::vector<float>& p, int x, int y) { return p[static_cast<size_t>(std::clamp(y, 0, wide.h - 1)) * w + static_cast<size_t>(std::clamp(x, 0, wide.w - 1))]; };
    const float turn = n("angle") * kPi / 180, dx = std::cos(turn), dy = -std::sin(turn);
    const Iris hole = irisOf(std::max(0.7f, radius), 0, 1, 0);
    const auto blur = [&](const std::vector<float>& p) {
        std::vector<float> o(count);
        if (what == "motion") {
            const int steps = std::max(3, static_cast<int>(std::ceil(radius)) * 2 + 1);
            rows(wide.h, [&](int y) { for (int x = 0; x < wide.w; ++x) { float s = 0; for (int i = 0; i < steps; ++i) { const float k = (static_cast<float>(i) / static_cast<float>(steps - 1) - 0.5f) * radius, fx = static_cast<float>(x) + dx * k, fy = static_cast<float>(y) + dy * k; const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy)); const float kx = fx - static_cast<float>(ix), ky = fy - static_cast<float>(iy); s += (at(p, ix, iy) * (1 - kx) + at(p, ix + 1, iy) * kx) * (1 - ky) + (at(p, ix, iy + 1) * (1 - kx) + at(p, ix + 1, iy + 1) * kx) * ky; } o[static_cast<size_t>(y) * w + static_cast<size_t>(x)] = s / static_cast<float>(steps); } });
            return o;
        }
        if (what == "lens") {
            std::vector<double> sums((w + 1) * static_cast<size_t>(wide.h));  // up to each pixel of its row, so that a wide hole costs little more
            rows(wide.h, [&](int y) { double* s = sums.data() + static_cast<size_t>(y) * (w + 1); for (size_t x = 0; x < w; ++x) s[x + 1] = s[x] + p[static_cast<size_t>(y) * w + x]; });
            rows(wide.h, [&](int y) {
                for (int x = 0; x < wide.w; ++x) {
                    double s = 0;
                    for (int j = -hole.radius; j <= hole.radius; ++j) {
                        const auto [a, b] = hole.span[static_cast<size_t>(j + hole.radius)];
                        if (a > b) continue;
                        const int row = std::clamp(y + j, 0, wide.h - 1), l = std::clamp(x + a, 0, wide.w), e = std::clamp(x + b + 1, 0, wide.w);
                        const double* q = sums.data() + static_cast<size_t>(row) * (w + 1);
                        s += q[e] - q[l] + static_cast<double>(b - a + 1 - (e - l)) * at(p, x < wide.w / 2 ? 0 : wide.w - 1, row);
                    }
                    o[static_cast<size_t>(y) * w + static_cast<size_t>(x)] = static_cast<float>(s / static_cast<double>(hole.all));
                }
            });
            return o;
        }
        const float sigma = std::max(0.3f, radius);
        const int reach = static_cast<int>(std::ceil(sigma * 2.6f));
        std::vector<float> k(static_cast<size_t>(reach) * 2 + 1), half(count);
        float all = 0;
        for (int i = -reach; i <= reach; ++i) all += k[static_cast<size_t>(i + reach)] = std::exp(-static_cast<float>(i * i) / (2 * sigma * sigma));
        for (float& v : k) v /= all;
        rows(wide.h, [&](int y) { for (int x = 0; x < wide.w; ++x) { float s = 0; for (int i = -reach; i <= reach; ++i) s += at(p, x + i, y) * k[static_cast<size_t>(i + reach)]; half[static_cast<size_t>(y) * w + static_cast<size_t>(x)] = s; } });
        rows(wide.h, [&](int y) { for (int x = 0; x < wide.w; ++x) { float s = 0; for (int i = -reach; i <= reach; ++i) s += at(half, x, y + i) * k[static_cast<size_t>(i + reach)]; o[static_cast<size_t>(y) * w + static_cast<size_t>(x)] = s; } });
        return o;
    };
    // It may not go far past the lightest and the darkest near by: that would be a halo, which was never there.
    std::vector<float> least = light, most = light;
    const int near_ = std::clamp(static_cast<int>(std::ceil(radius)), 1, 8);
    for (const bool across : {true, false}) {
        const std::vector<float> a = least, b = most;
        rows(wide.h, [&](int y) { for (int x = 0; x < wide.w; ++x) { float lo = 1e9f, hi = -1e9f; for (int i = -near_; i <= near_; ++i) { lo = std::min(lo, across ? at(a, x + i, y) : at(a, x, y + i)); hi = std::max(hi, across ? at(b, x + i, y) : at(b, x, y + i)); } const size_t q = static_cast<size_t>(y) * w + static_cast<size_t>(x); least[q] = lo; most[q] = hi; } });
    }
    const float past = what == "gaussian" ? 0.5f : 0.12f;
    const auto kept_ = [&] { for (size_t q = 0; q < count; ++q) { const float room = (most[q] - least[q]) * past; guess[q] = std::clamp(guess[q], least[q] - room, most[q] + room); } };
    if (what == "gaussian") { const std::vector<float> b = blur(guess); for (size_t q = 0; q < count; ++q) guess[q] += light[q] - b[q]; kept_(); }
    else for (int i = 0; i < 6; ++i) {  // Richardson and Lucy's way: by how many times too light or too dark the guess comes out, spread back over where it came from
        std::vector<float> b = blur(guess);
        for (size_t q = 0; q < count; ++q) b[q] = (light[q] + 1) / (std::max(0.0f, b[q]) + 1);
        b = blur(b);
        for (size_t q = 0; q < count; ++q) guess[q] = std::max(0.0f, guess[q]) * b[q];
        kept_();
    }
    const float quiet = calm * calm * 22;
    const auto held = [](float v, float amount_, float width, bool dark) { const float edge = width * 255; return 1 - amount_ * (dark ? 1 - eased(edge * 0.5f, edge + 1, v) : eased(254 - edge, 255 - edge * 0.5f, v)); };
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        if (!p[3]) return;
        const size_t q = static_cast<size_t>(y - wide.y) * w + static_cast<size_t>(x - wide.x);
        float d = guess[q] - light[q];
        d = std::copysign(std::max(0.0f, std::fabs(d) - quiet), d);  // what is as small as noise is left alone
        d *= amount * held(light[q], n("shadowFade") / 100, n("shadowWidth") / 100, true) * held(light[q], n("lightFade") / 100, n("lightWidth") / 100, false);
        for (size_t c = 0; c < 3; ++c) o[c] = to8(p[c] + d);
    });
}

void reduceNoise(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    // The light is calmed where its neighbours are like it, the colour more widely, and some sharpness given back.
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const float strong = n("strength") / 10, keep = n("details") / 100, colour = n("colour") / 100, sharp = n("sharpen") / 100;
    const bool blocks = f.number("jpeg") >= 0.5;
    const float t = std::max(0.01f, strong * (34 - 26 * keep)), tc = std::max(0.01f, colour * 60);
    const int wide = blocks ? 4 : 3, step = colour > 0.6f ? 2 : 1;
    const auto split = [](const uint8_t* p) { const float y = lum(p); return std::array{y, p[0] - y, p[2] - y}; };
    // How alike two lights and two colours are, and how near two places, worked out once.
    std::array<float, 512> alike{}, tone{};
    std::array<float, 4096> hue{};
    std::array<float, 33> apart{};
    for (size_t i = 0; i < alike.size(); ++i) { const float d = static_cast<float>(i) / 2; alike[i] = std::exp(-d * d / (2 * t * t)); tone[i] = std::exp(-d * d / 1800); }
    for (size_t i = 0; i < hue.size(); ++i) hue[i] = std::exp(-static_cast<float>(i) * 4 / (2 * tc * tc));
    for (size_t i = 0; i < apart.size(); ++i) apart[i] = std::exp(-static_cast<float>(i) / (blocks ? 9.0f : 5.0f));
    const auto at = [](const auto& table, float v) { return table[std::min(table.size() - 1, static_cast<size_t>(v))]; };
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        if (!p[3]) return;
        const auto me = split(p);
        float l = 0, lw = 0, cr = 0, cb = 0, cw = 0, near_ = 0, nw = 0;
        for (int j = -wide; j <= wide; ++j) for (int i = -wide; i <= wide; ++i) {
            const uint8_t* q = in.at(x + i, y + j);
            if (!q[3]) continue;
            const auto v = split(q);
            const float k = apart[static_cast<size_t>(i * i + j * j)] * at(alike, std::fabs(v[0] - me[0]) * 2);
            l += v[0] * k; lw += k;
            if (i * i + j * j <= 2) { near_ += v[0]; ++nw; }
            const uint8_t* s = step == 1 ? q : in.at(x + i * step, y + j * step);
            if (!s[3]) continue;
            const auto u = step == 1 ? v : split(s);
            const float a = u[1] - me[1], b = u[2] - me[2], m = at(hue, (a * a + b * b) / 4) * at(tone, std::fabs(u[0] - me[0]) * 2);
            cr += u[1] * m; cb += u[2] * m; cw += m;
        }
        float v = strong > 0 && lw > 0 ? l / lw : me[0];
        if (sharp > 0 && nw > 0) v += (v - near_ / nw) * sharp * 1.2f;
        const float red = colour > 0 && cw > 0 ? cr / cw : me[1], blue = colour > 0 && cw > 0 ? cb / cw : me[2], green = -(0.299f * red + 0.114f * blue) / 0.587f;
        o[0] = to8(v + red); o[1] = to8(v + green); o[2] = to8(v + blue);
    });
}

// ---- paint: along the way the picture runs, in strokes, with light on their ridges
void oilPaint(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const float style = n("stylization"), clean = n("cleanliness"), scale = n("scale"), bristle = n("bristle") / 10, shine = f.number("lighting") >= 0.5 ? n("shine") / 10 : 0;
    const int pad = 40;
    const Rect wide{r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad};
    const auto w = static_cast<size_t>(wide.w), count = w * static_cast<size_t>(wide.h);
    // Which way it runs: the slopes, made even over as wide a place as the strokes are clean.
    std::array<std::vector<float>, 3> t;
    for (auto& v : t) v.resize(count);
    rows(wide.h, [&](int y) { for (int x = 0; x < wide.w; ++x) { const int px = wide.x + x, py = wide.y + y; const float gx = lum(in.at(px + 1, py)) - lum(in.at(px - 1, py)), gy = lum(in.at(px, py + 1)) - lum(in.at(px, py - 1)); const size_t i = static_cast<size_t>(y) * w + static_cast<size_t>(x); t[0][i] = gx * gx; t[1][i] = gx * gy; t[2][i] = gy * gy; } });
    const int calm = 2 + static_cast<int>(clean * 0.9f);
    for (auto& v : t) for (int pass = 0; pass < 4; ++pass) {
        const bool across = pass % 2 == 0;
        std::vector<float> o(count);
        const int lines = across ? wide.h : wide.w, len = across ? wide.w : wide.h;
        rows(lines, [&](int line) {
            const auto at = [&](int k) -> float { const auto q = static_cast<size_t>(std::clamp(k, 0, len - 1)); return across ? v[static_cast<size_t>(line) * w + q] : v[q * w + static_cast<size_t>(line)]; };
            double s = 0;
            for (int k = -calm; k < calm; ++k) s += at(k);
            for (int k = 0; k < len; ++k) { s += at(k + calm); const float m = static_cast<float>(s / (2 * calm + 1)); if (across) o[static_cast<size_t>(line) * w + static_cast<size_t>(k)] = m; else o[static_cast<size_t>(k) * w + static_cast<size_t>(line)] = m; s -= at(k - calm); }
        });
        v = std::move(o);
    }
    // Along what does not change, for every pixel once; and the hairs of the brush.
    std::vector<std::array<float, 2>> ways(count);
    std::vector<float> hairs(count);
    const float grain = 1 / std::max(0.35f, scale * 0.8f);
    rows(wide.h, [&](int y) {
        for (size_t x = 0, i = static_cast<size_t>(y) * w; x < w; ++x, ++i) {
            const float a = 0.5f * std::atan2(2 * t[1][i], t[0][i] - t[2][i]) + kPi / 2;
            ways[i] = {std::cos(a), std::sin(a)};
            hairs[i] = smoothNoise(static_cast<float>(wide.x + static_cast<int>(x)) * grain, static_cast<float>(wide.y + y) * grain, f.seed);
        }
    });
    const Sheet paint = sheetOf(in, wide);
    const auto near_ = [&](float x, float y) { return static_cast<size_t>(std::clamp(static_cast<int>(y + 0.5f), 0, wide.h - 1)) * w + static_cast<size_t>(std::clamp(static_cast<int>(x + 0.5f), 0, wide.w - 1)); };
    const float reach = std::min(36.0f, 2 + style * 3.2f);
    const int steps = std::max(2, static_cast<int>(reach));
    std::vector<float> ridge(static_cast<size_t>(r.w) * r.h);
    std::vector<uint8_t> soft(static_cast<size_t>(r.w) * r.h * 4);
    rows(r.h, [&](int y) {
        for (int x = 0; x < r.w; ++x) {
            const auto sx = static_cast<float>(pad + x), sy = static_cast<float>(pad + y);
            const size_t here = near_(sx, sy);
            Px sum = paint.px[here];
            float hair = hairs[here], all = 1;
            for (const float side : {1.0f, -1.0f}) {
                float px = sx, py = sy, lx = 0, ly = 0;
                for (int i = 0; i < steps; ++i) {
                    auto d = ways[near_(px, py)];
                    if (i == 0) { d[0] *= side; d[1] *= side; } else if (d[0] * lx + d[1] * ly < 0) { d[0] = -d[0]; d[1] = -d[1]; }
                    lx = d[0]; ly = d[1];
                    px += lx; py += ly;
                    const float k = 1 - static_cast<float>(i) / static_cast<float>(steps + 1);
                    const size_t there = near_(px, py);
                    add(sum, paint.px[there], k);
                    hair += hairs[there] * k;
                    all += k;
                }
            }
            for (float& v : sum) v /= all;
            const size_t i = static_cast<size_t>(y) * r.w + x;
            store(sum, soft.data() + i * 4);
            ridge[i] = hair / all;
        }
    });
    const Source made{r, soft};
    const float a = n("angle") * kPi / 180, lx = std::cos(a), ly = -std::sin(a);
    each(made, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        // The calmest quarter round a pixel is its colour: so strokes have edges.
        float best = 1e30f;
        std::array<float, 3> take{float(p[0]), float(p[1]), float(p[2])};
        const int q = 1 + static_cast<int>(clean / 4);
        for (const auto& [i0, j0] : {std::pair{-q, -q}, {0, -q}, {-q, 0}, {0, 0}}) {
            std::array<float, 3> m{};
            float square = 0;
            const auto cells = static_cast<float>((q + 1) * (q + 1));
            for (int j = 0; j <= q; ++j) for (int i = 0; i <= q; ++i) { const uint8_t* s = made.at(x + i0 + i, y + j0 + j); for (size_t c = 0; c < 3; ++c) { m[c] += s[c]; square += float(s[c]) * s[c]; } }
            float loose = square / cells;
            for (float& v : m) { v /= cells; loose -= v * v; }
            if (loose < best) { best = loose; take = m; }
        }
        const auto high = [&](int i, int j) { return ridge[static_cast<size_t>(std::clamp(y - r.y + j, 0, r.h - 1)) * r.w + std::clamp(x - r.x + i, 0, r.w - 1)]; };
        const float lit = ((high(-1, 0) - high(1, 0)) * -lx + (high(0, -1) - high(0, 1)) * -ly) * (0.25f + bristle) * shine * 900;
        for (size_t c = 0; c < 3; ++c) o[c] = to8(take[c] + lit + (high(0, 0) - 0.5f) * bristle * 26);
        o[3] = in.at(x, y)[3];
    });
}

void extrude(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    // Blocks or pyramids stand up out of the page towards whoever looks at its middle; the farthest are drawn first.
    const int size = std::max(2, whole(f.number("size")));
    const float depth = static_cast<float>(f.number("depth"));
    const bool pyramid = f.word("kind") == "pyramids", level = f.word("height") == "level", solid = f.number("solid") >= 0.5, cut = f.number("whole") >= 0.5;
    each(in, r, out, [&](int, int, const uint8_t*, uint8_t* o) { if (!cut) return; (void)o; });
    const float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f, far_ = std::max(r.w, r.h) * 0.9f;
    struct Block { int x, y; float high; Px mean; };
    std::vector<Block> all;
    for (int y = r.y; y < r.bottom(); y += size) for (int x = r.x; x < r.right(); x += size) {
        if (cut && (x + size > r.right() || y + size > r.bottom())) continue;
        Px s{};
        float n = 0;
        for (int j = 0; j < size; j += std::max(1, size / 8)) for (int i = 0; i < size; i += std::max(1, size / 8)) { add(s, load(in.at(std::min(x + i, r.right() - 1), std::min(y + j, r.bottom() - 1)))); ++n; }
        for (float& v : s) v /= n;
        const float light = (0.299f * s[0] + 0.587f * s[1] + 0.114f * s[2]) / 255;
        all.push_back({x, y, depth * (level ? light : chance(x / size, y / size, f.seed)), s});
    }
    std::ranges::stable_sort(all, [&](const Block& a, const Block& b) { const auto d = [&](const Block& q) { return std::hypot(q.x + size / 2.0f - cx, q.y + size / 2.0f - cy); }; return d(a) > d(b); });
    struct P { float x, y; };
    const auto put = [&](const std::array<P, 4>& q, auto&& colour) {  // a face with four corners, each pixel in it told how far across and down it is
        const float x0 = std::min({q[0].x, q[1].x, q[2].x, q[3].x}), x1 = std::max({q[0].x, q[1].x, q[2].x, q[3].x}), y0 = std::min({q[0].y, q[1].y, q[2].y, q[3].y}), y1 = std::max({q[0].y, q[1].y, q[2].y, q[3].y});
        float area = 0;
        for (size_t i = 0; i < 4; ++i) { const P a = q[i], b = q[(i + 1) % 4]; area += a.x * b.y - b.x * a.y; }
        if (std::fabs(area) < 0.5f) return;
        for (int y = std::max(r.y, static_cast<int>(std::floor(y0))); y < std::min(r.bottom(), static_cast<int>(std::ceil(y1)) + 1); ++y)
            for (int x = std::max(r.x, static_cast<int>(std::floor(x0))); x < std::min(r.right(), static_cast<int>(std::ceil(x1)) + 1); ++x) {
                const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
                bool inside = true;
                for (size_t i = 0; i < 4 && inside; ++i) { const P a = q[i], b = q[(i + 1) % 4]; const float side = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x); inside = area > 0 ? side >= -0.01f : side <= 0.01f; }
                if (inside) store(colour(px, py), out.data() + (static_cast<size_t>(y - r.y) * r.w + (x - r.x)) * 4);
            }
    };
    for (const Block& b : all) {
        const float up = 1 + b.high / far_;
        const auto raised = [&](float x, float y) { return P{cx + (x - cx) * up, cy + (y - cy) * up}; };
        const auto x0 = static_cast<float>(b.x), y0 = static_cast<float>(b.y), x1 = x0 + size, y1 = y0 + size;
        const std::array<P, 4> foot{{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
        const std::array<float, 4> shade{0.8f, 0.55f, 0.45f, 0.7f};
        const P tip = raised(x0 + size / 2.0f, y0 + size / 2.0f);
        for (size_t i = 0; i < 4; ++i) {
            const P a = foot[i], e = foot[(i + 1) % 4];
            // Only the sides that face the middle can be seen.
            const bool seen = pyramid || (i == 0 ? y0 > cy : i == 1 ? x1 < cx : i == 2 ? y1 < cy : x0 > cx);
            if (!seen) continue;
            Px c = b.mean;
            for (size_t k = 0; k < 3; ++k) c[k] *= shade[i];
            const P ra = pyramid ? tip : raised(a.x, a.y), re = pyramid ? tip : raised(e.x, e.y);
            put({a, e, re, ra}, [&](float, float) { return c; });
        }
        if (!pyramid) put({raised(x0, y0), raised(x1, y0), raised(x1, y1), raised(x0, y1)}, [&](float x, float y) { return solid ? b.mean : load(in.at(static_cast<int>(std::floor(cx + (x - cx) / up)), static_cast<int>(std::floor(cy + (y - cy) / up)))); });
    }
}

void lensFlare(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    // The light, and what it leaves between the glasses: rings and spots on the line from it through the middle.
    const std::string_view kind = f.word("lens");
    const float strong = static_cast<float>(f.number("brightness")) / 100, size = static_cast<float>(std::hypot(r.w, r.h)), fx = r.x + r.w * static_cast<float>(f.number("x")) / 100, fy = r.y + r.h * static_cast<float>(f.number("y")) / 100, cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
    struct Spot { float along, radius; std::array<float, 3> colour; bool ring; };
    static const std::vector<Spot> zoom{{0.35f, 0.018f, {0.10f, 0.30f, 0.16f}, false}, {0.62f, 0.035f, {0.05f, 0.16f, 0.22f}, false}, {1.22f, 0.012f, {0.34f, 0.18f, 0.06f}, false}, {1.42f, 0.055f, {0.06f, 0.14f, 0.09f}, false}, {1.72f, 0.024f, {0.20f, 0.10f, 0.26f}, false}, {2.05f, 0.09f, {0.14f, 0.09f, 0.05f}, true}, {0.82f, 0.007f, {0.32f, 0.32f, 0.22f}, false}};
    static const std::vector<Spot> short_{{0.5f, 0.03f, {0.14f, 0.12f, 0.28f}, false}, {1.35f, 0.02f, {0.30f, 0.14f, 0.05f}, false}, {1.6f, 0.07f, {0.05f, 0.18f, 0.12f}, true}, {2.2f, 0.04f, {0.10f, 0.16f, 0.30f}, false}};
    static const std::vector<Spot> long_{{0.45f, 0.05f, {0.08f, 0.10f, 0.20f}, true}, {1.5f, 0.10f, {0.12f, 0.06f, 0.03f}, true}, {1.85f, 0.015f, {0.28f, 0.22f, 0.10f}, false}};
    static const std::vector<Spot> film{{0.7f, 0.012f, {0.05f, 0.12f, 0.35f}, false}, {1.3f, 0.02f, {0.05f, 0.10f, 0.34f}, false}, {1.6f, 0.008f, {0.10f, 0.20f, 0.45f}, false}};
    const std::vector<Spot>& spots = kind == "short" ? short_ : kind == "long" ? long_ : kind == "film" ? film : zoom;
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        if (!p[3]) return;
        const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f, dx = (px - fx) / size, dy = (py - fy) / size, d = std::hypot(dx, dy), a = std::atan2(dy, dx);
        const float rays = kind == "film" ? 0.15f : 0.55f + 0.45f * smoothNoise(a * 14 + 60, 3.5f, 77) * smoothNoise(a * 37 + 150, 9.5f, 78) * 2;
        const float core = std::exp(-d * d / 0.0006f) * 1.6f, halo = std::exp(-d / 0.055f) * 0.75f * rays, veil = std::exp(-d / 0.28f) * 0.16f;
        std::array<float, 3> l{core + halo + veil, core + halo * 0.86f + veil * 0.8f, core + halo * 0.66f + veil * 0.7f};
        if (kind == "film") { const float line = std::exp(-std::fabs(dy) / 0.0035f) * std::exp(-std::fabs(dx) / 0.33f) * 0.9f; l[0] += line * 0.25f; l[1] += line * 0.5f; l[2] += line; }
        else if (const float ring = std::exp(-(d - 0.115f) * (d - 0.115f) / 0.00003f) * 0.13f; ring > 0) { l[0] += ring * 1.3f; l[1] += ring * 0.7f; l[2] += ring * 0.4f; }
        for (const Spot& s : spots) {
            const float sx = fx + (cx - fx) * s.along * 1, sy = fy + (cy - fy) * s.along, e = std::hypot(px - sx, py - sy) / size / s.radius;
            if (e > 1.2f) continue;
            const float k = s.ring ? std::exp(-(e - 0.92f) * (e - 0.92f) / 0.006f) * 0.8f + (e < 0.95f ? 0.12f : 0.0f) : (1 - eased(0.85f, 1.05f, e)) * (0.65f + 0.35f * e);
            for (size_t c = 0; c < 3; ++c) l[c] += s.colour[c] * k;
        }
        for (size_t c = 0; c < 3; ++c) { const float add_ = 1 - std::exp(-l[c] * strong * 1.15f); o[c] = to8(255 - (255 - p[c]) * (1 - add_)); }
    });
}

void lighting(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const std::string_view kind = f.word("kind"), bump = f.word("texture");
    const float reach = std::max(1.0f, n("size") / 100 * static_cast<float>(std::hypot(r.w, r.h)) / 2), x0 = r.x + r.w * n("x") / 100, y0 = r.y + r.h * n("y") / 100, a = n("angle") * kPi / 180, strong = n("intensity") / 50, round_ = n("ambience") / 100, gain = std::exp2(n("exposure") / 50), gloss = n("gloss") / 100, high = n("height") / 100 * 6;
    const size_t channel = bump == "green" ? 1 : bump == "blue" ? 2 : 0;
    const std::array<float, 3> tint{f.number("tinted") >= 0.5 ? f.front[0] / 255.0f : 1, f.number("tinted") >= 0.5 ? f.front[1] / 255.0f : 1, f.number("tinted") >= 0.5 ? f.front[2] / 255.0f : 1};
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        if (!p[3]) return;
        const float px = static_cast<float>(x) + 0.5f - x0, py = static_cast<float>(y) + 0.5f - y0;
        float lx, ly, lz, fall = 1;
        if (kind == "infinite") { lx = std::cos(a) * 0.7f; ly = -std::sin(a) * 0.7f; lz = 0.71f; }
        else {
            // A lamp over the page; a spot leans, so its light lies in an oval that is brightest where it starts.
            const float up = reach * 0.6f;
            if (kind == "spot") {
                const float along = px * std::cos(a) - py * std::sin(a), across = px * std::sin(a) + py * std::cos(a), e = std::hypot(along / reach, across / (reach * 0.55f));
                fall = (1 - eased(0.25f, 1.0f, e)) * (1 + 0.35f * along / reach);
                lx = std::cos(a) * reach * 0.9f - px; ly = -std::sin(a) * reach * 0.9f - py;
            } else { fall = 1 - eased(0.0f, 1.0f, std::hypot(px, py) / reach); lx = -px; ly = -py; }
            lz = up;
        }
        const float len = std::max(1e-3f, std::sqrt(lx * lx + ly * ly + lz * lz));
        lx /= len; ly /= len; lz /= len;
        float nx = 0, ny = 0, nz = 1;
        if (bump != "none") {
            nx = (float(in.at(x - 1, y)[channel]) - in.at(x + 1, y)[channel]) / 255 * high;
            ny = (float(in.at(x, y - 1)[channel]) - in.at(x, y + 1)[channel]) / 255 * high;
            const float m = std::sqrt(nx * nx + ny * ny + 1);
            nx /= m; ny /= m; nz = 1 / m;
        }
        const float met = std::max(0.0f, nx * lx + ny * ly + nz * lz), flat = std::max(0.05f, kind == "infinite" ? 0.71f : lz), diffuse = fall * strong * (bump == "none" ? 1.0f : met / flat);
        const float hx = lx, hy = ly, hz = lz + 1, hl = std::sqrt(hx * hx + hy * hy + hz * hz), spark = std::pow(std::max(0.0f, (nx * hx + ny * hy + nz * hz) / hl), 8 + gloss * 60) * gloss * fall * std::max(0.0f, strong) * 0.5f;
        for (size_t c = 0; c < 3; ++c) o[c] = to8((p[c] * (0.5f + round_ * 0.5f + std::max(-1.0f, diffuse) * tint[c]) + 255 * spark * tint[c]) * gain);
    });
}

void pathBlur(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    // Along an arc: it starts out by the angle and bends as it goes.
    const float speed = static_cast<float>(f.number("speed")) / 100 * 60, a = static_cast<float>(f.number("angle")) * kPi / 180, bend = static_cast<float>(f.number("bend")) * kPi / 180, taper = static_cast<float>(f.number("taper")) / 100;
    const int n = std::clamp(static_cast<int>(speed) + 1, 2, 160);
    std::vector<std::array<float, 3>> way;
    float all = 0;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1) - 0.5f, turn = a + bend * t, k = 1 - taper * std::fabs(t) * 2;
        way.push_back({std::cos(turn) * t * speed, -std::sin(turn) * t * speed, k});
        all += k;
    }
    // Whole pixels are near enough where there are so many of them; each place is taken once, for as often as it came.
    std::vector<std::array<int, 2>> to;
    std::vector<float> much;
    for (const auto& w : way) {
        const std::array<int, 2> q{whole(w[0]), whole(w[1])};
        if (!to.empty() && to.back() == q) much.back() += w[2]; else { to.push_back(q); much.push_back(w[2]); }
    }
    const int pad = static_cast<int>(speed / 2) + 2;
    const Sheet all_ = sheetOf(in, {r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad});
    rows(r.h, [&](int y) {
        std::vector<Px> line(static_cast<size_t>(r.w));
        for (size_t i = 0; i < to.size(); ++i) { const Px* p = all_.px.data() + static_cast<size_t>(y + pad + to[i][1]) * all_.at.w + pad + to[i][0]; const float k = much[i] / std::max(1e-3f, all); for (size_t x = 0; x < line.size(); ++x) add(line[x], p[x], k); }
        for (size_t x = 0; x < line.size(); ++x) store(line[x], out.data() + (static_cast<size_t>(y) * r.w + x) * 4);
    });
}
void spinBlur(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const float cx = r.x + r.w * n("x") / 100, cy = r.y + r.h * n("y") / 100, w = std::max(1.0f, r.w * n("across") / 200), h = std::max(1.0f, r.h * n("down") / 200), arc = n("angle") * kPi / 180;
    const Sheet all = sheetOf(in, r);
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        const float dx = (static_cast<float>(x) - cx) / w, dy = (static_cast<float>(y) - cy) / h, d = std::hypot(dx, dy), k = 1 - eased(1 - n("feather") / 100, 1.001f, d);
        if (k <= 0) return;
        const int steps = std::clamp(static_cast<int>(std::ceil(d * std::max(w, h) * arc)) + 1, 1, 160);
        // From the first place of the arc to the last by the same small turn, over and over.
        const float a0 = steps == 1 ? 0 : -arc / 2, by = steps == 1 ? 0 : arc / static_cast<float>(steps - 1), cb = std::cos(by), sb = std::sin(by), c0 = std::cos(a0), s0 = std::sin(a0);
        float ux = dx * c0 - dy * s0, uy = dx * s0 + dy * c0;
        Px s{};
        for (int i = 0; i < steps; ++i) { add(s, steps > 24 ? all.of(whole(cx + ux * w), whole(cy + uy * h)) : all.between(cx + ux * w, cy + uy * h), 1.0f / static_cast<float>(steps)); const float t = ux * cb - uy * sb; uy = ux * sb + uy * cb; ux = t; }
        const Px was = load(p);
        for (size_t c = 0; c < 4; ++c) s[c] = mix(was[c], s[c], k);
        store(s, o);
    });
}
void shear(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    // Five places down the page that are pushed aside, and a smooth line through them.
    std::array<float, 7> k{};
    constexpr std::array<const char*, 5> names{"top", "upper", "middle", "lower", "bottom"};
    for (size_t i = 0; i < 5; ++i) k[i + 1] = static_cast<float>(f.number(names[i])) / 128 * static_cast<float>(r.w);
    k[0] = 2 * k[1] - k[2];
    k[6] = 2 * k[5] - k[4];
    const Edge e = f.word("outside") == "wrap" ? Edge::Wrap : Edge::Repeat;
    each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
        const float t = r.h > 1 ? static_cast<float>(y - r.y) / static_cast<float>(r.h - 1) * 4 : 0;
        const auto i = std::min<size_t>(3, static_cast<size_t>(t));
        const float u = t - static_cast<float>(i), a = k[i], b = k[i + 1], c = k[i + 2], d = k[i + 3];
        const float by = b + 0.5f * u * (c - a + u * (2 * a - 5 * b + 4 * c - d + u * (3 * (b - c) + d - a)));
        store(between(in, r, static_cast<float>(x) - by, static_cast<float>(y), e), o);
    });
}
// ---- Custom: the twenty-five pixels round each, by as many numbers
constexpr std::array<std::string_view, 25> kCells{"a1", "a2", "a3", "a4", "a5", "b1", "b2", "b3", "b4", "b5", "c1", "c2", "c3", "c4", "c5", "d1", "d2", "d3", "d4", "d5", "e1", "e2", "e3", "e4", "e5"};
constexpr std::array<std::string_view, 25> kPlaces{"Row 1, column 1", "Row 1, column 2", "Row 1, column 3", "Row 1, column 4", "Row 1, column 5", "Row 2, column 1", "Row 2, column 2", "Row 2, column 3", "Row 2, column 4", "Row 2, column 5", "Row 3, column 1", "Row 3, column 2", "Row 3, column 3", "Row 3, column 4", "Row 3, column 5", "Row 4, column 1", "Row 4, column 2", "Row 4, column 3", "Row 4, column 4", "Row 4, column 5", "Row 5, column 1", "Row 5, column 2", "Row 5, column 3", "Row 5, column 4", "Row 5, column 5"};
void custom(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    struct Cell { int x, y; float k; };
    std::vector<Cell> cells;
    for (int i = 0; i < 25; ++i) if (const auto k = static_cast<float>(f.number(kCells[static_cast<size_t>(i)])); k != 0) cells.push_back({i % 5 - 2, i / 5 - 2, k});
    const float scale = 1 / static_cast<float>(f.number("scale")), offset = static_cast<float>(f.number("offset"));
    each(in, r, out, [&](int x, int y, const uint8_t* p, uint8_t* o) {
        std::array<float, 3> s{};
        for (const Cell& c : cells) {
            const uint8_t* q = in.at(x + c.x, y + c.y);
            if (!q[3]) q = p;  // where nothing is there is no colour to count
            for (size_t k = 0; k < 3; ++k) s[k] += static_cast<float>(q[k]) * c.k;
        }
        for (size_t k = 0; k < 3; ++k) o[k] = to8(s[k] * scale + offset);
    });
}
// ---- Shape Blur: each point of light becomes the shape, whatever it is
bool insideShape(std::string_view s, float x, float y) {  // -1 .. 1, y down
    const float d = std::hypot(x, y), ax = std::fabs(x), ay = std::fabs(y);
    if (s == "square") return ax <= 0.86f && ay <= 0.86f;
    if (s == "diamond") return ax + ay <= 1;
    if (s == "triangle") return y <= 0.75f && ax <= (y + 1) * 0.5f;
    if (s == "ring") return d <= 1 && d >= 0.72f;
    if (s == "cross") return (ax <= 0.3f && ay <= 1) || (ay <= 0.3f && ax <= 1);
    if (s == "heart") { const float u = x * 1.2f, v = -y * 1.2f + 0.15f, q = u * u + v * v - 1; return q * q * q - u * u * v * v * v <= 0; }
    if (s == "drop") return y > 0.3f - 0.65f * 0.35f ? std::hypot(x, y - 0.35f) <= 0.65f : ax <= (y + 1) * 0.53f && y >= -1;
    if (s == "star") {
        const float step = 2 * kPi / 5;
        float a = std::fmod(std::atan2(x, -y) + 4 * kPi, step);
        a = std::fabs(a - (a > step / 2 ? step : 0));  // from the nearest point of the star
        const float px = std::cos(a) * d, py = std::sin(a) * d, qx = 0.42f * std::cos(step / 2), qy = 0.42f * std::sin(step / 2);
        return (px - 1) * qy - py * (qx - 1) <= 0;  // on the inner side of the line from that point to the notch beside it
    }
    return d <= 1;
}
void shapeBlur(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const int radius = whole(f.number("radius"));
    const std::string_view shape = f.word("shape");
    struct Run { int y, from, to; };  // up to but not `to`
    std::vector<Run> runs;
    int count = 0;
    for (int y = -radius; y <= radius; ++y) {
        int from = radius + 1;
        for (int x = -radius; x <= radius + 1; ++x) {
            // Turned about: what lies up there is spread down here.
            const bool on = x <= radius && insideShape(shape, -static_cast<float>(x) / (static_cast<float>(radius) + 0.5f), -static_cast<float>(y) / (static_cast<float>(radius) + 0.5f));
            if (on && from > radius) from = x;
            if (!on && from <= radius) { runs.push_back({y, from, x}); count += x - from; from = radius + 1; }
        }
    }
    if (!count) { each(in, r, out, [](int, int, const uint8_t*, uint8_t*) {}); return; }
    const Rect wide{r.x - radius, r.y - radius, r.w + 2 * radius, r.h + 2 * radius};
    const size_t stride = static_cast<size_t>(wide.w) + 1;
    std::vector<std::array<uint32_t, 4>> sum(stride * wide.h);  // along each row; it may go round, the differences do not
    rows(wide.h, [&](int y) {
        std::array<uint32_t, 4>* o = sum.data() + stride * y;
        for (int x = 0; x < wide.w; ++x) {
            const uint8_t* p = in.at(wide.x + x, wide.y + y);
            for (size_t c = 0; c < 3; ++c) o[x + 1][c] = o[x][c] + static_cast<uint32_t>(p[c]) * p[3];
            o[x + 1][3] = o[x][3] + p[3];
        }
    });
    rows(r.h, [&](int y) {
        for (int x = 0; x < r.w; ++x) {
            std::array<uint64_t, 4> s{};
            for (const Run& k : runs) { const auto* row = sum.data() + stride * (y + radius + k.y) + x + radius; for (size_t c = 0; c < 4; ++c) s[c] += row[k.to][c] - row[k.from][c]; }
            uint8_t* o = out.data() + (static_cast<size_t>(y) * r.w + x) * 4;
            for (size_t c = 0; c < 3; ++c) o[c] = s[3] ? static_cast<uint8_t>((s[c] + s[3] / 2) / s[3]) : 0;
            o[3] = static_cast<uint8_t>((s[3] + static_cast<uint64_t>(count) / 2) / static_cast<uint64_t>(count));
        }
    });
}
// ---- Lens Correction: from every point of the picture as it should be, to where the lens put it
void lensCorrection(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w - 1) / 2, cy = static_cast<float>(r.y) + static_cast<float>(r.h - 1) / 2, half = std::max(1.0f, std::hypot(static_cast<float>(r.w), static_cast<float>(r.h)) / 2);
    const float bend = -n("distortion") / 100 * 0.3f, turn = n("angle") * kPi / 180, cs = std::cos(turn), sn = std::sin(turn), scale = 100 / n("scale"), up = n("vertical") / 100 * 0.45f, side = n("horizontal") / 100 * 0.45f;
    const std::array<float, 3> fringe{1 + n("red") / 100 * 0.006f, 1 + n("green") / 100 * 0.006f, 1 + n("blue") / 100 * 0.006f};
    const bool apart = fringe[0] != 1 || fringe[1] != 1 || fringe[2] != 1;
    const float dark = n("vignette") / 100, middle = n("midpoint") / 100;
    const std::string_view edge = f.word("edge");
    const Rect all = in.have;
    const auto take = [&](float u, float v) {
        const float x = cx + u * half, y = cy + v * half;
        if (edge != "extend" && (x < static_cast<float>(all.x) - 0.5f || y < static_cast<float>(all.y) - 0.5f || x > static_cast<float>(all.right()) - 0.5f || y > static_cast<float>(all.bottom()) - 0.5f)) { const float c = edge == "white" ? 255.0f : 0.0f; return Px{c, c, c, edge == "clear" ? 0.0f : 255.0f}; }
        return between(in, all, std::clamp(x, static_cast<float>(all.x), static_cast<float>(all.right() - 1)), std::clamp(y, static_cast<float>(all.y), static_cast<float>(all.bottom() - 1)), Edge::Repeat);
    };
    each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
        const float px = (static_cast<float>(x) - cx) / half * scale, py = (static_cast<float>(y) - cy) / half * scale;
        float u = px * cs + py * sn, v = -px * sn + py * cs;
        const float w = std::max(0.05f, 1 + v * up + u * side);
        u /= w;
        v /= w;
        const float k = 1 + bend * (u * u + v * v);
        u *= k;
        v *= k;
        Px c = take(u * (apart ? fringe[1] : 1), v * (apart ? fringe[1] : 1));
        if (apart) { c[0] = take(u * fringe[0], v * fringe[0])[0]; c[2] = take(u * fringe[2], v * fringe[2])[2]; }
        if (dark != 0) {  // how much light the lens lost there, given back or taken
            const float t = eased(middle * 0.9f - 0.35f, middle * 0.9f + 0.75f, std::hypot(u, v)), g = dark > 0 ? 1 + dark * t * 1.5f : 1 + dark * t;
            for (size_t q = 0; q < 3; ++q) c[q] = std::min(c[3], c[q] * g);
        }
        store(c, o);
    });
}
void ntsc(const Source& in, const Rect& r, std::span<uint8_t> out) {
    // A television cannot show a colour whose wave goes past what the signal may hold: such a one is made paler.
    each(in, r, out, [&](int, int, const uint8_t* p, uint8_t* o) {
        const float R = p[0] / 255.0f, G = p[1] / 255.0f, B = p[2] / 255.0f, y = 0.299f * R + 0.587f * G + 0.114f * B, i = 0.596f * R - 0.274f * G - 0.322f * B, q = 0.211f * R - 0.523f * G + 0.312f * B, wave = std::hypot(i, q);
        const float level = 7.5f + 92.5f * y, room = std::min(110 - level, level + 20) / 92.5f;
        if (wave <= room || wave <= 0) return;
        const float k = std::max(0.0f, room / wave);
        for (size_t c = 0; c < 3; ++c) o[c] = to8((y + (p[c] / 255.0f - y) * k) * 255);
    });
}
}  // namespace

const std::vector<FilterType>& moreFilters() {
    static const std::vector<V> spot{{"x", "Centre across", 0, 100, 50, "%", {}}, {"y", "Centre down", 0, 100, 50, "%", {}}};
    static const std::vector<FilterType> all{
        {"lensBlur", "Lens Blur", {{"radius", "Radius", 0, 100, 15, "px", {}}, {"shape", "Shape", 0, 0, 0, "", {{"hexagon", "Hexagon (6)"}, {"triangle", "Triangle (3)"}, {"square", "Square (4)"}, {"pentagon", "Pentagon (5)"}, {"heptagon", "Heptagon (7)"}, {"octagon", "Octagon (8)"}}}, {"curvature", "Blade curvature", 0, 100, 0, "", {}}, {"rotation", "Rotation", 0, 360, 0, "\u00B0", {}}, {"brightness", "Specular brightness", 0, 100, 0, "", {}}, {"threshold", "Specular threshold", 0, 255, 255, "", {}}, {"noise", "Noise", 0, 100, 0, "%", {}}, {"spread", "Distribution", 0, 0, 0, "", {{"uniform", "Uniform"}, {"gaussian", "Gaussian"}}}, {"mono", "Monochromatic", 0, 1, 0, "on", {}}}},
        {"tiltShift", "Tilt-Shift", {{"blur", "Blur", 0, 500, 15, "px", {}}, {"y", "Centre down", 0, 100, 50, "%", {}}, {"angle", "Angle", -180, 180, 0, "\u00B0", {}}, {"sharp", "Sharp area", 0, 100, 20, "%", {}}, {"soft", "Transition", 1, 100, 25, "%", {}}, {"other", "Lower half", 0, 0, 0, "", {{"both", "Blurred too"}, {"none", "Left sharp"}}}}, true},
        {"iris", "Iris Blur", {{"blur", "Blur", 0, 500, 15, "px", {}}, {"x", "Centre across", 0, 100, 50, "%", {}}, {"y", "Centre down", 0, 100, 50, "%", {}}, {"across", "Width", 1, 200, 70, "%", {}}, {"down", "Height", 1, 200, 70, "%", {}}, {"angle", "Angle", -180, 180, 0, "\u00B0", {}}, {"feather", "Transition", 0, 100, 40, "%", {}}, {"square", "Roundness", 0, 100, 0, "", {}}}, true},
        {"field", "Field Blur", {{"blur", "Blur, first pin", 0, 500, 0, "px", {}}, {"x", "First pin across", 0, 100, 30, "%", {}}, {"y", "First pin down", 0, 100, 70, "%", {}}, {"blur2", "Blur, second pin", 0, 500, 30, "px", {}}, {"x2", "Second pin across", 0, 100, 70, "%", {}}, {"y2", "Second pin down", 0, 100, 20, "%", {}}}, true},
        {"path", "Path Blur", {{"speed", "Speed", 0, 500, 50, "%", {}}, {"angle", "Angle", -180, 180, 0, "\u00B0", {}}, {"bend", "Bend", -180, 180, 0, "\u00B0", {}}, {"taper", "Taper", 0, 100, 0, "%", {}}}},
        {"spin", "Spin Blur", {{"angle", "Blur angle", 0, 360, 15, "\u00B0", {}}, {"x", "Centre across", 0, 100, 50, "%", {}}, {"y", "Centre down", 0, 100, 50, "%", {}}, {"across", "Width", 1, 200, 60, "%", {}}, {"down", "Height", 1, 200, 60, "%", {}}, {"feather", "Transition", 0, 100, 30, "%", {}}}, true},
        {"shear", "Shear", {{"top", "Top", -64, 64, 0, "", {}}, {"upper", "Upper quarter", -64, 64, 0, "", {}}, {"middle", "Middle", -64, 64, 20, "", {}}, {"lower", "Lower quarter", -64, 64, 0, "", {}}, {"bottom", "Bottom", -64, 64, 0, "", {}}, {"outside", "Undefined areas", 0, 0, 0, "", kOutside}}, true},
        {"reduceNoise", "Reduce Noise", {{"strength", "Strength", 0, 10, 6, "", {}}, {"details", "Preserve details", 0, 100, 60, "%", {}}, {"colour", "Reduce color noise", 0, 100, 45, "%", {}}, {"sharpen", "Sharpen details", 0, 100, 25, "%", {}}, {"jpeg", "Remove JPEG artifact", 0, 1, 0, "on", {}}}},
        {"smartSharpen", "Smart Sharpen", {{"amount", "Amount", 1, 500, 100, "%", {}}, {"radius", "Radius", 0.1, 64, 1, "px", {}}, {"noise", "Reduce noise", 0, 100, 10, "%", {}}, {"remove", "Remove", 0, 0, 0, "", {{"lens", "Lens Blur"}, {"gaussian", "Gaussian Blur"}, {"motion", "Motion Blur"}}}, {"angle", "Angle, motion blur", -360, 360, 0, "\u00B0", {}}, {"shadowFade", "Shadows, fade amount", 0, 100, 0, "%", {}}, {"shadowWidth", "Shadows, tonal width", 0, 100, 50, "%", {}}, {"lightFade", "Highlights, fade amount", 0, 100, 0, "%", {}}, {"lightWidth", "Highlights, tonal width", 0, 100, 50, "%", {}}}},
        {"oilPaint", "Oil Paint", {{"stylization", "Stylization", 0.1, 10, 4, "", {}}, {"cleanliness", "Cleanliness", 0, 10, 5, "", {}}, {"scale", "Scale", 0.1, 10, 1, "", {}}, {"bristle", "Bristle detail", 0, 10, 2, "", {}}, {"lighting", "Lighting", 0, 1, 1, "on", {}}, {"angle", "Angle", -180, 180, -60, "\u00B0", {}}, {"shine", "Shine", 0, 10, 1.3, "", {}}}},
        {"extrude", "Extrude", {{"kind", "Type", 0, 0, 0, "", {{"blocks", "Blocks"}, {"pyramids", "Pyramids"}}}, {"size", "Size", 2, 255, 30, "px", {}}, {"depth", "Depth", 1, 255, 30, "", {}}, {"height", "Depth is", 0, 0, 0, "", {{"random", "Random"}, {"level", "Level-based"}}}, {"solid", "Solid front faces", 0, 1, 0, "on", {}}, {"whole", "Mask incomplete blocks", 0, 1, 0, "on", {}}}, true},
        {"lensFlare", "Lens Flare", {{"brightness", "Brightness", 10, 300, 100, "%", {}}, {"x", "Centre across", 0, 100, 30, "%", {}}, {"y", "Centre down", 0, 100, 30, "%", {}}, {"lens", "Lens type", 0, 0, 0, "", {{"zoom", "50-300mm Zoom"}, {"short", "35mm Prime"}, {"long", "105mm Prime"}, {"film", "Movie Prime"}}}}, true},
        {"lighting", "Lighting Effects", {{"kind", "Light", 0, 0, 0, "", {{"spot", "Spot"}, {"point", "Point"}, {"infinite", "Infinite"}}}, {"intensity", "Intensity", -100, 100, 25, "", {}}, {"exposure", "Exposure", -100, 100, 0, "", {}}, {"gloss", "Gloss", 0, 100, 0, "", {}}, {"ambience", "Ambience", -100, 100, 0, "", {}}, {"x", "Centre across", 0, 100, 50, "%", {}}, {"y", "Centre down", 0, 100, 50, "%", {}}, {"size", "Reach", 5, 300, 100, "%", {}}, {"angle", "Angle", -180, 180, 45, "\u00B0", {}}, {"tinted", "Foreground color light", 0, 1, 0, "on", {}}, {"texture", "Texture", 0, 0, 0, "", {{"none", "None"}, {"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}}}, {"height", "Height", 0, 100, 50, "", {}}}, true},
        {"deinterlace", "De-Interlace", {{"drop", "Eliminate", 0, 0, 0, "", {{"odd", "Odd fields"}, {"even", "Even fields"}}}, {"make", "Create new fields by", 0, 0, 0, "", {{"interpolation", "Interpolation"}, {"duplication", "Duplication"}}}}, true},
        {"ntsc", "NTSC Colors", {}},
        {"shapeBlur", "Shape Blur", {{"radius", "Radius", 1, 300, 10, "px", {}}, {"shape", "Shape", 0, 0, 0, "", {{"circle", "Circle"}, {"square", "Square"}, {"triangle", "Triangle"}, {"diamond", "Diamond"}, {"star", "Star"}, {"heart", "Heart"}, {"ring", "Ring"}, {"cross", "Cross"}, {"drop", "Drop"}}}}},
        {"custom", "Custom", [] {
             std::vector<V> v;
             for (size_t i = 0; i < kCells.size(); ++i) v.push_back({kCells[i], kPlaces[i], -999, 999, i == 12 ? 5.0 : i == 7 || i == 11 || i == 13 || i == 17 ? -1.0 : 0.0, "cell", {}});
             v.push_back({"scale", "Scale", 1, 9999, 1, "", {}});
             v.push_back({"offset", "Offset", -9999, 9999, 0, "", {}});
             return v;
         }()},
        {"lensCorrection", "Lens Correction", {{"distortion", "Remove Distortion", -100, 100, 0, "", {}}, {"red", "Fix Red/Cyan Fringe", -100, 100, 0, "", {}}, {"green", "Fix Green/Magenta Fringe", -100, 100, 0, "", {}}, {"blue", "Fix Blue/Yellow Fringe", -100, 100, 0, "", {}}, {"vignette", "Vignette Amount", -100, 100, 0, "", {}}, {"midpoint", "Vignette Midpoint", 0, 100, 50, "", {}}, {"vertical", "Vertical Perspective", -100, 100, 0, "", {}}, {"horizontal", "Horizontal Perspective", -100, 100, 0, "", {}}, {"angle", "Angle", -180, 180, 0, "\u00B0", {}}, {"scale", "Scale", 50, 150, 100, "%", {}}, {"edge", "Edge", 0, 0, 0, "", {{"extend", "Edge Extension"}, {"clear", "Transparency"}, {"black", "Black Color"}, {"white", "White Color"}}}}, true},
    };
    return all;
}
int moreReach(const Filter& f) {
    const std::string& t = f.type;
    if (t == "lensBlur") return static_cast<int>(f.number("radius")) + 4;
    if (t == "smartSharpen") return std::min(400, static_cast<int>(std::ceil(f.number("radius") * 3)) * 2 + 4);
    if (t == "reduceNoise") return 10;
    if (t == "oilPaint") return 42;
    if (t == "custom") return 2;
    if (t == "shapeBlur") return static_cast<int>(f.number("radius")) + 1;
    if (t == "path") return static_cast<int>(f.number("speed") * 0.3) + 3;
    return -1;
}
bool runMore(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const std::string& t = f.type;
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    if (t == "lensBlur") lensBlur(f, in, r, out);
    else if (t == "smartSharpen") smartSharpen(f, in, r, out);
    else if (t == "reduceNoise") reduceNoise(f, in, r, out);
    else if (t == "oilPaint") oilPaint(f, in, r, out);
    else if (t == "extrude") extrude(f, in, r, out);
    else if (t == "lensFlare") lensFlare(f, in, r, out);
    else if (t == "lighting") lighting(f, in, r, out);
    else if (t == "path") pathBlur(f, in, r, out);
    else if (t == "spin") spinBlur(f, in, r, out);
    else if (t == "shear") shear(f, in, r, out);
    else if (t == "ntsc") ntsc(in, r, out);
    else if (t == "custom") custom(f, in, r, out);
    else if (t == "shapeBlur") shapeBlur(f, in, r, out);
    else if (t == "lensCorrection") lensCorrection(f, in, r, out);
    else if (t == "deinterlace") {
        const int drop = f.word("drop") == "odd" ? 0 : 1;  // the first line is the first odd one
        const bool twice = f.word("make") == "duplication";
        each(in, r, out, [&](int x, int y, const uint8_t*, uint8_t* o) {
            const int row = y - r.y;
            if (row % 2 != drop) return;
            const int up = row > 0 ? y - 1 : y + 1, down = row + 1 < r.h ? y + 1 : y - 1;
            Px s{};
            add(s, load(in.at(x, twice ? down : up)), 0.5f);
            add(s, load(in.at(x, down)), 0.5f);
            store(s, o);
        });
    } else if (t == "tiltShift") {
        const float a = n("angle") * kPi / 180, cx = r.x + r.w / 2.0f, cy = r.y + r.h * n("y") / 100, sharp = r.h * n("sharp") / 200, soft = std::max(1.0f, r.h * n("soft") / 100);
        const bool one = f.word("other") == "none";
        unevenly(in, r, n("blur"), out, [&](float x, float y) { const float d = (x - cx) * std::sin(a) + (y - cy) * std::cos(a); return one && d > 0 ? 0.0f : eased(sharp, sharp + soft, std::fabs(d)); });
    } else if (t == "iris") {
        const float a = n("angle") * kPi / 180, cx = r.x + r.w * n("x") / 100, cy = r.y + r.h * n("y") / 100, w = std::max(1.0f, r.w * n("across") / 200), h = std::max(1.0f, r.h * n("down") / 200), power = 2 + n("square") / 100 * 6, from = 1 - n("feather") / 100;
        unevenly(in, r, n("blur"), out, [&](float x, float y) { const float dx = x - cx, dy = y - cy, u = std::fabs(dx * std::cos(a) - dy * std::sin(a)) / w, v = std::fabs(dx * std::sin(a) + dy * std::cos(a)) / h; return eased(from, 1.001f, std::pow(std::pow(u, power) + std::pow(v, power), 1 / power)); });
    } else if (t == "field") {
        const float most = std::max(n("blur"), n("blur2")), x0 = r.x + r.w * n("x") / 100, y0 = r.y + r.h * n("y") / 100, dx = r.x + r.w * n("x2") / 100 - x0, dy = r.y + r.h * n("y2") / 100 - y0, len = std::max(1.0f, dx * dx + dy * dy);
        if (most > 0) unevenly(in, r, most, out, [&](float x, float y) { return mix(n("blur"), n("blur2"), std::clamp(((x - x0) * dx + (y - y0) * dy) / len, 0.0f, 1.0f)) / most; });
        else each(in, r, out, [](int, int, const uint8_t*, uint8_t*) {});
    } else return false;
    return true;
}
}  // namespace qd::photo::parts

#include "FiltersGallery.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "FilterParts.h"

// Every one of them works on tiles of the page, each with as much round it as it looks at, and nothing in it depends on
// where the tile begins: a part of the picture comes out as it does in the whole, and a large picture needs no more memory.
namespace qd::photo::parts {
namespace {
using V = FilterValue;
constexpr int kTile = 384;

float eased(float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
float mix(float a, float b, float k) { return a + (b - a) * k; }

struct Grey {
    Rect at;
    std::vector<float> v;
    explicit Grey(const Rect& r) : at(r), v(static_cast<size_t>(r.w) * r.h) {}
    size_t index(int x, int y) const { return static_cast<size_t>(std::clamp(y - at.y, 0, at.h - 1)) * at.w + std::clamp(x - at.x, 0, at.w - 1); }
    float of(int x, int y) const { return v[index(x, y)]; }
};
using Rgb = std::array<float, 3>;
Rgb mixed3(const Rgb& a, const Rgb& b, float k) { return {mix(a[0], b[0], k), mix(a[1], b[1], k), mix(a[2], b[2], k)}; }
Rgb times(const Rgb& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
Rgb plus(const Rgb& a, float k) { return {a[0] + k, a[1] + k, a[2] + k}; }
float light(const Rgb& c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }

struct Pic {  // colours 0 .. 1 of a piece of the page
    Rect at;
    std::vector<Rgb> v;
    explicit Pic(const Rect& r) : at(r), v(static_cast<size_t>(r.w) * r.h) {}
    size_t index(int x, int y) const { return static_cast<size_t>(std::clamp(y - at.y, 0, at.h - 1)) * at.w + std::clamp(x - at.x, 0, at.w - 1); }
    const Rgb& of(int x, int y) const { return v[index(x, y)]; }
    Rgb between(float x, float y) const {
        const float fx = std::floor(x), fy = std::floor(y), kx = x - fx, ky = y - fy;
        const auto i = static_cast<int>(fx), j = static_cast<int>(fy);
        return mixed3(mixed3(of(i, j), of(i + 1, j), kx), mixed3(of(i, j + 1), of(i + 1, j + 1), kx), ky);
    }
};
template <typename Fn>  // fn(x, y) -> the colour there
Pic made(const Rect& r, Fn&& fn) { Pic p(r); size_t i = 0; for (int y = r.y; y < r.bottom(); ++y) for (int x = r.x; x < r.right(); ++x) p.v[i++] = fn(x, y); return p; }
template <typename Fn>
Grey toned(const Rect& r, Fn&& fn) { Grey p(r); size_t i = 0; for (int y = r.y; y < r.bottom(); ++y) for (int x = r.x; x < r.right(); ++x) p.v[i++] = fn(x, y); return p; }
Grey lights(const Pic& p) { Grey g(p.at); for (size_t i = 0; i < g.v.size(); ++i) g.v[i] = light(p.v[i]); return g; }

// ---- soft: three boxes one after the other. The sums are of whole numbers, so they are the same wherever a tile begins.
void boxed(std::vector<int32_t>& v, int w, int h, int r, int each) {
    if (r < 1) return;
    std::vector<int32_t> line(static_cast<size_t>(std::max(w, h)));
    const auto pass = [&](size_t from, size_t step, int n) {
        for (int c = 0; c < each; ++c) {
            const size_t at = from * each + c, by = step * each;
            for (int i = 0; i < n; ++i) line[i] = v[at + by * i];
            int64_t sum = 0;
            const auto kept_ = [&](int i) { return static_cast<int64_t>(line[std::clamp(i, 0, n - 1)]); };
            for (int i = -r; i <= r; ++i) sum += kept_(i);
            const int64_t size = 2 * r + 1;
            for (int i = 0; i < n; ++i) { v[at + by * i] = static_cast<int32_t>((sum + size / 2) / size); sum += kept_(i + r + 1) - kept_(i - r); }
        }
    };
    for (int y = 0; y < h; ++y) pass(static_cast<size_t>(y) * w, 1, w);
    for (int x = 0; x < w; ++x) pass(static_cast<size_t>(x), static_cast<size_t>(w), h);
}
std::array<int, 3> boxesOf(float sigma) {  // the widths that come nearest to a bell of this size
    const float ideal = std::sqrt(4 * sigma * sigma + 1);
    int low = static_cast<int>(ideal);
    if (low % 2 == 0) --low;
    low = std::max(1, low);
    const auto l = static_cast<float>(low);
    const int m = std::clamp(static_cast<int>(std::lround((12 * sigma * sigma - 3 * l * l - 12 * l - 9) / (-4 * l - 4))), 0, 3);
    std::array<int, 3> r{};
    for (int i = 0; i < 3; ++i) r[static_cast<size_t>(i)] = ((i < m ? low : low + 2) - 1) / 2;
    return r;
}
int softReach(float sigma) { const auto b = boxesOf(sigma); return b[0] + b[1] + b[2]; }
constexpr float kFine = 65536;
Grey soft(const Grey& g, float sigma) {
    if (sigma < 0.3f) return g;
    std::vector<int32_t> q(g.v.size());
    std::ranges::transform(g.v, q.begin(), [](float v) { return static_cast<int32_t>(std::floor(v * kFine + 0.5f)); });
    for (const int r : boxesOf(sigma)) boxed(q, g.at.w, g.at.h, r, 1);
    Grey o(g.at);
    std::ranges::transform(q, o.v.begin(), [](int32_t v) { return static_cast<float>(v) / kFine; });
    return o;
}
Pic soft(const Pic& p, float sigma) {
    if (sigma < 0.3f) return p;
    std::vector<int32_t> q(p.v.size() * 3);
    for (size_t i = 0; i < p.v.size(); ++i) for (size_t c = 0; c < 3; ++c) q[i * 3 + c] = static_cast<int32_t>(std::floor(p.v[i][c] * kFine + 0.5f));
    for (const int r : boxesOf(sigma)) boxed(q, p.at.w, p.at.h, r, 3);
    Pic o(p.at);
    for (size_t i = 0; i < p.v.size(); ++i) for (size_t c = 0; c < 3; ++c) o.v[i][c] = static_cast<float>(q[i * 3 + c]) / kFine;
    return o;
}

// ---- daubs of paint: every pixel takes the mean of the calmest of the eight squares that touch it, so edges stay
Pic daubed(const Pic& p, int r) {
    if (r < 1) return p;
    const int w = p.at.w, h = p.at.h, stride = w + 1;
    std::vector<std::array<int64_t, 5>> sum(static_cast<size_t>(stride) * (h + 1));
    for (int y = 0; y < h; ++y) {
        std::array<int64_t, 5> row{};
        for (int x = 0; x < w; ++x) {
            const Rgb& c = p.v[static_cast<size_t>(y) * w + x];
            const auto l = static_cast<int64_t>(std::lround(light(c) * 1023));
            for (size_t k = 0; k < 3; ++k) row[k] += std::lround(c[k] * 4095);
            row[3] += l;
            row[4] += l * l;
            for (size_t k = 0; k < 5; ++k) sum[static_cast<size_t>(y + 1) * stride + x + 1][k] = sum[static_cast<size_t>(y) * stride + x + 1][k] + row[k];
        }
    }
    const int d = r + 1, half = d / 2;
    const std::array<std::array<int, 2>, 8> places{{{-r, -r}, {0, -r}, {-r, 0}, {0, 0}, {-half, -r}, {-half, 0}, {-r, -half}, {0, -half}}};
    Pic o(p.at);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            double least = 1e30;
            Rgb best{};
            for (const auto& [px, py] : places) {
                const int x0 = std::clamp(x + px, 0, w - 1), y0 = std::clamp(y + py, 0, h - 1), x1 = std::clamp(x + px + d, x0 + 1, w), y1 = std::clamp(y + py + d, y0 + 1, h);
                const auto &a = sum[static_cast<size_t>(y0) * stride + x0], &b = sum[static_cast<size_t>(y0) * stride + x1], &c = sum[static_cast<size_t>(y1) * stride + x0], &e = sum[static_cast<size_t>(y1) * stride + x1];
                const double n = static_cast<double>(x1 - x0) * (y1 - y0);
                const auto of = [&](size_t k) { return static_cast<double>(e[k] - b[k] - c[k] + a[k]) / n; };
                const double m = of(3), spread = of(4) - m * m;
                if (spread < least) { least = spread; best = {static_cast<float>(of(0) / 4095), static_cast<float>(of(1) / 4095), static_cast<float>(of(2) / 4095)}; }
            }
            o.v[static_cast<size_t>(y) * w + x] = best;
        }
    return o;
}

// ---- strokes
struct Way { float x, y; };
Way way(float degrees) { const float a = degrees * kPi / 180; return {std::cos(a), -std::sin(a)}; }
// Long marks lying one way, 0 .. 1: along each line chances that change slowly, and every line begins them elsewhere.
float marks(int x, int y, const Way& d, float length, float width, uint32_t seed) {
    const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
    const float u = (fx * d.x + fy * d.y) / length, v = (fy * d.x - fx * d.y) / width, line = std::floor(v);
    const auto of = [&](int j) {
        const float at = u + chance(j, 7, seed) * 13, i = std::floor(at);
        float k = at - i;
        k = k * k * (3 - 2 * k);
        return mix(chance(static_cast<int>(i), j, seed + 1), chance(static_cast<int>(i) + 1, j, seed + 1), k);
    };
    const auto j = static_cast<int>(line);
    return mix(of(j), of(j + 1), v - line);
}
// The picture pulled along a direction. Some pixels leave much more paint than others, which is what makes single hairs seen.
Rgb pulled(const Pic& p, int x, int y, const Way& d, int length, uint32_t seed) {
    Rgb s{};
    float all = 0;
    const int half = length / 2;
    for (int i = -half; i <= length - half; ++i) {
        const int px = x + static_cast<int>(std::lround(d.x * static_cast<float>(i))), py = y + static_cast<int>(std::lround(d.y * static_cast<float>(i)));
        const float n = chance(px, py, seed), k = 0.04f + n * n * n;
        const Rgb& c = p.of(px, py);
        for (size_t q = 0; q < 3; ++q) s[q] += c[q] * k;
        all += k;
    }
    return times(s, 1 / all);
}
Pic crisp(const Pic& p, float amount, float sigma = 1.2f) {
    if (amount <= 0) return p;
    const Pic s = soft(p, sigma);
    Pic o(p.at);
    for (size_t i = 0; i < p.v.size(); ++i) for (size_t c = 0; c < 3; ++c) o.v[i][c] = std::clamp(p.v[i][c] + (p.v[i][c] - s.v[i][c]) * amount, 0.0f, 1.0f);
    return o;
}
// How strong an edge is here, about 0 .. 1 for a plain step.
float edgeAt(const Grey& g, int x, int y, int d) {
    const float a = g.of(x + d, y) - g.of(x - d, y), b = g.of(x, y + d) - g.of(x, y - d), c = g.of(x + d, y + d) - g.of(x - d, y - d), e = g.of(x + d, y - d) - g.of(x - d, y + d);
    return std::sqrt(a * a + b * b + 0.5f * (c * c + e * e)) * 0.7f;
}

// ---- what a surface is made of: how high it is, 0 .. 1
float surface(std::string_view kind, float x, float y, float scale) {
    x /= scale;
    y /= scale;
    const auto grit = [&](float size, uint32_t seed) { return smoothNoise(x / size, y / size, seed); };
    if (kind == "brick") {
        const float row = std::floor(y / 14), bx = x / 32 + (static_cast<int>(row) % 2 ? 0.5f : 0.0f), kx = (bx - std::floor(bx)) * 32, ky = y - row * 14;
        const float side = std::min({kx, 32 - kx, ky, 14 - ky});
        return eased(0.4f, 2.2f, side) * (0.75f + 0.25f * grit(2.2f, 31));
    }
    if (kind == "burlap") {
        const float a = marks(whole(x), whole(y), {1, 0}, 9, 2.2f, 41), b = marks(whole(x), whole(y), {0, 1}, 9, 2.2f, 43);
        return 0.5f * (a + b) + 0.12f * (std::sin(x * 1.6f) * std::sin(y * 1.6f));
    }
    if (kind == "canvas") {
        const float u = x * kPi / 3, v = y * kPi / 3;
        const bool over = (static_cast<int>(std::floor(x / 3)) + static_cast<int>(std::floor(y / 3))) % 2 == 0;
        const float a = std::fabs(std::sin(u)), b = std::fabs(std::sin(v));
        return (over ? 0.35f + 0.55f * b : 0.35f + 0.55f * a) * (0.8f + 0.2f * grit(1.7f, 47));
    }
    if (kind == "blocks") { const float u = x / 16 - std::floor(x / 16), v = y / 16 - std::floor(y / 16); return 0.5f * (u + v); }
    if (kind == "tinyLens") { const float u = x / 8 - std::floor(x / 8) - 0.5f, v = y / 8 - std::floor(y / 8) - 0.5f; return std::sqrt(std::max(0.0f, 0.25f - u * u - v * v)) * 2; }
    if (kind == "frosted") return 0.6f * grit(4.5f, 53) + 0.4f * grit(2.0f, 59);
    return 0.45f * grit(1.6f, 61) + 0.35f * grit(3.1f, 67) + 0.2f * grit(6.5f, 71);  // sandstone
}
const std::vector<V::Choice> kLights{{"bottom", "Bottom"}, {"bottomLeft", "Bottom Left"}, {"left", "Left"}, {"topLeft", "Top Left"}, {"top", "Top"}, {"topRight", "Top Right"}, {"right", "Right"}, {"bottomRight", "Bottom Right"}};
Way towards(std::string_view from) {  // to where the light comes from
    const float x = from.find("eft") != from.npos ? -1.0f : from.find("ight") != from.npos ? 1.0f : 0.0f, y = from.starts_with("top") ? -1.0f : from.starts_with("bottom") ? 1.0f : 0.0f, n = std::max(1.0f, std::hypot(x, y));
    return {x / n, y / n};
}
template <typename Fn>  // over it is lighter on the side of the light, below nought on the other
float slope(Fn&& high, int x, int y, const Way& l) {
    const float dx = high(x - 1, y) - high(x + 1, y), dy = high(x, y - 1) - high(x, y + 1);
    return (dx * l.x + dy * l.y) * -1;
}
struct Ground {  // the texture some of them are painted on
    std::string_view kind;
    float scale, relief, sign;
    Way l;
    Ground(const Filter& f, float strongest) : kind(f.word("texture")), scale(static_cast<float>(f.number("scaling")) / 100), relief(static_cast<float>(f.number("relief")) / 50 * strongest), sign(f.number("invert") >= 0.5 ? -1.0f : 1.0f), l(towards(f.word("light"))) {}
    float high(int x, int y) const { return surface(kind, static_cast<float>(x), static_cast<float>(y), scale) * sign; }
    float shade(int x, int y) const { return relief > 0 ? slope([&](int a, int b) { return high(a, b); }, x, y, l) * relief : 0.0f; }
};

// ---- cells: a point in every square of a grid, and the nearest of them
struct Near { float first = 1e9f, second = 1e9f; int i = 0, j = 0; float x = 0, y = 0; };
Near nearest(float x, float y, float cell, uint32_t seed) {
    Near n;
    const auto ci = static_cast<int>(std::floor(x / cell)), cj = static_cast<int>(std::floor(y / cell));
    for (int j = cj - 2; j <= cj + 2; ++j)
        for (int i = ci - 2; i <= ci + 2; ++i) {
            const float px = (static_cast<float>(i) + 0.15f + 0.7f * chance(i, j, seed)) * cell, py = (static_cast<float>(j) + 0.15f + 0.7f * chance(i, j, seed + 9)) * cell, d = std::hypot(px - x, py - y);
            if (d < n.first) { n.second = n.first; n.first = d; n.i = i; n.j = j; n.x = px; n.y = py; } else n.second = std::min(n.second, d);
        }
    return n;
}
float poster(float v, float levels) { return std::floor(std::clamp(v, 0.0f, 1.0f) * (levels - 1) + 0.5f) / (levels - 1); }

struct Job {
    const Filter& f;
    Rect page;  // all that is filtered: some have a middle
    Rgb front, back;
    float n(const char* k) const { return static_cast<float>(f.number(k)); }
    uint32_t seed(uint32_t k) const { return f.seed * 97 + k; }
};
using Work = Pic (*)(const Job&, const Pic&);
struct Entry { FilterType type; Work work; int (*reach)(const Filter&); };

int atMost(double v) { return static_cast<int>(std::ceil(v)); }
Pic withTexture(const Job& j, const Pic& p, float texture) {  // Dry Brush, Fresco and Watercolor: 1 leaves it smooth
    if (texture <= 1) return p;
    const float k = (texture - 1) * 0.09f;
    return made(p.at, [&](int x, int y) { return plus(p.of(x, y), (surface("sandstone", static_cast<float>(x), static_cast<float>(y), 1) - 0.5f) * k * 2 + (chance(x, y, j.seed(3)) - 0.5f) * k * 0.5f); });
}
// Lights that are pushed towards white: the wider the area, the lower they begin.
Rgb lifted(const Rgb& c, float area, float intensity) { const float from = 1 - area / 20 * 0.85f, k = area > 0 ? eased(from - 0.15f, from + 0.35f, light(c)) * intensity / 10 : 0; return mixed3(c, {1, 1, 1}, k * 0.8f); }
Rgb contrasted(const Rgb& c, float k, float middle = 0.5f) { return {(c[0] - middle) * k + middle, (c[1] - middle) * k + middle, (c[2] - middle) * k + middle}; }

const std::vector<V::Choice> kTextures{{"brick", "Brick"}, {"burlap", "Burlap"}, {"canvas", "Canvas"}, {"sandstone", "Sandstone"}};
std::vector<V> onGround(std::vector<V> own, double relief) {
    own.push_back({"texture", "Texture", 0, 0, 2, "", kTextures});
    own.push_back({"scaling", "Scaling", 50, 200, 100, "%", {}});
    own.push_back({"relief", "Relief", 0, 50, relief, "", {}});
    own.push_back({"light", "Light", 0, 0, 4, "", kLights});
    own.push_back({"invert", "Invert", 0, 1, 0, "on", {}});
    return own;
}
const std::vector<V::Choice> kStrokes{{"right", "Right Diagonal"}, {"horizontal", "Horizontal"}, {"left", "Left Diagonal"}, {"vertical", "Vertical"}};
Way strokeWay(std::string_view w) { return way(w == "horizontal" ? 0 : w == "left" ? 135 : w == "vertical" ? 90 : 45); }

const std::vector<Entry>& entries() {
    static const std::vector<Entry> all{
        // ---- Artistic
        {{"colouredPencil", "Colored Pencil", {{"width", "Pencil Width", 1, 24, 4, "", {}}, {"pressure", "Stroke Pressure", 0, 15, 8, "", {}}, {"paper", "Paper Brightness", 0, 50, 25, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float w = 0.8f + j.n("width") * 0.22f, press = j.n("pressure") / 15;
             const Pic s = soft(p, 0.7f);
             const Grey g = lights(s);
             const Rgb paper = times(j.back, j.n("paper") / 50);
             return made(p.at, [&](int x, int y) {
                 const float e = std::min(1.0f, edgeAt(g, x, y, 1) * 4), a = marks(x, y, way(45), 14, w, j.seed(1)), b = marks(x, y, way(-45), 14, w, j.seed(5)), hatch = std::max(a, b * (0.75f + 0.25f * e));
                 return mixed3(paper, s.of(x, y), eased(0.95f - press * 0.75f - e * 0.45f, 1.15f - press * 0.6f - e * 0.35f, hatch) * (0.55f + 0.45f * press));
             });
         }, [](const Filter&) { return 5; }},
        {{"cutout", "Cutout", {{"levels", "Number of Levels", 2, 8, 4, "", {}}, {"simplicity", "Edge Simplicity", 0, 10, 4, "", {}}, {"fidelity", "Edge Fidelity", 1, 3, 2, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const int r = whole(1 + j.n("simplicity") * 1.1f);
             const Pic s = soft(daubed(daubed(p, r), r), 0.6f + (3 - j.n("fidelity")) * (0.4f + j.n("simplicity") * 0.22f));
             const float n = j.n("levels");
             return made(p.at, [&](int x, int y) {  // flat paper: few lights, and few colours
                 const Rgb& c = s.of(x, y);
                 const float l = light(c), flat = poster(l, n), tones = n * 3 + 2;
                 Rgb o{};
                 for (size_t k = 0; k < 3; ++k) o[k] = flat + std::floor((c[k] - l) * tones + 0.5f) / tones;
                 return o;
             });
         }, [](const Filter& f) { return 2 * whole(1 + f.number("simplicity") * 1.1) + 16; }},
        {{"dryBrush", "Dry Brush", {{"size", "Brush Size", 0, 10, 2, "", {}}, {"detail", "Brush Detail", 0, 10, 8, "", {}}, {"texture", "Texture", 1, 3, 1, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const int r = whole(1 + j.n("size") * 0.8f);
             const Pic s = daubed(daubed(p, r), std::max(1, r / 2));
             const float detail = j.n("detail") / 10, tones = 6 + j.n("detail") * 2.4f;
             return withTexture(j, made(p.at, [&](int x, int y) { const Rgb c = mixed3(s.of(x, y), p.of(x, y), detail * 0.18f); Rgb o{}; for (size_t k = 0; k < 3; ++k) o[k] = mix(c[k], poster(c[k], tones), 0.65f); return o; }), j.n("texture"));
         }, [](const Filter& f) { const int r = whole(1 + f.number("size") * 0.8); return r + r / 2 + 3; }},
        {{"filmGrain", "Film Grain", {{"grain", "Grain", 0, 20, 4, "", {}}, {"area", "Highlight Area", 0, 20, 0, "", {}}, {"intensity", "Intensity", 0, 10, 10, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float k = j.n("grain") / 20 * 0.75f, area = j.n("area"), strong = j.n("intensity");
             return made(p.at, [&](int x, int y) {
                 const Rgb c = lifted(p.of(x, y), area, strong);
                 return plus(c, (0.7f * chance(x, y, j.seed(1)) + 0.3f * chance(x / 2, y / 2, j.seed(2)) - 0.5f) * k * (1 - 0.6f * eased(0.75f, 1.0f, light(c))));
             });
         }, [](const Filter&) { return 1; }},
        {{"fresco", "Fresco", {{"size", "Brush Size", 0, 10, 2, "", {}}, {"detail", "Brush Detail", 0, 10, 8, "", {}}, {"texture", "Texture", 1, 3, 1, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const int r = whole(1 + j.n("size") * 0.8f);
             const Pic s = daubed(daubed(p, r), r);
             const Grey g = lights(s);
             const float detail = 1.2f + j.n("detail") * 0.22f;
             return withTexture(j, made(p.at, [&](int x, int y) { return times(contrasted(s.of(x, y), 1.45f, 0.6f), 1 - std::min(0.8f, std::max(0.0f, edgeAt(g, x, y, 1) - 0.03f) * detail)); }), j.n("texture"));
         }, [](const Filter& f) { return 2 * whole(1 + f.number("size") * 0.8) + 3; }},
        {{"neonGlow", "Neon Glow", {{"size", "Glow Size", -24, 24, 5, "", {}}, {"brightness", "Glow Brightness", 0, 50, 15, "", {}}, {"colour", "Glow Color", 0, 16777215, 0x2D5BFF, "colour", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float size = j.n("size"), k = j.n("brightness") / 15;
             const auto rgb = static_cast<uint32_t>(j.f.number("colour"));
             const Rgb glow{static_cast<float>(rgb >> 16 & 255) / 255, static_cast<float>(rgb >> 8 & 255) / 255, static_cast<float>(rgb & 255) / 255};
             const Grey g = soft(lights(p), 0.8f), wide = soft(g, 1 + std::fabs(size) * 0.7f);
             return made(p.at, [&](int x, int y) {  // outside the light things, or inside them when the size is below nought
                 const float d = (wide.of(x, y) - g.of(x, y)) * (size < 0 ? -1.0f : 1.0f), a = std::clamp(std::max(0.0f, d) * 3.2f * k + 0.10f * k * (size < 0 ? g.of(x, y) : 1 - g.of(x, y)), 0.0f, 1.0f);
                 return mixed3(mixed3(j.front, j.back, g.of(x, y) * 0.9f), glow, a);
             });
         }, [](const Filter& f) { return softReach(1 + static_cast<float>(std::fabs(f.number("size"))) * 0.7f) + softReach(0.8f) + 1; }},
        {{"paintDaubs", "Paint Daubs", {{"size", "Brush Size", 1, 50, 8, "", {}}, {"sharpness", "Sharpness", 0, 40, 7, "", {}}, {"brush", "Brush Type", 0, 0, 0, "", {{"simple", "Simple"}, {"lightRough", "Light Rough"}, {"darkRough", "Dark Rough"}, {"wideSharp", "Wide Sharp"}, {"wideBlurry", "Wide Blurry"}, {"sparkle", "Sparkle"}}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const std::string_view b = j.f.word("brush");
             const bool wide = b.starts_with("wide");
             const int r = std::max(1, whole(j.n("size") * (wide ? 0.5f : 0.32f)));
             Pic s = daubed(p, r);
             if (b == "wideBlurry") s = soft(s, 1 + static_cast<float>(r) * 0.35f);
             s = crisp(s, j.n("sharpness") / 40 * (b == "wideSharp" ? 6.0f : 4.0f), 1.6f);
             if (b == "simple" || wide) return s;
             return made(p.at, [&](int x, int y) {
                 const Rgb& c = s.of(x, y);
                 const float m = marks(x, y, way(45), 7, 1.6f, j.seed(1)), l = light(c);
                 if (b == "sparkle") return plus(contrasted(c, 1.25f), eased(0.72f, 0.95f, m) * eased(0.35f, 0.85f, l) * 0.8f);
                 return plus(c, (b == "lightRough" ? 1.0f : -1.0f) * eased(0.5f, 1.0f, m) * 0.28f);
             });
         }, [](const Filter& f) { const int r = std::max(1, whole(f.number("size") * (f.word("brush").starts_with("wide") ? 0.5 : 0.32))); return r + softReach(1 + static_cast<float>(r) * 0.35f) + 8; }},
        {{"paletteKnife", "Palette Knife", {{"size", "Stroke Size", 1, 50, 25, "", {}}, {"detail", "Stroke Detail", 1, 3, 3, "", {}}, {"softness", "Softness", 0, 10, 0, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float size = j.n("size"), off = (4 - j.n("detail")) * size * 0.07f, step = 3 + size * 0.25f;
             const int r = std::max(1, whole(size * 0.3f));
             const Pic rough = made(p.at, [&](int x, int y) { const auto fx = static_cast<float>(x), fy = static_cast<float>(y); return p.of(x + whole((smoothNoise(fx / step, fy / step, j.seed(1)) - 0.5f) * 2 * off), y + whole((smoothNoise(fx / step, fy / step, j.seed(2)) - 0.5f) * 2 * off)); });
             return soft(daubed(daubed(rough, r), r), j.n("softness") * 0.35f);
         }, [](const Filter& f) { return 2 * std::max(1, whole(f.number("size") * 0.3)) + atMost((4 - f.number("detail")) * f.number("size") * 0.07) + softReach(static_cast<float>(f.number("softness")) * 0.35f) + 3; }},
        {{"plasticWrap", "Plastic Wrap", {{"strength", "Highlight Strength", 0, 20, 15, "", {}}, {"detail", "Detail", 1, 15, 9, "", {}}, {"smoothness", "Smoothness", 1, 15, 7, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float detail = 7 + j.n("detail"), fine = 0.8f + j.n("smoothness") * 0.28f + (22 - detail) * 0.12f, k = j.n("strength") / 20;
             const Grey g = soft(lights(p), fine), wide = soft(g, fine * 1.8f);
             return made(p.at, [&](int x, int y) {
                 const float d = (g.of(x, y) - wide.of(x, y)) * detail, shine = eased(0.12f, 0.75f, std::fabs(d) * 2.2f), rim = slope([&](int a, int b) { return g.of(a, b); }, x, y, towards("topLeft"));
                 return plus(times(p.of(x, y), 1 - 0.15f * k), k * (shine * (d > 0 ? 0.75f : 0.18f) + std::clamp(rim * 9, -0.25f, 0.45f)));
             });
         }, [](const Filter& f) { const float fine = static_cast<float>(0.8 + f.number("smoothness") * 0.28 + (15 - f.number("detail")) * 0.12); return softReach(fine) + softReach(fine * 1.8f) + 2; }},
        {{"posterEdges", "Poster Edges", {{"thickness", "Edge Thickness", 0, 10, 2, "", {}}, {"intensity", "Edge Intensity", 0, 10, 1, "", {}}, {"posterization", "Posterization", 0, 6, 2, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float t = j.n("thickness"), dark = 0.35f + j.n("intensity") * 0.065f, levels = 3 + j.n("posterization") * 1.8f;
             const Grey g = soft(lights(p), 0.6f + t * 0.14f), wide = soft(g, 1 + t * 0.35f);
             return made(p.at, [&](int x, int y) {
                 const Rgb& c = p.of(x, y);
                 const float l = light(c), flat = poster(l, levels), k = l > 0.01f ? mix(1.0f, flat / l, 0.75f) : 1.0f, ink = eased(0.02f, 0.09f, wide.of(x, y) - g.of(x, y));
                 return times(c, k * (1 - ink * dark));
             });
         }, [](const Filter& f) { const auto t = static_cast<float>(f.number("thickness")); return softReach(0.6f + t * 0.14f) + softReach(1 + t * 0.35f) + 1; }},
        {{"roughPastels", "Rough Pastels", onGround({{"length", "Stroke Length", 0, 40, 6, "", {}}, {"detail", "Stroke Detail", 1, 20, 4, "", {}}}, 20), false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const Ground g(j.f, 1.0f);
             const float detail = j.n("detail") / 20;
             const int length = 2 + whole(j.n("length"));
             return made(p.at, [&](int x, int y) {
                 const Rgb c = mixed3(pulled(p, x, y, way(45), length, j.seed(1)), p.of(x, y), 0.1f);
                 return plus(contrasted(c, 1 + detail * 0.35f), g.shade(x, y) * (0.5f + light(c)) + (marks(x, y, way(45), static_cast<float>(length) + 3, 1.4f, j.seed(2)) - 0.5f) * (0.12f + detail * 0.35f));
             });
         }, [](const Filter& f) { return static_cast<int>(f.number("length")) + 4; }},
        {{"smudgeStick", "Smudge Stick", {{"length", "Stroke Length", 0, 10, 2, "", {}}, {"area", "Highlight Area", 0, 20, 0, "", {}}, {"intensity", "Intensity", 0, 10, 10, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const int length = 3 + whole(j.n("length") * 2.2f);
             const float area = j.n("area"), strong = j.n("intensity");
             return made(p.at, [&](int x, int y) {  // the darks are smeared, the lights nearly stay
                 const Rgb &c = p.of(x, y), s = pulled(p, x, y, way(45), length, j.seed(1));
                 return lifted(mixed3(s, c, 0.5f * eased(0.5f, 0.95f, light(c))), area, strong);
             });
         }, [](const Filter& f) { return 5 + whole(f.number("length") * 2.2); }},
        {{"sponge", "Sponge", {{"size", "Brush Size", 0, 10, 2, "", {}}, {"definition", "Definition", 0, 25, 12, "", {}}, {"smoothness", "Smoothness", 1, 15, 5, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const float cell = 3.5f + j.n("size") * 1.7f, dark = j.n("definition") / 25 * 0.45f, edge = 0.04f + j.n("smoothness") * 0.016f;
             const Pic s = daubed(p, 1 + whole(j.n("smoothness") * 0.3f));
             return made(p.at, [&](int x, int y) {
                 const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const float n = 0.6f * smoothNoise(fx / cell, fy / cell, j.seed(1)) + 0.4f * smoothNoise(fx / cell * 2.3f, fy / cell * 2.3f, j.seed(2));
                 return times(s.of(x, y), 1 + dark * 0.25f - dark * eased(0.5f - edge, 0.5f + edge, n));
             });
         }, [](const Filter& f) { return 3 + whole(f.number("smoothness") * 0.3); }},
        {{"underpainting", "Underpainting", onGround({{"size", "Brush Size", 0, 40, 6, "", {}}, {"coverage", "Texture Coverage", 0, 40, 16, "", {}}}, 4), false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const Ground g(j.f, 2.2f);
             const float cover = j.n("coverage") / 40;
             const Pic s = soft(daubed(p, 1 + whole(j.n("size") * 0.35f)), 0.8f + j.n("size") * 0.12f);
             return made(p.at, [&](int x, int y) { const float high = g.high(x, y) * g.sign; return plus(mixed3(s.of(x, y), p.of(x, y), 0.45f * cover * eased(0.45f, 0.8f, high)), g.shade(x, y) + (high - 0.5f) * 0.12f * cover); });
         }, [](const Filter& f) { return 3 + whole(f.number("size") * 0.35) + softReach(static_cast<float>(0.8 + f.number("size") * 0.12)); }},
        {{"watercolour", "Watercolor", {{"detail", "Brush Detail", 1, 14, 9, "", {}}, {"shadow", "Shadow Intensity", 0, 10, 1, "", {}}, {"texture", "Texture", 1, 3, 1, "", {}}}, false, "Artistic"},
         [](const Job& j, const Pic& p) {
             const int r = 1 + whole((14 - j.n("detail")) * 0.5f);
             const Pic s = daubed(daubed(p, r), r);
             const Grey g = lights(s), wide = soft(g, 2.5f);
             const float deep = 1.15f + j.n("shadow") * 0.13f;
             return withTexture(j, made(p.at, [&](int x, int y) {  // the pigment gathers where a wash ends
                 const Rgb& c = s.of(x, y);
                 const float l = light(c), rim = std::clamp((wide.of(x, y) - l) * 1.6f, 0.0f, 0.35f), k = std::pow(std::max(l, 0.001f), deep - 1) * (1 - rim);
                 Rgb o{};
                 for (size_t q = 0; q < 3; ++q) o[q] = (l + (c[q] - l) * 1.3f) * k;
                 return o;
             }), j.n("texture"));
         }, [](const Filter& f) { return 2 * (1 + whole((14 - f.number("detail")) * 0.5)) + softReach(2.5f) + 1; }},
        // ---- Brush Strokes
        {{"accentedEdges", "Accented Edges", {{"width", "Edge Width", 1, 14, 2, "", {}}, {"brightness", "Edge Brightness", 0, 50, 38, "", {}}, {"smoothness", "Smoothness", 1, 15, 5, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const int d = std::max(1, whole(j.n("width") * 0.6f));
             const Pic s = daubed(p, 1 + whole(j.n("smoothness") * 0.18f));
             const Grey g = soft(lights(s), 0.4f + j.n("smoothness") * 0.12f);
             const float k = (j.n("brightness") - 25) / 25;
             return made(p.at, [&](int x, int y) { const float e = eased(0.04f, 0.45f, edgeAt(g, x, y, d)); return k >= 0 ? plus(s.of(x, y), e * k * 0.9f) : times(s.of(x, y), 1 + e * k); });
         }, [](const Filter& f) { return 3 + whole(f.number("smoothness") * 0.18) + whole(f.number("width") * 0.6) + softReach(static_cast<float>(0.4 + f.number("smoothness") * 0.12)); }},
        {{"angledStrokes", "Angled Strokes", {{"balance", "Direction Balance", 0, 100, 50, "", {}}, {"length", "Stroke Length", 3, 50, 15, "", {}}, {"sharpness", "Sharpness", 0, 10, 3, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 2);
             const float turn = 1 - j.n("balance") / 100;
             const int length = whole(j.n("length"));
             return crisp(made(p.at, [&](int x, int y) {
                 const float k = eased(turn - 0.06f, turn + 0.06f, g.of(x, y) * 0.98f + 0.01f);
                 const Rgb a = k < 1 ? pulled(p, x, y, way(135), length, j.seed(1)) : Rgb{}, b = k > 0 ? pulled(p, x, y, way(45), length, j.seed(2)) : Rgb{};
                 return mixed3(a, b, k);
             }), j.n("sharpness") * 0.3f);
         }, [](const Filter& f) { return static_cast<int>(f.number("length")) / 2 + 12; }},
        {{"crosshatch", "Crosshatch", {{"length", "Stroke Length", 3, 50, 9, "", {}}, {"sharpness", "Sharpness", 0, 20, 6, "", {}}, {"strength", "Strength", 1, 3, 1, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const int length = whole(j.n("length"));
             const float k = j.n("strength") * 0.11f, l = static_cast<float>(length) + 2;
             return crisp(made(p.at, [&](int x, int y) {
                 const float a = marks(x, y, way(45), l, 1.3f, j.seed(3)), b = marks(x, y, way(135), l, 1.3f, j.seed(4));
                 return plus(mixed3(pulled(p, x, y, way(45), length, j.seed(1)), pulled(p, x, y, way(135), length, j.seed(2)), eased(-0.35f, 0.35f, b - a)), (a + b - 1) * k);
             }), j.n("sharpness") * 0.12f);
         }, [](const Filter& f) { return static_cast<int>(f.number("length")) / 2 + 8; }},
        {{"darkStrokes", "Dark Strokes", {{"balance", "Balance", 0, 10, 5, "", {}}, {"black", "Black Intensity", 0, 10, 6, "", {}}, {"white", "White Intensity", 0, 10, 2, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1);
             const float half = 0.15f + j.n("balance") * 0.07f, black = j.n("black") * 0.11f, white = j.n("white") * 0.05f;
             return made(p.at, [&](int x, int y) {
                 const float l = g.of(x, y), k = eased(half - 0.1f, half + 0.1f, l);
                 const Rgb a = times(pulled(p, x, y, way(135), 6, j.seed(1)), 1 - std::min(1.0f, black * eased(0, 1, (half + 0.1f - l) / (half + 0.1f)) * 1.3f)), b = plus(pulled(p, x, y, way(45), 18, j.seed(2)), white * l);
                 return mixed3(a, b, k);
             });
         }, [](const Filter&) { return 14; }},
        {{"inkOutlines", "Ink Outlines", {{"length", "Stroke Length", 1, 50, 4, "", {}}, {"dark", "Dark Intensity", 0, 50, 20, "", {}}, {"light", "Light Intensity", 0, 50, 10, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 0.6f), wide = soft(g, 1.6f);
             const int length = 1 + whole(j.n("length"));
             const float dark = j.n("dark") / 50, lit = j.n("light") / 50;
             return made(p.at, [&](int x, int y) {
                 const float l = g.of(x, y), ink = eased(0.012f, 0.06f, wide.of(x, y) - l);
                 const Rgb c = pulled(p, x, y, way(l > 0.5f ? 45.0f : 135.0f), length, j.seed(1));
                 return times(plus(c, lit * 0.6f * l * l), 1 - std::min(1.0f, ink * (0.35f + dark * 1.2f) + dark * 0.7f * (1 - l) * (1 - l)));
             });
         }, [](const Filter& f) { return static_cast<int>(f.number("length")) / 2 + 9; }},
        {{"spatter", "Spatter", {{"radius", "Spray Radius", 0, 25, 10, "", {}}, {"smoothness", "Smoothness", 1, 15, 5, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const float r = j.n("radius"), cell = 0.7f + j.n("smoothness") * 0.75f;
             return made(p.at, [&](int x, int y) {
                 const float u = static_cast<float>(x) / cell, v = static_cast<float>(y) / cell;
                 return p.between(static_cast<float>(x) + (smoothNoise(u, v, j.seed(1)) - 0.5f) * 1.6f * r, static_cast<float>(y) + (smoothNoise(u, v, j.seed(2)) - 0.5f) * 1.6f * r);
             });
         }, [](const Filter& f) { return static_cast<int>(f.number("radius")) + 2; }},
        {{"sprayedStrokes", "Sprayed Strokes", {{"length", "Stroke Length", 0, 20, 12, "", {}}, {"radius", "Spray Radius", 0, 25, 7, "", {}}, {"direction", "Stroke Direction", 0, 0, 0, "", kStrokes}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const Way d = strokeWay(j.f.word("direction"));
             const float r = j.n("radius"), l = 2 + j.n("length") * 1.2f;
             return made(p.at, [&](int x, int y) {
                 const float along = (marks(x, y, d, l, 1.6f, j.seed(1)) - 0.5f) * 1.7f * r + (chance(x, y, j.seed(3)) - 0.5f) * r * 0.25f, across = (marks(x, y, d, l, 1.6f, j.seed(2)) - 0.5f) * 1.1f * r;
                 return pulled(p, x + whole(d.x * along - d.y * across), y + whole(d.y * along + d.x * across), d, 1 + whole(j.n("length") * 0.5f), j.seed(4));
             });
         }, [](const Filter& f) { return atMost(f.number("radius") * 1.7 + f.number("length") * 0.3) + 4; }},
        {{"sumi", "Sumi-e", {{"width", "Stroke Width", 3, 15, 10, "", {}}, {"pressure", "Stroke Pressure", 0, 15, 2, "", {}}, {"contrast", "Contrast", 0, 40, 16, "", {}}}, false, "Brush Strokes"},
         [](const Job& j, const Pic& p) {
             const Pic s = daubed(soft(p, 0.5f + j.n("width") * 0.06f), 1 + whole(j.n("width") * 0.15f));
             const float press = j.n("pressure") / 15, k = 1 + j.n("contrast") / 40 * 1.6f, width = j.n("width");
             return made(p.at, [&](int x, int y) {
                 const Rgb c = contrasted(pulled(s, x, y, way(45), whole(width), j.seed(1)), k, 0.55f);
                 return times(c, 1 - (0.25f + press * 0.75f) * eased(0.55f, 0.1f, light(c)) * (0.6f + 0.4f * marks(x, y, way(45), width * 1.5f, 2.2f, j.seed(2))));
             });
         }, [](const Filter& f) { return static_cast<int>(f.number("width")) + 10; }},
        // ---- Distort
        {{"diffuseGlow", "Diffuse Glow", {{"grain", "Graininess", 0, 10, 6, "", {}}, {"glow", "Glow Amount", 0, 20, 10, "", {}}, {"clear", "Clear Amount", 0, 20, 15, "", {}}}, false, "Distort"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 3);
             const float grain = j.n("grain") / 10, glow = j.n("glow") / 20, from = j.n("clear") / 20;
             return made(p.at, [&](int x, int y) {
                 const float l = 0.5f * (g.of(x, y) + light(p.of(x, y))), a = eased(from * 0.75f - 0.25f, from * 0.75f + 0.45f, l) * glow * 1.7f;
                 return mixed3(p.of(x, y), j.back, std::clamp(a * (1 + (chance(x, y, j.seed(1)) - 0.5f) * 1.5f * grain), 0.0f, 1.0f));
             });
         }, [](const Filter&) { return softReach(3) + 1; }},
        {{"glass", "Glass", {{"distortion", "Distortion", 0, 20, 5, "", {}}, {"smoothness", "Smoothness", 1, 15, 3, "", {}}, {"texture", "Texture", 0, 0, 2, "", {{"blocks", "Blocks"}, {"canvas", "Canvas"}, {"frosted", "Frosted"}, {"tinyLens", "Tiny Lens"}}}, {"scaling", "Scaling", 50, 200, 100, "%", {}}, {"invert", "Invert", 0, 1, 0, "on", {}}}, false, "Distort"},
         [](const Job& j, const Pic& p) {
             const std::string_view kind = j.f.word("texture");
             const float scale = j.n("scaling") / 100;
             const Rect wide{p.at.x - 1, p.at.y - 1, p.at.w + 2, p.at.h + 2};
             const Grey h = soft(toned(wide, [&](int x, int y) { return surface(kind, static_cast<float>(x), static_cast<float>(y), scale); }), (j.n("smoothness") - 1) * 0.3f);
             const float k = j.n("distortion") * (j.n("invert") >= 0.5f ? -6.0f : 6.0f) * (0.7f + j.n("smoothness") * 0.12f), most = j.n("distortion") * 2 + 1;
             return made(p.at, [&](int x, int y) {
                 const float dx = std::clamp((h.of(x + 1, y) - h.of(x - 1, y)) * k, -most, most), dy = std::clamp((h.of(x, y + 1) - h.of(x, y - 1)) * k, -most, most);
                 return p.between(static_cast<float>(x) + dx, static_cast<float>(y) + dy);
             });
         }, [](const Filter& f) { return atMost(f.number("distortion") * 2) + softReach(static_cast<float>(f.number("smoothness") - 1) * 0.3f) + 4; }},
        {{"oceanRipple", "Ocean Ripple", {{"size", "Ripple Size", 1, 15, 9, "", {}}, {"magnitude", "Ripple Magnitude", 0, 20, 9, "", {}}}, false, "Distort"},
         [](const Job& j, const Pic& p) {
             const float cell = 2 + j.n("size") * 1.3f, k = j.n("magnitude") * 1.3f;
             return made(p.at, [&](int x, int y) {
                 const float u = static_cast<float>(x) / cell, v = static_cast<float>(y) / cell;
                 const auto n = [&](uint32_t s) { return (0.7f * smoothNoise(u, v, j.seed(s)) + 0.3f * smoothNoise(u * 2.1f, v * 2.1f, j.seed(s + 1)) - 0.5f) * k; };
                 return p.between(static_cast<float>(x) + n(1), static_cast<float>(y) + n(5));
             });
         }, [](const Filter& f) { return atMost(f.number("magnitude") * 0.65) + 2; }},
        // ---- Sketch: most of them in the two colours, the front one for what is dark
        {{"basRelief", "Bas Relief", {{"detail", "Detail", 1, 15, 13, "", {}}, {"smoothness", "Smoothness", 1, 15, 3, "", {}}, {"light", "Light", 0, 0, 0, "", kLights}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 0.3f + j.n("smoothness") * 0.3f + (15 - j.n("detail")) * 0.25f);
             const Way l = towards(j.f.word("light"));
             return made(p.at, [&](int x, int y) { return mixed3(j.front, j.back, std::clamp(0.5f + slope([&](int a, int b) { return g.of(a, b); }, x, y, l) * 5 + (g.of(x, y) - 0.5f) * 0.45f, 0.0f, 1.0f)); });
         }, [](const Filter& f) { return softReach(static_cast<float>(0.3 + f.number("smoothness") * 0.3 + (15 - f.number("detail")) * 0.25)) + 2; }},
        {{"chalkCharcoal", "Chalk & Charcoal", {{"charcoal", "Charcoal Area", 0, 20, 6, "", {}}, {"chalk", "Chalk Area", 0, 20, 6, "", {}}, {"pressure", "Stroke Pressure", 0, 5, 1, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1);
             const float dark = j.n("charcoal") / 20 * 0.95f, lit = 1 - j.n("chalk") / 20 * 0.95f, press = 0.55f + j.n("pressure") * 0.35f;
             return made(p.at, [&](int x, int y) {
                 const float l = g.of(x, y), a = marks(x, y, way(135), 12, 1.6f, j.seed(1)), b = marks(x, y, way(45), 16, 2.6f, j.seed(2));
                 const Rgb c = mixed3({0.5f, 0.5f, 0.5f}, j.back, std::clamp(eased(lit - 0.3f, lit + 0.3f, l + (b - 0.5f) * 0.45f) * press * 1.3f, 0.0f, 1.0f));
                 return mixed3(c, j.front, std::clamp(eased(dark + 0.3f, dark - 0.3f, l + (a - 0.5f) * 0.45f) * press * 1.3f, 0.0f, 1.0f));
             });
         }, [](const Filter&) { return softReach(1) + 1; }},
        {{"charcoal", "Charcoal", {{"thickness", "Charcoal Thickness", 1, 7, 1, "", {}}, {"detail", "Detail", 0, 5, 5, "", {}}, {"balance", "Light/Dark Balance", 0, 100, 50, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 0.6f + (5 - j.n("detail")) * 0.5f);
             const float w = 1.0f + j.n("thickness") * 0.55f, half = j.n("balance") / 100;
             const int d = std::max(1, whole(j.n("thickness") * 0.6f));
             return made(p.at, [&](int x, int y) {
                 const float l = g.of(x, y), m = 0.75f * marks(x, y, way(45), 14, w, j.seed(1)) + 0.25f * chance(x, y, j.seed(2)), e = edgeAt(g, x, y, d);
                 return mixed3(j.back, j.front, std::clamp(eased(-0.22f, 0.22f, half - l + (m - 0.5f) * 0.8f) + eased(0.08f, 0.45f, e) * (0.5f + 0.5f * m), 0.0f, 1.0f));
             });
         }, [](const Filter& f) { return softReach(static_cast<float>(0.6 + (5 - f.number("detail")) * 0.5)) + 6; }},
        {{"chrome", "Chrome", {{"detail", "Detail", 0, 10, 4, "", {}}, {"smoothness", "Smoothness", 0, 10, 7, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1 + j.n("smoothness") * 0.7f);
             const float turns = 2 + j.n("detail") * 0.45f;
             const Way l = towards("topLeft");
             return made(p.at, [&](int x, int y) {  // a mirror: its light swings round with the height, and with where it leans
                 const float s = 0.5f - 0.5f * std::cos((g.of(x, y) * turns + slope([&](int a, int b) { return g.of(a, b); }, x, y, l) * 9) * 2 * kPi), v = eased(0.08f, 0.92f, s);
                 return Rgb{v, v, v};
             });
         }, [](const Filter& f) { return softReach(static_cast<float>(1 + f.number("smoothness") * 0.7)) + 2; }},
        {{"conte", "Cont\u00E9 Crayon", onGround({{"front", "Foreground Level", 1, 15, 11, "", {}}, {"back", "Background Level", 1, 15, 7, "", {}}}, 4), false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Ground g(j.f, 3.0f);
             const Grey l = soft(lights(p), 0.8f);
             const float dark = j.n("front") / 15, lit = j.n("back") / 15;
             return made(p.at, [&](int x, int y) {
                 const float v = l.of(x, y) + (g.high(x, y) * g.sign - 0.5f) * 0.35f;
                 const Rgb c = mixed3(mixed3({0.5f, 0.5f, 0.5f}, j.back, eased(1.05f - lit * 0.75f, 1.25f - lit * 0.55f, v + 0.12f)), j.front, eased(dark * 0.75f, dark * 0.75f - 0.4f, v));
                 return plus(c, g.shade(x, y));
             });
         }, [](const Filter&) { return softReach(0.8f) + 1; }},
        {{"graphicPen", "Graphic Pen", {{"length", "Stroke Length", 1, 15, 15, "", {}}, {"balance", "Light/Dark Balance", 0, 100, 50, "", {}}, {"direction", "Stroke Direction", 0, 0, 0, "", kStrokes}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Way d = strokeWay(j.f.word("direction"));
             const Grey g = soft(lights(p), 0.7f);
             const float half = j.n("balance") / 100 - 0.5f, l = 1 + j.n("length") * 1.3f;
             return made(p.at, [&](int x, int y) { const float m = 0.8f * marks(x, y, d, l, 1.1f, j.seed(1)) + 0.2f * marks(x, y, d, l * 0.4f, 1.0f, j.seed(2)); return mixed3(j.front, j.back, eased(-0.06f, 0.06f, g.of(x, y) - half - (0.5f + (m - 0.5f) * 1.05f))); });
         }, [](const Filter&) { return softReach(0.7f) + 1; }},
        {{"halftonePattern", "Halftone Pattern", {{"size", "Size", 1, 12, 1, "", {}}, {"contrast", "Contrast", 0, 50, 5, "", {}}, {"pattern", "Pattern Type", 0, 0, 1, "", {{"circle", "Circle"}, {"dot", "Dot"}, {"line", "Line"}}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const std::string_view kind = j.f.word("pattern");
             const float turn = 2 * kPi / (2 + j.n("size") * 2), k = 1 + j.n("contrast") / 50 * 7, cx = static_cast<float>(j.page.x) + static_cast<float>(j.page.w) / 2, cy = static_cast<float>(j.page.y) + static_cast<float>(j.page.h) / 2;
             return made(p.at, [&](int x, int y) {
                 const float fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const float wave = kind == "circle" ? std::cos(std::hypot(fx - cx, fy - cy) * turn) : kind == "line" ? std::cos(fy * turn) : 0.5f * (std::cos(fx * turn) + std::cos(fy * turn));
                 return mixed3(j.front, j.back, std::clamp((light(p.of(x, y)) + wave * 0.32f - 0.5f) * k + 0.5f, 0.0f, 1.0f));
             });
         }, [](const Filter&) { return 1; }},
        {{"notePaper", "Note Paper", {{"balance", "Image Balance", 0, 50, 25, "", {}}, {"grain", "Graininess", 0, 20, 10, "", {}}, {"relief", "Relief", 0, 25, 11, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1.6f);
             const float half = j.n("balance") / 50, grain = j.n("grain") / 20, relief = j.n("relief") / 25;
             const Grey m = toned(p.at, [&](int x, int y) { return eased(half - 0.05f, half + 0.05f, g.of(x, y)); }), edge = soft(m, 1);
             const auto high = [&](int x, int y) { return edge.of(x, y) + grain * 0.5f * chance(x, y, j.seed(1)); };
             return made(p.at, [&](int x, int y) { return plus(mixed3(mixed3(j.front, j.back, 0.42f), mixed3(j.front, j.back, 0.86f), m.of(x, y)), slope(high, x, y, towards("top")) * relief * 0.9f); });
         }, [](const Filter&) { return softReach(1.6f) + softReach(1) + 2; }},
        {{"photocopy", "Photocopy", {{"detail", "Detail", 1, 24, 7, "", {}}, {"darkness", "Darkness", 1, 50, 8, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey l = soft(lights(p), 0.5f), wide = soft(l, 0.8f + j.n("detail") * 0.55f);
             const float k = 2 + j.n("darkness") * 0.55f;
             return made(p.at, [&](int x, int y) { return mixed3(j.back, j.front, eased(0.03f, 1.0f, (wide.of(x, y) - l.of(x, y)) * k)); });
         }, [](const Filter& f) { return softReach(static_cast<float>(0.8 + f.number("detail") * 0.55)) + softReach(0.5f) + 1; }},
        {{"plaster", "Plaster", {{"balance", "Image Balance", 0, 50, 20, "", {}}, {"smoothness", "Smoothness", 1, 15, 2, "", {}}, {"light", "Light", 0, 0, 4, "", kLights}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1.2f + j.n("smoothness") * 0.45f);
             const float half = j.n("balance") / 50;
             const Grey high = soft(toned(p.at, [&](int x, int y) { return 1 - eased(half - 0.06f, half + 0.06f, g.of(x, y)); }), 2.2f);  // what is dark stands up
             const Way l = towards(j.f.word("light"));
             return made(p.at, [&](int x, int y) { const float s = slope([&](int a, int b) { return high.of(a, b); }, x, y, l); return plus(mixed3(j.front, j.back, std::clamp(mix(0.80f, 0.34f, high.of(x, y)) + s * 2.4f, 0.0f, 1.0f)), std::max(0.0f, s - 0.12f) * 1.5f); });
         }, [](const Filter& f) { return softReach(static_cast<float>(1.2 + f.number("smoothness") * 0.45)) + softReach(2.2f) + 2; }},
        {{"reticulation", "Reticulation", {{"density", "Density", 0, 50, 12, "", {}}, {"front", "Foreground Level", 0, 50, 40, "", {}}, {"back", "Background Level", 0, 50, 5, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1);
             const float thick = j.n("density") / 50, dark = j.n("front") / 50, lit = j.n("back") / 50;
             return made(p.at, [&](int x, int y) {
                 const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const float n = 0.55f * smoothNoise(fx / 2.1f, fy / 2.1f, j.seed(1)) + 0.45f * chance(x, y, j.seed(2)), l = g.of(x, y);
                 return mixed3(j.front, j.back, eased(-0.25f, 0.25f, l * (1 + lit * 0.8f) - thick * 0.35f + (n - 0.5f) * (1.5f - thick) + (0.5f - dark) * 0.7f - 0.25f));
             });
         }, [](const Filter&) { return softReach(1) + 1; }},
        {{"stamp", "Stamp", {{"balance", "Light/Dark Balance", 0, 50, 25, "", {}}, {"smoothness", "Smoothness", 1, 50, 5, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 0.4f + j.n("smoothness") * 0.32f);
             const float half = j.n("balance") / 50;
             return made(p.at, [&](int x, int y) { const float wide = std::max(0.008f, edgeAt(g, x, y, 1) * 0.7f); return mixed3(j.front, j.back, eased(half - wide, half + wide, g.of(x, y))); });
         }, [](const Filter& f) { return softReach(static_cast<float>(0.4 + f.number("smoothness") * 0.32)) + 2; }},
        {{"tornEdges", "Torn Edges", {{"balance", "Image Balance", 0, 50, 25, "", {}}, {"smoothness", "Smoothness", 1, 15, 11, "", {}}, {"contrast", "Contrast", 1, 25, 17, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const Grey g = soft(lights(p), 1);
             const float half = j.n("balance") / 50, rough = (16 - j.n("smoothness")) / 15, k = 1.5f + j.n("contrast") * 0.5f;
             return made(p.at, [&](int x, int y) {
                 const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const float n = 0.5f * smoothNoise(fx / 3, fy / 3, j.seed(1)) + 0.5f * chance(x, y, j.seed(2)) - 0.5f;
                 return mixed3(j.front, j.back, std::clamp((g.of(x, y) - half + n * (0.10f + rough * 0.4f)) * k + 0.5f, 0.0f, 1.0f));
             });
         }, [](const Filter&) { return softReach(1) + 1; }},
        {{"waterPaper", "Water Paper", {{"length", "Fiber Length", 3, 50, 15, "", {}}, {"brightness", "Brightness", 0, 100, 60, "", {}}, {"contrast", "Contrast", 0, 100, 80, "", {}}}, false, "Sketch"},
         [](const Job& j, const Pic& p) {
             const int length = whole(j.n("length"));
             const float k = 0.5f + j.n("contrast") / 100 * 0.9f, up = (j.n("brightness") - 50) / 100 * 0.8f, l = static_cast<float>(length) + 2;
             return made(p.at, [&](int x, int y) {
                 const float a = marks(x, y, {1, 0}, l, 1.5f, j.seed(3)), b = marks(x, y, {0, 1}, l, 1.5f, j.seed(4));
                 return plus(contrasted(mixed3(pulled(p, x, y, {1, 0}, length, j.seed(1)), pulled(p, x, y, {0, 1}, length, j.seed(2)), eased(-0.4f, 0.4f, b - a)), k), up + (a + b - 1) * 0.12f);
             });
         }, [](const Filter& f) { return static_cast<int>(f.number("length")) / 2 + 3; }},
        // ---- Stylize
        {{"glowingEdges", "Glowing Edges", {{"width", "Edge Width", 1, 14, 2, "", {}}, {"brightness", "Edge Brightness", 0, 20, 6, "", {}}, {"smoothness", "Smoothness", 1, 15, 5, "", {}}}, false, "Stylize"},
         [](const Job& j, const Pic& p) {
             const Pic s = soft(p, 0.3f + j.n("smoothness") * 0.18f);
             const int d = std::max(1, whole(j.n("width") * 0.5f));
             const float k = 0.4f + j.n("brightness") * 0.28f;
             return made(p.at, [&](int x, int y) {
                 const Rgb &a = s.of(x + d, y), &b = s.of(x - d, y), &c = s.of(x, y + d), &e = s.of(x, y - d);
                 Rgb o{};
                 for (size_t q = 0; q < 3; ++q) o[q] = std::sqrt((a[q] - b[q]) * (a[q] - b[q]) + (c[q] - e[q]) * (c[q] - e[q])) * k;
                 return o;
             });
         }, [](const Filter& f) { return softReach(static_cast<float>(0.3 + f.number("smoothness") * 0.18)) + 8; }},
        // ---- Texture
        {{"craquelure", "Craquelure", {{"spacing", "Crack Spacing", 2, 100, 15, "", {}}, {"depth", "Crack Depth", 0, 10, 6, "", {}}, {"brightness", "Crack Brightness", 0, 10, 9, "", {}}}, false, "Texture"},
         [](const Job& j, const Pic& p) {
             const float cell = std::max(3.0f, j.n("spacing") * 1.2f), deep = j.n("depth") / 10, lit = j.n("brightness") / 10, wide = 0.8f + cell * 0.045f;
             const Rect at{p.at.x - 1, p.at.y - 1, p.at.w + 2, p.at.h + 2};
             const Grey h = toned(at, [&](int x, int y) {
                 const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const Near n = nearest(fx + (smoothNoise(fx / 5, fy / 5, j.seed(1)) - 0.5f) * cell * 0.35f, fy + (smoothNoise(fx / 5, fy / 5, j.seed(2)) - 0.5f) * cell * 0.35f, cell, j.seed(3));
                 return eased(0, wide * 2, n.second - n.first) + 0.10f * smoothNoise(fx / 2.4f, fy / 2.4f, j.seed(4));
             });
             return made(p.at, [&](int x, int y) { return plus(times(p.of(x, y), 1 - (1 - std::min(1.0f, h.of(x, y))) * (1 - lit * 0.75f) * std::min(1.0f, deep * 1.6f)), slope([&](int a, int b) { return h.of(a, b); }, x, y, towards("topLeft")) * deep * 0.55f); });
         }, [](const Filter&) { return 1; }},
        {{"grain", "Grain", {{"intensity", "Intensity", 0, 100, 40, "", {}}, {"contrast", "Contrast", 0, 100, 50, "", {}}, {"kind", "Grain Type", 0, 0, 0, "", {{"regular", "Regular"}, {"soft", "Soft"}, {"sprinkles", "Sprinkles"}, {"clumped", "Clumped"}, {"contrasty", "Contrasty"}, {"enlarged", "Enlarged"}, {"stippled", "Stippled"}, {"horizontal", "Horizontal"}, {"vertical", "Vertical"}, {"speckle", "Speckle"}}}}, false, "Texture"},
         [](const Job& j, const Pic& p) {
             const std::string_view kind = j.f.word("kind");
             const float k = j.n("intensity") / 100, c = kind == "contrasty" ? 1.35f : 1.0f, sharp = (0.4f + j.n("contrast") / 100 * 1.2f) * c;
             return made(p.at, [&](int x, int y) {
                 const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const Rgb a = contrasted(p.of(x, y), sharp);
                 const auto rnd = [&](uint32_t s) { return chance(x, y, j.seed(s)) - 0.5f; };
                 if (kind == "sprinkles") return mixed3(a, j.back, chance(x, y, j.seed(1)) < k * 0.5f ? 1.0f : 0.0f);
                 if (kind == "stippled") return mixed3(j.front, j.back, light(a) + rnd(1) * 2 * k > 0.5f ? 1.0f : 0.0f);
                 if (kind == "speckle") { const float n = smoothNoise(fx / 1.8f, fy / 1.8f, j.seed(1)); return times(a, n < k * 0.42f ? 0.25f : n > 1 - k * 0.12f ? 1.6f : 1.0f); }
                 if (kind == "clumped") return plus(a, (0.6f * smoothNoise(fx / 3, fy / 3, j.seed(1)) + 0.4f * smoothNoise(fx / 1.5f, fy / 1.5f, j.seed(2)) - 0.5f) * 1.6f * k);
                 if (kind == "horizontal" || kind == "vertical") return plus(a, (marks(x, y, kind == "horizontal" ? Way{1, 0} : Way{0, 1}, 40, 1, j.seed(1)) - 0.5f) * 1.3f * k);
                 const int s = kind == "enlarged" ? 2 : 1, gx = static_cast<int>(std::floor(fx / static_cast<float>(s))), gy = static_cast<int>(std::floor(fy / static_cast<float>(s)));
                 const float strong = kind == "soft" ? 0.6f : kind == "contrasty" ? 1.5f : 1.1f;
                 return Rgb{a[0] + (chance(gx, gy, j.seed(1)) - 0.5f) * strong * k, a[1] + (chance(gx, gy, j.seed(2)) - 0.5f) * strong * k, a[2] + (chance(gx, gy, j.seed(3)) - 0.5f) * strong * k};
             });
         }, [](const Filter&) { return 1; }},
        {{"mosaicTiles", "Mosaic Tiles", {{"size", "Tile Size", 2, 100, 12, "", {}}, {"grout", "Grout Width", 1, 15, 3, "", {}}, {"lighten", "Lighten Grout", 0, 10, 9, "", {}}}, false, "Texture"},
         [](const Job& j, const Pic& p) {
             const float cell = j.n("size") + 2, grout = std::min(j.n("grout"), cell * 0.45f), lit = j.n("lighten") / 10;
             const Rect at{p.at.x - 1, p.at.y - 1, p.at.w + 2, p.at.h + 2};
             const Grey h = toned(at, [&](int x, int y) {
                 const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                 const float u = (fx + (smoothNoise(fx / 7, fy / 7, j.seed(1)) - 0.5f) * cell * 0.3f) / cell, v = (fy + (smoothNoise(fx / 7, fy / 7, j.seed(2)) - 0.5f) * cell * 0.3f) / cell, ku = u - std::floor(u), kv = v - std::floor(v);
                 return eased(grout * 0.35f, grout * 0.5f + 0.9f, std::min({ku, 1 - ku, kv, 1 - kv}) * cell);
             });
             return made(p.at, [&](int x, int y) { return plus(times(p.of(x, y), mix(0.25f + lit * 0.62f, 1.0f, h.of(x, y))), slope([&](int a, int b) { return h.of(a, b); }, x, y, towards("topLeft")) * 0.22f); });
         }, [](const Filter&) { return 1; }},
        {{"patchwork", "Patchwork", {{"size", "Square Size", 0, 10, 4, "", {}}, {"relief", "Relief", 0, 25, 8, "", {}}}, false, "Texture"},
         [](const Job& j, const Pic& p) {
             const int cell = 4 + whole(j.n("size")) * 2;
             const float relief = j.n("relief") / 25;
             const Pic s = soft(p, static_cast<float>(cell) * 0.28f);
             return made(p.at, [&](int x, int y) {
                 const int i = static_cast<int>(std::floor(static_cast<float>(x) / static_cast<float>(cell))), k = static_cast<int>(std::floor(static_cast<float>(y) / static_cast<float>(cell))), dx = x - i * cell, dy = y - k * cell;
                 const Rgb& c = s.of(i * cell + cell / 2, k * cell + cell / 2);
                 const auto up = [&](int a, int b) { return chance(a, b, j.seed(1)) * 0.5f + (1 - light(s.of(a * cell + cell / 2, b * cell + cell / 2))) * 0.5f; };
                 const float me = up(i, k), edge = dy == 0 || dx == 0 ? 1.0f : dy == cell - 1 || dx == cell - 1 ? -1.0f : 0.0f;
                 const float shadow = std::max(0.0f, std::max(dx < 2 ? up(i - 1, k) - me : 0.0f, dy < 2 ? up(i, k - 1) - me : 0.0f));
                 return times(c, 1 + relief * (edge * 0.35f + (me - 0.5f) * 0.25f - shadow * 0.9f));
             });
         }, [](const Filter& f) { const int cell = 4 + whole(f.number("size")) * 2; return cell * 2 + softReach(static_cast<float>(cell) * 0.28f) + 2; }},
        {{"stainedGlass", "Stained Glass", {{"size", "Cell Size", 2, 50, 10, "", {}}, {"border", "Border Thickness", 1, 20, 4, "", {}}, {"light", "Light Intensity", 0, 10, 3, "", {}}}, false, "Texture"},
         [](const Job& j, const Pic& p) {
             const float cell = 3 + j.n("size") * 1.6f, border = j.n("border") * 0.5f, lit = j.n("light") / 10, w = static_cast<float>(j.page.w), h = static_cast<float>(j.page.h);
             const Pic s = soft(p, cell * 0.3f);
             return made(p.at, [&](int x, int y) {
                 const Near n = nearest(static_cast<float>(x), static_cast<float>(y), cell, j.seed(1));
                 const float dx = (n.x - static_cast<float>(j.page.x) - w / 2) / w * 2, dy = (n.y - static_cast<float>(j.page.y) - h / 2) / h * 2;
                 const Rgb c = plus(s.of(whole(n.x), whole(n.y)), lit * 0.55f * std::max(0.0f, 1 - std::hypot(dx, dy)));  // a lamp behind the middle
                 return mixed3(j.front, c, eased(border - 0.7f, border + 0.7f, (n.second - n.first) * 0.6f));
             });
         }, [](const Filter& f) { const auto cell = static_cast<float>(3 + f.number("size") * 1.6); return atMost(cell * 1.6) + softReach(cell * 0.3f) + 2; }},
        {{"texturizer", "Texturizer", onGround({}, 4), false, "Texture"},
         [](const Job& j, const Pic& p) { const Ground g(j.f, 5.0f); return made(p.at, [&](int x, int y) { return plus(p.of(x, y), g.shade(x, y)); }); }, [](const Filter&) { return 1; }},
    };
    return all;
}
const Entry* entry(std::string_view id) {
    const auto it = std::ranges::find(entries(), id, [](const Entry& e) { return e.type.id; });
    return it == entries().end() ? nullptr : &*it;
}
}  // namespace

const std::vector<FilterType>& galleryFilters() {
    static const std::vector<FilterType> all = [] { std::vector<FilterType> v; for (const Entry& e : entries()) v.push_back(e.type); return v; }();
    return all;
}
int galleryReach(const Filter& f) { const Entry* e = entry(f.type); return e ? e->reach(f) + 1 : -1; }
bool runGallery(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const Entry* e = entry(f.type);
    if (!e) return false;
    const auto rgb = [](const Colour& c) { return Rgb{static_cast<float>(c[0]) / 255, static_cast<float>(c[1]) / 255, static_cast<float>(c[2]) / 255}; };
    const Job job{f, f.page.empty() ? r : f.page, rgb(f.front), rgb(f.back)};
    const int pad = galleryReach(f), across = (r.w + kTile - 1) / kTile, down = (r.h + kTile - 1) / kTile;
    JobSystem::instance().parallelFor(0, static_cast<size_t>(across) * down, 1, [&](size_t from, size_t to) {
        for (size_t t = from; t < to; ++t) {
            const int tx = r.x + static_cast<int>(t % across) * kTile, ty = r.y + static_cast<int>(t / across) * kTile;
            const Rect at{tx, ty, std::min(kTile, r.right() - tx), std::min(kTile, r.bottom() - ty)}, wide{at.x - pad, at.y - pad, at.w + 2 * pad, at.h + 2 * pad};
            Pic p(wide);
            for (int y = 0; y < wide.h; ++y) {  // where nothing is, the colour beside it, so that no dark edge comes from there
                Rgb* row = p.v.data() + static_cast<size_t>(y) * wide.w;
                int first = -1;
                Rgb last{};
                for (int x = 0; x < wide.w; ++x) {
                    const uint8_t* s = in.at(wide.x + x, wide.y + y);
                    if (s[3]) { last = {static_cast<float>(s[0]) / 255, static_cast<float>(s[1]) / 255, static_cast<float>(s[2]) / 255}; if (first < 0) first = x; }
                    row[x] = last;
                }
                if (first > 0) std::fill_n(row, first, row[first]);
                if (first < 0) std::fill_n(row, wide.w, Rgb{0.5f, 0.5f, 0.5f});
            }
            const Pic o = e->work(job, p);
            for (int y = 0; y < at.h; ++y)
                for (int x = 0; x < at.w; ++x) {
                    uint8_t* q = out.data() + (static_cast<size_t>(at.y - r.y + y) * r.w + (at.x - r.x + x)) * 4;
                    const Rgb& c = o.of(at.x + x, at.y + y);
                    for (size_t k = 0; k < 3; ++k) q[k] = to8(c[k] * 255);
                    q[3] = in.at(at.x + x, at.y + y)[3];
                }
        }
    });
    return true;
}
}  // namespace qd::photo::parts

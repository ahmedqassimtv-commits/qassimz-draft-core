#include "qd/photo/Effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/photo/Adjust.h"
#include "qd/photo/Pattern.h"

namespace qd::photo {
namespace {

using Type = Effect::Type;
constexpr int kTile = Raster::kTile;

// A grey picture of a tile with a border round it.
struct Plane {
    int w = 0, h = 0;
    std::vector<float> v;
    Plane(int width, int height) : w(width), h(height), v(static_cast<size_t>(width) * height) {}
    float* row(int y) { return v.data() + static_cast<size_t>(y) * w; }
    const float* row(int y) const { return v.data() + static_cast<size_t>(y) * w; }
};

// One box of a width that need not be whole, along lines `step` apart in memory.
void box(const float* in, float* out, int n, int step, float radius) {
    const int r = static_cast<int>(radius);
    const float edge = radius - static_cast<float>(r), scale = 1 / (2 * radius + 1);
    const auto at = [&](int i) { return in[static_cast<std::ptrdiff_t>(std::clamp(i, 0, n - 1)) * step]; };
    float sum = 0;
    for (int i = -r; i <= r; ++i) sum += at(i);
    for (int i = 0; i < n; ++i) {
        out[static_cast<std::ptrdiff_t>(i) * step] = (sum + edge * (at(i - r - 1) + at(i + r + 1))) * scale;
        sum += at(i + r + 1) - at(i - r);
    }
}
// Effects are softened by two boxes `size` wide, a tent that ends `size` pixels from the edge. Measured on files that
// hold Photoshop's own picture: it is exact there.
void soften(Plane& p, float size) {
    if (size <= 1) return;
    const float r = (size - 1) / 2;
    std::vector<float> line(p.v.size());
    for (int y = 0; y < p.h; ++y) { box(p.row(y), line.data(), p.w, 1, r); box(line.data(), p.row(y), p.w, 1, r); }
    // Columns a strip at a time, or every step of them would miss the cache.
    std::vector<float> down(static_cast<size_t>(p.h) * 16), out(down.size());
    for (int x = 0; x < p.w; x += 16) {
        const int n = std::min(16, p.w - x);
        for (int y = 0; y < p.h; ++y) for (int k = 0; k < n; ++k) down[static_cast<size_t>(k) * p.h + y] = p.row(y)[x + k];
        for (int k = 0; k < n; ++k) { float* c = down.data() + static_cast<size_t>(k) * p.h; float* o = out.data() + static_cast<size_t>(k) * p.h; box(c, o, p.h, 1, r); box(o, c, p.h, 1, r); }
        for (int y = 0; y < p.h; ++y) for (int k = 0; k < n; ++k) p.row(y)[x + k] = down[static_cast<size_t>(k) * p.h + y];
    }
}
constexpr float kSpreadGain = 128;
int reachOf(float size) { return size <= 1 ? 0 : static_cast<int>(std::ceil(size)) + 1; }

// How far each pixel is from the edge of the shape: above 0 outside it, below 0 in it. A pixel the edge runs through
// says by its grey where. (Felzenszwalb's transform, which also says which pixel is the nearest; once from either side.)
void nearest(std::vector<float>& f, std::vector<int>& from, int w, int h) {
    const int most = std::max(w, h);
    std::vector<float> line(static_cast<size_t>(most)), z(static_cast<size_t>(most) + 1);
    std::vector<int> at(static_cast<size_t>(most)), was(static_cast<size_t>(most));
    const auto pass = [&](float* v, int* who, int n, int step) {
        int k = -1;
        for (int q = 0; q < n; ++q) { line[static_cast<size_t>(q)] = v[static_cast<std::ptrdiff_t>(q) * step]; was[static_cast<size_t>(q)] = who[static_cast<std::ptrdiff_t>(q) * step]; }
        for (int q = 0; q < n; ++q) {
            const float fq = line[static_cast<size_t>(q)];
            if (fq >= 1e19f) continue;
            float s = -1e20f;
            while (k >= 0) {
                const int p = at[static_cast<size_t>(k)];
                s = (fq + static_cast<float>(q) * q - line[static_cast<size_t>(p)] - static_cast<float>(p) * p) / static_cast<float>(2 * (q - p));
                if (s > z[static_cast<size_t>(k)]) break;
                --k;
            }
            ++k;
            at[static_cast<size_t>(k)] = q;
            z[static_cast<size_t>(k)] = k ? s : -1e20f;
            z[static_cast<size_t>(k) + 1] = 1e20f;
        }
        if (k < 0) return;  // nothing on this line
        for (int q = 0, i = 0; q < n; ++q) {
            while (z[static_cast<size_t>(i) + 1] < static_cast<float>(q)) ++i;
            const int p = at[static_cast<size_t>(i)];
            v[static_cast<std::ptrdiff_t>(q) * step] = static_cast<float>(q - p) * static_cast<float>(q - p) + line[static_cast<size_t>(p)];
            who[static_cast<std::ptrdiff_t>(q) * step] = was[static_cast<size_t>(p)];
        }
    };
    for (int x = 0; x < w; ++x) pass(f.data() + x, from.data() + x, h, w);
    for (int y = 0; y < h; ++y) pass(f.data() + static_cast<size_t>(y) * w, from.data() + static_cast<size_t>(y) * w, w, 1);
}
Plane distances(const Plane& shape) {
    Plane d(shape.w, shape.h);
    const auto side = [&](bool outer) {
        std::vector<float> f(shape.v.size());
        std::vector<int> from(shape.v.size());
        const auto much = [&](size_t i) { return outer ? shape.v[i] : 1 - shape.v[i]; };
        for (size_t i = 0; i < f.size(); ++i) { f[i] = much(i) > 0.004f ? 0 : 1e20f; from[i] = static_cast<int>(i); }
        nearest(f, from, shape.w, shape.h);
        for (size_t i = 0; i < f.size(); ++i)
            if (much(i) <= 0.004f) d.v[i] = (outer ? 1.0f : -1.0f) * (std::sqrt(std::min(f[i], 1e10f)) - (much(static_cast<size_t>(from[i])) - 0.5f));
    };
    for (size_t i = 0; i < d.v.size(); ++i) d.v[i] = 0.5f - shape.v[i];
    side(true);
    side(false);
    return d;
}
// One cover an effect needs, and how to make a tile of it.
struct Job {
    const Effect* e;
    enum class What : uint8_t { Fall, Edge, Middle, Satin, StrokeOut, StrokeIn, Light, Shade } what;
    uint8_t outside = 0;  // what it is far from every edge
    bool inside = true;   // only wanted where the shape is
    int dx = 0, dy = 0, border = 0;
    bool turned = false;  // a pillow's outer side: what was raised sinks
};

std::pair<int, int> fall(const Effect& e) {
    const float t = e.angle * std::numbers::pi_v<float> / 180;
    return {static_cast<int>(std::lround(-std::cos(t) * e.distance)), static_cast<int>(std::lround(std::sin(t) * e.distance))};
}

float strokeOut(const Effect& e) { return e.side == Effect::Side::Outside ? e.size : e.side == Effect::Side::Center ? e.size / 2 : 0; }
float strokeIn(const Effect& e) { return e.side == Effect::Side::Inside ? e.size : e.side == Effect::Side::Center ? e.size / 2 : 0; }
float softness(const Effect& e) { return e.size * (1 - e.spread); }
int softBorder(const Effect& e) { return reachOf(softness(e)) + static_cast<int>(std::ceil(e.size * e.spread)) + 2; }

// Of an emboss, half lies on either side of the edge.
float bevelWide(const Effect& e) { return e.bevel == Effect::Bevel::Emboss || e.bevel == Effect::Bevel::Pillow ? e.size / 2 : e.size; }
int bevelBorder(const Effect& e) { return static_cast<int>(std::ceil(bevelWide(e))) + reachOf((e.hard ? 0.0f : bevelWide(e)) + e.soften) + 3; }

// The effects from the bottom up, as they lie on one another.
std::vector<Job> jobsOf(const Effects& fx) {
    std::vector<Job> jobs;
    const auto each = [&](Type t, auto&& make) {
        for (auto it = fx.list.rbegin(); it != fx.list.rend(); ++it)
            if (it->type == t && it->on) make(*it);
    };
    using What = Job::What;
    const auto shifted = [](Job j) { std::tie(j.dx, j.dy) = fall(*j.e); return j; };
    each(Type::DropShadow, [&](const Effect& e) { jobs.push_back(shifted({&e, What::Fall, 0, false, 0, 0, softBorder(e)})); });
    each(Type::OuterGlow, [&](const Effect& e) { jobs.push_back({&e, What::Fall, 0, false, 0, 0, softBorder(e)}); });
    each(Type::Bevel, [&](const Effect& e) {  // its outer side lies round the shape, under a stroke
        if (e.bevel == Effect::Bevel::Inner) return;
        const bool turned = e.bevel == Effect::Bevel::Pillow;
        jobs.push_back({&e, What::Shade, 0, false, 0, 0, bevelBorder(e), turned});
        jobs.push_back({&e, What::Light, 0, false, 0, 0, bevelBorder(e), turned});
    });
    each(Type::Stroke, [&](const Effect& e) { if (strokeOut(e) > 0) jobs.push_back({&e, What::StrokeOut, 0, false, 0, 0, static_cast<int>(std::ceil(strokeOut(e))) + 2}); });
    each(Type::PatternOverlay, [&](const Effect& e) { jobs.push_back({&e, What::Edge, 255, true, 0, 0, -1}); });
    each(Type::GradientOverlay, [&](const Effect& e) { jobs.push_back({&e, What::Edge, 255, true, 0, 0, -1}); });
    each(Type::ColourOverlay, [&](const Effect& e) { jobs.push_back({&e, What::Edge, 255, true, 0, 0, -1}); });
    each(Type::Satin, [&](const Effect& e) { jobs.push_back(shifted({&e, What::Satin, static_cast<uint8_t>(e.invert ? 255 : 0), true, 0, 0, reachOf(e.size) + 2})); });
    each(Type::InnerGlow, [&](const Effect& e) { jobs.push_back({&e, e.fromCentre ? What::Middle : What::Edge, static_cast<uint8_t>(e.fromCentre ? 255 : 0), true, 0, 0, softBorder(e)}); });
    each(Type::InnerShadow, [&](const Effect& e) { jobs.push_back(shifted({&e, What::Edge, 0, true, 0, 0, softBorder(e)})); });
    each(Type::Stroke, [&](const Effect& e) { if (strokeIn(e) > 0) jobs.push_back({&e, What::StrokeIn, 0, true, 0, 0, static_cast<int>(std::ceil(strokeIn(e))) + 2}); });
    each(Type::Bevel, [&](const Effect& e) {
        if (e.bevel == Effect::Bevel::Outer) return;
        jobs.push_back({&e, What::Shade, 0, true, 0, 0, bevelBorder(e)});
        jobs.push_back({&e, What::Light, 0, true, 0, 0, bevelBorder(e)});
    });
    return jobs;
}

// A glow is brought up until its middle is full: at a range of 50% it is solid at the edge itself.
void lift(Plane& p, const Effect& e) {
    if (e.type != Type::OuterGlow && e.type != Type::InnerGlow) return;
    const float k = 1 / std::max(0.01f, e.range);
    for (float& v : p.v) v = std::min(1.0f, v * k);
}

// What a contour makes of a fall.
void bend(Plane& p, const Effect& e) {
    if (e.contour.size() < 2) return;
    std::array<float, 257> t{};
    for (size_t i = 0; i < t.size(); ++i) t[i] = std::clamp(curveAt(e.contour, static_cast<float>(i) * 255 / 256) / 255, 0.0f, 1.0f);
    for (float& v : p.v) { const float at = std::clamp(v, 0.0f, 1.0f) * 256; const auto i = std::min<size_t>(255, static_cast<size_t>(at)); v = t[i] + (t[i + 1] - t[i]) * (at - static_cast<float>(i)); }
}
// From a shape to how much of a shadow or a glow lies round it.
void fallOff(Plane& p, const Effect& e) {
    const float by = e.size * e.spread;
    if (e.precise && (e.type == Type::OuterGlow || e.type == Type::InnerGlow)) {
        for (float& v : p.v) v = v > 0.004f ? 1.0f : 0.0f;
        const Plane d = distances(p);  // from the edge; half a pixel more from the middle of the nearest pixel in it
        for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = 0.5f * std::clamp(1 - std::max(d.v[i] + 0.5f - by, 0.0f) / (e.size - by + 1), 0.0f, 1.0f);
    } else {
        // It grows from where its edge is, and whatever of it was faint is whole then.
        if (by >= 0.05f) {
            const Plane d = distances(p);
            for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = std::max(std::min(1.0f, p.v[i] * kSpreadGain), std::clamp(by - d.v[i] + 0.5f, 0.0f, 1.0f));
        }
        soften(p, softness(e));
    }
    lift(p, e);
    bend(p, e);
}

// The shape round a tile, moved by (dx, dy). False when it is the same grey all over, given in `same`.
bool around(const ShapeReader& shape, const Rect& tile, int border, int dx, int dy, Plane& out, uint8_t& same) {
    const Rect r{tile.x - border - dx, tile.y - border - dy, tile.w + 2 * border, tile.h + 2 * border};
    std::vector<uint8_t> g(static_cast<size_t>(r.w) * r.h);
    shape(r, g.data());
    same = g[0];
    if (std::ranges::all_of(g, [&](uint8_t v) { return v == same; }) && (same == 0 || same == 255)) return false;
    out = Plane(r.w, r.h);
    for (size_t i = 0; i < g.size(); ++i) out.v[i] = g[i] / 255.0f;
    return true;
}

// Fills `out` (a tile); false when all of it is what the cover is outside anyway.
bool makeTile(const Job& j, const ShapeReader& shape, const Rect& tile, std::vector<uint8_t>& out) {
    using What = Job::What;
    const Effect& e = *j.e;
    Plane p(0, 0);
    uint8_t same = 0;
    const auto flat = [&](uint8_t v) { std::ranges::fill(out, v); return v != j.outside; };
    const auto bent = [&](uint8_t v) { return e.contour.size() < 2 ? v : static_cast<uint8_t>(std::clamp(curveAt(e.contour, v), 0.0f, 255.0f) + 0.5f); };
    const auto give = [&](auto&& at) {
        bool any = false;
        for (int y = 0; y < tile.h; ++y)
            for (int x = 0; x < tile.w; ++x) {
                const auto v = static_cast<uint8_t>(std::clamp(at(x, y), 0.0f, 1.0f) * 255 + 0.5f);
                out[static_cast<size_t>(y) * kTile + x] = v;
                any = any || v != j.outside;
            }
        return any;
    };
    const auto middle = [&](const Plane& k) { return [&k, b = j.border](int x, int y) { return k.row(y + b)[x + b]; }; };
    switch (j.what) {
        case What::Fall:
            if (!around(shape, tile, j.border, j.dx, j.dy, p, same)) return flat(bent(same));
            fallOff(p, e);
            return give(middle(p));
        case What::Edge:
        case What::Middle: {
            const bool centre = j.what == What::Middle;
            if (!around(shape, tile, j.border, j.dx, j.dy, p, same)) return flat(static_cast<uint8_t>(centre ? 255 - bent(static_cast<uint8_t>(255 - same)) : bent(static_cast<uint8_t>(255 - same))));
            for (float& v : p.v) v = 1 - v;
            fallOff(p, e);
            if (centre) for (float& v : p.v) v = 1 - v;
            return give(middle(p));
        }
        case What::Satin: {
            Plane q(0, 0);
            uint8_t other = 0;
            const bool a = around(shape, tile, j.border, j.dx, j.dy, p, same), b = around(shape, tile, j.border, -j.dx, -j.dy, q, other);
            const int w = tile.w + 2 * j.border, h = tile.h + 2 * j.border;
            if (!a) { p = Plane(w, h); std::ranges::fill(p.v, same / 255.0f); }
            if (!b) { q = Plane(w, h); std::ranges::fill(q.v, other / 255.0f); }
            if (!a && !b && same == other) return flat(e.invert ? 255 : 0);
            if (a) soften(p, e.size);
            if (b) soften(q, e.size);
            for (size_t i = 0; i < p.v.size(); ++i) { const float d = std::fabs(p.v[i] - q.v[i]); p.v[i] = e.invert ? 1 - d : d; }
            bend(p, e);
            return give(middle(p));
        }
        case What::StrokeOut: {
            if (!around(shape, tile, j.border, 0, 0, p, same)) return flat(same);
            const Plane d = distances(p);
            const float r = strokeOut(e);
            return give([&](int x, int y) { return r - d.row(y + j.border)[x + j.border] + 0.5f; });
        }
        case What::StrokeIn: {
            if (!around(shape, tile, j.border, 0, 0, p, same)) return flat(static_cast<uint8_t>(same ? 0 : 255));
            const Plane d = distances(p);
            const float r = strokeIn(e);
            return give([&](int x, int y) { return r + d.row(y + j.border)[x + j.border] + 0.5f; });
        }
        case What::Light:
        case What::Shade: {
            if (!around(shape, tile, j.border, 0, 0, p, same)) return flat(0);
            // A slope along the edge, `size` wide: straight and sharp, or as round as a soft shape. Its light is how it
            // leans towards the lamp, less what level ground gets.
            const float wide = bevelWide(e);
            if (e.hard) {
                const Plane d = distances(p);
                for (size_t i = 0; i < p.v.size(); ++i) p.v[i] = e.bevel == Effect::Bevel::Inner ? std::clamp(-d.v[i], 0.0f, wide) : e.bevel == Effect::Bevel::Outer ? std::clamp(wide - d.v[i], 0.0f, wide) : std::clamp(wide - d.v[i], 0.0f, 2 * wide);
            } else {
                soften(p, std::max(0.35f, wide));
                for (float& v : p.v) v *= wide;
            }
            soften(p, e.soften);
            const float t = e.angle * std::numbers::pi_v<float> / 180, k = e.altitude * std::numbers::pi_v<float> / 180;
            const float lx = std::cos(t) * std::cos(k), ly = -std::sin(t) * std::cos(k), lz = std::sin(k), steep = e.depth * (e.up != j.turned ? 1.0f : -1.0f);
            return give([&](int x, int y) {
                const int px = x + j.border, py = y + j.border;
                const float gx = (p.row(py)[px + 1] - p.row(py)[px - 1]) / 2 * steep, gy = (p.row(py + 1)[px] - p.row(py - 1)[px]) / 2 * steep;
                const float lit = (-gx * lx - gy * ly + lz) / std::sqrt(gx * gx + gy * gy + 1);
                return j.what == What::Light ? (lz < 1 ? (lit - lz) / (1 - lz) : 0) : (lz > 0 ? (lz - lit) / std::max(lz, 0.2f) : 0);
            });
        }
    }
    return false;
}

Rect grown(const Rect& r, int by) { return r.empty() ? r : Rect{r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by}; }

void make(const Job& j, const ShapeReader& shape, const Rect& where, const Rect& inked, Raster& into) {
    // Where it can be anything but `outside`: in the shape, or as far round it as it is seen.
    Rect r = j.inside ? inked : grown({inked.x + j.dx, inked.y + j.dy, inked.w, inked.h}, j.border);
    r = intersect(r, where);
    if (r.empty()) return;
    struct One { int tx, ty; bool any = false; std::vector<uint8_t> px; };
    std::vector<One> tiles;
    for (int ty = floorDiv(r.y, kTile); ty <= floorDiv(r.bottom() - 1, kTile); ++ty)
        for (int tx = floorDiv(r.x, kTile); tx <= floorDiv(r.right() - 1, kTile); ++tx) tiles.push_back({tx, ty, false, {}});
    JobSystem::instance().parallelFor(0, tiles.size(), 1, [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            tiles[i].px.resize(static_cast<size_t>(kTile) * kTile);
            tiles[i].any = makeTile(j, shape, {tiles[i].tx * kTile, tiles[i].ty * kTile, kTile, kTile}, tiles[i].px);
        }
    });
    bool emptied = false;
    for (One& t : tiles) {
        into.setTile(t.tx, t.ty, t.px);
        emptied = emptied || !t.any;
    }
    if (emptied) into.prune();
}

// ---- a gradient's colours
using Rgb3 = std::array<double, 3>;
Rgb3 toLinear(Rgb3 c) { for (double& v : c) v = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); return c; }
Rgb3 fromLinear(Rgb3 c) { for (double& v : c) { v = std::clamp(v, 0.0, 1.0); v = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055; } return c; }
Rgb3 times(const std::array<Rgb3, 3>& m, const Rgb3& v) { Rgb3 o{}; for (size_t i = 0; i < 3; ++i) o[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2]; return o; }
// OKLab, Ottosson's: where an even step looks even.
Rgb3 toLab(const Rgb3& c) {
    Rgb3 l = times({{{0.4122214708, 0.5363325363, 0.0514459929}, {0.2119034982, 0.6806995451, 0.1073969566}, {0.0883024619, 0.2817188376, 0.6299787005}}}, toLinear(c));
    for (double& v : l) v = std::cbrt(v);
    return times({{{0.2104542553, 0.7936177850, -0.0040720468}, {1.9779984951, -2.4285922050, 0.4505937099}, {0.0259040371, 0.7827717662, -0.8086757660}}}, l);
}
Rgb3 fromLab(const Rgb3& c) {
    Rgb3 l = times({{{1.0, 0.3963377774, 0.2158037573}, {1.0, -0.1055613458, -0.0638541728}, {1.0, -0.0894841775, -1.2914855480}}}, c);
    for (double& v : l) v = v * v * v;
    return fromLinear(times({{{4.0767416621, -3.3077115913, 0.2309699292}, {-1.2684380046, 2.6097574011, -0.3413193965}, {-0.0041960863, -0.7034186147, 1.7076147010}}}, l));
}
// The smooth way: one bent line through the stops and the middles between them, in OKLab. Its pace along the gradient
// bends with it.
std::vector<std::array<double, 4>> smoothLine(const std::vector<std::pair<float, Rgb3>>& stops) {
    using P = std::array<double, 4>;
    std::vector<P> k;
    for (const auto& [t, c] : stops) {
        const Rgb3 l = toLab(c);
        const P p{t, l[0], l[1], l[2]};
        if (!k.empty() && p[0] > k.back()[0]) { P m{}; for (size_t i = 0; i < 4; ++i) m[i] = (k.back()[i] + p[i]) / 2; k.push_back(m); }
        k.push_back(p);
    }
    std::vector<P> chord(k.size() - 1), lean(k.size());
    for (size_t i = 0; i + 1 < k.size(); ++i) for (size_t c = 0; c < 4; ++c) chord[i][c] = k[i + 1][c] - k[i][c];
    const auto flat = [](const P& c) { return std::fabs(c[1]) < 1e-9 && std::fabs(c[2]) < 1e-9 && std::fabs(c[3]) < 1e-9; };
    for (size_t c = 0; c < 4; ++c) { const double part = c ? 0.45 : 0.75; lean.front()[c] = chord.front()[c] * part; lean.back()[c] = chord.back()[c] * part; }
    for (size_t i = 1; i + 1 < k.size(); ++i) {
        const P &a = chord[i - 1], &b = chord[i];
        const double ra = std::sqrt(a[0]), rb = std::sqrt(b[0]), share = ra + rb > 0 ? rb / (ra + rb) : 0.5;
        const bool fa = flat(a), fb = flat(b);
        lean[i][0] = share * (fa ? 0 : a[0]) + (1 - share) * (fb ? 0 : b[0]);
        for (size_t c = 1; c < 4; ++c) lean[i][c] = fa || fb ? 0 : share * a[c] + (1 - share) * b[c];
    }
    std::vector<P> out;
    constexpr int kParts = 256;
    double last = 0;
    for (size_t i = 0; i + 1 < k.size(); ++i)
        for (int n = 0; n <= kParts; ++n) {
            const double t = static_cast<double>(n) / kParts, t2 = t * t, t3 = t2 * t;
            P p{};
            for (size_t c = 0; c < 4; ++c) p[c] = (2 * t3 - 3 * t2 + 1) * k[i][c] + (t3 - 2 * t2 + t) * lean[i][c] + (3 * t2 - 2 * t3) * k[i + 1][c] + (t3 - t2) * lean[i + 1][c];
            p[0] = last = std::max(last, std::clamp(p[0], k[i][0], k[i + 1][0]));
            const Rgb3 rgb = fromLab({p[1], p[2], p[3]});
            out.push_back({p[0], rgb[0], rgb[1], rgb[2]});
        }
    return out;
}

std::vector<std::array<float, 4>> stepsOf(const GradientFill& g) {
    using Method = GradientFill::Method;
    std::vector<std::array<float, 4>> out(1025, {0, 0, 0, 1});
    const double bend = g.method == Method::Plain || g.method == Method::Smooth ? 0 : std::clamp(g.smoothness, 0.0f, 1.0f) / 2;
    // The stops round t and how far it is between them; slower next to a stop, as smooth as was asked for.
    const auto between = [](const auto& stops, float t, double bent) {
        size_t i = 0;
        while (i < stops.size() && stops[i].first <= t) ++i;
        if (i == 0) return std::tuple(size_t{0}, size_t{0}, 0.0);
        if (i == stops.size()) return std::tuple(i - 1, i - 1, 0.0);
        const double u = std::clamp(static_cast<double>(t - stops[i - 1].first) / std::max(1e-9f, stops[i].first - stops[i - 1].first), 0.0, 1.0);
        return std::tuple(i - 1, i, (1 - bent) * u + bent * u * u * (3 - 2 * u));
    };
    std::vector<std::pair<float, Rgb3>> stops;
    for (const auto& [t, c] : g.colours) {
        Rgb3 v{c[0] / 255.0, c[1] / 255.0, c[2] / 255.0};
        stops.emplace_back(t, g.method == Method::Linear ? toLinear(v) : g.method == Method::Perceptual ? toLab(v) : v);
    }
    const auto line = g.method == Method::Smooth && stops.size() > 1 ? smoothLine(stops) : std::vector<std::array<double, 4>>{};
    for (size_t i = 0; i < out.size(); ++i) {
        const float raw = static_cast<float>(i) / 1024, t = g.reverse ? 1 - raw : raw;
        if (!line.empty()) {
            const auto at = std::ranges::lower_bound(line, static_cast<double>(t), {}, [](const auto& p) { return p[0]; });
            const auto &q = at == line.end() ? line.back() : *at, &p = at == line.begin() || at == line.end() ? q : *(at - 1);
            const double u = q[0] > p[0] ? (t - p[0]) / (q[0] - p[0]) : 0;
            for (size_t c = 0; c < 3; ++c) out[i][c] = static_cast<float>(p[c + 1] + (q[c + 1] - p[c + 1]) * std::clamp(u, 0.0, 1.0));
        } else if (!stops.empty()) {
            const auto [a, b, u] = between(stops, t, bend);
            Rgb3 v{};
            for (size_t c = 0; c < 3; ++c) v[c] = stops[a].second[c] + (stops[b].second[c] - stops[a].second[c]) * u;
            if (g.method == Method::Linear) v = fromLinear(v); else if (g.method == Method::Perceptual) v = fromLab(v);
            for (size_t c = 0; c < 3; ++c) out[i][c] = static_cast<float>(std::clamp(v[c], 0.0, 1.0));
        }
        if (!g.alphas.empty()) {
            const auto [a, b, u] = between(g.alphas, t, g.method == Method::Classic ? bend : 0);
            out[i][3] = g.alphas[a].second + (g.alphas[b].second - g.alphas[a].second) * static_cast<float>(u);
        }
    }
    return out;
}

// Where a gradient's line runs over a box, on whole pixels: from its start, or its middle for the round ones, to its end.
struct Line { double x = 0, y = 0, dx = 0, dy = 0; };
Line lineOver(const Rect& r, float grown, const GradientFill& g) {
    const double left = r.x - static_cast<double>(grown), top = r.y - static_cast<double>(grown), w = std::max(1.0, r.w + 2.0 * grown), h = std::max(1.0, r.h + 2.0 * grown);
    const double t = g.angle * std::numbers::pi / 180, x = left + w * (0.5 + g.right), y = top + h * (0.5 + g.down);
    double dx = std::cos(t), dy = -std::sin(t);
    const double half = 0.5 / std::max(std::fabs(dx) / w, std::fabs(dy) / h);
    dx *= half; dy *= half;
    const auto down = [](double v) { return std::floor(v + 1e-3); };
    double x0 = down(x - dx), y0 = down(y - dy), x1 = down(x + dx), y1 = down(y + dy);
    const double mx = down(x), my = down(y);
    if (g.scale != 1) {
        const double ax = std::trunc(dx * g.scale + std::copysign(1e-3, dx)), ay = std::trunc(dy * g.scale + std::copysign(1e-3, dy));
        x0 = mx - ax; y0 = my - ay; x1 = mx + ax; y1 = my + ay;
    }
    if (g.style != GradientFill::Style::Linear) { x0 = mx; y0 = my; }
    if (x0 == x1 && y0 == y1) { x1 = x + dx * g.scale; y1 = y + dy * g.scale; x0 = g.style == GradientFill::Style::Linear ? x - dx * g.scale : x; y0 = g.style == GradientFill::Style::Linear ? y - dy * g.scale : y; }
    return {x0, y0, x1 - x0, y1 - y0};
}

bool hasCover(const Job& j) { return j.border >= 0; }

// The pattern of an effect over the shape and what it reaches past it; empty when it has none, or nobody knows it.
Raster pictureOf(const Effect& e, const Rect& inked) {
    if (e.pattern.empty() || inked.empty() || (e.type != Type::PatternOverlay && e.type != Type::Stroke)) return Raster(4);
    const PatternPtr p = patternOf(e.pattern);
    return p ? tiled(*p, grown(inked, e.type == Type::Stroke ? static_cast<int>(std::ceil(strokeOut(e))) + 2 : 1), e.patternX, e.patternY, e.patternScale, e.patternAngle) : Raster(4);
}

} // namespace

bool Effects::active() const { return on && std::ranges::any_of(list, &Effect::on); }

float Effects::reach() const {
    float r = 0;
    if (on)
        for (const Job& j : jobsOf(*this)) r = std::max(r, static_cast<float>(j.border + std::max(std::abs(j.dx), std::abs(j.dy))) + 1);
    return r;
}

std::shared_ptr<EffectCovers> makeCovers(std::shared_ptr<const Effects> effects, const ShapeReader& shape, const Rect& inked) {
    auto out = std::make_shared<EffectCovers>();
    out->effects = std::move(effects);
    out->shape = inked;
    constexpr Rect everywhere{-(1 << 28), -(1 << 28), 1 << 29, 1 << 29};
    for (const Job& j : jobsOf(*out->effects)) {
        out->covers.emplace_back(1, j.outside);
        if (hasCover(j)) make(j, shape, everywhere, inked, out->covers.back());
        const bool shaded = j.e->type == Type::GradientOverlay || (j.e->useGradient && (j.e->type == Type::Stroke || j.e->type == Type::OuterGlow || j.e->type == Type::InnerGlow));
        out->pictures.push_back(pictureOf(*j.e, inked));
        out->gradients.push_back(shaded ? stepsOf(j.e->gradient) : std::vector<std::array<float, 4>>{});
    }
    return out;
}

void remakeCovers(EffectCovers& c, const ShapeReader& shape, const Rect& changed, const Rect& inked) {
    const bool other = std::exchange(c.shape, inked) != inked;
    size_t i = 0;
    for (const Job& j : jobsOf(*c.effects)) {
        if (hasCover(j)) make(j, shape, grown(changed, j.border + std::max(std::abs(j.dx), std::abs(j.dy))), inked, c.covers[i]);
        if (other) c.pictures[i] = pictureOf(*j.e, inked);
        ++i;
    }
}

Raster painted(const GradientFill& g, const Rect& box, const Rect& area) {
    // An effect over everything, drawn by the compositor itself: one way to lay a gradient, not two.
    Effects fx;
    fx.list.push_back(effectOf(Type::GradientOverlay));
    fx.list[0].gradient = g;
    fx.list[0].opacity = 1;
    auto covers = makeCovers(std::make_shared<const Effects>(fx), [](const Rect& r, uint8_t* grey) { std::fill_n(grey, static_cast<size_t>(r.w) * r.h, uint8_t{255}); }, box);
    Paint p = paintsOf(*covers, {}, 0).front();
    p.place = Paint::Place::Under;
    Node n;
    n.paints.push_back(p);
    Raster out(4);
    for (int y = 0; y < area.h; y += 256) {
        const Rect part{area.x, area.y + y, area.w, std::min(256, area.h - y)};
        std::vector<uint8_t> px(static_cast<size_t>(part.w) * part.h * 4);
        flatten({n}, part, px.data());
        out.write(part, px.data());
    }
    return out;
}

std::vector<Paint> paintsOf(const EffectCovers& c, Rect at, int level) {
    std::vector<Paint> out;
    size_t i = 0;
    const float scale = 1.0f / static_cast<float>(1 << level);
    for (const Job& j : jobsOf(*c.effects)) {
        const Effect& e = *j.e;
        Paint p;
        p.place = j.inside ? Paint::Place::Inside : Paint::Place::Under;
        const bool shade = j.what == Job::What::Shade;
        p.blend = shade ? e.shadeBlend : e.blend;
        p.opacity = shade ? e.shadeOpacity : e.opacity;
        const Colour& col = shade ? e.shade : e.colour;
        p.colour = {col[0] / 255.0f, col[1] / 255.0f, col[2] / 255.0f};
        p.seenThrough = e.type == Type::DropShadow && !e.knocksOut;
        p.hides = j.what == Job::What::StrokeOut;
        p.at = at;
        if (hasCover(j)) p.cover = &c.covers[i];
        if (!e.pattern.empty() && (e.type == Type::PatternOverlay || e.type == Type::Stroke)) {
            if (c.pictures[i].tiles().empty()) { ++i; continue; }  // a pattern nobody knows is not drawn
            p.picture = &c.pictures[i];
        } else if (e.type == Type::PatternOverlay) { ++i; continue; }
        if (!c.gradients[i].empty()) {
            p.steps = c.gradients[i].data();
            p.style = static_cast<uint8_t>(e.gradient.style);
        }
        if (e.type == Type::OuterGlow || e.type == Type::InnerGlow) p.style = 5;  // by its cover
        else if (p.steps) {
            const Line l = lineOver(c.shape, e.type == Type::Stroke ? strokeOut(e) : 0, e.gradient);
            // A pixel has the colour of its corner. In the small copies its middle stands for as many corners as it holds.
            p.cx = static_cast<float>(at.x) + static_cast<float>(l.x + 0.5) * scale;
            p.cy = static_cast<float>(at.y) + static_cast<float>(l.y + 0.5) * scale;
            double dx = l.dx, dy = l.dy;
            if (e.gradient.style == GradientFill::Style::Diamond) {  // its sides are nearest the middle half a right angle off
                const double sx = (dx + dy) / 2, sy = (dy - dx) / 2, cx = std::ceil(sx), cy = std::ceil(sy);
                dx = cx != 0 || cy != 0 ? cx : sx;
                dy = cx != 0 || cy != 0 ? cy : sy;
            }
            const double unit = 1 / std::max(1e-9, dx * dx + dy * dy) / scale;
            p.ux = static_cast<float>(dx * unit);
            p.uy = static_cast<float>(dy * unit);
        }
        out.push_back(p);
        ++i;
    }
    return out;
}

// ---------------------------------------------------------------- as text

namespace {
constexpr std::array<std::pair<std::string_view, std::string_view>, static_cast<size_t>(Type::Count)> kNames{{
    {"dropShadow", "Drop Shadow"}, {"innerShadow", "Inner Shadow"}, {"outerGlow", "Outer Glow"}, {"innerGlow", "Inner Glow"}, {"bevel", "Bevel & Emboss"},
    {"satin", "Satin"}, {"colourOverlay", "Color Overlay"}, {"gradientOverlay", "Gradient Overlay"}, {"stroke", "Stroke"}, {"patternOverlay", "Pattern Overlay"}}};
constexpr std::array<std::string_view, 5> kStyles{"linear", "radial", "angle", "reflected", "diamond"};
constexpr std::array<std::string_view, 5> kMethods{"classic", "perceptual", "linear", "smooth", "plain"};
constexpr std::array<std::string_view, 4> kBevels{"inner", "outer", "emboss", "pillow"};
constexpr std::array<std::string_view, 3> kSides{"outside", "inside", "center"};

// The numbers of an effect, once for reading, writing, limits and dialogs. `scale` is what one unit shown is inside.
struct Value {
    const char *name, *label, *unit;
    float Effect::*at;
    double min, max, scale;
    uint32_t types;  // which effects have it, by bit
};
constexpr uint32_t bit(Type t) { return 1u << static_cast<uint32_t>(t); }
constexpr uint32_t kSoft = bit(Type::DropShadow) | bit(Type::InnerShadow) | bit(Type::OuterGlow) | bit(Type::InnerGlow), kAll = (1u << static_cast<uint32_t>(Type::Count)) - 1;
constexpr uint32_t kCast = bit(Type::DropShadow) | bit(Type::InnerShadow) | bit(Type::Satin);
constexpr std::array<Value, 12> kValues{{
    {"opacity", "Opacity", "%", &Effect::opacity, 0, 100, 0.01, kAll},
    {"angle", "Angle", "\u00B0", &Effect::angle, -180, 180, 1, kCast | bit(Type::Bevel)},
    {"distance", "Distance", "px", &Effect::distance, 0, 30000, 1, kCast},
    {"spread", "Spread", "%", &Effect::spread, 0, 100, 0.01, kSoft},
    {"size", "Size", "px", &Effect::size, 0, 250, 1, kSoft | bit(Type::Satin) | bit(Type::Bevel) | bit(Type::Stroke)},
    {"range", "Range", "%", &Effect::range, 1, 100, 0.01, bit(Type::OuterGlow) | bit(Type::InnerGlow)},
    {"depth", "Depth", "%", &Effect::depth, 1, 1000, 0.01, bit(Type::Bevel)},
    {"soften", "Soften", "px", &Effect::soften, 0, 16, 1, bit(Type::Bevel)},
    {"altitude", "Altitude", "\u00B0", &Effect::altitude, 0, 90, 1, bit(Type::Bevel)},
    {"shadeOpacity", "Shadow opacity", "%", &Effect::shadeOpacity, 0, 100, 0.01, bit(Type::Bevel)},
    {"patternScale", "Scale", "%", &Effect::patternScale, 1, 1000, 0.01, bit(Type::PatternOverlay) | bit(Type::Stroke)},
    {"patternAngle", "Angle", "\u00B0", &Effect::patternAngle, -180, 180, 1, bit(Type::PatternOverlay) | bit(Type::Stroke)},
}};
struct Switch { const char *name, *label; bool Effect::*at; uint32_t types; };
constexpr std::array<Switch, 7> kSwitches{{
    {"knocksOut", "Layer knocks out the shadow", &Effect::knocksOut, bit(Type::DropShadow)},
    {"fromCentre", "From the centre", &Effect::fromCentre, bit(Type::InnerGlow)},
    {"invert", "Invert", &Effect::invert, bit(Type::Satin)},
    {"up", "Raised", &Effect::up, bit(Type::Bevel)},
    {"hard", "Chiselled edge", &Effect::hard, bit(Type::Bevel)},
    {"precise", "Precise", &Effect::precise, bit(Type::OuterGlow) | bit(Type::InnerGlow)},
    {"useGradient", "Gradient", &Effect::useGradient, bit(Type::Stroke) | bit(Type::OuterGlow) | bit(Type::InnerGlow)},
}};

std::string hexOf(uint8_t r, uint8_t g, uint8_t b) {
    char s[8];
    std::snprintf(s, sizeof s, "#%02X%02X%02X", r, g, b);
    return s;
}
bool fromHex(const std::string& s, std::array<uint8_t, 3>& out) {
    if (s.size() != 7 || s[0] != '#' || s.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
    for (size_t i = 0; i < 3; ++i) out[i] = static_cast<uint8_t>(std::stoi(s.substr(1 + 2 * i, 2), nullptr, 16));
    return true;
}
bool has(const Json& j, const char* k) { return j.isObject() && j.contains(k); }
float numberIn(const Json& j, const char* k, float now, double lo, double hi) {
    if (!has(j, k)) return now;
    const double v = j.at(k).asNumber(now);
    return std::isfinite(v) ? static_cast<float>(std::clamp(v, lo, hi)) : now;
}

Json gradientJson(const GradientFill& g) {
    Json j = Json::object(), colours = Json::array(), alphas = Json::array();
    j["style"] = Json(std::string(kStyles[static_cast<size_t>(g.style)]));
    j["angle"] = Json(g.angle); j["scale"] = Json(g.scale); j["reverse"] = Json(g.reverse);
    j["method"] = Json(std::string(kMethods[static_cast<size_t>(g.method)])); j["smoothness"] = Json(g.smoothness); j["right"] = Json(g.right); j["down"] = Json(g.down);
    for (const auto& [t, c] : g.colours) colours.push(Json(Json::Array{Json(t), Json(hexOf(c[0], c[1], c[2]))}));
    for (const auto& [t, a] : g.alphas) alphas.push(Json(Json::Array{Json(t), Json(a)}));
    j["colours"] = std::move(colours); j["alphas"] = std::move(alphas);
    return j;
}
GradientFill gradientFrom(const Json& j, GradientFill g) {
    if (has(j, "style"))
        if (const auto it = std::ranges::find(kStyles, j.at("style").asString()); it != kStyles.end()) g.style = static_cast<GradientFill::Style>(it - kStyles.begin());
    g.angle = numberIn(j, "angle", g.angle, -360, 360);
    g.scale = numberIn(j, "scale", g.scale, 0.01, 10);
    if (has(j, "reverse")) g.reverse = j.at("reverse").asBool();
    if (has(j, "method"))
        if (const auto it = std::ranges::find(kMethods, j.at("method").asString()); it != kMethods.end()) g.method = static_cast<GradientFill::Method>(it - kMethods.begin());
    g.smoothness = numberIn(j, "smoothness", g.smoothness, 0, 1);
    g.right = numberIn(j, "right", g.right, -10, 10);
    g.down = numberIn(j, "down", g.down, -10, 10);
    const auto stops = [&](const char* key, auto& into, auto&& read) {
        if (!has(j, key) || !j.at(key).isArray()) return;
        std::remove_reference_t<decltype(into)> now;
        for (const Json& s : j.at(key).asArray()) {
            if (now.size() >= 100 || !s.isArray() || s.asArray().size() != 2) continue;
            const double t = s.asArray()[0].asNumber();
            if (std::isfinite(t)) read(static_cast<float>(std::clamp(t, 0.0, 1.0)), s.asArray()[1], now);
        }
        std::ranges::stable_sort(now, {}, [](const auto& s) { return s.first; });
        if (!now.empty()) into = std::move(now);
    };
    stops("colours", g.colours, [](float t, const Json& v, auto& now) { if (std::array<uint8_t, 3> c{}; fromHex(v.asString(), c)) now.emplace_back(t, c); });
    stops("alphas", g.alphas, [](float t, const Json& v, auto& now) { now.emplace_back(t, static_cast<float>(std::clamp(v.asNumber(1), 0.0, 1.0))); });
    return g;
}
} // namespace

std::string_view effectId(Type t) { return kNames[static_cast<size_t>(t)].first; }
bool effectFromId(std::string_view id, Type& out) {
    const auto it = std::ranges::find(kNames, id, [](const auto& n) { return n.first; });
    if (it == kNames.end()) return false;
    out = static_cast<Type>(it - kNames.begin());
    return true;
}

Effect effectOf(Type t) {
    Effect e;
    e.type = t;
    switch (t) {
        case Type::DropShadow:
        case Type::InnerShadow: e.blend = Blend::Multiply; e.opacity = 0.35f; e.distance = 8; e.size = 16; break;
        case Type::OuterGlow:
        case Type::InnerGlow: e.blend = Blend::Screen; e.opacity = 0.6f; e.colour = {255, 240, 190, 255}; e.size = 20; break;
        case Type::Bevel: e.blend = Blend::Screen; e.opacity = 0.75f; e.colour = {255, 255, 255, 255}; e.size = 8; break;
        case Type::Satin: e.blend = Blend::Multiply; e.opacity = 0.5f; e.angle = 19; e.distance = 11; e.size = 14; e.invert = true; break;
        case Type::ColourOverlay: e.colour = {61, 107, 252, 255}; break;
        case Type::Stroke: e.size = 3; break;
        case Type::PatternOverlay: e.pattern = "effectdraft-checks"; break;
        default: break;
    }
    return e;
}

Json effectJson(const Effect& e) {
    Json j = Json::object();
    const uint32_t b = bit(e.type);
    j["effect"] = Json(std::string(effectId(e.type)));
    j["on"] = Json(e.on);
    j["blend"] = Json(std::string(blendPsdKey(e.blend)));
    for (const Value& v : kValues) if (v.types & b) j[v.name] = Json(e.*v.at);
    for (const Switch& s : kSwitches) if (s.types & b) j[s.name] = Json(e.*s.at);
    if (e.type == Type::PatternOverlay || (e.type == Type::Stroke && !e.pattern.empty())) { j["pattern"] = Json(e.pattern); j["patternX"] = Json(e.patternX); j["patternY"] = Json(e.patternY); }
    if (e.type != Type::GradientOverlay && e.type != Type::PatternOverlay) j["colour"] = Json(hexOf(e.colour[0], e.colour[1], e.colour[2]));
    if (e.type == Type::Bevel) { j["shadeBlend"] = Json(std::string(blendPsdKey(e.shadeBlend))); j["shade"] = Json(hexOf(e.shade[0], e.shade[1], e.shade[2])); }
    if (e.type == Type::Stroke) j["side"] = Json(std::string(kSides[static_cast<size_t>(e.side)]));
    if (e.type == Type::Bevel) j["bevel"] = Json(std::string(kBevels[static_cast<size_t>(e.bevel)]));
    if (!e.contour.empty()) { Json c = Json::array(); for (const auto& [x, y] : e.contour) c.push(Json(Json::Array{Json(x), Json(y)})); j["contour"] = std::move(c); }
    if (e.type == Type::GradientOverlay || e.type == Type::Stroke || ((e.type == Type::OuterGlow || e.type == Type::InnerGlow) && e.useGradient)) j["gradient"] = gradientJson(e.gradient);
    return j;
}

Effect effectFrom(const Json& j, Effect e) {
    if (has(j, "on")) e.on = j.at("on").asBool(true);
    for (const Value& v : kValues) if (v.at) e.*v.at = numberIn(j, v.name, e.*v.at, v.min * v.scale, v.max * v.scale);
    for (const Switch& s : kSwitches) if (has(j, s.name)) e.*s.at = j.at(s.name).asBool();
    const auto colour = [&](const char* k, Colour& into) { if (std::array<uint8_t, 3> c{}; has(j, k) && fromHex(j.at(k).asString(), c)) into = {c[0], c[1], c[2], 255}; };
    const auto blend = [&](const char* k, Blend& into) { if (has(j, k)) if (const Blend m = blendFromPsdKey(j.at(k).asString()); m != Blend::PassThrough) into = m; };
    if (has(j, "pattern") && j.at("pattern").isString()) e.pattern = j.at("pattern").asString().substr(0, 200);
    e.patternX = numberIn(j, "patternX", e.patternX, -1e6, 1e6);
    e.patternY = numberIn(j, "patternY", e.patternY, -1e6, 1e6);
    colour("colour", e.colour);
    colour("shade", e.shade);
    blend("blend", e.blend);
    blend("shadeBlend", e.shadeBlend);
    if (has(j, "side"))
        if (const auto it = std::ranges::find(kSides, j.at("side").asString()); it != kSides.end()) e.side = static_cast<Effect::Side>(it - kSides.begin());
    if (has(j, "bevel"))
        if (const auto it = std::ranges::find(kBevels, j.at("bevel").asString()); it != kBevels.end()) e.bevel = static_cast<Effect::Bevel>(it - kBevels.begin());
    if (has(j, "contour") && j.at("contour").isArray()) {
        e.contour.clear();
        for (const Json& p : j.at("contour").asArray())
            if (p.isArray() && p.asArray().size() == 2 && e.contour.size() < 64) e.contour.emplace_back(static_cast<float>(std::clamp(p.asArray()[0].asNumber(), 0.0, 255.0)), static_cast<float>(std::clamp(p.asArray()[1].asNumber(), 0.0, 255.0)));
        std::ranges::sort(e.contour);
    }
    if (has(j, "gradient")) e.gradient = gradientFrom(j.at("gradient"), e.gradient);
    return e;
}

Json effectsJson(const Effects& e) {
    Json j = Json::object(), list = Json::array();
    for (const Effect& k : e.list) list.push(effectJson(k));
    j["on"] = Json(e.on);
    if (e.asGroup) j["asGroup"] = Json(true);
    j["list"] = std::move(list);
    return j;
}
Effects effectsFrom(const Json& j) {
    Effects out;
    if (has(j, "on")) out.on = j.at("on").asBool(true);
    if (has(j, "asGroup")) out.asGroup = j.at("asGroup").asBool();
    if (has(j, "list") && j.at("list").isArray())
        for (const Json& e : j.at("list").asArray())
            if (Type t{}; out.list.size() < 64 && has(e, "effect") && effectFromId(e.at("effect").asString(), t)) out.list.push_back(effectFrom(e, effectOf(t)));
    return out;
}

Json describeEffects() {
    Json out = Json::array();
    for (size_t i = 0; i < kNames.size(); ++i) {
        const auto t = static_cast<Type>(i);
        Json j = Json::object(), values = Json::array(), switches = Json::array();
        j["id"] = Json(std::string(kNames[i].first));
        j["label"] = Json(std::string(kNames[i].second));
        for (const Value& v : kValues)
            if (v.types & bit(t)) {
                Json k = Json::object();
                k["name"] = Json(v.name); k["label"] = Json(v.label); k["unit"] = Json(v.unit);
                k["min"] = Json(v.min); k["max"] = Json(v.max); k["scale"] = Json(v.scale);
                values.push(std::move(k));
            }
        for (const Switch& s : kSwitches)
            if (s.types & bit(t)) { Json k = Json::object(); k["name"] = Json(s.name); k["label"] = Json(s.label); switches.push(std::move(k)); }
        j["values"] = std::move(values);
        j["switches"] = std::move(switches);
        j["start"] = effectJson(effectOf(t));
        out.push(std::move(j));
    }
    return out;
}

} // namespace qd::photo

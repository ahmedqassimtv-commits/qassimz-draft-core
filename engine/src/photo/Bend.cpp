#include "qd/photo/Bend.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {

// The picture and its halves, as tightly as it is inked.
struct Halves {
    int channels = 4;
    struct Level { int w = 0, h = 0; std::vector<uint8_t> px; };
    std::vector<Level> levels;

    Halves(const Raster& from, const Rect& in, int count) : channels(from.channels()) {
        levels.push_back({in.w, in.h, from.read(in)});
        const auto ch = static_cast<size_t>(channels);
        for (int l = 1; l <= count && (levels.back().w > 1 || levels.back().h > 1); ++l) {
            const Level& big = levels.back();
            Level s{(big.w + 1) / 2, (big.h + 1) / 2, {}};
            s.px.resize(static_cast<size_t>(s.w) * static_cast<size_t>(s.h) * ch);
            JobSystem::instance().parallelFor(0, static_cast<size_t>(s.h), 64, [&](size_t a, size_t b) {
                for (size_t y = a; y < b; ++y)
                    for (size_t x = 0; x < static_cast<size_t>(s.w); ++x) {
                        const std::array<size_t, 2> xs{2 * x, std::min(2 * x + 1, static_cast<size_t>(big.w) - 1)}, ys{2 * y, std::min(2 * y + 1, static_cast<size_t>(big.h) - 1)};
                        std::array<int, 4> sum{};
                        for (const size_t qy : ys)
                            for (const size_t qx : xs) {
                                const uint8_t* q = big.px.data() + (qy * static_cast<size_t>(big.w) + qx) * ch;
                                if (ch == 1) { sum[0] += q[0]; continue; }
                                for (size_t c = 0; c < 3; ++c) sum[c] += q[c] * q[3];
                                sum[3] += q[3];
                            }
                        uint8_t* o = s.px.data() + (y * static_cast<size_t>(s.w) + x) * ch;
                        if (ch == 1) { o[0] = static_cast<uint8_t>((sum[0] + 2) / 4); continue; }
                        for (size_t c = 0; c < 3; ++c) o[c] = sum[3] ? static_cast<uint8_t>((sum[c] + sum[3] / 2) / sum[3]) : uint8_t{0};
                        o[3] = static_cast<uint8_t>((sum[3] + 2) / 4);
                    }
            });
            levels.push_back(std::move(s));
        }
    }
    // Premultiplied sums at a place of the full size, bicubic; past the edge the edge goes on.
    void at(size_t level, float u, float v, float sum[4]) const {
        const Level& l = levels[level];
        const float size = static_cast<float>(1 << level);
        const float sx = u / size - 0.5f, sy = v / size - 0.5f;
        const int ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
        const auto weights = [](float f, float w[4]) {  // Catmull-Rom
            w[0] = ((-0.5f * f + 1) * f - 0.5f) * f;
            w[1] = (1.5f * f - 2.5f) * f * f + 1;
            w[2] = ((-1.5f * f + 2) * f + 0.5f) * f;
            w[3] = (0.5f * f - 0.5f) * f * f;
        };
        float wx[4], wy[4];
        weights(sx - static_cast<float>(ix), wx);
        weights(sy - static_cast<float>(iy), wy);
        const auto ch = static_cast<size_t>(channels);
        sum[0] = sum[1] = sum[2] = sum[3] = 0;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) {
                const auto qx = static_cast<size_t>(std::clamp(ix + i - 1, 0, l.w - 1)), qy = static_cast<size_t>(std::clamp(iy + j - 1, 0, l.h - 1));
                const uint8_t* q = l.px.data() + (qy * static_cast<size_t>(l.w) + qx) * ch;
                const float w = wx[i] * wy[j];
                if (ch == 1) { sum[0] += w * q[0]; continue; }
                const float a = w * q[3];
                sum[0] += a * q[0]; sum[1] += a * q[1]; sum[2] += a * q[2]; sum[3] += a;
            }
    }
};

struct Face {
    std::array<Spot, 3> p;     // where it is now
    double ux = 0, uy = 0, u0 = 0, vx = 0, vy = 0, v0 = 0;  // where a place of it was: u = ux * x + uy * y + u0
    float du = 1, dv = 1;      // how much of the picture one pixel covers, each way
    float depth = 0;
    double top = 0, bottom = 0, left = 0, right = 0;
};

constexpr int kBand = 16;

}  // namespace

Raster throughNet(const Raster& from, int dx, int dy, const Net& net, const Rect& within) {
    Raster out(from.channels(), from.outside());
    const Rect in = from.inked();
    if (in.empty() || net.cols < 1 || net.rows < 1 || net.to.size() != static_cast<size_t>(net.cols + 1) * static_cast<size_t>(net.rows + 1)) return out;
    std::vector<Face> faces;
    faces.reserve(static_cast<size_t>(net.cols) * static_cast<size_t>(net.rows) * 2);
    double l = 1e9, t = 1e9, r = -1e9, b = -1e9;
    float widest = 1;
    for (int j = 0; j < net.rows; ++j)
        for (int i = 0; i < net.cols; ++i) {
            if (!net.there(i, j)) continue;
            const std::array<size_t, 4> k{net.corner(i, j), net.corner(i + 1, j), net.corner(i + 1, j + 1), net.corner(i, j + 1)};
            const std::array<Spot, 4> was{{{net.x + i * net.across, net.y + j * net.down}, {net.x + (i + 1) * net.across, net.y + j * net.down}, {net.x + (i + 1) * net.across, net.y + (j + 1) * net.down}, {net.x + i * net.across, net.y + (j + 1) * net.down}}};
            for (const std::array<size_t, 3>& f : {std::array<size_t, 3>{0, 1, 2}, std::array<size_t, 3>{0, 2, 3}}) {
                Face g;
                for (size_t n = 0; n < 3; ++n) g.p[n] = net.to[k[f[n]]];
                const double ax = g.p[1].x - g.p[0].x, ay = g.p[1].y - g.p[0].y, bx = g.p[2].x - g.p[0].x, by = g.p[2].y - g.p[0].y, det = ax * by - bx * ay;
                if (!(std::fabs(det) > 1e-9)) continue;
                const Spot &w0 = was[f[0]], &w1 = was[f[1]], &w2 = was[f[2]];
                g.ux = ((w1.x - w0.x) * by - (w2.x - w0.x) * ay) / det;
                g.uy = ((w2.x - w0.x) * ax - (w1.x - w0.x) * bx) / det;
                g.vx = ((w1.y - w0.y) * by - (w2.y - w0.y) * ay) / det;
                g.vy = ((w2.y - w0.y) * ax - (w1.y - w0.y) * bx) / det;
                g.u0 = w0.x - g.ux * g.p[0].x - g.uy * g.p[0].y - in.x - dx;
                g.v0 = w0.y - g.vx * g.p[0].x - g.vy * g.p[0].y - in.y - dy;
                g.du = static_cast<float>(std::sqrt(g.ux * g.ux + g.uy * g.uy));
                g.dv = static_cast<float>(std::sqrt(g.vx * g.vx + g.vy * g.vy));
                if (!net.depth.empty()) g.depth = (net.depth[k[f[0]]] + net.depth[k[f[1]]] + net.depth[k[f[2]]]) / 3;
                g.left = std::min({g.p[0].x, g.p[1].x, g.p[2].x}); g.right = std::max({g.p[0].x, g.p[1].x, g.p[2].x});
                g.top = std::min({g.p[0].y, g.p[1].y, g.p[2].y}); g.bottom = std::max({g.p[0].y, g.p[1].y, g.p[2].y});
                l = std::min(l, g.left); r = std::max(r, g.right); t = std::min(t, g.top); b = std::max(b, g.bottom);
                widest = std::max({widest, g.du, g.dv});
                faces.push_back(g);
            }
        }
    if (faces.empty()) return out;
    // What is deeper is drawn first, and what comes later in the net over what came before.
    std::ranges::stable_sort(faces, std::ranges::greater{}, &Face::depth);
    const auto whole = [](double v) { return static_cast<int>(std::floor(std::clamp(v, -1e6, 1e6))); };
    const Rect to = intersect({whole(l), whole(t), whole(r) + 1 - whole(l), whole(b) + 1 - whole(t)}, within);
    if (to.empty()) return out;
    int count = 0;
    while (count < 12 && widest > static_cast<float>(1 << count) * 1.4f) ++count;
    const Halves picture(from, in, count);
    const auto ch = static_cast<size_t>(from.channels());
    const float w = static_cast<float>(in.w), h = static_cast<float>(in.h), clear = from.outside();

    for (int y1 = to.y; y1 < to.bottom(); y1 += Raster::kTile) {
        const Rect part{to.x, y1, to.w, std::min(Raster::kTile, to.bottom() - y1)};
        const int bands = (part.h + kBand - 1) / kBand;
        std::vector<std::vector<uint32_t>> in16(static_cast<size_t>(bands));
        for (size_t f = 0; f < faces.size(); ++f) {
            const int a = std::max(0, floorDiv(whole(faces[f].top) - part.y, kBand)), z = std::min(bands - 1, floorDiv(whole(faces[f].bottom) - part.y, kBand));
            for (int n = a; n <= z; ++n) in16[static_cast<size_t>(n)].push_back(static_cast<uint32_t>(f));
        }
        std::vector<uint8_t> band(static_cast<size_t>(part.w) * static_cast<size_t>(part.h) * ch, from.outside());
        JobSystem::instance().parallelFor(0, static_cast<size_t>(bands), 1, [&](size_t begin, size_t end) {
            struct Hit { float u = 0, v = 0, cover = 0; uint32_t face = 0; };
            std::vector<Hit> hits(static_cast<size_t>(part.w));
            for (size_t n = begin; n < end; ++n) {
                if (in16[n].empty()) continue;
                const int first = static_cast<int>(n) * kBand, last = std::min(part.h, first + kBand);
                for (int y = first; y < last; ++y) {
                    std::ranges::fill(hits, Hit{});
                    const double py = part.y + y + 0.5;
                    for (const uint32_t f : in16[n]) {
                        const Face& g = faces[f];
                        if (py < g.top || py > g.bottom) continue;
                        // Where this row goes in and out of it.
                        double x0 = 1e18, x1 = -1e18;
                        for (size_t e = 0; e < 3; ++e) {
                            const Spot &p = g.p[e], &q = g.p[(e + 1) % 3];
                            if ((py < p.y && py < q.y) || (py > p.y && py > q.y)) continue;
                            if (p.y == q.y) { x0 = std::min({x0, p.x, q.x}); x1 = std::max({x1, p.x, q.x}); continue; }
                            const double x = p.x + (q.x - p.x) * (py - p.y) / (q.y - p.y);
                            x0 = std::min(x0, x); x1 = std::max(x1, x);
                        }
                        const int a = std::max(0, static_cast<int>(std::ceil(std::clamp(x0 - 1e-6 - 0.5 - part.x, -1.0, 1e7)))), z = std::min(part.w - 1, static_cast<int>(std::floor(std::clamp(x1 + 1e-6 - 0.5 - part.x, -2.0, 1e7))));
                        for (int x = a; x <= z; ++x) {
                            const double px = part.x + x + 0.5;
                            const auto u = static_cast<float>(g.ux * px + g.uy * py + g.u0), v = static_cast<float>(g.vx * px + g.vy * py + g.v0);
                            // The edge of the picture runs through a pixel: as much of it as lies inside.
                            const float side = std::min({u / g.du, (w - u) / g.du, v / g.dv, (h - v) / g.dv}) + 0.5f;
                            if (side <= 0) continue;
                            const float cover = std::min(1.0f, side);
                            Hit& o = hits[static_cast<size_t>(x)];
                            if (cover >= o.cover || cover >= 1) o = {u, v, cover, f};
                        }
                    }
                    uint8_t* o = band.data() + static_cast<size_t>(y) * static_cast<size_t>(part.w) * ch;
                    for (int x = 0; x < part.w; ++x, o += ch) {
                        const Hit& k = hits[static_cast<size_t>(x)];
                        if (k.cover <= 0) continue;
                        const Face& g = faces[k.face];
                        float sum[4], span = std::max(g.du, g.dv);
                        size_t level = 0;
                        while (span >= 2 && level + 1 < picture.levels.size()) { span /= 2; ++level; }
                        picture.at(level, k.u, k.v, sum);
                        if (const float more = std::clamp((span - 1.4f) / 0.6f, 0.0f, 1.0f); more > 0 && level + 1 < picture.levels.size()) {  // no seam where one size takes over from another
                            float next[4];
                            picture.at(level + 1, k.u, k.v, next);
                            for (int c = 0; c < 4; ++c) sum[c] += (next[c] - sum[c]) * more;
                        }
                        if (ch == 1) { o[0] = static_cast<uint8_t>(clear + (std::clamp(sum[0], 0.0f, 255.0f) - clear) * k.cover + 0.5f); continue; }
                        if (sum[3] < 0.5f) continue;
                        for (size_t c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::clamp(sum[c] / sum[3], 0.0f, 255.0f) + 0.5f);
                        o[3] = static_cast<uint8_t>(std::min(sum[3], 255.0f) * k.cover + 0.5f);
                    }
                }
            }
        });
        out.write(part, band.data());
    }
    out.prune();
    return out;
}

// ---------------------------------------------------------------- the box of a transform
namespace {
// Three numbers a side of what sends the square from 0 to 1 to four corners; false when it would fold.
struct Through {
    double a = 1, b = 0, c = 0, d = 0, e = 1, f = 0, g = 0, h = 0;
    Spot at(Spot p) const noexcept {
        const double w = std::max(1e-3, g * p.x + h * p.y + 1);
        return {(a * p.x + b * p.y + c) / w, (d * p.x + e * p.y + f) / w};
    }
};
bool rounds(const std::array<Spot, 4>& q) {  // every corner turns the same way
    int way = 0;
    for (size_t i = 0; i < 4; ++i) {
        const Spot &a = q[i], &b = q[(i + 1) % 4], &c = q[(i + 2) % 4];
        const double s = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (std::fabs(s) < 1e-9) return false;
        if (way == 0) way = s > 0 ? 1 : -1;
        else if ((s > 0) != (way > 0)) return false;
    }
    return true;
}
std::optional<Through> through(const std::array<Spot, 4>& q) {
    if (!rounds(q)) return std::nullopt;
    const double sx = q[0].x - q[1].x + q[2].x - q[3].x, sy = q[0].y - q[1].y + q[2].y - q[3].y;
    const double dx1 = q[1].x - q[2].x, dx2 = q[3].x - q[2].x, dy1 = q[1].y - q[2].y, dy2 = q[3].y - q[2].y, det = dx1 * dy2 - dx2 * dy1;
    if (std::fabs(det) < 1e-12) return std::nullopt;
    Through m;
    m.g = (sx * dy2 - dx2 * sy) / det;
    m.h = (dx1 * sy - sx * dy1) / det;
    m.a = q[1].x - q[0].x + m.g * q[1].x; m.b = q[3].x - q[0].x + m.h * q[3].x; m.c = q[0].x;
    m.d = q[1].y - q[0].y + m.g * q[1].y; m.e = q[3].y - q[0].y + m.h * q[3].y; m.f = q[0].y;
    return m;
}
Spot between(const std::array<Spot, 4>& q, Spot p) {  // a side to a side, when it folds
    const double a = (1 - p.x) * (1 - p.y), b = p.x * (1 - p.y), c = p.x * p.y, d = (1 - p.x) * p.y;
    return {a * q[0].x + b * q[1].x + c * q[2].x + d * q[3].x, a * q[0].y + b * q[1].y + c * q[2].y + d * q[3].y};
}
std::array<double, 4> bezier(double t) { const double s = 1 - t; return {s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t}; }
// Which part of the mesh a place is in, and how far along it.
std::pair<size_t, double> partOf(std::span<const double> splits, double v) {
    size_t n = 0;
    while (n < splits.size() && v >= splits[n]) ++n;
    const double a = n ? splits[n - 1] : 0, b = n < splits.size() ? splits[n] : 1;
    return {n, (v - a) / std::max(1e-6, b - a)};
}
Spot onMesh(const Bend& b, Spot p) {
    const auto [i, s] = partOf(b.across, p.x);
    const auto [j, t] = partOf(b.down, p.y);
    const auto u = bezier(s), v = bezier(t);
    const size_t wide = static_cast<size_t>(b.cols()) * 3 + 1;
    Spot o;
    for (size_t n = 0; n < 4; ++n)
        for (size_t m = 0; m < 4; ++m) {
            const Spot& q = b.mesh[(j * 3 + n) * wide + i * 3 + m];
            const double k = u[m] * v[n];
            o.x += q.x * k;
            o.y += q.y * k;
        }
    return o;
}
// The front half of a cylinder seen from a little above: `bend` how round its rims look, `down` how much more the lower one
// does, `across` how far its middle is to one side.
Spot onCylinder(const TextWarp& w, Spot p) {
    constexpr double turn = 0.46 * std::numbers::pi;
    const double a = (p.x * 2 - 1) * turn, edge = std::cos(turn), up = (std::cos(a) - edge) / (1 - edge);
    const double round = w.bend * 0.5 + w.down * 0.5 * p.y;
    return {0.5 + std::sin(a) / std::sin(turn) / 2 + w.across * 0.5 * up, p.y + round * up};
}
}  // namespace

std::optional<Affine> Bend::plain() const {
    if (warp.style != "none" || !mesh.empty() || w <= 0 || h <= 0) return std::nullopt;
    const auto& q = corners;
    if (std::fabs(q[0].x + q[2].x - q[1].x - q[3].x) > 1e-9 || std::fabs(q[0].y + q[2].y - q[1].y - q[3].y) > 1e-9) return std::nullopt;
    const Affine in{(q[1].x - q[0].x) * w, (q[1].y - q[0].y) * h, (q[3].x - q[0].x) * w, (q[3].y - q[0].y) * h, x + q[0].x * w, y + q[0].y * h};
    return at * in * Affine{1 / w, 0, 0, 1 / h, -x / w, -y / h};
}
Spot Bend::operator()(Spot p) const {
    Spot q{(p.x - x) / w, (p.y - y) / h};
    if (warp.style == "cylinder") q = onCylinder(warp, q);
    else if (warp.style != "none") { const Point k = bent(warp, {static_cast<float>(q.x * w), static_cast<float>(q.y * h)}, 0, 0, static_cast<float>(w), static_cast<float>(h)); q = {k.x / w, k.y / h}; }
    else if (!mesh.empty()) q = onMesh(*this, q);
    const auto m = through(corners);
    q = m ? m->at(q) : between(corners, q);
    q = {x + q.x * w, y + q.y * h};
    return {at.a * q.x + at.c * q.y + at.e, at.b * q.x + at.d * q.y + at.f};
}

Spot Bend::back(Spot p) const {
    if (const auto m = plain()) { const Affine k = m->inverse(); return {k.a * p.x + k.c * p.y + k.e, k.b * p.x + k.d * p.y + k.f}; }
    constexpr int kLook = 24;
    const auto far_ = [&](Spot q) { const Spot f = (*this)(q); return (f.x - p.x) * (f.x - p.x) + (f.y - p.y) * (f.y - p.y); };
    Spot best{x + w / 2, y + h / 2};
    double least = far_(best);
    for (int j = 0; j <= kLook; ++j)
        for (int i = 0; i <= kLook; ++i)
            if (const Spot q{x + w * i / kLook, y + h * j / kLook}; far_(q) < least) { least = far_(q); best = q; }
    const double e = std::max(w, h) * 1e-4;
    for (int n = 0; n < 20 && least > 1e-8; ++n) {  // and from the nearest of them on, by halves when a step is too long
        const Spot f = (*this)(best), fu = (*this)({best.x + e, best.y}), fv = (*this)({best.x, best.y + e});
        const double a = (fu.x - f.x) / e, c = (fv.x - f.x) / e, b = (fu.y - f.y) / e, d = (fv.y - f.y) / e, det = a * d - b * c, dx = p.x - f.x, dy = p.y - f.y;
        if (std::fabs(det) < 1e-12) break;
        double step = 1;
        Spot q = best;
        for (; step > 0.01; step /= 2) {
            q = {best.x + step * (d * dx - c * dy) / det, best.y + step * (a * dy - b * dx) / det};
            if (far_(q) < least) break;
        }
        if (step <= 0.01) break;
        best = q;
        least = far_(q);
    }
    return best;
}

std::vector<Spot> flatMesh(std::span<const double> across, std::span<const double> down) {
    const auto line = [](std::span<const double> splits) {
        std::vector<double> v{0};
        double a = 0;
        for (size_t i = 0; i <= splits.size(); ++i) {
            const double b = i < splits.size() ? splits[i] : 1;
            for (const double k : {1.0 / 3, 2.0 / 3}) v.push_back(a + (b - a) * k);
            v.push_back(b);
            a = b;
        }
        return v;
    };
    const auto xs = line(across), ys = line(down);
    std::vector<Spot> m;
    m.reserve(xs.size() * ys.size());
    for (const double q : ys) for (const double p : xs) m.push_back({p, q});
    return m;
}
namespace {
// One line of the mesh, split or joined: four points are seven, and the other way round.
void eachLine(Bend& b, bool upright, size_t part, bool join, double t) {
    const size_t cols = static_cast<size_t>(b.cols()) * 3 + 1, rows = static_cast<size_t>(b.rows()) * 3 + 1;  // as it was
    const size_t lines = upright ? rows : cols, along = upright ? cols : rows, now = join ? along - 3 : along + 3;
    std::vector<Spot> next((upright ? now : cols) * (upright ? rows : now));
    const auto mix = [](Spot p, Spot q, double k) { return Spot{p.x + (q.x - p.x) * k, p.y + (q.y - p.y) * k}; };
    for (size_t n = 0; n < lines; ++n) {
        const auto old = [&](size_t i) -> const Spot& { return b.mesh[upright ? n * cols + i : i * cols + n]; };
        std::vector<Spot> v;
        for (size_t i = 0; i < along; ++i) v.push_back(old(i));
        const auto first = v.begin() + static_cast<std::ptrdiff_t>(part * 3);
        if (!join) {
            const Spot p0 = first[0], p1 = first[1], p2 = first[2], p3 = first[3], a = mix(p0, p1, t), m = mix(p1, p2, t), c = mix(p2, p3, t), d = mix(a, m, t), e = mix(m, c, t);
            const std::array<Spot, 5> in{a, d, mix(d, e, t), e, c};
            v.insert(v.erase(first + 1, first + 3), in.begin(), in.end());
        } else {  // its ends go on the way they went, as far as the whole of it is long
            const Spot p0 = first[0], p1 = first[1], p5 = first[5], p6 = first[6];
            const std::array<Spot, 2> in{mix(p0, p1, 1 / std::max(1e-3, t)), mix(p6, p5, 1 / std::max(1e-3, 1 - t))};
            v.insert(v.erase(first + 1, first + 6), in.begin(), in.end());
        }
        for (size_t i = 0; i < now; ++i) next[upright ? n * now + i : i * cols + n] = v[i];
    }
    b.mesh = std::move(next);
}
}  // namespace
void splitMesh(Bend& b, bool upright, double at) {
    auto& splits = upright ? b.across : b.down;
    if (splits.size() + 1 >= static_cast<size_t>(kMeshParts) || !(at > 0.001) || !(at < 0.999)) return;
    if (b.mesh.empty()) b.mesh = flatMesh(b.across, b.down);
    const auto [part, t] = partOf(splits, at);
    if (t < 0.01 || t > 0.99) return;
    eachLine(b, upright, part, false, t);
    splits.insert(splits.begin() + static_cast<std::ptrdiff_t>(part), at);
}
void joinMesh(Bend& b, bool upright, size_t which) {
    auto& splits = upright ? b.across : b.down;
    if (which >= splits.size() || b.mesh.empty()) return;
    const double a = which ? splits[which - 1] : 0, z = which + 1 < splits.size() ? splits[which + 1] : 1;
    eachLine(b, upright, which, true, (splits[which] - a) / std::max(1e-6, z - a));
    splits.erase(splits.begin() + static_cast<std::ptrdiff_t>(which));
}

Net netOf(const Rect& picture, const Way& way) {
    Net n;
    const auto parts = [](int size) { return std::clamp(size / 8, 8, 256); };
    n.cols = parts(picture.w);
    n.rows = parts(picture.h);
    n.across = static_cast<double>(picture.w) / n.cols;
    n.down = static_cast<double>(picture.h) / n.rows;
    n.cols += 2;  // one cell past the picture each way: its edge is drawn as finely as the rest
    n.rows += 2;
    n.x = picture.x - n.across;
    n.y = picture.y - n.down;
    n.to.resize(static_cast<size_t>(n.cols + 1) * static_cast<size_t>(n.rows + 1));
    for (int j = 0; j <= n.rows; ++j)
        for (int i = 0; i <= n.cols; ++i) {
            const Spot p = way({n.x + i * n.across, n.y + j * n.down});
            const auto kept = [](double v) { return std::isfinite(v) ? std::round(std::clamp(v, -1e6, 1e6) * 1024) / 1024 : 0.0; };  // the last bits of a sine are not the same everywhere
            n.to[n.corner(i, j)] = {kept(p.x), kept(p.y)};
        }
    return n;
}

// ---------------------------------------------------------------- as text
namespace {
double kept(const Json& j, double without, double lo, double hi) { const double v = j.asNumber(without); return std::isfinite(v) ? std::clamp(v, lo, hi) : without; }
std::vector<double> splitsFrom(const Json& j) {
    std::vector<double> v;
    for (const Json& k : j.asArray()) if (const double s = k.asNumber(); s > 0.001 && s < 0.999 && (v.empty() || s > v.back() + 1e-4) && v.size() + 1 < static_cast<size_t>(kMeshParts)) v.push_back(s);
    return v;
}
Json splitsTo(const std::vector<double>& v) { Json j = Json::array(); for (const double s : v) j.push(Json(s)); return j; }
}  // namespace
Json bendToJson(const Bend& b) {
    Json j = Json::object(), box = Json::array(), at = Json::array();
    for (const double v : {b.x, b.y, b.w, b.h}) box.push(Json(v));
    j["box"] = std::move(box);
    for (const double v : {b.at.a, b.at.b, b.at.c, b.at.d, b.at.e, b.at.f}) at.push(Json(v));
    j["at"] = std::move(at);
    if (b.corners != Bend{}.corners) { Json c = Json::array(); for (const Spot& p : b.corners) { c.push(Json(p.x)); c.push(Json(p.y)); } j["corners"] = std::move(c); }
    if (b.warp.style != "none") { Json w = Json::object(); w["style"] = Json(b.warp.style); w["bend"] = Json(b.warp.bend); w["across"] = Json(b.warp.across); w["down"] = Json(b.warp.down); if (b.warp.upright) w["upright"] = Json(true); j["warp"] = std::move(w); }
    if (!b.mesh.empty()) {
        Json m = Json::array();
        for (const Spot& p : b.mesh) { m.push(Json(std::round(p.x * 1e6) / 1e6)); m.push(Json(std::round(p.y * 1e6) / 1e6)); }
        j["across"] = splitsTo(b.across);
        j["down"] = splitsTo(b.down);
        j["mesh"] = std::move(m);
    }
    return j;
}
Bend bendFromJson(const Json& j) {
    Bend b;
    if (const auto& q = j.at("box").asArray(); q.size() == 4) { b.x = kept(q[0], 0, -1e6, 1e6); b.y = kept(q[1], 0, -1e6, 1e6); b.w = kept(q[2], 0, 0, 1e6); b.h = kept(q[3], 0, 0, 1e6); }
    if (const auto& q = j.at("at").asArray(); q.size() == 6) b.at = {kept(q[0], 1, -1e6, 1e6), kept(q[1], 0, -1e6, 1e6), kept(q[2], 0, -1e6, 1e6), kept(q[3], 1, -1e6, 1e6), kept(q[4], 0, -1e9, 1e9), kept(q[5], 0, -1e9, 1e9)};
    if (const auto& q = j.at("corners").asArray(); q.size() == 8) for (size_t i = 0; i < 4; ++i) b.corners[i] = {kept(q[i * 2], b.corners[i].x, -1000, 1000), kept(q[i * 2 + 1], b.corners[i].y, -1000, 1000)};
    if (const Json& w = j.at("warp"); w.isObject()) {
        const std::string s = w.at("style").asString();
        b.warp.style = s == "cylinder" || std::ranges::find(kWarps, std::string_view(s)) != kWarps.end() ? s : "none";
        b.warp.bend = static_cast<float>(kept(w.at("bend"), 0.5, -1, 1));
        b.warp.across = static_cast<float>(kept(w.at("across"), 0, -1, 1));
        b.warp.down = static_cast<float>(kept(w.at("down"), 0, -1, 1));
        b.warp.upright = w.at("upright").asBool();
    }
    b.across = splitsFrom(j.at("across"));
    b.down = splitsFrom(j.at("down"));
    if (const auto& q = j.at("mesh").asArray(); q.size() == static_cast<size_t>(b.cols() * 3 + 1) * static_cast<size_t>(b.rows() * 3 + 1) * 2) {
        for (size_t i = 0; i + 1 < q.size(); i += 2) b.mesh.push_back({kept(q[i], 0, -1000, 1000), kept(q[i + 1], 0, -1000, 1000)});
    } else b.across.clear(), b.down.clear();
    return b;
}

Net finer(const Net& net, int times) {
    if (times < 2) return net;
    Net f;
    f.x = net.x; f.y = net.y;
    f.across = net.across / times; f.down = net.down / times;
    f.cols = net.cols * times; f.rows = net.rows * times;
    f.to.resize(static_cast<size_t>(f.cols + 1) * static_cast<size_t>(f.rows + 1));
    f.cells.assign(static_cast<size_t>(f.cols) * static_cast<size_t>(f.rows), 0);
    if (!net.depth.empty()) f.depth.resize(f.to.size());
    const auto held = [&](int i, int j) { return i >= 0 && j >= 0 && i <= net.cols && j <= net.rows && (net.there(i - 1, j - 1) || net.there(i, j - 1) || net.there(i - 1, j) || net.there(i, j)); };
    const auto on = [](Spot a, Spot b) { return Spot{2 * a.x - b.x, 2 * a.y - b.y}; };  // straight on from b through a
    const auto curve = [](double t) { return std::array<double, 4>{((-0.5 * t + 1) * t - 0.5) * t, (1.5 * t - 2.5) * t * t + 1, ((-1.5 * t + 2) * t + 0.5) * t, (0.5 * t - 0.5) * t * t}; };
    for (int j = 0; j < net.rows; ++j)
        for (int i = 0; i < net.cols; ++i) {
            if (!net.there(i, j)) continue;
            std::array<std::array<Spot, 4>, 4> p{};
            const auto at = [&](int m, int n) { return net.to[net.corner(i + m - 1, j + n - 1)]; };
            for (int n = 1; n <= 2; ++n) {
                auto& row = p[static_cast<size_t>(n)];
                row[1] = at(1, n); row[2] = at(2, n);
                row[0] = held(i - 1, j + n - 1) ? at(0, n) : on(row[1], row[2]);
                row[3] = held(i + 2, j + n - 1) ? at(3, n) : on(row[2], row[1]);
            }
            for (int m = 0; m < 4; ++m) {
                const auto k = static_cast<size_t>(m);
                p[0][k] = held(i + m - 1, j - 1) ? at(m, 0) : on(p[1][k], p[2][k]);
                p[3][k] = held(i + m - 1, j + 2) ? at(m, 3) : on(p[2][k], p[1][k]);
            }
            for (int n = 0; n <= times; ++n)
                for (int m = 0; m <= times; ++m) {
                    const double s = static_cast<double>(m) / times, t = static_cast<double>(n) / times;
                    const auto u = curve(s), v = curve(t);
                    Spot q;
                    for (size_t a = 0; a < 4; ++a) for (size_t b = 0; b < 4; ++b) { q.x += p[a][b].x * u[b] * v[a]; q.y += p[a][b].y * u[b] * v[a]; }
                    const size_t c = f.corner(i * times + m, j * times + n);
                    f.to[c] = q;
                    if (!net.depth.empty()) f.depth[c] = static_cast<float>((1 - s) * (1 - t) * net.depth[net.corner(i, j)] + s * (1 - t) * net.depth[net.corner(i + 1, j)] + s * t * net.depth[net.corner(i + 1, j + 1)] + (1 - s) * t * net.depth[net.corner(i, j + 1)]);
                    if (n < times && m < times) f.cells[static_cast<size_t>(j * times + n) * static_cast<size_t>(f.cols) + static_cast<size_t>(i * times + m)] = 1;
                }
        }
    return f;
}

}  // namespace qd::photo

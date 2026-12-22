#include "qd/photo/Geometry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {

Affine Affine::inverse() const noexcept {
    const double k = det();
    if (std::fabs(k) < 1e-12) return {};
    return {d / k, -b / k, -c / k, a / k, (c * f - d * e) / k, (b * e - a * f) / k};
}

Affine operator*(const Affine& p, const Affine& q) noexcept {
    return {p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b, p.a * q.c + p.c * q.d, p.b * q.c + p.d * q.d,
            p.a * q.e + p.c * q.f + p.e, p.b * q.e + p.d * q.f + p.f};
}

namespace {
void arc(Contour& c, float cx, float cy, float rx, float ry, float from, float to) {
    const int steps = std::clamp(static_cast<int>(std::sqrt(std::max(rx, ry)) * 4), 6, 180);
    for (int i = 0; i <= steps; ++i) {
        const float t = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
        c.push_back({cx + rx * std::cos(t), cy + ry * std::sin(t)});
    }
}
constexpr float kPi = std::numbers::pi_v<float>;
} // namespace

Contour rectangle(float x, float y, float w, float h, float radius) {
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    const float r = std::min({radius, w / 2, h / 2});
    if (r <= 0) return {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
    Contour c;
    arc(c, x + w - r, y + r, r, r, -kPi / 2, 0);
    arc(c, x + w - r, y + h - r, r, r, 0, kPi / 2);
    arc(c, x + r, y + h - r, r, r, kPi / 2, kPi);
    arc(c, x + r, y + r, r, r, kPi, kPi * 1.5f);
    return c;
}

Contour ellipse(float x, float y, float w, float h) {
    Contour c;
    arc(c, x + w / 2, y + h / 2, std::fabs(w) / 2, std::fabs(h) / 2, 0, 2 * kPi);
    c.pop_back();
    return c;
}

std::vector<Contour> outline(const Contour& c, float width, bool closed) {
    std::vector<Contour> out;
    const float r = width / 2;
    if (r <= 0 || c.size() < 2) return out;
    // Every contour here runs the same way round, so where they overlap they add up instead of cancelling.
    const size_t n = c.size(), segments = closed ? n : n - 1;
    for (size_t i = 0; i < segments; ++i) {
        const Point p = c[i], q = c[(i + 1) % n];
        const float dx = q.x - p.x, dy = q.y - p.y, len = std::hypot(dx, dy);
        if (len <= 0) continue;
        const float nx = -dy / len * r, ny = dx / len * r;
        out.push_back({{p.x - nx, p.y - ny}, {q.x - nx, q.y - ny}, {q.x + nx, q.y + ny}, {p.x + nx, p.y + ny}});
    }
    const bool corners = closed && n == 4;  // a plain rectangle keeps square corners
    for (const Point& p : c)
        out.push_back(corners ? rectangle(p.x - r, p.y - r, width, width) : ellipse(p.x - r, p.y - r, width, width));
    return out;
}

Raster cover(std::span<const Contour> contours, const Rect& within, Rule rule, bool antialias) {
    struct Edge { float x0, y0, x1, y1; int way; };
    std::vector<Edge> edges;
    float top = 1e9f, bottom = -1e9f, left = 1e9f, right = -1e9f;
    for (const Contour& c : contours)
        for (size_t i = 0; i < c.size() && c.size() > 2; ++i) {
            Point p = c[i], q = c[(i + 1) % c.size()];
            left = std::min(left, p.x);
            right = std::max(right, p.x);
            if (p.y == q.y) continue;
            const int way = p.y < q.y ? 1 : -1;
            if (way < 0) std::swap(p, q);
            edges.push_back({p.x, p.y, q.x, q.y, way});
            top = std::min(top, p.y);
            bottom = std::max(bottom, q.y);
        }
    Raster out(1);
    if (edges.empty()) return out;
    const auto whole = [](float v) { return static_cast<int>(std::clamp(v, -1e6f, 1e6f)); };
    const int l = whole(std::floor(left)), t = whole(std::floor(top));
    const Rect box = intersect(within, {l, t, whole(std::ceil(right)) - l + 1, whole(std::ceil(bottom)) - t + 1});
    if (box.empty()) return out;
    std::ranges::sort(edges, {}, &Edge::y0);

    const int lines = antialias ? 8 : 1;  // down the pixel; across it the coverage is exact
    std::vector<uint8_t> band(static_cast<size_t>(box.w) * std::min(box.h, Raster::kTile));
    std::vector<size_t> open;
    size_t next = 0;
    std::vector<std::pair<float, int>> hits;
    std::vector<float> row;
    for (int y0 = box.y; y0 < box.bottom();) {
        const int rows = std::min(box.bottom() - y0, Raster::kTile);
        for (int y = y0; y < y0 + rows; ++y) {
            row.assign(static_cast<size_t>(box.w) + 1, 0.0f);
            while (next < edges.size() && edges[next].y0 < static_cast<float>(y + 1)) open.push_back(next++);
            std::erase_if(open, [&](size_t e) { return edges[e].y1 <= static_cast<float>(y); });
            for (int s = 0; s < lines; ++s) {
                const float at = static_cast<float>(y) + (static_cast<float>(s) + 0.5f) / static_cast<float>(lines);
                hits.clear();
                for (const size_t e : open) {
                    const Edge& g = edges[e];
                    if (at >= g.y0 && at < g.y1) hits.emplace_back(g.x0 + (g.x1 - g.x0) * (at - g.y0) / (g.y1 - g.y0) - static_cast<float>(box.x), g.way);
                }
                std::ranges::sort(hits);
                int wind = 0;
                for (size_t i = 0; i + 1 < hits.size(); ++i) {
                    wind += hits[i].second;
                    if (!(rule == Rule::NonZero ? wind != 0 : (i & 1) == 0)) continue;
                    float a = std::clamp(hits[i].first, 0.0f, static_cast<float>(box.w)), b = std::clamp(hits[i + 1].first, 0.0f, static_cast<float>(box.w));
                    if (!antialias) { a = std::ceil(a - 0.5f); b = std::ceil(b - 0.5f); }
                    if (b <= a) continue;
                    const int ia = static_cast<int>(a), ib = static_cast<int>(b);
                    if (ia == ib) { row[static_cast<size_t>(ia)] += b - a; continue; }
                    row[static_cast<size_t>(ia)] += static_cast<float>(ia + 1) - a;
                    for (int x = ia + 1; x < ib; ++x) row[static_cast<size_t>(x)] += 1;
                    row[static_cast<size_t>(ib)] += b - static_cast<float>(ib);
                }
            }
            uint8_t* o = band.data() + static_cast<size_t>(y - y0) * box.w;
            for (int x = 0; x < box.w; ++x) o[x] = static_cast<uint8_t>(std::min(1.0f, row[static_cast<size_t>(x)] / static_cast<float>(lines)) * 255 + 0.5f);
        }
        out.write({box.x, y0, box.w, rows}, band.data());
        y0 += rows;
    }
    out.prune();
    return out;
}

Raster transformed(const Raster& from, const Affine& m) {
    const Rect in = from.inked();
    Raster out(from.channels(), from.outside());
    if (in.empty()) return out;
    const Affine back = m.inverse();
    const double shrink = std::min(std::hypot(m.a, m.b), std::hypot(m.c, m.d));
    const int level = shrink >= 0.5 || shrink <= 0 ? 0 : std::min(Raster::kLevels, static_cast<int>(std::floor(std::log2(1 / shrink))));
    const float size = static_cast<float>(1 << level);
    const int ch = from.channels();

    // The source at that size. Halving repeats the last row and column of an odd size, and reading past the edge
    // repeats it too, so a photo's edges stay solid; how much of an edge pixel is covered comes from the outline.
    std::vector<uint8_t> bytes = from.read(in);
    int sw = in.w, sh = in.h;
    for (int l = 0; l < level; ++l) {
        const int nw = (sw + 1) / 2, nh = (sh + 1) / 2;
        std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * ch);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                const int xs[2] = {2 * x, std::min(2 * x + 1, sw - 1)}, ys[2] = {2 * y, std::min(2 * y + 1, sh - 1)};
                int sum[4] = {};
                for (const int qy : ys)
                    for (const int qx : xs) {
                        const uint8_t* q = bytes.data() + (static_cast<size_t>(qy) * sw + qx) * ch;
                        if (ch == 1) { sum[0] += q[0]; continue; }
                        for (int c = 0; c < 3; ++c) sum[c] += q[c] * q[3];
                        sum[3] += q[3];
                    }
                uint8_t* o = next.data() + (static_cast<size_t>(y) * nw + x) * ch;
                if (ch == 1) { o[0] = static_cast<uint8_t>((sum[0] + 2) / 4); continue; }
                for (int c = 0; c < 3; ++c) o[c] = sum[3] ? static_cast<uint8_t>((sum[c] + sum[3] / 2) / sum[3]) : uint8_t{0};
                o[3] = static_cast<uint8_t>((sum[3] + 2) / 4);
            }
        bytes = std::move(next);
        sw = nw;
        sh = nh;
    }
    const Contour corners{{float(in.x), float(in.y)}, {float(in.right()), float(in.y)}, {float(in.right()), float(in.bottom())}, {float(in.x), float(in.bottom())}};
    Contour placed;
    for (const Point p : corners) placed.push_back(m.at(p));

    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (const Point& q : placed) {
        l = std::min(l, q.x); r = std::max(r, q.x); t = std::min(t, q.y); b = std::max(b, q.y);
    }
    constexpr float kFar = 300000;
    const int x0 = static_cast<int>(std::floor(std::clamp(l, -kFar, kFar))) - 1, y0 = static_cast<int>(std::floor(std::clamp(t, -kFar, kFar))) - 1;
    const Rect to{x0, y0, static_cast<int>(std::ceil(std::clamp(r, -kFar, kFar))) + 1 - x0, static_cast<int>(std::ceil(std::clamp(b, -kFar, kFar))) + 1 - y0};
    const Raster edge = cover({&placed, 1}, to);

    const auto weights = [](float f, float w[4]) {  // Catmull-Rom
        w[0] = ((-0.5f * f + 1) * f - 0.5f) * f;
        w[1] = (1.5f * f - 2.5f) * f * f + 1;
        w[2] = ((-1.5f * f + 2) * f + 0.5f) * f;
        w[3] = (0.5f * f - 0.5f) * f * f;
    };
    std::vector<uint8_t> band;
    for (int y1 = to.y; y1 < to.bottom(); y1 += Raster::kTile) {
        const Rect part{to.x, y1, to.w, std::min(Raster::kTile, to.bottom() - y1)};
        band.assign(static_cast<size_t>(part.w) * part.h * ch, from.outside());
        JobSystem::instance().parallelFor(0, static_cast<size_t>(part.h), 8, [&](size_t begin, size_t end) {
            std::vector<uint8_t> covered(static_cast<size_t>(part.w));
            for (size_t row = begin; row < end; ++row) {
                if (!edge.readRow(part.x, part.y + static_cast<int>(row), part.w, covered.data())) continue;
                uint8_t* o = band.data() + row * static_cast<size_t>(part.w) * ch;
                for (int x = 0; x < part.w; ++x, o += ch) {
                    const float in01 = covered[static_cast<size_t>(x)] / 255.0f;
                    if (in01 <= 0) continue;
                    const double px = part.x + x + 0.5, py = part.y + static_cast<int>(row) + 0.5;
                    const float sx = static_cast<float>((back.a * px + back.c * py + back.e - in.x) / size - 0.5);
                    const float sy = static_cast<float>((back.b * px + back.d * py + back.f - in.y) / size - 0.5);
                    const int ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
                    float wx[4], wy[4], sum[4] = {};
                    weights(sx - static_cast<float>(ix), wx);
                    weights(sy - static_cast<float>(iy), wy);
                    for (int j = 0; j < 4; ++j)
                        for (int i = 0; i < 4; ++i) {
                            const int qx = std::clamp(ix + i - 1, 0, sw - 1), qy = std::clamp(iy + j - 1, 0, sh - 1);
                            const uint8_t* q = bytes.data() + (static_cast<size_t>(qy) * sw + qx) * ch;
                            const float w = wx[i] * wy[j];
                            if (ch == 1) { sum[0] += w * q[0]; continue; }
                            const float a = w * q[3];
                            sum[0] += a * q[0]; sum[1] += a * q[1]; sum[2] += a * q[2]; sum[3] += a;
                        }
                    if (ch == 1) { o[0] = static_cast<uint8_t>(from.outside() + (std::clamp(sum[0], 0.0f, 255.0f) - from.outside()) * in01 + 0.5f); continue; }
                    if (sum[3] < 0.5f) continue;
                    for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::clamp(sum[c] / sum[3], 0.0f, 255.0f) + 0.5f);
                    o[3] = static_cast<uint8_t>(std::min(sum[3], 255.0f) * in01 + 0.5f);
                }
            }
        });
        out.write(part, band.data());
    }
    out.prune();
    return out;
}

} // namespace qd::photo

// Pins that hold and pull a picture, and planes that stand at another angle. The net over the picture gives way as little as
// it can: every corner keeps the shape of what is round it, turned (and, when that is asked for, grown), and all of them
// together are the answer of one set of equations, made again a few dozen times with the turns the last one found.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "qd/photo/Bend.h"

namespace qd::photo {
namespace {

// Some corners taken together have to come to a place.
struct Hold {
    std::array<size_t, 4> corner{};
    std::array<double, 4> part{};
    Spot to;
    double weight = 1000;
};

// The corners of the net that are there, one after another along its shorter side: neighbours have near numbers.
struct Solver {
    const Net& net;
    std::vector<int> number;  // of a corner; -1: it is not there
    std::vector<size_t> corner;
    struct Edge { int to; double w; };
    std::vector<std::vector<Edge>> edges;
    size_t wide = 0;          // how far apart the numbers of neighbours are
    std::vector<double> low;  // the equations, taken apart: a band of them

    explicit Solver(const Net& n) : net(n), number(n.to.size(), -1) {
        const auto held = [&](int i, int j) { return n.there(i - 1, j - 1) || n.there(i, j - 1) || n.there(i - 1, j) || n.there(i, j); };
        const bool along = n.cols <= n.rows;
        const auto add = [&](int i, int j) { if (held(i, j)) { number[n.corner(i, j)] = static_cast<int>(corner.size()); corner.push_back(n.corner(i, j)); } };
        if (along) for (int j = 0; j <= n.rows; ++j) for (int i = 0; i <= n.cols; ++i) add(i, j);
        else for (int i = 0; i <= n.cols; ++i) for (int j = 0; j <= n.rows; ++j) add(i, j);
        edges.resize(corner.size());
        const auto tie = [&](size_t a, size_t b, double w) {
            const auto one = [&](int p, int q) {
                auto& list = edges[static_cast<size_t>(p)];
                const auto it = std::ranges::find(list, q, &Edge::to);
                if (it == list.end()) list.push_back({q, w}); else it->w += w;
            };
            one(number[a], number[b]);
            one(number[b], number[a]);
            wide = std::max(wide, static_cast<size_t>(std::abs(number[a] - number[b])));
        };
        for (int j = 0; j < n.rows; ++j)
            for (int i = 0; i < n.cols; ++i) {
                if (!n.there(i, j)) continue;
                const size_t a = n.corner(i, j), b = n.corner(i + 1, j), c = n.corner(i + 1, j + 1), d = n.corner(i, j + 1);
                for (const auto& [p, q] : {std::pair{a, b}, std::pair{b, c}, std::pair{d, c}, std::pair{a, d}}) tie(p, q, 0.5);
                tie(a, c, 0.25);
                tie(b, d, 0.25);
            }
    }
    Spot rest(size_t v) const {
        const size_t c = corner[v], across = static_cast<size_t>(net.cols + 1);
        return {net.x + static_cast<double>(c % across) * net.across, net.y + static_cast<double>(c / across) * net.down};
    }
    double& at(size_t row, size_t col) { return low[row * (wide + 1) + (col + wide - row)]; }  // col <= row
    static constexpr double kStay = 1e-6;  // what nothing pulls stays

    bool ready(std::span<const Hold> holds) {
        const size_t n = corner.size();
        low.assign(n * (wide + 1), 0);
        for (size_t v = 0; v < n; ++v) {
            double sum = kStay;
            for (const Edge& e : edges[v]) { sum += e.w; if (e.to < static_cast<int>(v)) at(v, static_cast<size_t>(e.to)) -= e.w; }
            at(v, v) += sum;
        }
        for (const Hold& h : holds)
            for (size_t a = 0; a < 4; ++a)
                for (size_t b = 0; b < 4; ++b) {
                    const auto p = static_cast<size_t>(number[h.corner[a]]), q = static_cast<size_t>(number[h.corner[b]]);
                    if (q <= p) at(p, q) += h.weight * h.part[a] * h.part[b];
                }
        for (size_t r = 0; r < n; ++r) {  // Cholesky, inside the band
            const size_t from = r > wide ? r - wide : 0;
            for (size_t c = from; c <= r; ++c) {
                double s = at(r, c);
                for (size_t k = std::max(from, c > wide ? c - wide : 0); k < c; ++k) s -= at(r, k) * at(c, k);
                if (c < r) at(r, c) = s / at(c, c);
                else if (s > 0) at(r, r) = std::sqrt(s);
                else return false;
            }
        }
        return true;
    }
    void solve(std::vector<Spot>& v) {
        const size_t n = corner.size();
        for (size_t r = 0; r < n; ++r) {
            for (size_t k = r > wide ? r - wide : 0; k < r; ++k) { v[r].x -= at(r, k) * v[k].x; v[r].y -= at(r, k) * v[k].y; }
            v[r].x /= at(r, r); v[r].y /= at(r, r);
        }
        for (size_t r = n; r-- > 0;) {
            v[r].x /= at(r, r); v[r].y /= at(r, r);
            for (size_t k = r > wide ? r - wide : 0; k < r; ++k) { v[k].x -= at(r, k) * v[r].x; v[k].y -= at(r, k) * v[r].y; }
        }
    }
};

// `grows`: 0 every part keeps its size, 1 it takes the size it is pulled to.
bool settle(Net& net, std::span<const Hold> holds, double grows) {
    Solver s(net);
    if (s.corner.empty() || !s.ready(holds)) return false;
    const size_t n = s.corner.size();
    std::vector<Spot> now(n), next(n);
    std::vector<std::array<double, 2>> turn(n, {1, 0});
    // Begun where the pins alone would send every corner, the nearer the more: a large turn is there at once, and what is
    // left is to share out the strain.
    std::vector<Spot> was;
    for (const Hold& h : holds) {
        Spot q;
        for (size_t a = 0; a < 4; ++a) { const Spot r = s.rest(static_cast<size_t>(s.number[h.corner[a]])); q.x += h.part[a] * r.x; q.y += h.part[a] * r.y; }
        was.push_back(q);
    }
    for (size_t v = 0; v < n; ++v) {
        const Spot r = s.rest(v);
        double all = 0, a = 0, b = 0, size = 0;
        Spot p, q;
        std::vector<double> w(holds.size());
        for (size_t k = 0; k < holds.size(); ++k) {
            const double x = was[k].x - r.x, y = was[k].y - r.y;
            w[k] = 1 / (x * x + y * y + 1e-3 * net.across * net.across);
            all += w[k];
            p.x += w[k] * was[k].x; p.y += w[k] * was[k].y;
            q.x += w[k] * holds[k].to.x; q.y += w[k] * holds[k].to.y;
        }
        p = {p.x / all, p.y / all}; q = {q.x / all, q.y / all};
        for (size_t k = 0; k < holds.size(); ++k) {
            const double ex = was[k].x - p.x, ey = was[k].y - p.y, fx = holds[k].to.x - q.x, fy = holds[k].to.y - q.y;
            a += w[k] * (ex * fx + ey * fy);
            b += w[k] * (ex * fy - ey * fx);
            size += w[k] * (ex * ex + ey * ey);
        }
        const double len = std::sqrt(a * a + b * b);
        if (size > 1e-9 * all && len > 1e-6 * size) { const double k = 1 + grows * (std::clamp(len / size, 0.05, 20.0) - 1); turn[v] = {a / len * k, b / len * k}; }
        now[v] = {q.x + turn[v][0] * (r.x - p.x) - turn[v][1] * (r.y - p.y), q.y + turn[v][1] * (r.x - p.x) + turn[v][0] * (r.y - p.y)};
    }
    constexpr int kSteps = 60;
    for (int step = 0; step < kSteps; ++step) {
        if (step > 0)
            for (size_t v = 0; v < n; ++v) {
                const Spot r = s.rest(v);
                double a = 0, b = 0, size = 0;
                for (const Solver::Edge& e : s.edges[v]) {
                    const Spot q = s.rest(static_cast<size_t>(e.to));
                    const double ex = q.x - r.x, ey = q.y - r.y, fx = now[static_cast<size_t>(e.to)].x - now[v].x, fy = now[static_cast<size_t>(e.to)].y - now[v].y;
                    a += e.w * (ex * fx + ey * fy);
                    b += e.w * (ex * fy - ey * fx);
                    size += e.w * (ex * ex + ey * ey);
                }
                const double len = std::sqrt(a * a + b * b);
                if (!(len > 1e-9 * size)) continue;  // folded flat: as it was the last time
                const double k = 1 + grows * (std::clamp(len / size, 0.05, 20.0) - 1);
                turn[v] = {a / len * k, b / len * k};
            }
        for (size_t v = 0; v < n; ++v) {
            const Spot r = s.rest(v);
            Spot sum{Solver::kStay * r.x, Solver::kStay * r.y};
            for (const Solver::Edge& e : s.edges[v]) {
                const auto o = static_cast<size_t>(e.to);
                const Spot q = s.rest(o);
                const double ex = r.x - q.x, ey = r.y - q.y, c = (turn[v][0] + turn[o][0]) / 2, t = (turn[v][1] + turn[o][1]) / 2;
                sum.x += e.w * (c * ex - t * ey);
                sum.y += e.w * (t * ex + c * ey);
            }
            next[v] = sum;
        }
        for (const Hold& h : holds)
            for (size_t a = 0; a < 4; ++a) {
                Spot& p = next[static_cast<size_t>(s.number[h.corner[a]])];
                p.x += h.weight * h.part[a] * h.to.x;
                p.y += h.weight * h.part[a] * h.to.y;
            }
        s.solve(next);
        double most = 0;
        for (size_t v = 0; v < n; ++v) most = std::max({most, std::fabs(next[v].x - now[v].x), std::fabs(next[v].y - now[v].y)});
        std::swap(now, next);
        if (step > 0 && most < 0.01) break;
    }
    for (size_t v = 0; v < n; ++v) net.to[s.corner[v]] = {std::round(now[v].x * 1024) / 1024, std::round(now[v].y * 1024) / 1024};
    return true;
}

double kept(const Json& j, double without, double lo, double hi) { const double v = j.asNumber(without); return std::isfinite(v) ? std::clamp(v, lo, hi) : without; }

// Which cell a place of the picture as it was is in, and how much each of its corners counts there; false: no cell is.
bool holdAt(const Net& net, double x, double y, Hold& h) {
    const double u = (x - net.x) / net.across, v = (y - net.y) / net.down;
    const int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
    if (!net.there(i, j)) return false;
    const double p = u - i, q = v - j;
    h.corner = {net.corner(i, j), net.corner(i + 1, j), net.corner(i, j + 1), net.corner(i + 1, j + 1)};
    h.part = {(1 - p) * (1 - q), p * (1 - q), (1 - p) * q, p * q};
    return true;
}
}  // namespace

Json puppetToJson(const Puppet& p) {
    Json j = Json::object(), pins = Json::array();
    j["mode"] = Json(p.mode);
    j["density"] = Json(p.density);
    j["expansion"] = Json(p.expansion);
    for (const Pin& k : p.pins) {
        Json o = Json::object();
        o["x"] = Json(k.x); o["y"] = Json(k.y); o["toX"] = Json(k.toX); o["toY"] = Json(k.toY);
        if (k.turn) o["turn"] = Json(*k.turn);
        if (k.depth) o["depth"] = Json(k.depth);
        pins.push(std::move(o));
    }
    j["pins"] = std::move(pins);
    return j;
}
Puppet puppetFromJson(const Json& j) {
    Puppet p;
    const std::string mode = j.at("mode").asString();
    if (mode == "rigid" || mode == "distort") p.mode = mode;
    p.density = static_cast<int>(kept(j.at("density"), 1, 0, 2));
    p.expansion = kept(j.at("expansion"), 2, -100, 100);
    for (const Json& o : j.at("pins").asArray()) {
        if (p.pins.size() >= 500) break;
        Pin k;
        k.x = kept(o.at("x"), 0, -1e6, 1e6); k.y = kept(o.at("y"), 0, -1e6, 1e6);
        k.toX = kept(o.at("toX"), k.x, -1e6, 1e6); k.toY = kept(o.at("toY"), k.y, -1e6, 1e6);
        if (o.contains("turn")) k.turn = kept(o.at("turn"), 0, -3600, 3600);
        k.depth = static_cast<int>(kept(o.at("depth"), 0, -1000, 1000));
        p.pins.push_back(k);
    }
    return p;
}

Result<Net> puppetNet(const Raster& from, int dx, int dy, const Puppet& p) {
    const Rect in = from.inked();
    if (in.empty() || from.channels() != 4) return makeError("there is nothing on this layer yet");
    constexpr std::array<int, 3> kCells{14, 28, 52};
    const double cell = std::max(4.0, std::max(in.w, in.h) / static_cast<double>(kCells[static_cast<size_t>(std::clamp(p.density, 0, 2))]));
    const double grow = p.expansion;
    Net net;
    net.across = net.down = cell;
    net.x = in.x + dx - std::max(0.0, grow) - cell / 2;
    net.y = in.y + dy - std::max(0.0, grow) - cell / 2;
    net.cols = static_cast<int>(std::ceil((in.w + 2 * std::max(0.0, grow)) / cell)) + 1;
    net.rows = static_cast<int>(std::ceil((in.h + 2 * std::max(0.0, grow)) / cell)) + 1;
    net.cells.assign(static_cast<size_t>(net.cols) * static_cast<size_t>(net.rows), 0);
    // A cell is there when something is inked in it, or as near to it as it is asked to go past the ink. Counted by small
    // squares first, so a large picture is read once.
    std::vector<uint8_t> row(static_cast<size_t>(in.w) * 4);
    const auto cellAt = [&](double v, double first, int count) { return std::clamp(static_cast<int>(std::floor((v - first) / cell)), 0, count - 1); };
    for (int y = 0; y < in.h; ++y) {
        if (!from.readRow(in.x, in.y + y, in.w, row.data())) continue;
        const double py = in.y + dy + y + 0.5;
        const int j0 = cellAt(py - grow, net.y, net.rows), j1 = cellAt(py + grow, net.y, net.rows);
        for (int x = 0; x < in.w; ++x) {
            if (row[static_cast<size_t>(x) * 4 + 3] < 8) continue;
            const double px = in.x + dx + x + 0.5;
            const int i0 = cellAt(px - grow, net.x, net.cols), i1 = cellAt(px + grow, net.x, net.cols);
            for (int j = j0; j <= j1; ++j) for (int i = i0; i <= i1; ++i) net.cells[static_cast<size_t>(j) * static_cast<size_t>(net.cols) + static_cast<size_t>(i)] = 1;
        }
    }
    net.to.resize(static_cast<size_t>(net.cols + 1) * static_cast<size_t>(net.rows + 1));
    for (int j = 0; j <= net.rows; ++j) for (int i = 0; i <= net.cols; ++i) net.to[net.corner(i, j)] = {net.x + i * cell, net.y + j * cell};
    std::vector<Hold> holds;
    bool deep = false;
    for (const Pin& k : p.pins) {
        Hold h;
        if (!holdAt(net, k.x, k.y, h)) return makeError("a pin has nothing to hold there");
        h.to = {k.toX, k.toY};
        holds.push_back(h);
        deep = deep || k.depth != 0;
        if (!k.turn) continue;
        const double t = *k.turn * std::numbers::pi / 180, c = std::cos(t), s = std::sin(t);
        for (size_t n = 0; n < 4; ++n) {  // the cell it is in turns as it says
            const auto across = static_cast<size_t>(net.cols + 1);
            const double ex = net.x + static_cast<double>(h.corner[n] % across) * cell - k.x, ey = net.y + static_cast<double>(h.corner[n] / across) * cell - k.y;
            Hold one;
            one.corner = {h.corner[n], h.corner[n], h.corner[n], h.corner[n]};
            one.part = {1, 0, 0, 0};
            one.to = {k.toX + c * ex - s * ey, k.toY + s * ex + c * ey};
            one.weight = 200;
            holds.push_back(one);
        }
    }
    if (deep) {  // a corner is as deep as the pin nearest to it
        net.depth.resize(net.to.size());
        for (size_t n = 0; n < net.to.size(); ++n) {
            const Pin* near_ = &p.pins.front();
            const auto far_ = [&](const Pin& k) { const double x = net.to[n].x - k.x, y = net.to[n].y - k.y; return x * x + y * y; };
            for (const Pin& k : p.pins) if (far_(k) < far_(*near_)) near_ = &k;
            net.depth[n] = static_cast<float>(near_->depth);
        }
    }
    if (holds.empty()) return net;
    if (!settle(net, holds, p.mode == "rigid" ? 0.0 : p.mode == "distort" ? 1.0 : 0.4)) return makeError("the pins could not be followed");
    return net;
}

std::vector<Slab> planesFromJson(const Json& j) {
    std::vector<Slab> all;
    for (const Json& o : j.at("planes").asArray()) {
        const auto &a = o.at("from").asArray(), &b = o.at("to").asArray();
        if (a.size() != 8 || b.size() != 8 || all.size() >= 100) continue;
        Slab p;
        for (size_t i = 0; i < 4; ++i) { p.from[i] = {kept(a[i * 2], 0, -1e6, 1e6), kept(a[i * 2 + 1], 0, -1e6, 1e6)}; p.to[i] = {kept(b[i * 2], 0, -1e6, 1e6), kept(b[i * 2 + 1], 0, -1e6, 1e6)}; }
        all.push_back(p);
    }
    return all;
}

Result<Net> planesNet(const Rect& picture, std::span<const Slab> planes) {
    if (picture.empty()) return makeError("there is nothing on this layer yet");
    if (planes.empty()) return makeError("draw a plane first");
    Net net;
    const double cell = std::max(4.0, std::max(picture.w, picture.h) / 60.0);
    net.across = net.down = cell;
    net.x = picture.x - cell;
    net.y = picture.y - cell;
    net.cols = static_cast<int>(std::ceil(picture.w / cell)) + 2;
    net.rows = static_cast<int>(std::ceil(picture.h / cell)) + 2;
    net.to.resize(static_cast<size_t>(net.cols + 1) * static_cast<size_t>(net.rows + 1));
    std::vector<Hold> holds;
    for (const Slab& p : planes) {
        // From one four-cornered place to the other by way of the square: there and back again.
        const Bend out{0, 0, 1, 1, p.to, {}, {}, {}, {}, {}}, in{0, 0, 1, 1, p.from, {}, {}, {}, {}, {}};
        double l = 1e9, t = 1e9, r = -1e9, b = -1e9;
        for (const Spot& q : p.from) { l = std::min(l, q.x); r = std::max(r, q.x); t = std::min(t, q.y); b = std::max(b, q.y); }
        for (int j = std::max(0, static_cast<int>(std::floor((t - net.y) / cell))); j <= std::min(net.rows, static_cast<int>(std::ceil((b - net.y) / cell))); ++j)
            for (int i = std::max(0, static_cast<int>(std::floor((l - net.x) / cell))); i <= std::min(net.cols, static_cast<int>(std::ceil((r - net.x) / cell))); ++i) {
                const Spot at{net.x + i * cell, net.y + j * cell};
                Spot uv{0.5, 0.5};  // Newton on the way out: a plane has no folds, so it comes there from the middle
                for (int n = 0; n < 24; ++n) {
                    constexpr double e = 1e-4;
                    const Spot f = in(uv), fu = in({uv.x + e, uv.y}), fv = in({uv.x, uv.y + e});
                    const double a = (fu.x - f.x) / e, c = (fv.x - f.x) / e, d = (fu.y - f.y) / e, g = (fv.y - f.y) / e, det = a * g - c * d, x = at.x - f.x, y = at.y - f.y;
                    if (std::fabs(det) < 1e-12) break;
                    uv.x = std::clamp(uv.x + (g * x - c * y) / det, -2.0, 3.0);
                    uv.y = std::clamp(uv.y + (a * y - d * x) / det, -2.0, 3.0);
                    if (std::fabs(x) + std::fabs(y) < 1e-4) break;
                }
                if (uv.x < -1e-3 || uv.y < -1e-3 || uv.x > 1 + 1e-3 || uv.y > 1 + 1e-3) continue;
                Hold h;
                h.corner = {net.corner(i, j), net.corner(i, j), net.corner(i, j), net.corner(i, j)};
                h.part = {1, 0, 0, 0};
                h.to = out(uv);
                holds.push_back(h);
            }
        for (size_t k = 0; k < 4; ++k) {  // its own corners land where they were put
            Hold h;
            if (!holdAt(net, p.from[k].x, p.from[k].y, h)) continue;
            h.to = p.to[k];
            holds.push_back(h);
        }
    }
    if (holds.empty()) return makeError("the planes lie outside the picture");
    if (!settle(net, holds, 1)) return makeError("the planes could not be followed");
    return net;
}

}  // namespace qd::photo

// FotoDraft 2027 - the transform box: sized, turned, slanted, its corners pulled one by one, in perspective, and warped
// through a mesh that can be split. Until it is done everything starts again from the picture as it was.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr double kPi = std::numbers::pi;
using Two = std::array<double, 2>;
constexpr std::array<Two, 4> kSquare{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
Json listOf(const std::vector<double>& v) { Json j = Json::array(); for (const double k : v) j.push(Json(k)); return j; }
std::vector<double> listFrom(const Json& j) { std::vector<double> v; for (const Json& k : j.asArray()) v.push_back(k.asNumber()); return v; }
}  // namespace

std::array<double, 6> Editor::Box::matrix() const {  // sized, slanted, turned, and put where its middle is
    const double c = std::cos(turn), s = std::sin(turn), mx = ox + w / 2, my = oy + h / 2;
    const double a0 = sx, b0 = std::tan(ky) * sx, c0 = std::tan(kx) * sy, d0 = sy;
    const double a = c * a0 - s * b0, b = s * a0 + c * b0, p = c * c0 - s * d0, d = s * c0 + c * d0;
    return {a, b, p, d, cx - a * mx - p * my, cy - b * mx - d * my};
}
Json Editor::Box::bend(bool mesh_) const {
    const auto m = matrix();
    Json j = Json::object();
    j["box"] = listOf({ox, oy, w, h});
    j["at"] = listOf({m.begin(), m.end()});
    if (corner != kSquare) { std::vector<double> q; for (const Two& p : corner) q.insert(q.end(), p.begin(), p.end()); j["corners"] = listOf(q); }
    if (!mesh_) return j;
    if (style != "none") {
        Json k = Json::object();
        k["style"] = Json(style); k["bend"] = Json(bend_ / 100); k["across"] = Json(across_ / 100); k["down"] = Json(down_ / 100); k["upright"] = Json(upright);
        j["warp"] = std::move(k);
    } else if (!mesh.empty()) { j["across"] = listOf(across); j["down"] = listOf(down); j["mesh"] = listOf(mesh); }
    return j;
}
// Places of the box from 0 to 1, where they are in the document now; `through` its mesh as well, or only its corners.
std::vector<std::array<double, 2>> Editor::Box::at(const std::vector<std::array<double, 2>>& in, bool through) const {
    std::vector<double> from, to(in.size() * 2);
    for (const Two& p : in) { from.push_back(ox + p[0] * w); from.push_back(oy + p[1] * h); }
    std::vector<Two> out(in.size());
    if (!bent(through)) {
        const auto m = matrix();
        for (std::size_t i = 0; i < in.size(); ++i) out[i] = {m[0] * from[i * 2] + m[2] * from[i * 2 + 1] + m[4], m[1] * from[i * 2] + m[3] * from[i * 2 + 1] + m[5]};
        return out;
    }
    (void)qd_photo_bend_at(bend(through).dump(0).c_str(), 0, from.data(), static_cast<int>(in.size()), to.data());
    for (std::size_t i = 0; i < in.size(); ++i) out[i] = {to[i * 2], to[i * 2 + 1]};
    return out;
}
std::array<double, 2> Editor::Box::back(double x, double y, bool through) const {
    const double from[2] = {x, y};
    double to[2] = {ox, oy};
    (void)qd_photo_bend_at(bend(through).dump(0).c_str(), 1, from, 1, to);
    return {(to[0] - ox) / w, (to[1] - oy) / h};
}
bool Editor::Box::bent(bool through) const { return corner != kSquare || (through && (style != "none" || !mesh.empty())); }
std::array<double, 2> Editor::Box::along(double dx, double dy) const {  // a way in the document, in parts of the box
    const auto m = matrix();
    const double det = m[0] * m[3] - m[1] * m[2];
    return std::fabs(det) < 1e-12 ? Two{0, 0} : Two{(m[3] * dx - m[2] * dy) / det / w, (m[0] * dy - m[1] * dx) / det / h};
}

// how: 0 the picture, or what is selected of it; 1 so, and it stays where it was as well; 2 the selection alone.
void Editor::beginTransform(const std::string& mode, int how) {
    if (!photo()) return;
    if (m_box) {
        m_box->mode = mode;
        if (mode == "warp") m_boxPoints.clear();
        redraw();
        return;
    }
    if (!qd_photo_transform_begin_as(photo(), how)) { fails(); return; }
    std::array<double, 4> b{};
    (void)qd_photo_transform_box(photo(), b.data());
    Box k;
    k.ox = b[0]; k.oy = b[1]; k.w = b[2]; k.h = b[3];
    if (k.w < 1 || k.h < 1) { qd_photo_transform_end(photo(), 0, ""); say("Select one layer to transform"); return; }
    k.cx = k.ox + k.w / 2;
    k.cy = k.oy + k.h / 2;
    k.mode = mode;
    k.how = how;
    m_box = k;
    m_boxPoints.clear();
    m_split.clear();
    redraw();
}
void Editor::endTransform(bool keep) {
    if (!m_box) return;
    const Box k = *std::exchange(m_box, std::nullopt);
    const bool placing = std::exchange(m_placing, false);
    if (keep && !placing) {
        // Done again: about the middle of whatever is there then, or when it went round a place of its own, round that.
        if (!k.bent(true) && k.kx == 0 && k.ky == 0 && !k.pivoted) m_turned = {"layer.turn", object({{"scaleX", Json(k.sx)}, {"scaleY", Json(k.sy)}, {"degrees", Json(k.turn * 180 / kPi)}, {"dx", Json(k.cx - k.ox - k.w / 2)}, {"dy", Json(k.cy - k.oy - k.h / 2)}})};
        else if (!k.bent(true)) { const auto m = k.matrix(); m_turned = {"layer.bend", object({{"at", listOf({m.begin(), m.end()})}})}; }
        else m_turned = {"layer.bend", k.bend(true)};
        if (k.how == 2) m_turned.reset();
    }
    m_split.clear();
    qd_photo_transform_end(photo(), keep, placing ? "Place" : k.how == 2 ? "Transform Selection" : "Free Transform");
    if (placing && !keep) qd_photo_do(photo(), "history.revert", nullptr);  // the picture came with the box and goes with it
    refresh();
}

void Editor::sendTransform() {
    if (!m_box) return;
    m_stale = true;
    const auto m = m_box->matrix();
    if (m_box->bent(true) ? !qd_photo_transform_bend(photo(), m_box->bend(true).dump(0).c_str()) : !qd_photo_transform_to(photo(), m[0], m[1], m[2], m[3], m[4], m[5])) fails();
    redraw();
}
std::array<std::array<float, 2>, 4> Editor::boxOnScreen() const {
    std::array<std::array<float, 2>, 4> q{};
    if (m_crop) {
        const auto [x, y, w, h] = *m_crop;
        return {toScreen(x, y), toScreen(x + w, y), toScreen(x + w, y + h), toScreen(x, y + h)};
    }
    if (!m_box) return q;
    const auto p = m_box->at({kSquare.begin(), kSquare.end()}, false);
    for (std::size_t i = 0; i < 4; ++i) q[i] = toScreen(p[i][0], p[i][1]);
    return q;
}

// ---------------------------------------------------------------- the mesh of a warp
// Points of the curves, in the box from 0 to 1, row after row; every third of both ways is one the mesh hangs on.
std::vector<std::array<double, 2>> Editor::warpPoints() const {
    std::vector<Two> all;
    if (!m_box) return all;
    const std::vector<double>& m = m_box->mesh;
    if (m.empty()) { for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) all.push_back({i / 3.0, j / 3.0}); return all; }
    for (std::size_t i = 0; i + 1 < m.size(); i += 2) all.push_back({m[i], m[i + 1]});
    return all;
}
void Editor::warpMesh(const Json& how) {
    if (!m_box) return;
    auto read = Json::parse(qd_photo_bend_mesh(m_box->bend(true).dump(0).c_str(), how.dump(0).c_str()));
    if (!read || !read->contains("mesh")) return;
    const Json& j = *read;
    m_box->style = "none";
    m_box->across = listFrom(j.at("across"));
    m_box->down = listFrom(j.at("down"));
    m_box->mesh = listFrom(j.at("mesh"));
    m_boxPoints.clear();
    sendTransform();
}
void Editor::warpStyle(const std::string& style) {
    if (!m_box) return;
    if (style == "custom") { if (m_box->mesh.empty() || m_box->style != "none") warpMesh(object({{"parts", listOf({m_box->across.size() + 1.0, m_box->down.size() + 1.0})}})); redraw(); return; }
    m_box->style = style;
    m_box->mesh.clear();
    m_box->across.clear();
    m_box->down.clear();
    m_boxPoints.clear();
    m_box->bend_ = style == "none" ? 0 : 50;
    m_box->across_ = m_box->down_ = 0;
    sendTransform();
}
// Which of the mesh's points can be taken hold of now: those it hangs on, and the ends of the curves by those that are chosen
// (all of them while the mesh has one part).
bool Editor::warpHolds(std::size_t n) const {
    const std::size_t cols = m_box->across.size() * 3 + 4, i = n % cols, j = n / cols, rows = m_box->down.size() * 3 + 4;
    if (i % 3 == 0 && j % 3 == 0) return true;
    if (i % 3 != 0 && j % 3 != 0) return false;
    if (cols == 4 && rows == 4) return true;
    return std::ranges::any_of(m_boxPoints, [&](std::size_t p) { const std::size_t a = p % cols, b = p / cols; return (j == b && (i > a ? i - a : a - i) == 1) || (i == a && (j > b ? j - b : b - j) == 1); });
}
int Editor::warpAt(float x, float y) const {
    if (m_box->style == "cylinder" || m_box->style != "none") {
        const auto p = m_box->at({{0.5, 0}, {0.5, 1}}, true);
        const auto top = toScreen(p[0][0], p[0][1]), low = toScreen(p[1][0], p[1][1]);
        if (std::hypot(x - top[0], y - top[1]) <= 9) return 50;
        if (m_box->style == "cylinder" && std::hypot(x - low[0], y - low[1]) <= 9) return 51;
        if (m_box->style == "cylinder") { const auto q = boxOnScreen(); for (int i = 0; i < 4; ++i) if (std::hypot(x - q[static_cast<std::size_t>(i)][0], y - q[static_cast<std::size_t>(i)][1]) <= 9) return i * 2; }
        return 9;
    }
    const auto pts = m_box->at(warpPoints(), false);
    int best = -1;
    float least = 9;
    for (std::size_t n = 0; n < pts.size(); ++n) {
        if (!warpHolds(n)) continue;
        const auto p = toScreen(pts[n][0], pts[n][1]);
        if (const float d = std::hypot(x - p[0], y - p[1]); d < least) { least = d; best = 100 + static_cast<int>(n); }
    }
    if (best >= 0) return best;
    const auto d = toDoc(x, y);
    const Two u = m_box->back(d[0], d[1], true);
    if (u[0] < -0.02 || u[1] < -0.02 || u[0] > 1.02 || u[1] > 1.02) return 9;
    const auto f = m_box->at({u}, true)[0];
    const auto s = toScreen(f[0], f[1]);
    return std::hypot(x - s[0], y - s[1]) < 4 ? 60 : 9;
}

// ---------------------------------------------------------------- the pointer
bool Editor::boxDown(const Mouse& m, double x, double y) {  // false: nothing was taken hold of
    m_drag.tool = "box";
    m_drag.box = *m_box;
    if (m_box->mode == "warp") {
        const int h = warpAt(m.x, m.y);
        if (!m_split.empty()) {
            if (h != 9) { const Two u = m_box->back(x, y, true); const std::string way = std::exchange(m_split, {}); warpMesh(object({{"split", Json(way)}, {"x", Json(u[0])}, {"y", Json(u[1])}})); }
            return false;
        }
        m_drag.handle = h;
        m_drag.box = *m_box;
        if (h >= 100) {
            const auto n = static_cast<std::size_t>(h - 100), cols = m_box->across.size() * 3 + 4;
            const bool hangs = n % cols % 3 == 0 && n / cols % 3 == 0;
            const auto it = std::ranges::find(m_boxPoints, n);
            if (m.mods & ModShift) { if (hangs) { if (it == m_boxPoints.end()) m_boxPoints.push_back(n); else m_boxPoints.erase(it); } return false; }
            if (hangs && it == m_boxPoints.end()) m_boxPoints = {n};
        } else if (h == 60) {
            const Two u = m_box->back(x, y, true);
            m_drag.rect = {u[0], u[1], 0, 0};
        } else if (h == 9) { m_boxPoints.clear(); return false; }
        if (h == 60 && m.twice) { finishTool(true); return false; }
        return true;
    }
    if (m_pivot) {
        const auto p = m_box->at({{m_box->rx, m_box->ry}}, false)[0];
        const auto s = toScreen(p[0], p[1]);
        if (std::hypot(m.x - s[0], m.y - s[1]) <= 9) { m_drag.handle = 10; return true; }
    }
    m_drag.handle = handleAt(m.x, m.y);
    if ((m.mods & ModAlt) && m_drag.handle >= 8 && m_pivot) {  // the place it goes round, put there at once
        const Two u = m_box->back(x, y, false);
        m_box->rx = u[0]; m_box->ry = u[1]; m_box->pivoted = true;
        return false;
    }
    if (m.twice && m_drag.handle == 8) { finishTool(true); return false; }
    return true;
}

void Editor::boxDrag(const Mouse& m, double x, double y) {
    Box k = m_drag.box;
    const int h = m_drag.handle;
    const bool even = (m.mods & ModShift) != 0, alt = (m.mods & ModAlt) != 0, ctrl = (m.mods & ModCtrl) != 0;
    const double dx = x - m_drag.x0, dy = y - m_drag.y0;
    const auto keepsAt = [&](Two u, Two was) {  // a place of the box stays where it was in the document
        const auto now = k.at({u}, false)[0];
        k.cx += was[0] - now[0];
        k.cy += was[1] - now[1];
    };
    if (h == 10) {
        const Two u = k.back(x, y, false);
        k.rx = u[0]; k.ry = u[1]; k.pivoted = true;
        const auto snap = [&](double v) { for (const double q : {0.0, 0.5, 1.0}) if (std::fabs(v - q) * (std::fabs(k.w * k.sx) + std::fabs(k.h * k.sy)) / 2 * doc()->zoom < 6) return q; return v; };
        k.rx = snap(k.rx); k.ry = snap(k.ry);
        m_box = k;
        redraw();
        return;
    }
    if (h == 50 || h == 51) {
        const Two d = k.along(dx, dy);
        if (k.style == "cylinder") {
            if (h == 50) { k.bend_ = std::clamp(k.bend_ + d[1] * 200, -100.0, 100.0); k.across_ = std::clamp(k.across_ + d[0] * 200, -100.0, 100.0); }
            else k.down_ = std::clamp(k.down_ + d[1] * 200, -100.0, 100.0);
        } else k.bend_ = std::clamp(k.bend_ - (k.upright ? -d[0] : d[1]) * 100, -100.0, 100.0);
        k.bend_ = std::round(k.bend_); k.across_ = std::round(k.across_); k.down_ = std::round(k.down_);
    } else if (h == 60 || h >= 100) {
        const Two from = k.back(m_drag.x0, m_drag.y0, false), to = k.back(x, y, false), by{to[0] - from[0], to[1] - from[1]};
        if (k.mesh.empty()) for (const Two& p : [&] { m_box = k; return warpPoints(); }()) { k.mesh.push_back(p[0]); k.mesh.push_back(p[1]); }
        const std::size_t cols = k.across.size() * 3 + 4, rows = k.down.size() * 3 + 4;
        const auto push = [&](std::size_t i, std::size_t j, double part) { if (i < cols && j < rows) { k.mesh[(j * cols + i) * 2] += by[0] * part; k.mesh[(j * cols + i) * 2 + 1] += by[1] * part; } };
        if (h == 60) {  // the surface comes along under the pointer: every point as much as it counts there
            const auto partOf = [](const std::vector<double>& splits, double v) {
                std::size_t n = 0;
                while (n < splits.size() && v >= splits[n]) ++n;
                const double a = n ? splits[n - 1] : 0, b = n < splits.size() ? splits[n] : 1, t = std::clamp((v - a) / (b - a), 0.0, 1.0), s = 1 - t;
                return std::pair{n, std::array<double, 4>{s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t}};
            };
            const auto [pi, u] = partOf(k.across, m_drag.rect[0]);
            const auto [pj, v] = partOf(k.down, m_drag.rect[1]);
            double all = 0;
            for (const double a : u) for (const double b : v) all += a * a * b * b;
            for (std::size_t j = 0; j < 4; ++j) for (std::size_t i = 0; i < 4; ++i) push(pi * 3 + i, pj * 3 + j, u[i] * v[j] / all);
        } else {
            const auto n = static_cast<std::size_t>(h - 100), i = n % cols, j = n / cols;
            if (i % 3 == 0 && j % 3 == 0) {
                // It takes the curves that hang on it along; those of several points together only once.
                std::vector<std::size_t> moved;
                for (const std::size_t p : std::ranges::find(m_boxPoints, n) != m_boxPoints.end() ? m_boxPoints : std::vector<std::size_t>{n})
                    for (int b = -1; b <= 1; ++b)
                        for (int a = -1; a <= 1; ++a) {
                            const std::size_t q = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(p % cols) + a), r = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(p / cols) + b);
                            if (q < cols && r < rows && std::ranges::find(moved, r * cols + q) == moved.end()) { moved.push_back(r * cols + q); push(q, r, 1); }
                        }
            } else {
                push(i, j, 1);
                // What lies inside follows, more the nearer it is, so the surface has no crease beside the edge.
                if (j % 3 == 0) { const std::size_t in = j + 1 < rows ? j + 1 : j - 1; push(i, in, 2.0 / 3); if (j > 0 && j + 1 < rows) push(i, j - 1, 2.0 / 3); }
                else { const std::size_t in = i + 1 < cols ? i + 1 : i - 1; push(in, j, 2.0 / 3); if (i > 0 && i + 1 < cols) push(i - 1, j, 2.0 / 3); }
            }
        }
    } else if (h == 8) {
        k.cx += even && std::fabs(dx) < std::fabs(dy) ? 0 : dx;
        k.cy += even && std::fabs(dx) >= std::fabs(dy) ? 0 : dy;
    } else if (h == 9) {
        const Two c = k.at({{k.rx, k.ry}}, false)[0];
        k.turn += std::atan2(y - c[1], x - c[0]) - std::atan2(m_drag.y0 - c[1], m_drag.x0 - c[0]);
        if (even) k.turn = std::round(k.turn / (kPi / 12)) * kPi / 12;
        keepsAt({k.rx, k.ry}, c);
    } else if (h >= 0) {
        const bool isCorner = h % 2 == 0;
        const std::size_t a = static_cast<std::size_t>(h / 2), b = (a + 1) % 4;
        const Two d = k.along(dx, dy);
        const std::string& mode = k.mode;
        const std::string does = mode == "warp" ? "scale" : ctrl && alt && even && isCorner ? "perspective" : ctrl && isCorner ? "distort" : ctrl ? (even ? "skew" : "distort") : mode == "skew" || mode == "distort" || mode == "perspective" ? mode : "scale";
        const auto shove = [&](std::size_t n, double u, double v) { k.corner[n][0] += u; k.corner[n][1] += v; };
        if (does == "distort") {
            Two by = d;
            if (even && !ctrl) (std::fabs(by[0] * k.w * k.sx) > std::fabs(by[1] * k.h * k.sy) ? by[1] : by[0]) = 0;
            shove(a, by[0], by[1]);
            if (!isCorner) shove(b, by[0], by[1]);
            if (alt) { shove((a + 2) % 4, -by[0], -by[1]); if (!isCorner) shove((b + 2) % 4, -by[0], -by[1]); }  // about the middle
        } else if (does == "skew") {
            if (isCorner) {  // along the side it is pulled along
                const bool level = std::fabs(d[0] * k.w * k.sx) > std::fabs(d[1] * k.h * k.sy);
                shove(a, level ? d[0] : 0, level ? 0 : d[1]);
            } else {
                const bool level = h == 1 || h == 5;
                const double u = level ? d[0] : 0, v = level ? 0 : d[1];
                shove(a, u, v);
                shove(b, u, v);
                if (alt) { shove((a + 2) % 4, -u, -v); shove((b + 2) % 4, -u, -v); }
            }
        } else if (does == "perspective") {
            if (isCorner) {
                const bool level = std::fabs(d[0] * k.w * k.sx) > std::fabs(d[1] * k.h * k.sy);
                const std::size_t other = level ? (a ^ 1u) : 3 - a;  // the one across, which goes the other way
                shove(a, level ? d[0] : 0, level ? 0 : d[1]);
                shove(other, level ? -d[0] : 0, level ? 0 : -d[1]);
            } else {
                const bool level = h == 1 || h == 5;
                shove(a, level ? d[0] : 0, level ? 0 : d[1]);
                shove(b, level ? d[0] : 0, level ? 0 : d[1]);
            }
        } else {
            // What lies across from the handle stays; Alt keeps the place it turns about, and a corner keeps the shape unless Shift.
            const auto mid = [&](std::size_t p, std::size_t q) { return Two{(k.corner[p][0] + k.corner[q][0]) / 2, (k.corner[p][1] + k.corner[q][1]) / 2}; };
            const Two hold = isCorner ? k.corner[a] : mid(a, b), stay = alt ? Two{k.rx, k.ry} : isCorner ? k.corner[(a + 2) % 4] : mid((a + 2) % 4, (b + 2) % 4), was = k.at({stay}, false)[0];
            const double lx = hold[0] - stay[0], ly = hold[1] - stay[1];
            double fx = std::fabs(lx) > 1e-6 ? (lx + d[0]) / lx : 1, fy = std::fabs(ly) > 1e-6 ? (ly + d[1]) / ly : 1;
            if (h == 1 || h == 5) fx = 1;
            if (h == 3 || h == 7) fy = 1;
            if (isCorner && even != turnedOn("general.freeScale")) {}  // each way on its own
            else if (isCorner) fx = fy = std::fabs(fx) > std::fabs(fy) ? fx : fy;
            else if (even) (h == 1 || h == 5 ? fx : fy) = h == 1 || h == 5 ? fy : fx;
            const auto least = [](double f, double size) { const double min = 1 / std::max(1e-6, std::fabs(size)); return std::fabs(f) < min ? (f < 0 ? -min : min) : f; };
            fx = least(fx, k.w * k.sx);
            fy = least(fy, k.h * k.sy);
            k.sx *= fx;
            k.sy *= fy;
            keepsAt(stay, was);
        }
    }
    m_box = k;
    sendTransform();
}

bool Editor::boxKey(int vk) {
    if (!m_box) return false;
    if ((vk == 46 || vk == 8) && m_box->mode == "warp" && !m_boxPoints.empty()) {  // the lines through a point go with it
        const std::size_t cols = m_box->across.size() * 3 + 4, i = m_boxPoints.front() % cols / 3, j = m_boxPoints.front() / cols / 3;
        const bool up = i > 0 && i <= m_box->across.size(), level = j > 0 && j <= m_box->down.size();
        if (up) warpMesh(object({{"join", Json("upright")}, {"which", Json(static_cast<double>(i - 1))}}));
        if (level) warpMesh(object({{"join", Json("level")}, {"which", Json(static_cast<double>(j - 1))}}));
        return true;
    }
    return false;
}

// What the menu of the box and of Edit > Transform do to a box that is open.
void Editor::turnBox(double degrees, bool across, bool down) {
    if (!m_box) return;
    Box& k = *m_box;
    const auto was = k.at({{k.rx, k.ry}}, false)[0];
    k.turn += degrees * kPi / 180;
    if (across) { k.sx = -k.sx; k.turn = -k.turn; k.kx = -k.kx; k.ky = -k.ky; }
    if (down) { k.sy = -k.sy; k.turn = -k.turn; k.kx = -k.kx; k.ky = -k.ky; }
    const auto now = k.at({{k.rx, k.ry}}, false)[0];
    k.cx += was[0] - now[0];
    k.cy += was[1] - now[1];
    sendTransform();
}
void Editor::boxMenu(float x, float y) {
    std::vector<Row> rows;
    const auto add = [&](const char* label, const std::string& ui, bool on = false, std::string later = {}) { Row r; r.label = label; r.ui = ui; r.check = on ? "on" : ""; r.later = std::move(later); rows.push_back(std::move(r)); };
    const auto line = [&] { Row r; r.separator = true; rows.push_back(r); };
    for (const auto& [name, mode] : std::initializer_list<std::pair<const char*, const char*>>{{"Free Transform", "free"}, {"Scale", "scale"}, {"Rotate", "rotate"}, {"Skew", "skew"}, {"Distort", "distort"}, {"Perspective", "perspective"}, {"Warp", "warp"}}) {
        add(name, mode, m_box->mode == mode);
        if (std::string_view(mode) == "free") line();
    }
    line();
    if (m_box->mode == "warp") { add("Split Warp Horizontally", "split:level"); add("Split Warp Vertically", "split:upright"); add("Split Warp Crosswise", "split:both"); line(); }
    add("Rotate 180\u00B0", "turn:180"); add("Rotate 90\u00B0 Clockwise", "turn:90"); add("Rotate 90\u00B0 Counter Clockwise", "turn:-90");
    line();
    add("Flip Horizontal", "flip:x"); add("Flip Vertical", "flip:y");
    openMenu(std::move(rows), x, y, [this](const Row& r) {
        if (!m_box) return;
        if (r.ui.starts_with("split:")) m_split = r.ui.substr(6);
        else if (r.ui.starts_with("turn:")) turnBox(std::stod(r.ui.substr(5)), false, false);
        else if (r.ui.starts_with("flip:")) turnBox(0, r.ui == "flip:x", r.ui == "flip:y");
        else beginTransform(r.ui);
        redraw();
    });
}

// ---------------------------------------------------------------- drawn over the picture
void Editor::drawBox() {
    if (!m_box) return;
    const Color accentLine = C::accent;
    const auto P = [&](const Two& d) { const auto s = toScreen(d[0], d[1]); return Canvas::Point{s[0], s[1]}; };
    const auto knob = [&](Canvas::Point p, bool square, bool chosen) {
        const float r = square ? 5.0f : 4.5f;
        m_c->fillRoundRect({p.x - r, p.y - r, 2 * r, 2 * r}, square ? 2 : r, accentLine);
        m_c->fillRoundRect({p.x - r + 1.5f, p.y - r + 1.5f, 2 * r - 3, 2 * r - 3}, square ? 1 : r - 1.5f, chosen ? accentLine : C::white);
    };
    if (m_box->mode == "warp" || m_box->style != "none" || !m_box->mesh.empty()) {
        // The lines of the mesh, and two between each of them.
        const auto lines = [&](const std::vector<double>& splits, bool upright) {
            std::vector<double> at{0};
            double a = 0;
            for (std::size_t i = 0; i <= splits.size(); ++i) { const double b = i < splits.size() ? splits[i] : 1; at.push_back(a + (b - a) / 3); at.push_back(a + (b - a) * 2 / 3); at.push_back(b); a = b; }
            for (std::size_t i = 0; i < at.size(); ++i) {
                std::vector<Two> p;
                for (int n = 0; n <= 32; ++n) p.push_back(upright ? Two{at[i], n / 32.0} : Two{n / 32.0, at[i]});
                std::vector<Canvas::Point> s;
                for (const Two& d : m_box->at(p, true)) s.push_back(P(d));
                m_c->polyline(s, i % 3 == 0 ? 1.4f : 0.7f, i % 3 == 0 ? accentLine : Color{(accentLine.rgba & ~0xFFu) | 0xA0u});
            }
        };
        const bool styled = m_box->style != "none";
        lines(styled ? std::vector<double>{} : m_box->across, true);
        lines(styled ? std::vector<double>{} : m_box->down, false);
        if (m_box->mode != "warp") return drawBoxFrame();
        if (styled) {
            const auto p = m_box->at({{0.5, 0}, {0.5, 1}}, true);
            knob(P(p[0]), true, false);
            if (m_box->style == "cylinder") { knob(P(p[1]), true, false); for (const auto& q : boxOnScreen()) knob({q[0], q[1]}, true, false); }
            return;
        }
        const auto pts = m_box->at(warpPoints(), false);
        const std::size_t cols = m_box->across.size() * 3 + 4;
        for (std::size_t n = 0; n < pts.size(); ++n) {
            const std::size_t i = n % cols, j = n / cols;
            if (!warpHolds(n) || (i % 3 == 0 && j % 3 == 0)) continue;
            const std::size_t to = i % 3 == 1 ? n - 1 : i % 3 == 2 ? n + 1 : j % 3 == 1 ? n - cols : n + cols;  // what it hangs on
            m_c->polyline({P(pts[to]), P(pts[n])}, 1, accentLine);
            knob(P(pts[n]), false, false);
        }
        for (std::size_t n = 0; n < pts.size(); ++n) if (n % cols % 3 == 0 && n / cols % 3 == 0) knob(P(pts[n]), true, std::ranges::find(m_boxPoints, n) != m_boxPoints.end());
        return;
    }
    drawBoxFrame();
}
void Editor::drawBoxFrame() {
    const auto q = boxOnScreen();
    const auto P = [](const std::array<float, 2>& s) { return Canvas::Point{s[0], s[1]}; };
    m_c->polyline({P(q[0]), P(q[1]), P(q[2]), P(q[3]), P(q[0])}, 1.4f, C::accent);
    for (std::size_t i = 0; i < 8; ++i) {
        const auto &a = q[i / 2], &b = q[(i / 2 + 1) % 4];
        const float x = i % 2 ? (a[0] + b[0]) / 2 : a[0], y = i % 2 ? (a[1] + b[1]) / 2 : a[1];
        m_c->fillRoundRect({x - 5, y - 5, 10, 10}, 2, C::accent);
        m_c->fillRoundRect({x - 3.5f, y - 3.5f, 7, 7}, 1, C::white);
    }
    if (m_pivot && m_box) {
        const auto d = m_box->at({{m_box->rx, m_box->ry}}, false)[0];
        const auto s = toScreen(d[0], d[1]);
        m_c->fillRoundRect({s[0] - 5, s[1] - 5, 10, 10}, 5, C::accent);
        m_c->fillRoundRect({s[0] - 3.5f, s[1] - 3.5f, 7, 7}, 3.5f, C::white);
        for (const auto& [x, y, w, h] : std::initializer_list<std::array<float, 4>>{{s[0] - 10, s[1] - 0.7f, 6, 1.4f}, {s[0] + 4, s[1] - 0.7f, 6, 1.4f}, {s[0] - 0.7f, s[1] - 10, 1.4f, 6}, {s[0] - 0.7f, s[1] + 4, 1.4f, 6}}) m_c->fillRect({x, y, w, h}, C::accent);
    }
}

}  // namespace foto

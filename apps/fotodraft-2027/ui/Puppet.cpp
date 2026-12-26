// FotoDraft 2027 - pins that hold and pull a picture (Puppet Warp), and planes laid on it and then turned (Perspective Warp).
// Both work on the picture itself: every change begins again from the layer as it was, and a smart object keeps them as a
// filter that can be opened again.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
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
Json listOf(const std::array<Two, 4>& q) { Json j = Json::array(); for (const Two& p : q) { j.push(Json(p[0])); j.push(Json(p[1])); } return j; }
double off(Two p, Two a, Two b) {  // how far a place is from a side
    const double x = b[0] - a[0], y = b[1] - a[1], n = x * x + y * y, t = n > 0 ? std::clamp(((p[0] - a[0]) * x + (p[1] - a[1]) * y) / n, 0.0, 1.0) : 0;
    return std::hypot(p[0] - a[0] - t * x, p[1] - a[1] - t * y);
}
}  // namespace

Json Editor::Warping::args() const {
    Json j = Json::object(), list = Json::array();
    if (planes) {
        for (const Plane& p : plane) { Json o = Json::object(); o["from"] = listOf(p.from); o["to"] = listOf(p.to); list.push(std::move(o)); }
        j["planes"] = std::move(list);
        return j;
    }
    j["mode"] = Json(mode);
    j["density"] = Json(density);
    j["expansion"] = Json(expansion);
    for (const Pin& p : pins) {
        Json o = object({{"x", Json(p.from[0])}, {"y", Json(p.from[1])}, {"toX", Json(p.to[0])}, {"toY", Json(p.to[1])}});
        if (p.fixed) o["turn"] = Json(p.turn);
        if (p.depth) o["depth"] = Json(p.depth);
        list.push(std::move(o));
    }
    j["pins"] = std::move(list);
    return j;
}

void Editor::openWarping(bool planes) {
    if (!photo() || m_warping) return;
    finishTool(true);
    const Json* a = activeLayer();
    if (!a) { say(m_spec.needs.at("layer")); return; }
    const std::string kind = a->at("kind").asString();
    if (kind != "pixel" && kind != "smart") { say("Rasterize the layer or convert it to a smart object first"); return; }
    Warping w;
    w.planes = planes;
    if (m_smartAt >= 0 && m_smartArgs.isObject()) {
        for (const Json& o : m_smartArgs.at("planes").asArray()) {
            const auto &p = o.at("from").asArray(), &q = o.at("to").asArray();
            if (p.size() != 8 || q.size() != 8) continue;
            Warping::Plane k;
            for (std::size_t i = 0; i < 4; ++i) { k.from[i] = {p[i * 2].asNumber(), p[i * 2 + 1].asNumber()}; k.to[i] = {q[i * 2].asNumber(), q[i * 2 + 1].asNumber()}; }
            w.plane.push_back(k);
        }
        w.laid = !w.plane.empty();
        if (const std::string m = m_smartArgs.at("mode").asString(); !m.empty()) w.mode = m;
        w.density = static_cast<int>(m_smartArgs.at("density").asNumber(1));
        w.expansion = m_smartArgs.at("expansion").asNumber(2);
        for (const Json& o : m_smartArgs.at("pins").asArray()) {
            Warping::Pin p{{o.at("x").asNumber(), o.at("y").asNumber()}, {o.at("toX").asNumber(), o.at("toY").asNumber()}, o.contains("turn"), o.at("turn").asNumber(), static_cast<int>(o.at("depth").asNumber())};
            w.pins.push_back(p);
        }
    }
    m_warping = std::move(w);
    m_warping->dirty = true;
    warpingBeat();
    if (m_warping && !planes && m_warping->net.isNull()) { const std::string why = qd_photo_last_error(); closeWarping(false); say(why); }
}
bool Editor::warpingRuns() const { return m_warping && (m_warping->planes ? m_warping->laid && !m_warping->plane.empty() : true); }
// Once a frame at the most, however fast the hand is.
void Editor::warpingBeat() {
    if (!m_warping || !m_warping->dirty || !photo()) return;
    m_warping->dirty = false;
    qd_photo_do(photo(), "history.revert", nullptr);
    if (warpingRuns()) {
        Json j = asSmart(m_warping->planes ? "filter.planes" : "filter.puppet", m_warping->args());
        j["live"] = Json(true);
        if (!qd_photo_do(photo(), m_warping->planes ? "filter.planes" : "filter.puppet", j.dump(0).c_str())) say(qd_photo_last_error());
        else if (auto net = Json::parse(qd_photo_net(photo()))) m_warping->net = std::move(*net);
    }
    m_stale = true;
    refresh();
    redraw();
}
void Editor::closeWarping(bool keep) {
    if (!m_warping) return;
    const SmartDone done{*this};
    const Warping w = std::move(*m_warping);
    m_warping.reset();
    qd_photo_do(photo(), "history.revert", nullptr);
    const bool changed = w.planes ? w.laid && std::ranges::any_of(w.plane, [](const Warping::Plane& p) { return p.from != p.to; }) : std::ranges::any_of(w.pins, [](const Warping::Pin& p) { return p.from != p.to || (p.fixed && p.turn != 0); });
    if (keep && changed) run(w.planes ? "filter.planes" : "filter.puppet", asSmart(w.planes ? "filter.planes" : "filter.puppet", w.args()));
    m_stale = true;
    refresh();
    redraw();
}

// ---------------------------------------------------------------- pins
int Editor::pinAt(float x, float y) const {
    for (std::size_t i = m_warping->pins.size(); i-- > 0;) {
        const auto s = toScreen(m_warping->pins[i].to[0], m_warping->pins[i].to[1]);
        if (std::hypot(x - s[0], y - s[1]) <= 9) return static_cast<int>(i);
    }
    return -1;
}
// Where a place seen now was before the net was pulled; false beside the net.
bool Editor::throughNet(double x, double y, Two& was) const {
    const Json& n = m_warping->net;
    if (n.isNull()) return false;
    const int cols = static_cast<int>(n.at("cols").asNumber()), rows = static_cast<int>(n.at("rows").asNumber());
    const auto &to = n.at("to").asArray(), &cells = n.at("cells").asArray(), &rest = n.at("from").asArray();
    if (rest.size() != 4) return false;
    const auto at = [&](int i, int j) { const std::size_t k = static_cast<std::size_t>(j * (cols + 1) + i) * 2; return Two{to[k].asNumber(), to[k + 1].asNumber()}; };
    for (int j = rows; j-- > 0;)
        for (int i = cols; i-- > 0;) {
            if (cells[static_cast<std::size_t>(j * cols + i)].asNumber() == 0) continue;
            const std::array<Two, 4> q{at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
            for (const bool low : {false, true}) {
                const Two &a = q[0], &b = low ? q[2] : q[1], &c = low ? q[3] : q[2];
                const double det = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
                if (std::fabs(det) < 1e-9) continue;
                const double u = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / det, v = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / det;
                if (u < 0 || v < 0 || u + v > 1) continue;
                const double s = low ? u : u + v, t = low ? u + v : v;  // along the cell and down it
                was = {rest[0].asNumber() + (i + s) * rest[2].asNumber(), rest[1].asNumber() + (j + t) * rest[3].asNumber()};
                return true;
            }
        }
    return false;
}

bool Editor::warpingDown(const Mouse& m, double x, double y) {  // false: there is nothing to pull
    Warping& w = *m_warping;
    m_drag.tool = "warping";
    if (w.planes) return planeDown(m, x, y);
    const int hit = pinAt(m.x, m.y);
    if (m.button == 1) { pinMenu(m.x, m.y, hit); return false; }
    if (hit >= 0 && (m.mods & ModAlt)) { w.pins.erase(w.pins.begin() + hit); w.chosen.clear(); w.dirty = true; redraw(); return false; }
    if (hit >= 0) {
        const auto n = static_cast<std::size_t>(hit);
        const auto it = std::ranges::find(w.chosen, n);
        if (m.mods & (ModShift | ModCtrl)) { if (it == w.chosen.end()) w.chosen.push_back(n); else w.chosen.erase(it); return false; }
        if (it == w.chosen.end()) w.chosen = {n};
        m_drag.handle = 0;
        w.before = w.pins;
        return true;
    }
    if ((m.mods & ModAlt) && w.chosen.size() == 1) {  // near a chosen pin: it is turned
        const auto s = toScreen(w.pins[w.chosen[0]].to[0], w.pins[w.chosen[0]].to[1]);
        if (std::hypot(m.x - s[0], m.y - s[1]) <= 60) {
            Warping::Pin& p = w.pins[w.chosen[0]];
            if (!p.fixed) { p.turn = turnAt(p); p.fixed = true; }
            m_drag.handle = 1;
            w.before = w.pins;
            return true;
        }
    }
    Two was{};
    if (!throughNet(x, y, was)) { w.chosen.clear(); return false; }
    w.pins.push_back({was, {x, y}});
    w.chosen = {w.pins.size() - 1};
    w.dirty = true;
    m_drag.handle = 0;
    w.before = w.pins;
    return true;
}
// How far the net is turned at a pin that turns as it likes.
double Editor::turnAt(const Warping::Pin& p) const {
    const Json& n = m_warping->net;
    if (n.isNull() || n.at("from").asArray().size() != 4) return 0;
    const auto &rest = n.at("from").asArray(), &to = n.at("to").asArray();
    const int cols = static_cast<int>(n.at("cols").asNumber()), rows = static_cast<int>(n.at("rows").asNumber());
    const int i = std::clamp(static_cast<int>((p.from[0] - rest[0].asNumber()) / rest[2].asNumber()), 0, cols - 1), j = std::clamp(static_cast<int>((p.from[1] - rest[1].asNumber()) / rest[3].asNumber()), 0, rows - 1);
    const auto k = static_cast<std::size_t>(j * (cols + 1) + i) * 2;
    return std::atan2(to[k + 3].asNumber() - to[k + 1].asNumber(), to[k + 2].asNumber() - to[k].asNumber()) * 180 / kPi;
}
void Editor::warpingDrag(const Mouse& m, double x, double y) {
    if (!m_warping) return;
    Warping& w = *m_warping;
    if (w.planes) { planeDrag(m, x, y); return; }
    if (m_drag.handle == 1) {
        Warping::Pin& p = w.pins[w.chosen[0]];
        double by = (std::atan2(y - p.to[1], x - p.to[0]) - std::atan2(m_drag.y0 - p.to[1], m_drag.x0 - p.to[0])) * 180 / kPi;
        p.turn = w.before[w.chosen[0]].turn + by;
        if (m.mods & ModShift) p.turn = std::round(p.turn / 15) * 15;
        while (p.turn > 180) p.turn -= 360;
        while (p.turn <= -180) p.turn += 360;
    } else
        for (const std::size_t n : w.chosen) if (n < w.before.size()) w.pins[n].to = {w.before[n].to[0] + x - m_drag.x0, w.before[n].to[1] + y - m_drag.y0};
    w.dirty = true;
    redraw();
}
void Editor::pinMenu(float x, float y, int pin) {
    std::vector<Row> rows;
    const auto add = [&](const char* label, const char* ui, const char* check = "") { Row r; r.label = label; r.ui = ui; r.check = check; rows.push_back(std::move(r)); };
    if (pin >= 0) { m_warping->chosen = {static_cast<std::size_t>(pin)}; add("Delete Pin", "delete"); }
    add("Remove All Pins", "clear");
    add("Select All Pins", "all");
    Row line;
    line.separator = true;
    rows.push_back(line);
    add("Show Mesh", "mesh", m_warping->mesh ? "on" : "");
    openMenu(std::move(rows), x, y, [this](const Row& r) { warpingDo(r.ui); });
}
void Editor::warpingDo(const std::string& what) {
    if (!m_warping) return;
    Warping& w = *m_warping;
    if (what == "delete") {
        std::ranges::sort(w.chosen, std::greater{});
        for (const std::size_t n : w.chosen) if (n < w.pins.size()) w.pins.erase(w.pins.begin() + static_cast<std::ptrdiff_t>(n));
        w.chosen.clear();
    } else if (what == "clear") { w.pins.clear(); w.chosen.clear(); }
    else if (what == "all") { w.chosen.clear(); for (std::size_t i = 0; i < w.pins.size(); ++i) w.chosen.push_back(i); }
    else if (what == "mesh") w.mesh = !w.mesh;
    else if (what == "front" || what == "back") for (const std::size_t n : w.chosen) w.pins[n].depth += what == "back" ? 1 : -1;  // deeper is further away
    w.dirty = true;
    redraw();
}

// ---------------------------------------------------------------- planes
namespace {
constexpr float kNear = 9;
}
// Corners that lie on one another belong together: what is done to one is done to all of them.
void Editor::moveCorner(Two from, Two to, bool laid) {
    for (Warping::Plane& p : m_warping->plane)
        for (Two& q : laid ? p.to : p.from) if (std::hypot(q[0] - from[0], q[1] - from[1]) < 0.01) q = to;
}
bool Editor::planeDown(const Mouse& m, double x, double y) {
    Warping& w = *m_warping;
    w.planesBefore = w.plane;
    const auto shown = [&](const Warping::Plane& p) -> const std::array<Two, 4>& { return w.laid ? p.to : p.from; };
    for (std::size_t n = 0; n < w.plane.size(); ++n)
        for (std::size_t i = 0; i < 4; ++i) {
            const auto s = toScreen(shown(w.plane[n])[i][0], shown(w.plane[n])[i][1]);
            if (std::hypot(m.x - s[0], m.y - s[1]) <= kNear) { w.taken = {n, i}; w.at = n; m_drag.handle = 0; return true; }
        }
    for (std::size_t n = 0; n < w.plane.size(); ++n)
        for (std::size_t i = 0; i < 4; ++i) {
            const auto a = toScreen(shown(w.plane[n])[i][0], shown(w.plane[n])[i][1]), b = toScreen(shown(w.plane[n])[(i + 1) % 4][0], shown(w.plane[n])[(i + 1) % 4][1]);
            if (off({m.x, m.y}, {a[0], a[1]}, {b[0], b[1]}) > 6) continue;
            w.taken = {n, i};
            w.at = n;
            if (w.laid && (m.mods & ModShift)) {  // straight from now on, or free again: level or upright, whichever is nearer
                const Two p = w.plane[n].to[i], q = w.plane[n].to[(i + 1) % 4];
                const auto it = std::ranges::find_if(w.straight, [&](const Warping::Side& s) { return s.plane == n && s.side == i; });
                if (it != w.straight.end()) { w.straight.erase(it); redraw(); return false; }
                w.straight.push_back({n, i, std::fabs(q[0] - p[0]) > std::fabs(q[1] - p[1])});
                straightSides();
                return false;
            }
            m_drag.handle = 1;
            return true;
        }
    if (w.laid) return false;
    for (std::size_t n = 0; n < w.plane.size(); ++n) {  // inside one: all of it
        const auto& q = w.plane[n].from;
        bool in = false;
        for (std::size_t i = 0, j = 3; i < 4; j = i++) if ((q[i][1] > y) != (q[j][1] > y) && x < (q[j][0] - q[i][0]) * (y - q[i][1]) / (q[j][1] - q[i][1]) + q[i][0]) in = !in;
        if (in) { w.taken = {n, 0}; w.at = n; m_drag.handle = 2; return true; }
    }
    w.plane.push_back({{{{x, y}, {x, y}, {x, y}, {x, y}}}, {{{x, y}, {x, y}, {x, y}, {x, y}}}});
    w.at = w.plane.size() - 1;
    w.taken = {w.at, 2};
    m_drag.handle = 3;
    return true;
}
void Editor::planeDrag(const Mouse&, double x, double y) {
    Warping& w = *m_warping;
    const double dx = x - m_drag.x0, dy = y - m_drag.y0, reach = kNear / std::max(1e-6, doc()->zoom);
    w.plane = m_drag.handle == 3 ? w.plane : w.planesBefore;
    const auto [n, i] = w.taken;
    if (n >= w.plane.size()) return;
    if (m_drag.handle == 3) {
        const Two a{m_drag.x0, m_drag.y0};
        w.plane[n].from = {{{std::min(a[0], x), std::min(a[1], y)}, {std::max(a[0], x), std::min(a[1], y)}, {std::max(a[0], x), std::max(a[1], y)}, {std::min(a[0], x), std::max(a[1], y)}}};
        redraw();
        return;
    }
    const auto& was = w.laid ? w.planesBefore[n].to : w.planesBefore[n].from;
    if (m_drag.handle == 0) {
        Two to{was[i][0] + dx, was[i][1] + dy};
        if (!w.laid)  // it takes hold of a corner of another plane that is near
            for (std::size_t k = 0; k < w.plane.size(); ++k) if (k != n) for (const Two& q : w.planesBefore[k].from) if (std::hypot(q[0] - to[0], q[1] - to[1]) < reach) to = q;
        moveCorner(was[i], to, w.laid);
    } else if (m_drag.handle == 1) {
        const Two a = was[i], b = was[(i + 1) % 4];
        moveCorner(a, {a[0] + dx, a[1] + dy}, w.laid);
        moveCorner(b, {b[0] + dx, b[1] + dy}, w.laid);
    } else for (std::size_t k = 0; k < 4; ++k) w.plane[n].from[k] = {was[k][0] + dx, was[k][1] + dy};
    if (w.laid) { straightSides(); w.dirty = true; }
    redraw();
}
void Editor::planeUp(int took) {
    Warping& w = *m_warping;
    if (w.laid || w.taken.first >= w.plane.size()) return;
    Warping::Plane& p = w.plane[w.taken.first];
    const double reach = 14 / std::max(1e-6, doc()->zoom);
    if (took == 3 && (std::fabs(p.from[2][0] - p.from[0][0]) * doc()->zoom < 8 || std::fabs(p.from[2][1] - p.from[0][1]) * doc()->zoom < 8)) { w.plane.pop_back(); redraw(); return; }
    // A side laid along the side of another plane becomes the same side.
    if (took >= 1)
        for (std::size_t k = 0; k < w.plane.size(); ++k) {
            if (k == w.taken.first) continue;
            const auto& o = w.plane[k].from;
            for (std::size_t s = 0; s < 4; ++s)
                for (std::size_t t = 0; t < 4; ++t) {
                    Two &a = p.from[s], &b = p.from[(s + 1) % 4];
                    const Two c = o[(t + 1) % 4], d = o[t];  // the other way round, as it runs there
                    if ((off(a, c, d) + off(b, c, d)) / 2 < reach && std::hypot(a[0] - c[0], a[1] - c[1]) < std::hypot(a[0] - d[0], a[1] - d[1])) { a = c; b = d; }
                }
        }
    redraw();
}
void Editor::straightSides() {
    Warping& w = *m_warping;
    for (const Warping::Side& s : w.straight) {
        if (s.plane >= w.plane.size()) continue;
        const Two a = w.plane[s.plane].to[s.side], b = w.plane[s.plane].to[(s.side + 1) % 4];
        const std::size_t c = s.level ? 1 : 0;
        const double mid = (a[c] + b[c]) / 2;
        Two p = a, q = b;
        p[c] = q[c] = mid;
        moveCorner(a, p, true);
        moveCorner(b, q, true);
    }
    w.dirty = true;
    redraw();
}
// Sides that are nearly upright, or nearly level, made so.
void Editor::straightenPlanes(bool level, bool upright) {
    Warping& w = *m_warping;
    for (std::size_t n = 0; n < w.plane.size(); ++n)
        for (std::size_t i = 0; i < 4; ++i) {
            const Two a = w.plane[n].to[i], b = w.plane[n].to[(i + 1) % 4];
            const bool lies = std::fabs(b[0] - a[0]) > std::fabs(b[1] - a[1]);
            if (lies ? !level : !upright) continue;
            if (std::ranges::none_of(w.straight, [&](const Warping::Side& s) { return s.plane == n && s.side == i; })) w.straight.push_back({n, i, lies});
        }
    for (int k = 0; k < 40; ++k) straightSides();  // sides share corners: they settle together
}
void Editor::layPlanes(bool laid) {
    Warping& w = *m_warping;
    if (laid && w.plane.empty()) { say("Draw a plane on the picture first"); return; }
    if (laid && !w.laid && !w.wasLaid) for (Warping::Plane& p : w.plane) p.to = p.from;
    else if (laid) for (Warping::Plane& p : w.plane) if (p.to[0] == p.to[2]) p.to = p.from;
    w.wasLaid = w.wasLaid || laid;
    w.laid = laid;
    w.dirty = true;
    redraw();
}

bool Editor::warpingKey(int vk, unsigned mods) {
    Warping& w = *m_warping;
    if (vk == 13) { closeWarping(true); return true; }
    if (vk == 27) { closeWarping(false); return true; }
    if (vk == 8 || vk == 46) {
        if (!w.planes) warpingDo("delete");
        else if (!w.laid && w.at < w.plane.size()) { w.plane.erase(w.plane.begin() + static_cast<std::ptrdiff_t>(w.at)); w.straight.clear(); w.at = 0; redraw(); }
        return true;
    }
    if (w.planes && vk == 'L' && !mods) { layPlanes(false); return true; }
    if (w.planes && vk == 'W' && !mods) { layPlanes(true); return true; }
    if (vk == 'H' && !mods) { if (w.planes) w.hidden = !w.hidden; else w.hidden = !w.hidden; redraw(); return true; }
    if (!w.planes && vk == 'A' && mods == ModCtrl) { warpingDo("all"); return true; }
    if (vk >= 37 && vk <= 40) {
        const double by = mods & ModShift ? 10 : 1, dx = vk == 37 ? -by : vk == 39 ? by : 0, dy = vk == 38 ? -by : vk == 40 ? by : 0;
        if (!w.planes) for (const std::size_t n : w.chosen) { w.pins[n].to[0] += dx; w.pins[n].to[1] += dy; }
        else if (w.taken.first < w.plane.size()) { const Two a = (w.laid ? w.plane[w.taken.first].to : w.plane[w.taken.first].from)[w.taken.second]; moveCorner(a, {a[0] + dx, a[1] + dy}, w.laid); }
        w.dirty = true;
        redraw();
        return true;
    }
    if (vk == 32) return false;                     // the hand, as anywhere
    return !(mods & ModCtrl) || (vk != 187 && vk != 189 && vk != '0' && vk != '1');  // the picture may be moved and sized; nothing else goes on under it
}

// ---------------------------------------------------------------- drawn over the picture
void Editor::drawWarping() {
    if (!m_warping || m_warping->hidden) return;
    const Warping& w = *m_warping;
    const auto P = [&](const Two& d) { const auto s = toScreen(d[0], d[1]); return Canvas::Point{s[0], s[1]}; };
    m_c->pushClip(m_view);
    if (!w.planes) {
        if (w.mesh && !w.net.isNull()) {
            const int cols = static_cast<int>(w.net.at("cols").asNumber()), rows = static_cast<int>(w.net.at("rows").asNumber());
            const auto &to = w.net.at("to").asArray(), &cells = w.net.at("cells").asArray();
            const auto there = [&](int i, int j) { return i >= 0 && j >= 0 && i < cols && j < rows && cells[static_cast<std::size_t>(j * cols + i)].asNumber() != 0; };
            const auto at = [&](int i, int j) { const std::size_t k = static_cast<std::size_t>(j * (cols + 1) + i) * 2; return P({to[k].asNumber(), to[k + 1].asNumber()}); };
            const Color thin{(C::white.rgba & ~0xFFu) | 0x70u};
            // One line as long as it goes on, not a piece for every cell.
            const auto lines = [&](int many, int far_, auto has, auto place) {
                for (int a = 0; a <= many; ++a) {
                    std::vector<Canvas::Point> run_;
                    for (int b = 0; b < far_; ++b) {
                        if (has(a, b)) { if (run_.empty()) run_.push_back(place(a, b)); run_.push_back(place(a, b + 1)); }
                        else if (!run_.empty()) { m_c->polyline(run_, 0.8f, thin); run_.clear(); }
                    }
                    if (!run_.empty()) m_c->polyline(run_, 0.8f, thin);
                }
            };
            lines(rows, cols, [&](int j, int i) { return there(i, j) || there(i, j - 1); }, [&](int j, int i) { return at(i, j); });
            lines(cols, rows, [&](int i, int j) { return there(i, j) || there(i - 1, j); }, [&](int i, int j) { return at(i, j); });
        }
        for (std::size_t n = 0; n < w.pins.size(); ++n) {
            const auto p = P(w.pins[n].to);
            const bool on = std::ranges::find(w.chosen, n) != w.chosen.end();
            m_c->fillRoundRect({p.x - 7, p.y - 7, 14, 14}, 7, C::badge);
            m_c->fillRoundRect({p.x - 6, p.y - 6, 12, 12}, 6, on ? C::accent : C::white);
            m_c->fillRoundRect({p.x - 2.5f, p.y - 2.5f, 5, 5}, 2.5f, on ? C::white : C::badge);
            if (on && w.chosen.size() == 1 && (m_mouse.mods & ModAlt)) {  // where it is taken to turn it
                std::vector<Canvas::Point> ring;
                for (int i = 0; i <= 48; ++i) ring.push_back({p.x + 40 * std::cos(static_cast<float>(i * kPi / 24)), p.y + 40 * std::sin(static_cast<float>(i * kPi / 24))});
                m_c->polyline(ring, 1.4f, C::accent);
                if (w.pins[n].fixed) text(trimmed(w.pins[n].turn, 0) + "\u00B0", {p.x + 46, p.y - 10, 60, 20}, 12, C::white, 600);
            }
        }
        m_c->popClip();
        return;
    }
    for (std::size_t n = 0; n < w.plane.size(); ++n) {
        const auto& q = w.laid ? w.plane[n].to : w.plane[n].from;
        if (n == w.at || !w.laid) {  // the plane's own lines, in its perspective
            Json b = object({{"corners", listOf(q)}});
            Json unit = Json::array();
            for (const double v : {0.0, 0.0, 1.0, 1.0}) unit.push(Json(v));
            b["box"] = std::move(unit);
            const std::string bend = b.dump(0);
            for (int i = 1; i < 8; ++i)
                for (const bool up : {false, true}) {
                    const double t = i / 8.0, in[4] = {up ? t : 0, up ? 0 : t, up ? t : 1, up ? 1 : t};
                    double o[4] = {};
                    if (qd_photo_bend_at(bend.c_str(), 0, in, 2, o)) m_c->polyline({P({o[0], o[1]}), P({o[2], o[3]})}, 0.7f, Color{(C::white.rgba & ~0xFFu) | 0x80u});
                }
        }
        for (std::size_t i = 0; i < 4; ++i) {
            const bool held_ = std::ranges::any_of(w.straight, [&](const Warping::Side& s) { return s.plane == n && s.side == i; });
            m_c->polyline({P(q[i]), P(q[(i + 1) % 4])}, 3, C::badge);
            m_c->polyline({P(q[i]), P(q[(i + 1) % 4])}, held_ ? 2.4f : 1.4f, held_ || n == w.at ? C::accent : C::white);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            const auto p = P(q[i]);
            const float r = w.laid ? 6.0f : 5.0f;
            m_c->fillRoundRect({p.x - r - 1, p.y - r - 1, 2 * r + 2, 2 * r + 2}, w.laid ? r + 1 : 2, C::badge);
            m_c->fillRoundRect({p.x - r, p.y - r, 2 * r, 2 * r}, w.laid ? r : 1.5f, w.taken == std::pair{n, i} ? C::accent : C::white);
        }
    }
    m_c->popClip();
}

}  // namespace foto

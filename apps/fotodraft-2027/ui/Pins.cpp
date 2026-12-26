// FotoDraft 2027 - the places of a filter taken on the picture while its window is open: where a light or a blur has its
// middle, how far it goes and which way it lies. What is dragged here moves the same values the window has.
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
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
double turned(double x, double y) { return std::round(std::atan2(-y, x) * 180 / kPi); }  // anticlockwise, as the values say it
}  // namespace

// These have their places on the picture, so their window stands beside it.
bool Editor::hasPins(const Form& f) { return !f.filter.empty() && (f.filter == "tiltShift" || f.filter == "path" || (f.find("x") && f.find("y"))); }
void Editor::pinned(const std::string& key, double value) {
    if (!m_form) return;
    const auto it = std::ranges::find(m_form->items, key, &FormItem::key);
    if (it == m_form->items.end()) return;
    // A hundredth of a large picture is a wide step for a hand: parts of it go by tenths of that.
    it->value = std::clamp(it->unit == "%" ? std::round(value * 10) / 10 : std::round(value), it->min, it->max);
    if (m_form->changed) { m_form->changed(*m_form, key); m_formDirty = true; }
    redraw();
}

void Editor::drawPins() {
    if (!m_form || m_form->filter.empty() || m_ghost || m_view.w <= 0) return;
    const std::string& t = m_form->filter;
    const auto n = [&](const char* k) { return m_form->number(k); };
    // Its places are parts of the page, or of what is selected.
    std::array<double, 4> box{0, 0, m_info.at("width").asNumber(), m_info.at("height").asNumber()};
    if (const Json& s = m_info.at("selection"); s.isArray() && s.size() == 4) for (std::size_t i = 0; i < 4; ++i) box[i] = s.asArray()[i].asNumber();
    if (box[2] < 1 || box[3] < 1) return;
    const auto at = [&](double x, double y) { const auto p = toScreen(x, y); return Canvas::Point{p[0], p[1]}; };
    m_c->pushClip(m_view);
    const auto line = [&](const std::vector<Canvas::Point>& p) { m_c->polyline(p, 3, C::badge); m_c->polyline(p, 1.4f, C::white); };
    const auto dashes = [&](Canvas::Point a, Canvas::Point b) {
        const float len = std::hypot(b.x - a.x, b.y - a.y);
        if (len < 1) return;
        const float ux = (b.x - a.x) / len, uy = (b.y - a.y) / len;
        for (float d = 0; d < len; d += 14) line({{a.x + ux * d, a.y + uy * d}, {a.x + ux * std::min(len, d + 8), a.y + uy * std::min(len, d + 8)}});
    };
    // A place to take hold of; `to` is told where the pointer has gone, in the picture's pixels.
    const auto hold = [&](const char* id, double x, double y, bool middle, const char* tip, std::function<void(double, double)> to) {
        const Canvas::Point p = at(x, y);
        const float r = middle ? 9.0f : 5.0f;
        const std::string key = std::string("pin:") + id;
        m_c->fillRoundRect({p.x - r - 1, p.y - r - 1, 2 * r + 2, 2 * r + 2}, r + 1, C::badge);
        m_c->fillRoundRect({p.x - r, p.y - r, 2 * r, 2 * r}, r, hot(key) ? C::accent : C::white);
        if (middle) m_c->fillRoundRect({p.x - 3, p.y - 3, 6, 6}, 3, C::badge);
        const Rect grab = {p.x - r - 4, p.y - r - 4, 2 * r + 8, 2 * r + 8};
        if (p.x < m_view.x || p.y < m_view.y || p.x > m_view.right() || p.y > m_view.bottom()) return;
        Hit& h = hit(grab, key, Cursor::Move);
        h.tip = tip;
        h.down = [this, x, y](const Mouse& m) { const auto d = toDoc(m.x, m.y); m_drag.viewX = x - d[0]; m_drag.viewY = y - d[1]; };  // it does not jump to the pointer
        h.drag = [this, to = std::move(to)](const Mouse& m) { const auto d = toDoc(m.x, m.y); to(d[0] + m_drag.viewX, d[1] + m_drag.viewY); };
    };
    const auto middle = [&](const char* id, const char* kx, const char* ky, const char* tip) {
        const double x = box[0] + box[2] * n(kx) / 100, y = box[1] + box[3] * n(ky) / 100;
        hold(id, x, y, true, tip, [this, box, kx, ky](double px, double py) { pinned(kx, (px - box[0]) / box[2] * 100); pinned(ky, (py - box[1]) / box[3] * 100); });
        return std::array<double, 2>{x, y};
    };
    const auto oval = [&](double cx, double cy, double a, double b, double angle) {
        std::vector<Canvas::Point> p;
        const double c = std::cos(angle), s = std::sin(angle);
        for (int i = 0; i <= 72; ++i) { const double u = std::cos(i * kPi / 36) * a, v = std::sin(i * kPi / 36) * b; p.push_back(at(cx + u * c + v * s, cy - u * s + v * c)); }
        line(p);
    };

    if (t == "iris" || t == "spin") {
        const double cx = box[0] + box[2] * n("x") / 100, cy = box[1] + box[3] * n("y") / 100, a = box[2] * n("across") / 200, b = box[3] * n("down") / 200, angle = t == "iris" ? n("angle") * kPi / 180 : 0, c = std::cos(angle), s = std::sin(angle);
        oval(cx, cy, a, b, angle);
        const bool turns = t == "iris";
        hold("across", cx + a * c, cy - a * s, false, turns ? "Width and angle" : "Width", [this, cx, cy, box, turns](double x, double y) {
            pinned("across", (turns ? std::hypot(x - cx, y - cy) : std::fabs(x - cx)) / box[2] * 200);
            if (turns) pinned("angle", turned(x - cx, y - cy));
        });
        hold("down", cx + b * s, cy + b * c, false, "Height", [this, cx, cy, box](double x, double y) { pinned("down", std::hypot(x - cx, y - cy) / box[3] * 200); });
        middle("middle", "x", "y", "The middle");
    } else if (t == "tiltShift") {
        const double cx = box[0] + box[2] / 2, cy = box[1] + box[3] * n("y") / 100, angle = n("angle") * kPi / 180, c = std::cos(angle), s = std::sin(angle), sharp = box[3] * n("sharp") / 200, soft = std::max(1.0, box[3] * n("soft") / 100), far_ = box[2] + box[3];
        const auto along = [&](double d, bool whole) { const auto a = at(cx + s * d - c * far_, cy + c * d + s * far_), b = at(cx + s * d + c * far_, cy + c * d - s * far_); if (whole) line({a, b}); else dashes(a, b); };
        for (const double way : {-1.0, 1.0}) { along(way * sharp, true); along(way * (sharp + soft), false); }
        const auto off = [cx, cy, s, c](double x, double y) { return std::fabs((x - cx) * s + (y - cy) * c); };
        hold("sharp", cx + s * sharp, cy + c * sharp, false, "The sharp area", [this, off, box](double x, double y) { pinned("sharp", off(x, y) / box[3] * 200); });
        hold("soft", cx + s * (sharp + soft), cy + c * (sharp + soft), false, "How far it goes over", [this, off, box, sharp](double x, double y) { pinned("soft", (off(x, y) - sharp) / box[3] * 100); });
        hold("turn", cx + c * box[2] / 4, cy - s * box[2] / 4, false, "The angle", [this, cx, cy](double x, double y) { pinned("angle", turned(x - cx, y - cy)); });
        hold("middle", cx, cy, true, "The middle", [this, box](double, double y) { pinned("y", (y - box[1]) / box[3] * 100); });
    } else if (t == "field") {
        const auto label = [&](const std::array<double, 2>& p, const char* key) { const auto q = at(p[0], p[1]); const std::string s = trimmed(n(key), 0) + " px"; const float w = measure(s, 11, 500) + 12; m_c->fillRoundRect({q.x + 14, q.y - 9, w, 18}, 9, C::badge); text(s, {q.x + 14, q.y - 9, w, 18}, 11, C::white, 500, 1); };
        const double x1 = box[0] + box[2] * n("x") / 100, y1 = box[1] + box[3] * n("y") / 100, x2 = box[0] + box[2] * n("x2") / 100, y2 = box[1] + box[3] * n("y2") / 100;
        dashes(at(x1, y1), at(x2, y2));
        label(middle("first", "x", "y", "The first pin"), "blur");
        label(middle("second", "x2", "y2", "The second pin"), "blur2");
    } else if (t == "path") {  // the longer, the faster
        const double cx = box[0] + box[2] / 2, cy = box[1] + box[3] / 2, angle = n("angle") * kPi / 180, long_ = std::min(box[2], box[3]) * (0.08 + n("speed") / 500 * 0.4), c = std::cos(angle), s = std::sin(angle), short_ = std::min(box[2], box[3]);
        line({at(cx - c * long_, cy + s * long_), at(cx + c * long_, cy - s * long_)});
        hold("way", cx + c * long_, cy - s * long_, false, "The way and the speed", [this, cx, cy, short_](double x, double y) { pinned("angle", turned(x - cx, y - cy)); pinned("speed", (std::hypot(x - cx, y - cy) / short_ - 0.08) / 0.4 * 500); });
    } else if (t == "lighting") {
        const std::string kind = m_form->find("kind") ? m_form->find("kind")->text : std::string();
        const double cx = box[0] + box[2] * n("x") / 100, cy = box[1] + box[3] * n("y") / 100, angle = n("angle") * kPi / 180, whole = std::hypot(box[2], box[3]) / 2, reach = kind == "infinite" ? whole * 0.3 : whole * n("size") / 100;
        const bool leans = kind != "point", far_ = kind != "infinite";
        if (far_) oval(cx, cy, reach, kind == "spot" ? reach * 0.55 : reach, angle);
        else line({at(cx, cy), at(cx + std::cos(angle) * reach, cy - std::sin(angle) * reach)});
        hold("reach", cx + std::cos(angle) * reach, cy - std::sin(angle) * reach, false, "Its reach and where it comes from", [this, cx, cy, whole, leans, far_](double x, double y) {
            if (far_) pinned("size", std::hypot(x - cx, y - cy) / whole * 100);
            if (leans) pinned("angle", turned(x - cx, y - cy));
        });
        if (far_) {  // and at its side, which is there when its end is off the window
            const double side = kind == "spot" ? 0.55 : 1.0;
            hold("side", cx + std::sin(angle) * reach * side, cy + std::cos(angle) * reach * side, false, "Its reach", [this, cx, cy, whole, side](double x, double y) { pinned("size", std::hypot(x - cx, y - cy) / side / whole * 100); });
        }
        middle("middle", "x", "y", "The light");
    } else if (m_form->find("x") && m_form->find("y")) middle("middle", "x", "y", "The middle");
    m_c->popClip();
}

}  // namespace foto

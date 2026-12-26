// FotoDraft 2027 - motion: things that open and close, controls under the pointer, the picture coming closer.
//
// The times, the distances and the curves are DraftUI's (Motion.h), the same as in every program. Nothing here holds
// anything up: what is opening can be clicked at once, where it will stand, and what the hand draws has no motion. With
// motion off in Windows everything is in its place from the first frame.
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

#include "Editor.h"

namespace foto {

float Editor::since(double born, float ms) {
    if (!m_motion || ms <= 0) return 1;
    const double t = std::clamp((m_clock - born) / ms, 0.0, 1.0);
    if (t < 1) m_again = true;
    return draftui::easeOut(static_cast<float>(t));
}

float Editor::fresh(const std::string& place, const std::string& what, float ms) {
    const auto [it, first] = m_shown.try_emplace(place, what, -1e9);  // what is there from the start does not come in
    if (it->second.first != what) it->second = {what, m_clock};
    return since(it->second.second, ms);
}

void Editor::lit(const Rect& r, float radius, const std::string& id, bool can) {
    const float g = can ? over(id) : 0;
    if (g <= 0) return;
    Color c = C::hoverFill;
    c.rgba = (c.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(std::lround(c.a() * g));
    m_c->fillRoundRect(r, radius, c);
}

Editor::Pressed::Pressed(Editor& e, const std::string& id, const Rect& r) {
    const float t = e.held(id);
    if (t <= 0) return;
    c = &e.m_painter.canvas();
    c->pushMoved({.about = r, .scale = 1 - (1 - draftui::motion::pressedScale(r.w, r.h)) * t});
}

void Editor::ghost(double left, float ms, const std::function<void()>& draw) {
    const float gone = since(left, ms);
    if (gone >= 1) return;
    const std::size_t hits = m_nextHits.size();
    m_painter.place(1 - gone, 0);
    m_ghost = true;
    draw();
    m_ghost = false;
    m_painter.place(1, 0);
    m_nextHits.erase(m_nextHits.begin() + static_cast<std::ptrdiff_t>(hits), m_nextHits.end());  // what is leaving cannot be clicked
}

// ---------------------------------------------------------------- lists
void Editor::scroll(float& at, float turns, float step) {
    // A wheel turns in whole steps and is smoothed; a touchpad sends its own small ones and is followed as it is.
    if (!m_motion || turns != std::round(turns)) {
        m_drift.erase(&at);
        at -= turns * step;
    } else {
        const auto [it, fresh] = m_drift.try_emplace(&at, at);
        it->second -= turns * step;
    }
    redraw();
}

// ---------------------------------------------------------------- the view
Editor::Spot Editor::goal() const {
    if (m_glide) return m_glide->to;
    const Doc& d = m_docs[m_at];
    return {d.zoom, d.x, d.y};
}

void Editor::goTo(const Spot& to, float ms) {
    Doc* d = doc();
    if (!d) return;
    if (!m_motion || ms <= 0) {
        m_glide.reset();
        d->zoom = to.zoom;
        d->x = to.x;
        d->y = to.y;
    } else m_glide = Glide{{d->zoom, d->x, d->y}, to, m_clock, ms};
    redraw();
}

void Editor::glide() {
    if (!m_glide) return;
    Doc* d = doc();
    if (!d) { m_glide.reset(); return; }
    const Glide g = *m_glide;
    const double t = std::clamp((m_clock - g.born) / g.ms, 0.0, 1.0), k = draftui::easeOut(static_cast<float>(t));
    // The zoom goes in equal ratios, and the corner follows it in a line: so the point under the pointer stands still.
    const double z = g.from.zoom * std::pow(g.to.zoom / g.from.zoom, k), dz = g.to.zoom - g.from.zoom;
    const double way = std::fabs(dz) > 1e-9 * g.from.zoom ? (z - g.from.zoom) / dz : k;
    d->zoom = z;
    d->x = g.from.x + (g.to.x - g.from.x) * way;
    d->y = g.from.y + (g.to.y - g.from.y) * way;
    if (t >= 1) land();
    redraw();
}

void Editor::land() {
    if (!m_glide) return;
    const Spot to = std::exchange(m_glide, std::nullopt)->to;
    if (Doc* d = doc()) { d->zoom = to.zoom; d->x = to.x; d->y = to.y; }
    redraw();
}

void Editor::settle() {
    m_clock += 1000;
    land();
    m_flow.finish();
    for (const auto& [at, to] : m_drift) *at = to;
    m_drift.clear();
    m_leaving.clear();
    m_formLeaving.reset();
    m_toastLeaving.clear();
}

}  // namespace foto

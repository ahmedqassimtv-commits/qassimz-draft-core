// FotoDraft 2027 - motion: things that open and close, controls under the pointer, the picture coming closer.
//
// Motion answers what was done and is over before the next thing is: 120 ms for a menu, 140 for a dialog, 160 for the
// zoom. It never holds anything up - what is opening can be clicked at once, where it will stand - and what the hand
// draws has none. With motion off in Windows everything is in its place from the first frame.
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
    return static_cast<float>(1 - (1 - t) * (1 - t) * (1 - t));
}

float Editor::glow(const std::string& id, bool on) {
    if (!m_motion) return on ? 1.0f : 0.0f;
    auto it = m_glow.find(id);
    if (it == m_glow.end()) {
        if (!on) return 0;
        it = m_glow.emplace(id, Glow{0, m_clock, true}).first;
    }
    Glow& g = it->second;
    if (g.on != on) { g.on = on; g.at = m_clock; }  // turned round: from where it had got to
    const double by = (m_clock - std::exchange(g.at, m_clock)) / (on ? 70 : 130);
    g.value = static_cast<float>(std::clamp(g.value + (on ? by : -by), 0.0, 1.0));
    if (!on && g.value <= 0) { m_glow.erase(it); return 0; }
    if (g.value < 1 || !on) m_again = true;
    return g.value;
}

void Editor::lit(const Rect& r, float radius, const std::string& id, bool can) {
    const float g = glow(id, can && hot(id));
    if (g <= 0) return;
    const bool down = can && m_held && m_held->id == id;
    m_c->fillRoundRect(r, radius, down ? Look::pressed : draftui::rgba(0xFFFFFF00u | static_cast<std::uint32_t>(std::lround(g * 5) * 4)));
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
    const double t = std::clamp((m_clock - g.born) / g.ms, 0.0, 1.0), k = 1 - (1 - t) * (1 - t) * (1 - t);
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
    m_glow.clear();
    m_leaving.clear();
    m_formLeaving.reset();
    m_toastLeaving.clear();
}

}  // namespace foto

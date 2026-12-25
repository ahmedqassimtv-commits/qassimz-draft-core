// FilmDraft Pro 2027 - what a control does under the pointer and under the finger. The times, the curves and how they are
// kept from one paint to the next are DraftUI's (Motion.h, Flow.h, Controls.h); here they are given to this program's
// controls, and it is decided what has to be painted for them.
#include "draftui/Controls.h"
#include "Editor.h"
#include "Style.h"

namespace fd {

void Editor::hoverGround(const std::string& id, const Rect& r, float radius, Color c, bool can) {
    const float t = can ? over(id) : 0;
    if (t <= 0) return;
    Color shown = T(c);
    shown.rgba = (shown.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(shown.a() * t));
    if (radius > 0) m_c->fillRoundRect(r, radius, shown);
    else m_c->fillRect(r, shown);
}

void Editor::chevron(const std::string& id, bool open, const Rect& r, const Ink& c) {
    const float t = m_flow.to(id + "/open", open ? 1.f : 0.f);
    if (t <= 0 || t >= 1) return icon(open ? "chevron-down" : "chevron-right", r, c);
    m_c->pushMoved({.about = r, .turn = 90 * t});
    icon("chevron-right", r, c);
    m_c->popMoved();
}

void Editor::switchMark(const std::string& id, const Rect& track, bool on, bool enabled) {
    const float t = m_flow.to(id + "/on", on ? 1.f : 0.f), close = enabled ? over(id) : 0;
    const Color rest = T(Ink(enabled ? C::textMuted : C::textOff, C::text, close)), full = T(enabled ? C::accent : C::textOff);
    draftui::drawSwitch(*m_c, track, t, enabled ? held(id) : 0, {T(C::bar), rest, full, T(enabled ? C::onAccent : C::control)});
}

Rect Editor::chosenPlace(const std::string& key, const Rect& in, const Rect& place) {
    const Rect at = m_flow.to(key, Rect{place.x - in.x, place.y - in.y, place.w, place.h});
    return {at.x + in.x, at.y + in.y, at.w, at.h};
}

Editor::Pressed::Pressed(Editor& e, const std::string& id, const Rect& r) {
    const float t = e.held(id);
    if (t <= 0) return;
    c = e.m_c;
    c->pushMoved({.about = r, .scale = 1 - (1 - motion::pressedScale(r.w, r.h)) * t});
}

bool Editor::flowing() {
    const auto now = Flow::Clock::now();
    // What was moving when it was last painted is painted once more when its time is over, or it stays a step short.
    const auto due = [now](Flow::Clock::time_point& until, auto& stale) {
        if (until == Flow::Clock::time_point{}) return false;
        if (now >= until) stale = true, until = {};
        return true;
    };
    bool floats = false, any = due(m_restMoves, m_restStale);
    any |= due(m_floatMoves, floats);
    for (std::size_t i = 0; i < m_groupMoves.size() && i < m_groupStale.size(); ++i) any |= due(m_groupMoves[i], m_groupStale[i]);
    return any;
}

// The pointer went from one control to another: the panels they are in are painted, and the whole window only when one of
// them is in none.
void Editor::hovered(const std::string& from, const std::string& to) {
    if (!m_surface.empty()) return m_host.invalidateMoving();  // in a window of its own, which is painted whole
    for (const std::string& id : {std::cref(from), std::cref(to)}) {
        if (id.empty()) continue;
        bool found = false;
        for (std::size_t i = 0; i < m_groupHits.size() && i < m_groupStale.size() && m_groupHits[i].to <= m_hits.size(); ++i)
            for (std::size_t k = m_groupHits[i].from; k < m_groupHits[i].to; ++k)
                if (m_hits[k].id == id) {
                    m_groupStale[i] = true;
                    found = true;
                    break;
                }
        if (!found) m_restStale = true;
    }
    m_host.invalidateMoving();
}

}  // namespace fd

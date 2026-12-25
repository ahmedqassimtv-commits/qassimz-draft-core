// FilmDraft Pro 2027 - what a control does under the pointer and under the finger. The times, the curves and how they are
// kept from one paint to the next are DraftUI's (Motion.h, Flow.h, Controls.h); here they are given to this program's
// controls, and it is decided what has to be painted for them.
#include "draftui/Controls.h"
#include "Editor.h"
#include "Style.h"

namespace fd {
using draftui::ControlInk;
using draftui::kFocusGap;
using draftui::kFocusLine;

void Editor::hoverGround(const std::string& id, const Rect& r, float radius, Color c, bool can) {
    const float t = can ? over(id) : 0;
    if (t <= 0) return;
    Color shown = T(c);
    shown.rgba = (shown.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(shown.a() * t));
    if (radius <= 0) return m_c->fillRect(r, shown);
    m_c->fillRoundRect(r, radius, shown);
    if (const float down = held(id); down > 0) {  // a small button answers the press in its own shape: its ground gets firmer
        Color firm = T(C::controlRaised);
        firm.rgba = (firm.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(firm.a() * down));
        m_c->fillRoundRect(r, radius, firm);
    }
}

void Editor::sliderMark(const std::string& id, float x0, float x1, float cy, double k, bool can, const std::function<Color(double)>& paint) {
    constexpr float kRing = 9, kOpen = 9;  // the ring across, and how far from its middle the line begins again
    const float kx = x0 + float(std::clamp(k, 0.0, 1.0)) * (x1 - x0), down = can ? held(id) : 0;
    const int pieces = paint ? std::max(1, int((x1 - x0) / 3)) : 1;
    for (int i = 0; i < pieces; ++i) {
        const float a = x0 + (x1 - x0) * float(i) / float(pieces), z = x0 + (x1 - x0) * float(i + 1) / float(pieces);
        const Color line = paint ? paint((i + 0.5) / pieces) : T(C::sliderTrack);
        for (const auto& [from, to] : {std::pair{a, std::min(z, kx - kOpen)}, std::pair{std::max(a, kx + kOpen), z}})
            if (to > from) m_c->fillRect({from, cy - 1, to - from, 2}, can ? line : Color{(line.rgba & 0xFFFFFF00u) | 0x60u});
    }
    const float across = kRing + 1.5f * down;  // a little larger in the hand
    m_c->strokeRoundRect({kx - across / 2, cy - across / 2, across, across}, across / 2, 2, T(can ? lit(id, C::textStrong, C::text) : Ink(C::textOff)));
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
    const Color rest = T(enabled ? Ink(ControlInk::ink, ControlInk::inkOver, close) : Ink(ControlInk::off)), full = T(enabled ? C::accent : ControlInk::off);
    draftui::drawSwitch(*m_c, track, t, enabled ? held(id) : 0, {T(ControlInk::field), rest, full, T(ControlInk::field)});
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

bool Editor::keyedKey(int vk, unsigned mods) {
    if (m_dialog->kind == "work" || m_dialog->kind == "palette" || m_dialog->kind == "shortcuts" || m_dialog->kind == "title-edit") return false;
    const auto takes = [this](std::size_t i) { return m_hits[i].down && !m_hits[i].container && (m_hits[i].gives || m_hits[i].cursor == Cursor::IBeam); };
    if (vk == KeyTab) {
        std::vector<std::size_t> stops;
        for (std::size_t i = m_dialogHits; i < m_hits.size(); ++i)
            if (takes(i)) stops.push_back(i);
        if (stops.empty()) return false;
        const std::string from = m_editId.empty() ? m_keyed : m_editId;
        const auto now = std::ranges::find_if(stops, [&](std::size_t i) { return m_hits[i].id == from; });
        const std::size_t n = stops.size(), at = std::size_t(now - stops.begin());
        const std::size_t next = now == stops.end() ? (mods & ModShift ? n - 1 : 0) : (at + (mods & ModShift ? n - 1 : 1)) % n;
        m_editId.clear();
        m_editText = nullptr;
        const Hit to = m_hits[stops[next]];  // copied: the handler repaints, which rebuilds the list
        m_keyed = to.id;
        if (to.cursor == Cursor::IBeam) to.down({to.r.right() - 4, to.r.y + to.r.h / 2, 0});  // a field is written in at once
        m_host.invalidate();
        return true;
    }
    if (m_keyed.empty() || !m_editId.empty() || (vk != KeySpace && vk != KeyEnter)) return false;
    for (std::size_t i = m_dialogHits; i < m_hits.size(); ++i)
        if (m_hits[i].id == m_keyed && takes(i)) {
            const Hit to = m_hits[i];
            to.down({to.r.x + to.r.w / 2, to.r.y + to.r.h / 2, 0});
            m_host.invalidate();
            return true;
        }
    return false;
}

void Editor::paintKeyed() {
    if (!m_dialog || m_keyed.empty() || m_keyed == m_editId) return;
    for (std::size_t i = m_dialogHits; i < m_nextHits.size(); ++i) {
        const Hit& h = m_nextHits[i];
        if (h.id != m_keyed) continue;
        constexpr float out = kFocusGap + kFocusLine;
        m_c->strokeRoundRect({h.r.x - out, h.r.y - out, h.r.w + 2 * out, h.r.h + 2 * out}, std::min(h.round, h.r.h / 2) + out, kFocusLine, focusColour());
        return;
    }
}

}  // namespace fd

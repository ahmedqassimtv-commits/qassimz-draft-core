// FilmDraft Pro 2027 - how near a monitor looks at its picture: the whole of it, or a part, up to four screen pixels for
// each of its own. While it is larger than the monitor two bars carry the view, and the Hand tool does; Ctrl and the wheel
// go nearer to what is under the pointer.
#include <algorithm>
#include <cmath>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
constexpr double kNear[] = {10, 25, 50, 75, 100, 150, 200, 400};
}

Rect Editor::lookRect(LookAt which, const Rect& room, double width, double height) {
    View& l = m_look[which];
    m_lookScale = m_c->scale().factor();
    width = std::max(1.0, width), height = std::max(1.0, height);
    const double fit = std::min(room.w / width, room.h / height), scale = l.percent <= 0 ? fit : l.percent / 100 / double(m_lookScale);
    const float w = float(width * scale), h = float(height * scale);
    // Carried no further than its own edge; smaller than the room, it stands in the middle.
    const float overX = std::max(0.f, (w - room.w) / 2), overY = std::max(0.f, (h - room.h) / 2);
    l.dx = std::clamp(l.dx, -overX, overX), l.dy = std::clamp(l.dy, -overY, overY);
    return {room.x + (room.w - w) / 2 + l.dx, room.y + (room.h - h) / 2 + l.dy, w, h};
}

void Editor::lookNearer(LookAt which, const Rect& room, const Rect& picture, float notches) {
    if (notches == 0 || picture.w < 1) return;
    View& l = m_look[which];
    const double px = picture.w, now = l.percent > 0 ? l.percent : 0;
    // From Fit the first step is to the next rung of the ladder above what is shown.
    const double width = which == LookSource ? std::max(1.0, m_src.w / double(std::max(0.01f, m_sourceQuality))) : std::max(1, m_seqW);
    const double shown = now > 0 ? now : px / width * double(m_lookScale) * 100;
    const double to = std::clamp(shown * std::pow(1.2, notches), 5.0, 800.0);
    const Mouse at = mouseIn(m_handlesMirrored);
    const float k = float(to / shown), cx = room.x + room.w / 2, cy = room.y + room.h / 2;
    // The place under the pointer keeps its place.
    l.dx = (at.x - cx) - (at.x - cx - l.dx) * k;
    l.dy = (at.y - cy) - (at.y - cy - l.dy) * k;
    l.percent = to;
    m_host.invalidate();
}

void Editor::lookBars(LookAt which, const Rect& room, const Rect& picture) {
    const char* names[] = {"pgm", "src", "ref"};
    for (const bool across : {true, false}) {
        const float all = across ? picture.w : picture.h, seen = across ? room.w : room.h;
        if (all <= seen + 0.5f) continue;
        const Rect track = across ? Rect{room.x, room.bottom() - 8, room.w - 8, 8} : Rect{room.right() - 8, room.y, 8, room.h - 8};
        const float length = across ? track.w : track.h, thumb = std::max(24.f, length * seen / all), run = length - thumb, over = all - seen;
        const float from = std::clamp(((across ? room.x - picture.x : room.y - picture.y)) / over, 0.f, 1.f) * run;
        const std::string id = std::string(names[which]) + (across ? ":across" : ":down");
        const Rect knob = across ? Rect{track.x + from, track.y + 2, thumb, 4} : Rect{track.x + 2, track.y + from, 4, thumb};
        m_c->fillRoundRect(across ? Rect{track.x, track.y + 1, track.w, 6} : Rect{track.x + 1, track.y, 6, track.h}, 3, rgba(0x00000080));
        m_c->fillRoundRect(knob, 2, hot(id) ? T(C::text) : rgba(0xFFFFFF99));
        hit(track, id, Cursor::Arrow).down = [this, which, across, over, run, from, thumb, track](const Mouse& m) {
            const float at = (across ? m.x - track.x : m.y - track.y), hold = at >= from && at <= from + thumb ? at - from : thumb / 2;
            const auto go = [this, which, across, over, run, hold, track](const Mouse& mm) {
                const float part = run <= 0 ? 0 : std::clamp(((across ? mm.x - track.x : mm.y - track.y) - hold) / run, 0.f, 1.f);
                (across ? m_look[which].dx : m_look[which].dy) = over / 2 - part * over;
            };
            startDrag(go, nullptr, Cursor::Arrow);
            go(m);
        };
    }
}

void Editor::lookChip(LookAt which, const std::string& id, const Rect& r) {
    dropdown(id, r, lookLabel(m_look[which]), [this, which, r] {
        std::vector<MenuItem> items;
        const auto row = [&](const std::string& label, double percent) {
            MenuItem it;
            it.label = label;
            it.command = std::to_string(percent);
            it.checked = std::fabs(m_look[which].percent - percent) < 0.5;
            items.push_back(std::move(it));
        };
        row("Fit", 0);
        for (const double p : kNear) row(std::to_string(int(p)) + "%", p);
        const std::string chosen = menu(items, r.x, r.bottom() + 2);
        if (chosen.empty()) return;
        m_look[which] = {std::stod(chosen), 0, 0};
        m_host.invalidate();
    });
}

}  // namespace fd

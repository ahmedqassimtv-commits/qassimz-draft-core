#pragma once
// DraftUI - the windows a program opens over itself (Preferences, a colour, a question), the same in every program: where
// one stands, how it goes with the hand that holds its title, and how it goes when it is closed.
#include <algorithm>
#include <cmath>

#include "draftui/Canvas.h"
#include "draftui/Flow.h"
#include "draftui/Motion.h"
#include "draftui/Scale.h"

namespace draftui {

// How far a window was pulled from the middle. In a mirrored layout everything here counts from the right, the pointer that
// is handed in too, so left stays left in the hand and nothing is turned round by the program.
struct WindowPlace {
    static constexpr float kTitle = 40, kReach = 90;  // the height it is held by, and how much of it always stays in reach

    float dx = 0, dy = 0;

    // Where it stands in a program window of `w` by `h`, on whole pixels.
    Rect stand(float w, float h, float width, float height) {
        const float midX = (w - width) / 2, midY = (h - height) / 2;
        dx = std::clamp(dx, kReach - width - midX, std::max(kReach - width - midX, w - kReach - midX));
        dy = std::clamp(dy, -midY, std::max(-midY, h - kTitle - 1 - midY));
        return {std::round(midX + dx), std::round(midY + dy), width, height};
    }
    static Rect title(const Rect& window) { return {window.x, window.y, window.w, kTitle}; }

    // Held at (x, y): ask for this at the press, and for `to` with the pointer from then on.
    struct Grip;
    Grip grip(float x, float y) const;
};
struct WindowPlace::Grip {
    WindowPlace from;
    float x = 0, y = 0;
    WindowPlace to(float px, float py) const { return {from.dx + px - x, from.dy + py - y}; }
};
inline WindowPlace::Grip WindowPlace::grip(float x, float y) const { return {*this, x, y}; }

// A window that was closed, on its way out: a picture of it, a little smaller and fainter with every paint. One for each
// place a window can be closed in: alone, or over another one that stays.
class WindowLeaves {
public:
    // Before the first paint without it: takes what the last paint shows of it. With motion off it is simply gone.
    void from(Canvas& c, const Rect& window) {
        m_at = !reducedMotion() && window.w > 0 && c.keep(window) ? window : Rect{};
        m_since = Flow::Clock::now();
    }
    // Draws it as far as it has gone. False when there is nothing more of it; while true, another paint is needed.
    bool paint(Canvas& c) {
        if (m_at.w <= 0) return false;
        const float gone = easeOut(progress(m_since, motion::closeMs));
        if (gone >= 1) return stop(), false;
        c.pushMoved({.about = m_at, .scale = 1 - 0.02f * gone, .opacity = 1 - gone});
        c.drawKept(m_at);
        c.popMoved();
        return true;
    }
    void stop() { m_at = {}; }
    bool going() const { return m_at.w > 0; }

private:
    Rect m_at{};
    Flow::Clock::time_point m_since{};
};

}  // namespace draftui

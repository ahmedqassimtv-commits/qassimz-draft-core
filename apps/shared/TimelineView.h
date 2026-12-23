// The stretch of time a timeline shows, and how it gets to the next one - for every program with a timeline.
//
// A zoom or a scroll sets where the view should be; what is on screen closes a fixed share of the distance in every
// stretch of time. So a second press in the middle of the first carries on from where the picture is, never jumps, and
// the same press takes the same time at 60 Hz and at 240 Hz. A hand on a scroll bar does not go through here: it moves
// the view itself.
//
// What is eased is seconds per pixel, not pixels per second. The scroll that keeps one moment under the pointer is a
// straight line in seconds per pixel, so easing both by the same share keeps that moment still for the whole zoom.
#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>

namespace timeline {

struct View {
    double perPixel = 1.0 / 16, scroll = 0;  // seconds in one pixel, and the time at the left edge
};

class Travel {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr double kSettleMs = 50;  // 63 % of the way in 50 ms, all of it to the eye in 250

    void go(const View& to, Clock::time_point now) {
        if (!m_on) m_last = now;
        m_to = to;
        m_on = true;
    }
    void stop() { m_on = false; }
    bool on() const { return m_on; }
    const View& to() const { return m_to; }

    // What to show now, coming from `from`. Arrived when the rest is under a tenth of a pixel over `width` pixels.
    View step(const View& from, Clock::time_point now, double width, bool atOnce = false) {
        if (!m_on) return from;
        const double ms = std::chrono::duration<double, std::milli>(now - m_last).count();
        m_last = now;
        const double k = atOnce ? 1 : 1 - std::exp(-ms / kSettleMs);
        const View v{from.perPixel + (m_to.perPixel - from.perPixel) * k, from.scroll + (m_to.scroll - from.scroll) * k};
        const double left = std::fabs(m_to.scroll - v.scroll) / m_to.perPixel, right = std::fabs(m_to.perPixel - v.perPixel) * width / m_to.perPixel;
        if (left + right > 0.1) return v;
        m_on = false;
        return m_to;
    }

private:
    View m_to;
    Clock::time_point m_last{};
    bool m_on = false;
};

// How fast the view moves by itself while something is dragged to its edge: nothing inside it, and faster the further
// the hand goes past it. `x` against [left, right], in pixels a second.
inline double edgeSpeed(float x, float left, float right) {
    constexpr float kIn = 16;  // it starts a little before the edge, so a full-screen window has room to ask for it
    const float over = x > right - kIn ? x - (right - kIn) : x < left + kIn ? x - (left + kIn) : 0;
    const double a = std::min(1.0, std::fabs(double(over)) / 90);
    return (over < 0 ? -1 : 1) * (over == 0 ? 0 : 120 + 2200 * a * a);
}

}  // namespace timeline

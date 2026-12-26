#pragma once
// DraftUI - lists that are longer than their room, the same in every program: how the wheel takes them along, and where
// they stop.
//
//     m_scroll = withinList(m_scroll, length, room.h);      // first, and only then anything of the list is drawn
//     float y = room.y - m_scroll;
//
// A list that is held to its end after it was drawn is seen past it for as long as the wheel goes on, and comes back. When
// its length is only known once it has been drawn, the length of the last paint is held to, and it is painted again when
// the length turned out to be another one.
#include <algorithm>
#include <cmath>
#include <utility>

namespace draftui {

// Where a list that is `length` long can be, seen through a room of `room`.
inline float withinList(float at, float length, float room) { return std::clamp(at, 0.0f, std::max(0.0f, length - room)); }

// What the wheel still has to give. A notch of a mouse is handed out over the next frames, most of it at once and the rest
// more and more slowly; a touchpad sends its own small parts of one and is followed as it is.
class WheelGlide {
public:
    static constexpr double kSettles = 0.06;  // seconds in which about two thirds of what is left are given

    // The wheel turned by `notches`. The answer is what is given at once: all of it from a touchpad, nothing from a mouse.
    float turn(float notches) {
        if (m_left * notches < 0) m_left = 0;  // the other way: what was left of this way is let go
        if (notches != std::round(notches)) return notches + std::exchange(m_left, 0.0f);
        m_left += notches;
        return 0;
    }
    // The part of it for the `seconds` that have gone by since the last one.
    float step(double seconds) {
        float now = m_left * static_cast<float>(1 - std::exp(-std::max(0.0, seconds) / kSettles));
        if (std::fabs(m_left - now) < 0.01f) now = m_left;
        m_left -= now;
        return now;
    }
    void stop() { m_left = 0; }
    bool moving() const { return m_left != 0; }

private:
    float m_left = 0;
};

}  // namespace draftui

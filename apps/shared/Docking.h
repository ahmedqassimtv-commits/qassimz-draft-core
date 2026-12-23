// Moving panels about, for every program: the shape of the place a panel would land in, and how the panels travel to
// their new places. The engine decides which place that is (workspace.dropTarget); this draws and times it.
//
// Nothing boxes the picture in while a panel is carried. The place itself lights up softly in its own shape - a side is
// the wedge whose corners meet the other sides', the middle is an inset sheet, the tab row is the row - and slides from
// one place to the next as the pointer moves. On release every panel glides from where it was to where it now belongs.
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <string>
#include <string_view>

#include "draftui/Canvas.h"

namespace docking {
using draftui::Rect;
using Clock = std::chrono::steady_clock;
using Point = draftui::Canvas::Point;
using Quad = std::array<Point, 4>;  // top left, top right, bottom right, bottom left

inline constexpr float kSlideMs = 110, kGlideMs = 220;

inline float ease(Clock::time_point from, Clock::time_point now, float ms) {
    if (ms <= 0) return 1;
    const float t = std::clamp(std::chrono::duration<float, std::milli>(now - from).count() / ms, 0.f, 1.f), u = 1 - t;
    return 1 - u * u * u;
}
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline Rect mix(const Rect& a, const Rect& b, float t) { return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.w, b.w, t), mix(a.h, b.h, t)}; }

// The shape of a place in the group `r`. `reach` is how deep a side goes into the group (the engine's own share).
inline Quad place(std::string_view zone, const Rect& r, float reachX, float reachY) {
    const float l = r.x, t = r.y, R = r.x + r.w, B = r.y + r.h;
    const float ex = std::min(reachX, r.w / 2), ey = std::min(reachY, r.h / 2);
    if (zone == "left") return {{{l, t}, {l + ex, t + ey}, {l + ex, B - ey}, {l, B}}};
    if (zone == "right") return {{{R - ex, t + ey}, {R, t}, {R, B}, {R - ex, B - ey}}};
    if (zone == "top") return {{{l, t}, {R, t}, {R - ex, t + ey}, {l + ex, t + ey}}};
    if (zone == "bottom") return {{{l + ex, B - ey}, {R - ex, B - ey}, {R, B}, {l, B}}};
    if (zone == "center") return {{{l + ex, t + ey}, {R - ex, t + ey}, {R - ex, B - ey}, {l + ex, B - ey}}};
    return {{{l, t}, {R, t}, {R, B}, {l, B}}};  // the tab row, or a whole side of the window
}

// The lit place: it slides from the last one to this one, and fades in the first time.
class Light {
public:
    void show(const Quad& to, Clock::time_point now) {
        if (m_on && same(to, m_to)) return;
        m_from = m_on ? shape(now) : to;
        m_to = to;
        if (!m_on) m_born = now;
        m_since = now;
        m_on = true;
    }
    void hide() { m_on = false; }
    bool on() const { return m_on; }
    bool moving(Clock::time_point now) const { return m_on && ease(m_since, now, kSlideMs) < 1; }
    Quad shape(Clock::time_point now) const {
        const float t = ease(m_since, now, kSlideMs);
        Quad q;
        for (std::size_t i = 0; i < 4; ++i) q[i] = {mix(m_from[i].x, m_to[i].x, t), mix(m_from[i].y, m_to[i].y, t)};
        return q;
    }
    float strength(Clock::time_point now) const { return m_on ? ease(m_born, now, kSlideMs) : 0; }

private:
    static bool same(const Quad& a, const Quad& b) {
        for (std::size_t i = 0; i < 4; ++i)
            if (std::fabs(a[i].x - b[i].x) > 0.5f || std::fabs(a[i].y - b[i].y) > 0.5f) return false;
        return true;
    }
    Quad m_from{}, m_to{};
    Clock::time_point m_since{}, m_born{};
    bool m_on = false;
};

// Where each group is drawn while the layout settles. A group is known by a panel it shows, so it keeps travelling
// from its old place even though the engine has given it a new path in the layout.
class Glide {
public:
    // The rectangle to draw `panel`'s group in now. `follow` is true while the person's own hand is moving a divider or
    // the window's edge: the group then goes with the hand and nothing trails behind it.
    Rect at(const std::string& panel, const Rect& target, Clock::time_point now, bool follow) {
        auto [it, fresh] = m_known.try_emplace(panel, Track{target, target, now - std::chrono::seconds(1)});
        Track& k = it->second;
        if (follow || fresh) {
            k = {target, target, now - std::chrono::seconds(1)};
            return target;
        }
        if (differs(k.to, target)) k = {mix(k.from, k.to, ease(k.since, now, kGlideMs)), target, now};
        return mix(k.from, k.to, ease(k.since, now, kGlideMs));
    }
    bool moving(Clock::time_point now) const {
        return std::any_of(m_known.begin(), m_known.end(), [now](const auto& p) { return ease(p.second.since, now, kGlideMs) < 1; });
    }
    void forget() { m_known.clear(); }  // another workspace: it appears, it does not fly in

private:
    struct Track { Rect from, to; Clock::time_point since; };
    static bool differs(const Rect& a, const Rect& b) {
        return std::fabs(a.x - b.x) > 0.5f || std::fabs(a.y - b.y) > 0.5f || std::fabs(a.w - b.w) > 0.5f || std::fabs(a.h - b.h) > 0.5f;
    }
    std::map<std::string, Track> m_known;
};

}  // namespace docking

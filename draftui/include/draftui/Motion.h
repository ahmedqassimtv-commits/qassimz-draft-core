#pragma once
// DraftUI - how long a change takes and how it settles, in one place for every program. The times and curves
// are the design data's (DesignTokens.h); a program never spells a duration of its own.
#include <algorithm>
#include <chrono>

#include "draftui/DesignTokens.h"

namespace draftui {

namespace motion {
// What each kind of change takes, as the open Spectrum 2 components do it (design/spectrum-design-data/README.md).
constexpr float hoverMs = 150.0f;   // a control's colours, its mark, its size under the finger; an arrow that turns
constexpr float slideMs = 200.0f;   // the line under a tab, the ground under the chosen one of several
constexpr float overlayMs = 200.0f; // a tooltip or a menu coming in, and how far it comes
constexpr float overlayRise = design::spacing75;
constexpr float openMs = 250.0f;    // a dialog coming in
constexpr float openRise = design::spacing350;
constexpr float closeMs = 130.0f;   // and going
// Pressed, a control goes two pixels back into the screen: a small one shrinks more than a wide one.
constexpr float pressDepth = 2.0f;
inline float pressedScale(float width, float height) {
    const float eye = std::max({height, width / 3.0f, 24.0f});
    return eye / (eye + pressDepth);
}
}  // namespace motion

// Windows' "show animations" setting. DRAFTUI_REDUCED_MOTION (or FilmDraft's older FILMDRAFT_REDUCED_MOTION) set to 1
// turns motion off for one run, and set to 0 turns it on whatever Windows says.
bool reducedMotion();
// The program's own choice, over Windows' setting and under the variable.
void reduceMotion(bool less);

// How far along a curve is when `t` of its time has gone: the curve starts at (0,0), ends at (1,1) and bends towards its
// two handles. x only grows with s, so halving the stretch it can lie in finds it.
inline float along(const design::Curve& c, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const auto at = [](float a, float b, float s) {
        const float u = 1.0f - s;
        return 3.0f * u * u * s * a + 3.0f * u * s * s * b + s * s * s;
    };
    float from = 0.0f, to = 1.0f;
    for (int i = 0; i < 16; ++i) {
        const float s = (from + to) / 2;
        (at(c.x1, c.x2, s) < t ? from : to) = s;
    }
    const float s = (from + to) / 2;
    return t <= 0.0f ? 0.0f : t >= 1.0f ? 1.0f : at(c.y1, c.y2, s);
}
// What comes in or goes out: fast at the start, settling at the end. What moves from one place to another: both.
inline float easeOut(float t) { return along(design::easeOut, t); }
inline float easeInOut(float t) { return along(design::easeInOut, t); }

// How far a change of `ms` has come, 0 at the start and 1 at the end; with motion off it is over at once.
inline float progress(std::chrono::steady_clock::time_point start, float ms) {
    if (ms <= 0.0f || reducedMotion()) return 1.0f;
    const auto now = std::chrono::steady_clock::now();
    if (now <= start) return 0.0f;
    const double elapsed = std::chrono::duration<double, std::milli>(now - start).count();
    return float(std::clamp(elapsed / double(ms), 0.0, 1.0));
}

}  // namespace draftui

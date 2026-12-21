// Motion: the program's one place for how long a change takes and how it settles. The design tokens carry no timing
// (md_tokens.json has no duration, easing or animation values), so these are the numbers the product owner agreed to
// start from, kept here so they are easy to change in one place and are never scattered through the drawing code.
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace fd {

namespace motion {
// Press is instant: a press has to feel like the finger, not like a transition.
constexpr float pressMs = 0.0f;
constexpr float hoverMs = 90.0f;
constexpr float openMs = 160.0f;   // a panel or a dialog opening
constexpr float closeMs = 160.0f;  // and closing: the same 160 settles better than a jump on this screen
}  // namespace motion

// Windows' "show animations" setting, and FILMDRAFT_REDUCED_MOTION=1 for a test or a person who wants none.
bool reducedMotion();

// A standard ease-out: fast at the start, settling at the end.
inline float easeOut(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

// How far a change of `ms` has come, 0 at the start and 1 at the end. Reduced motion - and a zero duration - finish
// at once, so nothing animates for a person who asked for no animation.
inline float progress(std::chrono::steady_clock::time_point start, float ms) {
    if (ms <= 0.0f || reducedMotion()) return 1.0f;
    const auto now = std::chrono::steady_clock::now();
    if (now <= start) return 0.0f;
    const double elapsed = std::chrono::duration<double, std::milli>(now - start).count();
    return float(std::clamp(elapsed / double(ms), 0.0, 1.0));
}

}  // namespace fd

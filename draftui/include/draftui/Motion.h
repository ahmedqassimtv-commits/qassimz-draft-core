#pragma once
// DraftUI - how long a change takes and how it settles, in one place for every program. The design file has no timing
// values, so these are the owner's numbers; a program never spells a duration of its own.
#include <algorithm>
#include <chrono>

namespace draftui {

namespace motion {
constexpr float pressMs = 0.0f;    // a press is the finger, not a transition
constexpr float hoverMs = 90.0f;
constexpr float openMs = 160.0f;   // a panel or a dialog opening
constexpr float closeMs = 160.0f;  // and closing
}  // namespace motion

// Windows' "show animations" setting. DRAFTUI_REDUCED_MOTION (or FilmDraft's older FILMDRAFT_REDUCED_MOTION) set to 1
// turns motion off for one run, and set to 0 turns it on whatever Windows says.
bool reducedMotion();

// Fast at the start, settling at the end.
inline float easeOut(float t) {
    const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

// How far a change of `ms` has come, 0 at the start and 1 at the end; with motion off it is over at once.
inline float progress(std::chrono::steady_clock::time_point start, float ms) {
    if (ms <= 0.0f || reducedMotion()) return 1.0f;
    const auto now = std::chrono::steady_clock::now();
    if (now <= start) return 0.0f;
    const double elapsed = std::chrono::duration<double, std::milli>(now - start).count();
    return float(std::clamp(elapsed / double(ms), 0.0, 1.0));
}

}  // namespace draftui

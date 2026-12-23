// How a timeline's view travels (apps/shared/TimelineView.h): the moment under the pointer stays there for the whole
// zoom, the frame rate does not change how long it takes, and a second press carries on without a jump.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>

#include "../apps/shared/TimelineView.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define VTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define VCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
using Clock = timeline::Travel::Clock;
Clock::time_point at(double ms) { return Clock::time_point{} + std::chrono::microseconds(std::llround(ms * 1000)); }
}  // namespace

VTEST(timeline_zoom_keeps_the_moment_under_the_pointer_still) {
    timeline::Travel t;
    timeline::View v{1.0 / 16, 10};
    const double x = 300, moment = v.scroll + x * v.perPixel;
    const double goal = 1.0 / 400;
    t.go({goal, moment - x * goal}, at(0));
    int frames = 0;
    double before = v.perPixel, worst = 0;
    while (t.on() && frames < 200) {
        v = t.step(v, at(++frames * 16.0), 1000);
        worst = std::max(worst, std::fabs((moment - v.scroll) / v.perPixel - x));
        VCHECK(v.perPixel <= before);
        before = v.perPixel;
    }
    VCHECK(worst < 1e-6);
    VCHECK(!t.on() && v.perPixel == goal && frames * 16 < 900);
}

VTEST(timeline_travel_takes_the_same_time_at_any_frame_rate_and_can_be_redirected) {
    const auto after = [](double ms, double frame) {
        timeline::Travel t;
        timeline::View v{1, 0};
        t.go({1, 1000}, at(0));
        for (double now = frame; now <= ms + 1e-6; now += frame) v = t.step(v, at(now), 1000);
        return v.scroll;
    };
    VCHECK(std::fabs(after(100, 20) - after(100, 4)) < 0.5 && after(100, 20) > 800 && after(100, 20) < 900);
    timeline::Travel t;
    timeline::View v{1, 0};
    t.go({1, 100}, at(0));
    v = t.step(v, at(40), 1000);
    const double mid = v.scroll;
    t.go({1, 0}, at(41));  // turned back half way: it leaves from where it is
    v = t.step(v, at(48), 1000);
    VCHECK(mid > 40 && v.scroll < mid && v.scroll > mid * 0.7);
    v = t.step(v, at(49), 1000, true);  // no motion wanted: there at once
    VCHECK(!t.on() && v.scroll == 0);
}

VTEST(timeline_edge_scroll_grows_with_the_reach) {
    VCHECK(timeline::edgeSpeed(500, 100, 900) == 0);
    const double a = timeline::edgeSpeed(890, 100, 900), b = timeline::edgeSpeed(960, 100, 900);
    VCHECK(a > 0 && b > a * 3 && timeline::edgeSpeed(100, 100, 900) < 0);
}

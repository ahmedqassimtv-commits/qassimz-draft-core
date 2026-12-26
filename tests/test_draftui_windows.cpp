// DraftUI - what every program's lists and windows have in common: where a list stops and how the wheel takes it along
// (Scrolling.h), how a window goes with the hand that holds its title (Windows.h).
#include <cmath>
#include <functional>

#include "draftui/Scrolling.h"
#include "draftui/Windows.h"

using namespace draftui;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DUTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DUCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
bool near(double a, double b) { return std::fabs(a - b) < 1e-3; }
}  // namespace

DUTEST(draftui_a_list_stops_at_both_ends) {
    DUCHECK(withinList(-5, 100, 40) == 0 && withinList(30, 100, 40) == 30 && withinList(90, 100, 40) == 60);
    DUCHECK(withinList(10, 30, 40) == 0);  // all of it is seen: there is nowhere to go
}

DUTEST(draftui_a_notch_is_handed_out_and_a_touchpad_is_followed) {
    WheelGlide wheel;
    DUCHECK(!wheel.moving() && wheel.step(1) == 0);
    DUCHECK(wheel.turn(-1) == 0 && wheel.moving());
    float given = 0, last = 1e9f;
    int frames = 0;
    for (; wheel.moving() && frames < 1000; ++frames) {
        const float now = wheel.step(1.0 / 60);
        DUCHECK(now < 0 && (std::fabs(now) <= last || !wheel.moving()));  // each part smaller than the one before
        last = std::fabs(now);
        given += now;
    }
    DUCHECK(near(given, -1) && frames > 5 && frames < 60);  // all of it, and nothing more
    // Two notches add up; one the other way begins anew.
    wheel.turn(2), wheel.turn(1);
    DUCHECK(near(wheel.step(100), 3) && !wheel.moving());
    wheel.turn(3), wheel.turn(-1);
    DUCHECK(near(wheel.step(100), -1));
    // Parts of a notch come from a touchpad: with the finger, at once.
    DUCHECK(near(wheel.turn(0.25f), 0.25) && !wheel.moving());
}

DUTEST(draftui_a_window_goes_with_the_hand_and_stays_in_reach) {
    WindowPlace place;
    const Rect middle = place.stand(1440, 900, 400, 300);
    DUCHECK(middle == (Rect{520, 300, 400, 300}));
    const auto grip = place.grip(600, 310);
    place = grip.to(720, 350);
    Rect at = place.stand(1440, 900, 400, 300);
    DUCHECK(near(at.x - middle.x, 120) && near(at.y - middle.y, 40));
    place = grip.to(500, 310);  // from where it was taken, not from where it is now
    at = place.stand(1440, 900, 400, 300);
    DUCHECK(near(at.x - middle.x, -100) && near(at.y, middle.y));
    for (const auto& [x, y] : {std::pair{-9000.f, -9000.f}, std::pair{9000.f, 9000.f}}) {
        place = grip.to(x, y);
        at = place.stand(1440, 900, 400, 300);
        DUCHECK(at.right() >= WindowPlace::kReach && at.x <= 1440 - WindowPlace::kReach);
        DUCHECK(at.y >= 0 && at.y + WindowPlace::kTitle <= 900);
    }
    // A window larger than the program's own: its title is still there to be held.
    WindowPlace large;
    DUCHECK(large.stand(300, 200, 800, 600).y >= -200 && large.stand(300, 200, 800, 600).w == 800);
}

// The motion of moving panels (apps/shared/Docking.h): the lit place slides, the panels glide, and nothing trails
// behind a hand that is resizing.
#include <chrono>
#include <cmath>
#include <functional>
#include <string>

#include "../apps/shared/Docking.h"
#include "draftui/Flow.h"
#include "draftui/Controls.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using docking::Clock;
using docking::Rect;
using std::chrono::milliseconds;

DTEST(docking_places_tile_the_group) {
    // the four sides and the middle meet without a hole and without overlapping: their areas add up to the group's
    const Rect r{100, 50, 400, 300};
    double sum = 0;
    for (const char* z : {"left", "right", "top", "bottom", "center"}) {
        const auto q = docking::place(z, r, 120, 90);
        double a = 0;
        for (std::size_t i = 0; i < 4; ++i) a += double(q[i].x) * q[(i + 1) % 4].y - double(q[(i + 1) % 4].x) * q[i].y;
        DCHECK(a > 0);
        sum += a / 2;
    }
    DCHECK(std::fabs(sum - 400.0 * 300.0) < 1);
}

DTEST(docking_panels_glide_to_their_new_place_and_stop) {
    docking::Glide g;
    const auto t0 = Clock::now();
    const Rect a{0, 0, 100, 100}, b{200, 0, 300, 100};
    DCHECK(g.at("effects", a, t0, false).x == 0);  // the first time it is simply there
    DCHECK(!g.moving(t0));
    DCHECK(g.at("effects", b, t0, false).x == 0 && g.moving(t0));
    float last = 0;
    for (int ms = 20; ms <= 220; ms += 20) {
        const float x = g.at("effects", b, t0 + milliseconds(ms), false).x;
        DCHECK(x >= last && x <= 200);
        last = x;
    }
    DCHECK(last == 200 && !g.moving(t0 + milliseconds(221)));
    // turned back half way: it leaves from where it is, not from where it was going
    (void)g.at("effects", a, t0 + milliseconds(300), false);
    const float mid = g.at("effects", a, t0 + milliseconds(340), false).x;
    DCHECK(mid > 0 && mid < 200);
    DCHECK(std::fabs(g.at("effects", b, t0 + milliseconds(340), false).x - mid) < 0.01f);
    // a divider under the person's hand is followed exactly
    DCHECK(g.at("effects", a, t0 + milliseconds(350), true).x == 0 && !g.moving(t0 + milliseconds(350)));
}

DTEST(docking_light_slides_between_places) {
    docking::Light l;
    const auto t0 = Clock::now();
    const Rect r{0, 0, 400, 300};
    l.show(docking::place("left", r, 100, 90), t0);
    DCHECK(l.on() && l.strength(t0) == 0 && l.strength(t0 + milliseconds(120)) == 1);
    const auto right = docking::place("right", r, 100, 90);
    l.show(right, t0 + milliseconds(200));
    const auto mid = l.shape(t0 + milliseconds(230));
    DCHECK(mid[0].x > 0 && mid[0].x < right[0].x);
    DCHECK(l.shape(t0 + milliseconds(320))[0].x == right[0].x && !l.moving(t0 + milliseconds(320)));
    l.hide();
    DCHECK(!l.on() && l.strength(t0 + milliseconds(330)) == 0);
}

// What a control is asked to be is reached in its time, from wherever it had got to, and nothing moves the first time it is
// seen.
DTEST(motion_a_change_is_reached_from_where_the_last_one_was) {
    if (draftui::reducedMotion()) return;
    draftui::Flow f;
    const auto t0 = draftui::Flow::Clock::now();
    f.begin(t0);
    f.mark();
    DCHECK(f.to("a", 1.0f) == 1.0f && !f.moving());  // new: it is there
    f.begin(t0 + milliseconds(10));
    DCHECK(f.to("a", 0.0f) == 1.0f && f.moving());
    f.begin(t0 + milliseconds(85));
    const float half = f.to("a", 0.0f);
    DCHECK(half > 0.1f && half < 0.9f);
    DCHECK(std::fabs(f.to("a", 1.0f) - half) < 1e-5f);  // a change of mind turns round where it is
    f.begin(t0 + milliseconds(100));
    DCHECK(f.to("a", 1.0f) >= half && f.to("a", 1.0f) < 1.0f);
    f.begin(t0 + milliseconds(300));
    f.mark();
    DCHECK(f.to("a", 1.0f) == 1.0f && f.until() == draftui::Flow::Clock::time_point{});
    DCHECK(f.in("menu", 0, 1, 200) == 0.0f && f.moving());
    f.finish();
    DCHECK(f.in("menu", 0, 1, 200) == 1.0f);
    f.forget("menu");
    DCHECK(f.in("menu", 0, 1, 200) == 0.0f);
    // colours end exactly on what was asked for
    f.begin(t0 + milliseconds(400));
    (void)f.to("c", draftui::rgb(0x102030));
    f.begin(t0 + milliseconds(410));
    (void)f.to("c", draftui::rgba(0xF0A34A80));
    f.begin(t0 + milliseconds(700));
    DCHECK(f.to("c", draftui::rgba(0xF0A34A80)) == draftui::rgba(0xF0A34A80));
    DCHECK(draftui::blend(draftui::rgb(0), draftui::rgb(0xFFFFFF), 0.5f) == draftui::rgb(0x808080));
}

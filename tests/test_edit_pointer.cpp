// The timeline's pointer (apps/shared/EditPointer.h): what a press would do at every place on a clip, and pictures
// that are sharp, readable on any clip colour and centred on the point they act on.
#include <functional>
#include <map>
#include <set>
#include <string>

#include "../apps/shared/EditPointer.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using pointer::Edit;
using pointer::Place;

namespace {
Place clip(float x, bool left = true, bool right = true, float from = 100, float to = 300) { return {x, true, from, to, left, right}; }
}  // namespace

PTEST(edit_pointer_selection_trims_and_ctrl_ripples) {
    PCHECK(pointer::pointerAt("select", 0, clip(200)) == Edit::Move);
    PCHECK(pointer::pointerAt("select", 0, clip(104)) == Edit::TrimIn);
    PCHECK(pointer::pointerAt("select", 0, clip(296)) == Edit::TrimOut);
    PCHECK(pointer::pointerAt("select", pointer::Ctrl, clip(105)) == Edit::RippleIn);
    PCHECK(pointer::pointerAt("select", pointer::Ctrl, clip(295)) == Edit::RippleOut);
    PCHECK(pointer::pointerAt("select", pointer::Ctrl, clip(100.5f)) == Edit::Roll);
    PCHECK(pointer::pointerAt("select", pointer::Ctrl, clip(100.5f, false)) == Edit::RippleIn);  // nothing to roll against
    PCHECK(pointer::pointerAt("select", pointer::Alt, clip(200)) == Edit::Copy);
    PCHECK(pointer::pointerAt("select", 0, Place{}) == Edit::None);
}

PTEST(edit_pointer_each_tool_has_its_own_edit) {
    PCHECK(pointer::pointerAt("ripple", 0, clip(104)) == Edit::RippleIn);
    PCHECK(pointer::pointerAt("ripple", pointer::Ctrl, clip(104)) == Edit::TrimIn);
    PCHECK(pointer::pointerAt("roll", 0, clip(296)) == Edit::Roll);
    PCHECK(pointer::pointerAt("roll", 0, clip(296, true, false)) == Edit::TrimOut);
    PCHECK(pointer::pointerAt("stretch", 0, clip(296)) == Edit::StretchOut);
    PCHECK(pointer::pointerAt("slip", 0, clip(101)) == Edit::Slip);
    PCHECK(pointer::pointerAt("slide", 0, clip(200)) == Edit::Slide);
    PCHECK(pointer::pointerAt("blade", 0, clip(101)) == Edit::Cut);
    PCHECK(pointer::pointerAt("blade", 0, Place{}) == Edit::NoCut);  // nothing under it: it says so
    PCHECK(pointer::pointerAt("blade", pointer::Shift, clip(101)) == Edit::CutAll);
    PCHECK(pointer::pointerAt("track", 0, Place{}) == Edit::SelectForward);
    PCHECK(pointer::pointerAt("track", pointer::Shift, Place{}) == Edit::SelectForwardTrack);
    PCHECK(pointer::pointerAt("track-back", 0, Place{}) == Edit::SelectBack);
    PCHECK(pointer::pointerAt("zoom", pointer::Alt, Place{}) == Edit::ZoomOut);
}

// Walks across clips of every width: the ripple zone is wider than the roll zone, and there is always a middle to drag.
PTEST(edit_pointer_zones_leave_room_for_ripple_and_for_moving) {
    for (float w : {8.f, 12.f, 20.f, 40.f, 400.f}) {
        std::map<Edit, int> seen;
        for (float x = 0.125f; x < w; x += 0.25f) ++seen[pointer::pointerAt("select", pointer::Ctrl, clip(100 + x, true, true, 100, 100 + w))];
        PCHECK(seen[Edit::Move] > 0);
        PCHECK(float(seen[Edit::Move]) * 0.25f >= w / 2 - 0.5f);
        if (w >= 20) PCHECK(seen[Edit::RippleIn] + seen[Edit::RippleOut] >= 2 * seen[Edit::Roll]);
        PCHECK(seen[Edit::RippleIn] > 0 && seen[Edit::RippleOut] > 0);
        PCHECK(seen[Edit::RippleIn] == seen[Edit::RippleOut]);
    }
}

PTEST(edit_pointer_pictures_are_whole_and_different) {
    std::set<std::vector<std::uint8_t>> all;
    int count = 0;
    for (int i = 0; i <= int(Edit::Number); ++i)
        for (float scale : {1.f, 1.25f, 1.5f, 2.f, 5.f}) {
            const auto p = pointer::draw(Edit(i), scale);
            if (p.empty()) continue;
            PCHECK(p.width == int(std::lround(32 * scale * pointer::sizeOf(Edit(i)))) && p.rgba.size() == std::size_t(p.width) * std::size_t(p.height) * 4);
            PCHECK(p.hotX > 0 && p.hotX < p.width && p.hotY > 0 && p.hotY < p.height);
            // nothing is cut off at the picture's edge, and both the dark line and the colour are there
            bool rim = false, dark = false, bright = false;
            for (int y = 0; y < p.height; ++y)
                for (int x = 0; x < p.width; ++x) {
                    const std::uint8_t* d = &p.rgba[(std::size_t(y) * std::size_t(p.width) + std::size_t(x)) * 4];
                    if (d[3] > 200 && (x == 0 || y == 0 || x == p.width - 1 || y == p.height - 1)) rim = true;
                    if (d[3] > 200 && d[0] < 60) dark = true;
                    if (d[3] > 200 && d[0] > 220) bright = true;
                }
            PCHECK(!rim && dark && bright);
            if (scale == 2.f) { all.insert(p.rgba); ++count; }
        }
    PCHECK(count == 21 && int(all.size()) == count);
}

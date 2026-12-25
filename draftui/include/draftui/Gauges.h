#pragma once
// DraftUI - the round control, the fader and the level meter: the same in a mixer, an effect's window and any program with
// sound. They draw; what a hand does to them is the program's. `t` is a value's place, 0..1; colours go through `theme`.
#include <functional>

#include "draftui/Canvas.h"

namespace draftui {

using Themed = std::function<Color(Color)>;

struct KnobLook {
    float cx = 0, cy = 0, radius = 15;
    double t = 0;
    bool fromMiddle = false;  // a balance: the arc grows out of the middle, not out of the start
    bool hot = false, live = true;
    bool ring = false;  // a whole circle and its hand, without the arc (a balance)
};
void drawKnob(Canvas& c, const KnobLook& k, const Themed& theme);

// The hand of a fader, its middle at (x, y), and the line it runs on.
Rect faderGrip(float x, float y);
void drawFaderLine(Canvas& c, float x, float top, float height, const Themed& theme);
void drawFaderGrip(Canvas& c, float x, float y, bool hot, const Themed& theme);

// One bar of a meter. yOf: where a level in dB stands; now and held: amplitudes, 1 is full scale. clip: the lamp over it.
struct LevelLook {
    float x = 0, top = 0, width = 11, height = 0;
    float now = 0, held = 0;
    bool lamp = true;
    double yellowFrom = -18, redFrom = -6;
};
void drawLevel(Canvas& c, const LevelLook& l, const std::function<float(double)>& yOf, const Themed& theme);

}  // namespace draftui

#pragma once
// Draft Core engine - finding an object in a picture, and following a mask from frame to frame.
//
// The user shows where the object is, roughly: a line or a box around it, or a click on it. Two mixtures of colours are
// learnt, one for the object and one for what is around it, and the boundary is the cheapest cut between them that runs
// along edges of the picture (Rother, Kolmogorov, Blake: GrabCut, 2004; the cut is Boykov and Kolmogorov's, 2004).
// In the next frame the boundary is carried by the motion of the picture and cut again in a band around it.
#include <optional>
#include <span>
#include <vector>

#include "qd/effects/Mask.h"
#include "qd/image/Image.h"

namespace qd::object {

// How likely each pixel of a small copy of the picture belongs to the object.
struct Matte {
    int w = 0, h = 0;
    std::vector<float> at;  // 0..1
    bool empty() const { return at.empty(); }
};

// What the user showed, in the picture's pixels.
struct Hint {
    std::vector<Vec2> around;  // a closed line round it; two points: the corners of a box; one: a click on it
    bool take = true;          // false: what is inside does not belong to it
};

constexpr int kFaster = 320, kBetter = 512;  // the longer side of the copy that is looked at

// scale: picture pixels in one of `picture`'s (it may be a reduced one). before: the object so far, when it is refined.
Matte find(const Image& picture, float scale, const Hint& hint, const Matte& before = {}, int size = kBetter);
// The object of `before` in the next frame.
Matte follow(const Image& was, const Image& now, const Matte& before, int size = kBetter);

// The edge of a matte as an outline in a picture of w x h pixels, and back.
mask::Shape outline(const Matte& m, float w, float h);
Matte matteOf(const mask::Shape& s, float w, float h, int size = kBetter);

// How a drawn mask moves from one frame to the next, as x' = m0 x + m1 y + m2 ...: a shift, a turn and one scale,
// measured from the picture under it. Nothing when the picture there has no detail to hold on to.
enum class Moves { Position, PositionScaleRotation };
std::optional<std::array<double, 6>> motion(const Image& was, const Image& now, const mask::Shape& s, float scale, Moves what, int size = kBetter);

}  // namespace qd::object

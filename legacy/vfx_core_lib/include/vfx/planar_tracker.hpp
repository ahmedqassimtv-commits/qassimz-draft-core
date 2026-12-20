#pragma once

#include "vfx/camera_tracker_3d.hpp"
#include "vfx/image.hpp"
#include <array>
#include <vector>

namespace vfx {

struct Quad2D {
    Vec2 tl{0, 0};
    Vec2 tr{1, 0};
    Vec2 br{1, 1};
    Vec2 bl{0, 1};
};

class PlanarTracker {
public:
    // Computes 3x3 homography mapping 4 source points -> 4 destination points (DLT + Gaussian elimination)
    static bool computeHomography4Pt(
        const std::array<Vec2, 4>& srcPts,
        const std::array<Vec2, 4>& dstPts,
        std::array<double, 9>& outH);

    static Vec2 applyHomography(const std::array<double, 9>& H, const Vec2& pt);

    // Tracks a 4-corner planar surface across a sequence of frames
    static std::vector<Quad2D> trackPlanarQuad(
        const std::vector<ImageRGBAF>& frames,
        const Quad2D& initialQuad);

    // Composites insertImg onto baseFrame using perspective-correct 4-corner pin
    static ImageRGBAF renderCornerPin(
        const ImageRGBAF& baseFrame,
        const ImageRGBAF& insertImg,
        const Quad2D& targetQuad);
};

} // namespace vfx

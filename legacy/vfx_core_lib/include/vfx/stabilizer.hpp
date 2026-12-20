#pragma once

#include "vfx/image.hpp"
#include <vector>

namespace vfx {

struct Motion2D {
    double dx = 0.0;
    double dy = 0.0;
    double dAngleRad = 0.0;
};

struct StabilizerParams {
    int smoothingRadiusFrames = 5;  // temporal Gaussian window
    bool autoScaleBorders = true;
    float maxAutoScale = 1.25f;
};

class VideoStabilizer {
public:
    // Estimates frame-to-frame camera motion and returns smoothed stabilized sequence
    static std::vector<ImageRGBAF> stabilizeSequence(
        const std::vector<ImageRGBAF>& frames,
        const StabilizerParams& params = StabilizerParams{});
};

} // namespace vfx

#pragma once

#include "vfx/image.hpp"
#include <vector>

namespace vfx {

struct Keyframe {
    double timeSec = 0.0;
    double value = 0.0;
};

struct ZoomRackFocusParams {
    int durationFrames = 30;      // [6..60]
    double zoomPercent = 100.0;   // [10..300], 100 => scale 1.0 -> 2.0
    double easeInfluence = 80.0;  // Bezier ease influence % (0..100)
    int blurIterations = 8;       // Fast Box Blur iterations
    double fps = 30.0;
};

struct StaticRackFocusParams {
    int durationFrames = 18;      // [6..60]
    int blurIterations = 8;
    double fps = 30.0;
};

struct FocusHuntingFrameState {
    double scaleFactor = 1.0;     // 1.0 = 100%
    double blurRadius = 0.0;      // pixels
    bool blurActive = false;
};

class FocusHuntingEffect {
public:
    // Evaluates symmetric cubic Bezier ease with configurable influence.
    static double evaluateBezierEase(double t, double influencePercent);

    // Evaluates the 5-point focus hunting blur envelope normalized to [0..durationSec]
    static double evaluateBlurEnvelope(double localTimeSec, double durationSec, double frameDurationSec);

    // Computes scale + blur radius at a given timeline time (relative to effect start)
    static FocusHuntingFrameState evaluateZoomRackFocus(
        double relativeTimeSec, const ZoomRackFocusParams& params);

    static FocusHuntingFrameState evaluateStaticRackFocus(
        double relativeTimeSec, const StaticRackFocusParams& params);

    // Renders a frame by applying centered scale zoom + multi-pass Fast Box Blur
    static ImageRGBAF renderFrame(
        const ImageRGBAF& input,
        const FocusHuntingFrameState& state,
        int blurIterations = 8);
};

} // namespace vfx

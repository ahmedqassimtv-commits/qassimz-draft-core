#pragma once

#include "vfx/image.hpp"
#include <vector>

namespace vfx {

enum class RotoStrokeType {
    Foreground,
    Background
};

struct RotoStrokePoint {
    float x = 0.0f;
    float y = 0.0f;
    float radiusPx = 10.0f;
    RotoStrokeType type = RotoStrokeType::Foreground;
};

struct RotoRefineParams {
    float featherPx = 1.5f;
    float contrast = 1.2f;       // [0.5..4.0]
    float shiftEdge = 0.0f;      // [-0.5..0.5]
    float decontaminate = 0.4f;  // [0..1] edge color decontamination
    int iterations = 6;
};

class RotoscopeEngine {
public:
    // Segments foreground object from user foreground/background brush strokes.
    // Returns single-channel matte stored in alpha (and RGB grayscale preview).
    static ImageRGBAF segmentFromStrokes(
        const ImageRGBAF& frame,
        const std::vector<RotoStrokePoint>& strokes,
        const RotoRefineParams& params = RotoRefineParams{});

    // Propagates a segmentation matte from prevFrame -> currFrame using motion + color refinement
    static ImageRGBAF propagateMask(
        const ImageRGBAF& prevFrame,
        const ImageRGBAF& currFrame,
        const ImageRGBAF& prevMatte,
        const RotoRefineParams& params = RotoRefineParams{});

    // Applies refined matte onto frame with optional edge color decontamination
    static ImageRGBAF applyMatte(
        const ImageRGBAF& frame,
        const ImageRGBAF& matte,
        float decontaminate = 0.4f);
};

} // namespace vfx

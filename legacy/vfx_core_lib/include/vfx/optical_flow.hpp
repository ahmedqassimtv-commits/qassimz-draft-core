#pragma once

#include "vfx/image.hpp"
#include <vector>

namespace vfx {

struct FlowVec {
    float u = 0.0f;
    float v = 0.0f;
};

struct FlowField2D {
    int width = 0;
    int height = 0;
    std::vector<FlowVec> data;

    FlowVec& at(int x, int y) { return data[static_cast<size_t>(y) * width + x]; }
    const FlowVec& at(int x, int y) const { return data[static_cast<size_t>(y) * width + x]; }
};

class OpticalFlow {
public:
    // Dense Horn-Schunck iterative optical flow estimator.
    // alphaSmoothness is the regularisation weight relative to the image
    // gradients; on [0..1] float images gradients are ~0.1, so the old default
    // of 0.5 drowned the data term and returned a field ~25x too small.
    static FlowField2D computeDenseFlow(
        const ImageRGBAF& frameA,
        const ImageRGBAF& frameB,
        float alphaSmoothness = 0.05f,
        int iterations = 16);

    // Bidirectional flow-warped frame interpolation (alpha in [0..1])
    static ImageRGBAF interpolateFrame(
        const ImageRGBAF& frameA,
        const ImageRGBAF& frameB,
        float alpha,
        int flowIterations = 12);

    // Synthesizes pixel motion blur along dense optical flow vectors
    static ImageRGBAF applyPixelMotionBlur(
        const ImageRGBAF& frame,
        const FlowField2D& flow,
        float shutterScale = 0.5f,
        int samples = 9);
};

} // namespace vfx

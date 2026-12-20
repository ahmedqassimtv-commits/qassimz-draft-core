#pragma once

#include "vfx/image.hpp"

namespace vfx {

struct InpaintParams {
    int diffusionIterations = 60;
    float maskThreshold = 0.5f;  // mask alpha >= threshold => fill pixel
};

class Inpainting {
public:
    // Removes masked region and reconstructs background via multi-step harmonic diffusion
    static ImageRGBAF contentAwareFill(
        const ImageRGBAF& src,
        const ImageRGBAF& mask,
        const InpaintParams& params = InpaintParams{});
};

} // namespace vfx

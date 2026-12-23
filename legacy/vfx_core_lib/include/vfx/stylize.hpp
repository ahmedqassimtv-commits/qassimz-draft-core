#pragma once

#include "vfx/image.hpp"

namespace vfx {

struct GlowParams {
    float threshold = 0.6f;     // [0..1]
    float radius = 12.0f;       // pixels
    float intensity = 1.0f;     // [0..5]
    PixelF colorA{1.0f, 1.0f, 1.0f, 1.0f};
    PixelF colorB{1.0f, 0.85f, 0.6f, 1.0f};
};

class Stylize {
public:
    static ImageRGBAF glow(const ImageRGBAF& src, const GlowParams& p);
    static ImageRGBAF mosaic(const ImageRGBAF& src, int horizontalBlocks, int verticalBlocks);
    static ImageRGBAF posterize(const ImageRGBAF& src, int levels);
    static ImageRGBAF threshold(const ImageRGBAF& src, float level);
    static ImageRGBAF findEdges(const ImageRGBAF& src, bool invert = false, float blendWithOriginal = 0.0f);
    static ImageRGBAF emboss(const ImageRGBAF& src, float directionDeg, float relief = 1.0f, float contrast = 1.0f);
    static ImageRGBAF vignette(const ImageRGBAF& src, float amount, float midpoint = 0.5f, float roundness = 1.0f, float feather = 0.5f);
};

} // namespace vfx

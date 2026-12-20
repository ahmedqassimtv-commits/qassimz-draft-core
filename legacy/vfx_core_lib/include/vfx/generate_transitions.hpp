#pragma once

#include "vfx/image.hpp"
#include <cstdint>

namespace vfx {

enum class RampShape {
    Linear,
    Radial
};

class GenerateTransitions {
public:
    // Generators
    static ImageRGBAF gradientRamp(
        int width, int height,
        float startX, float startY, PixelF startColor,
        float endX, float endY, PixelF endColor,
        RampShape shape = RampShape::Linear);

    static ImageRGBAF fourColorGradient(
        int width, int height,
        PixelF topLeft, PixelF topRight, PixelF bottomLeft, PixelF bottomRight);

    static ImageRGBAF checkerboard(
        int width, int height, int tileSizePx,
        PixelF colorA = PixelF{1, 1, 1, 1}, PixelF colorB = PixelF{0.15f, 0.15f, 0.15f, 1});

    static ImageRGBAF fractalNoise(
        int width, int height, float scale = 32.0f, int octaves = 5,
        float persistence = 0.5f, uint32_t seed = 42);

    // Transitions (modify alpha channel based on completion [0..1])
    static ImageRGBAF linearWipe(const ImageRGBAF& src, float completion, float angleDeg, float featherPx = 0.0f);
    static ImageRGBAF radialWipe(const ImageRGBAF& src, float completion, float startAngleDeg = 0.0f, float featherDeg = 2.0f);
    static ImageRGBAF venetianBlinds(const ImageRGBAF& src, float completion, float directionDeg = 0.0f, float widthPx = 20.0f);
};

} // namespace vfx

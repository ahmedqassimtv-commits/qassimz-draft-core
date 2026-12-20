#pragma once

#include "vfx/image.hpp"
#include <array>
#include <vector>

namespace vfx {

struct CurvePoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct DropShadowParams {
    PixelF shadowColor{0.0f, 0.0f, 0.0f, 0.75f};
    float offsetX = 8.0f;
    float offsetY = 8.0f;
    float softnessPx = 6.0f;
};

struct LightSweepParams {
    float centerX = 0.5f;   // normalized [0..1]
    float centerY = 0.5f;
    float angleDeg = -30.0f;
    float widthPx = 40.0f;
    float intensity = 0.8f;
    PixelF lightColor{1.0f, 0.98f, 0.9f, 1.0f};
};

class ExtendedEffects {
public:
    static ImageRGBAF curves(const ImageRGBAF& src, const std::vector<CurvePoint>& rgbCurve);
    static ImageRGBAF displacementMap(const ImageRGBAF& src, const ImageRGBAF& map, float maxHorizPx, float maxVertPx);
    static ImageRGBAF turbulentDisplace(const ImageRGBAF& src, float amountPx, float sizePx, uint32_t seed = 99);
    static ImageRGBAF lightSweep(const ImageRGBAF& src, const LightSweepParams& p);
    static ImageRGBAF dropShadow(const ImageRGBAF& src, const DropShadowParams& p);
    static ImageRGBAF channelMixer(const ImageRGBAF& src, const std::array<float, 9>& matrix3x3);
    static ImageRGBAF minimax(const ImageRGBAF& src, int radiusPx, bool maximum);
    static ImageRGBAF bilateralBlur(const ImageRGBAF& src, int radiusPx, float sigmaSpace, float sigmaColor);
    static ImageRGBAF chromaticAberration(const ImageRGBAF& src, float redShiftPx, float blueShiftPx);
    static ImageRGBAF halation(const ImageRGBAF& src, float threshold = 0.75f, float radiusPx = 10.0f, float strength = 0.5f);
};

} // namespace vfx

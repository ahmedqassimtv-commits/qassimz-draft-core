#pragma once

#include "vfx/image.hpp"

namespace vfx {

struct BrightnessContrastParams {
    float brightness = 0.0f;  // [-1..1]
    float contrast = 0.0f;    // [-1..1]
};

struct ExposureParams {
    float exposureEV = 0.0f;  // stops [-10..10]
    float offset = 0.0f;      // [-0.5..0.5]
    float gamma = 1.0f;       // [0.1..5.0]
};

struct LevelsParams {
    float inputBlack = 0.0f;
    float inputWhite = 1.0f;
    float gamma = 1.0f;
    float outputBlack = 0.0f;
    float outputWhite = 1.0f;
};

struct HueSaturationParams {
    float hueDegrees = 0.0f;  // [-180..180]
    float saturation = 0.0f;  // [-1..1]
    float lightness = 0.0f;   // [-1..1]
    bool colorize = false;
};

struct TintParams {
    PixelF mapBlackTo{0.0f, 0.0f, 0.0f, 1.0f};
    PixelF mapWhiteTo{1.0f, 1.0f, 1.0f, 1.0f};
    float amount = 1.0f;      // [0..1]
};

struct TritoneParams {
    PixelF highlights{1.0f, 1.0f, 1.0f, 1.0f};
    PixelF midtones{0.6f, 0.45f, 0.3f, 1.0f};
    PixelF shadows{0.0f, 0.0f, 0.0f, 1.0f};
    float blendWithOriginal = 0.0f;
};

struct ColorBalanceParams {
    float shadowR = 0.0f, shadowG = 0.0f, shadowB = 0.0f;
    float midtoneR = 0.0f, midtoneG = 0.0f, midtoneB = 0.0f;
    float highlightR = 0.0f, highlightG = 0.0f, highlightB = 0.0f;
    bool preserveLuminosity = true;
};

struct BlackAndWhiteParams {
    float redWeight = 0.30f;
    float greenWeight = 0.59f;
    float blueWeight = 0.11f;
};

class ColorCorrection {
public:
    static ImageRGBAF brightnessContrast(const ImageRGBAF& src, const BrightnessContrastParams& p);
    static ImageRGBAF exposure(const ImageRGBAF& src, const ExposureParams& p);
    static ImageRGBAF levels(const ImageRGBAF& src, const LevelsParams& p);
    static ImageRGBAF hueSaturation(const ImageRGBAF& src, const HueSaturationParams& p);
    static ImageRGBAF tint(const ImageRGBAF& src, const TintParams& p);
    static ImageRGBAF tritone(const ImageRGBAF& src, const TritoneParams& p);
    static ImageRGBAF colorBalance(const ImageRGBAF& src, const ColorBalanceParams& p);
    static ImageRGBAF invert(const ImageRGBAF& src, bool invertAlpha = false, float blendWithOriginal = 0.0f);
    static ImageRGBAF blackAndWhite(const ImageRGBAF& src, const BlackAndWhiteParams& p);
    static ImageRGBAF vibrance(const ImageRGBAF& src, float amount); // [-1..1]
};

} // namespace vfx

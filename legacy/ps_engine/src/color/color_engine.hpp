#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace ps {

enum class ColorMode {
    RGB,
    Grayscale,
    CMYK,
    Lab,
    Indexed,
    Bitmap
};

enum class BitDepth {
    Bits8 = 8,
    Bits16 = 16,
    Bits32F = 32
};

enum class WorkingProfile {
    sRGB,
    LinearSRGB,
    DisplayP3,
    AdobeRGBCompat, // Wide-gamut RGB math space (clean-room primaries)
    Rec709,
    ACEScg
};

enum class RenderingIntent {
    Perceptual,
    RelativeColorimetric,
    Saturation,
    AbsoluteColorimetric
};

struct ColorRGBA {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

struct ColorCMYK {
    float c = 0.0f, m = 0.0f, y = 0.0f, k = 0.0f;
};

struct ColorLab {
    float L = 0.0f; // [0..100]
    float a = 0.0f; // [-128..127]
    float b = 0.0f; // [-128..127]
};

inline float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }

class ColorEngine {
public:
    static float luminance(const ColorRGBA& c);
    static ColorCMYK rgbToCmyk(const ColorRGBA& rgb);
    static ColorRGBA cmykToRgb(const ColorCMYK& cmyk, float alpha = 1.0f);
    static ColorLab rgbToLab(const ColorRGBA& rgb);
    static ColorRGBA labToRgb(const ColorLab& lab, float alpha = 1.0f);

    static ColorRGBA toLinear(const ColorRGBA& c, WorkingProfile profile);
    static ColorRGBA fromLinear(const ColorRGBA& c, WorkingProfile profile);
    static ColorRGBA convertProfile(const ColorRGBA& c, WorkingProfile from, WorkingProfile to);

    // Returns true if color falls outside target sRGB/CMYK gamut (for Soft Proof / Gamut Warning)
    static bool isOutOfGamut(const ColorRGBA& linearRgb);

    static uint8_t floatToU8(float v);
    static float u8ToFloat(uint8_t v);
    static uint16_t floatToU16(float v);
    static float u16ToFloat(uint16_t v);
};

} // namespace ps

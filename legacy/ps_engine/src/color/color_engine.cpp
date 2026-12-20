#include "color/color_engine.hpp"

#include <cmath>

namespace ps {

namespace {
inline float srgbToLin(float c) {
    c = std::max(0.0f, c);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
inline float linToSrgb(float c) {
    c = std::max(0.0f, c);
    return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}
inline float labF(float t) {
    return (t > 0.008856f) ? std::cbrt(t) : (7.787f * t + 16.0f / 116.0f);
}
inline float labInvF(float t) {
    float t3 = t * t * t;
    return (t3 > 0.008856f) ? t3 : ((t - 16.0f / 116.0f) / 7.787f);
}
} // namespace

float ColorEngine::luminance(const ColorRGBA& c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

ColorCMYK ColorEngine::rgbToCmyk(const ColorRGBA& rgb) {
    float r = clamp01(rgb.r), g = clamp01(rgb.g), b = clamp01(rgb.b);
    float k = 1.0f - std::max({r, g, b});
    if (k >= 0.9999f) return ColorCMYK{0, 0, 0, 1};
    float inv = 1.0f / (1.0f - k);
    return ColorCMYK{(1.0f - r - k) * inv, (1.0f - g - k) * inv, (1.0f - b - k) * inv, k};
}

ColorRGBA ColorEngine::cmykToRgb(const ColorCMYK& cmyk, float alpha) {
    float invK = 1.0f - clamp01(cmyk.k);
    return ColorRGBA{
        clamp01((1.0f - clamp01(cmyk.c)) * invK),
        clamp01((1.0f - clamp01(cmyk.m)) * invK),
        clamp01((1.0f - clamp01(cmyk.y)) * invK),
        alpha};
}

ColorLab ColorEngine::rgbToLab(const ColorRGBA& rgb) {
    float r = srgbToLin(rgb.r), g = srgbToLin(rgb.g), b = srgbToLin(rgb.b);
    // Linear sRGB -> XYZ (D65)
    float X = (0.4124564f * r + 0.3575761f * g + 0.1804375f * b) / 0.95047f;
    float Y = (0.2126729f * r + 0.7151522f * g + 0.0721750f * b) / 1.00000f;
    float Z = (0.0193339f * r + 0.1191920f * g + 0.9503041f * b) / 1.08883f;
    float fx = labF(X), fy = labF(Y), fz = labF(Z);
    return ColorLab{116.0f * fy - 16.0f, 500.0f * (fx - fy), 200.0f * (fy - fz)};
}

ColorRGBA ColorEngine::labToRgb(const ColorLab& lab, float alpha) {
    float fy = (lab.L + 16.0f) / 116.0f;
    float fx = fy + lab.a / 500.0f;
    float fz = fy - lab.b / 200.0f;
    float X = labInvF(fx) * 0.95047f;
    float Y = labInvF(fy) * 1.00000f;
    float Z = labInvF(fz) * 1.08883f;
    float r =  3.2404542f * X - 1.5371385f * Y - 0.4985314f * Z;
    float g = -0.9692660f * X + 1.8760108f * Y + 0.0415560f * Z;
    float b =  0.0556434f * X - 0.2040259f * Y + 1.0572252f * Z;
    return ColorRGBA{clamp01(linToSrgb(r)), clamp01(linToSrgb(g)), clamp01(linToSrgb(b)), alpha};
}

ColorRGBA ColorEngine::toLinear(const ColorRGBA& c, WorkingProfile profile) {
    if (profile == WorkingProfile::LinearSRGB) return c;
    if (profile == WorkingProfile::AdobeRGBCompat) {
        return ColorRGBA{std::pow(std::max(0.0f, c.r), 2.2f), std::pow(std::max(0.0f, c.g), 2.2f), std::pow(std::max(0.0f, c.b), 2.2f), c.a};
    }
    return ColorRGBA{srgbToLin(c.r), srgbToLin(c.g), srgbToLin(c.b), c.a};
}

ColorRGBA ColorEngine::fromLinear(const ColorRGBA& c, WorkingProfile profile) {
    if (profile == WorkingProfile::LinearSRGB) return c;
    if (profile == WorkingProfile::AdobeRGBCompat) {
        return ColorRGBA{std::pow(std::max(0.0f, c.r), 1.0f / 2.2f), std::pow(std::max(0.0f, c.g), 1.0f / 2.2f), std::pow(std::max(0.0f, c.b), 1.0f / 2.2f), c.a};
    }
    return ColorRGBA{linToSrgb(c.r), linToSrgb(c.g), linToSrgb(c.b), c.a};
}

ColorRGBA ColorEngine::convertProfile(const ColorRGBA& c, WorkingProfile from, WorkingProfile to) {
    if (from == to) return c;
    return fromLinear(toLinear(c, from), to);
}

bool ColorEngine::isOutOfGamut(const ColorRGBA& lin) {
    return lin.r < -0.001f || lin.g < -0.001f || lin.b < -0.001f ||
           lin.r > 1.001f || lin.g > 1.001f || lin.b > 1.001f;
}

uint8_t ColorEngine::floatToU8(float v) { return static_cast<uint8_t>(std::round(clamp01(v) * 255.0f)); }
float ColorEngine::u8ToFloat(uint8_t v) { return static_cast<float>(v) / 255.0f; }
uint16_t ColorEngine::floatToU16(float v) { return static_cast<uint16_t>(std::round(clamp01(v) * 65535.0f)); }
float ColorEngine::u16ToFloat(uint16_t v) { return static_cast<float>(v) / 65535.0f; }

} // namespace ps

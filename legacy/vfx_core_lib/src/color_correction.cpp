#include "vfx/color_correction.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {

void rgbToHsl(float r, float g, float b, float& h, float& s, float& l) {
    float mx = std::max({r, g, b});
    float mn = std::min({r, g, b});
    l = 0.5f * (mx + mn);
    float d = mx - mn;
    if (d < 1e-6f) {
        h = 0.0f;
        s = 0.0f;
        return;
    }
    s = (l > 0.5f) ? (d / (2.0f - mx - mn)) : (d / (mx + mn));
    if (mx == r)      h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    else if (mx == g) h = (b - r) / d + 2.0f;
    else              h = (r - g) / d + 4.0f;
    h /= 6.0f;
}

float hue2rgb(float p, float q, float t) {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

void hslToRgb(float h, float s, float l, float& r, float& g, float& b) {
    if (s <= 1e-6f) {
        r = g = b = l;
        return;
    }
    float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
    float p = 2.0f * l - q;
    r = hue2rgb(p, q, h + 1.0f / 3.0f);
    g = hue2rgb(p, q, h);
    b = hue2rgb(p, q, h - 1.0f / 3.0f);
}

inline float lerpF(float a, float b, float t) { return a + (b - a) * t; }

} // namespace

ImageRGBAF ColorCorrection::brightnessContrast(const ImageRGBAF& src, const BrightnessContrastParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float c = 1.0f + p.contrast;
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{
            clamp01((s.r - 0.5f) * c + 0.5f + p.brightness),
            clamp01((s.g - 0.5f) * c + 0.5f + p.brightness),
            clamp01((s.b - 0.5f) * c + 0.5f + p.brightness),
            s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::exposure(const ImageRGBAF& src, const ExposureParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float gain = std::pow(2.0f, p.exposureEV);
    float invGamma = 1.0f / std::max(0.05f, p.gamma);
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{
            std::pow(clamp01(s.r * gain + p.offset), invGamma),
            std::pow(clamp01(s.g * gain + p.offset), invGamma),
            std::pow(clamp01(s.b * gain + p.offset), invGamma),
            s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::levels(const ImageRGBAF& src, const LevelsParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float inSpan = std::max(1e-5f, p.inputWhite - p.inputBlack);
    float invGamma = 1.0f / std::max(0.05f, p.gamma);
    auto mapCh = [&](float v) {
        float t = clamp01((v - p.inputBlack) / inSpan);
        t = std::pow(t, invGamma);
        return clamp01(lerpF(p.outputBlack, p.outputWhite, t));
    };
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{mapCh(s.r), mapCh(s.g), mapCh(s.b), s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::hueSaturation(const ImageRGBAF& src, const HueSaturationParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float hShift = p.hueDegrees / 360.0f;
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float h, sat, l;
        rgbToHsl(s.r, s.g, s.b, h, sat, l);
        if (p.colorize) {
            h = std::fmod(hShift + 10.0f, 1.0f);
            sat = clamp01(0.5f + p.saturation * 0.5f);
        } else {
            h = std::fmod(h + hShift + 10.0f, 1.0f);
            sat = clamp01(sat + p.saturation);
        }
        l = clamp01(l + p.lightness);
        float r, g, b;
        hslToRgb(h, sat, l, r, g, b);
        out.data()[i] = PixelF{clamp01(r), clamp01(g), clamp01(b), s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::tint(const ImageRGBAF& src, const TintParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float amt = clamp01(p.amount);
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float lum = luminance(s);
        float tr = lerpF(p.mapBlackTo.r, p.mapWhiteTo.r, lum);
        float tg = lerpF(p.mapBlackTo.g, p.mapWhiteTo.g, lum);
        float tb = lerpF(p.mapBlackTo.b, p.mapWhiteTo.b, lum);
        out.data()[i] = PixelF{lerpF(s.r, tr, amt), lerpF(s.g, tg, amt), lerpF(s.b, tb, amt), s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::tritone(const ImageRGBAF& src, const TritoneParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float mixOrig = clamp01(p.blendWithOriginal);
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float lum = clamp01(luminance(s));
        PixelF mapped;
        if (lum < 0.5f) {
            float t = lum * 2.0f;
            mapped = PixelF{lerpF(p.shadows.r, p.midtones.r, t),
                            lerpF(p.shadows.g, p.midtones.g, t),
                            lerpF(p.shadows.b, p.midtones.b, t), s.a};
        } else {
            float t = (lum - 0.5f) * 2.0f;
            mapped = PixelF{lerpF(p.midtones.r, p.highlights.r, t),
                            lerpF(p.midtones.g, p.highlights.g, t),
                            lerpF(p.midtones.b, p.highlights.b, t), s.a};
        }
        out.data()[i] = PixelF{
            lerpF(mapped.r, s.r, mixOrig),
            lerpF(mapped.g, s.g, mixOrig),
            lerpF(mapped.b, s.b, mixOrig), s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::colorBalance(const ImageRGBAF& src, const ColorBalanceParams& p) {
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float lum = clamp01(luminance(s));
        float wSh = std::pow(1.0f - lum, 2.0f);
        float wHi = std::pow(lum, 2.0f);
        float wMid = 1.0f - std::abs(2.0f * lum - 1.0f);

        float r = clamp01(s.r + wSh * p.shadowR + wMid * p.midtoneR + wHi * p.highlightR);
        float g = clamp01(s.g + wSh * p.shadowG + wMid * p.midtoneG + wHi * p.highlightG);
        float b = clamp01(s.b + wSh * p.shadowB + wMid * p.midtoneB + wHi * p.highlightB);
        if (p.preserveLuminosity) {
            float newLum = luminance(PixelF{r, g, b, 1.0f});
            if (newLum > 1e-5f) {
                float ratio = lum / newLum;
                r = clamp01(r * ratio);
                g = clamp01(g * ratio);
                b = clamp01(b * ratio);
            }
        }
        out.data()[i] = PixelF{r, g, b, s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::invert(const ImageRGBAF& src, bool invertAlpha, float blendWithOriginal) {
    ImageRGBAF out(src.width(), src.height());
    float mix = clamp01(blendWithOriginal);
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{
            lerpF(1.0f - s.r, s.r, mix),
            lerpF(1.0f - s.g, s.g, mix),
            lerpF(1.0f - s.b, s.b, mix),
            invertAlpha ? lerpF(1.0f - s.a, s.a, mix) : s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::blackAndWhite(const ImageRGBAF& src, const BlackAndWhiteParams& p) {
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float v = clamp01(s.r * p.redWeight + s.g * p.greenWeight + s.b * p.blueWeight);
        out.data()[i] = PixelF{v, v, v, s.a};
    }
    return out;
}

ImageRGBAF ColorCorrection::vibrance(const ImageRGBAF& src, float amount) {
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float avg = (s.r + s.g + s.b) / 3.0f;
        float mx = std::max({s.r, s.g, s.b});
        float boost = (mx - avg) * (-3.0f * amount);
        float factor = 1.0f + amount * (1.0f - std::abs(mx - avg));
        (void)boost;
        out.data()[i] = PixelF{
            clamp01(avg + (s.r - avg) * factor),
            clamp01(avg + (s.g - avg) * factor),
            clamp01(avg + (s.b - avg) * factor),
            s.a};
    }
    return out;
}

} // namespace vfx

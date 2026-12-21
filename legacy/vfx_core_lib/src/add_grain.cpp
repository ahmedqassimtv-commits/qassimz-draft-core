#include "vfx/add_grain.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {

// Fast deterministic hash -> uniform [0, 1)
inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float uniform01(uint32_t x, uint32_t y, uint32_t c, uint32_t seed) {
    uint32_t h = hash32(x * 374761393u + y * 668265263u + c * 2147483647u + seed * 1274126177u);
    return (static_cast<float>(h >> 8) + 0.5f) * (1.0f / 16777216.0f);
}

// Box-Muller approximate Gaussian N(0, 1)
inline float gaussianNoise(uint32_t x, uint32_t y, uint32_t c, uint32_t seed) {
    float u1 = std::max(1e-6f, uniform01(x, y, c, seed));
    float u2 = uniform01(x, y, c + 17u, seed ^ 0x9e3779b9u);
    constexpr float kTwoPi = 6.28318530718f;
    return std::sqrt(-2.0f * std::log(u1)) * std::cos(kTwoPi * u2);
}

// Compute tonal response matte (shadows / midtones / highlights around midpoint)
inline float tonalMatte(float lum, const AddGrainParams& p) {
    float m = std::max(0.05f, std::min(0.95f, p.midpoint));
    if (lum <= m) {
        float t = lum / m;
        // Smoothstep from shadowsWeight to midtonesWeight
        float s = t * t * (3.0f - 2.0f * t);
        return p.shadowsWeight + (p.midtonesWeight - p.shadowsWeight) * s;
    } else {
        float t = (lum - m) / (1.0f - m);
        float s = t * t * (3.0f - 2.0f * t);
        return p.midtonesWeight + (p.highlightsWeight - p.midtonesWeight) * s;
    }
}

inline float applyBlendChannel(float base, float grainDelta, GrainBlendMode mode) {
    switch (mode) {
        case GrainBlendMode::Film: {
            // Photographic density-style response: strongest in midtones, rolls off at 0 and 1
            float rolloff = 4.0f * base * (1.0f - base);
            float factor = 0.35f + 0.65f * clamp01(rolloff);
            return clamp01(base + grainDelta * factor);
        }
        case GrainBlendMode::Add:
            return clamp01(base + grainDelta);
        case GrainBlendMode::Multiply:
            return clamp01(base * (1.0f + grainDelta));
        case GrainBlendMode::Screen: {
            float g = clamp01(0.5f + grainDelta);
            return clamp01(1.0f - (1.0f - base) * (1.0f - g * 0.5f));
        }
        case GrainBlendMode::Overlay: {
            float g = clamp01(0.5f + grainDelta);
            if (base < 0.5f) return clamp01(2.0f * base * g);
            return clamp01(1.0f - 2.0f * (1.0f - base) * (1.0f - g));
        }
    }
    return clamp01(base + grainDelta);
}

ImageRGBAF generateNoiseField(int w, int h, uint32_t frameSeed, const AddGrainParams& params) {
    // Generate zero-mean Gaussian noise at reduced resolution based on grain size, then upsample & soften
    float scale = std::max(0.1f, params.size);
    float aspect = std::max(0.25f, std::min(4.0f, params.aspectRatio));

    int nw = std::max(1, static_cast<int>(std::round(static_cast<float>(w) / (scale * aspect))));
    int nh = std::max(1, static_cast<int>(std::round(static_cast<float>(h) / scale)));

    ImageRGBAF lowRes(nw, nh);
    for (int y = 0; y < nh; ++y) {
        for (int x = 0; x < nw; ++x) {
            float nr = gaussianNoise(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 0, frameSeed);
            float ng = params.monochromatic
                           ? nr
                           : gaussianNoise(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 1, frameSeed);
            float nb = params.monochromatic
                           ? nr
                           : gaussianNoise(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 2, frameSeed);
            lowRes.at(x, y) = PixelF{nr, ng, nb, 1.0f};
        }
    }

    ImageRGBAF fullRes(w, h);
    float sx = static_cast<float>(nw - 1) / static_cast<float>(std::max(1, w - 1));
    float sy = static_cast<float>(nh - 1) / static_cast<float>(std::max(1, h - 1));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            fullRes.at(x, y) = lowRes.sampleBilinear(x * sx, y * sy, false);
        }
    }

    if (params.softness > 0.05f) {
        fullRes = ImageRGBAF::fastBoxBlur(fullRes, params.softness * aspect, params.softness, 2);
    }
    return fullRes;
}

} // namespace

AddGrainParams AddGrainEffect::makePreset(FilmStockPreset preset) {
    AddGrainParams p;
    switch (preset) {
        case FilmStockPreset::KodakVision3_500T:
            p.intensity = 1.15f;
            p.size = 1.1f;
            p.softness = 0.6f;
            p.redIntensity = 0.95f;
            p.greenIntensity = 1.0f;
            p.blueIntensity = 1.25f;
            p.shadowsWeight = 0.75f;
            p.midtonesWeight = 1.05f;
            p.highlightsWeight = 0.35f;
            p.blendMode = GrainBlendMode::Film;
            break;
        case FilmStockPreset::KodakTriX_400:
            p.intensity = 1.45f;
            p.size = 1.35f;
            p.softness = 0.4f;
            p.monochromatic = true;
            p.shadowsWeight = 0.85f;
            p.midtonesWeight = 1.15f;
            p.highlightsWeight = 0.45f;
            p.blendMode = GrainBlendMode::Film;
            break;
        case FilmStockPreset::FujiEterna_250D:
            p.intensity = 0.75f;
            p.size = 0.9f;
            p.softness = 0.8f;
            p.redIntensity = 0.9f;
            p.greenIntensity = 1.05f;
            p.blueIntensity = 1.0f;
            p.blendMode = GrainBlendMode::Film;
            break;
        case FilmStockPreset::IlfordHP5_400:
            p.intensity = 1.35f;
            p.size = 1.25f;
            p.softness = 0.5f;
            p.monochromatic = true;
            p.blendMode = GrainBlendMode::Film;
            break;
        case FilmStockPreset::Custom:
        default:
            break;
    }
    return p;
}

ImageRGBAF AddGrainEffect::render(
    const ImageRGBAF& input, const AddGrainParams& params, double frameTime) {
    if (input.empty()) return input;
    const int w = input.width();
    const int h = input.height();

    double animT = frameTime * static_cast<double>(params.animationSpeed);
    uint32_t f0 = params.randomSeed + static_cast<uint32_t>(std::floor(animT));
    ImageRGBAF noise = generateNoiseField(w, h, f0, params);

    if (params.animateSmoothly) {
        float frac = static_cast<float>(animT - std::floor(animT));
        if (frac > 1e-4f) {
            ImageRGBAF noiseNext = generateNoiseField(w, h, f0 + 1u, params);
            for (size_t i = 0; i < noise.data().size(); ++i) {
                auto& a = noise.data()[i];
                const auto& b = noiseNext.data()[i];
                a.r = a.r + (b.r - a.r) * frac;
                a.g = a.g + (b.g - a.g) * frac;
                a.b = a.b + (b.b - a.b) * frac;
            }
        }
    }

    // Preview box bounds
    int px0 = static_cast<int>(params.previewRegion.centerX * w) - params.previewRegion.width / 2;
    int py0 = static_cast<int>(params.previewRegion.centerY * h) - params.previewRegion.height / 2;
    int px1 = px0 + params.previewRegion.width;
    int py1 = py0 + params.previewRegion.height;

    ImageRGBAF output(w, h);
    const float baseGain = 0.06f * params.intensity; // calibrated so intensity=1.0 is realistic film grain
    const float mixOrig = clamp01(params.blendWithOriginal);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const PixelF src = input.at(x, y);
            const float lum = luminance(src);
            const float matte = clamp01(tonalMatte(lum, params));

            if (params.viewingMode == GrainViewingMode::BlendingMatte) {
                output.at(x, y) = PixelF{matte, matte, matte, src.a};
                continue;
            }

            bool applyHere = true;
            bool onBoxBorder = false;
            if (params.viewingMode == GrainViewingMode::Preview) {
                applyHere = (x >= px0 && x < px1 && y >= py0 && y < py1);
                onBoxBorder = params.previewRegion.showBox &&
                              (((x == px0 || x == px1 - 1) && (y >= py0 && y < py1)) ||
                               ((y == py0 || y == py1 - 1) && (x >= px0 && x < px1)));
            }

            if (onBoxBorder) {
                output.at(x, y) = params.previewRegion.boxColor;
                continue;
            }
            if (!applyHere) {
                output.at(x, y) = src;
                continue;
            }

            PixelF n = noise.at(x, y);
            // Apply saturation to grain chroma
            float nLum = 0.3333f * (n.r + n.g + n.b);
            float sat = params.monochromatic ? 0.0f : params.saturation;
            float gr = (nLum + (n.r - nLum) * sat) * params.redIntensity;
            float gg = (nLum + (n.g - nLum) * sat) * params.greenIntensity;
            float gb = (nLum + (n.b - nLum) * sat) * params.blueIntensity;

            // Optional tint
            if (params.tintAmount > 0.0f) {
                float ta = clamp01(params.tintAmount);
                gr *= (1.0f - ta) + ta * params.tintColor.r;
                gg *= (1.0f - ta) + ta * params.tintColor.g;
                gb *= (1.0f - ta) + ta * params.tintColor.b;
            }

            float dr = gr * baseGain * matte;
            float dg = gg * baseGain * matte;
            float db = gb * baseGain * matte;

            float outR = applyBlendChannel(src.r, dr, params.blendMode);
            float outG = applyBlendChannel(src.g, dg, params.blendMode);
            float outB = applyBlendChannel(src.b, db, params.blendMode);

            output.at(x, y) = PixelF{
                outR * (1.0f - mixOrig) + src.r * mixOrig,
                outG * (1.0f - mixOrig) + src.g * mixOrig,
                outB * (1.0f - mixOrig) + src.b * mixOrig,
                src.a};
        }
    }

    return output;
}

} // namespace vfx

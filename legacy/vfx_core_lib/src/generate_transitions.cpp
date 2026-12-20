#include "vfx/generate_transitions.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr float kPiF = 3.14159265358979323846f;
inline float lerpF(float a, float b, float t) { return a + (b - a) * t; }

inline uint32_t hash2d(int x, int y, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float valueNoise(float x, float y, uint32_t seed) {
    int xi = static_cast<int>(std::floor(x));
    int yi = static_cast<int>(std::floor(y));
    float xf = x - xi;
    float yf = y - yi;
    float u = xf * xf * (3.0f - 2.0f * xf);
    float v = yf * yf * (3.0f - 2.0f * yf);

    auto val = [&](int ix, int iy) { return (hash2d(ix, iy, seed) & 0xFFFF) / 65535.0f; };
    float a = lerpF(val(xi, yi), val(xi + 1, yi), u);
    float b = lerpF(val(xi, yi + 1), val(xi + 1, yi + 1), u);
    return lerpF(a, b, v);
}
} // namespace

ImageRGBAF GenerateTransitions::gradientRamp(
    int width, int height,
    float startX, float startY, PixelF startColor,
    float endX, float endY, PixelF endColor,
    RampShape shape) {
    ImageRGBAF out(width, height);
    float sx = startX * (width - 1), sy = startY * (height - 1);
    float ex = endX * (width - 1), ey = endY * (height - 1);
    float vx = ex - sx, vy = ey - sy;
    float lenSq = std::max(1e-5f, vx * vx + vy * vy);
    float len = std::sqrt(lenSq);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float dx = x - sx, dy = y - sy;
            float t = (shape == RampShape::Linear)
                          ? clamp01((dx * vx + dy * vy) / lenSq)
                          : clamp01(std::sqrt(dx * dx + dy * dy) / len);
            out.at(x, y) = PixelF{
                lerpF(startColor.r, endColor.r, t),
                lerpF(startColor.g, endColor.g, t),
                lerpF(startColor.b, endColor.b, t),
                lerpF(startColor.a, endColor.a, t)};
        }
    }
    return out;
}

ImageRGBAF GenerateTransitions::fourColorGradient(
    int width, int height,
    PixelF topLeft, PixelF topRight, PixelF bottomLeft, PixelF bottomRight) {
    ImageRGBAF out(width, height);
    for (int y = 0; y < height; ++y) {
        float ty = static_cast<float>(y) / std::max(1, height - 1);
        for (int x = 0; x < width; ++x) {
            float tx = static_cast<float>(x) / std::max(1, width - 1);
            auto bilerp = [&](float a, float b, float c, float d) {
                return lerpF(lerpF(a, b, tx), lerpF(c, d, tx), ty);
            };
            out.at(x, y) = PixelF{
                bilerp(topLeft.r, topRight.r, bottomLeft.r, bottomRight.r),
                bilerp(topLeft.g, topRight.g, bottomLeft.g, bottomRight.g),
                bilerp(topLeft.b, topRight.b, bottomLeft.b, bottomRight.b),
                bilerp(topLeft.a, topRight.a, bottomLeft.a, bottomRight.a)};
        }
    }
    return out;
}

ImageRGBAF GenerateTransitions::checkerboard(
    int width, int height, int tileSizePx, PixelF colorA, PixelF colorB) {
    int ts = std::max(1, tileSizePx);
    ImageRGBAF out(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            bool isA = (((x / ts) + (y / ts)) % 2) == 0;
            out.at(x, y) = isA ? colorA : colorB;
        }
    }
    return out;
}

ImageRGBAF GenerateTransitions::fractalNoise(
    int width, int height, float scale, int octaves, float persistence, uint32_t seed) {
    ImageRGBAF out(width, height);
    float baseScale = std::max(1.0f, scale);
    int oct = std::max(1, std::min(10, octaves));

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float sum = 0.0f, amp = 1.0f, freq = 1.0f / baseScale, norm = 0.0f;
            for (int o = 0; o < oct; ++o) {
                sum += valueNoise(x * freq, y * freq, seed + static_cast<uint32_t>(o) * 97u) * amp;
                norm += amp;
                amp *= persistence;
                freq *= 2.0f;
            }
            float v = clamp01(sum / std::max(1e-5f, norm));
            out.at(x, y) = PixelF{v, v, v, 1.0f};
        }
    }
    return out;
}

ImageRGBAF GenerateTransitions::linearWipe(const ImageRGBAF& src, float completion, float angleDeg, float featherPx) {
    if (src.empty()) return src;
    float comp = clamp01(completion);
    float rad = angleDeg * (kPiF / 180.0f);
    float dx = std::cos(rad), dy = std::sin(rad);

    // Project 4 corners to find [minProj, maxProj]
    float corners[4] = {
        0.0f,
        (src.width() - 1) * dx,
        (src.height() - 1) * dy,
        (src.width() - 1) * dx + (src.height() - 1) * dy};
    float minP = *std::min_element(corners, corners + 4);
    float maxP = *std::max_element(corners, corners + 4);
    float cutoff = lerpF(minP, maxP, comp);
    float f = std::max(1e-4f, featherPx);

    ImageRGBAF out = src;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float p = x * dx + y * dy;
            float mask = (featherPx <= 0.01f) ? (p >= cutoff ? 1.0f : 0.0f)
                                              : clamp01((p - cutoff) / f + 0.5f);
            out.at(x, y).a *= mask;
        }
    }
    return out;
}

ImageRGBAF GenerateTransitions::radialWipe(const ImageRGBAF& src, float completion, float startAngleDeg, float featherDeg) {
    if (src.empty()) return src;
    float comp = clamp01(completion);
    float cx = (src.width() - 1) * 0.5f;
    float cy = (src.height() - 1) * 0.5f;
    float sweepDeg = comp * 360.0f;
    float f = std::max(0.01f, featherDeg);

    ImageRGBAF out = src;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float ang = std::atan2(y - cy, x - cx) * (180.0f / kPiF) + 90.0f - startAngleDeg;
            ang = std::fmod(ang + 720.0f, 360.0f);
            float mask = clamp01((ang - sweepDeg) / f + 0.5f);
            out.at(x, y).a *= mask;
        }
    }
    return out;
}

ImageRGBAF GenerateTransitions::venetianBlinds(const ImageRGBAF& src, float completion, float directionDeg, float widthPx) {
    if (src.empty()) return src;
    float comp = clamp01(completion);
    float w = std::max(1.0f, widthPx);
    float rad = directionDeg * (kPiF / 180.0f);
    float dx = std::cos(rad), dy = std::sin(rad);

    ImageRGBAF out = src;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float pos = x * dx + y * dy;
            float local = std::fmod(std::fmod(pos, w) + w, w) / w;
            if (local < comp) out.at(x, y).a = 0.0f;
        }
    }
    return out;
}

} // namespace vfx

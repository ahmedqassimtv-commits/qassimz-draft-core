#include "vfx/distort.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr float kPiF = 3.14159265358979323846f;
}

ImageRGBAF Distort::transform2D(const ImageRGBAF& src, const Transform2DParams& p) {
    if (src.empty()) return src;
    const int w = src.width(), h = src.height();
    float ax = p.anchorX * (w - 1);
    float ay = p.anchorY * (h - 1);
    float px = p.positionX * (w - 1);
    float py = p.positionY * (h - 1);
    float rad = -p.rotationDeg * (kPiF / 180.0f);
    float cs = std::cos(rad), sn = std::sin(rad);
    float invSx = 1.0f / std::max(1e-4f, std::abs(p.scaleX)) * (p.scaleX < 0 ? -1.0f : 1.0f);
    float invSy = 1.0f / std::max(1e-4f, std::abs(p.scaleY)) * (p.scaleY < 0 ? -1.0f : 1.0f);

    ImageRGBAF out(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float dx = static_cast<float>(x) - px;
            float dy = static_cast<float>(y) - py;
            float rx = (dx * cs - dy * sn) * invSx + ax;
            float ry = (dx * sn + dy * cs) * invSy + ay;
            PixelF s = src.sampleBilinear(rx, ry, true);
            s.a *= clamp01(p.opacity);
            out.at(x, y) = s;
        }
    }
    return out;
}

ImageRGBAF Distort::mirror(const ImageRGBAF& src, float centerXNorm, float centerYNorm, float angleDeg) {
    if (src.empty()) return src;
    float cx = centerXNorm * (src.width() - 1);
    float cy = centerYNorm * (src.height() - 1);
    float rad = angleDeg * (kPiF / 180.0f);
    float nx = std::cos(rad), ny = std::sin(rad); // reflection normal

    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float dx = x - cx, dy = y - cy;
            float d = dx * nx + dy * ny;
            if (d > 0.0f) {
                float rx = x - 2.0f * d * nx;
                float ry = y - 2.0f * d * ny;
                out.at(x, y) = src.sampleBilinear(rx, ry, false);
            } else {
                out.at(x, y) = src.at(x, y);
            }
        }
    }
    return out;
}

ImageRGBAF Distort::bulge(const ImageRGBAF& src, float centerXNorm, float centerYNorm, float radiusPx, float height) {
    if (src.empty() || radiusPx <= 1.0f) return src;
    float cx = centerXNorm * (src.width() - 1);
    float cy = centerYNorm * (src.height() - 1);
    ImageRGBAF out(src.width(), src.height());

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float dx = x - cx, dy = y - cy;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < radiusPx && dist > 1e-4f) {
                float rNorm = dist / radiusPx;
                float factor = std::pow(rNorm, 1.0f + height * (1.0f - rNorm));
                float scale = (factor * radiusPx) / dist;
                out.at(x, y) = src.sampleBilinear(cx + dx * scale, cy + dy * scale, false);
            } else {
                out.at(x, y) = src.at(x, y);
            }
        }
    }
    return out;
}

ImageRGBAF Distort::waveWarp(const ImageRGBAF& src, const WaveWarpParams& p) {
    if (src.empty() || p.waveWidthPx <= 0.1f) return src;
    float rad = p.directionDeg * (kPiF / 180.0f);
    float dirX = std::cos(rad), dirY = std::sin(rad);
    float perpX = -dirY, perpY = dirX;
    ImageRGBAF out(src.width(), src.height());

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float along = x * dirX + y * dirY;
            float phase = (along / p.waveWidthPx) * 2.0f * kPiF + p.phaseRad;
            float wv = 0.0f;
            switch (p.type) {
                case WaveType::Sine:
                    wv = std::sin(phase);
                    break;
                case WaveType::Square:
                    wv = std::sin(phase) >= 0.0f ? 1.0f : -1.0f;
                    break;
                case WaveType::Triangle: {
                    float t = std::fmod(phase / (2.0f * kPiF) + 100.0f, 1.0f);
                    wv = 4.0f * std::abs(t - 0.5f) - 1.0f;
                    break;
                }
            }
            float sx = x + perpX * wv * p.waveHeightPx;
            float sy = y + perpY * wv * p.waveHeightPx;
            out.at(x, y) = src.sampleBilinear(sx, sy, false);
        }
    }
    return out;
}

ImageRGBAF Distort::opticsCompensation(const ImageRGBAF& src, float fovDistortion, bool reverseLens) {
    if (src.empty() || std::abs(fovDistortion) < 1e-4f) return src;
    float cx = (src.width() - 1) * 0.5f;
    float cy = (src.height() - 1) * 0.5f;
    float k = reverseLens ? -fovDistortion : fovDistortion;
    ImageRGBAF out(src.width(), src.height());

    for (int y = 0; y < src.height(); ++y) {
        float ny = (y - cy) / std::max(1.0f, cy);
        for (int x = 0; x < src.width(); ++x) {
            float nx = (x - cx) / std::max(1.0f, cx);
            float r2 = nx * nx + ny * ny;
            float scale = 1.0f + k * r2;
            out.at(x, y) = src.sampleBilinear(cx + nx * scale * cx, cy + ny * scale * cy, true);
        }
    }
    return out;
}

} // namespace vfx

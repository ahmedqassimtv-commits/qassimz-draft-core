#include "vfx/extended_effects.hpp"
#include "vfx/generate_transitions.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr float kPiF = 3.14159265358979323846f;

float evalCurve(const std::vector<CurvePoint>& pts, float x) {
    if (pts.empty()) return x;
    if (x <= pts.front().x) return clamp01(pts.front().y);
    if (x >= pts.back().x) return clamp01(pts.back().y);
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        if (x <= pts[i + 1].x) {
            float span = std::max(1e-5f, pts[i + 1].x - pts[i].x);
            float t = (x - pts[i].x) / span;
            // Smooth Hermite interpolation between control points
            float s = t * t * (3.0f - 2.0f * t);
            return clamp01(pts[i].y + (pts[i + 1].y - pts[i].y) * s);
        }
    }
    return clamp01(pts.back().y);
}
} // namespace

ImageRGBAF ExtendedEffects::curves(const ImageRGBAF& src, const std::vector<CurvePoint>& rgbCurve) {
    if (src.empty() || rgbCurve.empty()) return src;
    std::vector<CurvePoint> sorted = rgbCurve;
    std::sort(sorted.begin(), sorted.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });

    // Precompute 256-entry LUT for fast evaluation
    float lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = evalCurve(sorted, i / 255.0f);

    ImageRGBAF out(src.width(), src.height());
    auto sampleLut = [&](float v) {
        float f = clamp01(v) * 255.0f;
        int i0 = static_cast<int>(f);
        int i1 = std::min(255, i0 + 1);
        float t = f - i0;
        return lut[i0] * (1.0f - t) + lut[i1] * t;
    };
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{sampleLut(s.r), sampleLut(s.g), sampleLut(s.b), s.a};
    }
    return out;
}

ImageRGBAF ExtendedEffects::displacementMap(
    const ImageRGBAF& src, const ImageRGBAF& map, float maxHorizPx, float maxVertPx) {
    if (src.empty() || map.empty()) return src;
    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float mx = (static_cast<float>(x) / std::max(1, src.width() - 1)) * (map.width() - 1);
            float my = (static_cast<float>(y) / std::max(1, src.height() - 1)) * (map.height() - 1);
            PixelF mp = map.sampleBilinear(mx, my, false);
            float dx = (mp.r - 0.5f) * 2.0f * maxHorizPx;
            float dy = (mp.g - 0.5f) * 2.0f * maxVertPx;
            out.at(x, y) = src.sampleBilinear(x + dx, y + dy, false);
        }
    }
    return out;
}

ImageRGBAF ExtendedEffects::turbulentDisplace(const ImageRGBAF& src, float amountPx, float sizePx, uint32_t seed) {
    if (src.empty()) return src;
    ImageRGBAF nX = GenerateTransitions::fractalNoise(src.width(), src.height(), sizePx, 4, 0.5f, seed);
    ImageRGBAF nY = GenerateTransitions::fractalNoise(src.width(), src.height(), sizePx, 4, 0.5f, seed + 777u);
    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float dx = (nX.at(x, y).r - 0.5f) * 2.0f * amountPx;
            float dy = (nY.at(x, y).r - 0.5f) * 2.0f * amountPx;
            out.at(x, y) = src.sampleBilinear(x + dx, y + dy, false);
        }
    }
    return out;
}

ImageRGBAF ExtendedEffects::lightSweep(const ImageRGBAF& src, const LightSweepParams& p) {
    if (src.empty()) return src;
    float cx = p.centerX * (src.width() - 1);
    float cy = p.centerY * (src.height() - 1);
    float rad = p.angleDeg * (kPiF / 180.0f);
    float nx = std::cos(rad), ny = std::sin(rad);
    float halfW = std::max(1.0f, p.widthPx * 0.5f);

    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float dist = std::abs((x - cx) * nx + (y - cy) * ny);
            float k = std::exp(-(dist * dist) / (2.0f * halfW * halfW)) * p.intensity;
            const auto& s = src.at(x, y);
            out.at(x, y) = PixelF{
                clamp01(s.r + p.lightColor.r * k * s.a),
                clamp01(s.g + p.lightColor.g * k * s.a),
                clamp01(s.b + p.lightColor.b * k * s.a), s.a};
        }
    }
    return out;
}

ImageRGBAF ExtendedEffects::dropShadow(const ImageRGBAF& src, const DropShadowParams& p) {
    if (src.empty()) return src;
    const int w = src.width(), h = src.height();
    ImageRGBAF shadow(w, h, PixelF{0, 0, 0, 0});
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float a = src.sampleBilinear(x - p.offsetX, y - p.offsetY, true).a * p.shadowColor.a;
            shadow.at(x, y) = PixelF{p.shadowColor.r, p.shadowColor.g, p.shadowColor.b, clamp01(a)};
        }
    }
    if (p.softnessPx > 0.5f) {
        shadow = ImageRGBAF::fastBoxBlur(shadow, p.softnessPx, p.softnessPx, 3);
    }
    ImageRGBAF out(w, h);
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& fg = src.data()[i];
        const auto& sh = shadow.data()[i];
        float fa = clamp01(fg.a);
        out.data()[i] = PixelF{
            clamp01(fg.r * fa + sh.r * sh.a * (1.0f - fa)),
            clamp01(fg.g * fa + sh.g * sh.a * (1.0f - fa)),
            clamp01(fg.b * fa + sh.b * sh.a * (1.0f - fa)),
            clamp01(fa + sh.a * (1.0f - fa))};
    }
    return out;
}

ImageRGBAF ExtendedEffects::channelMixer(const ImageRGBAF& src, const std::array<float, 9>& m) {
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{
            clamp01(m[0] * s.r + m[1] * s.g + m[2] * s.b),
            clamp01(m[3] * s.r + m[4] * s.g + m[5] * s.b),
            clamp01(m[6] * s.r + m[7] * s.g + m[8] * s.b), s.a};
    }
    return out;
}

ImageRGBAF ExtendedEffects::minimax(const ImageRGBAF& src, int radiusPx, bool maximum) {
    if (src.empty() || radiusPx <= 0) return src;
    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            PixelF acc = maximum ? PixelF{0, 0, 0, src.at(x, y).a} : PixelF{1, 1, 1, src.at(x, y).a};
            for (int dy = -radiusPx; dy <= radiusPx; ++dy) {
                for (int dx = -radiusPx; dx <= radiusPx; ++dx) {
                    PixelF p = src.atClamped(x + dx, y + dy);
                    if (maximum) {
                        acc.r = std::max(acc.r, p.r); acc.g = std::max(acc.g, p.g); acc.b = std::max(acc.b, p.b);
                    } else {
                        acc.r = std::min(acc.r, p.r); acc.g = std::min(acc.g, p.g); acc.b = std::min(acc.b, p.b);
                    }
                }
            }
            out.at(x, y) = acc;
        }
    }
    return out;
}

ImageRGBAF ExtendedEffects::bilateralBlur(const ImageRGBAF& src, int radiusPx, float sigmaSpace, float sigmaColor) {
    if (src.empty() || radiusPx <= 0) return src;
    float inv2s = 1.0f / (2.0f * std::max(0.1f, sigmaSpace) * std::max(0.1f, sigmaSpace));
    float inv2c = 1.0f / (2.0f * std::max(0.01f, sigmaColor) * std::max(0.01f, sigmaColor));
    ImageRGBAF out(src.width(), src.height());

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            PixelF center = src.at(x, y);
            float sr = 0, sg = 0, sb = 0, wSum = 0;
            for (int dy = -radiusPx; dy <= radiusPx; ++dy) {
                for (int dx = -radiusPx; dx <= radiusPx; ++dx) {
                    PixelF nb = src.atClamped(x + dx, y + dy);
                    float ds2 = static_cast<float>(dx * dx + dy * dy);
                    float dc2 = (nb.r - center.r) * (nb.r - center.r) + (nb.g - center.g) * (nb.g - center.g) + (nb.b - center.b) * (nb.b - center.b);
                    float wt = std::exp(-ds2 * inv2s - dc2 * inv2c);
                    sr += nb.r * wt; sg += nb.g * wt; sb += nb.b * wt; wSum += wt;
                }
            }
            out.at(x, y) = PixelF{sr / wSum, sg / wSum, sb / wSum, center.a};
        }
    }
    return out;
}

ImageRGBAF ExtendedEffects::chromaticAberration(const ImageRGBAF& src, float redShiftPx, float blueShiftPx) {
    if (src.empty()) return src;
    float cx = (src.width() - 1) * 0.5f;
    float cy = (src.height() - 1) * 0.5f;
    ImageRGBAF out(src.width(), src.height());

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float nx = (x - cx) / std::max(1.0f, cx);
            float ny = (y - cy) / std::max(1.0f, cy);
            PixelF pr = src.sampleBilinear(x + nx * redShiftPx, y + ny * redShiftPx, false);
            PixelF pg = src.at(x, y);
            PixelF pb = src.sampleBilinear(x + nx * blueShiftPx, y + ny * blueShiftPx, false);
            out.at(x, y) = PixelF{pr.r, pg.g, pb.b, pg.a};
        }
    }
    return out;
}

ImageRGBAF ExtendedEffects::halation(const ImageRGBAF& src, float threshold, float radiusPx, float strength) {
    if (src.empty()) return src;
    ImageRGBAF redGlow(src.width(), src.height(), PixelF{0, 0, 0, 1});
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float lum = luminance(s);
        if (lum > threshold) {
            float k = (lum - threshold) / std::max(1e-4f, 1.0f - threshold);
            redGlow.data()[i] = PixelF{k, k * 0.25f, k * 0.05f, 1.0f};
        }
    }
    redGlow = ImageRGBAF::fastBoxBlur(redGlow, radiusPx, radiusPx, 3);
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        const auto& g = redGlow.data()[i];
        out.data()[i] = PixelF{
            clamp01(s.r + g.r * strength),
            clamp01(s.g + g.g * strength),
            clamp01(s.b + g.b * strength), s.a};
    }
    return out;
}

} // namespace vfx

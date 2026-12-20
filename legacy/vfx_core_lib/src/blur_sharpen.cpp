#include "vfx/blur_sharpen.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace vfx {

namespace {
constexpr float kPiF = 3.14159265358979323846f;

std::vector<float> makeGaussianKernel(float sigma) {
    int radius = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> k(static_cast<size_t>(2 * radius + 1));
    float sum = 0.0f;
    float inv2s2 = 1.0f / (2.0f * sigma * sigma);
    for (int i = -radius; i <= radius; ++i) {
        float w = std::exp(-(i * i) * inv2s2);
        k[static_cast<size_t>(i + radius)] = w;
        sum += w;
    }
    for (auto& v : k) v /= sum;
    return k;
}
} // namespace

ImageRGBAF BlurSharpen::gaussianBlur(const ImageRGBAF& src, float sigmaX, float sigmaY) {
    if (src.empty() || (sigmaX <= 0.05f && sigmaY <= 0.05f)) return src;
    const int w = src.width();
    const int h = src.height();
    ImageRGBAF tmp(w, h);
    ImageRGBAF out(w, h);

    if (sigmaX > 0.05f) {
        auto kx = makeGaussianKernel(sigmaX);
        int rx = static_cast<int>(kx.size() / 2);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float r = 0, g = 0, b = 0, a = 0;
                for (int i = -rx; i <= rx; ++i) {
                    float wt = kx[static_cast<size_t>(i + rx)];
                    PixelF p = src.atClamped(x + i, y);
                    r += p.r * wt; g += p.g * wt; b += p.b * wt; a += p.a * wt;
                }
                tmp.at(x, y) = PixelF{r, g, b, a};
            }
        }
    } else {
        tmp = src;
    }

    if (sigmaY > 0.05f) {
        auto ky = makeGaussianKernel(sigmaY);
        int ry = static_cast<int>(ky.size() / 2);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float r = 0, g = 0, b = 0, a = 0;
                for (int i = -ry; i <= ry; ++i) {
                    float wt = ky[static_cast<size_t>(i + ry)];
                    PixelF p = tmp.atClamped(x, y + i);
                    r += p.r * wt; g += p.g * wt; b += p.b * wt; a += p.a * wt;
                }
                out.at(x, y) = PixelF{r, g, b, a};
            }
        }
    } else {
        out = tmp;
    }
    return out;
}

ImageRGBAF BlurSharpen::fastBoxBlur(const ImageRGBAF& src, float radius, int iterations) {
    return ImageRGBAF::fastBoxBlur(src, radius, radius, iterations);
}

ImageRGBAF BlurSharpen::directionalBlur(const ImageRGBAF& src, float angleDegrees, float lengthPx, int samples) {
    if (src.empty() || lengthPx <= 0.1f || samples <= 1) return src;
    float rad = angleDegrees * (kPiF / 180.0f);
    float dx = std::cos(rad) * lengthPx;
    float dy = std::sin(rad) * lengthPx;
    ImageRGBAF out(src.width(), src.height());
    float invN = 1.0f / static_cast<float>(samples);

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int i = 0; i < samples; ++i) {
                float t = (static_cast<float>(i) / static_cast<float>(samples - 1)) - 0.5f;
                PixelF p = src.sampleBilinear(x + dx * t, y + dy * t, false);
                r += p.r; g += p.g; b += p.b; a += p.a;
            }
            out.at(x, y) = PixelF{r * invN, g * invN, b * invN, a * invN};
        }
    }
    return out;
}

ImageRGBAF BlurSharpen::radialBlur(
    const ImageRGBAF& src, float amount, float centerXNorm, float centerYNorm, RadialBlurType type, int samples) {
    if (src.empty() || amount <= 0.001f || samples <= 1) return src;
    float cx = centerXNorm * static_cast<float>(src.width() - 1);
    float cy = centerYNorm * static_cast<float>(src.height() - 1);
    ImageRGBAF out(src.width(), src.height());
    float invN = 1.0f / static_cast<float>(samples);

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float vx = static_cast<float>(x) - cx;
            float vy = static_cast<float>(y) - cy;
            float r = 0, g = 0, b = 0, a = 0;
            for (int i = 0; i < samples; ++i) {
                float t = (static_cast<float>(i) / static_cast<float>(samples - 1)) - 0.5f;
                float sx, sy;
                if (type == RadialBlurType::Zoom) {
                    float scale = 1.0f - t * amount * 0.25f;
                    sx = cx + vx * scale;
                    sy = cy + vy * scale;
                } else {
                    float ang = t * amount * 0.25f;
                    float cs = std::cos(ang), sn = std::sin(ang);
                    sx = cx + vx * cs - vy * sn;
                    sy = cy + vx * sn + vy * cs;
                }
                PixelF p = src.sampleBilinear(sx, sy, false);
                r += p.r; g += p.g; b += p.b; a += p.a;
            }
            out.at(x, y) = PixelF{r * invN, g * invN, b * invN, a * invN};
        }
    }
    return out;
}

ImageRGBAF BlurSharpen::sharpen(const ImageRGBAF& src, float amount) {
    if (src.empty() || std::abs(amount) < 1e-4f) return src;
    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            PixelF c = src.at(x, y);
            PixelF u = src.atClamped(x, y - 1);
            PixelF d = src.atClamped(x, y + 1);
            PixelF l = src.atClamped(x - 1, y);
            PixelF r = src.atClamped(x + 1, y);
            auto sh = [&](float cv, float uv, float dv, float lv, float rv) {
                float lap = 4.0f * cv - (uv + dv + lv + rv);
                return clamp01(cv + lap * amount);
            };
            out.at(x, y) = PixelF{sh(c.r, u.r, d.r, l.r, r.r),
                                  sh(c.g, u.g, d.g, l.g, r.g),
                                  sh(c.b, u.b, d.b, l.b, r.b), c.a};
        }
    }
    return out;
}

ImageRGBAF BlurSharpen::unsharpMask(const ImageRGBAF& src, float amount, float radius, float threshold) {
    if (src.empty() || amount <= 0.0f) return src;
    ImageRGBAF blurred = gaussianBlur(src, radius, radius);
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        const auto& b = blurred.data()[i];
        auto apply = [&](float sv, float bv) {
            float diff = sv - bv;
            if (std::abs(diff) < threshold) return sv;
            return clamp01(sv + diff * amount);
        };
        out.data()[i] = PixelF{apply(s.r, b.r), apply(s.g, b.g), apply(s.b, b.b), s.a};
    }
    return out;
}

} // namespace vfx

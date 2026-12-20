#include "vfx/stylize.hpp"
#include "vfx/blur_sharpen.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr float kPiF = 3.14159265358979323846f;
inline float lerpF(float a, float b, float t) { return a + (b - a) * t; }
} // namespace

ImageRGBAF Stylize::glow(const ImageRGBAF& src, const GlowParams& p) {
    if (src.empty()) return src;
    ImageRGBAF bright(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float lum = luminance(s);
        if (lum > p.threshold) {
            float k = (lum - p.threshold) / std::max(1e-4f, 1.0f - p.threshold);
            bright.data()[i] = PixelF{
                s.r * lerpF(p.colorB.r, p.colorA.r, k),
                s.g * lerpF(p.colorB.g, p.colorA.g, k),
                s.b * lerpF(p.colorB.b, p.colorA.b, k),
                s.a};
        } else {
            bright.data()[i] = PixelF{0, 0, 0, s.a};
        }
    }

    ImageRGBAF bloom = ImageRGBAF::fastBoxBlur(bright, p.radius, p.radius, 3);
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        const auto& b = bloom.data()[i];
        out.data()[i] = PixelF{
            clamp01(s.r + b.r * p.intensity),
            clamp01(s.g + b.g * p.intensity),
            clamp01(s.b + b.b * p.intensity),
            s.a};
    }
    return out;
}

ImageRGBAF Stylize::mosaic(const ImageRGBAF& src, int horizontalBlocks, int verticalBlocks) {
    if (src.empty()) return src;
    int hb = std::max(1, horizontalBlocks);
    int vb = std::max(1, verticalBlocks);
    float bw = static_cast<float>(src.width()) / static_cast<float>(hb);
    float bh = static_cast<float>(src.height()) / static_cast<float>(vb);

    ImageRGBAF out(src.width(), src.height());
    for (int y = 0; y < src.height(); ++y) {
        int cy = std::min(src.height() - 1, static_cast<int>((std::floor(y / bh) + 0.5f) * bh));
        for (int x = 0; x < src.width(); ++x) {
            int cx = std::min(src.width() - 1, static_cast<int>((std::floor(x / bw) + 0.5f) * bw));
            out.at(x, y) = src.at(cx, cy);
        }
    }
    return out;
}

ImageRGBAF Stylize::posterize(const ImageRGBAF& src, int levels) {
    int lv = std::max(2, levels);
    float step = static_cast<float>(lv - 1);
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        out.data()[i] = PixelF{
            std::round(clamp01(s.r) * step) / step,
            std::round(clamp01(s.g) * step) / step,
            std::round(clamp01(s.b) * step) / step,
            s.a};
    }
    return out;
}

ImageRGBAF Stylize::threshold(const ImageRGBAF& src, float level) {
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float v = (luminance(s) >= level) ? 1.0f : 0.0f;
        out.data()[i] = PixelF{v, v, v, s.a};
    }
    return out;
}

ImageRGBAF Stylize::findEdges(const ImageRGBAF& src, bool invert, float blendWithOriginal) {
    if (src.empty()) return src;
    const int w = src.width(), h = src.height();
    auto g = src.toGrayscale();
    float mix = clamp01(blendWithOriginal);
    ImageRGBAF out(w, h);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            auto atG = [&](int px, int py) {
                px = std::max(0, std::min(w - 1, px));
                py = std::max(0, std::min(h - 1, py));
                return g[static_cast<size_t>(py) * w + px];
            };
            float gx = -atG(x - 1, y - 1) + atG(x + 1, y - 1)
                       - 2.0f * atG(x - 1, y) + 2.0f * atG(x + 1, y)
                       - atG(x - 1, y + 1) + atG(x + 1, y + 1);
            float gy = -atG(x - 1, y - 1) - 2.0f * atG(x, y - 1) - atG(x + 1, y - 1)
                       + atG(x - 1, y + 1) + 2.0f * atG(x, y + 1) + atG(x + 1, y + 1);
            float mag = clamp01(std::sqrt(gx * gx + gy * gy));
            if (invert) mag = 1.0f - mag;
            const auto& s = src.at(x, y);
            out.at(x, y) = PixelF{lerpF(mag, s.r, mix), lerpF(mag, s.g, mix), lerpF(mag, s.b, mix), s.a};
        }
    }
    return out;
}

ImageRGBAF Stylize::emboss(const ImageRGBAF& src, float directionDeg, float relief, float contrast) {
    if (src.empty()) return src;
    float rad = directionDeg * (kPiF / 180.0f);
    float dx = std::cos(rad) * relief;
    float dy = std::sin(rad) * relief;
    ImageRGBAF out(src.width(), src.height());

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            PixelF p1 = src.sampleBilinear(x + dx, y + dy, false);
            PixelF p2 = src.sampleBilinear(x - dx, y - dy, false);
            out.at(x, y) = PixelF{
                clamp01(0.5f + (p1.r - p2.r) * contrast),
                clamp01(0.5f + (p1.g - p2.g) * contrast),
                clamp01(0.5f + (p1.b - p2.b) * contrast),
                src.at(x, y).a};
        }
    }
    return out;
}

ImageRGBAF Stylize::vignette(const ImageRGBAF& src, float amount, float midpoint, float roundness, float feather) {
    if (src.empty()) return src;
    ImageRGBAF out(src.width(), src.height());
    float cx = (src.width() - 1) * 0.5f;
    float cy = (src.height() - 1) * 0.5f;
    float f = std::max(0.05f, feather);

    for (int y = 0; y < src.height(); ++y) {
        float ny = (y - cy) / std::max(1.0f, cy);
        for (int x = 0; x < src.width(); ++x) {
            float nx = (x - cx) / std::max(1.0f, cx);
            float dist = std::sqrt(nx * nx * roundness + ny * ny);
            float t = clamp01((dist - midpoint) / f);
            float smooth = t * t * (3.0f - 2.0f * t);
            float gain = std::max(0.0f, 1.0f - smooth * amount);
            const auto& s = src.at(x, y);
            out.at(x, y) = PixelF{clamp01(s.r * gain), clamp01(s.g * gain), clamp01(s.b * gain), s.a};
        }
    }
    return out;
}

} // namespace vfx

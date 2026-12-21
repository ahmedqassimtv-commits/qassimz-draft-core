#include "vfx/keying.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
inline void rgbToCbCr(const PixelF& p, float& cb, float& cr) {
    cb = -0.168736f * p.r - 0.331264f * p.g + 0.5f * p.b;
    cr =  0.5f * p.r      - 0.418688f * p.g - 0.081312f * p.b;
}
} // namespace

ImageRGBAF Keying::chromaKey(const ImageRGBAF& src, const ChromaKeyParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float keyCb, keyCr;
    rgbToCbCr(p.keyColor, keyCb, keyCr);

    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float cb, cr;
        rgbToCbCr(s, cb, cr);
        float dist = std::sqrt((cb - keyCb) * (cb - keyCb) + (cr - keyCr) * (cr - keyCr));

        float alpha = 1.0f;
        if (dist <= p.tolerance) {
            alpha = 0.0f;
        } else if (dist < p.tolerance + std::max(1e-4f, p.softness)) {
            alpha = (dist - p.tolerance) / std::max(1e-4f, p.softness);
        }

        PixelF res = s;
        // Green/blue spill suppression when key color is dominant
        if (p.spillSuppression > 0.0f) {
            if (p.keyColor.g >= p.keyColor.r && p.keyColor.g >= p.keyColor.b) {
                float avgRB = 0.5f * (res.r + res.b);
                if (res.g > avgRB) {
                    res.g = res.g - (res.g - avgRB) * clamp01(p.spillSuppression);
                }
            } else if (p.keyColor.b >= p.keyColor.r && p.keyColor.b >= p.keyColor.g) {
                float avgRG = 0.5f * (res.r + res.g);
                if (res.b > avgRG) {
                    res.b = res.b - (res.b - avgRG) * clamp01(p.spillSuppression);
                }
            }
        }
        res.a = s.a * clamp01(alpha);
        out.data()[i] = res;
    }
    return out;
}

ImageRGBAF Keying::lumaKey(const ImageRGBAF& src, const LumaKeyParams& p) {
    ImageRGBAF out(src.width(), src.height());
    float tol = std::max(1e-4f, p.tolerance);
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        float lum = luminance(s);
        float alpha;
        if (p.keyOutBrighter) {
            alpha = clamp01((p.threshold - lum) / tol + 0.5f);
        } else {
            alpha = clamp01((lum - p.threshold) / tol + 0.5f);
        }
        out.data()[i] = PixelF{s.r, s.g, s.b, s.a * alpha};
    }
    return out;
}

ImageRGBAF Keying::simpleChoker(const ImageRGBAF& src, float chokePx) {
    if (src.empty() || std::abs(chokePx) < 0.5f) return src;
    int r = std::max(1, static_cast<int>(std::round(std::abs(chokePx))));
    bool erode = chokePx > 0.0f;
    ImageRGBAF out = src;

    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float extreme = erode ? 1.0f : 0.0f;
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dy * dy > r * r) continue;
                    float a = src.atClamped(x + dx, y + dy).a;
                    extreme = erode ? std::min(extreme, a) : std::max(extreme, a);
                }
            }
            out.at(x, y).a = extreme;
        }
    }
    return out;
}

ImageRGBAF Keying::setMatte(const ImageRGBAF& src, const ImageRGBAF& matteLayer, MatteChannel channel, bool invert) {
    ImageRGBAF out = src;
    if (src.empty() || matteLayer.empty()) return out;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            float mx = (static_cast<float>(x) / std::max(1, src.width() - 1)) * (matteLayer.width() - 1);
            float my = (static_cast<float>(y) / std::max(1, src.height() - 1)) * (matteLayer.height() - 1);
            PixelF mp = matteLayer.sampleBilinear(mx, my, false);
            float m = 1.0f;
            switch (channel) {
                case MatteChannel::Alpha:     m = mp.a; break;
                case MatteChannel::Luminance: m = luminance(mp); break;
                case MatteChannel::Red:       m = mp.r; break;
                case MatteChannel::Green:     m = mp.g; break;
                case MatteChannel::Blue:      m = mp.b; break;
            }
            if (invert) m = 1.0f - m;
            out.at(x, y).a = clamp01(m);
        }
    }
    return out;
}

} // namespace vfx

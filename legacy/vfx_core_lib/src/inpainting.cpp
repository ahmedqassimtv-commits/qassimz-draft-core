#include "vfx/inpainting.hpp"

#include <algorithm>
#include <vector>

namespace vfx {

ImageRGBAF Inpainting::contentAwareFill(
    const ImageRGBAF& src, const ImageRGBAF& mask, const InpaintParams& params) {
    if (src.empty() || mask.empty()) return src;
    const int w = src.width(), h = src.height();
    std::vector<uint8_t> hole(static_cast<size_t>(w) * h, 0);

    // Initialize hole pixels with average boundary color for fast convergence
    double sumR = 0, sumG = 0, sumB = 0;
    int validCnt = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (mask.at(x, y).a >= params.maskThreshold) {
                hole[static_cast<size_t>(y) * w + x] = 1;
            } else {
                const auto& p = src.at(x, y);
                sumR += p.r; sumG += p.g; sumB += p.b;
                ++validCnt;
            }
        }
    }
    if (validCnt == 0) return src;
    PixelF initCol{
        static_cast<float>(sumR / validCnt),
        static_cast<float>(sumG / validCnt),
        static_cast<float>(sumB / validCnt), 1.0f};

    ImageRGBAF cur = src;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (hole[static_cast<size_t>(y) * w + x]) cur.at(x, y) = initCol;
        }
    }

    // Successive Over-Relaxation (SOR) harmonic inpainting
    const float omega = 1.6f;
    for (int it = 0; it < std::max(1, params.diffusionIterations); ++it) {
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                if (!hole[static_cast<size_t>(y) * w + x]) continue;
                const PixelF& l = cur.at(x - 1, y);
                const PixelF& r = cur.at(x + 1, y);
                const PixelF& u = cur.at(x, y - 1);
                const PixelF& d = cur.at(x, y + 1);
                PixelF& c = cur.at(x, y);
                float avgR = 0.25f * (l.r + r.r + u.r + d.r);
                float avgG = 0.25f * (l.g + r.g + u.g + d.g);
                float avgB = 0.25f * (l.b + r.b + u.b + d.b);
                c.r = clamp01(c.r + omega * (avgR - c.r));
                c.g = clamp01(c.g + omega * (avgG - c.g));
                c.b = clamp01(c.b + omega * (avgB - c.b));
            }
        }
    }
    return cur;
}

} // namespace vfx

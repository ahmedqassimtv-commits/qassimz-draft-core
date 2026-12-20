#include "vfx/stereo_3d_glasses.hpp"

#include <cmath>

namespace vfx {

ImageRGBAF Stereo3DGlassesEffect::render(
    const ImageRGBAF& leftInput,
    const ImageRGBAF& rightInput,
    const Stereo3DParams& params) {
    if (leftInput.empty() || rightInput.empty()) {
        return leftInput.empty() ? rightInput : leftInput;
    }

    const ImageRGBAF& L = params.swapLeftRight ? rightInput : leftInput;
    const ImageRGBAF& R = params.swapLeftRight ? leftInput : rightInput;

    const int w = L.width();
    const int h = L.height();

    float convPx = params.sceneConvergence;
    float vertPx = params.verticalAlignment;
    if (params.units == StereoUnits::PercentOfSource) {
        convPx = (params.sceneConvergence / 100.0f) * static_cast<float>(w);
        vertPx = (params.verticalAlignment / 100.0f) * static_cast<float>(h);
    }

    const float halfConv = convPx * 0.5f;
    const float halfVert = vertPx * 0.5f;
    const float bal = clamp01(params.balance / 100.0f);

    ImageRGBAF out(w, h);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float fx = static_cast<float>(x);
            float fy = static_cast<float>(y);

            if (params.viewMode == StereoViewMode::StereoPairSideBySide) {
                int halfW = std::max(1, w / 2);
                if (x < halfW) {
                    float sx = (fx / static_cast<float>(halfW)) * static_cast<float>(w) - halfConv;
                    out.at(x, y) = L.sampleBilinear(sx, fy - halfVert, true);
                } else {
                    float sx = ((fx - static_cast<float>(halfW)) / static_cast<float>(w - halfW)) * static_cast<float>(w) + halfConv;
                    out.at(x, y) = R.sampleBilinear(sx, fy + halfVert, true);
                }
                continue;
            }

            if (params.viewMode == StereoViewMode::OverUnder) {
                int halfH = std::max(1, h / 2);
                if (y < halfH) {
                    float sy = (fy / static_cast<float>(halfH)) * static_cast<float>(h) - halfVert;
                    out.at(x, y) = L.sampleBilinear(fx - halfConv, sy, true);
                } else {
                    float sy = ((fy - static_cast<float>(halfH)) / static_cast<float>(h - halfH)) * static_cast<float>(h) + halfVert;
                    out.at(x, y) = R.sampleBilinear(fx + halfConv, sy, true);
                }
                continue;
            }

            PixelF pl = L.sampleBilinear(fx - halfConv, fy - halfVert, true);
            PixelF pr = R.sampleBilinear(fx + halfConv, fy + halfVert, true);
            float outA = std::max(pl.a, pr.a);

            switch (params.viewMode) {
                case StereoViewMode::InterlaceUpperLLowerR:
                    out.at(x, y) = (y % 2 == 0) ? pl : pr;
                    break;

                case StereoViewMode::Difference:
                    out.at(x, y) = PixelF{
                        std::abs(pl.r - pr.r),
                        std::abs(pl.g - pr.g),
                        std::abs(pl.b - pr.b),
                        outA};
                    break;

                case StereoViewMode::RedGreenLR: {
                    float ll = luminance(pl);
                    float rl = luminance(pr);
                    out.at(x, y) = PixelF{ll, rl, 0.0f, outA};
                    break;
                }

                case StereoViewMode::RedBlueLR: {
                    float ll = luminance(pl);
                    float rl = luminance(pr);
                    out.at(x, y) = PixelF{ll, 0.0f, rl, outA};
                    break;
                }

                case StereoViewMode::BalancedRedGreenLR: {
                    float ll = luminance(pl) * (1.0f - 0.35f * bal);
                    float rl = luminance(pr) * (1.0f - 0.35f * (1.0f - bal));
                    out.at(x, y) = PixelF{clamp01(ll), clamp01(rl), 0.0f, outA};
                    break;
                }

                case StereoViewMode::BalancedRedBlueLR: {
                    float ll = luminance(pl) * (1.0f - 0.35f * bal);
                    float rl = luminance(pr) * (1.0f - 0.35f * (1.0f - bal));
                    out.at(x, y) = PixelF{clamp01(ll), 0.0f, clamp01(rl), outA};
                    break;
                }

                case StereoViewMode::BalancedColoredRedBlue: {
                    // Dubois-inspired balanced color anaglyph matrix (reduces retinal rivalry)
                    float lr = 0.4561f * pl.r + 0.500484f * pl.g + 0.176381f * pl.b;
                    float lg = -0.0400822f * pl.r - 0.0378246f * pl.g - 0.0157589f * pl.b;
                    float lb = -0.0152161f * pl.r - 0.0205971f * pl.g - 0.00546856f * pl.b;

                    float rr = -0.0434706f * pr.r - 0.0879388f * pr.g - 0.00155529f * pr.b;
                    float rg = 0.378476f * pr.r + 0.73364f * pr.g - 0.0184503f * pr.b;
                    float rb = -0.0721527f * pr.r - 0.112961f * pr.g + 1.2264f * pr.b;

                    float lScale = 1.0f - 0.25f * bal;
                    float rScale = 1.0f + 0.25f * bal;
                    out.at(x, y) = PixelF{
                        clamp01(lr * lScale + rr * rScale),
                        clamp01(lg * lScale + rg * rScale),
                        clamp01(lb * lScale + rb * rScale),
                        outA};
                    break;
                }

                default:
                    out.at(x, y) = pl;
                    break;
            }
        }
    }

    return out;
}

} // namespace vfx

#include "vfx/rotoscope.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {

struct ColorModel {
    float meanR = 0, meanG = 0, meanB = 0;
    float varR = 0.02f, varG = 0.02f, varB = 0.02f;
    int count = 0;

    void fit(const ImageRGBAF& img, const std::vector<uint8_t>& mask, uint8_t targetLabel) {
        double sr = 0, sg = 0, sb = 0;
        count = 0;
        const int w = img.width(), h = img.height();
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (mask[static_cast<size_t>(y) * w + x] == targetLabel) {
                    const auto& p = img.at(x, y);
                    sr += p.r; sg += p.g; sb += p.b;
                    ++count;
                }
            }
        }
        if (count == 0) return;
        meanR = static_cast<float>(sr / count);
        meanG = static_cast<float>(sg / count);
        meanB = static_cast<float>(sb / count);

        double vr = 0, vg = 0, vb = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (mask[static_cast<size_t>(y) * w + x] == targetLabel) {
                    const auto& p = img.at(x, y);
                    vr += (p.r - meanR) * (p.r - meanR);
                    vg += (p.g - meanG) * (p.g - meanG);
                    vb += (p.b - meanB) * (p.b - meanB);
                }
            }
        }
        varR = std::max(0.004f, static_cast<float>(vr / count));
        varG = std::max(0.004f, static_cast<float>(vg / count));
        varB = std::max(0.004f, static_cast<float>(vb / count));
    }

    float negLogLikelihood(const PixelF& p) const {
        float dr = p.r - meanR, dg = p.g - meanG, db = p.b - meanB;
        return 0.5f * (dr * dr / varR + dg * dg / varG + db * db / varB)
             + 0.5f * std::log(varR * varG * varB);
    }
};

// Edge-aware iterative spatial smoothing (approximates MRF / Graph-Cut smoothness)
void refineProbabilityField(
    const ImageRGBAF& img,
    std::vector<float>& prob,
    const std::vector<uint8_t>& hardMask,
    int iterations) {
    const int w = img.width(), h = img.height();
    std::vector<float> next = prob;

    for (int it = 0; it < iterations; ++it) {
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                size_t idx = static_cast<size_t>(y) * w + x;
                if (hardMask[idx] == 1) { next[idx] = 1.0f; continue; }
                if (hardMask[idx] == 2) { next[idx] = 0.0f; continue; }

                const PixelF& c = img.at(x, y);
                float wSum = 1.0f;
                float pSum = prob[idx];
                static constexpr int dx[4] = {-1, 1, 0, 0};
                static constexpr int dy[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    const PixelF& nb = img.at(x + dx[k], y + dy[k]);
                    float dc = (c.r - nb.r) * (c.r - nb.r) + (c.g - nb.g) * (c.g - nb.g) + (c.b - nb.b) * (c.b - nb.b);
                    float wt = std::exp(-dc * 25.0f);
                    pSum += prob[static_cast<size_t>(y + dy[k]) * w + (x + dx[k])] * wt;
                    wSum += wt;
                }
                next[idx] = pSum / wSum;
            }
        }
        prob.swap(next);
    }
}

ImageRGBAF finalizeMatte(const std::vector<float>& prob, int w, int h, const RotoRefineParams& params) {
    ImageRGBAF matte(w, h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float v = prob[static_cast<size_t>(y) * w + x];
            v = clamp01((v - 0.5f + params.shiftEdge) * params.contrast + 0.5f);
            matte.at(x, y) = PixelF{v, v, v, v};
        }
    }
    if (params.featherPx > 0.1f) {
        matte = ImageRGBAF::fastBoxBlur(matte, params.featherPx, params.featherPx, 2);
    }
    return matte;
}

} // namespace

ImageRGBAF RotoscopeEngine::segmentFromStrokes(
    const ImageRGBAF& frame,
    const std::vector<RotoStrokePoint>& strokes,
    const RotoRefineParams& params) {
    if (frame.empty() || strokes.empty()) return ImageRGBAF(frame.width(), frame.height());
    const int w = frame.width(), h = frame.height();

    // hardMask: 0 = unknown, 1 = definite FG, 2 = definite BG
    std::vector<uint8_t> hardMask(static_cast<size_t>(w) * h, 0);
    for (const auto& s : strokes) {
        int r = std::max(1, static_cast<int>(std::ceil(s.radiusPx)));
        int x0 = std::max(0, static_cast<int>(s.x) - r);
        int x1 = std::min(w - 1, static_cast<int>(s.x) + r);
        int y0 = std::max(0, static_cast<int>(s.y) - r);
        int y1 = std::min(h - 1, static_cast<int>(s.y) + r);
        uint8_t label = (s.type == RotoStrokeType::Foreground) ? 1 : 2;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float dx = x - s.x, dy = y - s.y;
                if (dx * dx + dy * dy <= s.radiusPx * s.radiusPx) {
                    hardMask[static_cast<size_t>(y) * w + x] = label;
                }
            }
        }
    }

    ColorModel fgModel, bgModel;
    fgModel.fit(frame, hardMask, 1);
    bgModel.fit(frame, hardMask, 2);

    std::vector<float> prob(static_cast<size_t>(w) * h, 0.5f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = static_cast<size_t>(y) * w + x;
            if (hardMask[idx] == 1) {
                prob[idx] = 1.0f;
            } else if (hardMask[idx] == 2) {
                prob[idx] = 0.0f;
            } else if (fgModel.count > 0 && bgModel.count > 0) {
                float dFg = fgModel.negLogLikelihood(frame.at(x, y));
                float dBg = bgModel.negLogLikelihood(frame.at(x, y));
                prob[idx] = 1.0f / (1.0f + std::exp(std::max(-20.0f, std::min(20.0f, dFg - dBg))));
            }
        }
    }

    refineProbabilityField(frame, prob, hardMask, std::max(1, params.iterations));
    return finalizeMatte(prob, w, h, params);
}

ImageRGBAF RotoscopeEngine::propagateMask(
    const ImageRGBAF& prevFrame,
    const ImageRGBAF& currFrame,
    const ImageRGBAF& prevMatte,
    const RotoRefineParams& params) {
    if (prevFrame.empty() || currFrame.empty() || prevMatte.empty()) return prevMatte;
    const int w = currFrame.width(), h = currFrame.height();

    // Learn FG/BG appearance models from confident pixels in prevFrame
    std::vector<uint8_t> prevLabels(static_cast<size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float a = prevMatte.at(x, y).a;
            if (a > 0.85f) prevLabels[static_cast<size_t>(y) * w + x] = 1;
            else if (a < 0.15f) prevLabels[static_cast<size_t>(y) * w + x] = 2;
        }
    }

    ColorModel fgModel, bgModel;
    fgModel.fit(prevFrame, prevLabels, 1);
    bgModel.fit(prevFrame, prevLabels, 2);

    // Combine temporal prior (prevMatte) with current frame color likelihood
    std::vector<uint8_t> noHard(static_cast<size_t>(w) * h, 0);
    std::vector<float> prob(static_cast<size_t>(w) * h, 0.0f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = static_cast<size_t>(y) * w + x;
            float prior = prevMatte.at(x, y).a;
            float colProb = prior;
            if (fgModel.count > 0 && bgModel.count > 0) {
                float dFg = fgModel.negLogLikelihood(currFrame.at(x, y));
                float dBg = bgModel.negLogLikelihood(currFrame.at(x, y));
                colProb = 1.0f / (1.0f + std::exp(std::max(-20.0f, std::min(20.0f, dFg - dBg))));
            }
            prob[idx] = 0.45f * prior + 0.55f * colProb;
        }
    }

    refineProbabilityField(currFrame, prob, noHard, std::max(1, params.iterations));
    return finalizeMatte(prob, w, h, params);
}

ImageRGBAF RotoscopeEngine::applyMatte(
    const ImageRGBAF& frame, const ImageRGBAF& matte, float decontaminate) {
    if (frame.empty() || matte.empty()) return frame;
    const int w = frame.width(), h = frame.height();
    ImageRGBAF out = frame;
    float dec = clamp01(decontaminate);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float a = clamp01(matte.at(x, y).a);
            PixelF c = frame.at(x, y);
            // Edge color decontamination: pull semi-transparent edge colors toward solid interior neighbors
            if (dec > 0.0f && a > 0.05f && a < 0.95f) {
                float sr = 0, sg = 0, sb = 0, sw = 0;
                for (int dy = -2; dy <= 2; ++dy) {
                    for (int dx = -2; dx <= 2; ++dx) {
                        float na = matte.atClamped(x + dx, y + dy).a;
                        if (na > 0.9f) {
                            PixelF np = frame.atClamped(x + dx, y + dy);
                            sr += np.r; sg += np.g; sb += np.b; sw += 1.0f;
                        }
                    }
                }
                if (sw > 0.0f) {
                    c.r = c.r * (1.0f - dec) + (sr / sw) * dec;
                    c.g = c.g * (1.0f - dec) + (sg / sw) * dec;
                    c.b = c.b * (1.0f - dec) + (sb / sw) * dec;
                }
            }
            c.a *= a;
            out.at(x, y) = c;
        }
    }
    return out;
}

} // namespace vfx

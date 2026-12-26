// Draft Core engine - Missing FX batch 2 (temporal, analysis, and optical-flow effects).
// Echo, Auto Reframe, Morph Cut, Object Mask, and Warp Stabilizer.
// Every effect has matched CPU and Vulkan GPU paths and scale-invariant preview behaviour.
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "qd/effects/Stabilize.h"
#include "qd/graph/Remembered.h"
#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/FrameInterp.h"
#include "qd/image/ImageOps.h"

namespace qd {

namespace {

ImagePtr copyOf(const ConstImagePtr& in) { return in ? std::make_shared<Image>(*in) : nullptr; }

gpu::TexturePtr fxMissing2Kernel(gpu::Device& dev, gpu::Texture& src, int mode, int extra,
                                 std::initializer_list<float> params, gpu::Texture* extraTex = nullptr) {
    struct {
        int w, h, mode, extra;
        float p[24];
    } pc{src.width(), src.height(), mode, extra, {}};
    std::copy(params.begin(), params.end(), pc.p);
    auto out = dev.create(src.width(), src.height());
    std::vector<gpu::Texture*> tex{out.get(), &src};
    if (extraTex) tex.push_back(extraTex);
    dev.dispatch({"fx_missing2", tex, &pc, sizeof(pc), {}, (src.width() + 15) / 16, (src.height() + 15) / 16});
    return out;
}

Color sampleClamped(const Image& img, Vec2 q) {
    const float w = static_cast<float>(img.width());
    const float h = static_cast<float>(img.height());
    return img.sample(std::clamp(q.x, 0.5f, w - 0.5f), std::clamp(q.y, 0.5f, h - 0.5f));
}

struct AffineSpec {
    float m[6] = {1, 0, 0, 0, 1, 0};  // inverse affine: output (x,y) -> source (sx,sy)
    float crop[4] = {0, 0, 0, 0};     // active when crop[2] > crop[0]
    bool clampEdge = false;
};

ImagePtr applyAffineCpu(const Image& src, const AffineSpec& a) {
    const int w = src.width(), h = src.height();
    const float W = static_cast<float>(w), H = static_cast<float>(h);
    const bool hasCrop = a.crop[2] > a.crop[0];
    auto out = std::make_shared<Image>(Image::uninitialized(w, h));
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
        for (size_t y = y0; y < y1; ++y) {
            const float fy = static_cast<float>(y) + 0.5f;
            for (int x = 0; x < w; ++x) {
                const float fx = static_cast<float>(x) + 0.5f;
                if (hasCrop && (fx < a.crop[0] || fx > a.crop[2] || fy < a.crop[1] || fy > a.crop[3])) {
                    out->setPixel(x, static_cast<int>(y), {0, 0, 0, 0});
                    continue;
                }
                const float sx = a.m[0] * fx + a.m[1] * fy + a.m[2];
                const float sy = a.m[3] * fx + a.m[4] * fy + a.m[5];
                if (!a.clampEdge && (sx < 0.0f || sx > W || sy < 0.0f || sy > H)) {
                    out->setPixel(x, static_cast<int>(y), {0, 0, 0, 0});
                    continue;
                }
                out->setPixel(x, static_cast<int>(y), a.clampEdge ? sampleClamped(src, {sx, sy}) : src.sample(sx, sy));
            }
        }
    });
    return out;
}

gpu::TexturePtr applyAffineGpu(gpu::Device& dev, gpu::Texture& src, const AffineSpec& a) {
    return fxMissing2Kernel(dev, src, 2, a.clampEdge ? 1 : 0,
                            {a.m[0], a.m[1], a.m[2], a.m[3], a.m[4], a.m[5],
                             a.crop[0], a.crop[1], a.crop[2], a.crop[3]});
}

// ================================================================ 1. Echo
class EchoFx final : public Node {
public:
    EchoFx() : Node("fx.time.echo", 1) {
        addFloat("echo_time", "Echo Time (seconds)", -0.033f, -2.0f, 2.0f);
        addFloat("num_echoes", "Number of Echoes", 3.0f, 0.0f, 16.0f);
        addFloat("starting_intensity", "Starting Intensity", 1.0f, 0.0f, 2.0f);
        addFloat("decay", "Decay", 0.5f, 0.0f, 1.0f);
        addChoice("echo_operator", "Echo Operator",
                  {"Add", "Maximum", "Minimum", "Screen", "Composite in Back", "Composite in Front", "Blend"}, 0);
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const int nEcho = std::clamp(static_cast<int>(std::lround(getFloat("num_echoes", ctx.time))), 0, 16);
        const float startInt = std::max(0.0f, getFloat("starting_intensity", ctx.time));
        const float decay = clamp01(getFloat("decay", ctx.time));
        const int op = std::clamp(static_cast<int>(std::lround(getFloat("echo_operator", ctx.time))), 0, 6);

        std::vector<ConstImagePtr> echoes;
        for (int k = 1; k <= nEcho; ++k) {
            const auto it = ctx.externals.find("echo_" + std::to_string(k));
            if (it != ctx.externals.end() && it->second && it->second->width() == w && it->second->height() == h)
                echoes.push_back(it->second);
        }

        float w0 = startInt;
        std::vector<float> weights;
        weights.reserve(echoes.size());
        float curW = startInt;
        float sumW = startInt;
        for (size_t k = 0; k < echoes.size(); ++k) {
            curW *= decay;
            weights.push_back(curW);
            sumW += curW;
        }
        if (op == 6 && sumW > 1e-6f) {
            w0 /= sumW;
            for (float& wk : weights) wk /= sumW;
        }

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    Color acc = src.pixel(x, static_cast<int>(y)) * w0;
                    acc.a = clamp01(acc.a);
                    for (size_t k = 0; k < echoes.size(); ++k) {
                        const Color s = echoes[k]->pixel(x, static_cast<int>(y)) * weights[k];
                        if (op == 0) {
                            acc = {acc.r + s.r, acc.g + s.g, acc.b + s.b, clamp01(acc.a + s.a)};
                        } else if (op == 1) {
                            acc = {std::max(acc.r, s.r), std::max(acc.g, s.g), std::max(acc.b, s.b), std::max(acc.a, s.a)};
                        } else if (op == 2) {
                            acc = {std::min(acc.r, s.r), std::min(acc.g, s.g), std::min(acc.b, s.b), std::min(acc.a, s.a)};
                        } else if (op == 3) {
                            const float ar = clamp01(acc.r), ag = clamp01(acc.g), ab = clamp01(acc.b), aa = clamp01(acc.a);
                            const float sr = clamp01(s.r), sg = clamp01(s.g), sb = clamp01(s.b), sa = clamp01(s.a);
                            acc = {ar + sr - ar * sr, ag + sg - ag * sg, ab + sb - ab * sb, aa + sa - aa * sa};
                        } else if (op == 4) {
                            const float inv = 1.0f - clamp01(acc.a);
                            acc = {acc.r + s.r * inv, acc.g + s.g * inv, acc.b + s.b * inv, acc.a + s.a * inv};
                        } else if (op == 5) {
                            const float inv = 1.0f - clamp01(s.a);
                            acc = {s.r + acc.r * inv, s.g + acc.g * inv, s.b + acc.b * inv, s.a + acc.a * inv};
                        } else {
                            acc = {acc.r + s.r, acc.g + s.g, acc.b + s.b, acc.a + s.a};
                        }
                    }
                    out->setPixel(x, static_cast<int>(y), acc);
                }
        });
        return out;
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const int w = in[0]->width(), h = in[0]->height();
        const int nEcho = std::clamp(static_cast<int>(std::lround(getFloat("num_echoes", ctx.time))), 0, 16);
        const float startInt = std::max(0.0f, getFloat("starting_intensity", ctx.time));
        const float decay = clamp01(getFloat("decay", ctx.time));
        const int op = std::clamp(static_cast<int>(std::lround(getFloat("echo_operator", ctx.time))), 0, 6);

        std::vector<ConstImagePtr> echoes;
        for (int k = 1; k <= nEcho; ++k) {
            const auto it = ctx.externals.find("echo_" + std::to_string(k));
            if (it != ctx.externals.end() && it->second && it->second->width() == w && it->second->height() == h)
                echoes.push_back(it->second);
        }

        float w0 = startInt;
        std::vector<float> weights;
        weights.reserve(echoes.size());
        float curW = startInt;
        float sumW = startInt;
        for (size_t k = 0; k < echoes.size(); ++k) {
            curW *= decay;
            weights.push_back(curW);
            sumW += curW;
        }
        if (op == 6 && sumW > 1e-6f) {
            w0 /= sumW;
            for (float& wk : weights) wk /= sumW;
        }

        auto acc = fxMissing2Kernel(dev, *in[0], 1, 0, {w0});
        for (size_t k = 0; k < echoes.size(); ++k) {
            auto eTex = dev.upload(*echoes[k]);
            acc = fxMissing2Kernel(dev, *acc, 0, op, {weights[k]}, eTex.get());
        }
        return acc;
    }
};

// ================================================================ 2. Auto Reframe
Vec2 estimateSaliencyCentroid(const Image& img) {
    constexpr int GW = 32, GH = 18;
    float lum[GW * GH];
    float rr[GW * GH], gg[GW * GH], bb[GW * GH];
    const float W = static_cast<float>(img.width());
    const float H = static_cast<float>(img.height());
    double meanR = 0.0, meanG = 0.0, meanB = 0.0;
    for (int gy = 0; gy < GH; ++gy) {
        const float fy = (static_cast<float>(gy) + 0.5f) / static_cast<float>(GH) * H;
        for (int gx = 0; gx < GW; ++gx) {
            const float fx = (static_cast<float>(gx) + 0.5f) / static_cast<float>(GW) * W;
            const Color c = sampleClamped(img, {fx, fy});
            const float r = c.a > 1e-6f ? linearToSrgb(c.r / c.a) : 0.0f;
            const float g = c.a > 1e-6f ? linearToSrgb(c.g / c.a) : 0.0f;
            const float b = c.a > 1e-6f ? linearToSrgb(c.b / c.a) : 0.0f;
            const int i = gy * GW + gx;
            rr[i] = r; gg[i] = g; bb[i] = b;
            lum[i] = (0.2126f * r + 0.7152f * g + 0.0722f * b) * c.a;
            meanR += r; meanG += g; meanB += b;
        }
    }
    const float invN = 1.0f / static_cast<float>(GW * GH);
    const float mR = static_cast<float>(meanR) * invN;
    const float mG = static_cast<float>(meanG) * invN;
    const float mB = static_cast<float>(meanB) * invN;

    double sumW = 0.0, sumX = 0.0, sumY = 0.0;
    for (int gy = 1; gy < GH - 1; ++gy) {
        const float ny = (static_cast<float>(gy) + 0.5f) / static_cast<float>(GH);
        for (int gx = 1; gx < GW - 1; ++gx) {
            const float nx = (static_cast<float>(gx) + 0.5f) / static_cast<float>(GW);
            const int i = gy * GW + gx;
            const float gxDiff = std::fabs(lum[i + 1] - lum[i - 1]);
            const float gyDiff = std::fabs(lum[i + GW] - lum[i - GW]);
            const float dr = rr[i] - mR, dg = gg[i] - mG, db = bb[i] - mB;
            const float colorContrast = std::sqrt(dr * dr + dg * dg + db * db);
            const float w = gxDiff + gyDiff + colorContrast * colorContrast * 2.0f;
            sumW += w;
            sumX += w * nx;
            sumY += w * ny;
        }
    }
    if (sumW <= 1e-6) return {0.5f, 0.5f};
    return {clamp01(static_cast<float>(sumX / sumW)), clamp01(static_cast<float>(sumY / sumW))};
}

class AutoReframeFx final : public Node {
public:
    AutoReframeFx() : Node("fx.transform.auto_reframe", 1) {
        addChoice("motion_preset", "Motion Preset", {"Slower Motion", "Default", "Faster Motion"}, 1);
        addChoice("aspect", "Aspect",
                  {"Match Sequence", "9:16 Vertical", "1:1 Square", "4:5 Vertical", "16:9 Horizontal"}, 0);
        addVec2("reframe_offset", "Reframe Offset", {0.0f, 0.0f});
        addFloat("reframe_scale", "Reframe Scale", 100.0f, 10.0f, 400.0f);
        addFloat("reframe_rotation", "Reframe Rotation", 0.0f, -360.0f, 360.0f);
        addBool("analyze_again", "Analyze again", false);
    }

    AffineSpec buildSpec(const RenderContext& ctx, int w, int h, const Image* sampleForSaliency) const {
        const float W = static_cast<float>(w), H = static_cast<float>(h);
        const int aspectIdx = std::clamp(static_cast<int>(std::lround(getFloat("aspect", ctx.time))), 0, 4);
        const Vec2 userOff = pxv("reframe_offset", ctx);
        const float scale = std::max(0.1f, getFloat("reframe_scale", ctx.time) / 100.0f);
        const float rotRad = degToRad(getFloat("reframe_rotation", ctx.time));

        AffineSpec a;
        float autoShiftX = 0.0f, autoShiftY = 0.0f;
        if (aspectIdx >= 1) {
            static constexpr float kAspects[5] = {0.0f, 9.0f / 16.0f, 1.0f, 4.0f / 5.0f, 16.0f / 9.0f};
            const float targetAR = kAspects[aspectIdx];
            const float srcAR = W / std::max(1.0f, H);
            float cropW = W, cropH = H;
            if (targetAR < srcAR) {
                cropW = H * targetAR;
            } else {
                cropH = W / targetAR;
            }
            a.crop[0] = (W - cropW) * 0.5f;
            a.crop[1] = (H - cropH) * 0.5f;
            a.crop[2] = (W + cropW) * 0.5f;
            a.crop[3] = (H + cropH) * 0.5f;

            if (sampleForSaliency) {
                const Vec2 c = estimateSaliencyCentroid(*sampleForSaliency);
                const float maxPanX = std::max(0.0f, (W - cropW) * 0.5f);
                const float maxPanY = std::max(0.0f, (H - cropH) * 0.5f);
                // Pan source so subject centroid moves toward the center of the cropped frame.
                autoShiftX = std::clamp((0.5f - c.x) * W, -maxPanX, maxPanX);
                autoShiftY = std::clamp((0.5f - c.y) * H, -maxPanY, maxPanY);
            }
        }

        // Inverse transform from output pixel (x,y) to source pixel (sx,sy):
        // Forward: p_out = center + R(rot) * scale * (p_src - center) + totalShift
        // Inverse: p_src = center + R(-rot) * (1/scale) * (p_out - center - totalShift)
        const float cx = W * 0.5f, cy = H * 0.5f;
        const float tx = autoShiftX + userOff.x;
        const float ty = autoShiftY + userOff.y;
        const float invS = 1.0f / scale;
        const float cs = std::cos(-rotRad) * invS;
        const float sn = std::sin(-rotRad) * invS;
        a.m[0] = cs;
        a.m[1] = -sn;
        a.m[2] = cx - (cs * (cx + tx) - sn * (cy + ty));
        a.m[3] = sn;
        a.m[4] = cs;
        a.m[5] = cy - (sn * (cx + tx) + cs * (cy + ty));
        a.clampEdge = false;
        return a;
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const AffineSpec a = buildSpec(ctx, in[0]->width(), in[0]->height(), in[0].get());
        return applyAffineCpu(*in[0], a);
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const int aspectIdx = std::clamp(static_cast<int>(std::lround(getFloat("aspect", ctx.time))), 0, 4);
        Image downloaded;
        const Image* saliencySrc = nullptr;
        if (aspectIdx >= 1) {
            downloaded = dev.download(*in[0]);
            saliencySrc = &downloaded;
        }
        const AffineSpec a = buildSpec(ctx, in[0]->width(), in[0]->height(), saliencySrc);
        return applyAffineGpu(dev, *in[0], a);
    }
};

// ================================================================ 3. Morph Cut (Optical Flow transition)
class MorphCutNode final : public Node {
public:
    MorphCutNode() : Node("transition.morph_cut", 2) {
        addFloat("progress", "Progress", 0.5f, 0.0f, 1.0f);
        addFloat("start", "Start", 0.0f, 0.0f, 100.0f);
        addFloat("end", "End", 100.0f, 0.0f, 100.0f);
        addBool("reverse", "Reverse", false);
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const int w = in[0] ? in[0]->width() : in[1] ? in[1]->width() : ctx.outWidth();
        const int h = in[0] ? in[0]->height() : in[1] ? in[1]->height() : ctx.outHeight();
        const Image a = in[0] ? *in[0] : Image(w, h);
        const Image b = in[1] ? *in[1] : Image(w, h);
        const float t = effectiveProgress(ctx.time);
        if (t <= 1e-4f) return std::make_shared<Image>(a);
        if (t >= 1.0f - 1e-4f) return std::make_shared<Image>(b);
        const interp::FlowPair flow = interp::computeFlowPair(a, b);
        return std::make_shared<Image>(interp::warpInBetween(a, b, flow, t));
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0] || !in[1] || in[0]->width() != in[1]->width() || in[0]->height() != in[1]->height()) return nullptr;
        const float t = effectiveProgress(ctx.time);
        if (t <= 1e-4f) return dev.copy(*in[0]);
        if (t >= 1.0f - 1e-4f) return dev.copy(*in[1]);
        const Image a = dev.download(*in[0]);
        const Image b = dev.download(*in[1]);
        const interp::FlowPair flow = interp::computeFlowPair(a, b);
        const Image warped = interp::warpInBetweenGpu(dev, a, b, flow, t);
        return dev.upload(warped);
    }

private:
    float effectiveProgress(Time t) const {
        const float s = clamp01(getFloat("start", t) / 100.0f);
        const float e = clamp01(getFloat("end", t) / 100.0f);
        const bool rev = getFloat("reverse", t) > 0.5f;
        const float raw = clamp01(getFloat("progress", t));
        const float p = rev ? (1.0f - raw) : raw;
        return clamp01(lerp(s, e, p));
    }
};

// ================================================================ 4. Object Mask
struct MaskModel {
    float fg[3] = {0.5f, 0.5f, 0.5f};
    float bg[3] = {0.0f, 0.0f, 0.0f};
    float cx = 0.0f, cy = 0.0f;
    float radius = 1.0f;
    float softWidth = 0.25f;
    float expBias = 0.0f;
};

MaskModel estimateObjectMaskModel(const Image& src, Vec2 seed, float expansionPx) {
    MaskModel m;
    const float W = static_cast<float>(src.width());
    const float H = static_cast<float>(src.height());
    m.cx = std::clamp(seed.x, 0.0f, W);
    m.cy = std::clamp(seed.y, 0.0f, H);
    m.radius = std::max(1.0f, 0.35f * std::min(W, H));
    m.softWidth = 0.22f;
    m.expBias = expansionPx / std::max(1.0f, 0.25f * std::max(W, H));

    auto sampleSrgb = [&](float fx, float fy, float out[3]) -> float {
        const Color c = sampleClamped(src, {fx, fy});
        if (c.a <= 1e-6f) return 0.0f;
        out[0] = linearToSrgb(c.r / c.a);
        out[1] = linearToSrgb(c.g / c.a);
        out[2] = linearToSrgb(c.b / c.a);
        return c.a;
    };

    // Foreground: 5x5 patch around seed point (scale-invariant relative radius).
    const float patchR = 0.05f * std::min(W, H);
    double fgAcc[3] = {0, 0, 0}, fgW = 0.0;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            float rgb[3] = {0.0f, 0.0f, 0.0f};
            const float w = sampleSrgb(m.cx + static_cast<float>(dx) * 0.5f * patchR,
                                       m.cy + static_cast<float>(dy) * 0.5f * patchR, rgb);
            for (int c = 0; c < 3; ++c) fgAcc[c] += rgb[c] * w;
            fgW += w;
        }
    }
    if (fgW > 1e-6) {
        for (int c = 0; c < 3; ++c) m.fg[c] = static_cast<float>(fgAcc[c] / fgW);
    }

    // Background: fixed 24-point ring at 4% inset from the frame border.
    double bgAcc[3] = {0, 0, 0}, bgW = 0.0;
    constexpr int kPerEdge = 6;
    for (int i = 0; i < kPerEdge; ++i) {
        const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(kPerEdge);
        const Vec2 pts[4] = {{u * W, 0.04f * H}, {u * W, 0.96f * H}, {0.04f * W, u * H}, {0.96f * W, u * H}};
        for (const Vec2& pt : pts) {
            float rgb[3] = {0.0f, 0.0f, 0.0f};
            const float w = sampleSrgb(pt.x, pt.y, rgb);
            for (int c = 0; c < 3; ++c) bgAcc[c] += rgb[c] * w;
            bgW += w;
        }
    }
    if (bgW > 1e-6) {
        for (int c = 0; c < 3; ++c) m.bg[c] = static_cast<float>(bgAcc[c] / bgW);
    }
    return m;
}

class ObjectMaskFx final : public Node {
public:
    ObjectMaskFx() : Node("fx.keying.object_mask", 1) {
        addChoice("object", "Object", {"Center Subject", "Foreground", "Custom Point"}, 0);
        addVec2("seed_point", "Select object", {960.0f, 540.0f});
        addChoice("track", "Track", {"Forward and Back", "Forward", "Backward"}, 0);
        addFloat("mask_feather", "Mask Feather", 10.0f, 0.0f, 200.0f);
        addFloat("mask_expansion", "Mask Expansion", 0.0f, -100.0f, 100.0f);
        addFloat("mask_opacity", "Mask Opacity", 100.0f, 0.0f, 100.0f);
        addBool("inverted", "Inverted", false);
    }

    Vec2 targetSeed(const RenderContext& ctx, int w, int h) const {
        const int obj = std::clamp(static_cast<int>(std::lround(getFloat("object", ctx.time))), 0, 2);
        if (obj == 2) return pxv("seed_point", ctx);
        return {static_cast<float>(w) * 0.5f, static_cast<float>(h) * 0.5f};
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const float op = clamp01(getFloat("mask_opacity", ctx.time) / 100.0f);
        if (op <= 1e-4f) return copyOf(in[0]);

        const MaskModel m = estimateObjectMaskModel(src, targetSeed(ctx, w, h), px("mask_expansion", ctx));
        const float feather = std::max(0.0f, px("mask_feather", ctx));
        const bool inv = getFloat("inverted", ctx.time) > 0.5f;

        auto mask = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) + 0.5f - m.cy;
                for (int x = 0; x < w; ++x) {
                    const Color sp = src.pixel(x, static_cast<int>(y));
                    if (sp.a <= 1e-6f) {
                        mask->setPixel(x, static_cast<int>(y), {0, 0, 0, 0});
                        continue;
                    }
                    const float er = linearToSrgb(sp.r / sp.a);
                    const float eg = linearToSrgb(sp.g / sp.a);
                    const float eb = linearToSrgb(sp.b / sp.a);
                    const float dFg = std::sqrt((er - m.fg[0]) * (er - m.fg[0]) + (eg - m.fg[1]) * (eg - m.fg[1]) +
                                                (eb - m.fg[2]) * (eb - m.fg[2]));
                    const float dBg = std::sqrt((er - m.bg[0]) * (er - m.bg[0]) + (eg - m.bg[1]) * (eg - m.bg[1]) +
                                                (eb - m.bg[2]) * (eb - m.bg[2]));
                    const float dx = static_cast<float>(x) + 0.5f - m.cx;
                    const float rNorm = std::sqrt(dx * dx + dy * dy) / m.radius;
                    const float score = (dBg - dFg) + (0.45f - 0.55f * rNorm) + m.expBias;
                    const float mv = clamp01(score / m.softWidth + 0.5f);
                    mask->setPixel(x, static_cast<int>(y), {mv, mv, mv, mv});
                }
            }
        });
        if (feather > 0.05f) *mask = ops::gaussianBlur(*mask, feather);

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    float mv = clamp01(mask->pixel(x, static_cast<int>(y)).a);
                    if (inv) mv = 1.0f - mv;
                    const float k = lerp(1.0f, mv, op);
                    out->setPixel(x, static_cast<int>(y), src.pixel(x, static_cast<int>(y)) * k);
                }
        });
        return out;
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float op = clamp01(getFloat("mask_opacity", ctx.time) / 100.0f);
        if (op <= 1e-4f) return dev.copy(*in[0]);

        const Image cpuImg = dev.download(*in[0]);
        const MaskModel m = estimateObjectMaskModel(cpuImg, targetSeed(ctx, cpuImg.width(), cpuImg.height()),
                                                    px("mask_expansion", ctx));
        const float feather = std::max(0.0f, px("mask_feather", ctx));
        const float inv = getFloat("inverted", ctx.time) > 0.5f ? 1.0f : 0.0f;

        auto maskTex = fxMissing2Kernel(dev, *in[0], 3, 0,
                                        {m.fg[0], m.fg[1], m.fg[2], m.bg[0], m.bg[1], m.bg[2],
                                         m.cx, m.cy, m.radius, m.softWidth, m.expBias});
        if (feather > 0.05f) maskTex = dev.gaussianBlur(*maskTex, feather);
        return fxMissing2Kernel(dev, *in[0], 4, 0, {inv, op}, maskTex.get());
    }
};

// ================================================================ 5. Warp Stabilizer
Vec2 estimateJitterPixels(const Image& cur, const Image& prev, const Image& next) {
    constexpr int GW = 64, GH = 36;
    auto toGrid = [](const Image& img, float out[GW * GH]) {
        const float W = static_cast<float>(img.width());
        const float H = static_cast<float>(img.height());
        for (int y = 0; y < GH; ++y) {
            const float fy = (static_cast<float>(y) + 0.5f) / static_cast<float>(GH) * H;
            for (int x = 0; x < GW; ++x) {
                const float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(GW) * W;
                const Color c = sampleClamped(img, {fx, fy});
                out[y * GW + x] = (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b);
            }
        }
    };
    float gCur[GW * GH], gPrev[GW * GH], gNext[GW * GH], gRef[GW * GH];
    toGrid(cur, gCur);
    toGrid(prev, gPrev);
    toGrid(next, gNext);
    for (int i = 0; i < GW * GH; ++i) gRef[i] = 0.5f * (gPrev[i] + gNext[i]);

    constexpr int RX = 8, RY = 6;
    constexpr int M = 9;
    auto sad = [&](int sx, int sy) -> float {
        double acc = 0.0;
        for (int y = M; y < GH - M; ++y) {
            for (int x = M; x < GW - M; ++x) {
                acc += std::fabs(gCur[(y + sy) * GW + (x + sx)] - gRef[y * GW + x]);
            }
        }
        return static_cast<float>(acc);
    };

    int bestX = 0, bestY = 0;
    float bestCost = sad(0, 0);
    for (int sy = -RY; sy <= RY; ++sy) {
        for (int sx = -RX; sx <= RX; ++sx) {
            const float c = sad(sx, sy);
            if (c + 1e-5f < bestCost) {
                bestCost = c;
                bestX = sx;
                bestY = sy;
            }
        }
    }
    // Parabolic sub-pixel refinement along x and y.
    float subX = static_cast<float>(bestX);
    float subY = static_cast<float>(bestY);
    if (bestX > -RX && bestX < RX) {
        const float cm = sad(bestX - 1, bestY), c0 = bestCost, cp = sad(bestX + 1, bestY);
        const float denom = 2.0f * (cm - 2.0f * c0 + cp);
        if (std::fabs(denom) > 1e-5f) subX += std::clamp((cm - cp) / denom, -0.5f, 0.5f);
    }
    if (bestY > -RY && bestY < RY) {
        const float cm = sad(bestX, bestY - 1), c0 = bestCost, cp = sad(bestX, bestY + 1);
        const float denom = 2.0f * (cm - 2.0f * c0 + cp);
        if (std::fabs(denom) > 1e-5f) subY += std::clamp((cm - cp) / denom, -0.5f, 0.5f);
    }
    // If cur is shifted by (+subX, +subY) relative to ref, gCur[y+subY, x+subX] matches gRef[y, x].
    return {subX * (static_cast<float>(cur.width()) / static_cast<float>(GW)),
            subY * (static_cast<float>(cur.height()) / static_cast<float>(GH))};
}

class WarpStabilizerFx final : public Node {
public:
    WarpStabilizerFx() : Node("fx.distort.warp_stabilizer", 1) {
        addChoice("result", "Result", {"Smooth Motion", "No Motion"}, 0);
        addFloat("smoothness", "Smoothness", 50.0f, 0.0f, 100.0f);
        addChoice("method", "Method", {"Position", "Position, Scale, Rotation", "Perspective", "Subspace Warp"}, 3);
        addBool("preserve_scale", "Preserve Scale", false);
        addChoice("framing", "Framing",
                  {"Stabilize Only", "Stabilize, Crop", "Stabilize, Crop, Auto-scale", "Stabilize, Synthesize Edges"}, 2);
        addFloat("max_scale", "Maximum Scale", 115.0f, 100.0f, 400.0f);
        addFloat("action_safe_margin", "Action-Safe Margin", 0.0f, 0.0f, 50.0f);
        addBool("detailed_analysis", "Detailed Analysis", false);
        addChoice("rolling_shutter", "Rolling Shutter Ripple", {"Automatic Reduction", "Enhanced Reduction"}, 0);
        addFloat("extra_scale", "Additional Scale", 100.0f, 10.0f, 400.0f);
        addString("analysis", "Analysis", "");  // the steps the camera made (qd/effects/Stabilize.h); empty: not looked at yet
    }

    // What takes the shake out of the frame at ctx.mediaTime, from the analysis; nothing when that frame was not analysed.
    struct Steady {
        std::shared_ptr<const stabilize::Solved> solved;
        stabilize::Fix fix;
        float keep = 1;  // of the picture, what is left when its edges are cut off
        bool mirrored = false;
    };
    std::optional<Steady> steady(const RenderContext& ctx) {
        const std::string& text = getString("analysis");
        if (text.empty()) return std::nullopt;
        const Time t = ctx.time;
        const auto pick = [&](const char* key, int most) { return std::clamp(int(std::lround(getFloat(key, t))), 0, most); };
        stabilize::Settings s;
        s.still = pick("result", 1) == 1;
        s.smoothness = std::max(0.0f, getFloat("smoothness", t) / 100);
        s.method = static_cast<stabilize::Method>(pick("method", 3));
        s.preserveScale = getFloat("preserve_scale", t) > 0.5f;
        s.ripple = pick("rolling_shutter", 1) == 1;
        s.framing = static_cast<stabilize::Framing>(pick("framing", 3));
        s.maxScale = std::max(1.0f, getFloat("max_scale", t) / 100);
        s.extraScale = std::max(0.1f, getFloat("extra_scale", t) / 100);
        s.margin = std::clamp(getFloat("action_safe_margin", t) / 100, 0.0f, 0.4f);
        const std::string which = std::to_string(std::hash<std::string>{}(text)) + ":" + std::to_string(text.size());
        const auto track = m_track.get(which, [&]() -> std::shared_ptr<const stabilize::Track> {
            auto read = stabilize::read(text);
            if (!read) {
                QD_WARN("Warp Stabilizer: {}", read.error().message);
                return nullptr;
            }
            return std::make_shared<const stabilize::Track>(std::move(read.value()));
        });
        if (!track) return std::nullopt;
        const std::string how = which + "|" + std::to_string(s.still) + std::to_string(int(s.method)) + std::to_string(s.preserveScale) + std::to_string(s.ripple) + std::to_string(int(s.framing)) + "|" +
                                std::to_string(s.smoothness) + "|" + std::to_string(s.maxScale) + "|" + std::to_string(s.extraScale) + "|" + std::to_string(s.margin);
        Steady out;
        out.solved = m_solved.get(how, [&] { return std::make_shared<const stabilize::Solved>(stabilize::solve(*track, s)); });
        if (!out.solved || !out.solved->at(ctx.mediaTime, false, out.fix)) return std::nullopt;
        out.keep = s.framing == stabilize::Framing::Crop ? 1 / std::max(1.0f, out.solved->needed) : 10;
        out.mirrored = s.framing == stabilize::Framing::SynthesizeEdges;
        return out;
    }

    static Image straightened(const Image& src, const Steady& s) {
        const int w = src.width(), h = src.height();
        const float W = float(w), H = float(h);
        std::array<float, 9> m{};
        for (std::size_t i = 0; i < 9; ++i) m[i] = float(s.fix.from[i]);
        const auto weights = [](float t) { return std::array<float, 4>{((-0.5f * t + 1) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1, ((-1.5f * t + 2) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t}; };
        Image out = Image::uninitialized(w, h);
        float* to = out.data();
        const float* from = src.data();
        JobSystem::instance().parallelFor(0, std::size_t(h), 8, [&](std::size_t y0, std::size_t y1) {
            for (std::size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    float* o = to + (y * std::size_t(w) + std::size_t(x)) * 4;
                    o[0] = o[1] = o[2] = o[3] = 0;
                    const float px = (float(x) + 0.5f - W * 0.5f) / W, py = (float(y) + 0.5f - H * 0.5f) / W;
                    if (std::fabs(px) > 0.5f * s.keep || std::fabs(py) > 0.5f * H / W * s.keep) continue;
                    const float q = m[6] * px + m[7] * py + m[8], k = 1 / (std::fabs(q) < 1e-6f ? 1e-6f : q);
                    float sx = (m[0] * px + m[1] * py + m[2]) * k, sy = (m[3] * px + m[4] * py + m[5]) * k;
                    if (s.fix.bent) {
                        const auto d = stabilize::partsAt(s.fix.parts, sx + 0.5f, sy * W / H + 0.5f);
                        sx -= d[0], sy -= d[1];
                    }
                    float fx = sx * W + W * 0.5f - 0.5f, fy = sy * W + H * 0.5f - 0.5f, cover = 1;
                    if (!s.mirrored) cover = std::clamp(std::min({fx, W - 1 - fx, fy, H - 1 - fy}) + 1, 0.0f, 1.0f);
                    if (cover <= 0) continue;
                    if (s.mirrored) {
                        fx = fx < 0 ? -fx : fx > W - 1 ? 2 * (W - 1) - fx : fx;
                        fy = fy < 0 ? -fy : fy > H - 1 ? 2 * (H - 1) - fy : fy;
                    }
                    const int x0 = int(std::floor(fx)), yy = int(std::floor(fy));
                    const auto kx = weights(fx - float(x0)), ky = weights(fy - float(yy));
                    for (int j = 0; j < 4; ++j) {
                        const float* row = from + std::size_t(std::clamp(yy - 1 + j, 0, h - 1)) * std::size_t(w) * 4;
                        for (int i = 0; i < 4; ++i) {
                            const float* c = row + std::size_t(std::clamp(x0 - 1 + i, 0, w - 1)) * 4;
                            const float g = kx[std::size_t(i)] * ky[std::size_t(j)];
                            for (int n = 0; n < 4; ++n) o[n] += c[n] * g;
                        }
                    }
                    for (int n = 0; n < 4; ++n) o[n] = std::max(o[n], 0.0f) * cover;
                }
        });
        return out;
    }

    AffineSpec buildSpec(const RenderContext& ctx, int w, int h, const Image* curImg) const {
        const float W = static_cast<float>(w), H = static_cast<float>(h);
        const int resultMode = std::clamp(static_cast<int>(std::lround(getFloat("result", ctx.time))), 0, 1);
        const float strength = (resultMode == 1) ? 1.0f : clamp01(getFloat("smoothness", ctx.time) / 100.0f);
        const bool preserveScale = getFloat("preserve_scale", ctx.time) > 0.5f;
        const int framing = std::clamp(static_cast<int>(std::lround(getFloat("framing", ctx.time))), 0, 3);
        const float maxScale = std::max(1.0f, getFloat("max_scale", ctx.time) / 100.0f);
        const float marginFrac = clamp01(getFloat("action_safe_margin", ctx.time) / 100.0f);

        Vec2 jitter{0.0f, 0.0f};
        const auto itPrev = ctx.externals.find("stab_prev");
        const auto itNext = ctx.externals.find("stab_next");
        if (curImg && itPrev != ctx.externals.end() && itPrev->second && itNext != ctx.externals.end() && itNext->second) {
            jitter = estimateJitterPixels(*curImg, *itPrev->second, *itNext->second);
        }
        const float corrX = jitter.x * strength;
        const float corrY = jitter.y * strength;

        float scale = 1.0f;
        AffineSpec a;
        a.clampEdge = (framing == 3);
        if (framing == 1) {
            const float mx = std::fabs(corrX) + marginFrac * W * 0.5f;
            const float my = std::fabs(corrY) + marginFrac * H * 0.5f;
            if (mx > 0.0f || my > 0.0f) {
                a.crop[0] = std::min(W * 0.49f, mx);
                a.crop[1] = std::min(H * 0.49f, my);
                a.crop[2] = std::max(W * 0.51f, W - mx);
                a.crop[3] = std::max(H * 0.51f, H - my);
            }
        } else if (framing == 2 && !preserveScale) {
            const float needW = W / std::max(1.0f, W - 2.0f * std::fabs(corrX) - marginFrac * W);
            const float needH = H / std::max(1.0f, H - 2.0f * std::fabs(corrY) - marginFrac * H);
            scale = std::clamp(std::max(needW, needH), 1.0f, maxScale);
        }

        // To undo jitter (+corrX, +corrY) where cur(x + corrX, y + corrY) matches ref(x, y):
        // Output pixel (x, y) samples source at center + (1/scale) * (p - center) + (corrX, corrY).
        const float cx = W * 0.5f, cy = H * 0.5f;
        const float invS = 1.0f / scale;
        a.m[0] = invS;
        a.m[1] = 0.0f;
        a.m[2] = cx * (1.0f - invS) + corrX;
        a.m[3] = 0.0f;
        a.m[4] = invS;
        a.m[5] = cy * (1.0f - invS) + corrY;
        return a;
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        if (const auto s = steady(ctx)) return std::make_shared<Image>(straightened(*in[0], *s));
        if (!getString("analysis").empty()) return std::make_shared<Image>(*in[0]);  // outside of what was analysed
        const AffineSpec a = buildSpec(ctx, in[0]->width(), in[0]->height(), in[0].get());
        return applyAffineCpu(*in[0], a);
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        if (const auto s = steady(ctx)) {
            const int w = in[0]->width(), h = in[0]->height();
            std::vector<float> numbers;
            for (const double v : s->fix.from) numbers.push_back(float(v));
            for (const auto& part : s->fix.parts) numbers.push_back(part[0]), numbers.push_back(part[1]);
            const auto table = dev.uploadBytes(numbers.data(), numbers.size() * sizeof(float));
            auto out = dev.create(w, h);
            struct Push { int w, h, bent, edge, across, down; float keep, pad; } pc{w, h, s->fix.bent, s->mirrored, stabilize::kAcross, stabilize::kDown, s->keep, 0};
            dev.dispatch({"stabilize", {out.get(), in[0], table.get()}, &pc, sizeof pc, {}, (w + 15) / 16, (h + 15) / 16});
            return out;
        }
        if (!getString("analysis").empty()) return dev.copy(*in[0]);
        const bool hasNeighbors = ctx.externals.count("stab_prev") && ctx.externals.count("stab_next");
        Image downloaded;
        const Image* curPtr = nullptr;
        if (hasNeighbors) {
            downloaded = dev.download(*in[0]);
            curPtr = &downloaded;
        }
        const AffineSpec a = buildSpec(ctx, in[0]->width(), in[0]->height(), curPtr);
        return applyAffineGpu(dev, *in[0], a);
    }

private:
    Remembered<stabilize::Track> m_track;
    Remembered<stabilize::Solved> m_solved;
};

template <typename T> NodeRegistry::Factory make() { return [] { return std::make_shared<T>(); }; }

} // namespace

void registerVideoEffectsBatch2(NodeRegistry& r) {
    r.add("fx.time.echo", "Echo", "Time", make<EchoFx>(), "Echo");
    r.add("fx.transform.auto_reframe", "Auto Reframe", "Transform", make<AutoReframeFx>(), "Auto Reframe");
    r.add("transition.morph_cut", "Morph Cut", "Dissolve", make<MorphCutNode>(), "Morph Cut", "transition");
    r.add("fx.keying.object_mask", "Object Mask", "Keying", make<ObjectMaskFx>(), "Object Mask");
    r.add("fx.distort.warp_stabilizer", "Warp Stabilizer", "Distort", make<WarpStabilizerFx>(), "Warp Stabilizer");
}

} // namespace qd

// Draft Core engine (EffectDraft Suite) - video transitions.
// Every transition is a 2-input node (A = outgoing, B = incoming) with a "progress" param 0..1.
#include <algorithm>
#include <cmath>

#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

namespace qd {

namespace {

struct Pair {
    Image a, b;
};
Pair inputs(const RenderContext& ctx, std::span<const ConstImagePtr> in) {
    int w = in[0] ? in[0]->width() : in[1] ? in[1]->width() : ctx.outWidth();
    int h = in[0] ? in[0]->height() : in[1] ? in[1]->height() : ctx.outHeight();
    return {in[0] ? *in[0] : Image(w, h), in[1] ? *in[1] : Image(w, h)};
}

class TransitionNode : public Node {
public:
    explicit TransitionNode(std::string type) : Node(std::move(type), 2) { addFloat("progress", "Progress", 0.5f, 0, 1); }
protected:
    float progress(Time t) const { return clamp01(getFloat("progress", t)); }
};

// Runs engine/shaders/transition.comp (per-pixel transitions) on A and B.
gpu::TexturePtr transitionKernel(gpu::Device& dev, gpu::Texture& a, gpu::Texture& b, int mode, std::initializer_list<float> p) {
    struct { int w, h, mode, pad; float p[8]; } pc{a.width(), a.height(), mode, 0, {}};
    std::copy(p.begin(), p.end(), pc.p);
    auto out = dev.create(a.width(), a.height());
    dev.dispatch({"transition", {out.get(), &a, &b}, &pc, sizeof(pc), {}, (a.width() + 15) / 16, (a.height() + 15) / 16});
    return out;
}
bool sameSize(gpu::Texture* a, gpu::Texture* b) { return a && b && a->width() == b->width() && a->height() == b->height(); }

class GammaDissolveNode final : public TransitionNode {
public:
    GammaDissolveNode() : TransitionNode("transition.cross_dissolve_gamma") {}
    // Mixes display-encoded values (how many NLEs do a Cross Dissolve - a slightly darker midpoint).
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time);
        auto out = std::make_shared<Image>(a.width(), a.height());
        for (size_t i = 0; i < out->pixelCount(); ++i) {
            const float* pa = a.data() + i * 4; const float* pb = b.data() + i * 4; float* po = out->data() + i * 4;
            float alpha = pa[3] + (pb[3] - pa[3]) * t;
            for (int c = 0; c < 3; ++c) {
                float ea = pa[3] > 0 ? linearToSrgb(pa[c] / pa[3]) : 0, eb = pb[3] > 0 ? linearToSrgb(pb[c] / pb[3]) : 0;
                po[c] = srgbToLinear(ea + (eb - ea) * t) * alpha;
            }
            po[3] = alpha;
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        return transitionKernel(dev, *in[0], *in[1], 1, {progress(ctx.time)});
    }
};

class LightCutsSlashNode final : public TransitionNode {
public:
    LightCutsSlashNode() : TransitionNode("transition.light_cuts_slash") {
        addFloat("start", "Start", 0.0f, 0.0f, 100.0f);
        addFloat("end", "End", 100.0f, 0.0f, 100.0f);
        addBool("reverse", "Reverse", false);
        addFloat("angle", "Angle", 25.0f, -180.0f, 180.0f);
        addFloat("slash_count", "Slash Count", 2.0f, 1.0f, 8.0f);
        addFloat("slash_width", "Slash Width", 28.0f, 1.0f, 100.0f);
        addFloat("edge_glow", "Edge Glow", 40.0f, 0.0f, 100.0f);
        addColor("color", "Colour", {240.0f / 255.0f, 163.0f / 255.0f, 74.0f / 255.0f, 1.0f}).coded = true;
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        const float t = effectiveProgress(ctx.time);
        if (t <= 1e-5f) return std::make_shared<Image>(a);
        if (t >= 1.0f - 1e-5f) return std::make_shared<Image>(b);

        const int w = a.width(), h = a.height();
        const float W = static_cast<float>(w), H = static_cast<float>(h);
        const float rad = degToRad(getFloat("angle", ctx.time));
        const float dx = std::cos(rad), dy = std::sin(rad);
        const float halfSpan = std::max(1e-4f, 0.5f * (std::fabs(dx) * W + std::fabs(dy) * H));
        const float sw = std::max(0.01f, clamp01(getFloat("slash_width", ctx.time) / 100.0f) * 0.25f);
        const int count = std::clamp(static_cast<int>(std::floor(getFloat("slash_count", ctx.time) + 0.5f)), 1, 8);
        const float edgeGlow = clamp01(getFloat("edge_glow", ctx.time) / 100.0f);
        const Color c = getColor("color", ctx.time);
        const float lr = srgbToLinear(c.r), lg = srgbToLinear(c.g), lb = srgbToLinear(c.b);

        const float ease = t * t * (3.0f - 2.0f * t);
        const float front = lerp(-sw, 1.0f + sw, ease);
        const float feather = std::max(0.004f, sw * 0.12f);
        const float env = std::sin(kPi * t);
        const float spacing = sw * 0.85f;
        const float coreDenom = std::max(1e-5f, (sw * 0.22f) * (sw * 0.22f));
        const float haloDenom = std::max(1e-5f, (sw * 0.65f) * (sw * 0.65f));

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        for (int y = 0; y < h; ++y) {
            const float ry = static_cast<float>(y) + 0.5f - H * 0.5f;
            for (int x = 0; x < w; ++x) {
                const float rx = static_cast<float>(x) + 0.5f - W * 0.5f;
                const float u = (rx * dx + ry * dy) / (2.0f * halfSpan) + 0.5f;
                const float reveal = clamp01((front - u) / feather + 0.5f);
                Color o = lerp(a.pixel(x, y), b.pixel(x, y), reveal);
                float glow = 0.0f;
                for (int k = 0; k < count; ++k) {
                    const float offset = (static_cast<float>(k) - static_cast<float>(count - 1) * 0.5f) * spacing;
                    const float d = std::fabs(u - (front + offset));
                    const float core = std::exp(-(d * d) / coreDenom);
                    const float halo = std::exp(-(d * d) / haloDenom) * edgeGlow;
                    glow += (core * 0.85f + halo * 0.65f);
                }
                glow = std::min(glow * env, 2.0f);
                const float alpha = std::max(o.a, clamp01(glow * 0.5f));
                o.r += lr * glow * alpha;
                o.g += lg * glow * alpha;
                o.b += lb * glow * alpha;
                o.a = alpha;
                out->setPixel(x, y, o);
            }
        }
        return out;
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        const float t = effectiveProgress(ctx.time);
        const float rad = degToRad(getFloat("angle", ctx.time));
        const float dx = std::cos(rad), dy = std::sin(rad);
        const float sw = std::max(0.01f, clamp01(getFloat("slash_width", ctx.time) / 100.0f) * 0.25f);
        const float count = static_cast<float>(std::clamp(static_cast<int>(std::floor(getFloat("slash_count", ctx.time) + 0.5f)), 1, 8));
        const float edgeGlow = clamp01(getFloat("edge_glow", ctx.time) / 100.0f);
        const Color c = getColor("color", ctx.time);
        const float lr = srgbToLinear(c.r), lg = srgbToLinear(c.g), lb = srgbToLinear(c.b);

        struct {
            int w, h, mode, extra;
            float p[24];
        } pc{in[0]->width(), in[0]->height(), 4, 0, {t, dx, dy, count, sw, edgeGlow, lr, lg, lb}};
        auto out = dev.create(in[0]->width(), in[0]->height());
        dev.dispatch({"fx_missing1", {out.get(), in[0], in[1]}, &pc, sizeof(pc), {},
                      (in[0]->width() + 15) / 16, (in[0]->height() + 15) / 16});
        return out;
    }

private:
    float effectiveProgress(Time t) const {
        const float s = clamp01(getFloat("start", t) / 100.0f);
        const float e = clamp01(getFloat("end", t) / 100.0f);
        const bool rev = getFloat("reverse", t) > 0.5f;
        const float p = rev ? (1.0f - progress(t)) : progress(t);
        return clamp01(lerp(s, e, p));
    }
};

template <typename T> NodeRegistry::Factory make() { return [] { return std::make_shared<T>(); }; }

} // namespace

void registerTransitions(NodeRegistry& r) {
    r.add("transition.cross_dissolve_gamma", "Cross Dissolve (Display)", "Dissolve", make<GammaDissolveNode>(), "", "transition");
    r.add("transition.light_cuts_slash", "Light Cuts Slash", "Lights & Blurs", make<LightCutsSlashNode>(), "Light Cuts Slash", "transition");
}

} // namespace qd

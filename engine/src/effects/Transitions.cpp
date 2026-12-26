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

// Dip to color: A fades to the color, then the color fades to B.
class DipNode final : public TransitionNode {
public:
    DipNode(std::string type, Color c) : TransitionNode(std::move(type)) { addColor("color", "Color", c); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time);
        Image solid = ops::solid(a.width(), a.height(), getColor("color", ctx.time));
        return std::make_shared<Image>(t < 0.5f ? ops::mix(a, solid, t * 2) : ops::mix(solid, b, t * 2 - 1));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0] || !in[1]) return nullptr;
        float t = progress(ctx.time);
        Color c = getColor("color", ctx.time);
        auto solid = dev.create(in[0]->width(), in[0]->height());
        dev.fill(*solid, {c.r * c.a, c.g * c.a, c.b * c.a, c.a});
        return t < 0.5f ? dev.mix(*in[0], *solid, t * 2) : dev.mix(*solid, *in[1], t * 2 - 1);
    }
};

// Film dissolve: mix in linear light (natural, like optical film). The classic Cross Dissolve
// (transition.dissolve) mixes in linear too; Additive adds both before normalising.
class AdditiveDissolveNode final : public TransitionNode {
public:
    AdditiveDissolveNode() : TransitionNode("transition.additive_dissolve") {}
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time);
        float ka = std::min(1.0f, 2 * (1 - t)), kb = std::min(1.0f, 2 * t);
        auto out = std::make_shared<Image>(a.width(), a.height());
        for (size_t i = 0; i < out->pixelCount() * 4; ++i) out->data()[i] = std::min(1.0f, a.data()[i] * ka + b.data()[i] * kb);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        float t = progress(ctx.time);
        return transitionKernel(dev, *in[0], *in[1], 0, {std::min(1.0f, 2 * (1 - t)), std::min(1.0f, 2 * t)});
    }
};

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

// Push / Slide: geometric moves; direction 0=from right,1=from left,2=from bottom,3=from top.
class MoveNode final : public TransitionNode {
public:
    MoveNode(std::string type, bool push) : TransitionNode(std::move(type)), m_push(push) {
        addChoice("direction", "Direction", {"From Right", "From Left", "From Bottom", "From Top"}, 0);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time);
        t = t * t * (3 - 2 * t); // eased
        int d = int(std::lround(getFloat("direction", ctx.time)));
        Vec2 dir = d == 0 ? Vec2{1, 0} : d == 1 ? Vec2{-1, 0} : d == 2 ? Vec2{0, 1} : Vec2{0, -1};
        Vec2 size{float(a.width()), float(a.height())};
        Vec2 offB{dir.x * size.x * (1 - t), dir.y * size.y * (1 - t)};
        auto out = std::make_shared<Image>(a.width(), a.height());
        Vec2 offA = m_push ? Vec2{-dir.x * size.x * t, -dir.y * size.y * t} : Vec2{0, 0};
        ops::composite(*out, a, Mat3::translate({std::round(offA.x), std::round(offA.y)}));
        ops::composite(*out, b, Mat3::translate({std::round(offB.x), std::round(offB.y)}));
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        float t = progress(ctx.time);
        t = t * t * (3 - 2 * t);
        int d = int(std::lround(getFloat("direction", ctx.time)));
        Vec2 dir = d == 0 ? Vec2{1, 0} : d == 1 ? Vec2{-1, 0} : d == 2 ? Vec2{0, 1} : Vec2{0, -1};
        Vec2 size{float(in[0]->width()), float(in[0]->height())};
        Vec2 offB{dir.x * size.x * (1 - t), dir.y * size.y * (1 - t)};
        Vec2 offA = m_push ? Vec2{-dir.x * size.x * t, -dir.y * size.y * t} : Vec2{0, 0};
        auto out = dev.create(in[0]->width(), in[0]->height());
        dev.composite(*out, *in[0], Mat3::translate({std::round(offA.x), std::round(offA.y)}), 1.0f, BlendMode::Normal);
        dev.composite(*out, *in[1], Mat3::translate({std::round(offB.x), std::round(offB.y)}), 1.0f, BlendMode::Normal);
        return out;
    }
private:
    bool m_push;
};

class IrisRoundNode final : public TransitionNode {
public:
    IrisRoundNode() : TransitionNode("transition.iris_round") { addFloat("feather", "Border Feather", 4, 0, 200); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time), f = std::max(1.0f, px("feather", ctx));
        float cx = a.width() * 0.5f, cy = a.height() * 0.5f, maxR = std::sqrt(cx * cx + cy * cy) + f;
        float r = maxR * t;
        auto out = std::make_shared<Image>(a.width(), a.height());
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                float d = Vec2(x + 0.5f - cx, y + 0.5f - cy).length();
                float k = clamp01((r - d) / f + 0.5f);
                out->setPixel(x, y, lerp(a.pixel(x, y), b.pixel(x, y), k));
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        float t = progress(ctx.time), f = std::max(1.0f, px("feather", ctx));
        float cx = in[0]->width() * 0.5f, cy = in[0]->height() * 0.5f, maxR = std::sqrt(cx * cx + cy * cy) + f;
        return transitionKernel(dev, *in[0], *in[1], 2, {cx, cy, maxR * t, f});
    }
};

class BarnDoorsNode final : public TransitionNode {
public:
    BarnDoorsNode() : TransitionNode("transition.barn_doors") { addBool("vertical", "Vertical", false); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time);
        bool vert = getFloat("vertical", ctx.time) > 0.5f;
        auto out = std::make_shared<Image>(a.width(), a.height());
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                float u = vert ? (y + 0.5f) / a.height() : (x + 0.5f) / a.width();
                bool showB = std::fabs(u - 0.5f) * 2 < t;
                out->setPixel(x, y, showB ? b.pixel(x, y) : a.pixel(x, y));
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        return transitionKernel(dev, *in[0], *in[1], 3, {progress(ctx.time), getFloat("vertical", ctx.time) > 0.5f ? 1.f : 0.f});
    }
};

class CrossZoomNode final : public TransitionNode {
public:
    CrossZoomNode() : TransitionNode("transition.cross_zoom") { addFloat("strength", "Zoom Amount", 3, 1, 10); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        float t = progress(ctx.time), s = getFloat("strength", ctx.time);
        // A zooms in towards the centre, B zooms out from it; mix in the middle.
        float za = 1 + (s - 1) * t, zb = s - (s - 1) * t;
        Vec2 c{a.width() * 0.5f, a.height() * 0.5f};
        Image la(a.width(), a.height()), lb(a.width(), a.height());
        ops::composite(la, a, Mat3::translate(c) * Mat3::scale({za, za}) * Mat3::translate(c * -1.0f));
        ops::composite(lb, b, Mat3::translate(c) * Mat3::scale({zb, zb}) * Mat3::translate(c * -1.0f));
        float k = clamp01((t - 0.35f) / 0.3f);
        return std::make_shared<Image>(ops::mix(la, lb, k));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        float t = progress(ctx.time), s = getFloat("strength", ctx.time);
        float za = 1 + (s - 1) * t, zb = s - (s - 1) * t;
        Vec2 c{in[0]->width() * 0.5f, in[0]->height() * 0.5f};
        auto la = dev.create(in[0]->width(), in[0]->height()), lb = dev.create(in[0]->width(), in[0]->height());
        dev.composite(*la, *in[0], Mat3::translate(c) * Mat3::scale({za, za}) * Mat3::translate(c * -1.0f), 1.0f, BlendMode::Normal);
        dev.composite(*lb, *in[1], Mat3::translate(c) * Mat3::scale({zb, zb}) * Mat3::translate(c * -1.0f), 1.0f, BlendMode::Normal);
        return dev.mix(*la, *lb, clamp01((t - 0.35f) / 0.3f));
    }
};

class FilmDissolveNode final : public TransitionNode {
public:
    FilmDissolveNode() : TransitionNode("transition.film_dissolve") {
        addFloat("start", "Start", 0.0f, 0.0f, 100.0f);
        addFloat("end", "End", 100.0f, 0.0f, 100.0f);
        addBool("reverse", "Reverse", false);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto [a, b] = inputs(ctx, in);
        const float u = effectiveProgress(ctx.time);
        return std::make_shared<Image>(ops::mix(a, b, u));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!sameSize(in[0], in[1])) return nullptr;
        return dev.mix(*in[0], *in[1], effectiveProgress(ctx.time));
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
    r.add("transition.dip_black", "Dip to Black", "Dissolve", [] { return std::make_shared<DipNode>("transition.dip_black", Color(0, 0, 0, 1)); },
          "Dip to Black", "transition");
    r.add("transition.dip_white", "Dip to White", "Dissolve", [] { return std::make_shared<DipNode>("transition.dip_white", Color(1, 1, 1, 1)); },
          "Dip to White", "transition");
    r.add("transition.additive_dissolve", "Additive Dissolve", "Dissolve", make<AdditiveDissolveNode>(), "Additive Dissolve", "transition");
    r.add("transition.cross_dissolve_gamma", "Cross Dissolve (Display)", "Dissolve", make<GammaDissolveNode>(), "", "transition");
    r.add("transition.film_dissolve", "Film Dissolve", "Dissolve", make<FilmDissolveNode>(), "Film Dissolve", "transition");
    r.add("transition.light_cuts_slash", "Light Cuts Slash", "Lights & Blurs", make<LightCutsSlashNode>(), "Light Cuts Slash", "transition");
    r.add("transition.push", "Push", "Slide", [] { return std::make_shared<MoveNode>("transition.push", true); }, "Push", "transition");
    r.add("transition.slide", "Slide", "Slide", [] { return std::make_shared<MoveNode>("transition.slide", false); }, "Slide", "transition");
    r.add("transition.iris_round", "Iris Round", "Legacy", make<IrisRoundNode>(), "Iris Round", "transition");
    r.add("transition.barn_doors", "Barn Doors", "Legacy", make<BarnDoorsNode>(), "Barn Doors", "transition");
    r.add("transition.cross_zoom", "Cross Zoom", "Lights & Blurs", make<CrossZoomNode>(), "Cross Zoom", "transition");
}

} // namespace qd

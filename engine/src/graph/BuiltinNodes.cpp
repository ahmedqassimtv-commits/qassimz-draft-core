// Draft Core engine (EffectDraft Suite) - built-in nodes: generators, filters, compositing and transitions.
#include <algorithm>
#include <cmath>

#include "qd/graph/Node.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"

namespace qd {

namespace {

ImagePtr copyOf(const ConstImagePtr& in) { return in ? std::make_shared<Image>(*in) : nullptr; }

ImagePtr blank(const RenderContext& ctx) { return std::make_shared<Image>(ctx.outWidth(), ctx.outHeight()); }

// engine/shaders/generate.comp (shapes, glow passes) on `src`; `extra` is binding 2.
gpu::TexturePtr generateKernel(gpu::Device& dev, gpu::Texture& src, int mode, std::initializer_list<float> p,
                               gpu::Texture* extra = nullptr) {
    struct { int w, h, mode, ia; float p[28]; } pc{src.width(), src.height(), mode, 0, {}};
    std::copy(p.begin(), p.end(), pc.p);
    auto out = dev.create(src.width(), src.height());
    std::vector<gpu::Texture*> tex{out.get(), &src};
    if (extra) tex.push_back(extra);
    dev.dispatch({"generate", tex, &pc, sizeof(pc), {}, (src.width() + 15) / 16, (src.height() + 15) / 16});
    return out;
}

// ---------------------------------------------------------------- sources
class SolidNode final : public Node {
public:
    SolidNode() : Node("source.solid", 0) { addColor("color", "Color", {0.1f, 0.1f, 0.1f, 1}); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr>) override {
        return std::make_shared<Image>(ops::solid(ctx.outWidth(), ctx.outHeight(), getColor("color", ctx.time)));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const>) override {
        Color c = getColor("color", ctx.time);
        auto t = dev.create(ctx.outWidth(), ctx.outHeight());
        dev.fill(*t, {c.r * c.a, c.g * c.a, c.b * c.a, c.a});
        return t;
    }
};

class GradientNode final : public Node {
public:
    GradientNode() : Node("source.gradient", 0) {
        addColor("from", "Start Color", {0.02f, 0.02f, 0.08f, 1});
        addColor("to", "End Color", {0.2f, 0.05f, 0.3f, 1});
        addBool("vertical", "Vertical", true);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr>) override {
        return std::make_shared<Image>(ops::linearGradient(ctx.outWidth(), ctx.outHeight(), getColor("from", ctx.time),
                                                           getColor("to", ctx.time),
                                                           getFloat("vertical", ctx.time) > 0.5f));
    }
};

// Pulls an image provided by the host (e.g. decoded clip frame). Key = node name.
class ExternalNode final : public Node {
public:
    ExternalNode() : Node("source.external", 0) { setName("source"); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr>) override {
        auto it = ctx.externals.find(name());
        return it != ctx.externals.end() ? copyOf(it->second) : nullptr;
    }
};

// ---------------------------------------------------------------- shapes
class CircleNode final : public Node {
public:
    CircleNode() : Node("shape.circle", 1) {
        addVec2("center", "Center", {960, 540});
        addFloat("radius", "Radius", 200, 0, 4000);
        addColor("color", "Fill", {1, 0.6f, 0.1f, 1});
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        ImagePtr out = in[0] ? copyOf(in[0]) : blank(ctx);
        ops::drawCircle(*out, pxv("center", ctx), px("radius", ctx), getColor("color", ctx.time));
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        gpu::TexturePtr empty;
        gpu::Texture* src = in[0];
        if (!src) {
            empty = dev.create(ctx.outWidth(), ctx.outHeight());
            src = empty.get();
        }
        Vec2 c = pxv("center", ctx);
        Color col = getColor("color", ctx.time);
        return generateKernel(dev, *src, 6, {c.x, c.y, px("radius", ctx), col.r, col.g, col.b, col.a});
    }
};

class RectNode final : public Node {
public:
    RectNode() : Node("shape.rect", 1) {
        addVec2("position", "Top Left", {100, 100});
        addVec2("size", "Size", {400, 200});
        addColor("color", "Fill", {0.2f, 0.6f, 1, 1});
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        ImagePtr out = in[0] ? copyOf(in[0]) : blank(ctx);
        ops::drawRect(*out, pxv("position", ctx), pxv("size", ctx), getColor("color", ctx.time));
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        gpu::TexturePtr empty;
        gpu::Texture* src = in[0];
        if (!src) {
            empty = dev.create(ctx.outWidth(), ctx.outHeight());
            src = empty.get();
        }
        Vec2 p = pxv("position", ctx), s = pxv("size", ctx);
        Color col = getColor("color", ctx.time);
        return generateKernel(dev, *src, 7, {p.x, p.y, s.x, s.y, col.r, col.g, col.b, col.a});
    }
};

// ---------------------------------------------------------------- filters
class BlurNode final : public Node {
public:
    BlurNode() : Node("filter.blur", 1) { addFloat("radius", "Blurriness", 10, 0, 200); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        float r = getFloat("radius", ctx.time) * ctx.quality;
        return std::make_shared<Image>(ops::gaussianBlur(*in[0], r));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        return dev.gaussianBlur(*in[0], getFloat("radius", ctx.time) * ctx.quality);
    }
};

class ColorNode final : public Node {
public:
    ColorNode() : Node("filter.color", 1) {
        addFloat("exposure", "Exposure", 0, -5, 5);
        addFloat("brightness", "Brightness", 0, -1, 1);
        addFloat("contrast", "Contrast", 1, 0, 3);
        addFloat("saturation", "Saturation", 1, 0, 3);
        addFloat("gamma", "Gamma", 1, 0.1f, 4);
        addColor("tint", "Tint", {1, 1, 1, 1});
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        ColorAdjust a;
        a.exposure = getFloat("exposure", ctx.time);
        a.brightness = getFloat("brightness", ctx.time);
        a.contrast = getFloat("contrast", ctx.time);
        a.saturation = getFloat("saturation", ctx.time);
        a.gamma = getFloat("gamma", ctx.time);
        a.tint = getColor("tint", ctx.time);
        ops::colorAdjust(*out, a);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        ColorAdjust a;
        a.exposure = getFloat("exposure", ctx.time); a.brightness = getFloat("brightness", ctx.time);
        a.contrast = getFloat("contrast", ctx.time); a.saturation = getFloat("saturation", ctx.time);
        a.gamma = getFloat("gamma", ctx.time); a.tint = getColor("tint", ctx.time);
        auto out = dev.copy(*in[0]);
        dev.colorAdjust(*out, a);
        return out;
    }
};

class TransformNode final : public Node {
public:
    TransformNode() : Node("filter.transform", 1) {
        addVec2("position", "Position", {960, 540});
        addVec2("anchor", "Anchor Point", {960, 540});
        addVec2("scale", "Scale", {1, 1});
        addFloat("rotation", "Rotation", 0, -360, 360);
        addFloat("opacity", "Opacity", 1, 0, 1);
        addFloat("skew", "Skew", 0, -85, 85);
        addFloat("skew_axis", "Skew Axis", 0, -360, 360);
        addFloat("shutter", "Shutter Angle", 0, 0, 360);  // how much of a frame's time a moving picture is smeared over
        addChoice("edges", "Edge Behavior", {"Transparent", "Mirror"}, 0);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        return std::const_pointer_cast<Image>(drawn<ConstImagePtr>(ctx, float(in[0]->width()), float(in[0]->height()),
            [&](const std::vector<Mat3>& places, float opacity) -> ConstImagePtr {
                auto out = blank(ctx);
                for (const Mat3& m : places) ops::composite(*out, *in[0], m, opacity);
                return out;
            },
            [](const ConstImagePtr& a, const ConstImagePtr& b, float t) -> ConstImagePtr { return std::make_shared<Image>(ops::mix(*a, *b, t)); }));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        return drawn<gpu::TexturePtr>(ctx, float(in[0]->width()), float(in[0]->height()),
            [&](const std::vector<Mat3>& places, float opacity) {
                auto out = dev.create(ctx.outWidth(), ctx.outHeight());
                for (const Mat3& m : places) dev.composite(*out, *in[0], m, opacity, BlendMode::Normal);
                return out;
            },
            [&](const gpu::TexturePtr& a, const gpu::TexturePtr& b, float t) { return dev.mix(*a, *b, t); });
    }

private:
    Mat3 placeAt(const RenderContext& ctx, Time t) const {
        RenderContext then = ctx;
        then.time = t;
        const Vec2 at = pxv("position", then), anchor = pxv("anchor", then);
        const float axis = degToRad(getFloat("skew_axis", t)), skew = std::tan(degToRad(std::clamp(getFloat("skew", t), -85.0f, 85.0f)));
        Mat3 lean;
        lean.m[1] = -skew;
        return Mat3::translate(at) * Mat3::rotate(degToRad(getFloat("rotation", t))) * Mat3::rotate(axis) * lean * Mat3::rotate(-axis) * Mat3::scale(getVec2("scale", t)) * Mat3::translate(anchor * -1.0f);
    }
    // One picture, or as many as the move needs across the time the shutter is open, each with the same share.
    template <typename Picture, typename Draw, typename Mix>
    Picture drawn(const RenderContext& ctx, float w, float h, Draw draw, Mix mix) const {
        const bool mirror = getFloat("edges", ctx.time) > 0.5f;
        const auto one = [&](Time t) {
            const Mat3 m = placeAt(ctx, t);
            std::vector<Mat3> places;
            if (mirror)  // the picture turned over at each side, a pixel under it so that no line shows between
                for (int y = -1; y <= 1; ++y)
                    for (int x = -1; x <= 1; ++x) {
                        if (!x && !y) continue;
                        const Vec2 flip{x ? -1.0f : 1.0f, y ? -1.0f : 1.0f}, to{x < 0 ? 1.0f : x > 0 ? 2 * w - 1 : 0.0f, y < 0 ? 1.0f : y > 0 ? 2 * h - 1 : 0.0f};
                        places.push_back(m * Mat3::translate(to) * Mat3::scale(flip));
                    }
            places.push_back(m);
            return draw(places, getFloat("opacity", t));
        };
        const float open = std::clamp(getFloat("shutter", ctx.time), 0.0f, 360.0f) / 360;
        if (open <= 0 || ctx.rate.fps.num <= 0) return one(ctx.time);
        const Time span = ctx.rate.frameDuration() * Rational(std::lround(open * 1000), 1000), from = ctx.time - span * Rational(1, 2);
        const Mat3 a = placeAt(ctx, from), b = placeAt(ctx, from + span);
        float far = 0;
        for (const Vec2 corner : {Vec2(0, 0), Vec2(w, 0), Vec2(0, h), Vec2(w, h)}) {
            const Vec2 d = a.apply(corner) - b.apply(corner);
            far = std::max(far, std::sqrt(d.x * d.x + d.y * d.y));
        }
        if (far < 0.75f) return one(ctx.time);
        const int n = std::clamp(int(far / 3) + 2, 3, 24);
        Picture all = one(from + span * Rational(1, 2 * n));
        for (int i = 1; i < n; ++i) all = mix(all, one(from + span * Rational(2 * i + 1, 2 * n)), 1.0f / float(i + 1));
        return all;
    }
};

class OpacityNode final : public Node {
public:
    OpacityNode() : Node("filter.opacity", 1) { addFloat("opacity", "Opacity", 1, 0, 1); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        ops::fade(*out, clamp01(getFloat("opacity", ctx.time)));
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto out = dev.copy(*in[0]);
        float p[1] = {clamp01(getFloat("opacity", ctx.time))};
        dev.pixelOp(*out, gpu::OpOpacity, p);
        return out;
    }
};

// Glow: extract highlights above threshold, blur, add back (After Effects "Glow").
class GlowNode final : public Node {
public:
    GlowNode() : Node("filter.glow", 1) {
        addFloat("threshold", "Threshold", 0.6f, 0, 1);
        addFloat("radius", "Radius", 30, 0, 300);
        addFloat("intensity", "Intensity", 1, 0, 5);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float th = getFloat("threshold", ctx.time);
        const float intensity = getFloat("intensity", ctx.time);
        Image hi(*in[0]);
        float* p = hi.data();
        for (size_t i = 0; i < hi.pixelCount(); ++i, p += 4) {
            float luma = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
            float k = luma > th ? (luma - th) / std::max(1e-4f, 1.0f - th) : 0.0f;
            k = std::min(k, 1.0f);
            p[0] *= k; p[1] *= k; p[2] *= k; p[3] *= k;
        }
        Image glow = ops::gaussianBlur(hi, getFloat("radius", ctx.time) * ctx.quality);
        ImagePtr out = copyOf(in[0]);
        float* o = out->data();
        const float* g = glow.data();
        for (size_t i = 0; i < out->pixelCount() * 4; i += 4) {
            o[i] += g[i] * intensity;
            o[i + 1] += g[i + 1] * intensity;
            o[i + 2] += g[i + 2] * intensity;
            o[i + 3] = std::min(1.0f, o[i + 3] + g[i + 3] * intensity * (1.0f - o[i + 3]));
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto hi = generateKernel(dev, *in[0], 9, {getFloat("threshold", ctx.time)});
        auto glow = dev.gaussianBlur(*hi, getFloat("radius", ctx.time) * ctx.quality);
        return generateKernel(dev, *in[0], 10, {getFloat("intensity", ctx.time)}, glow.get());
    }
};

class VignetteNode final : public Node {
public:
    VignetteNode() : Node("filter.vignette", 1) {
        addFloat("amount", "Amount", 0.5f, 0, 1);
        addFloat("softness", "Softness", 0.5f, 0.01f, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        const float amount = getFloat("amount", ctx.time), soft = getFloat("softness", ctx.time);
        const float cx = out->width() * 0.5f, cy = out->height() * 0.5f;
        const float maxD = std::sqrt(cx * cx + cy * cy);
        for (int y = 0; y < out->height(); ++y) {
            float* p = out->row(y);
            for (int x = 0; x < out->width(); ++x, p += 4) {
                float d = Vec2(x + 0.5f - cx, y + 0.5f - cy).length() / maxD;
                float t = clamp01((d - (1.0f - soft)) / soft);
                float k = 1.0f - amount * t * t * (3 - 2 * t);
                p[0] *= k; p[1] *= k; p[2] *= k;
            }
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto out = dev.copy(*in[0]);
        float p[2] = {getFloat("amount", ctx.time), getFloat("softness", ctx.time)};
        dev.pixelOp(*out, gpu::OpVignette, p);
        return out;
    }
};

// ---------------------------------------------------------------- compositing
class MergeNode final : public Node {
public:
    MergeNode() : Node("composite.merge", 2) {
        std::vector<std::string> modes;
        for (int m = 0; m <= static_cast<int>(BlendMode::HardLight); ++m)
            modes.push_back(blendModeName(static_cast<BlendMode>(m)));
        addChoice("mode", "Blend Mode", modes, 0);
        addFloat("opacity", "Opacity", 1, 0, 1);
    }
    // input 0 = background, input 1 = foreground
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        ImagePtr out = in[0] ? copyOf(in[0]) : blank(ctx);
        if (in[1]) {
            auto mode = static_cast<BlendMode>(std::lround(getFloat("mode", ctx.time)));
            ops::composite(*out, *in[1], Mat3::identity(), getFloat("opacity", ctx.time), mode);
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        gpu::TexturePtr out = in[0] ? dev.copy(*in[0]) : dev.create(ctx.outWidth(), ctx.outHeight());
        if (in[1]) {
            auto mode = static_cast<BlendMode>(std::lround(getFloat("mode", ctx.time)));
            dev.composite(*out, *in[1], Mat3::identity(), getFloat("opacity", ctx.time), mode);
        }
        return out;
    }
};

class DissolveNode final : public Node {
public:
    DissolveNode() : Node("transition.dissolve", 2) { addFloat("progress", "Progress", 0.5f, 0, 1); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        float t = clamp01(getFloat("progress", ctx.time));
        if (!in[0] && !in[1]) return nullptr;
        Image a = in[0] ? *in[0] : Image(ctx.outWidth(), ctx.outHeight());
        Image b = in[1] ? *in[1] : Image(ctx.outWidth(), ctx.outHeight());
        return std::make_shared<Image>(ops::mix(a, b, t));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0] || !in[1]) return nullptr; // renderer falls back to CPU for one-sided transitions
        return dev.mix(*in[0], *in[1], clamp01(getFloat("progress", ctx.time)));
    }
};

class WipeNode final : public Node {
public:
    WipeNode() : Node("transition.wipe", 2) {
        addFloat("progress", "Progress", 0.5f, 0, 1);
        addFloat("softness", "Feather", 0.05f, 0, 0.5f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        Image a = in[0] ? *in[0] : Image(ctx.outWidth(), ctx.outHeight());
        Image b = in[1] ? *in[1] : Image(ctx.outWidth(), ctx.outHeight());
        if (a.width() != b.width() || a.height() != b.height()) return std::make_shared<Image>(b);
        const float t = clamp01(getFloat("progress", ctx.time));
        const float soft = std::max(1e-4f, getFloat("softness", ctx.time));
        auto out = std::make_shared<Image>(a.width(), a.height());
        for (int y = 0; y < a.height(); ++y) {
            const float* pa = a.row(y); const float* pb = b.row(y); float* po = out->row(y);
            for (int x = 0; x < a.width(); ++x) {
                float u = (x + 0.5f) / a.width();
                float edge = t * (1 + soft) - soft;
                float k = clamp01((edge + soft - u) / soft); // 1 => B
                for (int c = 0; c < 4; ++c) po[x * 4 + c] = pa[x * 4 + c] + (pb[x * 4 + c] - pa[x * 4 + c]) * k;
            }
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0] || !in[1] || in[0]->width() != in[1]->width() || in[0]->height() != in[1]->height()) return nullptr;
        struct { int w, h, mode, pad; float p[8]; } pc{in[0]->width(), in[0]->height(), 4, 0,
                                                         {clamp01(getFloat("progress", ctx.time)), std::max(1e-4f, getFloat("softness", ctx.time))}};
        auto out = dev.create(in[0]->width(), in[0]->height());
        dev.dispatch({"transition", {out.get(), in[0], in[1]}, &pc, sizeof(pc), {}, (pc.w + 15) / 16, (pc.h + 15) / 16});
        return out;
    }
};

template <typename T>
NodeRegistry::Factory factory() { return [] { return std::make_shared<T>(); }; }

} // namespace

void registerBuiltinNodes(NodeRegistry& reg) {
    reg.add("source.solid", "Solid", "Generate", factory<SolidNode>(), "Color Matte", "generator");
    reg.add("source.gradient", "Gradient", "Generate", factory<GradientNode>(), "", "generator");
    reg.add("source.external", "External Input", "Generate", factory<ExternalNode>(), "", "generator");
    reg.add("shape.circle", "Circle", "Shape", factory<CircleNode>(), "Circle", "generator");
    reg.add("shape.rect", "Rectangle", "Shape", factory<RectNode>(), "", "generator");
    reg.add("filter.blur", "Gaussian Blur", "Blur & Sharpen", factory<BlurNode>(), "Gaussian Blur");
    reg.add("filter.color", "Exposure & Color", "Color Correction", factory<ColorNode>());
    reg.add("filter.transform", "Transform", "Distort", factory<TransformNode>(), "Transform");
    reg.add("filter.opacity", "Opacity", "Basic", factory<OpacityNode>());
    reg.add("filter.glow", "Glow", "Stylize", factory<GlowNode>(), "Alpha Glow");
    reg.add("filter.vignette", "Vignette", "Stylize", factory<VignetteNode>(), "Lumetri Color (Vignette)");
    reg.add("composite.merge", "Merge", "Composite", factory<MergeNode>(), "", "composite");
    reg.add("transition.dissolve", "Cross Dissolve", "Dissolve", factory<DissolveNode>(), "Cross Dissolve", "transition");
    reg.add("transition.wipe", "Wipe", "Wipe", factory<WipeNode>(), "Wipe", "transition");
}

} // namespace qd

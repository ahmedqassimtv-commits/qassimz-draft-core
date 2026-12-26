// Draft Core engine (EffectDraft Suite) - video effects library.
// Categories mirror a professional NLE Effects panel. Every effect has a CPU reference
// implementation; effects built on PixelOpNode also run on the GPU with identical results.
#include <deque>
#include <array>
#include <algorithm>
#include <cmath>
#if defined(_M_X64) || defined(__SSE2__)
#include <xmmintrin.h>
#endif

#include "qd/graph/Remembered.h"
#include "qd/color/Grade.h"
#include "qd/core/JobSystem.h"
#include "qd/effects/PixelOps.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

namespace qd {

namespace {

ImagePtr copyOf(const ConstImagePtr& in) { return in ? std::make_shared<Image>(*in) : nullptr; }


// ================================================================ per-pixel (CPU + GPU)
class PixelOpNode : public Node {
public:
    PixelOpNode(std::string type, int op) : Node(std::move(type), 1), m_op(op) {}
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        float p[16] = {0};
        std::vector<float> table;
        pack(ctx.time, p, table);
        ImagePtr out = copyOf(in[0]);
        fx::applyPixelOp(*out, m_op, p, table);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        float p[16] = {0};
        std::vector<float> table;
        pack(ctx.time, p, table);
        auto out = dev.copy(*in[0]);
        dev.pixelOp(*out, m_op, p, table);
        return out;
    }

protected:
    virtual void pack(Time t, float p[16], std::vector<float>& table) = 0;
    void rgb(Time t, const char* key, float* dst) {
        Color c = getColor(key, t);
        dst[0] = c.r; dst[1] = c.g; dst[2] = c.b;
    }
    int m_op;
};

class InvertFx final : public PixelOpNode {
public:
    InvertFx() : PixelOpNode("fx.channel.invert", gpu::OpInvert) { addFloat("blend", "Blend With Original", 0, 0, 1); }
    void pack(Time t, float p[16], std::vector<float>&) override { p[0] = getFloat("blend", t); }
};
class ThresholdFx final : public PixelOpNode {
public:
    ThresholdFx() : PixelOpNode("fx.stylize.threshold", gpu::OpThreshold) { addFloat("level", "Level", 0.5f, 0, 1); }
    void pack(Time t, float p[16], std::vector<float>&) override { p[0] = getFloat("level", t); }
};
class PosterizeFx final : public PixelOpNode {
public:
    PosterizeFx() : PixelOpNode("fx.stylize.posterize", gpu::OpPosterize) { addFloat("levels", "Level", 6, 2, 64); }
    void pack(Time t, float p[16], std::vector<float>&) override { p[0] = std::round(getFloat("levels", t)); }
};
class HueSatFx final : public PixelOpNode {
public:
    HueSatFx() : PixelOpNode("fx.color.hue_saturation", gpu::OpHueSatLight) {
        addFloat("hue", "Hue", 0, -180, 180);
        addFloat("saturation", "Saturation", 0, -100, 100);
        addFloat("lightness", "Lightness", 0, -100, 100);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        p[0] = getFloat("hue", t); p[1] = getFloat("saturation", t); p[2] = getFloat("lightness", t);
    }
};
class TintFx final : public PixelOpNode {
public:
    TintFx() : PixelOpNode("fx.color.tint", gpu::OpTint) {
        addColor("black", "Map Black To", {0, 0, 0, 1}).coded = true;
        addColor("white", "Map White To", {1, 1, 1, 1}).coded = true;
        addFloat("amount", "Amount to Tint", 1, 0, 1);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        rgb(t, "black", p); rgb(t, "white", p + 3); p[6] = getFloat("amount", t);
    }
};
class BlackWhiteFx final : public PixelOpNode {
public:
    BlackWhiteFx() : PixelOpNode("fx.image.black_white", gpu::OpBlackWhite) {}
    void pack(Time, float[16], std::vector<float>&) override {}
};
class BrightContrastFx final : public PixelOpNode {
public:
    BrightContrastFx() : PixelOpNode("fx.color.brightness_contrast", gpu::OpBrightContrast) {
        addFloat("brightness", "Brightness", 0, -100, 100);
        addFloat("contrast", "Contrast", 0, -100, 100);
    }
    void pack(Time t, float p[16], std::vector<float>&) override { p[0] = getFloat("brightness", t); p[1] = getFloat("contrast", t); }
};
class LevelsFx final : public PixelOpNode {
public:
    LevelsFx() : PixelOpNode("fx.adjust.levels", gpu::OpLevels) {
        addFloat("inBlack", "Input Black", 0, 0, 1);
        addFloat("inWhite", "Input White", 1, 0, 1);
        addFloat("gamma", "Gamma", 1, 0.1f, 10);
        addFloat("outBlack", "Output Black", 0, 0, 1);
        addFloat("outWhite", "Output White", 1, 0, 1);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        p[0] = getFloat("inBlack", t); p[1] = getFloat("inWhite", t); p[2] = getFloat("gamma", t);
        p[3] = getFloat("outBlack", t); p[4] = getFloat("outWhite", t);
    }
};
class CurvesFx final : public PixelOpNode {
public:
    CurvesFx() : PixelOpNode("fx.color.rgb_curves", gpu::OpCurvesLut) {
        static const char* ch[4] = {"master", "red", "green", "blue"};
        static const char* pts[5] = {"0", "25", "50", "75", "100"};
        for (auto c : ch)
            for (int i = 0; i < 5; ++i)
                addFloat(std::string(c) + "_" + pts[i], std::string(c) + " " + pts[i] + "%", i * 0.25f, 0, 1);
    }
    void pack(Time t, float[16], std::vector<float>& table) override {
        static const char* ch[4] = {"master", "red", "green", "blue"};
        static const char* pts[5] = {"0", "25", "50", "75", "100"};
        table.clear();
        for (auto c : ch) {
            float y[5];
            for (int i = 0; i < 5; ++i) y[i] = getFloat(std::string(c) + "_" + pts[i], t);
            auto tb = fx::curveTable(y);
            table.insert(table.end(), tb.begin(), tb.end());
        }
    }
};
class ChromaKeyFx final : public PixelOpNode {
public:
    ChromaKeyFx() : PixelOpNode("fx.keying.chroma_key", gpu::OpChromaKey) {
        addColor("key", "Key Color", {0.0f, 0.69f, 0.25f, 1}).coded = true; // sRGB-encoded green screen
        addFloat("tolerance", "Tolerance", 0.08f, 0, 0.5f);
        addFloat("softness", "Edge Softness", 0.06f, 0, 0.5f);
        addFloat("spill", "Spill Suppression", 0.6f, 0, 1);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        rgb(t, "key", p); p[3] = getFloat("tolerance", t); p[4] = getFloat("softness", t); p[5] = getFloat("spill", t);
    }
};
class LumaKeyFx final : public PixelOpNode {
public:
    LumaKeyFx() : PixelOpNode("fx.keying.luma_key", gpu::OpLumaKey) {
        addFloat("threshold", "Threshold", 0.2f, 0, 1);
        addFloat("softness", "Cutoff", 0.05f, 0, 0.5f);
        addBool("invert", "Invert", false);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        p[0] = getFloat("threshold", t); p[1] = getFloat("softness", t); p[2] = getFloat("invert", t);
    }
};
class SolarizeFx final : public PixelOpNode {
public:
    SolarizeFx() : PixelOpNode("fx.stylize.solarize", gpu::OpSolarize) { addFloat("threshold", "Threshold", 0.5f, 0, 1); }
    void pack(Time t, float p[16], std::vector<float>&) override { p[0] = getFloat("threshold", t); }
};
class ChannelMixerFx final : public PixelOpNode {
public:
    ChannelMixerFx() : PixelOpNode("fx.channel.channel_mixer", gpu::OpChannelMixer) {
        const char* n[9] = {"rr", "rg", "rb", "gr", "gg", "gb", "br", "bg", "bb"};
        const char* l[9] = {"Red-Red", "Red-Green", "Red-Blue", "Green-Red", "Green-Green", "Green-Blue", "Blue-Red", "Blue-Green", "Blue-Blue"};
        for (int i = 0; i < 9; ++i) addFloat(n[i], l[i], (i % 4 == 0) ? 1.0f : 0.0f, -2, 2);
        addFloat("rc", "Red-Const", 0, -1, 1); addFloat("gc", "Green-Const", 0, -1, 1); addFloat("bc", "Blue-Const", 0, -1, 1);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        const char* n[12] = {"rr", "rg", "rb", "gr", "gg", "gb", "br", "bg", "bb", "rc", "gc", "bc"};
        for (int i = 0; i < 12; ++i) p[i] = getFloat(n[i], t);
    }
};
class LumetriFx final : public PixelOpNode {
public:
    LumetriFx() : PixelOpNode("fx.color.lumetri_basic", gpu::OpLumetriBasic) {
        addFloat("temperature", "Temperature", 0, -100, 100);
        addFloat("tint", "Tint", 0, -100, 100);
        addFloat("exposure", "Exposure", 0, -4, 4);
        addFloat("contrast", "Contrast", 0, -100, 100);
        addFloat("highlights", "Highlights", 0, -100, 100);
        addFloat("shadows", "Shadows", 0, -100, 100);
        addFloat("whites", "Whites", 0, -100, 100);
        addFloat("blacks", "Blacks", 0, -100, 100);
        addFloat("saturation", "Saturation", 100, 0, 200);
        addFloat("vibrance", "Vibrance", 0, -100, 100);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        const auto v = [&](const char* key) { return getFloat(key, t); };
        grade::pack({v("temperature"), v("tint"), v("exposure"), v("contrast"), v("highlights"), v("shadows"), v("whites"), v("blacks"), v("saturation"), v("vibrance")}, p);
    }
};
// RGB curves and the five colour curves of Lumetri, one kernel. The lines are kept as their points.
class GradeCurvesFx final : public PixelOpNode {
public:
    GradeCurvesFx() : PixelOpNode("fx.color.lumetri_curves", gpu::OpGradeCurves) {
        for (std::size_t i = 0; i < std::size(kCurves); ++i) addString(kCurves[i].key, kCurves[i].label, i < 4 ? "0,0;1,1" : "");
    }
    void pack(Time, float[16], std::vector<float>& table) override {
        table.resize(grade::kCurveCount * grade::kCurveSize);
        for (std::size_t i = 0; i < std::size(kCurves); ++i)
            grade::curveSamples(grade::curvePoints(getString(kCurves[i].key)), i >= grade::HueSat && i <= grade::HueLuma, i >= grade::HueSat, table.data() + i * grade::kCurveSize);
    }
private:
    struct Named { const char *key, *label; };
    static constexpr Named kCurves[grade::kCurveCount] = {{"master", "Master"}, {"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}, {"hueSat", "Hue vs Sat"},
        {"hueHue", "Hue vs Hue"}, {"hueLuma", "Hue vs Luma"}, {"lumaSat", "Luma vs Sat"}, {"satSat", "Sat vs Sat"}};
};
// The three wheels: a tint and a lightness for the shadows, the midtones and the highlights.
constexpr const char* kRanges[3] = {"shadow", "midtone", "highlight"};
constexpr const char* kChannels[3] = {"Red", "Green", "Blue"};
void addWheels(const std::function<void(const std::string&, const std::string&)>& add) {
    for (auto r : kRanges) for (auto c : kChannels) add(std::string(r) + c, std::string(r) + " " + c + " Balance");
}
void packWheels(const std::function<float(const std::string&)>& value, bool keep, float* t) {
    for (auto r : kRanges) for (auto c : kChannels) *t++ = value(std::string(r) + c);
    *t++ = keep ? 1.0f : 0.0f;
    for (auto r : kRanges) *t++ = value(std::string(r) + "Luma");
}
class ColorBalanceFx final : public PixelOpNode {
public:
    ColorBalanceFx() : PixelOpNode("fx.color.color_balance", gpu::OpColorBalance) {
        addWheels([this](const std::string& k, const std::string& l) { addFloat(k, l, 0, -100, 100); });
        addBool("preserveLuminosity", "Preserve Luminosity", false);
        for (auto r : kRanges) addFloat(std::string(r) + "Luma", std::string(1, static_cast<char>(r[0] - 32)) + (r + 1) + "s Luma", 0, -100, 100);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        packWheels([&](const std::string& k) { return getFloat(k, t); }, getFloat("preserveLuminosity", t) > 0.5f, p);
    }
};
class VibranceFx final : public PixelOpNode {
public:
    VibranceFx() : PixelOpNode("fx.color.vibrance", gpu::OpVibrance) {
        addFloat("vibrance", "Vibrance", 30, -100, 100);
        addFloat("saturation", "Saturation", 0, -100, 100);
    }
    void pack(Time t, float p[16], std::vector<float>&) override { p[0] = getFloat("vibrance", t); p[1] = getFloat("saturation", t); }
};
// LUT path is a string, which the param system doesn't hold: the node name stores it.
class LutFx final : public PixelOpNode {
public:
    LutFx() : PixelOpNode("fx.color.lut", gpu::OpLut3D) { addFloat("intensity", "Intensity", 1, 0, 1); setName(""); }
    void pack(Time t, float p[16], std::vector<float>& table) override {
        const auto lut = m_lut.get(name(), [&] {  // a file that cannot be read is kept too, as no table: it is not tried at every frame
            auto r = fx::loadLook(name());
            return std::make_shared<const fx::Lut3D>(r ? std::move(r.value()) : fx::Lut3D{});
        });
        if (lut->size < 2) { p[1] = 0; p[0] = 2; table.assign(24, 0.0f); return; }
        p[0] = static_cast<float>(lut->size);
        p[1] = getFloat("intensity", t);
        table = lut->table;
    }
private:
    Remembered<fx::Lut3D> m_lut;
};

// ================================================================ geometric (CPU)
// Inverse mapping: for each output pixel, where in the source do we sample?
// One picture's settings, worked out once from the time and handed round: playback renders several frames of a clip at
// once through the same node, so nothing about a frame may be kept in the node.
using WarpSettings = std::array<float, 16>;

class WarpNode : public Node {
public:
    enum class Edge { Transparent, Clamp, Wrap };
    WarpNode(std::string type, int gpuMode, Edge edge = Edge::Transparent)
        : Node(std::move(type), 1), m_gpuMode(gpuMode), m_edge(edge) {}
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const WarpSettings s = settings(ctx.time, ctx.quality, w, h);
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        const float* const from = src.data();
        float* const to = out->data();
        JobSystem::instance().parallelFor(0, size_t(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x)
                    fetch(from, w, h, map(s, Vec2(float(x) + 0.5f, float(y) + 0.5f), w, h), to + (y * size_t(w) + size_t(x)) * 4);
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        gpu::Texture& src = *in[0];
        struct { int w, h, mode, edge; WarpSettings p; } pc{src.width(), src.height(), m_gpuMode, int(m_edge),
                                                            settings(ctx.time, ctx.quality, src.width(), src.height())};
        auto out = dev.create(src.width(), src.height());
        dev.dispatch({"warp", {out.get(), &src}, &pc, sizeof(pc), {}, (src.width() + 15) / 16, (src.height() + 15) / 16});
        return out;
    }

protected:
    // What engine/shaders/warp.comp calls p[], and map() reads too. `q`: how much smaller than the sequence the picture is.
    virtual WarpSettings settings(Time t, float q, int w, int h) = 0;
    virtual Vec2 map(const WarpSettings& s, Vec2 dst, int w, int h) const = 0;

private:
    // Bilinear, pixel centres at +0.5.
    void fetch(const float* from, int w, int h, Vec2 p, float* to) const {
        const auto wrap = [](float v, float n) { v = std::fmod(v, n); return v < 0 ? v + n : v; };
        if (m_edge == Edge::Clamp) p = {std::clamp(p.x, 0.5f, float(w) - 0.5f), std::clamp(p.y, 0.5f, float(h) - 0.5f)};
        else if (m_edge == Edge::Wrap) p = {wrap(p.x, float(w)), wrap(p.y, float(h))};
        // Nothing of the picture there (and a number too big for an int, or not one at all, stops here).
        if (!(p.x > -1.0f && p.y > -1.0f && p.x < float(w) + 1.0f && p.y < float(h) + 1.0f)) {
            to[0] = to[1] = to[2] = to[3] = 0.0f;
            return;
        }
        const float fx = p.x - 0.5f, fy = p.y - 0.5f;
        const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
        const float tx = fx - float(x0), ty = fy - float(y0);
        static constexpr float kNothing[4] = {0, 0, 0, 0};
        const auto at = [&](int x, int y) -> const float* {
            if (m_edge == Edge::Wrap) x = x < 0 ? x + w : x >= w ? x - w : x, y = y < 0 ? y + h : y >= h ? y - h : y;
            if (x < 0 || y < 0 || x >= w || y >= h) return kNothing;
            return from + (size_t(y) * size_t(w) + size_t(x)) * 4;
        };
        const float *a = at(x0, y0), *b = at(x0 + 1, y0), *c = at(x0, y0 + 1), *d = at(x0 + 1, y0 + 1);
        for (int i = 0; i < 4; ++i) {
            const float top = a[i] + (b[i] - a[i]) * tx, low = c[i] + (d[i] - c[i]) * tx;
            to[i] = top + (low - top) * ty;
        }
    }

    int m_gpuMode;
    Edge m_edge;
};

class MirrorFx final : public WarpNode {
public:
    MirrorFx() : WarpNode("fx.distort.mirror", 0) {
        addVec2("center", "Reflection Center", {960, 540});
        addFloat("angle", "Reflection Angle", 0, -360, 360);
    }
    WarpSettings settings(Time t, float q, int, int) override {
        const Vec2 c = getVec2("center", t) * q;
        return {c.x, c.y, degToRad(getFloat("angle", t))};
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override {
        const Vec2 n{std::cos(s[2]), std::sin(s[2])};
        const float d = (p.x - s[0]) * n.x + (p.y - s[1]) * n.y;
        return d > 0 ? Vec2{p.x - 2 * d * n.x, p.y - 2 * d * n.y} : p;
    }
};
class OffsetFx final : public WarpNode {
public:
    OffsetFx() : WarpNode("fx.distort.offset", 1, Edge::Wrap) { addVec2("shift", "Shift Center To", {0, 0}); }
    WarpSettings settings(Time t, float q, int, int) override {
        const Vec2 s = getVec2("shift", t) * q;
        return {s.x, s.y};
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override { return p - Vec2{s[0], s[1]}; }
};
class FlipFx final : public WarpNode {
public:
    FlipFx() : WarpNode("fx.transform.flip", 2) { addBool("horizontal", "Horizontal", true); addBool("vertical", "Vertical", false); }
    WarpSettings settings(Time t, float, int, int) override {
        return {getFloat("horizontal", t) > 0.5f ? 1.0f : 0.0f, getFloat("vertical", t) > 0.5f ? 1.0f : 0.0f};
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int w, int h) const override {
        return {s[0] > 0.5f ? float(w) - p.x : p.x, s[1] > 0.5f ? float(h) - p.y : p.y};
    }
};
class LensDistortionFx final : public WarpNode {
public:
    LensDistortionFx() : WarpNode("fx.distort.lens_distortion", 3) { addFloat("curvature", "Curvature", -20, -100, 100); }
    WarpSettings settings(Time t, float, int, int) override { return {getFloat("curvature", t) / 100.0f}; }
    Vec2 map(const WarpSettings& s, Vec2 p, int w, int h) const override {
        const Vec2 c{w * 0.5f, h * 0.5f};
        const float r = std::sqrt(c.x * c.x + c.y * c.y);
        const Vec2 d = (p - c) * (1.0f / r);
        const float r2 = d.x * d.x + d.y * d.y;
        return c + d * (r * (1 + s[0] * r2));
    }
};
class TwirlFx final : public WarpNode {
public:
    TwirlFx() : WarpNode("fx.distort.twirl", 4) {
        addFloat("angle", "Angle", 90, -1080, 1080);
        addFloat("radius", "Twirl Radius", 300, 1, 4000);
        addVec2("center", "Twirl Center", {960, 540});
    }
    WarpSettings settings(Time t, float q, int, int) override {
        const Vec2 c = getVec2("center", t) * q;
        return {degToRad(getFloat("angle", t)), getFloat("radius", t) * q, c.x, c.y};
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override {
        const Vec2 c{s[2], s[3]}, d = p - c;
        const float dist = d.length();
        if (dist >= s[1]) return p;
        const float t = 1 - dist / s[1], th = s[0] * t * t, cs = std::cos(th), sn = std::sin(th);
        return c + Vec2{d.x * cs - d.y * sn, d.x * sn + d.y * cs};
    }
};
class WaveWarpFx final : public WarpNode {
public:
    WaveWarpFx() : WarpNode("fx.distort.wave_warp", 5, Edge::Clamp) {
        addFloat("height", "Wave Height", 10, 0, 500);
        addFloat("width", "Wave Width", 40, 1, 2000);
        addFloat("direction", "Direction", 90, -360, 360);
        addFloat("speed", "Wave Speed", 1, -20, 20);
    }
    WarpSettings settings(Time t, float q, int, int) override {
        return {getFloat("height", t) * q, getFloat("width", t) * q, degToRad(getFloat("direction", t)),
                static_cast<float>(t.toDouble()) * getFloat("speed", t) * 2 * kPi};
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override {
        const Vec2 axis{std::cos(s[2]), std::sin(s[2])};  // propagation direction
        const float along = p.x * axis.x + p.y * axis.y;
        return p + Vec2{-axis.y, axis.x} * (s[0] * std::sin(along / s[1] * 2 * kPi - s[3]));
    }
};
class SpherizeFx final : public WarpNode {
public:
    SpherizeFx() : WarpNode("fx.distort.spherize", 6) {
        addFloat("radius", "Radius", 300, 1, 4000);
        addVec2("center", "Center of Sphere", {960, 540});
        addFloat("amount", "Amount", 1, -1, 1);
    }
    WarpSettings settings(Time t, float q, int, int) override {
        const Vec2 c = getVec2("center", t) * q;
        return {getFloat("radius", t) * q, c.x, c.y, getFloat("amount", t)};
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override {
        const Vec2 c{s[1], s[2]}, d = p - c;
        const float dist = d.length() / s[0];
        if (dist >= 1 || dist <= 0) return p;
        return c + d * (std::pow(dist, 1 + s[3]) / dist);  // >1 amt bulges, <0 pinches
    }
};
class CornerPinFx final : public WarpNode {
public:
    CornerPinFx() : WarpNode("fx.perspective.corner_pin", 7) {
        addVec2("ul", "Upper Left", {0, 0}); addVec2("ur", "Upper Right", {1920, 0});
        addVec2("ll", "Lower Left", {0, 1080}); addVec2("lr", "Lower Right", {1920, 1080});
    }
    WarpSettings settings(Time t, float q, int w, int h) override {
        // Homography from output quad -> source rectangle (inverse mapping).
        const Vec2 quad[4] = {getVec2("ul", t) * q, getVec2("ur", t) * q, getVec2("lr", t) * q, getVec2("ll", t) * q};
        const Vec2 s[4] = {{0, 0}, {float(w), 0}, {float(w), float(h)}, {0, float(h)}};
        return solve(quad, s);
    }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override {
        const float d = s[6] * p.x + s[7] * p.y + 1;
        if (std::fabs(d) < 1e-9f) return {-1e9f, -1e9f};
        return {(s[0] * p.x + s[1] * p.y + s[2]) / d, (s[3] * p.x + s[4] * p.y + s[5]) / d};
    }
private:
    static WarpSettings solve(const Vec2 a[4], const Vec2 b[4]) {
        double M[8][9];
        for (int i = 0; i < 4; ++i) {
            double x = a[i].x, y = a[i].y, u = b[i].x, v = b[i].y;
            double r1[9] = {x, y, 1, 0, 0, 0, -u * x, -u * y, u};
            double r2[9] = {0, 0, 0, x, y, 1, -v * x, -v * y, v};
            std::copy(r1, r1 + 9, M[i * 2]);
            std::copy(r2, r2 + 9, M[i * 2 + 1]);
        }
        for (int c = 0; c < 8; ++c) { // Gauss-Jordan with partial pivoting
            int piv = c;
            for (int r = c + 1; r < 8; ++r) if (std::fabs(M[r][c]) > std::fabs(M[piv][c])) piv = r;
            std::swap(M[c], M[piv]);
            if (std::fabs(M[c][c]) < 1e-12) return {1, 0, 0, 0, 1};  // corners in one line: the picture as it was
            for (int r = 0; r < 8; ++r) {
                if (r == c) continue;
                double f = M[r][c] / M[c][c];
                for (int k = c; k < 9; ++k) M[r][k] -= f * M[c][k];
            }
        }
        WarpSettings s{};
        for (size_t k = 0; k < 8; ++k) s[k] = static_cast<float>(M[k][8] / M[k][k]);
        return s;
    }
};
class ReplicateFx final : public WarpNode {
public:
    ReplicateFx() : WarpNode("fx.stylize.replicate", 8, Edge::Wrap) { addFloat("count", "Count", 2, 1, 16); }
    WarpSettings settings(Time t, float, int, int) override { return {std::max(1.0f, std::round(getFloat("count", t)))}; }
    Vec2 map(const WarpSettings& s, Vec2 p, int, int) const override { return p * s[0]; }
};

// Runs engine/shaders/stylize.comp. Output is src-sized, or ow x oh for the mosaic block pass.
gpu::TexturePtr stylizeKernel(gpu::Device& dev, gpu::Texture& src, int mode, std::initializer_list<float> p,
                              gpu::Texture* second = nullptr, int ow = 0, int oh = 0, gpu::Texture* third = nullptr) {
    struct { int w, h, mode, ow, oh, pad0, pad1, pad2; float p[8]; } pc{src.width(), src.height(), mode, ow, oh, 0, 0, 0, {}};
    std::copy(p.begin(), p.end(), pc.p);
    const bool blocks = mode == 6;
    auto out = blocks ? dev.create(ow, oh) : dev.create(src.width(), src.height());
    std::vector<gpu::Texture*> tex{out.get(), &src};
    if (second) tex.push_back(second);
    if (third) tex.push_back(third);
    const int gw = blocks ? ow : src.width(), gh = blocks ? oh : src.height();
    dev.dispatch({"stylize", tex, &pc, sizeof(pc), {}, (gw + 15) / 16, (gh + 15) / 16});
    return out;
}

// One colour of the picture, chosen by its hue, saturation and brightness, and graded on its own. The choice can be cleaned of
// grain before it is made and softened after.
class HslSecondaryFx final : public Node {
public:
    HslSecondaryFx() : Node("fx.color.hsl_secondary", 1) {
        addFloat("hue", "Hue", 0, 0, 360);
        addFloat("hueRange", "Hue Range", 180, 0, 180);
        addFloat("hueSoft", "Hue Softness", 10, 0, 90);
        for (const auto& [k, l] : {std::pair{"sat", "Saturation"}, std::pair{"luma", "Luma"}}) {
            addFloat(std::string(k) + "Low", std::string(l) + " Low", 0, 0, 100);
            addFloat(std::string(k) + "High", std::string(l) + " High", 100, 0, 100);
            addFloat(std::string(k) + "Soft", std::string(l) + " Softness", 10, 0, 50);
        }
        addBool("invert", "Invert Mask", false);
        addChoice("show", "Show", {"Picture", "Color/Gray", "Color/Black", "White/Black"}, 0);
        addFloat("temperature", "Temperature", 0, -100, 100);
        addFloat("tint", "Tint", 0, -100, 100);
        addFloat("exposure", "Exposure", 0, -4, 4);
        addFloat("contrast", "Contrast", 0, -100, 100);
        addFloat("saturation", "Saturation", 100, 0, 200);
        addFloat("denoise", "Denoise", 0, 0, 100);
        addFloat("blur", "Blur", 0, 0, 100);
        addFloat("sharpen", "Sharpen", 0, -100, 100);
        addBool("hueOff", "Leave Hue Out", false);
        addBool("satOff", "Leave Saturation Out", false);
        addBool("lumaOff", "Leave Luma Out", false);
        addWheels([this](const std::string& k, const std::string& l) { addFloat(k, l, 0, -100, 100); });
        for (auto r : kRanges) addFloat(std::string(r) + "Luma", std::string(1, static_cast<char>(r[0] - 32)) + (r + 1) + "s Luma", 0, -100, 100);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Work w = work(ctx);
        ImagePtr out = copyOf(in[0]);
        if (!w.refined()) {
            fx::applyPixelOp(*out, gpu::OpHslSecondary, w.key, w.fix);
            return out;
        }
        Image mask = w.denoise > 0 ? ops::gaussianBlur(*in[0], w.denoise) : *in[0];
        fx::applyPixelOp(mask, gpu::OpHslSecondary, w.only(), w.fix);
        if (w.blur > 0) mask = ops::gaussianBlur(mask, w.blur);
        fx::applyPixelOp(*out, gpu::OpHslSecondary, w.all(), w.fix);
        const auto lum = [](const float* p) { return p[3] > 0 ? (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / p[3] : 0.f; };
        if (w.sharpen != 0) {
            const Image blurred = ops::gaussianBlur(*out, w.sharpSize);
            float* o = out->data();
            const float* b = blurred.data();
            for (std::size_t i = 0; i < out->pixelCount() * 4; i += 4) {
                const float y = lum(o + i), e = y > 0 ? linearToSrgb(y) : 0, by = lum(b + i);
                if (y <= 1e-7f) continue;
                const float k = srgbToLinear(std::max(e + (e - (by > 0 ? linearToSrgb(by) : 0)) * w.sharpen, 0.f)) / y;
                for (std::size_t c = 0; c < 3; ++c) o[i + c] *= k;
            }
        }
        const float *org = in[0]->data(), *k = mask.data();
        float* o = out->data();
        JobSystem::instance().parallelFor(0, out->pixelCount(), 16384, [&](std::size_t from, std::size_t end) {
            for (std::size_t i = from * 4; i < end * 4; i += 4) {
                const float m = k[i + 3] > 0 ? std::clamp(k[i] / k[i + 3], 0.f, 1.f) : 0, a = org[i + 3];
                const float rest = w.show > 1.5f ? 0 : lum(org + i) * a;
                for (std::size_t c = 0; c < 3; ++c) {
                    const float v = org[i + c] + (o[i + c] - org[i + c]) * m;
                    o[i + c] = w.show > 2.5f ? srgbToLinear(m) * a : w.show > 0.5f ? rest + (v - rest) * m : v;
                }
                o[i + 3] = a;
            }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const Work w = work(ctx);
        auto out = dev.copy(*in[0]);
        if (!w.refined()) {
            dev.pixelOp(*out, gpu::OpHslSecondary, w.key, w.fix);
            return out;
        }
        auto mask = w.denoise > 0 ? dev.gaussianBlur(*in[0], w.denoise) : dev.copy(*in[0]);
        dev.pixelOp(*mask, gpu::OpHslSecondary, w.only(), w.fix);
        if (w.blur > 0) mask = dev.gaussianBlur(*mask, w.blur);
        dev.pixelOp(*out, gpu::OpHslSecondary, w.all(), w.fix);
        if (w.sharpen != 0) {
            auto blurred = dev.gaussianBlur(*out, w.sharpSize);
            out = stylizeKernel(dev, *out, 10, {w.sharpen, 0}, blurred.get());
        }
        return stylizeKernel(dev, *in[0], 11, {w.show}, out.get(), 0, 0, mask.get());
    }

private:
    using Numbers = std::array<float, 16>;
    struct Work {
        Numbers key{};
        std::vector<float> fix = std::vector<float>(grade::kSecondarySize);
        float denoise = 0, blur = 0, sharpen = 0, sharpSize = 0, show = 0;
        bool refined() const { return denoise > 0 || blur > 0 || sharpen != 0; }
        Numbers only() const { Numbers k = key; k[10] = 4; return k; }   // the choice itself
        Numbers all() const { Numbers k{}; grade::pack(grade::Key{}, 0, k.data()); return k; }  // the correction everywhere
    };
    Work work(const RenderContext& ctx) const {
        const auto v = [&](const std::string& k) { return getFloat(k, ctx.time); };
        const auto on = [&](const char* k) { return v(k) < 0.5f; };
        grade::Key key;
        if (on("hueOff")) key.hue = v("hue"), key.hueRange = v("hueRange"), key.hueSoft = v("hueSoft");
        if (on("satOff")) key.satLow = v("satLow"), key.satHigh = v("satHigh"), key.satSoft = v("satSoft");
        if (on("lumaOff")) key.lumaLow = v("lumaLow"), key.lumaHigh = v("lumaHigh"), key.lumaSoft = v("lumaSoft");
        key.invert = v("invert") > 0.5f;
        Work w;
        w.show = std::round(v("show"));
        grade::pack(key, static_cast<int>(w.show), w.key.data());
        grade::pack({.temperature = v("temperature"), .tint = v("tint"), .exposure = v("exposure"), .contrast = v("contrast"), .saturation = v("saturation")}, w.fix.data());
        packWheels(v, true, w.fix.data() + 16);
        w.denoise = v("denoise") * 0.08f * ctx.quality;
        w.blur = v("blur") * 0.3f * ctx.quality;
        w.sharpen = v("sharpen") / 100 * 2;
        w.sharpSize = std::max(2.4f * ctx.quality, 0.5f);
        return w;
    }
};

// The look: a .cube file by as much as wanted, faded film, sharpness, vibrance, saturation and the two tints.
class CreativeFx final : public Node {
public:
    CreativeFx() : Node("fx.color.lumetri_creative", 1) {
        addFloat("intensity", "Intensity", 100, 0, 200);
        addFloat("faded", "Faded Film", 0, 0, 100);
        addFloat("sharpen", "Sharpen", 0, -100, 100);
        addFloat("vibrance", "Vibrance", 0, -100, 100);
        addFloat("saturation", "Saturation", 100, 0, 200);
        for (const auto& [k, l] : {std::pair{"shadow", "Shadow Tint"}, std::pair{"highlight", "Highlight Tint"}})
            for (const char* a : {"X", "Y"}) addFloat(std::string(k) + a, std::string(l) + " " + a, 0, -1, 1);
        addFloat("balance", "Tint Balance", 0, -100, 100);
        setName("");  // the look's file
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        const auto v = [&](const char* k) { return getFloat(k, ctx.time); };
        if (const auto lut = look(); lut->size > 1 && v("intensity") > 0)
            fx::applyPixelOp(*out, gpu::OpLut3D, std::array<float, 16>{static_cast<float>(lut->size), v("intensity") / 100}, lut->table);
        if (const auto c = settings(ctx.time); !c.rests()) {
            std::array<float, 16> p{};
            grade::pack(c, p.data());
            fx::applyPixelOp(*out, gpu::OpCreative, p);
        }
        if (const float k = v("sharpen") / 100 * 2; k != 0) {
            const Image blurred = ops::gaussianBlur(*out, std::max(2.4f * ctx.quality, 0.5f));
            float* o = out->data();
            const float* b = blurred.data();
            const auto lum = [](const float* p) { return p[3] > 0 ? (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / p[3] : 0.f; };
            for (std::size_t i = 0; i < out->pixelCount() * 4; i += 4) {
                const float y = lum(o + i), by = lum(b + i);
                if (y <= 1e-7f) continue;
                const float e = linearToSrgb(y), gain = srgbToLinear(std::max(e + (e - (by > 0 ? linearToSrgb(by) : 0)) * k, 0.f)) / y;
                for (std::size_t c = 0; c < 3; ++c) o[i + c] *= gain;
            }
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto out = dev.copy(*in[0]);
        const auto v = [&](const char* k) { return getFloat(k, ctx.time); };
        if (const auto lut = look(); lut->size > 1 && v("intensity") > 0)
            dev.pixelOp(*out, gpu::OpLut3D, std::array<float, 16>{static_cast<float>(lut->size), v("intensity") / 100}, lut->table);
        if (const auto c = settings(ctx.time); !c.rests()) {
            std::array<float, 16> p{};
            grade::pack(c, p.data());
            dev.pixelOp(*out, gpu::OpCreative, p);
        }
        if (const float k = v("sharpen") / 100 * 2; k != 0) {
            auto blurred = dev.gaussianBlur(*out, std::max(2.4f * ctx.quality, 0.5f));
            out = stylizeKernel(dev, *out, 10, {k, 0}, blurred.get());
        }
        return out;
    }

private:
    grade::Creative settings(Time t) const {
        const auto v = [&](const char* k) { return getFloat(k, t); };
        return {v("faded"), v("vibrance"), v("saturation"), {v("shadowX"), v("shadowY")}, {v("highlightX"), v("highlightY")}, v("balance")};
    }
    std::shared_ptr<const fx::Lut3D> look() {
        return m_look.get(name(), [&] {  // one that cannot be read is kept too, as no table: it is not tried at every frame
            auto r = name().empty() ? Result<fx::Lut3D>(fx::Lut3D{}) : fx::loadLook(name());
            return std::make_shared<const fx::Lut3D>(r ? std::move(r.value()) : fx::Lut3D{});
        });
    }
    Remembered<fx::Lut3D> m_look;
};

class LensVignetteFx final : public PixelOpNode {
public:
    LensVignetteFx() : PixelOpNode("fx.color.lumetri_vignette", gpu::OpLensVignette) {
        addFloat("amount", "Amount", 0, -5, 5);
        addFloat("midpoint", "Midpoint", 50, 0, 100);
        addFloat("roundness", "Roundness", 0, -100, 100);
        addFloat("feather", "Feather", 50, 0, 100);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        const auto v = [&](const char* k) { return getFloat(k, t); };
        grade::pack(grade::Vignette{v("amount"), v("midpoint"), v("roundness"), v("feather")}, p);
    }
};

// Color Mode: a whole grade in one effect - tone and colour for the picture, its shadows, its highlights and one range of
// the user's own, up to eight colours shifted, then texture and sharpness. What is at rest costs nothing.
class ColorModeFx final : public Node {
public:
    ColorModeFx() : Node("fx.color.mode", 1) {
        for (const auto& [k, l] : kParts) {
            const std::string p = k, n = l;
            const auto name = [&](const char* what) { return n.empty() ? std::string(what) : n + " " + what; };
            addFloat(p + "contrast", name("Contrast"), 1, 0, 3);
            addFloat(p + "pivot", name("Pivot"), 0, -0.4f, 0.4f);
            addFloat(p + "exposure", name("Exposure"), 0, -5, 5);
            addFloat(p + "black", name("Black"), 0, -1, 1);
            addFloat(p + "temperature", name("Temperature"), 0, -100, 100);
            addFloat(p + "tint", name("Tint"), 0, -100, 100);
            addFloat(p + "balanceX", name("Balance Blue"), 0, -1, 1);
            addFloat(p + "balanceY", name("Balance Red"), 0, -1, 1);
            addFloat(p + "saturation", name("Saturation"), 1, 0, 3);
        }
        addFloat("rangeLow", "Range Low", 0.35f, 0, 1);
        addFloat("rangeHigh", "Range High", 0.65f, 0, 1);
        addFloat("rangeSoft", "Range Softness", 0.15f, 0, 0.5f);
        for (int i = 1; i <= kShifts; ++i) {
            const std::string p = "hue" + std::to_string(i), n = "Color " + std::to_string(i);
            addFloat(p, n, -1, -1, 360);  // below 0: not there
            addFloat(p + "Sat", n + " Saturation Shift", 0, -1, 1);
            addFloat(p + "Turn", n + " Hue Shift", 0, -1, 1);
            addFloat(p + "Luma", n + " Luma Shift", 0, -1, 1);
        }
        addFloat("texture", "Texture", 0, -100, 100);
        addFloat("textureSize", "Texture Size", 8, 1, 60);
        addFloat("sharpness", "Sharpness", 0, -100, 100);
        addFloat("sharpnessSize", "Sharpness Size", 1.2f, 0.3f, 10);
        addFloat("sharpnessThreshold", "Sharpness Threshold", 0, 0, 0.2f);
        addBool("toneOff", "Color & Contrast Off", false);
        addBool("shiftOff", "Color Shift Off", false);
        addBool("detailOff", "Detail Off", false);
        for (const char* k : kSilent) addBool(std::string(k) + "Off", std::string(k) + " Off", false);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        std::vector<float> table;
        if (tone(ctx.time, table)) fx::applyPixelOp(*out, gpu::OpColorMode, std::array<float, 16>{}, table);
        if (shifts(ctx.time, table)) fx::applyPixelOp(*out, gpu::OpGradeCurves, std::array<float, 16>{}, table);
        const Detail d = detail(ctx);
        const auto eachLuma = [&](const Image& second, const std::function<float(float, const float*)>& to) {
            float* o = out->data();
            const float* s = second.data();
            JobSystem::instance().parallelFor(0, out->pixelCount(), 16384, [&](std::size_t from, std::size_t end) {
                for (std::size_t i = from * 4; i < end * 4; i += 4) {
                    const float y = o[i + 3] > 0 ? (0.2126f * o[i] + 0.7152f * o[i + 1] + 0.0722f * o[i + 2]) / o[i + 3] : 0;
                    if (y <= 1e-7f) continue;
                    const float k = srgbToLinear(std::max(to(linearToSrgb(y), s + i), 0.f)) / y;
                    for (std::size_t c = 0; c < 3; ++c) o[i + c] *= k;
                }
            });
        };
        if (d.texture != 1) {
            Image m = *out;
            fx::applyPixelOp(m, gpu::OpDetailMoments, std::array<float, 16>{});
            m = ops::gaussianBlur(m, d.size);
            fx::applyPixelOp(m, gpu::OpDetailLine, std::array<float, 16>{kEdge});
            m = ops::gaussianBlur(m, d.size);
            eachLuma(m, [&](float e, const float* l) { const float base = l[0] * e + l[1]; return base + (e - base) * d.texture; });
        }
        if (d.sharp != 0) {
            const Image blur = ops::gaussianBlur(*out, d.sharpSize);
            eachLuma(blur, [&](float e, const float* b) {
                const float y = b[3] > 0 ? (0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2]) / b[3] : 0, by = e - (y > 0 ? linearToSrgb(y) : 0);
                return e + by * d.sharp * (d.threshold > 0 ? std::clamp(std::fabs(by) / d.threshold, 0.f, 1.f) : 1.f);
            });
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto out = dev.copy(*in[0]);
        std::vector<float> table;
        const std::array<float, 16> none{};
        if (tone(ctx.time, table)) dev.pixelOp(*out, gpu::OpColorMode, none, table);
        if (shifts(ctx.time, table)) dev.pixelOp(*out, gpu::OpGradeCurves, none, table);
        const Detail d = detail(ctx);
        if (d.texture != 1) {
            auto m = dev.copy(*out);
            dev.pixelOp(*m, gpu::OpDetailMoments, none);
            m = dev.gaussianBlur(*m, d.size);
            dev.pixelOp(*m, gpu::OpDetailLine, std::array<float, 16>{kEdge});
            m = dev.gaussianBlur(*m, d.size);
            out = stylizeKernel(dev, *out, 9, {d.texture}, m.get());
        }
        if (d.sharp != 0) {
            auto blur = dev.gaussianBlur(*out, d.sharpSize);
            out = stylizeKernel(dev, *out, 10, {d.sharp, d.threshold}, blur.get());
        }
        return out;
    }

private:
    static constexpr int kShifts = 8;
    static constexpr float kEdge = 0.0016f;  // a step of 4 % of the range is an edge; what is smaller is texture
    static constexpr std::pair<const char*, const char*> kParts[grade::kModeParts] = {{"", ""}, {"sh.", "Shadows"}, {"hi.", "Highlights"}, {"my.", "Range"}};
    static constexpr const char* kSilent[] = {"contrast", "exposure", "temperature", "balance", "saturation", "sat", "turn", "luma", "texture", "sharpness"};
    struct Detail { float texture, size, sharp, sharpSize, threshold; };

    bool off(const char* key, Time t) const { return getFloat(std::string(key) + "Off", t) > 0.5f; }
    bool tone(Time t, std::vector<float>& table) const {
        if (off("tone", t)) return false;
        grade::ModePart parts[grade::kModeParts];
        bool work = false;
        for (std::size_t z = 0; z < grade::kModeParts; ++z) {
            const auto v = [&](const char* key) { return getFloat(std::string(kParts[z].first) + key, t); };
            grade::ModePart& p = parts[z];
            if (!off("temperature", t)) p.temperature = v("temperature"), p.tint = v("tint");
            if (!off("balance", t)) p.balanceX = v("balanceX"), p.balanceY = v("balanceY");
            if (!off("exposure", t)) p.exposure = v("exposure"), p.black = v("black");
            if (!off("contrast", t)) p.contrast = v("contrast"), p.pivot = v("pivot");
            if (!off("saturation", t)) p.saturation = v("saturation");
            p.low = getFloat("rangeLow", t), p.high = getFloat("rangeHigh", t), p.soft = getFloat("rangeSoft", t);
            work = work || !p.rests();
        }
        if (!work) return false;
        table.resize(grade::kModeParts * grade::kModeSize);
        grade::pack(parts, table.data());
        return true;
    }
    bool shifts(Time t, std::vector<float>& table) const {
        if (off("shift", t)) return false;
        std::vector<grade::Shift> s;
        for (int i = 1; i <= kShifts; ++i) {
            const std::string p = "hue" + std::to_string(i);
            if (const float hue = getFloat(p, t); hue >= 0)
                s.push_back({hue, off("sat", t) ? 0 : getFloat(p + "Sat", t), off("turn", t) ? 0 : getFloat(p + "Turn", t), off("luma", t) ? 0 : getFloat(p + "Luma", t)});
        }
        std::vector<grade::CurvePoint> lines[3];
        grade::shiftCurves(s, lines);
        if (lines[0].empty()) return false;
        table.resize(grade::kCurveCount * grade::kCurveSize);
        for (std::size_t i = 0; i < grade::kCurveCount; ++i) {
            const bool hue = i >= grade::HueSat && i <= grade::HueLuma;
            grade::curveSamples(hue ? lines[i - grade::HueSat] : std::vector<grade::CurvePoint>{}, hue, i >= grade::HueSat, table.data() + i * grade::kCurveSize);
        }
        return true;
    }
    Detail detail(const RenderContext& ctx) const {
        const Time t = ctx.time;
        if (off("detail", t)) return {1, 0, 0, 0, 0};
        const float k = off("texture", t) ? 0 : getFloat("texture", t) / 100, s = off("sharpness", t) ? 0 : getFloat("sharpness", t) / 100;
        return {k < 0 ? 1 + std::max(k, -1.f) : 1 + 2 * k, std::max(px("textureSize", ctx) * 3, 1.f), s < 0 ? std::max(s, -1.f) : 2 * s, std::max(px("sharpnessSize", ctx) * 3, 0.5f), getFloat("sharpnessThreshold", t)};
    }
};

class CropFx final : public Node {
public:
    CropFx() : Node("fx.transform.crop", 1) {
        addFloat("left", "Left", 0, 0, 100); addFloat("top", "Top", 0, 0, 100);
        addFloat("right", "Right", 0, 0, 100); addFloat("bottom", "Bottom", 0, 0, 100);
        addFloat("feather", "Edge Feather", 0, 0, 200);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        const float w = float(out->width()), h = float(out->height());
        const float l = getFloat("left", ctx.time) / 100 * w, r = w - getFloat("right", ctx.time) / 100 * w;
        const float t = getFloat("top", ctx.time) / 100 * h, b = h - getFloat("bottom", ctx.time) / 100 * h;
        const float f = std::max(px("feather", ctx), 0.5f);
        for (int y = 0; y < out->height(); ++y) {
            float* p = out->row(y);
            for (int x = 0; x < out->width(); ++x, p += 4) {
                float px = x + 0.5f, py = y + 0.5f;
                float d = std::min({px - l, r - px, py - t, b - py});
                float k = clamp01(d / f + 0.5f);
                if (k < 1) for (int c = 0; c < 4; ++c) p[c] *= k;
            }
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float w = float(in[0]->width()), h = float(in[0]->height());
        return stylizeKernel(dev, *in[0], 0,
                             {getFloat("left", ctx.time) / 100 * w, w - getFloat("right", ctx.time) / 100 * w,
                              getFloat("top", ctx.time) / 100 * h, h - getFloat("bottom", ctx.time) / 100 * h,
                              std::max(px("feather", ctx), 0.5f)});
    }
};

// ================================================================ convolution / sampling (CPU)
// Each pixel becomes the mean of the picture at the same few offsets from it (bilinear, the edge pixels going on outside).
// The offsets being the same everywhere, their weights are too: whole rows are added up at a time.
void averageAtOffsets(const Image& src, Image& out, std::span<const Vec2> offsets) {
    const int w = src.width(), h = src.height();
    const float* const from = src.data();
    float* const to = out.data();
    const float share = 1.0f / float(offsets.size());
    JobSystem::instance().parallelFor(0, size_t(h), 8, [&](size_t ya, size_t yb) {
        for (size_t y = ya; y < yb; ++y) {
            float* const o = to + y * size_t(w) * 4;
            std::fill_n(o, size_t(w) * 4, 0.0f);
            for (const Vec2 by : offsets) {
                const float sy = std::clamp(float(y) + by.y, 0.0f, float(h - 1));
                const int y0 = int(sy), y1 = std::min(y0 + 1, h - 1);
                const float ty = sy - float(y0);
                const float *a = from + size_t(y0) * size_t(w) * 4, *b = from + size_t(y1) * size_t(w) * 4;
                const int shift = int(std::floor(by.x));
                const float tx = by.x - float(shift);
                const float w00 = (1 - tx) * (1 - ty) * share, w10 = tx * (1 - ty) * share, w01 = (1 - tx) * ty * share, w11 = tx * ty * share;
                // Where both columns are inside the picture; outside that the edge column stands in.
                const int in0 = std::clamp(-shift, 0, w), in1 = std::clamp(w - 1 - shift, in0, w);
                const auto edge = [&](int x) {
                    const float sx = std::clamp(float(x) + by.x, 0.0f, float(w - 1));
                    const int x0 = int(sx), x1 = std::min(x0 + 1, w - 1);
                    const float u = sx - float(x0);
                    for (int c = 0; c < 4; ++c) {
                        const float top = a[x0 * 4 + c] + (a[x1 * 4 + c] - a[x0 * 4 + c]) * u;
                        const float low = b[x0 * 4 + c] + (b[x1 * 4 + c] - b[x0 * 4 + c]) * u;
                        o[x * 4 + c] += (top + (low - top) * ty) * share;
                    }
                };
                for (int x = 0; x < in0; ++x) edge(x);
                const float *pa = a + (in0 + shift) * 4, *pb = b + (in0 + shift) * 4;
                float* const po = o + in0 * 4;
                const int n = (in1 - in0) * 4;
                for (int i = 0; i < n; ++i) po[i] += pa[i] * w00 + pa[i + 4] * w10 + pb[i] * w01 + pb[i + 4] * w11;
                for (int x = in1; x < w; ++x) edge(x);
            }
        }
    });
}

class DirectionalBlurFx final : public Node {
public:
    DirectionalBlurFx() : Node("fx.blur.directional", 1) {
        addFloat("direction", "Direction", 0, -360, 360);
        addFloat("length", "Blur Length", 20, 0, 500);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        float len = getFloat("length", ctx.time) * ctx.quality, a = degToRad(getFloat("direction", ctx.time));
        if (len < 0.5f) return copyOf(in[0]);
        Vec2 dir{std::sin(a), -std::cos(a)}; // 0 deg = vertical, like the NLE convention
        std::vector<Vec2> along(size_t(std::max(2, static_cast<int>(len))));
        for (size_t i = 0; i < along.size(); ++i) along[i] = dir * ((float(i) / float(along.size() - 1) - 0.5f) * len);
        auto out = std::make_shared<Image>(Image::uninitialized(s.width(), s.height()));
        averageAtOffsets(s, *out, along);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        float len = getFloat("length", ctx.time) * ctx.quality, a = degToRad(getFloat("direction", ctx.time));
        if (len < 0.5f) return dev.copy(*in[0]);
        return stylizeKernel(dev, *in[0], 1, {std::sin(a), -std::cos(a), len, float(std::max(2, static_cast<int>(len)))});
    }
};
class ZoomBlurFx final : public Node {
public:
    ZoomBlurFx() : Node("fx.blur.radial_zoom", 1) {
        addVec2("center", "Center", {960, 540});
        addFloat("amount", "Amount", 20, 0, 100);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        Vec2 c = getVec2("center", ctx.time) * ctx.quality;
        float amt = getFloat("amount", ctx.time) / 100.0f;
        constexpr int n = 24;
        const int w = s.width(), h = s.height();
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        const float* const from = s.data();
        float* const to = out->data();
        JobSystem::instance().parallelFor(0, size_t(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const Vec2 p{float(x) + 0.5f, float(y) + 0.5f};
                    float sum[4] = {0, 0, 0, 0};
                    for (int i = 0; i < n; ++i) {
                        const Vec2 at = c + (p - c) * (1 - amt * (float(i) / float(n - 1)) * 0.5f);
                        const float sx = std::clamp(at.x - 0.5f, 0.0f, float(w - 1)), sy = std::clamp(at.y - 0.5f, 0.0f, float(h - 1));
                        const int ix = int(sx), iy = int(sy);
                        const float tx = sx - float(ix), ty = sy - float(iy);
                        const float* a = from + (size_t(iy) * size_t(w) + size_t(ix)) * 4;
                        const float* b = iy + 1 < h ? a + size_t(w) * 4 : a;
                        const int next = ix + 1 < w ? 4 : 0;
                        const float w00 = (1 - tx) * (1 - ty), w10 = tx * (1 - ty), w01 = (1 - tx) * ty, w11 = tx * ty;
                        for (int k = 0; k < 4; ++k) sum[k] += a[k] * w00 + a[k + next] * w10 + b[k] * w01 + b[k + next] * w11;
                    }
                    float* o = to + (y * size_t(w) + size_t(x)) * 4;
                    for (int k = 0; k < 4; ++k) o[k] = sum[k] * (1.0f / n);
                }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        Vec2 c = getVec2("center", ctx.time) * ctx.quality;
        return stylizeKernel(dev, *in[0], 2, {c.x, c.y, getFloat("amount", ctx.time) / 100.0f});
    }
};
class UnsharpMaskFx final : public Node {
public:
    UnsharpMaskFx() : Node("fx.blur.unsharp_mask", 1) {
        addFloat("amount", "Amount", 50, 0, 500);
        addFloat("radius", "Radius", 2, 0.5f, 100);
        addFloat("threshold", "Threshold", 0, 0, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        Image blur = ops::gaussianBlur(*in[0], getFloat("radius", ctx.time) * 3 * ctx.quality);
        ImagePtr out = copyOf(in[0]);
        const float amt = getFloat("amount", ctx.time) / 100, th = getFloat("threshold", ctx.time);
        float* o = out->data();
        const float* b = blur.data();
        for (size_t i = 0; i < out->pixelCount() * 4; ++i) {
            if (i % 4 == 3) continue;
            float d = o[i] - b[i];
            if (std::fabs(d) >= th * o[i - i % 4 + 3]) o[i] = std::max(0.0f, o[i] + d * amt);
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto blur = dev.gaussianBlur(*in[0], getFloat("radius", ctx.time) * 3 * ctx.quality);
        return stylizeKernel(dev, *in[0], 8, {getFloat("amount", ctx.time) / 100, getFloat("threshold", ctx.time)}, blur.get());
    }
};
class SharpenFx final : public Node {
public:
    SharpenFx() : Node("fx.blur.sharpen", 1) { addFloat("amount", "Sharpen Amount", 25, 0, 500); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        const float k = getFloat("amount", ctx.time) / 100;
        auto out = std::make_shared<Image>(s.width(), s.height());
        for (int y = 0; y < s.height(); ++y)
            for (int x = 0; x < s.width(); ++x) {
                auto px = [&](int dx, int dy) {
                    return s.pixel(std::clamp(x + dx, 0, s.width() - 1), std::clamp(y + dy, 0, s.height() - 1));
                };
                Color c = px(0, 0), n = px(-1, 0) + px(1, 0) + px(0, -1) + px(0, 1);
                Color r = c * (1 + 4 * k) + n * (-k);
                r.a = c.a;
                r.r = std::max(r.r, 0.f); r.g = std::max(r.g, 0.f); r.b = std::max(r.b, 0.f);
                out->setPixel(x, y, r);
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        return stylizeKernel(dev, *in[0], 3, {getFloat("amount", ctx.time) / 100});
    }
};
class EmbossFx final : public Node {
public:
    EmbossFx() : Node("fx.stylize.emboss", 1) {
        addFloat("direction", "Direction", 45, -360, 360);
        addFloat("relief", "Relief", 2, 0.5f, 10);
        addFloat("blend", "Blend With Original", 0, 0, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        float a = degToRad(getFloat("direction", ctx.time)), rel = getFloat("relief", ctx.time), bl = getFloat("blend", ctx.time);
        Vec2 d{std::cos(a) * rel, -std::sin(a) * rel};
        auto out = std::make_shared<Image>(s.width(), s.height());
        for (int y = 0; y < s.height(); ++y)
            for (int x = 0; x < s.width(); ++x) {
                auto lum = [&](Vec2 o) {
                    Color c = s.sample(std::clamp(x + 0.5f + o.x, 0.5f, s.width() - 0.5f), std::clamp(y + 0.5f + o.y, 0.5f, s.height() - 0.5f));
                    return c.a > 0 ? (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / c.a : 0.f;
                };
                float v = srgbToLinear(clamp01(0.5f + (linearToSrgb(lum(d)) - linearToSrgb(lum(d * -1.0f)))));
                Color o = s.pixel(x, y);
                Color e{v * o.a, v * o.a, v * o.a, o.a};
                out->setPixel(x, y, lerp(e, o, bl));
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        float a = degToRad(getFloat("direction", ctx.time)), rel = getFloat("relief", ctx.time);
        return stylizeKernel(dev, *in[0], 4, {std::cos(a) * rel, -std::sin(a) * rel, getFloat("blend", ctx.time)});
    }
};
class FindEdgesFx final : public Node {
public:
    FindEdgesFx() : Node("fx.stylize.find_edges", 1) { addBool("invert", "Invert", false); addFloat("blend", "Blend With Original", 0, 0, 1); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        bool inv = getFloat("invert", ctx.time) > 0.5f;
        float bl = getFloat("blend", ctx.time);
        auto out = std::make_shared<Image>(s.width(), s.height());
        auto L = [&](int x, int y) {
            Color c = s.pixel(std::clamp(x, 0, s.width() - 1), std::clamp(y, 0, s.height() - 1));
            return c.a > 0 ? linearToSrgb((0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / c.a) : 0.f;
        };
        for (int y = 0; y < s.height(); ++y)
            for (int x = 0; x < s.width(); ++x) {
                float gx = -L(x - 1, y - 1) - 2 * L(x - 1, y) - L(x - 1, y + 1) + L(x + 1, y - 1) + 2 * L(x + 1, y) + L(x + 1, y + 1);
                float gy = -L(x - 1, y - 1) - 2 * L(x, y - 1) - L(x + 1, y - 1) + L(x - 1, y + 1) + 2 * L(x, y + 1) + L(x + 1, y + 1);
                float m = clamp01(std::sqrt(gx * gx + gy * gy));
                float v = srgbToLinear(inv ? m : 1 - m); // like the NLE: dark edges on white
                Color o = s.pixel(x, y);
                out->setPixel(x, y, lerp(Color{v * o.a, v * o.a, v * o.a, o.a}, o, bl));
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        return stylizeKernel(dev, *in[0], 5, {getFloat("invert", ctx.time) > 0.5f ? 1.f : 0.f, getFloat("blend", ctx.time)});
    }
};
class MosaicFx final : public Node {
public:
    MosaicFx() : Node("fx.stylize.mosaic", 1) { addFloat("hblocks", "Horizontal Blocks", 40, 1, 400); addFloat("vblocks", "Vertical Blocks", 24, 1, 400); }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        int hb = std::max(1, int(getFloat("hblocks", ctx.time))), vb = std::max(1, int(getFloat("vblocks", ctx.time)));
        auto out = std::make_shared<Image>(s.width(), s.height());
        for (int by = 0; by < vb; ++by)
            for (int bx = 0; bx < hb; ++bx) {
                int x0 = bx * s.width() / hb, x1 = (bx + 1) * s.width() / hb;
                int y0 = by * s.height() / vb, y1 = (by + 1) * s.height() / vb;
                Color acc; acc.a = 0;
                int n = 0;
                for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) { acc = acc + s.pixel(x, y); ++n; }
                if (n) acc = acc * (1.0f / n);
                for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) out->setPixel(x, y, acc);
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        int hb = std::max(1, int(getFloat("hblocks", ctx.time))), vb = std::max(1, int(getFloat("vblocks", ctx.time)));
        hb = std::min(hb, in[0]->width());   // more blocks than pixels: the CPU leaves empty blocks out
        vb = std::min(vb, in[0]->height());
        auto blocks = stylizeKernel(dev, *in[0], 6, {}, nullptr, hb, vb);
        return stylizeKernel(dev, *in[0], 7, {}, blocks.get(), hb, vb);
    }
};

// Runs engine/shaders/generate.comp: output = src-sized; `extra` is binding 2.
gpu::TexturePtr generateKernel(gpu::Device& dev, gpu::Texture& src, int mode, int ia, std::initializer_list<float> p,
                               gpu::Texture* extra = nullptr) {
    struct { int w, h, mode, ia; float p[28]; } pc{src.width(), src.height(), mode, ia, {}};
    std::copy(p.begin(), p.end(), pc.p);
    auto out = dev.create(src.width(), src.height());
    std::vector<gpu::Texture*> tex{out.get(), &src};
    if (extra) tex.push_back(extra);
    dev.dispatch({"generate", tex, &pc, sizeof(pc), {}, (src.width() + 15) / 16, (src.height() + 15) / 16});
    return out;
}

inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16;
    return x;
}
class NoiseFx final : public Node {
public:
    NoiseFx() : Node("fx.noise.noise", 1) {
        addFloat("amount", "Amount of Noise", 10, 0, 100);
        addBool("color", "Use Color Noise", false);
        addBool("animated", "Animated", true);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        ImagePtr out = copyOf(in[0]);
        float amt = getFloat("amount", ctx.time) / 100 * 0.5f;
        bool col = getFloat("color", ctx.time) > 0.5f;
        uint32_t seed = getFloat("animated", ctx.time) > 0.5f ? static_cast<uint32_t>(ctx.rate.frameAt(ctx.time)) * 7919u : 0u;
        for (int y = 0; y < out->height(); ++y) {
            float* p = out->row(y);
            for (int x = 0; x < out->width(); ++x, p += 4) {
                if (p[3] <= 0) continue;
                uint32_t h = hash32(static_cast<uint32_t>(y) * 73856093u ^ static_cast<uint32_t>(x) * 19349663u ^ seed);
                for (int c = 0; c < 3; ++c) {
                    uint32_t hc = col ? hash32(h + c) : h;
                    float n = ((hc & 0xFFFF) / 65535.0f - 0.5f) * 2 * amt;
                    float e = linearToSrgb(p[c] / p[3]) + n;
                    p[c] = srgbToLinear(clamp01(e)) * p[3];
                }
            }
        }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        uint32_t seed = getFloat("animated", ctx.time) > 0.5f ? static_cast<uint32_t>(ctx.rate.frameAt(ctx.time)) * 7919u : 0u;
        return generateKernel(dev, *in[0], 0, static_cast<int>(seed),
                              {getFloat("amount", ctx.time) / 100 * 0.5f, getFloat("color", ctx.time) > 0.5f ? 1.f : 0.f});
    }
};

// ================================================================ generators
class FourColorGradientFx final : public Node {
public:
    FourColorGradientFx() : Node("fx.generate.four_color_gradient", 1) {
        addColor("c1", "Color 1", {1, 0.9f, 0, 1}); addVec2("p1", "Point 1", {192, 108});
        addColor("c2", "Color 2", {0, 0.8f, 0.1f, 1}); addVec2("p2", "Point 2", {1728, 108});
        addColor("c3", "Color 3", {0.9f, 0, 0.9f, 1}); addVec2("p3", "Point 3", {192, 972});
        addColor("c4", "Color 4", {0, 0.2f, 1, 1}); addVec2("p4", "Point 4", {1728, 972});
        addFloat("blend", "Blend", 100, 1, 500);
        addFloat("opacity", "Opacity", 1, 0, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const int w = in[0] ? in[0]->width() : ctx.outWidth(), h = in[0] ? in[0]->height() : ctx.outHeight();
        Image g(w, h);
        Color c[4]; Vec2 p[4];
        const char* ck[4] = {"c1", "c2", "c3", "c4"};
        const char* pk[4] = {"p1", "p2", "p3", "p4"};
        for (int i = 0; i < 4; ++i) { c[i] = getColor(ck[i], ctx.time); p[i] = getVec2(pk[i], ctx.time) * (float(w) / ctx.width); }
        const float pw = 2.0f + getFloat("blend", ctx.time) / 50.0f;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float ws = 0; Color acc{0, 0, 0, 0};
                for (int i = 0; i < 4; ++i) {
                    float d = std::max(1.0f, Vec2(x + 0.5f - p[i].x, y + 0.5f - p[i].y).length());
                    float wt = 1.0f / std::pow(d, pw);
                    acc = acc + c[i] * wt; ws += wt;
                }
                acc = acc * (1.0f / ws);
                g.setPixel(x, y, {acc.r * acc.a, acc.g * acc.a, acc.b * acc.a, acc.a});
            }
        ImagePtr out = in[0] ? copyOf(in[0]) : std::make_shared<Image>(w, h);
        ops::composite(*out, g, Mat3::identity(), getFloat("opacity", ctx.time));
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const int w = in[0]->width();
        const char* ck[4] = {"c1", "c2", "c3", "c4"};
        const char* pk[4] = {"p1", "p2", "p3", "p4"};
        Color c[4];
        Vec2 p[4];
        for (int i = 0; i < 4; ++i) { c[i] = getColor(ck[i], ctx.time); p[i] = getVec2(pk[i], ctx.time) * (float(w) / ctx.width); }
        auto layer = generateKernel(dev, *in[0], 1, 0,
                                    {c[0].r, c[0].g, c[0].b, c[0].a, c[1].r, c[1].g, c[1].b, c[1].a, c[2].r, c[2].g, c[2].b, c[2].a,
                                     c[3].r, c[3].g, c[3].b, c[3].a, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y, p[3].x, p[3].y,
                                     2.0f + getFloat("blend", ctx.time) / 50.0f});
        auto out = dev.copy(*in[0]);
        dev.composite(*out, *layer, Mat3::identity(), getFloat("opacity", ctx.time), BlendMode::Normal);
        return out;
    }
};
class GridFx final : public Node {
public:
    GridFx() : Node("fx.generate.grid", 1) {
        addFloat("size", "Size", 100, 2, 2000);
        addFloat("border", "Border", 2, 0.5f, 100);
        addColor("color", "Color", {1, 1, 1, 1});
        addVec2("anchor", "Anchor", {0, 0});
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const int w = in[0] ? in[0]->width() : ctx.outWidth(), h = in[0] ? in[0]->height() : ctx.outHeight();
        ImagePtr out = in[0] ? copyOf(in[0]) : std::make_shared<Image>(w, h);
        float sz = px("size", ctx), bw = px("border", ctx);
        Vec2 an = pxv("anchor", ctx);
        Color c = getColor("color", ctx.time);
        // Line k sits at start + k * size (not accumulated: the GPU kernel computes the same positions).
        const float sx = std::fmod(an.x, sz), sy = std::fmod(an.y, sz);
        for (int k = 0; sx + k * sz < w; ++k) ops::drawRect(*out, {sx + k * sz - bw / 2, 0}, {bw, float(h)}, c);
        for (int k = 0; sy + k * sz < h; ++k) ops::drawRect(*out, {0, sy + k * sz - bw / 2}, {float(w), bw}, c);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        float sz = px("size", ctx), bw = px("border", ctx);
        Vec2 an = pxv("anchor", ctx);
        Color c = getColor("color", ctx.time);
        return generateKernel(dev, *in[0], 8, 0, {sz, bw, std::fmod(an.x, sz), std::fmod(an.y, sz), c.r, c.g, c.b, c.a});
    }
};
class RampFx final : public Node {
public:
    RampFx() : Node("fx.generate.ramp", 1) {
        addVec2("start", "Start of Ramp", {960, 0}); addColor("startColor", "Start Color", {0, 0, 0, 1});
        addVec2("end", "End of Ramp", {960, 1080}); addColor("endColor", "End Color", {1, 1, 1, 1});
        addChoice("shape", "Ramp Shape", {"Linear Ramp", "Radial Ramp"}, 0);
        addFloat("blend", "Blend With Original", 0, 0, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const int w = in[0] ? in[0]->width() : ctx.outWidth(), h = in[0] ? in[0]->height() : ctx.outHeight();
        float sc = float(w) / ctx.width;
        Vec2 a = getVec2("start", ctx.time) * sc, b = getVec2("end", ctx.time) * sc;
        Color ca = getColor("startColor", ctx.time), cb = getColor("endColor", ctx.time);
        bool radial = getFloat("shape", ctx.time) > 0.5f;
        float bl = getFloat("blend", ctx.time);
        auto out = std::make_shared<Image>(w, h);
        Vec2 ab = b - a;
        float len2 = std::max(1e-6f, ab.x * ab.x + ab.y * ab.y);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                Vec2 p{x + 0.5f, y + 0.5f};
                float t = radial ? (p - a).length() / std::sqrt(len2) : ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len2;
                Color c = lerp(ca, cb, clamp01(t));
                Color g{c.r * c.a, c.g * c.a, c.b * c.a, c.a};
                out->setPixel(x, y, in[0] ? lerp(g, in[0]->pixel(x, y), bl) : g);
            }
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        float sc = float(in[0]->width()) / ctx.width;
        Vec2 a = getVec2("start", ctx.time) * sc, b = getVec2("end", ctx.time) * sc;
        Color ca = getColor("startColor", ctx.time), cb = getColor("endColor", ctx.time);
        return generateKernel(dev, *in[0], 2, 1,
                              {a.x, a.y, b.x, b.y, ca.r, ca.g, ca.b, ca.a, cb.r, cb.g, cb.b, cb.a,
                               getFloat("shape", ctx.time) > 0.5f ? 1.f : 0.f, getFloat("blend", ctx.time)});
    }
};
// Animated fractal (value) noise, the basis of smoke/clouds/organic textures.
class FractalNoiseFx final : public Node {
public:
    FractalNoiseFx() : Node("fx.noise.fractal_noise", 1) {
        addFloat("contrast", "Contrast", 100, 0, 400);
        addFloat("brightness", "Brightness", 0, -100, 100);
        addFloat("scale", "Scale", 100, 10, 1000);
        addFloat("complexity", "Complexity", 6, 1, 10);
        addFloat("evolution", "Evolution", 0, -3600, 3600);
        addFloat("opacity", "Opacity", 1, 0, 1);
        addChoice("blend", "Blending Mode", {"normal", "add", "multiply", "screen", "overlay"}, 0);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const int w = in[0] ? in[0]->width() : ctx.outWidth(), h = in[0] ? in[0]->height() : ctx.outHeight();
        const float scale = getFloat("scale", ctx.time) * (float(w) / ctx.width);
        const int oct = int(getFloat("complexity", ctx.time));
        const float evo = getFloat("evolution", ctx.time) / 360.0f;
        const float con = getFloat("contrast", ctx.time) / 100, bri = getFloat("brightness", ctx.time) / 100;
        Image n(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float v = 0, amp = 0.5f, f = 1.0f / scale, norm = 0;
                for (int o = 0; o < oct; ++o) {
                    v += amp * valueNoise((x + 0.5f) * f, (y + 0.5f) * f, evo + o * 17.0f);
                    norm += amp; amp *= 0.5f; f *= 2.0f;
                }
                v = clamp01((v / norm - 0.5f) * con + 0.5f + bri);
                float l = srgbToLinear(v);
                n.setPixel(x, y, {l, l, l, 1});
            }
        ImagePtr out = in[0] ? copyOf(in[0]) : std::make_shared<Image>(w, h);
        static const BlendMode modes[5] = {BlendMode::Normal, BlendMode::Add, BlendMode::Multiply, BlendMode::Screen, BlendMode::Overlay};
        int m = std::clamp(int(std::lround(getFloat("blend", ctx.time))), 0, 4);
        ops::composite(*out, n, Mat3::identity(), getFloat("opacity", ctx.time), modes[m]);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float scale = getFloat("scale", ctx.time) * (float(in[0]->width()) / ctx.width);
        auto layer = generateKernel(dev, *in[0], 3, int(getFloat("complexity", ctx.time)),
                                    {1.0f / scale, getFloat("evolution", ctx.time) / 360.0f, getFloat("contrast", ctx.time) / 100,
                                     getFloat("brightness", ctx.time) / 100});
        static const BlendMode modes[5] = {BlendMode::Normal, BlendMode::Add, BlendMode::Multiply, BlendMode::Screen, BlendMode::Overlay};
        int m = std::clamp(int(std::lround(getFloat("blend", ctx.time))), 0, 4);
        auto out = dev.copy(*in[0]);
        dev.composite(*out, *layer, Mat3::identity(), getFloat("opacity", ctx.time), modes[m]);
        return out;
    }
private:
    static float lattice(int x, int y, int z) {
        return (hash32(static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ static_cast<uint32_t>(z) * 83492791u) & 0xFFFF) / 65535.0f;
    }
    static float valueNoise(float x, float y, float z) {
        int xi = int(std::floor(x)), yi = int(std::floor(y)), zi = int(std::floor(z));
        float xf = x - xi, yf = y - yi, zf = z - zi;
        auto s = [](float t) { return t * t * (3 - 2 * t); };
        float u = s(xf), v = s(yf), wv = s(zf);
        auto layer = [&](int zz) {
            float a = lattice(xi, yi, zz), b = lattice(xi + 1, yi, zz), c = lattice(xi, yi + 1, zz), d = lattice(xi + 1, yi + 1, zz);
            return lerp(lerp(a, b, u), lerp(c, d, u), v);
        };
        return lerp(layer(zi), layer(zi + 1), wv);
    }
};
class LensFlareFx final : public Node {
public:
    LensFlareFx() : Node("fx.generate.lens_flare", 1) {
        addVec2("center", "Flare Center", {1500, 250});
        addFloat("brightness", "Flare Brightness", 100, 0, 300);
        addFloat("blend", "Blend With Original", 0, 0, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const int w = in[0] ? in[0]->width() : ctx.outWidth(), h = in[0] ? in[0]->height() : ctx.outHeight();
        float sc = float(w) / ctx.width;
        Vec2 c = getVec2("center", ctx.time) * sc, mid{w * 0.5f, h * 0.5f};
        float br = getFloat("brightness", ctx.time) / 100;
        Image fl(w, h);
        struct Ghost { float t, r; Color col; };
        const Ghost ghosts[] = {{0, 0.10f, {1, 0.95f, 0.85f, 1}}, {0.5f, 0.03f, {0.4f, 0.6f, 1, 0.5f}},
                                {1.2f, 0.05f, {0.3f, 1, 0.5f, 0.4f}}, {1.6f, 0.02f, {1, 0.5f, 0.2f, 0.5f}}, {2.0f, 0.08f, {0.6f, 0.4f, 1, 0.25f}}};
        for (const auto& g : ghosts) {
            Vec2 pos = c + (mid - c) * g.t;
            float r = g.r * w;
            for (int y = std::max(0, int(pos.y - r * 2)); y < std::min(h, int(pos.y + r * 2)); ++y)
                for (int x = std::max(0, int(pos.x - r * 2)); x < std::min(w, int(pos.x + r * 2)); ++x) {
                    float d = Vec2(x + 0.5f - pos.x, y + 0.5f - pos.y).length() / r;
                    float k = std::exp(-d * d * 2.5f) * g.col.a * br;
                    float* p = fl.row(y) + x * 4;
                    p[0] += g.col.r * k; p[1] += g.col.g * k; p[2] += g.col.b * k; p[3] = std::min(1.0f, p[3] + k);
                }
        }
        ImagePtr out = in[0] ? copyOf(in[0]) : std::make_shared<Image>(w, h);
        float bl = getFloat("blend", ctx.time);
        ops::composite(*out, fl, Mat3::identity(), 1.0f - bl, BlendMode::Add);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const int w = in[0]->width(), h = in[0]->height();
        float sc = float(w) / ctx.width;
        Vec2 c = getVec2("center", ctx.time) * sc, mid{w * 0.5f, h * 0.5f};
        float br = getFloat("brightness", ctx.time) / 100;
        struct Ghost { float t, r; Color col; };
        const Ghost ghosts[] = {{0, 0.10f, {1, 0.95f, 0.85f, 1}}, {0.5f, 0.03f, {0.4f, 0.6f, 1, 0.5f}},
                                {1.2f, 0.05f, {0.3f, 1, 0.5f, 0.4f}}, {1.6f, 0.02f, {1, 0.5f, 0.2f, 0.5f}}, {2.0f, 0.08f, {0.6f, 0.4f, 1, 0.25f}}};
        auto fl = dev.create(w, h);  // ghosts accumulate like the CPU layer, one pass each
        for (const auto& g : ghosts) {
            Vec2 pos = c + (mid - c) * g.t;
            fl = generateKernel(dev, *fl, 5, 0, {pos.x, pos.y, g.r * w, g.col.r, g.col.g, g.col.b, g.col.a, br});
        }
        auto out = dev.copy(*in[0]);
        dev.composite(*out, *fl, Mat3::identity(), 1.0f - getFloat("blend", ctx.time), BlendMode::Add);
        return out;
    }
};
class StrobeFx final : public Node {
public:
    StrobeFx() : Node("fx.stylize.strobe_light", 1) {
        addColor("color", "Strobe Color", {1, 1, 1, 1});
        addFloat("duration", "Strobe Duration (secs)", 0.05f, 0.01f, 10);
        addFloat("period", "Strobe Period (secs)", 0.5f, 0.02f, 10);
        addFloat("blend", "Blend With Original", 0, 0, 1);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        double t = ctx.time.toDouble(), per = getFloat("period", ctx.time);
        if (std::fmod(t, per) >= getFloat("duration", ctx.time)) return copyOf(in[0]);
        Image flash = ops::solid(in[0]->width(), in[0]->height(), getColor("color", ctx.time));
        return std::make_shared<Image>(ops::mix(flash, *in[0], getFloat("blend", ctx.time)));
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        double t = ctx.time.toDouble(), per = getFloat("period", ctx.time);
        if (std::fmod(t, per) >= getFloat("duration", ctx.time)) return dev.copy(*in[0]);
        Color c = getColor("color", ctx.time);
        auto flash = dev.create(in[0]->width(), in[0]->height());
        dev.fill(*flash, {c.r * c.a, c.g * c.a, c.b * c.a, c.a});  // ops::solid premultiplies the same way
        return dev.mix(*flash, *in[0], getFloat("blend", ctx.time));
    }
};

// Shift Channels (After Effects' Shift Channels): each output channel is taken from a chosen source, worked out on
// the sRGB-encoded, unpremultiplied colour as After Effects does in its default (non-linear) working space.
class ShiftChannelsFx final : public Node {
public:
    ShiftChannelsFx() : Node("fx.channel.shift_channels", 1) {
        const std::vector<std::string> from{"Alpha", "Red", "Green", "Blue", "Luminance", "Hue",
                                            "Lightness", "Saturation", "Full", "Half", "Off"};
        addChoice("alpha", "Take Alpha From", from, kAlpha);
        addChoice("red", "Take Red From", from, kRed);
        addChoice("green", "Take Green From", from, kGreen);
        addChoice("blue", "Take Blue From", from, kBlue);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        const std::array<int, 4> pick{choice("red", ctx), choice("green", ctx), choice("blue", ctx), choice("alpha", ctx)};
        auto out = std::make_shared<Image>(Image::uninitialized(s.width(), s.height()));
        for (int y = 0; y < s.height(); ++y) {
            const float* src = s.row(y);
            float* dst = out->row(y);
            for (int x = 0; x < s.width(); ++x, src += 4, dst += 4) {
                const float a = std::clamp(src[3], 0.0f, 1.0f);
                // Encoded straight colour; values above white keep their brightness through the curve.
                std::array<float, 4> e{0, 0, 0, a};
                for (int c = 0; c < 3; ++c) e[c] = a > 0 ? linearToSrgb(src[c] / a) : 0.0f;
                std::array<float, 4> r{};
                for (int c = 0; c < 4; ++c) r[c] = sourceValue(pick[size_t(c)], e);
                const float na = std::clamp(r[3], 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c) dst[c] = srgbToLinear(r[c]) * na;
                dst[3] = na;
            }
        }
        return out;
    }

private:
    enum From { kAlpha, kRed, kGreen, kBlue, kLuminance, kHue, kLightness, kSaturation, kFull, kHalf, kOff };
    int choice(const char* key, const RenderContext& ctx) const {
        return std::clamp(int(std::lround(getFloat(key, ctx.time))), 0, int(kOff));
    }
    static float sourceValue(int from, const std::array<float, 4>& e) {
        const float r = e[0], g = e[1], b = e[2];
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), l = (mx + mn) * 0.5f, d = mx - mn;
        switch (from) {
        case kAlpha: return e[3];
        case kRed: return r;
        case kGreen: return g;
        case kBlue: return b;
        case kLuminance: return 0.2126f * r + 0.7152f * g + 0.0722f * b;
        case kLightness: return l;
        case kSaturation:
            if (d <= 0) return 0.0f;
            return l <= 0.5f ? d / std::max(mx + mn, 1e-6f) : d / std::max(2.0f - mx - mn, 1e-6f);
        case kHue: {
            if (d <= 0) return 0.0f;
            float h = mx == r ? (g - b) / d : mx == g ? 2.0f + (b - r) / d : 4.0f + (r - g) / d;
            h /= 6.0f;
            return h < 0 ? h + 1.0f : h;
        }
        case kFull: return 1.0f;
        case kHalf: return 0.5f;
        default: return 0.0f;
        }
    }
};

// Simple Choker (After Effects' Simple Choker): shrinks (positive) or spreads (negative) the matte by a distance in
// pixels, with fractional distances blended between the two whole ones. The colour keeps its own values; only
// coverage changes. "Matte" shows the resulting alpha in grey.
class SimpleChokerFx final : public Node {
public:
    SimpleChokerFx() : Node("fx.matte.simple_choker", 1) {
        addChoice("view", "View", {"Final Output", "Matte"}, 0);
        addFloat("choke", "Choke Matte", 0, -100, 100);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& s = *in[0];
        const int w = s.width(), h = s.height();
        const float dist = px("choke", ctx);
        const bool shrink = dist > 0;
        const float r = std::fabs(dist);
        const int r0 = int(std::floor(r)), r1 = int(std::ceil(r));
        const float f = r - float(r0);
        std::vector<float> alpha(size_t(w) * size_t(h));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) alpha[size_t(y) * size_t(w) + size_t(x)] = std::clamp(s.row(y)[x * 4 + 3], 0.0f, 1.0f);
        const std::vector<float> a0 = morph(alpha, w, h, r0, shrink);
        const std::vector<float> a1 = r1 == r0 ? a0 : morph(alpha, w, h, r1, shrink);
        const bool matte = std::lround(getFloat("view", ctx.time)) == 1;
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        for (int y = 0; y < h; ++y) {
            const float* src = s.row(y);
            float* dst = out->row(y);
            for (int x = 0; x < w; ++x, src += 4, dst += 4) {
                const size_t i = size_t(y) * size_t(w) + size_t(x);
                const float na = a0[i] + (a1[i] - a0[i]) * f;
                if (matte) {
                    dst[0] = dst[1] = dst[2] = na;
                    dst[3] = 1.0f;
                    continue;
                }
                const float a = src[3];
                for (int c = 0; c < 3; ++c) dst[c] = a > 0 ? src[c] / a * na : 0.0f;
                dst[3] = na;
            }
        }
        return out;
    }

private:
    // Minimum (shrink) or maximum (spread) over a (2r+1)-square window, separably: rows, then columns. Edges are
    // clamped, so a matte that fills the frame is not eaten from the frame's border.
    static std::vector<float> morph(const std::vector<float>& src, int w, int h, int r, bool shrink) {
        if (r <= 0) return src;
        // An earlier sample can be dropped once a later one is at least as extreme (it outlives it in the window).
        auto dominated = [shrink](float older, float newer) { return shrink ? older >= newer : older <= newer; };
        auto pass = [&](const std::vector<float>& in, int len, int lines, size_t step, size_t lineStep) {
            std::vector<float> out(in.size());
            std::vector<float> line(static_cast<size_t>(len));
            std::deque<int> q;
            for (int l = 0; l < lines; ++l) {
                for (int i = 0; i < len; ++i) line[size_t(i)] = in[size_t(l) * lineStep + size_t(i) * step];
                // Sliding window extreme (monotonic deque): linear in the line's length whatever the radius.
                q.clear();
                int next = 0;
                for (int i = 0; i < len; ++i) {
                    for (; next <= std::min(len - 1, i + r); ++next) {
                        while (!q.empty() && dominated(line[size_t(q.back())], line[size_t(next)])) q.pop_back();
                        q.push_back(next);
                    }
                    while (q.front() < i - r) q.pop_front();
                    out[size_t(l) * lineStep + size_t(i) * step] = line[size_t(q.front())];
                }
            }
            return out;
        };
        const std::vector<float> rows = pass(src, w, h, 1, size_t(w));
        return pass(rows, h, w, size_t(w), 1);
    }
};


// ================================================================ Batch 1 per-pixel & neighbourhood effects
class GammaCorrectionFx final : public PixelOpNode {
public:
    GammaCorrectionFx() : PixelOpNode("fx.image.gamma_correction", gpu::OpGammaCorrection) {
        addFloat("gamma", "Gamma", 8.0f, 0.0f, 20.0f);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        p[0] = getFloat("gamma", t);
    }
};

class ExtractFx final : public PixelOpNode {
public:
    ExtractFx() : PixelOpNode("fx.adjust.extract", gpu::OpExtract) {
        addFloat("black_input", "Black Input Level", 40.0f, 0.0f, 255.0f);
        addFloat("white_input", "White Input Level", 200.0f, 0.0f, 255.0f);
        addFloat("softness", "Softness", 20.0f, 0.0f, 100.0f);
        addBool("invert", "Invert", false);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        p[0] = getFloat("black_input", t) / 255.0f;
        p[1] = getFloat("white_input", t) / 255.0f;
        p[2] = getFloat("softness", t) / 255.0f;
        p[3] = getFloat("invert", t);
    }
};

class ProcAmpFx final : public PixelOpNode {
public:
    ProcAmpFx() : PixelOpNode("fx.adjust.proc_amp", gpu::OpProcAmp) {
        addFloat("brightness", "Brightness", 0.0f, -100.0f, 100.0f);
        addFloat("contrast", "Contrast", 100.0f, 0.0f, 200.0f);
        addFloat("hue", "Hue", 0.0f, -180.0f, 180.0f);
        addFloat("saturation", "Saturation", 140.0f, 0.0f, 200.0f);
        addBool("split_screen", "Split Screen", false);
        addFloat("split_percent", "Split Percent", 50.0f, 0.0f, 100.0f);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        p[0] = getFloat("brightness", t);
        p[1] = getFloat("contrast", t);
        p[2] = getFloat("hue", t);
        p[3] = getFloat("saturation", t);
        p[4] = getFloat("split_screen", t);
        p[5] = getFloat("split_percent", t);
    }
};

class ColorPassFx final : public PixelOpNode {
public:
    ColorPassFx() : PixelOpNode("fx.color.color_pass", gpu::OpColorPass) {
        addColor("color", "Colour", {0.9098f, 0.6314f, 0.2471f, 1.0f}).coded = true; // #E8A13F
        addFloat("similarity", "Similarity", 20.0f, 0.0f, 100.0f);
        addBool("reverse", "Reverse", false);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        rgb(t, "color", p);
        p[3] = getFloat("similarity", t);
        p[4] = getFloat("reverse", t);
    }
};

class ChangeToColorFx final : public PixelOpNode {
public:
    ChangeToColorFx() : PixelOpNode("fx.color.change_to_color", gpu::OpChangeToColor) {
        addColor("from", "From", {0.9098f, 0.6314f, 0.2471f, 1.0f}).coded = true; // #E8A13F
        addColor("to", "To", {0.1843f, 0.5255f, 0.8118f, 1.0f}).coded = true;     // #2F86CF
        addChoice("change", "Change", {"Hue", "Hue & Lightness", "Hue & Saturation", "Hue, Lightness & Saturation"}, 0);
        addChoice("change_by", "Change By", {"Setting to Colour", "Transforming to Colour"}, 0);
        addFloat("hue_tolerance", "Hue Tolerance", 5.0f, 0.0f, 100.0f);
        addFloat("softness", "Softness", 50.0f, 0.0f, 100.0f);
        addBool("view_matte", "View Correction Matte", false);
    }
    void pack(Time t, float p[16], std::vector<float>&) override {
        rgb(t, "from", p);
        rgb(t, "to", p + 3);
        p[6] = getFloat("change", t);
        p[7] = getFloat("change_by", t);
        p[8] = getFloat("hue_tolerance", t);
        p[9] = getFloat("softness", t);
        p[10] = getFloat("view_matte", t);
    }
};

// Runs engine/shaders/batch1_fx.comp: binding 0 = out, binding 1 = src, optional binding 2 = extra.
gpu::TexturePtr batch1Kernel(gpu::Device& dev, gpu::Texture& src, int mode, uint32_t seed,
                             std::initializer_list<float> p, gpu::Texture* extra = nullptr) {
    struct {
        int w, h, mode;
        uint32_t seed;
        float p[8];
    } pc{src.width(), src.height(), mode, seed, {}};
    std::copy_n(p.begin(), std::min<size_t>(p.size(), 8), pc.p);
    auto out = dev.create(src.width(), src.height());
    std::vector<gpu::Texture*> tex{out.get(), &src};
    if (extra) tex.push_back(extra);
    dev.dispatch({"batch1_fx", tex, &pc, sizeof(pc), {}, (src.width() + 15) / 16, (src.height() + 15) / 16});
    return out;
}

Color sampleClampedImg(const Image& img, Vec2 q) {
    const float w = static_cast<float>(img.width());
    const float h = static_cast<float>(img.height());
    return img.sample(std::clamp(q.x, 0.5f, w - 0.5f), std::clamp(q.y, 0.5f, h - 0.5f));
}

class DropShadowFx final : public Node {
public:
    DropShadowFx() : Node("fx.perspective.drop_shadow", 1) {
        addColor("shadow_color", "Shadow Colour", {0.0f, 0.0f, 0.0f, 1.0f});
        addFloat("opacity", "Opacity", 50.0f, 0.0f, 100.0f);
        addFloat("direction", "Direction", 135.0f, -360.0f, 360.0f);
        addFloat("distance", "Distance", 8.0f, 0.0f, 50.0f);
        addFloat("softness", "Softness", 12.0f, 0.0f, 50.0f);
        addBool("shadow_only", "Shadow Only", false);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const Color sc = getColor("shadow_color", ctx.time);
        const float lr = srgbToLinear(sc.r), lg = srgbToLinear(sc.g), lb = srgbToLinear(sc.b);
        const float op = clamp01(getFloat("opacity", ctx.time) / 100.0f);
        const float rad = degToRad(getFloat("direction", ctx.time));
        const float dist = px("distance", ctx);
        const float dx = std::sin(rad) * dist, dy = -std::cos(rad) * dist;
        const float soft = px("softness", ctx);
        const bool only = getFloat("shadow_only", ctx.time) > 0.5f;

        auto shadow = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const float sa = src.sample(x + 0.5f - dx, static_cast<float>(y) + 0.5f - dy).a * op;
                    shadow->setPixel(x, static_cast<int>(y), {lr * sa, lg * sa, lb * sa, sa});
                }
        });
        if (soft > 0.01f) *shadow = ops::gaussianBlur(*shadow, soft);
        if (only) return shadow;

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y) {
                const float* srow = src.row(static_cast<int>(y));
                const float* shrow = shadow->row(static_cast<int>(y));
                float* drow = out->row(static_cast<int>(y));
                for (int x = 0; x < w; ++x) {
                    const float* sp = srow + x * 4;
                    const float* hp = shrow + x * 4;
                    float* dp = drow + x * 4;
                    const float invA = 1.0f - sp[3];
                    for (int c = 0; c < 4; ++c) dp[c] = sp[c] + hp[c] * invA;
                }
            }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const Color sc = getColor("shadow_color", ctx.time);
        const float lr = srgbToLinear(sc.r), lg = srgbToLinear(sc.g), lb = srgbToLinear(sc.b);
        const float op = clamp01(getFloat("opacity", ctx.time) / 100.0f);
        const float rad = degToRad(getFloat("direction", ctx.time));
        const float dist = px("distance", ctx);
        const float dx = std::sin(rad) * dist, dy = -std::cos(rad) * dist;
        const float soft = px("softness", ctx);
        const bool only = getFloat("shadow_only", ctx.time) > 0.5f;

        auto shadow = batch1Kernel(dev, *in[0], 0, 0, {dx, dy, lr, lg, lb, op});
        if (soft > 0.01f) shadow = dev.gaussianBlur(*shadow, soft);
        if (only) return shadow;
        return batch1Kernel(dev, *in[0], 1, 0, {}, shadow.get());
    }
};

class BevelAlphaFx final : public Node {
public:
    BevelAlphaFx() : Node("fx.perspective.bevel_alpha", 1) {
        addFloat("edge_thickness", "Edge Thickness", 2.0f, 0.0f, 10.0f);
        addFloat("light_angle", "Light Angle", -60.0f, -360.0f, 360.0f);
        addColor("light_color", "Light Colour", {1.0f, 1.0f, 1.0f, 1.0f});
        addFloat("light_intensity", "Light Intensity", 0.40f, 0.0f, 1.0f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float thick = px("edge_thickness", ctx);
        const float intensity = clamp01(getFloat("light_intensity", ctx.time));
        if (thick <= 1e-3f || intensity <= 1e-4f) return copyOf(in[0]);

        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const Image blurred = ops::gaussianBlur(src, thick);

        const float rad = degToRad(getFloat("light_angle", ctx.time));
        const float stepLen = std::max(1.0f, thick * 0.5f);
        // Step points away from light so lit edge (facing light) has aPlus > aMinus.
        const Vec2 step{-std::sin(rad) * stepLen, std::cos(rad) * stepLen};
        const Color lc = getColor("light_color", ctx.time);
        const float lr = srgbToLinear(lc.r), lg = srgbToLinear(lc.g), lb = srgbToLinear(lc.b);

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const Color sp = src.pixel(x, static_cast<int>(y));
                    if (sp.a <= 1e-6f) {
                        out->setPixel(x, static_cast<int>(y), sp);
                        continue;
                    }
                    const Vec2 c{x + 0.5f, static_cast<float>(y) + 0.5f};
                    const float aPlus = sampleClampedImg(blurred, c + step).a;
                    const float aMinus = sampleClampedImg(blurred, c - step).a;
                    const float diff = aPlus - aMinus;
                    const float s = clamp01(std::fabs(diff) * intensity * 2.0f);
                    float r = sp.r / sp.a, g = sp.g / sp.a, b = sp.b / sp.a;
                    if (diff > 0.0f) {
                        r = lerp(r, lr, s);
                        g = lerp(g, lg, s);
                        b = lerp(b, lb, s);
                    } else {
                        r *= (1.0f - s);
                        g *= (1.0f - s);
                        b *= (1.0f - s);
                    }
                    out->setPixel(x, static_cast<int>(y), {r * sp.a, g * sp.a, b * sp.a, sp.a});
                }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float thick = px("edge_thickness", ctx);
        const float intensity = clamp01(getFloat("light_intensity", ctx.time));
        if (thick <= 1e-3f || intensity <= 1e-4f) return dev.copy(*in[0]);

        auto blurred = dev.gaussianBlur(*in[0], thick);
        const float rad = degToRad(getFloat("light_angle", ctx.time));
        const float stepLen = std::max(1.0f, thick * 0.5f);
        const float sx = -std::sin(rad) * stepLen, sy = std::cos(rad) * stepLen;
        const Color lc = getColor("light_color", ctx.time);
        return batch1Kernel(dev, *in[0], 2, 0,
                            {sx, sy, srgbToLinear(lc.r), srgbToLinear(lc.g), srgbToLinear(lc.b), intensity},
                            blurred.get());
    }
};

class CameraBlurFx final : public Node {
public:
    CameraBlurFx() : Node("fx.blur.camera_blur", 1) {
        addFloat("percent_blur", "Percent Blur", 30.0f, 0.0f, 100.0f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float r = getFloat("percent_blur", ctx.time) * 0.25f * ctx.quality;
        if (r <= 0.1f) return copyOf(in[0]);
        const int ir = std::clamp(static_cast<int>(std::ceil(r)), 1, 6);
        const float step = r / static_cast<float>(ir);
        const Image& src = *in[0];
        std::vector<Vec2> blades;  // a six-sided opening
        for (int dy = -ir; dy <= ir; ++dy)
            for (int dx = -ir; dx <= ir; ++dx) {
                const Vec2 at{static_cast<float>(dx) * step, static_cast<float>(dy) * step};
                const float ax = std::fabs(at.x), ay = std::fabs(at.y);
                if (std::max(ax, ax * 0.5f + ay * 0.8660254f) <= r + 0.001f) blades.push_back(at);
            }
        auto out = std::make_shared<Image>(Image::uninitialized(src.width(), src.height()));
        averageAtOffsets(src, *out, blades);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float r = getFloat("percent_blur", ctx.time) * 0.25f * ctx.quality;
        if (r <= 0.1f) return dev.copy(*in[0]);
        const int ir = std::clamp(static_cast<int>(std::ceil(r)), 1, 6);
        const float step = r / static_cast<float>(ir);
        return batch1Kernel(dev, *in[0], 3, 0, {r, step, static_cast<float>(ir)});
    }
};

// The middle one of an odd number of pixels, each channel by itself. Of any n/2 + 2 values neither the smallest nor the
// largest can be the middle of all n: they are put aside, the next one comes in, until one is left. No branches, so the
// four channels go together.
void medianOf(float (*v)[4], int n, float mid[4]) {
    const auto order = [&](int a, int b) {  // v[a] <= v[b], channel by channel
#if defined(_M_X64) || defined(__SSE2__)
        const __m128 p = _mm_load_ps(v[a]), q = _mm_load_ps(v[b]);
        _mm_store_ps(v[a], _mm_min_ps(p, q));
        _mm_store_ps(v[b], _mm_max_ps(p, q));
#else
        for (int c = 0; c < 4; ++c) {
            const float p = v[a][c], q = v[b][c];
            v[a][c] = std::min(p, q), v[b][c] = std::max(p, q);
        }
#endif
    };
    int first = 0, last = n / 2 + 1, next = last + 1;  // the values held: [first, last]
    while (last > first) {
        // Smaller ones to the front half, then the smallest to the front and the largest to the back.
        const int held = last - first + 1;
        for (int i = 0; i < held / 2; ++i) order(first + i, last - i);
        const int half = held / 2 + (held & 1);
        for (int i = 1; i < half; ++i) order(first, first + i);
        for (int i = held - half; i < held - 1; ++i) order(first + i, last);
        ++first;
        if (next < n) std::copy_n(v[next++], 4, v[last]);
        else --last;
    }
    std::copy_n(v[first], 4, mid);
}

class MedianFx final : public Node {
public:
    MedianFx() : Node("fx.noise.median", 1) {
        addFloat("radius", "Radius", 4.0f, 0.0f, 50.0f);
        addBool("operate_on_alpha", "Operate On Alpha Channel", false);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float r = px("radius", ctx);
        if (r < 0.5f) return copyOf(in[0]);
        const int k = std::clamp(static_cast<int>(std::lround(r)), 1, 3);
        const float step = r / static_cast<float>(k);
        const bool opAlpha = getFloat("operate_on_alpha", ctx.time) > 0.5f;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        const float* const from = src.data();
        float* const to = out->data();
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            // The columns and rows each pixel looks at are the same steps away for all of them.
            alignas(16) float seen[49][4];
            for (size_t y = y0; y < y1; ++y) {
                const float* rows[7];
                for (int dy = -k; dy <= k; ++dy)
                    rows[dy + k] = from + size_t(std::clamp(static_cast<int>(std::floor(float(y) + float(dy) * step + 0.5f)), 0, h - 1)) * size_t(w) * 4;
                for (int x = 0; x < w; ++x) {
                    int cols[7];
                    for (int dx = -k; dx <= k; ++dx)
                        cols[dx + k] = std::clamp(static_cast<int>(std::floor(float(x) + float(dx) * step + 0.5f)), 0, w - 1) * 4;
                    int n = 0;
                    for (int j = 0; j <= 2 * k; ++j)
                        for (int i = 0; i <= 2 * k; ++i, ++n) {
                            const float* q = rows[j] + cols[i];
                            const float invA = q[3] > 1e-6f ? 1.0f / q[3] : 0.0f;
                            seen[n][0] = q[0] * invA, seen[n][1] = q[1] * invA, seen[n][2] = q[2] * invA, seen[n][3] = q[3];
                        }
                    float mid[4];
                    medianOf(seen, n, mid);
                    const float outA = opAlpha ? mid[3] : from[(y * size_t(w) + size_t(x)) * 4 + 3];
                    float* o = to + (y * size_t(w) + size_t(x)) * 4;
                    o[0] = mid[0] * outA, o[1] = mid[1] * outA, o[2] = mid[2] * outA, o[3] = outA;
                }
            }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float r = px("radius", ctx);
        if (r < 0.5f) return dev.copy(*in[0]);
        const int k = std::clamp(static_cast<int>(std::lround(r)), 1, 3);
        const float step = r / static_cast<float>(k);
        const float opAlpha = getFloat("operate_on_alpha", ctx.time) > 0.5f ? 1.0f : 0.0f;
        return batch1Kernel(dev, *in[0], 4, 0, {step, static_cast<float>(k), opAlpha});
    }
};

class FilmGrainFx final : public Node {
public:
    FilmGrainFx() : Node("fx.noise.film_grain", 1) {
        addFloat("amount", "Amount", 30.0f, 0.0f, 100.0f);
        addFloat("size", "Size", 1.2f, 0.0f, 5.0f);
        addFloat("softness", "Softness", 20.0f, 0.0f, 100.0f);
        addFloat("saturation", "Saturation", 0.0f, 0.0f, 100.0f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float amtNorm = clamp01(getFloat("amount", ctx.time) / 100.0f);
        if (amtNorm <= 1e-4f) return copyOf(in[0]);
        const float amt = amtNorm * 0.35f;
        const float cell = std::max(0.5f, getFloat("size", ctx.time) * ctx.quality * 2.0f);
        const float soft = clamp01(getFloat("softness", ctx.time) / 100.0f);
        const float sat = clamp01(getFloat("saturation", ctx.time) / 100.0f);
        const uint32_t seed = static_cast<uint32_t>(ctx.rate.frameAt(ctx.time)) * 7919u + 1337u;

        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const Color sp = src.pixel(x, static_cast<int>(y));
                    if (sp.a <= 1e-6f) {
                        out->setPixel(x, static_cast<int>(y), sp);
                        continue;
                    }
                    const float u = (static_cast<float>(x) + 0.5f) / cell;
                    const float v = (static_cast<float>(y) + 0.5f) / cell;
                    const float n0 = sampleGrain(u, v, soft, seed);
                    const float nr = lerp(n0, sampleGrain(u, v, soft, seed ^ 0x9e3779b9u), sat);
                    const float ng = lerp(n0, sampleGrain(u, v, soft, seed ^ 0x85ebca6bu), sat);
                    const float nb = lerp(n0, sampleGrain(u, v, soft, seed ^ 0xc2b2ae35u), sat);
                    const float er = clamp01(linearToSrgb(sp.r / sp.a) + nr * amt);
                    const float eg = clamp01(linearToSrgb(sp.g / sp.a) + ng * amt);
                    const float eb = clamp01(linearToSrgb(sp.b / sp.a) + nb * amt);
                    out->setPixel(x, static_cast<int>(y),
                                  {srgbToLinear(er) * sp.a, srgbToLinear(eg) * sp.a, srgbToLinear(eb) * sp.a, sp.a});
                }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float amtNorm = clamp01(getFloat("amount", ctx.time) / 100.0f);
        if (amtNorm <= 1e-4f) return dev.copy(*in[0]);
        const float cell = std::max(0.5f, getFloat("size", ctx.time) * ctx.quality * 2.0f);
        const float soft = clamp01(getFloat("softness", ctx.time) / 100.0f);
        const float sat = clamp01(getFloat("saturation", ctx.time) / 100.0f);
        const uint32_t seed = static_cast<uint32_t>(ctx.rate.frameAt(ctx.time)) * 7919u + 1337u;
        return batch1Kernel(dev, *in[0], 5, seed, {amtNorm, cell, soft, sat});
    }

private:
    static float cellNoise(int gx, int gy, uint32_t chSeed) {
        const uint32_t h = hash32(static_cast<uint32_t>(gy) * 73856093u ^ static_cast<uint32_t>(gx) * 19349663u ^ chSeed);
        return static_cast<float>(h & 0xFFFFu) / 65535.0f * 2.0f - 1.0f;
    }
    static float sampleGrain(float u, float v, float softness, uint32_t chSeed) {
        const int gx = static_cast<int>(std::floor(u));
        const int gy = static_cast<int>(std::floor(v));
        const float sharp = cellNoise(gx, gy, chSeed);
        if (softness <= 1e-4f) return sharp;
        const float fx = u - static_cast<float>(gx);
        const float fy = v - static_cast<float>(gy);
        const float n00 = cellNoise(gx, gy, chSeed);
        const float n10 = cellNoise(gx + 1, gy, chSeed);
        const float n01 = cellNoise(gx, gy + 1, chSeed);
        const float n11 = cellNoise(gx + 1, gy + 1, chSeed);
        const float soft = lerp(lerp(n00, n10, fx), lerp(n01, n11, fx), fy);
        return lerp(sharp, soft, softness);
    }
};

// ================================================================ missing FX batch 1 (CPU + GPU)
gpu::TexturePtr fxMissing1Kernel(gpu::Device& dev, gpu::Texture& src, int mode, int extra,
                                 std::initializer_list<float> params, gpu::Texture* extraTex = nullptr) {
    struct {
        int w, h, mode, extra;
        float p[24];
    } pc{src.width(), src.height(), mode, extra, {}};
    std::copy(params.begin(), params.end(), pc.p);
    auto out = dev.create(src.width(), src.height());
    std::vector<gpu::Texture*> tex{out.get(), &src};
    if (extraTex) tex.push_back(extraTex);
    dev.dispatch({"fx_missing1", tex, &pc, sizeof(pc), {}, (src.width() + 15) / 16, (src.height() + 15) / 16});
    return out;
}

float wrapPositive(float x, float period) {
    float r = x - period * std::floor(x / period);
    if (r < 0.0f) r += period;
    if (r >= period) r = 0.0f;
    return r;
}

class LinearWipeFx final : public Node {
public:
    LinearWipeFx() : Node("fx.transition.linear_wipe", 1) {
        addFloat("completion", "Transition Completion", 0.0f, 0.0f, 100.0f);
        addFloat("angle", "Wipe Angle", 90.0f, -360.0f, 360.0f);
        addFloat("feather", "Feather", 0.0f, 0.0f, 500.0f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float comp = clamp01(getFloat("completion", ctx.time) / 100.0f);
        if (comp <= 0.0f) return copyOf(in[0]);
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        if (comp >= 1.0f) return std::make_shared<Image>(w, h);

        const float rad = degToRad(getFloat("angle", ctx.time));
        const float dx = std::sin(rad), dy = -std::cos(rad);
        const float feather = std::max(0.0f, px("feather", ctx));
        const float halfSpan = 0.5f * (std::fabs(dx) * static_cast<float>(w) + std::fabs(dy) * static_cast<float>(h));
        const float edge = lerp(-halfSpan - feather * 0.5f, halfSpan + feather * 0.5f, comp);

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        const float hw = static_cast<float>(w) * 0.5f;
        const float hh = static_cast<float>(h) * 0.5f;
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y) {
                const float ry = static_cast<float>(y) + 0.5f - hh;
                for (int x = 0; x < w; ++x) {
                    const float rx = static_cast<float>(x) + 0.5f - hw;
                    const float proj = rx * dx + ry * dy;
                    const float sd = proj - edge;
                    const float keep = feather <= 1e-4f ? (sd >= 0.0f ? 1.0f : 0.0f) : clamp01(sd / feather + 0.5f);
                    out->setPixel(x, static_cast<int>(y), src.pixel(x, static_cast<int>(y)) * keep);
                }
            }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float comp = clamp01(getFloat("completion", ctx.time) / 100.0f);
        if (comp <= 0.0f) return dev.copy(*in[0]);
        const int w = in[0]->width(), h = in[0]->height();
        if (comp >= 1.0f) {
            auto out = dev.create(w, h);
            dev.fill(*out, {0, 0, 0, 0});
            return out;
        }
        const float rad = degToRad(getFloat("angle", ctx.time));
        const float dx = std::sin(rad), dy = -std::cos(rad);
        const float feather = std::max(0.0f, px("feather", ctx));
        const float halfSpan = 0.5f * (std::fabs(dx) * static_cast<float>(w) + std::fabs(dy) * static_cast<float>(h));
        const float edge = lerp(-halfSpan - feather * 0.5f, halfSpan + feather * 0.5f, comp);
        return fxMissing1Kernel(dev, *in[0], 0, 0, {dx, dy, edge, feather});
    }
};

class RadialWipeFx final : public Node {
public:
    RadialWipeFx() : Node("fx.transition.radial_wipe", 1) {
        addFloat("completion", "Transition Completion", 0.0f, 0.0f, 100.0f);
        addFloat("start_angle", "Start Angle", 0.0f, -360.0f, 360.0f);
        addVec2("center", "Wipe Center", {960.0f, 540.0f});
        addChoice("wipe", "Wipe", {"Clockwise", "Counterclockwise", "Both"}, 0);
        addFloat("feather", "Feather", 0.0f, 0.0f, 500.0f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const float comp = clamp01(getFloat("completion", ctx.time) / 100.0f);
        if (comp <= 0.0f) return copyOf(in[0]);
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        if (comp >= 1.0f) return std::make_shared<Image>(w, h);

        const Vec2 c = pxv("center", ctx);
        const float startRad = degToRad(getFloat("start_angle", ctx.time));
        const int mode = std::clamp(static_cast<int>(std::lround(getFloat("wipe", ctx.time))), 0, 2);
        const float feather = std::max(0.0f, px("feather", ctx));
        const float twoPi = 2.0f * kPi;
        const float sweep = (mode == 2) ? (comp * kPi) : (comp * twoPi);

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) + 0.5f - c.y;
                for (int x = 0; x < w; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - c.x;
                    const float r = std::sqrt(dx * dx + dy * dy);
                    const float ang = r > 1e-6f ? std::atan2(dx, -dy) : 0.0f;
                    float rel = 0.0f;
                    if (mode == 0) {
                        rel = wrapPositive(ang - startRad, twoPi);
                    } else if (mode == 1) {
                        rel = wrapPositive(startRad - ang, twoPi);
                    } else {
                        const float diff = wrapPositive(ang - startRad + kPi, twoPi);
                        rel = std::fabs(diff - kPi);
                    }
                    float keep = 1.0f;
                    if (feather <= 1e-4f) {
                        keep = (rel >= sweep) ? 1.0f : 0.0f;
                    } else {
                        const float arcDist = (rel - sweep) * r;
                        keep = clamp01(arcDist / feather + 0.5f);
                    }
                    out->setPixel(x, static_cast<int>(y), src.pixel(x, static_cast<int>(y)) * keep);
                }
            }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const float comp = clamp01(getFloat("completion", ctx.time) / 100.0f);
        if (comp <= 0.0f) return dev.copy(*in[0]);
        const int w = in[0]->width(), h = in[0]->height();
        if (comp >= 1.0f) {
            auto out = dev.create(w, h);
            dev.fill(*out, {0, 0, 0, 0});
            return out;
        }
        const Vec2 c = pxv("center", ctx);
        const float startRad = degToRad(getFloat("start_angle", ctx.time));
        const int mode = std::clamp(static_cast<int>(std::lround(getFloat("wipe", ctx.time))), 0, 2);
        const float feather = std::max(0.0f, px("feather", ctx));
        const float sweep = (mode == 2) ? (comp * kPi) : (comp * 2.0f * kPi);
        return fxMissing1Kernel(dev, *in[0], 1, mode, {c.x, c.y, startRad, sweep, feather});
    }
};

class Basic3DFx final : public Node {
public:
    Basic3DFx() : Node("fx.perspective.basic_3d", 1) {
        addFloat("swivel", "Swivel", 0.0f, -360.0f, 360.0f);
        addFloat("tilt", "Tilt", 0.0f, -360.0f, 360.0f);
        addFloat("distance", "Distance to Image", 0.0f, -100.0f, 100.0f);
        addBool("specular", "Show Specular Highlight", false);
        addBool("wireframe", "Draw Preview Wireframe", false);
    }

    struct Basis {
        float ux, uy, uz;
        float vx, vy, vz;
        float nx, ny, nz;
        float focal;
        float zCenter;
        bool specular;
        bool wireframe;
    };

    Basis computeBasis(Time t, int w, int h) const {
        const float sw = degToRad(getFloat("swivel", t));
        const float ti = degToRad(getFloat("tilt", t));
        const float cs = std::cos(sw), ss = std::sin(sw);
        const float ct = std::cos(ti), st = std::sin(ti);
        // R = Rx(tilt) * Ry(swivel)
        // U = R * (1, 0, 0)
        // V = R * (0, 1, 0)
        // N = R * (0, 0, -1)
        Basis b{};
        b.ux = cs;
        b.uy = st * ss;
        b.uz = -ct * ss;
        b.vx = 0.0f;
        b.vy = ct;
        b.vz = st;
        b.nx = -ss;
        b.ny = st * cs;
        b.nz = -ct * cs;
        b.focal = static_cast<float>(std::max(w, h));
        const float dist = getFloat("distance", t);
        b.zCenter = std::max(b.focal * 0.05f, b.focal * (1.0f + dist / 100.0f));
        b.specular = getFloat("specular", t) > 0.5f;
        b.wireframe = getFloat("wireframe", t) > 0.5f;
        return b;
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const Basis b = computeBasis(ctx.time, w, h);
        const float W = static_cast<float>(w), H = static_cast<float>(h);
        const float p0dotN = b.zCenter * b.nz;
        // Pre-normalized light vector matching shader
        const float lLen = std::sqrt(0.35f * 0.35f + 0.45f * 0.45f + 0.82f * 0.82f);
        const float lx = -0.35f / lLen, ly = -0.45f / lLen, lz = -0.82f / lLen;
        const float invDiag = 1.0f / std::sqrt(W * W + H * H);
        const float lw = std::max(1.0f, 0.008f * std::max(W, H));

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) + 0.5f - H * 0.5f;
                for (int x = 0; x < w; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - W * 0.5f;
                    const float dz = b.focal;
                    const float denom = dx * b.nx + dy * b.ny + dz * b.nz;
                    if (std::fabs(denom) < 1e-6f) {
                        out->setPixel(x, static_cast<int>(y), {0, 0, 0, 0});
                        continue;
                    }
                    const float tHit = p0dotN / denom;
                    if (tHit <= 0.0f) {
                        out->setPixel(x, static_cast<int>(y), {0, 0, 0, 0});
                        continue;
                    }
                    const float hx = dx * tHit, hy = dy * tHit, hz = dz * tHit;
                    const float rx = hx, ry = hy, rz = hz - b.zCenter;
                    const float u = rx * b.ux + ry * b.uy + rz * b.uz + W * 0.5f;
                    const float v = rx * b.vx + ry * b.vy + rz * b.vz + H * 0.5f;
                    if (u < 0.0f || u > W || v < 0.0f || v > H) {
                        out->setPixel(x, static_cast<int>(y), {0, 0, 0, 0});
                        continue;
                    }
                    if (b.wireframe) {
                        const float edgeDist = std::min(std::min(u, W - u), std::min(v, H - v));
                        const float diag1 = std::fabs(u * H - v * W) * invDiag;
                        const float diag2 = std::fabs(u * H - (H - v) * W) * invDiag;
                        const float dLine = std::min(edgeDist, std::min(diag1, diag2));
                        const float a = clamp01(1.0f - std::max(0.0f, dLine - lw * 0.5f));
                        out->setPixel(x, static_cast<int>(y), {a, a, a, a});
                        continue;
                    }
                    Color c = src.sample(u, v);
                    if (b.specular && c.a > 1e-6f) {
                        const float vLen = std::sqrt(hx * hx + hy * hy + hz * hz);
                        const float vx = -hx / vLen, vy = -hy / vLen, vz = -hz / vLen;
                        const float sign = (b.nx * vx + b.ny * vy + b.nz * vz) >= 0.0f ? 1.0f : -1.0f;
                        const float nfx = b.nx * sign, nfy = b.ny * sign, nfz = b.nz * sign;
                        const float hvx = lx + vx, hvy = ly + vy, hvz = lz + vz;
                        const float hLen = std::sqrt(hvx * hvx + hvy * hvy + hvz * hvz);
                        const float ndh = hLen > 1e-6f ? std::max(0.0f, (nfx * hvx + nfy * hvy + nfz * hvz) / hLen) : 0.0f;
                        const float spec = std::pow(ndh, 32.0f) * 0.55f;
                        c.r += spec * c.a;
                        c.g += spec * c.a;
                        c.b += spec * c.a;
                    }
                    out->setPixel(x, static_cast<int>(y), c);
                }
            }
        });
        return out;
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        const Basis b = computeBasis(ctx.time, in[0]->width(), in[0]->height());
        return fxMissing1Kernel(dev, *in[0], 2, 0,
                                {b.ux, b.uy, b.uz, b.vx, b.vy, b.vz, b.nx, b.ny, b.nz, b.focal, b.zCenter,
                                 b.specular ? 1.0f : 0.0f, b.wireframe ? 1.0f : 0.0f});
    }
};

class TrackMatteKeyFx final : public Node {
public:
    TrackMatteKeyFx() : Node("fx.keying.track_matte_key", 1) {
        addChoice("matte", "Matte",
                  {"None", "Video 1", "Video 2", "Video 3", "Video 4", "Video 5", "Video 6", "Video 7", "Video 8"}, 0);
        addChoice("composite_using", "Composite Using", {"Matte Alpha", "Matte Luma"}, 0);
        addBool("reverse", "Reverse", false);
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        const auto it = ctx.externals.find("track_matte");
        if (it == ctx.externals.end() || !it->second) return copyOf(in[0]);

        const Image& src = *in[0];
        const Image& matte = *it->second;
        const int w = src.width(), h = src.height();
        const int mw = matte.width(), mh = matte.height();
        const bool useLuma = static_cast<int>(std::lround(getFloat("composite_using", ctx.time))) == 1;
        const bool reverse = getFloat("reverse", ctx.time) > 0.5f;
        const bool same = (mw == w && mh == h);

        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
            for (size_t y = y0; y < y1; ++y)
                for (int x = 0; x < w; ++x) {
                    const Color sp = src.pixel(x, static_cast<int>(y));
                    const Color mp = same
                                         ? matte.pixel(x, static_cast<int>(y))
                                         : matte.sample((static_cast<float>(x) + 0.5f) * static_cast<float>(mw) / static_cast<float>(w),
                                                        (static_cast<float>(y) + 0.5f) * static_cast<float>(mh) / static_cast<float>(h));
                    float m = 0.0f;
                    if (useLuma) {
                        if (mp.a > 1e-6f) {
                            const float r = linearToSrgb(mp.r / mp.a);
                            const float g = linearToSrgb(mp.g / mp.a);
                            const float b = linearToSrgb(mp.b / mp.a);
                            m = clamp01((0.2126f * r + 0.7152f * g + 0.0722f * b) * mp.a);
                        }
                    } else {
                        m = clamp01(mp.a);
                    }
                    if (reverse) m = 1.0f - m;
                    out->setPixel(x, static_cast<int>(y), sp * m);
                }
        });
        return out;
    }

    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        gpu::Texture* matteTex = nullptr;
        gpu::TexturePtr uploaded;
        if (in.size() >= 2 && in[1]) {
            matteTex = in[1];
        } else {
            const auto it = ctx.externals.find("track_matte");
            if (it != ctx.externals.end() && it->second) {
                uploaded = dev.upload(*it->second);
                matteTex = uploaded.get();
            }
        }
        if (!matteTex) return dev.copy(*in[0]);
        const float useLuma = static_cast<int>(std::lround(getFloat("composite_using", ctx.time))) == 1 ? 1.0f : 0.0f;
        const float reverse = getFloat("reverse", ctx.time) > 0.5f ? 1.0f : 0.0f;
        return fxMissing1Kernel(dev, *in[0], 3, 0,
                                {static_cast<float>(matteTex->width()), static_cast<float>(matteTex->height()), useLuma, reverse},
                                matteTex);
    }
};

class PosterizeTimeFx final : public Node {
public:
    PosterizeTimeFx() : Node("fx.time.posterize_time", 1) {
        addFloat("frame_rate", "Frame Rate", 12.0f, 0.1f, 120.0f);
    }
    // Time quantization happens in Renderer before clipSource is sampled; when evaluated as a standalone node
    // on an already-sampled frame, it passes the frame through unchanged.
    ImagePtr process(const RenderContext&, std::span<const ConstImagePtr> in) override { return copyOf(in[0]); }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext&, std::span<gpu::Texture* const> in) override {
        return in[0] ? dev.copy(*in[0]) : nullptr;
    }
};

template <typename T> NodeRegistry::Factory make() { return [] { return std::make_shared<T>(); }; }

} // namespace

void registerVideoEffects(NodeRegistry& r) {
    // Color Correction / Adjust / Image Control / Channel
    r.add("fx.color.lumetri_basic", "Draft Color Basic Correction", "Color Correction", make<LumetriFx>(), "Lumetri Color");
    r.add("fx.color.rgb_curves", "RGB Curves", "Color Correction", make<CurvesFx>(), "RGB Curves");
    r.add("fx.color.mode", "Color Mode", "Color Correction", make<ColorModeFx>());
    r.add("fx.color.lumetri_curves", "Draft Color Curves", "Color Correction", make<GradeCurvesFx>(), "Lumetri Color (Curves)");
    r.add("fx.color.hsl_secondary", "HSL Secondary", "Color Correction", make<HslSecondaryFx>(), "Lumetri Color (HSL Secondary)");
    r.add("fx.color.lumetri_creative", "Draft Color Creative", "Color Correction", make<CreativeFx>(), "Lumetri Color (Creative)");
    r.add("fx.color.lumetri_vignette", "Draft Color Vignette", "Color Correction", make<LensVignetteFx>(), "Lumetri Color (Vignette)");
    r.add("fx.color.lut", "Apply LUT (.cube)", "Color Correction", make<LutFx>(), "Lumetri Color (Input LUT)");
    r.add("fx.color.brightness_contrast", "Brightness & Contrast", "Color Correction", make<BrightContrastFx>(), "Brightness & Contrast");
    r.add("fx.color.color_balance", "Color Balance", "Color Correction", make<ColorBalanceFx>(), "Color Balance");
    r.add("fx.color.hue_saturation", "Hue / Saturation", "Color Correction", make<HueSatFx>(), "Color Balance (HLS)");
    r.add("fx.color.tint", "Tint", "Color Correction", make<TintFx>(), "Tint");
    r.add("fx.color.vibrance", "Vibrance", "Color Correction", make<VibranceFx>());
    r.add("fx.adjust.levels", "Levels", "Adjust", make<LevelsFx>(), "Levels");
    r.add("fx.image.black_white", "Black & White", "Image Control", make<BlackWhiteFx>(), "Black & White");
    r.add("fx.channel.invert", "Invert", "Channel", make<InvertFx>(), "Invert");
    r.add("fx.channel.shift_channels", "Shift Channels", "Channel", make<ShiftChannelsFx>(), "Shift Channels");
    r.add("fx.matte.simple_choker", "Simple Choker", "Matte", make<SimpleChokerFx>(), "Simple Choker");
    r.add("fx.channel.channel_mixer", "Channel Mixer", "Adjust", make<ChannelMixerFx>(), "Channel Mixer");
    // Blur & Sharpen
    r.add("fx.blur.directional", "Directional Blur", "Blur & Sharpen", make<DirectionalBlurFx>(), "Directional Blur");
    r.add("fx.blur.radial_zoom", "Zoom Blur", "Blur & Sharpen", make<ZoomBlurFx>());
    r.add("fx.blur.sharpen", "Sharpen", "Blur & Sharpen", make<SharpenFx>(), "Sharpen");
    r.add("fx.blur.unsharp_mask", "Unsharp Mask", "Blur & Sharpen", make<UnsharpMaskFx>(), "Unsharp Mask");
    // Distort / Perspective / Transform
    r.add("fx.distort.mirror", "Mirror", "Distort", make<MirrorFx>(), "Mirror");
    r.add("fx.distort.offset", "Offset", "Distort", make<OffsetFx>(), "Offset");
    r.add("fx.distort.lens_distortion", "Lens Distortion", "Distort", make<LensDistortionFx>(), "Lens Distortion");
    r.add("fx.distort.twirl", "Twirl", "Distort", make<TwirlFx>(), "Twirl");
    r.add("fx.distort.wave_warp", "Wave Warp", "Distort", make<WaveWarpFx>(), "Wave Warp");
    r.add("fx.distort.spherize", "Spherize", "Distort", make<SpherizeFx>(), "Spherize");
    r.add("fx.perspective.corner_pin", "Corner Pin", "Perspective", make<CornerPinFx>(), "Corner Pin");
    r.add("fx.transform.crop", "Crop", "Transform", make<CropFx>(), "Crop");
    r.add("fx.transform.flip", "Flip", "Transform", make<FlipFx>(), "Horizontal Flip");
    // Keying
    r.add("fx.keying.chroma_key", "Chroma Key", "Keying", make<ChromaKeyFx>(), "Ultra Key");
    r.add("fx.keying.luma_key", "Luma Key", "Keying", make<LumaKeyFx>(), "Luma Key");
    // Noise & Grain / Stylize
    r.add("fx.noise.noise", "Noise", "Noise & Grain", make<NoiseFx>(), "Noise");
    r.add("fx.noise.fractal_noise", "Fractal Noise", "Noise & Grain", make<FractalNoiseFx>(), "Fractal Noise");
    r.add("fx.stylize.posterize", "Posterize", "Stylize", make<PosterizeFx>(), "Posterize");
    r.add("fx.stylize.threshold", "Threshold", "Stylize", make<ThresholdFx>(), "Threshold");
    r.add("fx.stylize.solarize", "Solarize", "Stylize", make<SolarizeFx>(), "Solarize");
    r.add("fx.stylize.mosaic", "Mosaic", "Stylize", make<MosaicFx>(), "Mosaic");
    r.add("fx.stylize.emboss", "Emboss", "Stylize", make<EmbossFx>(), "Emboss");
    r.add("fx.stylize.find_edges", "Find Edges", "Stylize", make<FindEdgesFx>(), "Find Edges");
    r.add("fx.stylize.replicate", "Replicate", "Stylize", make<ReplicateFx>(), "Replicate");
    r.add("fx.stylize.strobe_light", "Strobe Light", "Stylize", make<StrobeFx>(), "Strobe Light");
    // Generate
    r.add("fx.generate.four_color_gradient", "4-Color Gradient", "Generate", make<FourColorGradientFx>(), "4-Color Gradient");
    r.add("fx.generate.grid", "Grid", "Generate", make<GridFx>(), "Grid");
    r.add("fx.generate.ramp", "Ramp", "Generate", make<RampFx>(), "Ramp");
    r.add("fx.generate.lens_flare", "Lens Flare", "Generate", make<LensFlareFx>(), "Lens Flare");
    // Batch 1 missing FilmDraft Pro effects
    r.add("fx.image.gamma_correction", "Gamma Correction", "Image Control", make<GammaCorrectionFx>(), "Gamma Correction");
    r.add("fx.adjust.extract", "Extract", "Adjust", make<ExtractFx>(), "Extract");
    r.add("fx.adjust.proc_amp", "ProcAmp", "Adjust", make<ProcAmpFx>(), "ProcAmp");
    r.add("fx.color.color_pass", "Colour Pass", "Color Correction", make<ColorPassFx>(), "Colour Pass");
    r.add("fx.color.change_to_color", "Change to Colour", "Color Correction", make<ChangeToColorFx>(), "Change to Colour");
    r.add("fx.perspective.drop_shadow", "Drop Shadow", "Perspective", make<DropShadowFx>(), "Drop Shadow");
    r.add("fx.perspective.bevel_alpha", "Bevel Alpha", "Perspective", make<BevelAlphaFx>(), "Bevel Alpha");
    r.add("fx.blur.camera_blur", "Camera Blur", "Blur & Sharpen", make<CameraBlurFx>(), "Camera Blur");
    r.add("fx.noise.median", "Median", "Noise & Grain", make<MedianFx>(), "Median");
    r.add("fx.noise.film_grain", "Film Grain", "Noise & Grain", make<FilmGrainFx>(), "Film Grain");
    // Missing FX batch 1
    r.add("fx.transition.linear_wipe", "Linear Wipe", "Transition", make<LinearWipeFx>(), "Linear Wipe");
    r.add("fx.transition.radial_wipe", "Radial Wipe", "Transition", make<RadialWipeFx>(), "Radial Wipe");
    r.add("fx.perspective.basic_3d", "Basic 3D", "Perspective", make<Basic3DFx>(), "Basic 3D");
    r.add("fx.keying.track_matte_key", "Track Matte Key", "Keying", make<TrackMatteKeyFx>(), "Track Matte Key");
    r.add("fx.time.posterize_time", "Posterize Time", "Time", make<PosterizeTimeFx>(), "Posterize Time");
}

} // namespace qd

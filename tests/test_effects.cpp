// Effects library tests: every registered node runs, produces finite pixels, and every
// GPU-capable node matches its CPU reference.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/render/Renderer.h"
#include "qd/project/Package.h"
#include <chrono>
#include <filesystem>
#include <thread>
#include "test_must.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ETEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ECHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
Image sample(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.8f, 0.2f, 0.1f, 1), Color(0.05f, 0.5f, 0.9f, 1));
    ops::drawCircle(img, Vec2(w * 0.5f, h * 0.5f), h * 0.3f, Color(0.1f, 0.9f, 0.2f, 0.8f));
    return img;
}
bool finite(const Image& img) {
    for (size_t i = 0; i < img.pixelCount() * 4; ++i)
        if (!std::isfinite(img.data()[i])) return false;
    return true;
}
} // namespace

ETEST(every_effect_runs_and_gpu_matches_cpu) {
    auto dev = gpu::defaultDevice();
    const Image src = sample(64, 40);
    RenderContext ctx;
    ctx.width = 64;
    ctx.height = 40;
    ctx.time = Rational(1, 2);
    int total = 0, gpuCount = 0;
    for (const auto& e : NodeRegistry::instance().entries()) {
        NodePtr n = e.factory();
        if (n->inputCount() == 0) continue;
        ++total;
        // Move a few params off their defaults so the effect actually does something.
        for (const auto& [key, p] : n->params())
            if (p.type == Param::Type::Float && p.maxValue > p.minValue && key != "progress")
                n->setFloat(key, p.f.staticValue() + (p.maxValue - p.minValue) * 0.1f);
        std::vector<ConstImagePtr> in(static_cast<size_t>(n->inputCount()), std::make_shared<Image>(src));
        if (n->inputCount() == 2) in[1] = std::make_shared<Image>(ops::solid(64, 40, Color(0.9f, 0.9f, 0.1f, 1)));
        ImagePtr out = n->process(ctx, in);
        ECHECK(out != nullptr);
        if (!out) { std::printf("  %s returned null\n", e.type.c_str()); continue; }
        ECHECK(out->width() == 64 && out->height() == 40);
        if (!finite(*out)) std::printf("  %s produced NaN/Inf\n", e.type.c_str());
        ECHECK(finite(*out));

        if (dev && n->supportsGpu()) {
            ++gpuCount;
            std::vector<gpu::TexturePtr> texs;
            std::vector<gpu::Texture*> raw;
            for (auto& i : in) { texs.push_back(dev->upload(*i)); raw.push_back(texs.back().get()); }
            auto g = n->processGpu(*dev, ctx, raw);
            ECHECK(g != nullptr);
            if (!g) continue;
            float diff = ops::meanAbsDiff(*out, dev->download(*g));
            if (diff > 2e-3f) std::printf("  %s GPU/CPU diff %g\n", e.type.c_str(), diff);
            ECHECK(diff <= 2e-3f);
        }
    }
    std::printf("  %d effects/transitions tested, %d with GPU kernels\n", total, gpuCount);
}

ETEST(sequence_renders_identically_on_cpu_and_gpu) {
    auto dev = gpu::defaultDevice();
    if (!dev) { std::printf("  (no GPU - skipped)\n"); return; }
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 160, 90, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    auto v2 = ed.addTrack(*seq, TrackType::Video).value();
    auto mk = [](Color c) {
        NodeGraph g;
        auto s = NodeRegistry::instance().create("source.gradient");
        s->setColor("from", c);
        g.setOutput(g.add(s));
        return std::make_shared<NodeGraph>(g);
    };
    auto a = ed.addGeneratorClip(*seq, v1->id, mk(Color(1, 0, 0, 1)), Rational(0), Rational(2)).value();
    auto b = ed.addGeneratorClip(*seq, v1->id, mk(Color(0, 0, 1, 1)), Rational(2), Rational(2)).value();
    auto top = ed.addGeneratorClip(*seq, v2->id, mk(Color(0, 1, 0, 1)), Rational(0), Rational(4)).value();
    MUST(ed.addEffect(*seq, a->id, "fx.color.lumetri_basic"));
    MUST(ed.addEffect(*seq, a->id, "fx.stylize.mosaic"));           // CPU-only effect inside a GPU chain
    MUST(ed.addEffect(*seq, a->id, "filter.blur"));
    MUST(ed.modifyClip(*seq, b->id, "t", [](Clip& c) { c.transitionIn = Transition{"transition.dissolve", Rational(1)}; }));
    MUST(ed.modifyClip(*seq, top->id, "m", [](Clip& c) {
        c.motion.blend = BlendMode::Screen;
        c.motion.opacity.set(0.6f);
        c.motion.scale.set({0.5f, 0.5f});
        c.motion.rotation.set(12);
    }));
    Renderer r(*project);
    for (Time t : {Rational(1, 2), Rational(5, 2)}) {
        auto cpu = r.renderFrame(*seq, t, {1.0f, RenderBackend::Cpu});
        auto gpu = r.renderFrame(*seq, t, {1.0f, RenderBackend::Gpu});
        ECHECK(cpu.ok() && gpu.ok());
        if (cpu && gpu) {
            float d = ops::meanAbsDiff(*cpu.value(), *gpu.value());
            if (d > 1e-3f) std::printf("  t=%.2f diff %g\n", t.toDouble(), d);
            ECHECK(d <= 1e-3f);
        }
    }
    ECHECK(r.lastBackend().rfind("GPU", 0) == 0);
}

ETEST(draft_link_is_live_across_documents) {
    namespace fs = std::filesystem;
    const std::string motionPath = (fs::temp_directory_path() / "qd_link_test.qdmotion").string();
    // "Motion Draft Pro" document: one composition with a solid.
    auto motion = std::make_shared<Project>();
    Editor me(motion);
    auto comp = motion->addSequence("Title Comp", 64, 36, FrameRate{Rational(25)});
    auto mv = me.addTrack(*comp, TrackType::Video).value();
    NodeGraph g;
    auto solid = NodeRegistry::instance().create("source.solid");
    solid->setColor("color", Color(1, 0, 0, 1));
    g.setOutput(g.add(solid));
    auto mclip = me.addGeneratorClip(*comp, mv->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(3)).value();
    ECHECK(savePackage(*motion, motionPath, {DocumentKind::Motion}).ok());

    // "FilmDraft Pro" project links to it.
    auto edit = std::make_shared<Project>();
    Editor ee(edit);
    auto seq = edit->addSequence("Edit", 64, 36, FrameRate{Rational(25)});
    auto v1 = ee.addTrack(*seq, TrackType::Video).value();
    auto link = ee.addLinkedClip(*seq, v1->id, motionPath, comp->id, Rational(1));
    ECHECK(link.ok());
    ECHECK(link && link.value()->duration == Rational(3));
    Renderer r(*edit);
    auto f1 = r.renderFrame(*seq, Rational(2), {1.0f, RenderBackend::Cpu});
    ECHECK(f1.ok() && f1.value()->pixel(10, 10).r > 0.99f);

    // The motion designer changes the colour and saves -> the edit updates without re-linking.
    MUST(me.modifyClip(*comp, mclip->id, "recolor", [](Clip& c) {
        c.generator->nodes().begin()->second->setColor("color", Color(0, 0, 1, 1));
    }));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ECHECK(savePackage(*motion, motionPath, {DocumentKind::Motion}).ok());
    auto f2 = r.renderFrame(*seq, Rational(2), {1.0f, RenderBackend::Cpu});
    ECHECK(f2.ok() && f2.value()->pixel(10, 10).b > 0.99f && f2.value()->pixel(10, 10).r < 0.01f);

    // Linked clips survive save/load of the editing project.
    auto j = Clip::fromJson(link.value()->toJson());
    ECHECK(j.ok() && j.value()->kind == Clip::Kind::Linked && j.value()->linkedPath == motionPath);
    fs::remove(motionPath);
}

ETEST(live_link_sees_every_save_and_never_serves_an_old_frame) {
    namespace fs = std::filesystem;
    const std::string motionPath = (fs::temp_directory_path() / "qd_livelink_test.qdmotion").string();
    auto motion = std::make_shared<Project>();
    Editor me(motion);
    auto comp = motion->addSequence("Comp", 32, 18, FrameRate{Rational(25)});
    auto mv = me.addTrack(*comp, TrackType::Video).value();
    NodeGraph g;
    auto solid = NodeRegistry::instance().create("source.solid");
    solid->setColor("color", Color(1, 0, 0, 1));
    g.setOutput(g.add(solid));
    auto mclip = me.addGeneratorClip(*comp, mv->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(4)).value();
    const uint64_t before = LinkedDocuments::savedRevision(motionPath);
    ECHECK(savePackage(*motion, motionPath, {DocumentKind::Motion}).ok());
    ECHECK(LinkedDocuments::savedRevision(motionPath) == before + 1);
    const auto firstTime = fs::last_write_time(motionPath);

    auto edit = std::make_shared<Project>();
    Editor ee(edit);
    auto seq = edit->addSequence("Edit", 32, 18, FrameRate{Rational(25)});
    auto v1 = ee.addTrack(*seq, TrackType::Video).value();
    auto link = ee.addLinkedClip(*seq, v1->id, motionPath, comp->id, Rational(0));
    ECHECK(link.ok());
    if (!link) return;
    // Slow motion with frame blending: frames go through the interpolation cache.
    MUST(ee.modifyClip(*seq, link.value()->id, "blend", [](Clip& c) {
        c.speed = Rational(1, 2);
        c.frameInterpolation = FrameInterpolation::Blending;
    }));
    Renderer r(*edit);
    const Time at = Rational(1, 50) * 3;  // between two source frames
    auto f1 = r.renderFrame(*seq, at, {1.0f, RenderBackend::Cpu});
    ECHECK(f1.ok() && f1.value()->pixel(5, 5).r > 0.99f);

    // Recolour and save at once, then put the old modification time back: only the revision shows the change,
    // as when two saves land inside the file system's timestamp resolution.
    MUST(me.modifyClip(*comp, mclip->id, "recolor", [](Clip& c) {
        c.generator->nodes().begin()->second->setColor("color", Color(0, 1, 0, 1));
    }));
    ECHECK(savePackage(*motion, motionPath, {DocumentKind::Motion}).ok());
    fs::last_write_time(motionPath, firstTime);
    auto f2 = r.renderFrame(*seq, at, {1.0f, RenderBackend::Cpu});
    ECHECK(f2.ok() && f2.value()->pixel(5, 5).g > 0.99f && f2.value()->pixel(5, 5).r < 0.01f);
    fs::remove(motionPath);
}

namespace {
// An effect that draws a red border past the picture's edges, as an expanding effect (a glow's spill, an
// After Effects effect with PF_OutFlag_I_EXPAND_BUFFER) does: the result is larger than its input.
class GrowBorderNode : public Node {
public:
    explicit GrowBorderNode(int border) : Node("test.grow_border", 1), m_border(border) {}
    int lastAllowance = -1;
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        lastAllowance = ctx.maxGrow;
        const int b = std::min(m_border, ctx.maxGrow);
        const Image& src = *in[0];
        auto out = std::make_shared<Image>(src.width() + 2 * b, src.height() + 2 * b, Color(1, 0, 0, 1));
        for (int y = 0; y < src.height(); ++y)
            for (int x = 0; x < src.width(); ++x) out->setPixel(x + b, y + b, src.pixel(x, y));
        return out;
    }
private:
    int m_border;
};
} // namespace

ETEST(clip_effect_that_grows_keeps_the_clip_in_place) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 160, 90, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    NodeGraph g;
    auto s = NodeRegistry::instance().create("source.gradient");
    g.setOutput(g.add(s));
    auto clip = ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(2)).value();
    MUST(ed.modifyClip(*seq, clip->id, "m", [](Clip& c) { c.motion.scale.set({0.5f, 0.5f}); }));
    for (RenderBackend backend : {RenderBackend::Cpu, RenderBackend::Gpu}) {
        if (backend == RenderBackend::Gpu && !gpu::defaultDevice()) continue;
        Renderer plainR(*project);
        auto plain = plainR.renderFrame(*seq, Rational(1, 2), {1.0f, backend});
        auto grow = std::make_shared<GrowBorderNode>(20);
        MUST(ed.modifyClip(*seq, clip->id, "fx", [&](Clip& c) { c.effects = {grow}; }));
        Renderer r(*project);
        auto grown = r.renderFrame(*seq, Rational(1, 2), {1.0f, backend});
        MUST(ed.modifyClip(*seq, clip->id, "fx", [](Clip& c) { c.effects.clear(); }));
        ECHECK(plain.ok() && grown.ok());
        if (!plain || !grown) continue;
        // The clip (80 x 45 at half scale) stays where it was; the border shows around it, 10 pixels wide.
        ECHECK(grow->lastAllowance == 160);
        const Color inside = grown.value()->pixel(42, 45), before = plain.value()->pixel(42, 45);
        ECHECK(std::fabs(inside.r - before.r) < 2e-3f && std::fabs(inside.g - before.g) < 2e-3f);
        const Color border = grown.value()->pixel(35, 45);
        ECHECK(border.r > 0.99f && border.g < 0.01f && border.b < 0.01f && border.a > 0.99f);
        const Color outside = grown.value()->pixel(25, 45);
        ECHECK(std::fabs(outside.r - plain.value()->pixel(25, 45).r) < 1e-4f);
    }
}

namespace {
ImagePtr runFx(const std::string& type, const Image& in, const std::function<void(Node&)>& set, float quality = 1.0f) {
    NodePtr n = NodeRegistry::instance().create(type);
    if (!n) return nullptr;
    set(*n);
    RenderContext ctx;
    ctx.width = in.width();
    ctx.height = in.height();
    ctx.quality = quality;
    const ConstImagePtr src = std::make_shared<const Image>(in);
    return n->process(ctx, std::span<const ConstImagePtr>(&src, 1));
}
} // namespace

ETEST(shift_channels_takes_each_channel_from_its_source) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Shift Channels") == "fx.channel.shift_channels");
    // Straight colour (sRGB-encoded) 0.2 / 0.6 / 0.9 at half coverage.
    const float a = 0.5f;
    Image in(4, 2, Color(srgbToLinear(0.2f) * a, srgbToLinear(0.6f) * a, srgbToLinear(0.9f) * a, a));
    auto same = runFx("fx.channel.shift_channels", in, [](Node&) {});
    ECHECK(same && ops::meanAbsDiff(*same, in) < 1e-5f);
    // Red from green, green from blue, blue off, alpha full.
    auto out = runFx("fx.channel.shift_channels", in, [](Node& n) {
        n.setFloat("red", 2); n.setFloat("green", 3); n.setFloat("blue", 10); n.setFloat("alpha", 8);
    });
    ECHECK(out != nullptr);
    if (!out) return;
    const Color c = out->pixel(1, 1);
    ECHECK(std::fabs(c.a - 1.0f) < 1e-5f);
    ECHECK(std::fabs(linearToSrgb(c.r) - 0.6f) < 1e-4f && std::fabs(linearToSrgb(c.g) - 0.9f) < 1e-4f && c.b == 0.0f);
    // Luminance and lightness of the encoded colour; "Half" is 0.5.
    auto lum = runFx("fx.channel.shift_channels", in, [](Node& n) {
        n.setFloat("red", 4); n.setFloat("green", 6); n.setFloat("blue", 9); n.setFloat("alpha", 8);
    });
    ECHECK(lum != nullptr);
    if (!lum) return;
    const Color l = lum->pixel(0, 0);
    ECHECK(std::fabs(linearToSrgb(l.r) - (0.2126f * 0.2f + 0.7152f * 0.6f + 0.0722f * 0.9f)) < 1e-4f);
    ECHECK(std::fabs(linearToSrgb(l.g) - 0.55f) < 1e-4f);
    ECHECK(std::fabs(linearToSrgb(l.b) - 0.5f) < 1e-4f);
}

ETEST(simple_choker_shrinks_and_spreads_the_matte) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Simple Choker") == "fx.matte.simple_choker");
    Image in(40, 40);  // transparent, with an opaque orange 20 x 20 square at (10, 10)
    for (int y = 10; y < 30; ++y)
        for (int x = 10; x < 30; ++x) in.setPixel(x, y, Color(0.8f, 0.4f, 0.1f, 1.0f));
    auto countOpaque = [](const Image& img) {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) n += img.pixel(x, y).a > 0.5f;
        return n;
    };
    auto choke = [&](float v) { return runFx("fx.matte.simple_choker", in, [v](Node& n) { n.setFloat("choke", v); }); };
    auto zero = choke(0);
    ECHECK(zero && ops::meanAbsDiff(*zero, in) < 1e-6f);
    auto shrunk = choke(3);
    ECHECK(shrunk && countOpaque(*shrunk) == 14 * 14);
    if (shrunk) {
        const Color c = shrunk->pixel(20, 20);  // colour inside keeps its values
        ECHECK(std::fabs(c.r - 0.8f) < 1e-5f && std::fabs(c.g - 0.4f) < 1e-5f);
    }
    auto spread = choke(-3);
    ECHECK(spread && countOpaque(*spread) == 26 * 26);
    auto half = choke(2.5f);  // between 2 and 3: the ring that 3 removes keeps half its coverage
    ECHECK(half && std::fabs(half->pixel(12, 20).a - 0.5f) < 1e-5f && half->pixel(13, 20).a > 0.99f);
    // At half resolution the distance halves too (a pixel-unit parameter).
    Image small(20, 20);
    for (int y = 5; y < 15; ++y)
        for (int x = 5; x < 15; ++x) small.setPixel(x, y, Color(0.8f, 0.4f, 0.1f, 1.0f));
    auto smallChoke = runFx("fx.matte.simple_choker", small, [](Node& n) { n.setFloat("choke", 4); }, 0.5f);
    ECHECK(smallChoke && countOpaque(*smallChoke) == 6 * 6);
    auto matte = runFx("fx.matte.simple_choker", in, [](Node& n) { n.setFloat("view", 1); });
    ECHECK(matte && matte->pixel(0, 0).a == 1.0f && matte->pixel(0, 0).r == 0.0f && matte->pixel(20, 20).r == 1.0f);
}

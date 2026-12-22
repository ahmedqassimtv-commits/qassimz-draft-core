// Effects library tests: every registered node runs, produces finite pixels, and every
// GPU-capable node matches its CPU reference.
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "qd/gpu/Gpu.h"
#include "qd/fx/Effect.h"
#include "qd/graph/Node.h"
#include "qd/render/Renderer.h"
#include "qd/project/Package.h"
#include <chrono>
#include <filesystem>
#include <fstream>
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

ETEST(adjustment_layer_grades_the_tracks_below_it_on_cpu_and_gpu) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 96, 54, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();  // the picture
    auto v2 = ed.addTrack(*seq, TrackType::Video).value();  // the adjustment layer, above it
    auto mk = [](Color c) {
        NodeGraph g;
        auto s = NodeRegistry::instance().create("source.gradient");
        s->setColor("from", c);
        g.setOutput(g.add(s));
        return std::make_shared<NodeGraph>(g);
    };
    MUST(ed.addGeneratorClip(*seq, v1->id, mk(Color(1, 0, 0, 1)), Rational(0), Rational(4)));
    auto adj = ed.addAdjustmentClip(*seq, v2->id, Rational(1), Rational(2));
    ECHECK(adj.ok());
    if (!adj) return;
    ECHECK(adj.value()->kind == Clip::Kind::Adjustment);
    ECHECK(adj.value()->effects.empty());  // it carries no picture of its own
    MUST(ed.addEffect(*seq, adj.value()->id, "fx.channel.invert"));
    MUST(ed.addEffect(*seq, adj.value()->id, "fx.stylize.mosaic"));  // CPU-only kernel: the GPU chain falls back inside it
    // A round trip through the project file keeps the kind: reopening a document must not turn it into a media clip.
    auto round = Clip::fromJson(adj.value()->toJson());
    ECHECK(round.ok() && round.value()->kind == Clip::Kind::Adjustment);

    // A video track only: there is no composite below an audio track to grade.
    auto a1 = ed.addTrack(*seq, TrackType::Audio).value();
    ECHECK(!ed.addAdjustmentClip(*seq, a1->id, Rational(0), Rational(1)).ok());

    Renderer r(*project);
    auto shot = [&](Time t) {
        auto img = r.renderFrame(*seq, t, {1.0f, RenderBackend::Cpu});
        ECHECK(img.ok() && img.value() != nullptr);
        return img.value();
    };
    const Time inside = Rational(3, 2), outside = Rational(7, 2);
    auto graded = shot(inside);
    auto untouched = shot(outside);

    // The two renderers agree about the graded frame, CPU-only effect and all.
    if (gpu::defaultDevice()) {
        auto gpu = r.renderFrame(*seq, inside, {1.0f, RenderBackend::Gpu});
        ECHECK(gpu.ok());
        if (gpu) {
            const float d = ops::meanAbsDiff(*graded, *gpu.value());
            if (d > 2e-3f) std::printf("  adjustment layer GPU/CPU diff %g\n", d);
            ECHECK(d <= 2e-3f);
            ECHECK(r.lastBackend().rfind("GPU", 0) == 0);
        }
    }

    // With the adjustment switched off the same frames are the plain picture: what it grades, and what it leaves be.
    MUST(ed.modifyClip(*seq, adj.value()->id, "off", [](Clip& c) { c.enabled = false; }));
    auto plainInside = shot(inside);
    auto plainOutside = shot(outside);
    const float inDiff = ops::meanAbsDiff(*graded, *plainInside);
    const float outDiff = ops::meanAbsDiff(*untouched, *plainOutside);
    if (inDiff < 0.01f || outDiff > 1e-6f) std::printf("  inside %g outside %g\n", inDiff, outDiff);
    ECHECK(inDiff > 0.01f);   // inside its range it changes the picture underneath
    ECHECK(outDiff <= 1e-6f); // outside its range it does nothing

    // A layer above it is not graded: it is above, not below.
    auto v3 = ed.addTrack(*seq, TrackType::Video).value();
    MUST(ed.addGeneratorClip(*seq, v3->id, mk(Color(0, 1, 0, 1)), Rational(0), Rational(4)));
    MUST(ed.modifyClip(*seq, adj.value()->id, "on", [](Clip& c) { c.enabled = true; }));
    auto covered = shot(inside);
    MUST(ed.modifyClip(*seq, adj.value()->id, "off2", [](Clip& c) { c.enabled = false; }));
    auto coveredPlain = shot(inside);
    const float coveredDiff = ops::meanAbsDiff(*covered, *coveredPlain);
    if (coveredDiff > 1e-6f) std::printf("  top layer diff %g\n", coveredDiff);
    ECHECK(coveredDiff <= 1e-6f);
}

ETEST(draft_link_is_live_across_documents) {
    namespace fs = std::filesystem;
    const std::string motionPath = (fs::temp_directory_path() / "qd_link_test.qdmotion").string();
    // "MotionDraft Pro" document: one composition with a solid.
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

ETEST(gamma_correction_scales_midtones_with_gamma) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Gamma Correction") == "fx.image.gamma_correction");
    const float lin05 = srgbToLinear(0.5f);
    Image in(8, 8, Color(lin05, lin05, lin05, 1.0f));
    auto neutral = runFx("fx.image.gamma_correction", in, [](Node& n) { n.setFloat("gamma", 10.0f); });
    ECHECK(neutral && ops::meanAbsDiff(*neutral, in) < 1e-4f);
    auto brighter = runFx("fx.image.gamma_correction", in, [](Node& n) { n.setFloat("gamma", 8.0f); });
    ECHECK(brighter && std::fabs(linearToSrgb(brighter->pixel(4, 4).r) - std::pow(0.5f, 0.8f)) < 2e-3f);
    auto darker = runFx("fx.image.gamma_correction", in, [](Node& n) { n.setFloat("gamma", 20.0f); });
    ECHECK(darker && std::fabs(linearToSrgb(darker->pixel(4, 4).r) - 0.25f) < 2e-3f);
}

ETEST(extract_isolates_luma_band_and_inverts) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Extract") == "fx.adjust.extract");
    Image in(12, 4);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) { float v = srgbToLinear(0.05f); in.setPixel(x, y, {v, v, v, 1.0f}); }
        for (int x = 4; x < 8; ++x) { float v = srgbToLinear(0.50f); in.setPixel(x, y, {v, v, v, 1.0f}); }
        for (int x = 8; x < 12; ++x) { float v = srgbToLinear(0.95f); in.setPixel(x, y, {v, v, v, 1.0f}); }
    }
    auto out = runFx("fx.adjust.extract", in, [](Node& n) {
        n.setFloat("black_input", 40.0f); n.setFloat("white_input", 200.0f); n.setFloat("softness", 0.0f); n.setFloat("invert", 0.0f);
    });
    ECHECK(out && out->pixel(1, 1).r < 1e-4f && out->pixel(5, 1).r > 0.99f && out->pixel(10, 1).r < 1e-4f);
    auto inv = runFx("fx.adjust.extract", in, [](Node& n) {
        n.setFloat("black_input", 40.0f); n.setFloat("white_input", 200.0f); n.setFloat("softness", 0.0f); n.setFloat("invert", 1.0f);
    });
    ECHECK(inv && inv->pixel(1, 1).r > 0.99f && inv->pixel(5, 1).r < 1e-4f && inv->pixel(10, 1).r > 0.99f);
}

ETEST(procamp_adjusts_luma_saturation_and_split_screen) {
    ECHECK(NodeRegistry::instance().typeForAdobe("ProcAmp") == "fx.adjust.proc_amp");
    Image in(20, 8, Color(srgbToLinear(0.7f), srgbToLinear(0.3f), srgbToLinear(0.2f), 1.0f));
    auto neutral = runFx("fx.adjust.proc_amp", in, [](Node& n) {
        n.setFloat("brightness", 0.0f); n.setFloat("contrast", 100.0f); n.setFloat("hue", 0.0f); n.setFloat("saturation", 100.0f);
    });
    ECHECK(neutral && ops::meanAbsDiff(*neutral, in) < 1e-4f);
    auto split = runFx("fx.adjust.proc_amp", in, [](Node& n) {
        n.setFloat("brightness", 25.0f); n.setFloat("contrast", 100.0f); n.setFloat("saturation", 100.0f);
        n.setFloat("split_screen", 1.0f); n.setFloat("split_percent", 50.0f);
    });
    ECHECK(split != nullptr);
    if (!split) return;
    ECHECK(std::fabs(linearToSrgb(split->pixel(2, 4).r) - 0.7f) < 2e-3f);
    ECHECK(std::fabs(linearToSrgb(split->pixel(16, 4).r) - 0.95f) < 2e-3f);
}

ETEST(color_pass_keeps_selected_color_and_desaturates_rest) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Colour Pass") == "fx.color.color_pass");
    const Color warm{srgbToLinear(0.9098f), srgbToLinear(0.6314f), srgbToLinear(0.2471f), 1.0f};
    const Color blue{srgbToLinear(0.1843f), srgbToLinear(0.5255f), srgbToLinear(0.8118f), 1.0f};
    Image in(16, 8);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) in.setPixel(x, y, warm);
        for (int x = 8; x < 16; ++x) in.setPixel(x, y, blue);
    }
    auto out = runFx("fx.color.color_pass", in, [](Node&) {});
    ECHECK(out != nullptr);
    if (!out) return;
    const Color lw = out->pixel(3, 4), rb = out->pixel(12, 4);
    ECHECK(linearToSrgb(lw.r) - linearToSrgb(lw.b) > 0.5f);
    ECHECK(std::fabs(rb.r - rb.g) < 1e-3f && std::fabs(rb.g - rb.b) < 1e-3f);
    auto rev = runFx("fx.color.color_pass", in, [](Node& n) { n.setFloat("reverse", 1.0f); });
    ECHECK(rev != nullptr);
    if (!rev) return;
    const Color rlw = rev->pixel(3, 4), rrb = rev->pixel(12, 4);
    ECHECK(std::fabs(rlw.r - rlw.g) < 1e-3f && linearToSrgb(rrb.b) - linearToSrgb(rrb.r) > 0.5f);
}

ETEST(change_to_color_shifts_matching_hue_and_exposes_matte) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Change to Colour") == "fx.color.change_to_color");
    const Color warm{srgbToLinear(0.9098f), srgbToLinear(0.6314f), srgbToLinear(0.2471f), 1.0f};
    const Color green{srgbToLinear(0.15f), srgbToLinear(0.75f), srgbToLinear(0.20f), 1.0f};
    Image in(16, 8);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) in.setPixel(x, y, warm);
        for (int x = 8; x < 16; ++x) in.setPixel(x, y, green);
    }
    auto out = runFx("fx.color.change_to_color", in, [](Node&) {});
    ECHECK(out != nullptr);
    if (!out) return;
    const Color shifted = out->pixel(3, 4), kept = out->pixel(12, 4);
    ECHECK(shifted.b > shifted.r * 2.0f);
    ECHECK(std::fabs(kept.g - green.g) < 1e-3f && std::fabs(kept.r - green.r) < 1e-3f);
    auto matte = runFx("fx.color.change_to_color", in, [](Node& n) { n.setFloat("view_matte", 1.0f); });
    ECHECK(matte && matte->pixel(3, 4).r > 0.99f && matte->pixel(12, 4).r < 0.01f);
}

ETEST(drop_shadow_offsets_blurs_and_composites_under_source) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Drop Shadow") == "fx.perspective.drop_shadow");
    Image in(40, 40);
    for (int y = 10; y < 22; ++y)
        for (int x = 10; x < 22; ++x) in.setPixel(x, y, Color(0.9f, 0.2f, 0.1f, 1.0f));
    auto out = runFx("fx.perspective.drop_shadow", in, [](Node& n) {
        n.setFloat("opacity", 100.0f); n.setFloat("direction", 135.0f); n.setFloat("distance", 6.0f);
        n.setFloat("softness", 0.0f); n.setFloat("shadow_only", 0.0f);
    });
    ECHECK(out != nullptr);
    if (!out) return;
    // Source square remains intact; bottom-right of square receives black shadow; top-left stays clear.
    ECHECK(out->pixel(15, 15).r > 0.85f && out->pixel(15, 15).a > 0.99f);
    ECHECK(out->pixel(24, 24).a > 0.95f && out->pixel(24, 24).r < 0.02f);
    ECHECK(out->pixel(5, 5).a < 0.01f);
    auto only = runFx("fx.perspective.drop_shadow", in, [](Node& n) {
        n.setFloat("opacity", 100.0f); n.setFloat("direction", 135.0f); n.setFloat("distance", 6.0f);
        n.setFloat("softness", 0.0f); n.setFloat("shadow_only", 1.0f);
    });
    ECHECK(only && only->pixel(11, 11).a < 0.01f && only->pixel(24, 24).a > 0.95f);
}

ETEST(bevel_alpha_lights_facing_edge_and_shades_opposite) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Bevel Alpha") == "fx.perspective.bevel_alpha");
    Image in(40, 40);
    const Color mid(0.25f, 0.25f, 0.25f, 1.0f);
    for (int y = 10; y < 30; ++y)
        for (int x = 10; x < 30; ++x) in.setPixel(x, y, mid);
    auto out = runFx("fx.perspective.bevel_alpha", in, [](Node& n) {
        n.setFloat("edge_thickness", 3.0f); n.setFloat("light_angle", -60.0f); n.setFloat("light_intensity", 0.6f);
    });
    ECHECK(out != nullptr);
    if (!out) return;
    // Top-left edge faces light (-60 deg) -> brightened; bottom-right edge faces away -> darkened; interior unchanged.
    ECHECK(out->pixel(10, 10).r > mid.r + 0.1f);
    ECHECK(out->pixel(29, 29).r < mid.r - 0.05f);
    ECHECK(std::fabs(out->pixel(20, 20).r - mid.r) < 0.02f);
    ECHECK(out->pixel(2, 2).a < 1e-4f);
}

ETEST(camera_blur_softens_edges_proportionally) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Camera Blur") == "fx.blur.camera_blur");
    Image in(48, 48, Color(0.0f, 0.0f, 0.0f, 1.0f));
    for (int y = 16; y < 32; ++y)
        for (int x = 16; x < 32; ++x) in.setPixel(x, y, Color(1.0f, 1.0f, 1.0f, 1.0f));
    auto zero = runFx("fx.blur.camera_blur", in, [](Node& n) { n.setFloat("percent_blur", 0.0f); });
    ECHECK(zero && ops::meanAbsDiff(*zero, in) < 1e-5f);
    auto blurred = runFx("fx.blur.camera_blur", in, [](Node& n) { n.setFloat("percent_blur", 20.0f); });
    ECHECK(blurred != nullptr);
    if (!blurred) return;
    ECHECK(blurred->pixel(24, 24).r > 0.95f);
    ECHECK(blurred->pixel(16, 24).r > 0.25f && blurred->pixel(16, 24).r < 0.75f);
    ECHECK(blurred->pixel(2, 2).r < 0.01f);
}

ETEST(median_removes_impulse_noise_and_respects_alpha_flag) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Median") == "fx.noise.median");
    const Color base(0.2f, 0.2f, 0.2f, 1.0f);
    Image in(16, 16, base);
    in.setPixel(8, 8, Color(1.0f, 1.0f, 1.0f, 1.0f)); // isolated white impulse
    in.setPixel(4, 4, Color(0.0f, 0.0f, 0.0f, 0.0f)); // isolated alpha hole
    auto rgbOnly = runFx("fx.noise.median", in, [](Node& n) {
        n.setFloat("radius", 2.0f); n.setFloat("operate_on_alpha", 0.0f);
    });
    ECHECK(rgbOnly != nullptr);
    if (!rgbOnly) return;
    ECHECK(std::fabs(rgbOnly->pixel(8, 8).r - base.r) < 1e-4f);
    ECHECK(rgbOnly->pixel(4, 4).a < 1e-4f);
    auto withAlpha = runFx("fx.noise.median", in, [](Node& n) {
        n.setFloat("radius", 2.0f); n.setFloat("operate_on_alpha", 1.0f);
    });
    ECHECK(withAlpha && withAlpha->pixel(4, 4).a > 0.99f && std::fabs(withAlpha->pixel(4, 4).r - base.r) < 1e-4f);
}

ETEST(film_grain_adds_frame_dependent_noise_and_chroma_saturation) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Film Grain") == "fx.noise.film_grain");
    const float v = srgbToLinear(0.5f);
    Image in(32, 32, Color(v, v, v, 1.0f));
    auto zero = runFx("fx.noise.film_grain", in, [](Node& n) { n.setFloat("amount", 0.0f); });
    ECHECK(zero && ops::meanAbsDiff(*zero, in) < 1e-5f);

    NodePtr n = NodeRegistry::instance().create("fx.noise.film_grain");
    ECHECK(n != nullptr);
    if (!n) return;
    n->setFloat("amount", 60.0f); n->setFloat("size", 1.0f); n->setFloat("saturation", 0.0f);
    const ConstImagePtr src = std::make_shared<const Image>(in);
    RenderContext c0; c0.width = 32; c0.height = 32; c0.time = Rational(0); c0.rate = FrameRate{Rational(25)};
    RenderContext c1 = c0; c1.time = Rational(1, 25);
    auto f0 = n->process(c0, std::span<const ConstImagePtr>(&src, 1));
    auto f1 = n->process(c1, std::span<const ConstImagePtr>(&src, 1));
    ECHECK(f0 && f1 && ops::meanAbsDiff(*f0, in) > 0.02f && ops::meanAbsDiff(*f0, *f1) > 0.02f);
    // Monochrome grain (saturation=0) keeps R==G==B per pixel.
    if (f0) ECHECK(std::fabs(f0->pixel(10, 10).r - f0->pixel(10, 10).b) < 1e-4f);

    n->setFloat("saturation", 100.0f);
    auto col = n->process(c0, std::span<const ConstImagePtr>(&src, 1));
    float maxChroma = 0.0f;
    if (col) {
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                maxChroma = std::max(maxChroma, std::fabs(col->pixel(x, y).r - col->pixel(x, y).b));
    }
    ECHECK(maxChroma > 0.02f);
}

ETEST(clip_name_burns_in_metadata_from_context_and_renderer) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Clip Name") == "fx.video.clip_name");
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("MainSeq", 320, 180, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    NodeGraph g;
    auto solid = NodeRegistry::instance().create("source.solid");
    solid->setColor("color", Color(0.2f, 0.4f, 0.6f, 1.0f));
    g.setOutput(g.add(solid));
    auto clip = ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(2), "A001_C004").value();

    Renderer plainR(*project);
    auto plain = plainR.renderFrame(*seq, Rational(0), {1.0f, RenderBackend::Cpu});
    auto fxR = ed.addEffect(*seq, clip->id, "fx.video.clip_name");
    ECHECK(fxR.ok());
    if (!fxR) return;
    NodePtr fx = fxR.value();
    fx->setVec2("position", {160.0f, 90.0f});
    fx->setFloat("size", 10.0f);
    Renderer r(*project);
    auto burned = r.renderFrame(*seq, Rational(0), {1.0f, RenderBackend::Cpu});
    ECHECK(plain.ok() && burned.ok() && ops::meanAbsDiff(*plain.value(), *burned.value()) > 0.01f);

    fx->setFloat("display", 3.0f); // Sequence Name ("MainSeq") vs Clip Name ("A001_C004")
    Renderer r2(*project);
    auto seqBurn = r2.renderFrame(*seq, Rational(0), {1.0f, RenderBackend::Cpu});
    ECHECK(seqBurn.ok() && ops::meanAbsDiff(*burned.value(), *seqBurn.value()) > 1e-3f);
}

ETEST(timecode_burns_in_smpte_and_advances_with_time_and_offset) {
    ECHECK(NodeRegistry::instance().typeForAdobe("Timecode") == "fx.video.timecode");
    Image in(320, 180, Color(0.15f, 0.25f, 0.35f, 1.0f));
    const ConstImagePtr src = std::make_shared<const Image>(in);
    NodePtr n = NodeRegistry::instance().create("fx.video.timecode");
    ECHECK(n != nullptr);
    if (!n) return;
    n->setVec2("position", {160.0f, 90.0f});
    n->setFloat("size", 10.0f);
    n->setFloat("source", 1.0f); // Clip time

    RenderContext c0; c0.width = 320; c0.height = 180; c0.time = Rational(0); c0.rate = FrameRate{Rational(25)};
    RenderContext c1 = c0; c1.time = Rational(2); // 00:00:02:00 vs 00:00:00:00
    auto f0 = n->process(c0, std::span<const ConstImagePtr>(&src, 1));
    auto f1 = n->process(c1, std::span<const ConstImagePtr>(&src, 1));
    ECHECK(f0 && f1 && ops::meanAbsDiff(*f0, in) > 0.01f && ops::meanAbsDiff(*f0, *f1) > 1e-3f);

    n->setFloat("offset", 100.0f);
    auto off = n->process(c0, std::span<const ConstImagePtr>(&src, 1));
    ECHECK(off && ops::meanAbsDiff(*f0, *off) > 1e-3f);

    n->setFloat("offset", 0.0f);
    n->setFloat("format", 1.0f); // Frames vs SMPTE
    auto frames = n->process(c1, std::span<const ConstImagePtr>(&src, 1));
    ECHECK(frames && ops::meanAbsDiff(*f1, *frames) > 1e-3f);
}

// The effect folders: the user's copy wins over the one shipped with the program, and a folder that does not read is
// refused with its reason instead of stopping the scan or hiding the effects that did read.
ETEST(effect_folders_read_user_first_and_refuse_a_broken_manifest) {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "qd-effect-scan-test";
    std::filesystem::remove_all(root);
    const auto write = [](const std::filesystem::path& folder, const std::string& id, const std::string& name) {
        std::filesystem::create_directories(folder);
        std::ofstream(folder / "effect.json")
            << R"({"id":")" << id << R"(","name":")" << name << R"(","version":"1.0.0","category":"video","library":")"
            << id << R"(.so","parameters":[]})";
    };
    const auto user = root / "user", shipped = root / "shipped";
    write(shipped / "glow", "glow", "Glow shipped");
    write(shipped / "blur", "blur", "Blur");
    write(user / "glow", "glow", "Glow user");        // same id: the user's copy wins
    write(user / "extra", "extra", "Extra");          // only the user has it
    std::filesystem::create_directories(user / "broken");  // no manifest at all: refused, not fatal

    const fx::EffectScan scan = fx::scanEffectFolders(user.string(), shipped.string());
    // The order inside a folder is the filesystem's, so what is checked is the set and where each one came from, not
    // the order they were listed in. The precedence is the part that matters: the user's copy of glow, not the shipped
    // one, and glow only appears once.
    ECHECK(scan.accepted.size() == 3);
    ECHECK(scan.refused.size() == 1);
    std::map<std::string, const fx::EffectScan::Accepted*> found;
    for (const auto& a : scan.accepted) found[a.manifest.id] = &a;
    ECHECK(found.count("glow") == 1);
    ECHECK(found.count("extra") == 1);
    ECHECK(found.count("blur") == 1);
    if (found.count("glow")) {
        ECHECK(found["glow"]->manifest.name == "Glow user");  // the user's copy wins over the shipped one
        ECHECK(found["glow"]->folder.find("user") != std::string::npos);
    }
    if (found.count("blur")) ECHECK(found["blur"]->folder.find("shipped") != std::string::npos);
    if (found.count("extra")) ECHECK(found["extra"]->folder.find("user") != std::string::npos);
    ECHECK(scan.refused[0].path.find("broken") != std::string::npos);
    std::filesystem::remove_all(root);
}

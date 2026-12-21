// Tests for fx/missing-2: Echo, Auto Reframe, Morph Cut, Object Mask, and Warp Stabilizer
// (Adobe mappings, CPU/GPU parity, preview scaling, and Renderer temporal integration).
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define M2TEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define M2CHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

void checkGpuMatchesCpu(Node& node, const RenderContext& ctx, const std::vector<ConstImagePtr>& in,
                        float tol = 2.5e-3f) {
    ImagePtr cpu = node.process(ctx, in);
    M2CHECK(cpu != nullptr);
    if (!cpu) return;
    auto dev = gpu::defaultDevice();
    if (!dev || !node.supportsGpu()) return;
    std::vector<gpu::TexturePtr> texs;
    std::vector<gpu::Texture*> raw;
    for (const auto& img : in) {
        texs.push_back(dev->upload(*img));
        raw.push_back(texs.back().get());
    }
    auto gpuTex = node.processGpu(*dev, ctx, raw);
    M2CHECK(gpuTex != nullptr);
    if (!gpuTex) return;
    const float diff = ops::meanAbsDiff(*cpu, dev->download(*gpuTex));
    if (diff > tol) std::printf("  %s GPU/CPU diff %.6f > %.6f\n", node.typeName().c_str(), diff, tol);
    M2CHECK(diff <= tol);
}

Image makeSubjectFrame(int w, int h, float cxFrac, float cyFrac) {
    Image img = ops::solid(w, h, Color(0.05f, 0.1f, 0.25f, 1.0f));
    ops::drawCircle(img, {w * cxFrac, h * cyFrac}, h * 0.22f, Color(0.95f, 0.85f, 0.15f, 1.0f));
    return img;
}

} // namespace

M2TEST(fx_missing2_adobe_registry_mappings) {
    auto& reg = NodeRegistry::instance();
    M2CHECK(reg.typeForAdobe("Echo") == "fx.time.echo");
    M2CHECK(reg.typeForAdobe("Auto Reframe") == "fx.transform.auto_reframe");
    M2CHECK(reg.typeForAdobe("Morph Cut") == "transition.morph_cut");
    M2CHECK(reg.typeForAdobe("Object Mask") == "fx.keying.object_mask");
    M2CHECK(reg.typeForAdobe("Warp Stabilizer") == "fx.distort.warp_stabilizer");
    for (const char* t : {"fx.time.echo", "fx.transform.auto_reframe", "transition.morph_cut",
                          "fx.keying.object_mask", "fx.distort.warp_stabilizer"}) {
        auto n = reg.create(t);
        M2CHECK(n != nullptr && n->supportsGpu());
    }
}

M2TEST(fx_missing2_echo_trails_cpu_and_gpu) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("EchoSeq", 96, 54, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();

    // Moving white circle across black background: moves from x=20 at t=0 to x=76 at t=1s.
    auto g = std::make_shared<NodeGraph>();
    auto circ = NodeRegistry::instance().create("shape.circle");
    circ->param("center").v2.setKeyframe(Rational(0), Vec2{20.0f, 27.0f});
    circ->param("center").v2.setKeyframe(Rational(1), Vec2{76.0f, 27.0f});
    circ->setFloat("radius", 8.0f);
    circ->setColor("color", Color(1.0f, 1.0f, 1.0f, 1.0f));
    g->setOutput(g->add(circ));
    auto clip = ed.addGeneratorClip(*seq, v1->id, g, Rational(0), Rational(2)).value();

    auto fx = ed.addEffect(*seq, clip->id, "fx.time.echo").value();
    fx->setFloat("echo_time", -0.2f);
    fx->setFloat("num_echoes", 2.0f);
    fx->setFloat("starting_intensity", 1.0f);
    fx->setFloat("decay", 0.5f);
    fx->setFloat("echo_operator", 0.0f);  // Add

    Renderer r(*project);
    // At t = 0.8s: current circle at x=64.8, echo 1 (t=0.6s) at x=53.6, echo 2 (t=0.4s) at x=42.4.
    auto cpu = r.renderFrame(*seq, Rational(4, 5), {1.0f, RenderBackend::Cpu});
    M2CHECK(cpu.ok());
    if (cpu) {
        const float curLum = cpu.value()->pixel(65, 27).r;
        const float echo1Lum = cpu.value()->pixel(54, 27).r;
        const float echo2Lum = cpu.value()->pixel(42, 27).r;
        const float bgLum = cpu.value()->pixel(10, 27).r;
        M2CHECK(curLum > 0.9f);
        M2CHECK(echo1Lum > 0.35f && echo1Lum < curLum);
        M2CHECK(echo2Lum > 0.15f && echo2Lum < echo1Lum);
        M2CHECK(bgLum < 0.02f);
    }
    if (gpu::defaultDevice()) {
        auto gpuImg = r.renderFrame(*seq, Rational(4, 5), {1.0f, RenderBackend::Gpu});
        M2CHECK(gpuImg.ok());
        if (cpu && gpuImg) M2CHECK(ops::meanAbsDiff(*cpu.value(), *gpuImg.value()) <= 2e-3f);
    }
}

M2TEST(fx_missing2_auto_reframe_tracks_subject_cpu_and_gpu) {
    auto n = NodeRegistry::instance().create("fx.transform.auto_reframe");
    M2CHECK(n != nullptr);
    // Bright subject on the right side (x = 75% of 16:9 frame).
    const Image src = makeSubjectFrame(160, 90, 0.75f, 0.5f);
    RenderContext ctx;
    ctx.width = 160;
    ctx.height = 90;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(src)};

    n->setFloat("aspect", 1.0f);  // 9:16 Vertical
    ImagePtr out = n->process(ctx, in);
    M2CHECK(out != nullptr);
    // Pillarbox margins outside the 9:16 strip are transparent, while the center contains the tracked yellow subject.
    M2CHECK(out->pixel(5, 45).a < 1e-4f);
    M2CHECK(out->pixel(154, 45).a < 1e-4f);
    M2CHECK(out->pixel(80, 45).r > 0.6f);
    checkGpuMatchesCpu(*n, ctx, in);

    // Preview resolution invariance at 1/4 vs 1/8 of 1920x1080.
    RenderContext c1, c2;
    c1.width = c2.width = 1920;
    c1.height = c2.height = 1080;
    c1.quality = 0.25f;
    c2.quality = 0.125f;
    const Image hi = makeSubjectFrame(480, 270, 0.72f, 0.5f);
    const Image lo = ops::resize(hi, 240, 135);
    std::vector<ConstImagePtr> in1{std::make_shared<Image>(hi)}, in2{std::make_shared<Image>(lo)};
    ImagePtr r1 = n->process(c1, in1);
    ImagePtr r2 = n->process(c2, in2);
    M2CHECK(ops::meanAbsDiff(ops::resize(*r1, 240, 135), *r2) < 0.02f);
}

M2TEST(fx_missing2_morph_cut_optical_flow_cpu_and_gpu) {
    auto n = NodeRegistry::instance().create("transition.morph_cut");
    M2CHECK(n != nullptr);
    // Circle shifted horizontally from x=45% to x=55%: optical flow warps it smoothly to the middle (x=50%).
    const Image a = makeSubjectFrame(96, 54, 0.45f, 0.5f);
    const Image b = makeSubjectFrame(96, 54, 0.55f, 0.5f);
    RenderContext ctx;
    ctx.width = 96;
    ctx.height = 54;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(a), std::make_shared<Image>(b)};

    n->setFloat("progress", 0.0f);
    M2CHECK(ops::meanAbsDiff(*n->process(ctx, in), a) < 1e-5f);
    n->setFloat("progress", 1.0f);
    M2CHECK(ops::meanAbsDiff(*n->process(ctx, in), b) < 1e-5f);

    n->setFloat("progress", 0.5f);
    ImagePtr mid = n->process(ctx, in);
    M2CHECK(mid != nullptr);
    // The morphed midpoint puts bright yellow energy right at the center (x=48, y=27).
    M2CHECK(mid->pixel(48, 27).r > 0.5f);
    checkGpuMatchesCpu(*n, ctx, in, 3e-3f);
}

M2TEST(fx_missing2_object_mask_isolates_subject_cpu_and_gpu) {
    auto n = NodeRegistry::instance().create("fx.keying.object_mask");
    M2CHECK(n != nullptr);
    const Image src = makeSubjectFrame(96, 54, 0.5f, 0.5f);
    RenderContext ctx;
    ctx.width = 96;
    ctx.height = 54;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(src)};

    n->setFloat("mask_feather", 4.0f);
    n->setFloat("mask_opacity", 100.0f);
    n->setFloat("inverted", 0.0f);
    ImagePtr out = n->process(ctx, in);
    M2CHECK(out != nullptr);
    // Center subject stays opaque; background corner is masked out.
    M2CHECK(out->pixel(48, 27).a > 0.85f);
    M2CHECK(out->pixel(4, 4).a < 0.15f);
    checkGpuMatchesCpu(*n, ctx, in);

    // Inverted flips mask: corner stays visible, center becomes transparent.
    n->setFloat("inverted", 1.0f);
    ImagePtr invOut = n->process(ctx, in);
    M2CHECK(invOut->pixel(48, 27).a < 0.15f);
    M2CHECK(invOut->pixel(4, 4).a > 0.85f);
    checkGpuMatchesCpu(*n, ctx, in);

    // Preview resolution invariance.
    n->setFloat("inverted", 0.0f);
    n->setFloat("mask_feather", 16.0f);
    RenderContext c1, c2;
    c1.width = c2.width = 1920;
    c1.height = c2.height = 1080;
    c1.quality = 0.25f;
    c2.quality = 0.125f;
    const Image hi = makeSubjectFrame(480, 270, 0.5f, 0.5f);
    const Image lo = ops::resize(hi, 240, 135);
    std::vector<ConstImagePtr> in1{std::make_shared<Image>(hi)}, in2{std::make_shared<Image>(lo)};
    M2CHECK(ops::meanAbsDiff(ops::resize(*n->process(c1, in1), 240, 135), *n->process(c2, in2)) < 0.02f);
}

M2TEST(fx_missing2_warp_stabilizer_reduces_shake_cpu_and_gpu) {
    // Three frames: prev and next have subject at x=50%, cur shakes right by +6% of width.
    const Image prev = makeSubjectFrame(128, 72, 0.50f, 0.50f);
    const Image cur = makeSubjectFrame(128, 72, 0.56f, 0.50f);
    const Image next = makeSubjectFrame(128, 72, 0.50f, 0.50f);
    const float rawDiff = ops::meanAbsDiff(cur, prev);

    auto n = NodeRegistry::instance().create("fx.distort.warp_stabilizer");
    M2CHECK(n != nullptr);
    n->setFloat("result", 1.0f);       // No Motion (100% correction)
    n->setFloat("framing", 3.0f);      // Stabilize, Synthesize Edges (no scaling so direct diff measures shift removal)

    RenderContext ctx;
    ctx.width = 128;
    ctx.height = 72;
    ctx.externals["stab_prev"] = std::make_shared<Image>(prev);
    ctx.externals["stab_next"] = std::make_shared<Image>(next);
    std::vector<ConstImagePtr> in{std::make_shared<Image>(cur)};

    ImagePtr stab = n->process(ctx, in);
    M2CHECK(stab != nullptr);
    const float stabDiff = ops::meanAbsDiff(*stab, prev);
    M2CHECK(stabDiff < rawDiff * 0.25f);
    checkGpuMatchesCpu(*n, ctx, in);
}

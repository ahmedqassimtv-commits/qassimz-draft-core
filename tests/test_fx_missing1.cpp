// Tests for fx/missing-1: Linear Wipe, Radial Wipe, Basic 3D, Track Matte Key,
// Film Dissolve, Light Cuts Slash, and Posterize Time (CPU, GPU parity, preview scaling, and Renderer integration).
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
#define M1TEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define M1CHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

Image makeCard(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.85f, 0.25f, 0.1f, 1.0f), Color(0.1f, 0.45f, 0.9f, 1.0f), false);
    ops::drawCircle(img, {w * 0.5f, h * 0.5f}, h * 0.3f, Color(0.95f, 0.9f, 0.2f, 1.0f));
    return img;
}

void checkGpuMatchesCpu(Node& node, const RenderContext& ctx, const std::vector<ConstImagePtr>& in,
                        float tol = 2e-3f) {
    ImagePtr cpu = node.process(ctx, in);
    M1CHECK(cpu != nullptr);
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
    M1CHECK(gpuTex != nullptr);
    if (!gpuTex) return;
    const float diff = ops::meanAbsDiff(*cpu, dev->download(*gpuTex));
    if (diff > tol) std::printf("  %s GPU/CPU diff %.6f > %.6f\n", node.typeName().c_str(), diff, tol);
    M1CHECK(diff <= tol);
}

void checkHalfResInvariance(const std::string& type, const std::function<void(Node&)>& setup,
                            bool twoInputs = false, float tol = 0.02f) {
    auto a = NodeRegistry::instance().create(type);
    auto b = NodeRegistry::instance().create(type);
    M1CHECK(a && b);
    if (!a || !b) return;
    setup(*a);
    setup(*b);
    RenderContext c1, c2;
    c1.width = c2.width = 1920;
    c1.height = c2.height = 1080;
    c1.time = c2.time = Rational(1, 2);
    c1.quality = 0.25f;
    c2.quality = 0.125f;
    const Image hi = makeCard(480, 270);
    const Image lo = ops::resize(hi, 240, 135);
    std::vector<ConstImagePtr> in1{std::make_shared<Image>(hi)}, in2{std::make_shared<Image>(lo)};
    if (twoInputs) {
        const Image hi2 = ops::linearGradient(480, 270, Color(0.15f, 0.85f, 0.35f, 1.0f), Color(0.95f, 0.85f, 0.1f, 1.0f), true);
        const Image lo2 = ops::resize(hi2, 240, 135);
        in1.push_back(std::make_shared<Image>(hi2));
        in2.push_back(std::make_shared<Image>(lo2));
    }
    ImagePtr r1 = a->process(c1, in1);
    ImagePtr r2 = b->process(c2, in2);
    M1CHECK(r1 && r2);
    if (!r1 || !r2) return;
    const double d = ops::meanAbsDiff(ops::resize(*r1, 240, 135), *r2);
    if (d >= tol) std::printf("  %s half-res diff %.5f\n", type.c_str(), d);
    M1CHECK(d < tol);
}

} // namespace

M1TEST(fx_missing1_adobe_registry_mappings) {
    auto& reg = NodeRegistry::instance();
    M1CHECK(reg.typeForAdobe("Linear Wipe") == "fx.transition.linear_wipe");
    M1CHECK(reg.typeForAdobe("Radial Wipe") == "fx.transition.radial_wipe");
    M1CHECK(reg.typeForAdobe("Basic 3D") == "fx.perspective.basic_3d");
    M1CHECK(reg.typeForAdobe("Track Matte Key") == "fx.keying.track_matte_key");
    M1CHECK(reg.typeForAdobe("Film Dissolve") == "transition.film_dissolve");
    M1CHECK(reg.typeForAdobe("Light Cuts Slash") == "transition.light_cuts_slash");
    M1CHECK(reg.typeForAdobe("Posterize Time") == "fx.time.posterize_time");
    for (const char* t : {"fx.transition.linear_wipe", "fx.transition.radial_wipe", "fx.perspective.basic_3d",
                          "fx.keying.track_matte_key", "transition.film_dissolve", "transition.light_cuts_slash",
                          "fx.time.posterize_time"}) {
        auto n = reg.create(t);
        M1CHECK(n != nullptr && n->supportsGpu());
    }
}

M1TEST(fx_missing1_linear_wipe_cpu_gpu_and_preview) {
    auto n = NodeRegistry::instance().create("fx.transition.linear_wipe");
    M1CHECK(n != nullptr);
    const Image src = makeCard(80, 60);
    RenderContext ctx;
    ctx.width = 80;
    ctx.height = 60;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(src)};

    // 0% keeps full image; 100% clears completely.
    n->setFloat("completion", 0.0f);
    M1CHECK(ops::meanAbsDiff(*n->process(ctx, in), src) < 1e-6f);
    n->setFloat("completion", 100.0f);
    ImagePtr empty = n->process(ctx, in);
    M1CHECK(empty->pixel(40, 30).a < 1e-5f);

    // 50% at 90 degrees wipes left half and keeps right half.
    n->setFloat("completion", 50.0f);
    n->setFloat("angle", 90.0f);
    n->setFloat("feather", 0.0f);
    ImagePtr half = n->process(ctx, in);
    M1CHECK(half->pixel(10, 30).a < 1e-4f);
    M1CHECK(half->pixel(70, 30).a > 0.99f);

    // Feathered angled wipe matches GPU and scales cleanly across preview resolutions.
    n->setFloat("angle", 35.0f);
    n->setFloat("feather", 12.0f);
    checkGpuMatchesCpu(*n, ctx, in);
    checkHalfResInvariance("fx.transition.linear_wipe", [](Node& x) {
        x.setFloat("completion", 40.0f);
        x.setFloat("angle", 35.0f);
        x.setFloat("feather", 40.0f);
    });
}

M1TEST(fx_missing1_radial_wipe_cpu_gpu_and_preview) {
    auto n = NodeRegistry::instance().create("fx.transition.radial_wipe");
    M1CHECK(n != nullptr);
    const Image src = makeCard(80, 60);
    RenderContext ctx;
    ctx.width = 80;
    ctx.height = 60;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(src)};

    n->setVec2("center", {40.0f, 30.0f});
    n->setFloat("completion", 50.0f);
    n->setFloat("start_angle", 0.0f);
    n->setFloat("wipe", 0.0f);  // Clockwise: wipes right half (0..180 deg)
    n->setFloat("feather", 0.0f);
    ImagePtr cw = n->process(ctx, in);
    M1CHECK(cw->pixel(65, 30).a < 1e-4f);
    M1CHECK(cw->pixel(15, 30).a > 0.99f);

    n->setFloat("wipe", 1.0f);  // Counterclockwise: wipes left half
    ImagePtr ccw = n->process(ctx, in);
    M1CHECK(ccw->pixel(15, 30).a < 1e-4f);
    M1CHECK(ccw->pixel(65, 30).a > 0.99f);

    n->setFloat("wipe", 2.0f);  // Both: wipes top half symmetrically around 12 o'clock
    n->setFloat("feather", 8.0f);
    ImagePtr both = n->process(ctx, in);
    M1CHECK(both->pixel(40, 5).a < 0.1f);
    M1CHECK(both->pixel(40, 55).a > 0.9f);
    checkGpuMatchesCpu(*n, ctx, in);

    checkHalfResInvariance("fx.transition.radial_wipe", [](Node& x) {
        x.setFloat("completion", 35.0f);
        x.setFloat("start_angle", 20.0f);
        x.setFloat("feather", 30.0f);
    });
}

M1TEST(fx_missing1_basic_3d_cpu_gpu_and_preview) {
    auto n = NodeRegistry::instance().create("fx.perspective.basic_3d");
    M1CHECK(n != nullptr);
    const Image src = makeCard(80, 60);
    RenderContext ctx;
    ctx.width = 80;
    ctx.height = 60;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(src)};

    // Pushing plane away shrinks it so frame corners become transparent while center remains opaque.
    n->setFloat("distance", 60.0f);
    ImagePtr far = n->process(ctx, in);
    M1CHECK(far->pixel(1, 1).a < 1e-4f);
    M1CHECK(far->pixel(40, 30).a > 0.95f);

    // Swivel + tilt + specular highlight matches GPU.
    n->setFloat("swivel", 28.0f);
    n->setFloat("tilt", -18.0f);
    n->setFloat("distance", 15.0f);
    n->setFloat("specular", 0.0f);
    ImagePtr noSpec = n->process(ctx, in);
    n->setFloat("specular", 1.0f);
    ImagePtr withSpec = n->process(ctx, in);
    M1CHECK(ops::meanAbsDiff(*noSpec, *withSpec) > 1e-3f);
    checkGpuMatchesCpu(*n, ctx, in);

    // Wireframe mode draws visible lines and matches GPU.
    n->setFloat("wireframe", 1.0f);
    checkGpuMatchesCpu(*n, ctx, in);

    checkHalfResInvariance("fx.perspective.basic_3d", [](Node& x) {
        x.setFloat("swivel", 25.0f);
        x.setFloat("tilt", 15.0f);
        x.setFloat("distance", 20.0f);
        x.setFloat("specular", 1.0f);
    });
}

M1TEST(fx_missing1_track_matte_key_sequence_cpu_and_gpu) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("TMK", 80, 60, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    auto v2 = ed.addTrack(*seq, TrackType::Video).value();
    v2->muted = true;  // Premiere workflow: mute the matte track so only the matted V1 clip shows.

    // V1: solid red clip
    auto gRed = std::make_shared<NodeGraph>();
    auto sRed = NodeRegistry::instance().create("source.solid");
    sRed->setColor("color", Color(1.0f, 0.0f, 0.0f, 1.0f));
    gRed->setOutput(gRed->add(sRed));
    auto c1 = ed.addGeneratorClip(*seq, v1->id, gRed, Rational(0), Rational(2)).value();

    // V2: white circle on transparent background (center opaque, corners transparent)
    auto gMatte = std::make_shared<NodeGraph>();
    auto circ = NodeRegistry::instance().create("shape.circle");
    circ->setVec2("center", {40.0f, 30.0f});
    circ->setFloat("radius", 18.0f);
    circ->setColor("color", Color(1.0f, 1.0f, 1.0f, 1.0f));
    gMatte->setOutput(gMatte->add(circ));
    (void)ed.addGeneratorClip(*seq, v2->id, gMatte, Rational(0), Rational(2));

    auto fxR = ed.addEffect(*seq, c1->id, "fx.keying.track_matte_key");
    M1CHECK(fxR.ok());
    fxR.value()->setFloat("matte", 2.0f);  // Video 2
    fxR.value()->setFloat("composite_using", 0.0f);  // Matte Alpha

    Renderer r(*project);
    auto cpuAlpha = r.renderFrame(*seq, Rational(1, 2), {1.0f, RenderBackend::Cpu});
    M1CHECK(cpuAlpha.ok());
    if (cpuAlpha) {
        M1CHECK(cpuAlpha.value()->pixel(40, 30).r > 0.9f);
        M1CHECK(cpuAlpha.value()->pixel(2, 2).r < 0.05f);
    }
    if (gpu::defaultDevice()) {
        auto gpuAlpha = r.renderFrame(*seq, Rational(1, 2), {1.0f, RenderBackend::Gpu});
        M1CHECK(gpuAlpha.ok());
        if (cpuAlpha && gpuAlpha) M1CHECK(ops::meanAbsDiff(*cpuAlpha.value(), *gpuAlpha.value()) <= 2e-3f);
    }

    // Reverse + Matte Luma flips the matte: center becomes dark, corners become red.
    fxR.value()->setFloat("composite_using", 1.0f);
    fxR.value()->setFloat("reverse", 1.0f);
    r.cache().clear();
    auto cpuRev = r.renderFrame(*seq, Rational(1, 2), {1.0f, RenderBackend::Cpu});
    M1CHECK(cpuRev.ok());
    if (cpuRev) {
        M1CHECK(cpuRev.value()->pixel(40, 30).r < 0.05f);
        M1CHECK(cpuRev.value()->pixel(2, 2).r > 0.9f);
    }
    if (gpu::defaultDevice()) {
        r.cache().clear();
        auto gpuRev = r.renderFrame(*seq, Rational(1, 2), {1.0f, RenderBackend::Gpu});
        M1CHECK(gpuRev.ok());
        if (cpuRev && gpuRev) M1CHECK(ops::meanAbsDiff(*cpuRev.value(), *gpuRev.value()) <= 2e-3f);
    }
}

M1TEST(fx_missing1_film_dissolve_and_light_cuts_slash) {
    const Image a = ops::solid(80, 60, Color(0.9f, 0.1f, 0.1f, 1.0f));
    const Image b = ops::solid(80, 60, Color(0.1f, 0.2f, 0.9f, 1.0f));
    RenderContext ctx;
    ctx.width = 80;
    ctx.height = 60;
    std::vector<ConstImagePtr> in{std::make_shared<Image>(a), std::make_shared<Image>(b)};

    // Film Dissolve: linear-light mix with start/end/reverse
    auto fd = NodeRegistry::instance().create("transition.film_dissolve");
    M1CHECK(fd != nullptr);
    fd->setFloat("progress", 0.5f);
    ImagePtr mid = fd->process(ctx, in);
    M1CHECK(std::fabs(mid->pixel(40, 30).r - 0.5f) < 1e-3f);
    M1CHECK(std::fabs(mid->pixel(40, 30).b - 0.5f) < 1e-3f);
    checkGpuMatchesCpu(*fd, ctx, in);
    fd->setFloat("progress", 0.0f);
    fd->setFloat("reverse", 1.0f);
    M1CHECK(ops::meanAbsDiff(*fd->process(ctx, in), b) < 1e-5f);

    // Light Cuts Slash: pure A at 0, pure B at 1, amber slash glow at 0.5, CPU == GPU, preview invariant
    auto lcs = NodeRegistry::instance().create("transition.light_cuts_slash");
    M1CHECK(lcs != nullptr);
    lcs->setFloat("progress", 0.0f);
    M1CHECK(ops::meanAbsDiff(*lcs->process(ctx, in), a) < 1e-5f);
    lcs->setFloat("progress", 1.0f);
    M1CHECK(ops::meanAbsDiff(*lcs->process(ctx, in), b) < 1e-5f);
    lcs->setFloat("progress", 0.5f);
    ImagePtr slashMid = lcs->process(ctx, in);
    // Amber glow lifts red & green channels around the sweeping cut.
    M1CHECK(slashMid->pixel(40, 30).r > 0.5f);
    checkGpuMatchesCpu(*lcs, ctx, in);
    checkHalfResInvariance("transition.light_cuts_slash", [](Node& x) {
        x.setFloat("progress", 0.5f);
        x.setFloat("angle", 25.0f);
        x.setFloat("slash_count", 2.0f);
    }, true);
}

M1TEST(fx_missing1_posterize_time_quantizes_frame_rate) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("PT", 32, 24, FrameRate{Rational(24)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();

    // Animated solid whose red channel ramps linearly from 0 to 1 over 1 second.
    auto g = std::make_shared<NodeGraph>();
    auto solid = NodeRegistry::instance().create("source.solid");
    solid->param("color").c.setKeyframe(Rational(0), Color(0.0f, 0.0f, 0.0f, 1.0f));
    solid->param("color").c.setKeyframe(Rational(1), Color(1.0f, 0.0f, 0.0f, 1.0f));
    g->setOutput(g->add(solid));
    auto clip = ed.addGeneratorClip(*seq, v1->id, g, Rational(0), Rational(2)).value();

    auto pt = ed.addEffect(*seq, clip->id, "fx.time.posterize_time");
    M1CHECK(pt.ok());
    pt.value()->setFloat("frame_rate", 12.0f);  // Half of 24fps: holds every 2 frames

    Renderer r(*project);
    auto f0 = r.renderFrame(*seq, Rational(0, 24), {1.0f, RenderBackend::Cpu});
    auto f1 = r.renderFrame(*seq, Rational(1, 24), {1.0f, RenderBackend::Cpu});
    auto f2 = r.renderFrame(*seq, Rational(2, 24), {1.0f, RenderBackend::Cpu});
    M1CHECK(f0.ok() && f1.ok() && f2.ok());
    if (f0 && f1 && f2) {
        M1CHECK(ops::meanAbsDiff(*f0.value(), *f1.value()) < 1e-6f);
        M1CHECK(ops::meanAbsDiff(*f0.value(), *f2.value()) > 0.02f);
    }
    if (gpu::defaultDevice()) {
        auto g0 = r.renderFrame(*seq, Rational(0, 24), {1.0f, RenderBackend::Gpu});
        auto g1 = r.renderFrame(*seq, Rational(1, 24), {1.0f, RenderBackend::Gpu});
        auto g2 = r.renderFrame(*seq, Rational(2, 24), {1.0f, RenderBackend::Gpu});
        M1CHECK(g0.ok() && g1.ok() && g2.ok());
        if (g0 && g1 && g2) {
            M1CHECK(ops::meanAbsDiff(*g0.value(), *g1.value()) < 1e-4f);
            M1CHECK(ops::meanAbsDiff(*g0.value(), *g2.value()) > 0.02f);
        }
    }
}

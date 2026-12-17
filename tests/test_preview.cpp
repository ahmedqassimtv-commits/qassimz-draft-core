// Preview-resolution correctness: every effect, rendered at half the resolution, must look like its
// full-resolution result scaled down. This is what keeps the program monitor honest during playback.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define VTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define VCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

Image card(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.8f, 0.2f, 0.1f, 1), Color(0.1f, 0.3f, 0.9f, 1), false);
    ops::drawCircle(img, {w * 0.5f, h * 0.5f}, h * 0.3f, Color(1, 1, 0.3f, 1));
    ops::drawRect(img, {w * 0.1f, h * 0.15f}, {w * 0.2f, h * 0.5f}, Color(0.1f, 0.9f, 0.4f, 1));
    return img;
}

// Effects whose output is intentionally resolution dependent (per-pixel randomness, 3x3 kernels
// defined in output pixels). They still run; they're just not expected to match a downscale.
bool exempt(const std::string& type) {
    for (const char* k : {"noise", "grain", "sharpen", "emboss", "find_edges", "unsharp", "strobe", "mosaic", "posterize", "threshold"})
        if (type.find(k) != std::string::npos) return true;
    return false;
}

} // namespace

VTEST(every_effect_matches_its_full_res_result_at_half_res) {
    // Authoring space 1920x1080 (the default parameter values are written for it), rendered at 1/4 and 1/8.
    const Image hi = card(480, 270), lo = ops::resize(hi, 240, 135);
    int checked = 0, worstN = 0;
    double worst = 0;
    std::string worstType;
    for (const auto& e : NodeRegistry::instance().entries()) {
        if (e.type.rfind("source.", 0) == 0 || e.type == "source.external") continue;
        auto a = NodeRegistry::instance().create(e.type);
        auto b = NodeRegistry::instance().create(e.type);
        if (!a || !b) continue;
        if (e.kind == "transition") { a->setFloat("progress", 0.5f); b->setFloat("progress", 0.5f); }
        if (e.type == "fx.generate.text") { a->setString("text", "Draft 2027"); b->setString("text", "Draft 2027"); }
        RenderContext c1, c2;
        c1.width = c2.width = 1920;
        c1.height = c2.height = 1080;
        c1.time = c2.time = Rational(1, 2);
        c1.quality = 0.25f;
        c2.quality = 0.125f;
        const Image hi2 = ops::linearGradient(480, 270, Color(0.2f, 0.9f, 0.3f, 1), Color(0.9f, 0.9f, 0.1f, 1), true);
        const Image lo2 = ops::resize(hi2, 240, 135);
        std::vector<ConstImagePtr> in1{std::make_shared<Image>(hi)}, in2{std::make_shared<Image>(lo)};
        if (a->inputCount() >= 2) { in1.push_back(std::make_shared<Image>(hi2)); in2.push_back(std::make_shared<Image>(lo2)); }
        while (in1.size() < size_t(a->inputCount())) { in1.push_back(nullptr); in2.push_back(nullptr); }
        ImagePtr r1 = a->process(c1, in1), r2 = b->process(c2, in2);
        if (!r1 || !r2) continue;
        VCHECK(r1->width() == 480 && r1->height() == 270);
        VCHECK(r2->width() == 240 && r2->height() == 135);
        if (r2->width() != 240 || r1->width() != 480) { std::printf("  %s: wrong output size\n", e.type.c_str()); continue; }
        if (exempt(e.type)) continue;
        const double d = ops::meanAbsDiff(ops::resize(*r1, 240, 135), *r2);
        if (d > worst) { worst = d; worstType = e.type; }
        if (d >= 0.02) { std::printf("  %-36s differs at half res: %.4f\n", e.type.c_str(), d); ++worstN; }
        VCHECK(d < 0.02);
        ++checked;
    }
    std::printf("  %d effects checked at two resolutions, worst %.4f (%s)\n", checked, worst, worstType.c_str());
    VCHECK(checked > 50);
    (void)worstN;
}

VTEST(half_res_frame_matches_full_res_frame) {
    // A sequence with a generator title, a blurred and warped clip, a transition and motion.
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("Q", 1920, 1080, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    auto v2 = ed.addTrack(*seq, TrackType::Video).value();
    auto mk = [](const char* type) {
        auto g = std::make_shared<NodeGraph>();
        g->setOutput(g->add(NodeRegistry::instance().create(type)));
        return g;
    };
    auto bg = ed.addGeneratorClip(*seq, v1->id, mk("source.gradient"), Rational(0), Rational(4), "bg").value();
    MUST(ed.addEffect(*seq, bg->id, "filter.blur"));
    MUST(ed.addEffect(*seq, bg->id, "fx.distort.twirl"));
    auto g2 = std::make_shared<NodeGraph>();
    auto solid = g2->add(NodeRegistry::instance().create("source.solid"));
    auto circle = g2->add(NodeRegistry::instance().create("shape.circle"));
    auto glow = g2->add(NodeRegistry::instance().create("filter.glow"));
    MUST(g2->connect(solid, circle, 0));
    MUST(g2->connect(circle, glow, 0));
    g2->setOutput(glow);
    auto title = ed.addGeneratorClip(*seq, v2->id, g2, Rational(0), Rational(4), "title").value();
    (void)ed.modifyClip(*seq, title->id, "pip", [](Clip& c) {
        c.motion.scale.set({0.5f, 0.5f});
        c.motion.position.set({400, -200});
        c.motion.anchor.set({100, 50});
        c.motion.blend = BlendMode::Screen;
    });
    Renderer r(*project);
    auto full = r.renderFrame(*seq, Rational(1), {0.5f, RenderBackend::Cpu});
    auto half = r.renderFrame(*seq, Rational(1), {0.25f, RenderBackend::Cpu});
    VCHECK(full.ok() && half.ok());
    if (!full || !half) return;
    const double d = ops::meanAbsDiff(ops::resize(*full.value(), half.value()->width(), half.value()->height()), *half.value());
    std::printf("  sequence frame, 1/2 vs 1/4 resolution: mean diff %.4f\n", d);
    VCHECK(d < 0.02);
}

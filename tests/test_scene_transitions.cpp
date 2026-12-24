// The transitions of SceneTransitions.cpp: A alone at 0, B alone at 1, something else between; the graphics card shows what
// the processor shows; and a small preview shows what the full frame shows.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define TTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define TCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

ConstImagePtr shotA(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.85f, 0.25f, 0.1f, 1), Color(0.15f, 0.1f, 0.5f, 1), false);
    ops::drawCircle(img, {float(w) * 0.35f, float(h) * 0.45f}, float(h) * 0.25f, Color(0.95f, 0.9f, 0.2f, 1));
    return std::make_shared<Image>(std::move(img));
}
ConstImagePtr shotB(int w, int h) {
    Image img = ops::linearGradient(w, h, Color(0.1f, 0.5f, 0.3f, 1), Color(0.6f, 0.85f, 0.95f, 1), true);
    ops::drawCircle(img, {float(w) * 0.65f, float(h) * 0.6f}, float(h) * 0.2f, Color(0.1f, 0.1f, 0.15f, 1));
    return std::make_shared<Image>(std::move(img));
}

std::vector<NodeRegistry::Entry> mine() {
    // Those that came before have tests of their own.
    static const std::set<std::string> older{"transition.dissolve", "transition.wipe", "transition.dip_black", "transition.dip_white", "transition.additive_dissolve",
                                             "transition.cross_dissolve_gamma", "transition.film_dissolve", "transition.light_cuts_slash", "transition.push",
                                             "transition.slide", "transition.iris_round", "transition.barn_doors", "transition.cross_zoom", "transition.morph_cut"};
    std::vector<NodeRegistry::Entry> out;
    for (const auto& e : NodeRegistry::instance().entries())
        if (e.kind == "transition" && e.type.rfind("transition.", 0) == 0 && !older.contains(e.type)) out.push_back(e);
    return out;
}
ImagePtr shown(const std::string& type, float t, const ConstImagePtr& a, const ConstImagePtr& b) {
    auto n = NodeRegistry::instance().create(type);
    if (!n) return nullptr;
    n->setFloat("progress", t);
    RenderContext ctx;
    ctx.width = a->width();
    ctx.height = a->height();
    const std::vector<ConstImagePtr> in{a, b};
    return n->process(ctx, in);
}

}  // namespace

TTEST(scene_transitions_begin_with_one_shot_and_end_with_the_other) {
    const auto a = shotA(160, 90), b = shotB(160, 90);
    const auto all = mine();
    TCHECK(all.size() >= 80);
    std::set<std::string> names;
    for (const auto& e : all) {
        TCHECK(names.insert(e.displayName).second);  // no two carry one name
        const auto first = shown(e.type, 0, a, b), last = shown(e.type, 1, a, b), middle = shown(e.type, 0.5f, a, b);
        TCHECK(first && last && middle);
        if (!first || !last || !middle) continue;
        const float d0 = ops::meanAbsDiff(*first, *a), d1 = ops::meanAbsDiff(*last, *b);
        float m = 0;  // somewhere on the way it is neither
        for (const float t : {0.25f, 0.5f, 0.75f})
            if (const auto on = shown(e.type, t, a, b)) m = std::max(m, std::min(ops::meanAbsDiff(*on, *a), ops::meanAbsDiff(*on, *b)));
        if (d0 > 1e-3f || d1 > 1e-3f || m < 0.01f) std::printf("  %s: %.4f at the start, %.4f at the end, %.4f in the middle\n", e.type.c_str(), double(d0), double(d1), double(m));
        TCHECK(d0 <= 1e-3f);
        TCHECK(d1 <= 1e-3f);
        TCHECK(m >= 0.01f);
        bool sound = true;
        for (std::size_t i = 0; i < middle->pixelCount() * 4; ++i) sound = sound && std::isfinite(middle->data()[i]) && middle->data()[i] >= -1e-3f;
        if (!sound) std::printf("  %s: a value that is no colour\n", e.type.c_str());
        TCHECK(sound);
    }
    // A sheet of all of them, to be looked at: SCENE_SHEET=<file.png>
    if (const char* path = std::getenv("SCENE_SHEET")) {
        const auto pa = openMediaReader(std::getenv("SCENE_A")).value()->videoFrameAt(Time{}, 192, 108).value(), pb = openMediaReader(std::getenv("SCENE_B")).value()->videoFrameAt(Time{}, 192, 108).value();
        const int cols = 9, w = 192, h = 108, rows = (int(all.size()) * 3 + cols - 1) / cols;
        Image sheet(cols * w, rows * h, Color(0, 0, 0, 1));
        int k = 0;
        for (const auto& e : all)
            for (const float t : {0.3f, 0.5f, 0.7f}) {
                const auto on = shown(e.type, t, std::make_shared<Image>(ops::resize(*pa, w, h)), std::make_shared<Image>(ops::resize(*pb, w, h)));
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) sheet.setPixel(k % cols * w + x, k / cols * h + y, on->pixel(x, y));
                ++k;
            }
        TCHECK(writeImage(sheet, path).ok());
    }
}

TTEST(scene_transitions_are_the_same_on_the_graphics_card) {
    auto dev = gpu::defaultDevice();
    if (!dev) return;
    const auto a = shotA(160, 90), b = shotB(160, 90);
    const auto ta = dev->upload(*a), tb = dev->upload(*b);
    for (const auto& e : mine())
        for (const float t : {0.31f, 0.72f}) {
            auto n = NodeRegistry::instance().create(e.type);
            n->setFloat("progress", t);
            RenderContext ctx;
            ctx.width = 160;
            ctx.height = 90;
            const std::vector<gpu::Texture*> in{ta.get(), tb.get()};
            const auto got = n->processGpu(*dev, ctx, in);
            const auto want = shown(e.type, t, a, b);
            TCHECK(got && want);
            if (!got || !want) continue;
            const float d = ops::meanAbsDiff(*want, dev->download(*got));
            if (d > 2e-3f) std::printf("  %s at %.2f: %.5f apart\n", e.type.c_str(), double(t), double(d));
            TCHECK(d <= 2e-3f);
        }
}

TTEST(scene_transitions_look_the_same_in_a_small_preview) {
    const auto a = shotA(480, 270), b = shotB(480, 270);
    const auto sa = std::make_shared<Image>(ops::resize(*a, 240, 135)), sb = std::make_shared<Image>(ops::resize(*b, 240, 135));
    for (const auto& e : mine()) {
        const auto big = shown(e.type, 0.4f, a, b), small = shown(e.type, 0.4f, sa, sb);
        TCHECK(big && small);
        if (!big || !small) continue;
        const float d = ops::meanAbsDiff(ops::resize(*big, 240, 135), *small);
        if (d >= 0.02f) std::printf("  %s: %.4f\n", e.type.c_str(), double(d));
        TCHECK(d < 0.02f);
    }
}

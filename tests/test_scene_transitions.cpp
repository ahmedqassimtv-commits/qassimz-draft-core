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
    static const std::set<std::string> older{"transition.wipe", "transition.cross_dissolve_gamma", "transition.light_cuts_slash", "transition.morph_cut"};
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
        if (std::FILE* names = std::fopen((std::string(path) + ".txt").c_str(), "w")) {
            for (const auto& e : all) std::fprintf(names, "%s\n", e.type.c_str());
            std::fclose(names);
        }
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
            if (!n->supportsGpu()) continue;  // those that look for letters are done by the processor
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

// Letters come one after another, whole, and stand where they stood; the other way round they leave from the end.
TTEST(text_transitions_bring_the_letters_one_by_one) {
    const int w = 320, h = 120;
    auto none = std::make_shared<Image>(w, h);
    auto title = std::make_shared<Image>(w, h);
    const int at[6][2] = {{20, 20}, {60, 20}, {140, 20}, {20, 70}, {60, 70}, {100, 70}};  // two words and one, on two lines
    for (const auto& [x, y] : at)
        for (int j = 0; j < 30; ++j)
            for (int i = 0; i < 28; ++i) title->setPixel(x + i, y + j, Color(1, 1, 1, 1));
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 6; ++i) title->setPixel(30 + i, 12 + j, Color(1, 1, 1, 1));  // a dot over the first letter: part of its line
    const auto count = [&](const ImagePtr& m) {
        std::string s;
        for (const auto& [x, y] : at) s += m->pixel(x + 14, y + 15).a > 0.99f ? '1' : m->pixel(x + 14, y + 15).a > 0 ? '+' : '0';
        return s;
    };
    const auto with = [&](const char* type, float t, const ConstImagePtr& a, const ConstImagePtr& b, const std::vector<std::pair<const char*, float>>& set) {
        auto n = NodeRegistry::instance().create(type);
        n->setFloat("progress", t);
        for (const auto& [k, v] : set) n->setFloat(k, v);
        RenderContext ctx;
        ctx.width = w, ctx.height = h;
        const std::vector<ConstImagePtr> in{a, b};
        return n->process(ctx, in);
    };
    const char* typed = "transition.typewriter";
    TCHECK(count(with(typed, 0.5f, none, title, {{"cursor", 0}})) == "111000");
    TCHECK(count(with(typed, 0.5f, none, title, {{"cursor", 0}, {"reading", 1}})) == "111000");
    TCHECK(count(with(typed, 0.18f, none, title, {{"cursor", 0}, {"reading", 1}})) == "001000");  // from the right
    TCHECK(count(with(typed, 0.34f, none, title, {{"cursor", 0}, {"by", 1}})) == "110000");       // by words: two, one, three
    TCHECK(count(with(typed, 0.5f, title, none, {{"cursor", 0}})) == "111000");                    // taken back from the end
    TCHECK(with(typed, 0.5f, none, title, {})->pixel(21, 85).a > 0.99f);                           // the cursor waits where the fourth will be
    const char* anim = "transition.text_animator";
    TCHECK(count(with(anim, 0.5f, none, title, {{"overlap", 0}, {"style", 0}})) == "111000");
    TCHECK(count(with(anim, 0.5f, none, title, {{"overlap", 0}, {"style", 0}, {"order", 1}})) == "000111");
    for (int style = 0; style < 9; ++style) {
        TCHECK(ops::meanAbsDiff(*with(anim, 1, none, title, {{"style", float(style)}}), *title) < 1e-3f);
        TCHECK(ops::meanAbsDiff(*with(anim, 0, none, title, {{"style", float(style)}}), *none) < 1e-6f);
    }
    // Motion Tween: a small picture at the left goes to the large one at the right.
    auto small = std::make_shared<Image>(w, h), large = std::make_shared<Image>(w, h);
    for (int y = 10; y < 40; ++y) for (int x = 10; x < 60; ++x) small->setPixel(x, y, Color(1, 0, 0, 1));
    for (int y = 10; y < 110; ++y) for (int x = 200; x < 300; ++x) large->setPixel(x, y, Color(0, 0, 1, 1));
    const auto half = with("transition.motion_tween", 0.5f, small, large, {});
    TCHECK(half->pixel(142, 42).a > 0.99f && half->pixel(20, 20).a < 0.01f && half->pixel(280, 90).a < 0.01f);
}

// The most used have settings of their own, and each of them does something: on the processor as on the graphics card.
TTEST(scene_transitions_every_setting_of_the_most_used_shows) {
    const auto a = shotA(160, 90), b = shotB(160, 90);
    auto dev = gpu::defaultDevice();
    const auto ta = dev ? dev->upload(*a) : nullptr, tb = dev ? dev->upload(*b) : nullptr;
    RenderContext ctx;
    ctx.width = 160, ctx.height = 90;
    const std::vector<ConstImagePtr> in{a, b};
    for (const char* type : {"transition.dissolve", "transition.film_dissolve", "transition.additive_dissolve", "transition.dip_black", "transition.dip_color", "transition.push", "transition.slide",
                             "transition.split", "transition.cross_zoom", "transition.page_peel", "transition.flare", "transition.clock_wipe", "transition.spin_3d", "transition.flip_motion", "transition.light_leak", "transition.iris_round", "transition.barn_doors"}) {
        const auto rest = NodeRegistry::instance().create(type);
        for (const auto& [key, p] : rest->params()) {
            if (key == "progress") continue;
            float most = 0;
            std::vector<float> values{p.minValue, p.minValue + 0.3f * (p.maxValue - p.minValue), p.maxValue};
            if (p.type == Param::Type::Choice) {
                values.clear();
                for (std::size_t i = 0; i < p.choices.size(); ++i) values.push_back(float(i));
            }
            if (p.type == Param::Type::Color) values = {0.0f};
            for (const float v : values)
                for (const float t : {0.12f, 0.35f, 0.62f, 0.9f}) {
                    const auto set = [&](Node& n) {
                        n.setFloat("progress", t);
                        // What only shows together with another is turned on with it.
                        for (const auto& [k, with] : std::vector<std::pair<std::string, float>>{{"focus", 60}, {"blur", 40}, {"border", 30}, {"duo", 60}, {"kind", std::string(type) == "transition.flip_motion" ? 2.0f : 1.0f}, {"zoom", -40}, {"vertical", 0}, {"travels", 1}, {"count", 3}, {"between", 20}, {"turn_y", 150}, {"angle", 35}})
                            if (n.params().contains(k)) n.setFloat(k, with);
                    };
                    const auto one = NodeRegistry::instance().create(type), other = NodeRegistry::instance().create(type);
                    set(*one), set(*other);
                    if (key == "center_x" || key == "center_y" || key == "travels") one->setFloat("center_x", 30), other->setFloat("center_x", 30);
                    if (p.type == Param::Type::Color) other->setColor(key, Color(0.1f, 0.9f, 0.2f, 1));
                    else other->setFloat(key, v);
                    const auto x = one->process(ctx, in), y = other->process(ctx, in);
                    most = std::max(most, ops::meanAbsDiff(*x, *y));
                    if (dev && t == 0.35f) {
                        const std::vector<gpu::Texture*> on{ta.get(), tb.get()};
                        const float apart = ops::meanAbsDiff(*y, dev->download(*other->processGpu(*dev, ctx, on)));
                        if (apart > 2e-3f) std::printf("  %s %s %.2f: %.5f apart\n", type, key.c_str(), double(v), double(apart));
                        TCHECK(apart <= 2e-3f);
                    }
                }
            if (most < 1e-4f) std::printf("  %s: %s does nothing\n", type, key.c_str());
            TCHECK(most >= 1e-4f);
        }
    }
}

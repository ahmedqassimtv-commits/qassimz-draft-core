// Every effect, transition and generator there is, at the ends of every setting it has, on pictures of awkward sizes, and
// from several threads at once. The list is the registry's own, so an effect added tomorrow is in it.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ETEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ECHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

// Colour, detail, a hard edge and see-through parts: something for every effect to work on.
ConstImagePtr picture(int w, int h, int seed) {
    auto im = std::make_shared<Image>(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float a = (x + y * 3 + seed) % 11 == 0 ? 0.4f : 1.0f, u = float(x) / float(w), v = float(y) / float(h);
            im->setPixel(x, y, Color((0.1f + 0.8f * u) * a, (((x / 5 + y / 5 + seed) % 2) ? 0.7f : 0.15f) * a, (0.9f - 0.7f * v) * a, a));
        }
    return im;
}

RenderContext context(int w, int h, double seconds) {
    RenderContext c;
    c.width = w, c.height = h;
    c.time = Rational(int64_t(std::llround(seconds * 25)), 25);
    c.rate = FrameRate{Rational(25)};
    c.clipName = "Clip", c.sequenceName = "Sequence", c.mediaFileName = "clip.mov";
    c.externals["source"] = picture(w, h, 3);
    c.sequenceTime = c.mediaTime = c.time;
    return c;
}

bool finite(const Image& im) {
    const float* p = im.data();
    for (size_t i = 0; i < im.pixelCount() * 4; ++i)
        if (!std::isfinite(p[i])) return false;
    return true;
}

std::vector<ConstImagePtr> inputsFor(const Node& n, int w, int h) {
    std::vector<ConstImagePtr> in;
    for (int i = 0; i < n.inputCount(); ++i) in.push_back(picture(w, h, i * 7));
    return in;
}

// Both ends of a setting, as the panel's slider reaches them.
void put(Node& n, const std::string& key, bool high) {
    const Param& p = n.params().at(key);
    switch (p.type) {
    case Param::Type::Float: n.setFloat(key, high ? p.maxValue : p.minValue); break;
    case Param::Type::Choice: n.setFloat(key, high ? float(p.choices.size() - 1) : 0.0f); break;
    case Param::Type::Bool: n.setFloat(key, high ? 1.0f : 0.0f); break;
    default: break;
    }
}

// Empty when all is well, or what is wrong.
std::string problem(Node& n, int w, int h, double seconds, gpu::Device* dev) {
    const auto in = inputsFor(n, w, h);
    const RenderContext ctx = context(w, h, seconds);
    ImagePtr cpu;
    try {
        cpu = n.process(ctx, in);
    } catch (const std::exception& e) {
        return std::string("throws ") + e.what();
    }
    if (!cpu) return n.inputCount() == 0 ? "makes nothing" : "loses the picture";
    if (cpu->empty()) return "an empty picture";
    if (!finite(*cpu)) return "not a number in the picture";
    if (dev && n.supportsGpu()) try {
        std::vector<gpu::TexturePtr> held;
        std::vector<gpu::Texture*> given;
        for (const auto& i : in) held.push_back(dev->upload(*i)), given.push_back(held.back().get());
        if (const auto t = n.processGpu(*dev, ctx, given)) {
            const Image g = dev->download(*t);
            if (g.width() != cpu->width() || g.height() != cpu->height()) return "another size on the graphics card";
            if (!finite(g)) return "not a number on the graphics card";
            const float d = ops::meanAbsDiff(*cpu, g);
            if (d > 0.01f) return "the graphics card makes another picture (" + std::to_string(d) + ")";
        }
    } catch (const std::exception& e) {
        return std::string("the graphics card: ") + e.what();
    }
    return {};
}

} // namespace

ETEST(effects_hold_at_both_ends_of_every_setting) {
    const auto dev = gpu::defaultDevice();
    int bad = 0, cases = 0;
    const auto look = [&](Node& n, const std::string& what, int w, int h, double t) {
        ++cases;
        if (std::getenv("QD_TIME_EFFECTS")) std::printf("  at %s, %s, %dx%d\n", n.typeName().c_str(), what.c_str(), w, h);
        const std::string p = problem(n, w, h, t, dev.get());
        if (p.empty()) return;
        ++bad;
        std::printf("  %s, %s, %dx%d at %.1f s: %s\n", n.typeName().c_str(), what.c_str(), w, h, t, p.c_str());
    };
    for (const auto& e : NodeRegistry::instance().entries()) {
        for (const auto& [w, h] : {std::pair{40, 28}, std::pair{1, 1}, std::pair{3, 2}, std::pair{1, 40}, std::pair{40, 1}}) {
            const auto n = e.factory();
            look(*n, "as it comes", w, h, 0.4);
        }
        for (const bool high : {false, true}) {
            const auto all = e.factory();
            for (const auto& [key, p] : all->params()) put(*all, key, high);
            look(*all, high ? "everything at its most" : "everything at its least", 40, 28, 0.4);
            look(*all, high ? "everything at its most" : "everything at its least", 3, 2, 0.4);
            for (const auto& [key, p] : all->params()) {
                const auto one = e.factory();
                put(*one, key, high);
                look(*one, key + (high ? " at its most" : " at its least"), 40, 28, 0.4);
            }
        }
    }
    std::printf("  %d cases, %d wrong\n", cases, bad);
    ECHECK(cases > 1000);
    ECHECK(bad == 0);
}

ETEST(effects_give_the_same_picture_from_several_threads) {
    int bad = 0;
    for (const auto& e : NodeRegistry::instance().entries()) {
        const auto n = e.factory();
        const auto in = inputsFor(*n, 48, 32);
        const auto at = [&](int k) {
            RenderContext c = context(48, 32, 0.2 * k);
            c.quality = k % 2 ? 1.0f : 0.5f;
            const auto small = inputsFor(*n, c.outWidth(), c.outHeight());
            return n->process(c, small);
        };
        std::vector<ImagePtr> alone;
        for (int k = 0; k < 4; ++k) alone.push_back(at(k));
        std::atomic<int> wrong{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < 4; ++i) {
                    const int k = (i + t) % 4;
                    const auto got = at(k);
                    if (!got || !alone[size_t(k)]) { wrong += bool(got) != bool(alone[size_t(k)]); continue; }
                    if (ops::meanAbsDiff(*got, *alone[size_t(k)]) != 0.0f) ++wrong;
                }
            });
        for (auto& t : threads) t.join();
        if (wrong) ++bad, std::printf("  %s: %d of 16 pictures differ\n", e.type.c_str(), wrong.load());
    }
    ECHECK(bad == 0);
}

// Rolling credits, and letters far bigger than the frame: drawn only where the frame shows them, and there as the whole would be.
ETEST(text_bigger_than_the_frame_is_right_where_it_shows) {
    const auto words = [](const std::string& text, float size, float scale, float turn, Vec2 at, float blur) {
        auto n = NodeRegistry::instance().create("fx.generate.text");
        n->setString("text", text);
        n->setFloat("size", size), n->setFloat("scale", scale), n->setFloat("rotation", turn);
        n->setVec2("position", at);
        n->setFloat("stroke_width", 3), n->setFloat("shadow_blur", blur);
        n->setVec2("shadow_offset", Vec2(9, 7));
        return n;
    };
    std::string credits;
    for (int i = 0; i < 220; ++i) credits += "سطر رقم " + std::to_string(i) + " Line\n";
    // The same text through a frame tall enough to hold it is drawn whole; a window on it must match.
    const auto whole = words(credits, 40, 1, 0, Vec2(200, 6000), 12);
    const auto window = words(credits, 40, 1, 0, Vec2(200, 300), 12);
    const RenderContext tall = context(400, 12000, 0), wide = context(400, 600, 0);
    const std::vector<ConstImagePtr> none(1);
    const auto a = whole->process(tall, none), b = window->process(wide, none);
    ECHECK(a && b);
    double off = 0, ink = 0;
    for (int y = 0; y < 600; ++y)
        for (int x = 0; x < 400; ++x) {
            const Color p = a->pixel(x, y + 5700), q = b->pixel(x, y);
            off = std::max(off, double(std::abs(p.r - q.r) + std::abs(p.a - q.a)));
            ink += q.a;
        }
    std::printf("  credits: largest difference %.5f, ink %.0f\n", off, ink);
    ECHECK(ink > 1000);
    ECHECK(off < 0.002);
    // Off the frame altogether: nothing drawn, and the frame still comes back.
    const auto gone = words(credits, 40, 1, 0, Vec2(200, 60000), 12)->process(wide, none);
    ECHECK(gone && gone->pixel(200, 300).a == 0.0f);
    // Enormous, turned, and shown tiny: something is there, and it did not take gigabytes to make.
    const auto tiny = words(credits, 600, 0.02f, 30, Vec2(200, 300), 60)->process(wide, none);
    double some = 0;
    for (int y = 0; y < 600; ++y)
        for (int x = 0; x < 400; ++x) some += tiny->pixel(x, y).a;
    ECHECK(some > 100);
}

// Not a check: how long each takes on this computer. QD_TIME_EFFECTS=1 qd-tests effects_take
ETEST(effects_take_their_time) {
    const char* on = std::getenv("QD_TIME_EFFECTS");
    if (!on || on[0] != '1') return;
    const auto in = picture(1920, 1080, 0), in2 = picture(1920, 1080, 7);
    for (const auto& e : NodeRegistry::instance().entries()) {
        const auto n = e.factory();
        std::vector<ConstImagePtr> given;
        for (int i = 0; i < n->inputCount(); ++i) given.push_back(i ? in2 : in);
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < 2; ++i) (void)n->process(context(1920, 1080, 0.4 + i), given);
        std::printf("TIME %8.1f ms  %s %s\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / 2,
                    n->supportsGpu() ? "gpu" : "cpu", e.type.c_str());
    }
}

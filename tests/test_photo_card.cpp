// The graphics card's side of photo documents (engine/photo/Card): whatever it draws or filters must be what the
// processor makes of the same, to one step of 255. Run on any card, and on one drawn by the processor where there is none.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "qd/gpu/Gpu.h"
#include "qd/photo/Card.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"
#include "qd/photo/Filters.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define KTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define KCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
struct On {  // the card does everything it can, for as long as this lives
    bool ok = false;
    On() : ok(gpu::defaultDevice() != nullptr) {
        if (!ok) { std::printf("  (no graphics device - skipped)\n"); return; }
        card::setEveryJob(true);
        card::use(true);
    }
    ~On() { card::use(false); card::setEveryJob(false); }
    On(const On&) = delete;
    On& operator=(const On&) = delete;
};
std::vector<uint8_t> sample(int w, int h, uint32_t seed, bool holes) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    uint32_t n = seed;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            n = n * 1664525u + 1013904223u;
            uint8_t* p = px.data() + (static_cast<size_t>(y) * w + x) * 4;
            p[0] = static_cast<uint8_t>((x * 255 / w + (n >> 28)) & 255);
            p[1] = static_cast<uint8_t>((y * 255 / h + (n >> 27)) & 255);
            p[2] = static_cast<uint8_t>((x + y + static_cast<int>(seed) * 40) & 255);
            const float d = std::hypot(static_cast<float>(x - w / 2), static_cast<float>(y - h / 2)) / static_cast<float>(std::min(w, h) / 2);
            p[3] = holes ? static_cast<uint8_t>(std::clamp((1.1f - d) * 900, 0.0f, 255.0f)) : 255;
        }
    return px;
}
struct Apart { int most = 0; double part = 0; };  // how far two pictures are apart, and in how much of them by more than one
Apart apart(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    Apart r;
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        int d = std::abs(a[i] - b[i]);
        // A colour is divided by its cover to be written, so where there is next to none it is a rounding, seen by nobody.
        if (i % 4 != 3) d = (d * std::max(a[i | 3], b[i | 3]) + 127) / 255;
        r.most = std::max(r.most, d);
        n += d > 1;
    }
    r.part = static_cast<double>(n) / static_cast<double>(std::max<size_t>(1, a.size()));
    return r;
}
std::vector<uint8_t> drawn(const Document& d, double zoom) {
    // A document of its own, so that nothing of an earlier drawing is still there.
    Document fresh(d.state(), "Look");
    const View v{zoom, 11, 7, 700, 520, -1, 1};
    std::vector<uint8_t> out(static_cast<size_t>(v.width) * v.height * 4);
    fresh.draw(v, out.data());
    return out;
}
// The same document by the processor and by the card; says what differs.
bool alike(const Document& d, const char* what, double zoom = 1, double some = 0, bool byCard = true) {
    card::use(false);
    const auto plain = drawn(d, zoom);
    card::use(true);
    const long long before = card::done().flattened;
    const auto quick = drawn(d, zoom);
    const Apart a = apart(plain, quick);
    const bool asked = card::done().flattened > before == byCard, same = a.part <= some;
    if (!asked || !same) std::printf("  %s: %s, at most %d apart, %.5f%% by more than one\n", what, asked ? "drawn by the card" : "NOT drawn by the card", a.most, a.part * 100);
    return asked && same;
}
bool did(Document& d, const char* name, const std::string& args = "{}") { return run(d, name, *Json::parse(args)).ok(); }
Document layered(bool holes = true) {
    Document d(640, 480);
    const auto a = sample(640, 480, 1, false), b = sample(500, 400, 3, holes);
    d.addPixels("Below", {0, 0, 640, 480}, a.data());
    d.addPixels("Above", {63, 31, 500, 400}, b.data());
    return d;
}
}  // namespace

KTEST(photo_card_blends_as_the_processor_does) {
    const On on;
    if (!on.ok) return;
    for (int m = 0; m < static_cast<int>(Blend::PassThrough); ++m) {
        Document d = layered();
        KCHECK(d.change(d.active()->id, [&](Layer& l) { l.blend = static_cast<Blend>(m); l.opacity = 0.83f; l.fill = 0.71f; }).ok());
        // A tie in hard mix or in the pattern of dissolve may fall the other way.
        const bool ties = m == static_cast<int>(Blend::HardMix) || m == static_cast<int>(Blend::Dissolve);
        KCHECK(alike(d, ("blend " + std::to_string(m)).c_str(), 1, ties ? 0.0005 : 0));
    }
}

KTEST(photo_card_follows_the_tree) {
    const On on;
    if (!on.ok) return;
    // Every size at which small copies are read, and larger than life.
    for (const double zoom : {0.06, 0.13, 0.27, 0.5, 0.8, 1.7, 3.0}) KCHECK(alike(layered(), ("zoom " + std::to_string(zoom)).c_str(), zoom));
    {   // clipped, masked, in a group that passes through and in one that does not
        Document d = layered();
        const auto c = sample(640, 480, 9, false);
        d.addPixels("Clipped", {-20, 100, 640, 480}, c.data());
        KCHECK(did(d, "layer.set", R"({"clipped":true,"blend":"mul ","opacity":0.7})"));
        KCHECK(alike(d, "clipped"));
        KCHECK(d.change(d.state().layers[1].id, [](Layer& l) { l.clipsTogether = false; l.opacity = 0.6f; }).ok());
        KCHECK(alike(d, "clipped, each by itself"));
        KCHECK(did(d, "select.ellipse", R"({"x":100,"y":80,"w":380,"h":300,"feather":12})") && did(d, "mask.add", R"({"from":"selection"})") && did(d, "select.none"));
        KCHECK(d.change(d.active()->id, [](Layer& l) { l.mask->density = 0.8f; }).ok());
        KCHECK(alike(d, "masked"));
        KCHECK(d.select({d.state().layers[1].id, d.state().layers[2].id}).ok() && d.group().ok());
        KCHECK(alike(d, "in a group that passes through"));
        KCHECK(d.change(d.active()->id, [](Layer& l) { l.opacity = 0.5f; }).ok());
        KCHECK(alike(d, "faded"));
        KCHECK(d.change(d.active()->id, [](Layer& l) { l.blend = Blend::Overlay; }).ok());
        KCHECK(alike(d, "in a group of its own"));
    }
    for (const AdjustType& t : adjustmentTypes()) {
        Document d = layered();
        d.addAdjustment(t.id);
        Adjustment a = d.active()->adjust;
        for (size_t i = 0; i < t.values.size(); ++i) a.set(t.values[i].name, t.values[i].start + (t.values[i].max - t.values[i].start) * (i % 2 ? 0.2 : 0.35));
        if (t.id == "curves") a.points = {{0, 0}, {80, 40}, {180, 220}, {255, 255}};
        KCHECK(d.setAdjustment(d.active()->id, a).ok());
        // Those a table or a few numbers do not say are the processor's, and the card has to hand the picture back.
        const bool whole = d.active()->adjuster->way() <= Adjuster::Way::Map;
        KCHECK(alike(d, std::string(t.id).c_str(), 1, t.id == "threshold" ? 0.0005 : 0, whole));
    }
}

KTEST(photo_card_lays_every_effect) {
    const On on;
    if (!on.ok) return;
    const Json all = describeEffects();
    for (const Json& e : all.asArray()) {
        const std::string id = e.at("id").asString();
        for (const char* more : {R"("fill":1)", R"("fill":0.3)"}) {
            Document d = layered();
            KCHECK(did(d, "effect.set", R"({"effect":")" + id + "\"}") && did(d, "layer.set", std::string("{") + more + "}"));
            KCHECK(alike(d, id.c_str()));
        }
    }
}

KTEST(photo_card_keeps_up_with_changes) {
    const On on;
    if (!on.ok) return;
    // One document drawn again and again while it is worked on: what is on the card must never be an older layer.
    Document d = layered();
    const View v{1, 0, 0, 640, 480, -1, 1};
    std::vector<uint8_t> quick(640u * 480 * 4), plain(quick.size());
    const auto look = [&](const char* what) {
        d.draw(v, quick.data(), true);
        card::use(false);
        Document fresh(d.state(), "Look");
        fresh.draw(v, plain.data());
        card::use(true);
        const Apart a = apart(plain, quick);
        if (a.part > 0) std::printf("  after %s: at most %d apart, %.4f%%\n", what, a.most, a.part * 100);
        return a.part == 0;
    };
    KCHECK(look("nothing"));
    KCHECK(d.strokeBegin(Ink::Paint, Brush{}, {200, 20, 20, 255}, {100, 100}).ok());
    for (int i = 1; i < 6; ++i) { d.strokeTo({100.0f + static_cast<float>(i) * 60, 100.0f + static_cast<float>(i) * 40}); KCHECK(look("a dab")); }
    d.strokeEnd();
    d.commit("Brush");
    KCHECK(did(d, "layer.nudge", R"({"dx":17,"dy":-9})") && look("a nudge"));
    KCHECK(did(d, "history.undo") && look("undo"));
    KCHECK(did(d, "edit.fill", R"({"colour":"#00FF00"})") && look("a fill"));
    KCHECK(did(d, "layer.duplicate") && look("a copy") && did(d, "layer.delete") && look("no copy"));
}

KTEST(photo_card_filters_as_the_processor_does) {
    const On on;
    if (!on.ok) return;
    const auto px = sample(420, 330, 5, true);
    const Source in{{-10, 20, 420, 330}, px};
    const auto same = [&](const char* type, std::vector<std::pair<std::string, double>> numbers, std::vector<std::pair<std::string, std::string>> words = {}, double some = 0) {
        Filter f;
        f.type = type;
        for (auto& [k, n] : numbers) f.numbers[k] = n;
        for (auto& [k, w] : words) f.words[k] = w;
        const Rect r{0, 24, 390, 300};
        std::vector<uint8_t> plain(static_cast<size_t>(r.w) * r.h * 4), quick(plain.size());
        runFilter(f, in, r, plain);
        const Helper* h = helper();
        if (!h || !h->filter(f, in, r, quick)) { std::printf("  %s was refused\n", type); return false; }
        const Apart a = apart(plain, quick);
        if (a.part > some) std::printf("  %s: at most %d apart, %.4f%% by more than one\n", type, a.most, a.part * 100);
        return a.part <= some;
    };
    for (const double r : {3.0, 4.2, 9.5, 60.0}) KCHECK(same("gaussian", {{"radius", r}}));
    KCHECK(same("highPass", {{"radius", 7}}) && same("box", {{"radius", 1}}) && same("box", {{"radius", 45}}));
    KCHECK(same("motion", {{"angle", 33}, {"distance", 40}}));
    for (const char* m : {"spin", "zoom"}) for (const char* q : {"draft", "good", "best"}) KCHECK(same("radial", {{"amount", 30}}, {{"method", m}, {"quality", q}}, 0.0005));
    KCHECK(same("surface", {{"radius", 6}, {"threshold", 30}}) && same("smart", {{"radius", 5}, {"threshold", 20}}));
    KCHECK(same("halftone", {{"radius", 8}}, {}, 0.002));
    Filter none;
    none.type = "twirl";
    std::vector<uint8_t> out(400);
    KCHECK(!helper()->filter(none, in, {0, 24, 10, 10}, out));  // not one of its own: the processor's
}

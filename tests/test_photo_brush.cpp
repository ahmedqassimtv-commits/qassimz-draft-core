// Brushes: what every setting does to a stroke, and Photoshop's brush files there and back.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "qd/photo/Brush.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define BTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define BCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
using Px = std::array<uint8_t, 4>;
constexpr Colour kRed{200, 30, 30, 255}, kBlack{0, 0, 0, 255};
Document page(int w = 300, int h = 200, Px c = {255, 255, 255, 255}) {
    State s;
    s.width = w;
    s.height = h;
    Document d(std::move(s), "New");
    std::vector<uint8_t> px;
    for (int i = 0; i < w * h; ++i) px.insert(px.end(), c.begin(), c.end());
    d.addPixels("Paper", {0, 0, w, h}, px.data());
    return d;
}
Px at(const Document& d, int x, int y) { const auto v = d.flat({x, y, 1, 1}); return {v[0], v[1], v[2], v[3]}; }
bool near(Px a, Px b, int by = 2) { for (size_t i = 0; i < 4; ++i) if (std::abs(a[i] - b[i]) > by) return false; return true; }
void draw(Document& d, const Brush& b, const std::vector<std::pair<Point, Pen>>& way, Colour c = kBlack, Ink ink = Ink::Paint) {
    BCHECK(d.strokeBegin(ink, b, c, way.front().first, way.front().second).ok());
    for (size_t i = 1; i < way.size(); ++i) d.strokeTo(way[i].first, way[i].second);
    BCHECK(d.strokeEnd());
}
double ink(const Document& d, const Rect& r) {  // how much darker than white, summed
    double n = 0;
    const auto v = d.flat(r);
    for (size_t i = 0; i < v.size(); i += 4) n += (255 - v[i]) / 255.0;
    return n;
}
// The rows of a column that are painted: first and last.
std::pair<int, int> across(const Document& d, int x, int h) {
    int first = -1, last = -1;
    for (int y = 0; y < h; ++y) if (at(d, x, y)[0] < 128) { if (first < 0) first = y; last = y; }
    return {first, last};
}
BrushTipPtr bar() {  // twice as wide as high, dark on its left half only
    auto t = std::make_shared<BrushTip>(BrushTip{"test-bar", "Bar", 40, 20, {}});
    for (int y = 0; y < 20; ++y) for (int x = 0; x < 40; ++x) t->grey.push_back(x < 20 ? 255 : 0);
    keepTip(t);
    return tipOf("test-bar");
}
}  // namespace

BTEST(photo_brush_shape_follows_pressure_angle_and_direction) {
    {   // the pen's pressure is the size, down to the least
        Document d = page();
        Brush b{.size = 40, .hardness = 1};
        b.shapes = true;
        b.sizes = {.by = Sway::By::Pressure, .least = 0.25f};
        draw(d, b, {{{20, 100}, Pen(0)}, {{280, 100}, Pen(1)}});
        const auto thin = across(d, 24, 200), thick = across(d, 275, 200);
        BCHECK(thin.second - thin.first >= 8 && thin.second - thin.first <= 13);
        BCHECK(thick.second - thick.first >= 36 && thick.second - thick.first <= 41);
    }
    {   // a squeezed round tip, turned by 90 degrees: tall and thin
        Document d = page();
        draw(d, {.size = 60, .hardness = 1, .angle = 90, .roundness = 0.2f}, {{{150, 100}, {}}});
        BCHECK(at(d, 150, 74)[0] < 10 && at(d, 150, 126)[0] < 10 && at(d, 160, 100)[0] > 245 && at(d, 140, 100)[0] > 245);
    }
    {   // a tip made of a picture, as it is, flipped, and turned against the clock
        BCHECK(bar() != nullptr);
        Document d = page();
        draw(d, {.size = 40, .hardness = 1, .tip = "test-bar"}, {{{100, 100}, {}}});
        BCHECK(at(d, 88, 100)[0] < 10 && at(d, 112, 100)[0] > 245 && at(d, 88, 92)[0] < 10 && at(d, 88, 88)[0] > 245);
        Document f = page();
        draw(f, {.size = 40, .hardness = 1, .tip = "test-bar", .flipX = true}, {{{100, 100}, {}}});
        BCHECK(at(f, 88, 100)[0] > 245 && at(f, 112, 100)[0] < 10);
        Document t = page();
        draw(t, {.size = 40, .hardness = 1, .tip = "test-bar", .angle = 90}, {{{100, 100}, {}}});
        BCHECK(at(t, 100, 112)[0] < 10 && at(t, 100, 88)[0] > 245);  // its left side is now below
    }
    {   // looking along the way: drawn downwards, the bar's left side trails behind, above
        Document d = page();
        Brush b{.size = 40, .hardness = 1, .spacing = 5, .tip = "test-bar"};
        b.shapes = true;
        b.angles.by = Sway::By::Way;
        draw(d, b, {{{100, 60}, {}}, {{100, 80}, {}}});
        BCHECK(at(d, 100, 48)[0] < 10 && at(d, 100, 72)[0] > 245);
    }
    {   // fading out over a number of marks
        Document d = page();
        Brush b{.size = 30, .hardness = 1, .spacing = 0.5f};
        b.transfers = true;
        b.opacities = {.by = Sway::By::Fade, .steps = 10};
        draw(d, b, {{{20, 100}, {}}, {{280, 100}, {}}});
        BCHECK(at(d, 20, 100)[0] < 10 && at(d, 100, 100)[0] > 60 && at(d, 100, 100)[0] < 200 && at(d, 230, 100)[0] == 255);
    }
}

BTEST(photo_brush_scatter_texture_dual_and_edges) {
    {   // scattering spreads marks to the sides, not along; both ways does both
        Document d = page();
        Brush b{.size = 10, .hardness = 1, .spacing = 1};
        b.scatters = true;
        b.scatter.jitter = 4;
        b.count = 3;
        draw(d, b, {{{60, 100}, {}}, {{240, 100}, {}}});
        BCHECK(ink(d, {0, 0, 300, 80}) > 200 && ink(d, {0, 120, 300, 80}) > 200 && ink(d, {0, 0, 50, 200}) == 0);
        Document same = page();
        draw(same, b, {{{60, 100}, {}}, {{240, 100}, {}}});
        BCHECK(same.flat({0, 0, 300, 200}) == d.flat({0, 0, 300, 200}));  // the same hand makes the same marks
    }
    {   // a texture bites, and its depth says how far
        const auto with = [](float depth) {
            Document d = page();
            Brush b{.size = 80, .hardness = 1};
            b.textured = depth > 0;
            b.texture = "effectdraft-stripes";
            b.depth = depth;
            draw(d, b, {{{60, 100}, {}}, {{240, 100}, {}}});
            return ink(d, {60, 70, 180, 60});
        };
        const double none = with(0), half = with(0.5f), all = with(1);
        BCHECK(none == 180 * 60 && half < none * 0.85 && all < half * 0.85 && all > none * 0.2);
    }
    {   // the second tip of a dual brush lets the first through only where it has been
        Document d = page();
        Brush b{.size = 80, .hardness = 1};
        b.dual = true;
        b.second = {.size = 12, .spacing = 2};
        draw(d, b, {{{60, 100}, {}}, {{240, 100}, {}}});
        BCHECK(at(d, 60, 100)[0] < 10 && at(d, 72, 100)[0] > 245 && at(d, 84, 100)[0] < 10 && at(d, 60, 120)[0] > 245);
    }
    {   // wet edges: paint gathers at the rim
        Document d = page();
        draw(d, {.size = 100, .hardness = 0.3f, .wetEdges = true}, {{{150, 100}, {}}});
        int darkest = 255, where = 0;
        for (int x = 150; x < 200; ++x) if (at(d, x, 100)[0] < darkest) { darkest = at(d, x, 100)[0]; where = x; }
        BCHECK(where > 165 && at(d, 150, 100)[0] > darkest + 30);
    }
    {   // the pencil has no half-covered pixels
        Document d = page();
        draw(d, {.size = 21, .hardness = 1, .pencil = true}, {{{50, 50}, {}}, {{200, 137}, {}}});
        bool only = true;
        const auto v = d.flat({0, 0, 300, 200});
        for (size_t i = 0; i < v.size(); i += 4) only = only && (v[i] == 0 || v[i] == 255);
        BCHECK(only);
    }
}

BTEST(photo_brush_colours_modes_and_opacity) {
    {   // each mark a colour of its own, between the two
        Document d = page();
        Brush b{.size = 20, .hardness = 1, .spacing = 1.2f};
        b.colours = true;
        b.inks.jitter = 1;
        b.back = {0, 0, 255, 255};
        draw(d, b, {{{20, 100}, {}}, {{280, 100}, {}}}, {255, 0, 0, 255});
        int least = 255, most = 0;
        for (int x = 20; x < 280; x += 24) { const Px c = at(d, x, 100); least = std::min<int>(least, c[0]); most = std::max<int>(most, c[0]); BCHECK(std::abs(c[0] + c[2] - 255) < 4 && c[1] < 4); }
        BCHECK(least < 100 && most > 150);
    }
    {   // the paint's own mode, over what is there
        Document d = page(300, 200, {200, 100, 50, 255});
        draw(d, {.size = 40, .hardness = 1, .mode = Blend::Multiply}, {{{150, 100}, {}}}, {128, 128, 255, 255});
        BCHECK(near(at(d, 150, 100), {100, 50, 50, 255}));
        Document s = page(300, 200, {200, 100, 50, 255});
        draw(s, {.size = 40, .hardness = 1, .opacity = 0.5f, .mode = Blend::Screen}, {{{150, 100}, {}}}, {128, 128, 128, 255});
        BCHECK(near(at(s, 150, 100), {214, 139, 102, 255}, 3));
    }
    {   // behind and clear
        Document d = page();
        std::vector<uint8_t> px;
        for (int i = 0; i < 100 * 100; ++i) px.insert(px.end(), {0, 200, 0, static_cast<uint8_t>(i % 100 < 50 ? 255 : 0)});
        d.addPixels("Half", {0, 0, 100, 100}, px.data());
        draw(d, {.size = 40, .hardness = 1, .under = Brush::Under::Behind}, {{{50, 50}, {}}}, kRed);
        BCHECK(near(at(d, 40, 50), {0, 200, 0, 255}) && near(at(d, 60, 50), {200, 30, 30, 255}));
        draw(d, {.size = 20, .hardness = 1, .under = Brush::Under::Clear}, {{{40, 50}, {}}}, kRed);
        BCHECK(near(at(d, 40, 50), {255, 255, 255, 255}));
    }
    {   // holding still builds up only where the brush says so
        const auto held = [](bool on) {
            Document d = page();
            BCHECK(d.strokeBegin(Ink::Paint, {.size = 40, .hardness = 1, .flow = 0.1f, .buildUp = on}, kBlack, {100, 100}).ok());
            for (int i = 0; i < 10; ++i) d.strokeHold();
            d.strokeEnd();
            return at(d, 100, 100)[0];
        };
        BCHECK(held(false) == 229 && held(true) < 95);
    }
}

BTEST(photo_brush_smoothing_and_symmetry) {
    {   // corners are rounded, and the line still ends where the hand did
        Document d = page();
        draw(d, {.size = 6, .hardness = 1, .smooth = true}, {{{50, 150}, {}}, {{150, 50}, {}}, {{250, 150}, {}}});
        BCHECK(at(d, 150, 52)[0] == 255 && at(d, 250, 150)[0] < 10 && at(d, 50, 150)[0] < 10);
        Document sharp = page();
        draw(sharp, {.size = 6, .hardness = 1}, {{{50, 150}, {}}, {{150, 50}, {}}, {{250, 150}, {}}});
        BCHECK(sharp.flat({150, 51, 1, 1})[0] < 10);
    }
    {   // a shaking hand draws a straighter line the more it is smoothed
        const auto shake = [](float smoothing) {
            Document d = page();
            std::vector<std::pair<Point, Pen>> way;
            for (int i = 0; i <= 50; ++i) way.push_back({{20 + static_cast<float>(i) * 5, 100 + (i % 2 ? 6.0f : -6.0f)}, {}});
            draw(d, {.size = 3, .hardness = 1, .smooth = true, .smoothing = smoothing}, way);
            int top = 200, bottom = 0;
            for (int x = 120; x < 180; ++x) { const auto [a, b] = across(d, x, 200); top = std::min(top, a); bottom = std::max(bottom, b); }
            return bottom - top;
        };
        BCHECK(shake(0.6f) < shake(0) && shake(0.6f) <= 6);
    }
    {   // mirrored, and all the way round
        Document d = page(200, 200);
        Brush b{.size = 16, .hardness = 1, .fold = Brush::Fold::Both, .foldX = 100, .foldY = 100};
        draw(d, b, {{{60, 70}, {}}});
        BCHECK(at(d, 60, 70)[0] < 10 && at(d, 140, 70)[0] < 10 && at(d, 60, 130)[0] < 10 && at(d, 140, 130)[0] < 10 && at(d, 100, 100)[0] == 255);
        Document r = page(200, 200);
        b.fold = Brush::Fold::Radial;
        b.folds = 6;
        draw(r, b, {{{160, 100}, {}}});
        for (int i = 0; i < 6; ++i) BCHECK(at(r, static_cast<int>(100 + 60 * std::cos(i * 1.0471976)), static_cast<int>(100 + 60 * std::sin(i * 1.0471976)))[0] < 10);
        // A tip that is not even both ways is turned over in the mirror.
        Document m = page(200, 200);
        BCHECK(bar() != nullptr);
        draw(m, {.size = 40, .hardness = 1, .tip = "test-bar", .fold = Brush::Fold::Upright, .foldX = 100}, {{{50, 100}, {}}});
        BCHECK(at(m, 38, 100)[0] < 10 && at(m, 62, 100)[0] == 255 && at(m, 162, 100)[0] < 10 && at(m, 138, 100)[0] == 255);
    }
}

BTEST(photo_brush_presets_travel_as_json_and_as_abr) {
    const std::vector<BrushPreset> own = ownBrushes();
    BCHECK(own.size() > 20);
    for (const BrushPreset& p : own) {
        const Json j = brushToJson(p.brush);
        BCHECK(brushToJson(brushFromJson(j)).dump(0) == j.dump(0));
        const auto shown = strokePreview(p.brush, 160, 40);
        double n = 0;
        for (const uint8_t v : shown) n += v / 255.0;
        if (n < 60) std::printf("  \"%s\" shows next to nothing\n", p.name.c_str());
        BCHECK(n >= 60);
    }
    std::vector<std::string> notes;
    const std::vector<uint8_t> file = writeAbr(own);
    auto back = readAbr(file, &notes);
    BCHECK(back.ok() && back->size() == own.size() && notes.empty());
    if (!back) return;
    for (size_t i = 0; i < own.size(); ++i) {
        const BrushPreset &a = own[i], &b = (*back)[i];
        BCHECK(a.name == b.name && a.group == b.group && a.brush.tip == b.brush.tip && a.brush.shapes == b.brush.shapes && a.brush.textured == b.brush.textured && a.brush.mode == b.brush.mode && a.brush.wetEdges == b.brush.wetEdges);
        BCHECK(std::fabs(a.brush.size - b.brush.size) < 0.01f && std::fabs(a.brush.spacing - b.brush.spacing) < 0.001f && std::fabs(a.brush.scatter.jitter - b.brush.scatter.jitter) < 0.001f && std::fabs(a.brush.sizes.jitter - b.brush.sizes.jitter) < 0.001f);
    }
    // Cut short anywhere, or with a byte changed, it is refused or read, and never more than that.
    for (size_t n = 0; n < file.size(); n += 997) (void)readAbr(std::span(file).first(n));
    for (size_t n = 0; n < 4000; n += 3) { std::vector<uint8_t> bad = file; bad[(n * 7919) % bad.size()] ^= 0x5A; (void)readAbr(bad); }

    // The oldest kind: a round one and a small picture.
    std::vector<uint8_t> old{0, 1, 0, 2, 0, 1, 0, 0, 0, 14, 0, 0, 0, 0, 0, 25, 0, 40, 0, 50, 0, 30, 0, 100, 0, 2, 0, 0, 0, 39 - 2};
    old.insert(old.end(), {0, 0, 0, 0, 0, 25, 1, 0, 0, 0, 0, 0, 2, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 3, 0, 8, 0});
    old.insert(old.end(), {255, 0, 255, 0, 255, 0});
    old[29] = static_cast<uint8_t>(old.size() - 30);
    auto two = readAbr(old);
    BCHECK(two.ok() && two->size() == 2);
    if (two && two->size() == 2) {
        const Brush &round = (*two)[0].brush, &picture = (*two)[1].brush;
        BCHECK(round.size == 40 && round.roundness == 0.5f && round.angle == 30 && round.hardness == 1 && round.spacing == 0.25f);
        const BrushTipPtr t = tipOf(picture.tip);
        BCHECK(t && t->width == 3 && t->height == 2 && t->grey == std::vector<uint8_t>({255, 0, 255, 0, 255, 0}));
    }
}

BTEST(photo_brush_defined_from_a_picture) {
    Document d = page(120, 80);
    draw(d, {.size = 20, .hardness = 1}, {{{40, 40}, {}}, {{70, 40}, {}}});
    auto t = tipFrom(d, "Dash");
    BCHECK(t.ok() && (*t)->width >= 49 && (*t)->width <= 52 && (*t)->height >= 20 && (*t)->height <= 22);
    Document empty = page(50, 50);
    BCHECK(!tipFrom(empty, "Nothing").ok());
}

BTEST(photo_brush_tools_that_mend_and_carry) {
    const auto picture = [] {  // stripes of two greys that get lighter to the right, and a red spot
        Document d = page(200, 160);
        std::vector<uint8_t> px;
        for (int y = 0; y < 160; ++y)
            for (int x = 0; x < 200; ++x) {
                const auto v = static_cast<uint8_t>((y / 4 % 2 ? 60 : 110) + x / 2);
                const bool spot = std::hypot(x - 100, y - 80) < 8;
                px.insert(px.end(), {spot ? uint8_t{230} : v, spot ? uint8_t{20} : v, spot ? uint8_t{20} : v, 255});
            }
        d.addPixels("Stripes", {0, 0, 200, 160}, px.data());
        return d;
    };
    const auto mended = [&](const Document& d, int by) {
        const Document clean = picture();
        double worst = 0;
        int far = 0;
        for (int y = 66; y < 95; ++y)
            for (int x = 86; x < 115; ++x) { const int want = (y / 4 % 2 ? 60 : 110) + x / 2; const Px p = at(d, x, y); const double off = std::max({std::abs(p[0] - want), std::abs(p[1] - want), std::abs(p[2] - want)}); worst = std::max(worst, off); far += off > by; }
        if (far > 25) std::printf("  %d pixels are more than %d off, the worst %.0f\n", far, by, worst);
        return far <= 25;
    };
    {   // from a place that was chosen: the stripes go on, and the light is this place's, not that one's
        Document d = picture();
        BCHECK(d.strokeBegin(Ink::Heal, {.size = 26, .hardness = 1}, kBlack, {100, 80}, 1, {-50, 0}).ok() && d.strokeEnd());
        BCHECK(mended(d, 6));
    }
    for (const bool pieces : {true, false}) {  // and from one it finds itself
        Document d = picture();
        Brush b{.size = 26, .hardness = 1};
        b.pieces = pieces;
        BCHECK(d.strokeBegin(Ink::Spot, b, kBlack, {100, 80}).ok() && d.strokeEnd());
        BCHECK(mended(d, 8));
    }
    {   // the same for what is selected
        Document d = picture();
        BCHECK(run(d, "select.rectangle", *Json::parse(R"({"x":88,"y":68,"w":24,"h":24})")).ok() && run(d, "edit.patch", *Json::parse(R"({"dx":-48,"dy":0})")).ok());
        BCHECK(mended(d, 6));
        Document f = picture();
        BCHECK(run(f, "select.rectangle", *Json::parse(R"({"x":88,"y":68,"w":24,"h":24})")).ok() && run(f, "edit.fillLike", {}).ok());
        BCHECK(mended(f, 8));
        Document none = picture();
        BCHECK(!run(none, "edit.fillLike", {}).ok());
    }
    {   // a pattern, and the picture as it was
        Document d = page();
        BCHECK(!d.strokeBegin(Ink::Pattern, {.size = 40}, kBlack, {60, 60}).ok());
        Brush b{.size = 60, .hardness = 1};
        b.pattern = "effectdraft-checks";
        draw(d, b, {{{60, 60}, {}}}, kBlack, Ink::Pattern);
        BCHECK(at(d, 50, 50)[0] != at(d, 66, 50)[0]);
        Document h = picture();
        const auto was = h.flat({0, 0, 200, 160});
        draw(h, {.size = 300, .hardness = 1}, {{{100, 80}, {}}}, kRed);
        h.commit("Red");
        BCHECK(at(h, 10, 10)[0] == 200);
        BCHECK(run(h, "history.source", *Json::parse(R"({"step":0})")).ok());
        BCHECK(run(h, "history.source", *Json::parse(R"({"snapshot":7})")).ok() == false);
    }
    {   // smudged: red is drawn out over the white beside it
        Document d = page();
        std::vector<uint8_t> px;
        for (int i = 0; i < 50 * 50; ++i) px.insert(px.end(), {200, 0, 0, 255});
        d.addPixels("Red", {40, 70, 50, 50}, px.data());
        BCHECK(run(d, "layer.mergeDown", {}).ok());
        draw(d, {.size = 30, .hardness = 1, .opacity = 0.5f, .spacing = 0.05f}, {{{65, 95}, {}}, {{130, 95}, {}}}, kBlack, Ink::Smudge);
        BCHECK(at(d, 96, 95)[1] < 60 && at(d, 114, 95)[1] > 20 && at(d, 114, 95)[1] < 220 && at(d, 160, 95)[1] == 255);
        // The Mixer Brush lays the front colour, and takes on what it goes over.
        Document m = page();
        draw(m, {.size = 30, .hardness = 1, .spacing = 0.05f, .wet = 0, .load = 1}, {{{65, 95}, {}}, {{130, 95}, {}}}, kRed, Ink::Mix);
        BCHECK(near(at(m, 100, 95), {200, 30, 30, 255}, 4));
    }
    {   // only what is like the colour under the middle changes, or goes
        Document d = page(200, 100, {40, 90, 200, 255});
        std::vector<uint8_t> px;
        for (int i = 0; i < 100 * 100; ++i) px.insert(px.end(), {230, 200, 60, 255});
        d.addPixels("Half", {100, 0, 100, 100}, px.data());
        BCHECK(run(d, "layer.mergeDown", {}).ok());
        Document gone(d.state(), "Copy");
        draw(d, {.size = 80, .hardness = 1, .tolerance = 0.2f}, {{{80, 50}, {}}}, {220, 30, 30, 255}, Ink::Replace);
        BCHECK(at(d, 80, 50)[0] > at(d, 80, 50)[2] && near(at(d, 110, 50), {230, 200, 60, 255}));
        draw(gone, {.size = 80, .hardness = 1, .tolerance = 0.2f}, {{{80, 50}, {}}}, kBlack, Ink::Backdrop);
        BCHECK(at(gone, 80, 50)[3] == 0 && at(gone, 110, 50)[3] == 255);
        Document magic = page(200, 100, {40, 90, 200, 255});
        BCHECK(run(magic, "edit.eraseLike", *Json::parse(R"({"x":5,"y":5,"tolerance":10})")).ok() && at(magic, 150, 50)[3] == 0);
    }
    {   // red eyes
        Document d = page(300, 200, {200, 160, 140, 255});
        std::vector<uint8_t> px;
        for (int y = 0; y < 20; ++y) for (int x = 0; x < 20; ++x) px.insert(px.end(), {220, 40, 40, static_cast<uint8_t>(std::hypot(x - 9.5, y - 9.5) < 7 ? 255 : 0)});
        d.addPixels("Eye", {140, 90, 20, 20}, px.data());
        BCHECK(run(d, "layer.mergeDown", {}).ok() && run(d, "edit.redEye", *Json::parse(R"({"x":151,"y":101})")).ok());
        BCHECK(at(d, 150, 100)[0] < 60 && near(at(d, 120, 100), {200, 160, 140, 255}, 0) && !run(d, "edit.redEye", *Json::parse(R"({"x":20,"y":20})")).ok());
    }
}

// Photo documents (engine/photo): what a person does in FotoDraft and what must be true afterwards, through the same
// commands and C API the program and the web page use.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <zlib.h>

#include "qassimz/draft_photo.h"
#include "qd/core/SafeFile.h"
#include "qd/interop/Psd.h"
#include "qd/interop/PsdDescriptor.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Effects.h"
#include "qd/photo/EffectsPsd.h"
#include "qd/photo/Files.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
using Px = std::array<uint8_t, 4>;

Document page(int w, int h, Px c = {255, 255, 255, 255}) {
    State s;
    s.width = w;
    s.height = h;
    Layer l;
    l.name = "Background";
    auto px = std::make_shared<Raster>(4);
    if (c[3]) px->fill({0, 0, w, h}, c);
    l.pixels = std::move(px);
    s.layers.push_back(std::move(l));
    return Document(std::move(s), "New");
}
Px at(const Document& d, int x, int y) {
    const auto v = d.flat({x, y, 1, 1});
    return {v[0], v[1], v[2], v[3]};
}
bool near(const Px& a, const Px& b, int by = 1) {
    for (size_t i = 0; i < 4; ++i)
        if (std::abs(a[i] - b[i]) > by) return false;
    return true;
}
Result<void> go(Document& d, const char* name, const char* args = "{}") { return run(d, name, *Json::parse(args)); }
bool did(Document& d, const char* name, const char* args = "{}") { return go(d, name, args).ok(); }
std::string temp(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() / "qd-photo-test";
    std::filesystem::create_directories(dir);
    const auto u = (dir / name).u8string();
    return {u.begin(), u.end()};
}
constexpr Px kWhite{255, 255, 255, 255}, kRed{255, 0, 0, 255}, kBlue{0, 0, 255, 255};
} // namespace

PTEST(photo_raster_shares_until_it_is_written) {
    Raster a(4);
    a.fill({-300, -10, 900, 600}, kRed);
    PCHECK(a.inked() == (Rect{-300, -10, 900, 600}));
    Raster b = a;
    b.fill({0, 0, 1, 1}, kBlue);
    PCHECK(a.read({0, 0, 1, 1}) == std::vector<uint8_t>(kRed.begin(), kRed.end()));
    PCHECK(b.read({0, 0, 1, 1}) == std::vector<uint8_t>(kBlue.begin(), kBlue.end()));
    // The small copies follow a write.
    uint8_t row[4];
    PCHECK(b.readRow(0, 0, 1, row, 1) && row[2] == 64 && row[0] == 191);
    b.fill({0, 0, 2, 2}, kBlue);
    PCHECK(b.readRow(0, 0, 1, row, 1) && row[2] == 255 && row[0] == 0);
    b.fill({-300, -10, 900, 600}, Px{});
    b.prune();
    PCHECK(b.empty());
}

PTEST(photo_raster_packs_without_loss) {
    Raster a(4);
    std::vector<uint8_t> noise(300 * 280 * 4);
    uint32_t seed = 7;
    for (uint8_t& v : noise) { seed = seed * 1664525u + 1013904223u; v = static_cast<uint8_t>(seed >> 24); }
    a.write({-40, 200, 300, 280}, noise.data());
    const std::vector<uint8_t> bytes = pack(a);
    auto b = unpack(bytes);
    PCHECK(b.ok() && b->read({-40, 200, 300, 280}) == noise && b->tiles() == a.tiles());
    // Any cut, and any damage, is refused or read; never read past.
    for (size_t n = 0; n < bytes.size(); n += 997) PCHECK(!unpack(std::span(bytes).first(n)).ok());
    std::vector<uint8_t> bad = bytes;
    for (size_t i = 0; i < bad.size(); i += 13) bad[i] ^= 0x5A;
    PCHECK(!unpack(bad).ok());
}

PTEST(photo_undo_brings_back_the_same_picture) {
    Document d = page(400, 300);
    const auto before = d.flat(d.area());
    PCHECK(did(d, "layer.new"));
    PCHECK(d.strokeBegin(Ink::Paint, {.size = 40, .hardness = 1}, kRed, {50, 50}).ok());
    d.strokeTo({350, 250});
    PCHECK(d.strokeEnd());
    d.commit("Brush");
    const auto painted = d.flat(d.area());
    PCHECK(painted != before && near(at(d, 200, 150), kRed));
    PCHECK(d.undo() && d.undo() && d.flat(d.area()) == before);
    PCHECK(d.redo() && d.redo() && d.flat(d.area()) == painted);
    PCHECK(!d.redo());
    PCHECK(d.undo() && did(d, "layer.set", R"({"opacity":0.5})") && !d.redo());  // a new edit drops what was undone
    PCHECK(d.historyLabels().back() == "Opacity Change");
}

PTEST(photo_a_stroke_never_passes_its_opacity) {
    Document d = page(200, 200);
    PCHECK(did(d, "layer.new"));
    PCHECK(d.strokeBegin(Ink::Paint, {.size = 60, .hardness = 1, .opacity = 0.5f}, {0, 0, 0, 255}, {40, 100}).ok());
    for (int i = 0; i < 6; ++i) d.strokeTo({i % 2 ? 40.0f : 160.0f, 100});
    d.strokeEnd();
    PCHECK(near(at(d, 100, 100), {128, 128, 128, 255}));
}

PTEST(photo_a_stroke_stays_inside_the_selection) {
    Document d = page(200, 200);
    PCHECK(did(d, "select.rectangle", R"({"x":50,"y":50,"w":50,"h":100})"));
    PCHECK(d.strokeBegin(Ink::Paint, {.size = 80, .hardness = 1}, kRed, {20, 100}).ok());
    d.strokeTo({180, 100});
    d.strokeEnd();
    PCHECK(near(at(d, 51, 100), kRed) && near(at(d, 99, 100), kRed) && near(at(d, 49, 100), kWhite) && near(at(d, 100, 100), kWhite));
}

PTEST(photo_paint_goes_past_the_layers_edge) {
    Document d = page(100, 100);
    const uint8_t dot[4] = {0, 0, 0, 255};
    d.addPixels("dot", {50, 50, 1, 1}, dot);
    d.commit("dot");
    PCHECK(d.strokeBegin(Ink::Paint, {.size = 20, .hardness = 1}, kRed, {5, 5}).ok());
    d.strokeEnd();
    PCHECK(near(at(d, 5, 5), kRed) && near(at(d, 50, 50), {0, 0, 0, 255}));
}

PTEST(photo_eraser_clone_and_locked_transparency) {
    Document d = page(120, 60);
    PCHECK(did(d, "layer.new"));
    PCHECK(did(d, "select.rectangle", R"({"x":0,"y":0,"w":60,"h":60})") && did(d, "edit.fill", R"({"colour":"#FF0000"})") && did(d, "select.none"));
    PCHECK(d.strokeBegin(Ink::Clone, {.size = 20, .hardness = 1}, {}, {90, 30}, 1, {-60, 0}).ok());
    d.strokeEnd();
    PCHECK(near(at(d, 90, 30), kRed) && near(at(d, 110, 30), kWhite));
    PCHECK(d.strokeBegin(Ink::Erase, {.size = 20, .hardness = 1}, {}, {30, 30}).ok());
    d.strokeEnd();
    PCHECK(near(at(d, 30, 30), kWhite));
    d.commit("x");
    PCHECK(did(d, "layer.set", R"({"lockAlpha":true})") && did(d, "edit.fill", R"({"colour":"#0000FF"})"));
    PCHECK(near(at(d, 30, 30), kWhite) && near(at(d, 5, 5), kBlue));  // the hole stays a hole
}

PTEST(photo_selections_combine) {
    Document d = page(100, 100);
    PCHECK(did(d, "select.rectangle", R"({"x":10,"y":10,"w":40,"h":40})"));
    PCHECK(did(d, "select.rectangle", R"({"x":60,"y":10,"w":20,"h":20,"mode":"add"})"));
    PCHECK(d.selectionBox() == (Rect{10, 10, 70, 40}));
    PCHECK(did(d, "select.rectangle", R"({"x":10,"y":10,"w":40,"h":30,"mode":"subtract"})"));
    PCHECK(d.selectionBox() == (Rect{10, 10, 70, 40}));
    PCHECK(did(d, "select.rectangle", R"({"x":0,"y":0,"w":50,"h":100,"mode":"intersect"})"));
    PCHECK(d.selectionBox() == (Rect{10, 40, 40, 10}));
    PCHECK(did(d, "select.modify", R"({"how":"expand","amount":5})") && d.selectionBox() == (Rect{5, 35, 50, 20}));
    PCHECK(did(d, "select.modify", R"({"how":"contract","amount":5})") && d.selectionBox() == (Rect{10, 40, 40, 10}));
    PCHECK(did(d, "select.inverse"));
    PCHECK(d.selectionBox() == d.area() && d.state().selection->read({20, 45, 1, 1})[0] == 0);
    PCHECK(did(d, "select.none") && !d.state().selection && did(d, "select.again") && d.state().selection);
    PCHECK(!did(d, "select.path", R"({"points":[[1,1],[2,2]]})"));
    PCHECK(did(d, "select.rectangle", R"({"x":-50,"y":-50,"w":400,"h":400})") && d.selectionBox() == d.area());
}

PTEST(photo_magic_wand_stops_at_the_edge) {
    Document d = page(100, 100);
    PCHECK(did(d, "layer.new"));
    for (const char* r : {R"({"x":10,"y":10,"w":20,"h":20})", R"({"x":60,"y":60,"w":20,"h":20})"})
        PCHECK(did(d, "select.rectangle", r) && did(d, "edit.fill", R"({"colour":"#FF0000"})"));
    PCHECK(did(d, "select.similar", R"({"x":15,"y":15,"tolerance":10})") && d.selectionBox() == (Rect{10, 10, 20, 20}));
    PCHECK(did(d, "select.similar", R"({"x":15,"y":15,"tolerance":10,"contiguous":false})") && d.selectionBox() == (Rect{10, 10, 70, 70}));
}

PTEST(photo_adjustment_layers_change_only_what_is_below) {
    Document d = page(60, 60, {200, 100, 50, 255});
    PCHECK(did(d, "adjust.new", R"({"type":"invert"})"));
    PCHECK(near(at(d, 5, 5), {55, 155, 205, 255}));
    PCHECK(did(d, "layer.set", R"({"opacity":0.5})") && near(at(d, 5, 5), {128, 128, 128, 255}));
    PCHECK(did(d, "layer.set", R"({"visible":false})") && near(at(d, 5, 5), {200, 100, 50, 255}));
    // With something selected, the new one works there only.
    PCHECK(did(d, "select.rectangle", R"({"x":0,"y":0,"w":30,"h":60})") && did(d, "adjust.new", R"({"type":"threshold","level":128})"));
    PCHECK(near(at(d, 40, 5), {200, 100, 50, 255}) && at(d, 5, 5)[0] == at(d, 5, 5)[1]);
}

PTEST(photo_adjustments_do_nothing_at_rest) {
    for (const AdjustType& t : adjustmentTypes()) {
        const std::string id(t.id);
        if (id == "invert" || id == "posterize" || id == "threshold" || id == "bw" || id == "filter" || id == "gradientMap") continue;
        Adjustment a;
        a.type = id;
        a.points = {{0, 0}, {255, 255}};
        const Adjuster run(a);
        int off = 0;
        for (int i = 0; i < 4096; ++i) {
            const Px in{static_cast<uint8_t>(i * 7), static_cast<uint8_t>(i * 13), static_cast<uint8_t>(i * 29), 255};
            Px out = in;
            run.apply(out);
            off += !near(in, out);
        }
        PCHECK(off == 0);
    }
}

PTEST(photo_levels_and_curves_land_where_they_say) {
    Document d = page(4, 4, {64, 128, 192, 255});
    PCHECK(did(d, "image.adjust", R"({"type":"levels","black":64,"white":192})") && near(at(d, 1, 1), {0, 128, 255, 255}));
    Document c = page(4, 4, {64, 128, 192, 255});
    PCHECK(did(c, "image.adjust", R"({"type":"curves","points":[[0,255],[255,0]]})") && near(at(c, 1, 1), {191, 127, 63, 255}));
    PCHECK(!did(c, "image.adjust", R"({"type":"nothing"})"));
}

PTEST(photo_layers_group_move_and_merge) {
    Document d = page(100, 100);
    PCHECK(did(d, "layer.new", R"({"name":"A"})") && did(d, "select.rectangle", R"({"x":0,"y":0,"w":50,"h":50})") && did(d, "edit.fill", R"({"colour":"#FF0000"})"));
    PCHECK(did(d, "select.none") && did(d, "layer.new", R"({"name":"B"})"));
    const LayerId b = d.active()->id, a = d.state().layers[1].id;
    const auto flat = d.flat(d.area());
    PCHECK(d.select({a, b}).ok() && did(d, "layer.group"));
    PCHECK(d.state().layers.size() == 2 && d.active()->kind == Kind::Group && d.active()->children.size() == 2 && d.active()->children[0].id == a);
    PCHECK(d.flat(d.area()) == flat);
    const LayerId g = d.active()->id;
    PCHECK(!d.place(g, g, 0).ok());
    PCHECK(did(d, "layer.nudge", R"({"dx":20,"dy":10})") && near(at(d, 60, 55), kRed) && near(at(d, 5, 5), kWhite));
    PCHECK(d.bounds(g) == (Rect{20, 10, 50, 50}));
    PCHECK(d.place(a, 0, 3).ok() && d.state().layers.back().id == a && near(at(d, 60, 55), kRed));
    PCHECK(d.select({a}).ok() && did(d, "layer.back") && d.state().layers.front().id == a && near(at(d, 60, 55), kWhite));
    PCHECK(did(d, "layer.front") && !did(d, "layer.mergeDown"));  // below it is a group
    PCHECK(d.select({g}).ok() && did(d, "layer.ungroup") && d.state().layers.size() == 3);
    PCHECK(d.select({a}).ok() && did(d, "layer.mergeDown") && d.state().layers.size() == 2 && near(at(d, 60, 55), kRed));
    PCHECK(did(d, "layer.flatten") && d.layerCount() == 1 && near(at(d, 60, 55), kRed));
    PCHECK(!did(d, "layer.delete"));  // the last layer stays
}

PTEST(photo_a_command_that_fails_changes_nothing) {
    Document d = page(50, 50);
    PCHECK(did(d, "layer.new") && did(d, "layer.set", R"({"locked":true})"));
    const size_t steps = d.historyLabels().size();
    const std::string before = describe(d).dump();
    PCHECK(!did(d, "edit.fill", R"({"colour":"#FF0000"})") && !did(d, "layer.nudge", R"({"dx":5})") && !did(d, "layer.delete"));
    PCHECK(!did(d, "layer.set", R"({"id":999,"opacity":0.5})") && !did(d, "layer.set", R"({"blend":"nope"})") && !did(d, "no.such"));
    PCHECK(!did(d, "image.size", R"({"w":0,"h":10})") && !did(d, "text.set", R"({"text":"x"})"));
    PCHECK(d.historyLabels().size() == steps && describe(d).dump() == before);
}

PTEST(photo_live_changes_make_one_step) {
    Document d = page(20, 20);
    const size_t steps = d.historyLabels().size();
    for (const char* a : {R"({"opacity":0.9,"live":true})", R"({"opacity":0.6,"live":true})", R"({"opacity":0.5})"}) PCHECK(did(d, "layer.set", a));
    PCHECK(d.historyLabels().size() == steps + 1 && at(d, 5, 5)[3] == 128);
    PCHECK(d.undo() && at(d, 5, 5)[3] == 255);
}

PTEST(photo_masks_hide_apply_and_follow) {
    Document d = page(100, 100);
    PCHECK(did(d, "layer.new") && did(d, "edit.fill", R"({"colour":"#FF0000"})"));
    PCHECK(did(d, "select.rectangle", R"({"x":0,"y":0,"w":50,"h":100})") && did(d, "mask.add") && !d.state().selection && d.state().onMask);
    PCHECK(near(at(d, 10, 10), kRed) && near(at(d, 80, 10), kWhite));
    PCHECK(d.strokeBegin(Ink::Paint, {.size = 20, .hardness = 1}, {0, 0, 0, 255}, {10, 10}).ok());
    d.strokeEnd();
    d.commit("mask");
    PCHECK(near(at(d, 10, 10), kWhite));
    PCHECK(did(d, "layer.nudge", R"({"dx":30,"dy":0})") && near(at(d, 40, 10), kWhite) && near(at(d, 70, 50), kRed) && near(at(d, 20, 50), kWhite));
    const auto look = d.flat(d.area());
    PCHECK(did(d, "mask.apply") && !d.active()->mask && d.flat(d.area()) == look);
    PCHECK(!did(d, "mask.delete"));
}

PTEST(photo_whole_picture_turns_and_comes_back) {
    Document d = page(300, 200);
    PCHECK(did(d, "layer.new") && did(d, "select.rectangle", R"({"x":10,"y":20,"w":30,"h":40})") && did(d, "edit.fill", R"({"colour":"#FF0000"})") && did(d, "select.none"));
    PCHECK(did(d, "mask.add", R"({"from":"reveal"})"));
    const auto before = d.flat(d.area());
    PCHECK(did(d, "image.rotate") && d.width() == 200 && d.height() == 300 && near(at(d, 199 - 25, 15), kRed));
    for (int i = 0; i < 3; ++i) PCHECK(did(d, "image.rotate"));
    PCHECK(d.flat(d.area()) == before);
    PCHECK(did(d, "image.flip") && near(at(d, 299 - 15, 25), kRed) && did(d, "image.flip") && d.flat(d.area()) == before);
}

PTEST(photo_resizing_keeps_the_edges_solid) {
    Document d = page(1001, 667, {10, 200, 90, 255});
    PCHECK(did(d, "image.size", R"({"w":333,"h":222})"));
    const auto small = d.flat(d.area());
    int off = 0;
    for (size_t i = 0; i < small.size(); i += 4) off += !near({small[i], small[i + 1], small[i + 2], small[i + 3]}, {10, 200, 90, 255});
    PCHECK(off == 0);
    PCHECK(did(d, "image.size", R"({"w":900,"h":600})") && near(at(d, 0, 0), {10, 200, 90, 255}) && near(at(d, 899, 599), {10, 200, 90, 255}));
}

PTEST(photo_crop_keeps_what_is_outside_unless_told) {
    Document d = page(100, 100, kRed);
    PCHECK(did(d, "image.crop", R"({"x":20,"y":20,"w":50,"h":50})") && d.width() == 50);
    PCHECK(did(d, "layer.nudge", R"({"dx":20,"dy":0})") && near(at(d, 0, 5), kRed));  // the cropped part is still there
    PCHECK(d.undo() && did(d, "image.crop", R"({"x":0,"y":0,"w":40,"h":40,"delete":true})"));
    PCHECK(d.bounds(d.active()->id) == (Rect{0, 0, 40, 40}));
    PCHECK(did(d, "image.canvas", R"({"w":60,"h":60,"anchorX":0,"anchorY":0})") && at(d, 50, 50)[3] == 0 && near(at(d, 10, 10), kRed));
}

PTEST(photo_transform_starts_from_the_same_picture_every_time) {
    Document d = page(200, 200);
    PCHECK(did(d, "layer.new") && did(d, "select.rectangle", R"({"x":50,"y":50,"w":40,"h":40})") && did(d, "edit.fill", R"({"colour":"#FF0000"})") && did(d, "select.none"));
    const auto before = d.flat(d.area());
    PCHECK(d.transformBegin().ok());
    for (int i = 1; i < 40; ++i) PCHECK(d.transformTo(Affine::scale(1 + i / 40.0, 1)).ok());
    PCHECK(!go(d, "layer.new").ok());  // one thing at a time
    PCHECK(d.transformTo({}).ok() && d.flat(d.area()) == before);
    PCHECK(d.transformTo(Affine::scale(2, 2)).ok());
    d.transformEnd(true);
    PCHECK(d.bounds(d.active()->id) == (Rect{100, 100, 80, 80}));
    PCHECK(!d.transformTo({}).ok());
}

PTEST(photo_shapes_stay_shapes_when_scaled) {
    Document d = page(400, 400);
    PCHECK(did(d, "shape.new", R"({"shape":"ellipse","x":10,"y":10,"w":20,"h":20,"fillColour":"#FF0000"})"));
    PCHECK(d.transformBegin().ok() && d.transformTo(Affine::scale(10, 10)).ok());
    d.transformEnd(true);
    d.commit("t");
    // Drawn again at the new size: the edge is one pixel wide, not ten.
    int soft = 0;
    for (int x = 90; x < 130; ++x) { const int g = at(d, x, 200)[1]; soft += g > 3 && g < 252; }
    PCHECK(soft <= 2 && near(at(d, 200, 200), kRed));
    PCHECK(did(d, "shape.set", R"({"shape":"rectangle","strokeWidth":2,"stroke":"#0000FF"})") && near(at(d, 105, 105), kBlue));
    PCHECK(!d.strokeBegin(Ink::Paint, {}, {}, {1, 1}).ok() && did(d, "layer.rasterize") && d.strokeBegin(Ink::Paint, {}, {}, {1, 1}).ok());
}

PTEST(photo_view_agrees_with_the_picture) {
    Document d = page(700, 500, {30, 60, 90, 255});
    PCHECK(did(d, "layer.new") && did(d, "select.rectangle", R"({"x":100,"y":100,"w":300,"h":300})") && did(d, "edit.fill", R"({"colour":"#FF0000"})") && did(d, "select.none"));
    const auto flat = d.flat(d.area());
    std::vector<uint8_t> v(700 * 500 * 4);
    d.draw({1, 0, 0, 700, 500, -1, 1}, v.data());
    PCHECK(v == flat);
    // A stroke repaints what it touched and nothing is left over from before.
    PCHECK(d.strokeBegin(Ink::Paint, {.size = 90}, kBlue, {250, 250}).ok());
    d.strokeTo({600, 400});
    d.strokeEnd();
    for (const double zoom : {1.0, 0.5, 0.3, 0.1, 4.0}) {
        std::vector<uint8_t> warm(700 * 500 * 4), cold(warm.size());
        d.draw({zoom, 11, 7, 700, 500, -1, 1}, warm.data());
        PCHECK(d.strokeBegin(Ink::Paint, {.size = 60}, {9, 9, 9, 255}, {300, 200}).ok());
        d.strokeTo({310, 260});
        d.strokeEnd();
        d.draw({zoom, 11, 7, 700, 500, -1, 1}, warm.data());
        Document fresh(d.state(), "copy");
        fresh.draw({zoom, 11, 7, 700, 500, -1, 1}, cold.data());
        PCHECK(warm == cold);
    }
    d.draw({4, -1000, -1000, 700, 500, 0, 1}, v.data());
    PCHECK(v[3] == 255);
}

PTEST(photo_tree_survives_the_trip_to_json) {
    Document d = page(120, 90);
    PCHECK(did(d, "layer.new", R"({"name":"طبقة"})") && did(d, "edit.gradient", R"({"x0":0,"y0":0,"x1":120,"y1":0,"from":"#FF0000","to":"#0000FF"})"));
    PCHECK(did(d, "layer.set", R"({"blend":"mul ","opacity":0.7,"fill":0.5,"clipped":true})") && did(d, "mask.add", R"({"from":"hide"})") && did(d, "layer.group"));
    PCHECK(did(d, "adjust.new", R"({"type":"curves","points":[[0,20],[128,100],[255,240]]})") && did(d, "shape.new", R"({"x":5,"y":5,"w":50,"h":20,"radius":6,"fillColour":"#00FF0080"})"));
    std::vector<std::shared_ptr<const Raster>> rasters;
    auto j = Json::parse(treeToJson(d.state(), rasters).dump());
    PCHECK(j.ok());
    auto s = treeFromJson(*j, rasters);
    PCHECK(s.ok());
    Document e(std::move(*s), "Open");
    PCHECK(e.flat(e.area()) == d.flat(d.area()) && e.layerCount() == d.layerCount());
    PCHECK(!treeFromJson(Json::object(), rasters).ok());
    rasters.clear();
    PCHECK(!treeFromJson(*j, rasters).ok());
}

PTEST(photo_files_keep_layers) {
    Document d = page(160, 120, {240, 240, 240, 255});
    PCHECK(did(d, "layer.new", R"({"name":"سماء"})") && did(d, "select.ellipse", R"({"x":20,"y":10,"w":90,"h":80})") && did(d, "edit.fill", R"({"colour":"#2266CC"})"));
    PCHECK(did(d, "mask.add") && did(d, "layer.set", R"({"blend":"mul ","opacity":0.8,"fill":0.6})"));
    PCHECK(did(d, "layer.new", R"({"name":"clip"})") && did(d, "edit.fill", R"({"colour":"#FFCC00"})") && did(d, "layer.set", R"({"clipped":true,"opacity":0.4})"));
    const LayerId top = d.active()->id, sky = d.state().layers[1].id;
    PCHECK(d.select({sky, top}).ok() && did(d, "layer.group") && did(d, "layer.set", R"({"name":"مجموعة","opacity":0.9,"open":false})"));
    PCHECK(did(d, "adjust.new", R"({"type":"levels","black":10,"white":230,"gamma":1.2})"));
    const auto look = d.flat(d.area());
    for (const char* name : {"وثيقة.ftd", "وثيقة.psd"}) {
        const std::string path = temp(name);
        auto saved = saveFile(d, path);
        PCHECK(saved.ok() && saved->empty());
        auto back = openFile(path);
        PCHECK(back.ok() && back->notes.empty());
        if (!back) continue;
        Document e(std::move(back->state), "Open");
        PCHECK(e.layerCount() == d.layerCount() && e.state().layers.size() == 3 && e.state().layers[1].name == "مجموعة" && e.state().layers[1].children.size() == 2);
        const auto seen = e.flat(e.area());
        int off = 0;
        for (size_t i = 0; i < seen.size(); ++i) off += std::abs(seen[i] - look[i]) > 1;
        PCHECK(off == 0);
    }
    PCHECK(!openFile(temp("not-here.psd")).ok() && !saveFile(d, temp("x.psb")).ok());
}

PTEST(photo_what_is_drawn_again_is_what_a_whole_drawing_gives) {
    // Strokes near edges of tiles and of the picture, at sizes that read small copies, between pixels and as squares.
    Document d = page(900, 700, {120, 160, 90, 255});
    PCHECK(did(d, "layer.new") && did(d, "layer.set", R"({"opacity":0.8,"blend":"mul "})") && did(d, "effect.set", R"({"effect":"dropShadow","distance":9,"size":7})"));
    PCHECK(did(d, "layer.nudge", R"({"dx":-13,"dy":7})"));
    int parts = 0;
    for (const View& v : {View{1, 0, 0, 640, 420}, View{1, -201, -133, 640, 420}, View{0.37, 20.5, 11, 400, 300}, View{0.11, 3, 2, 160, 120}, View{1.4, -300, -250.25, 640, 420}, View{3, -900, -700, 640, 420}, View{1, -30, -20, 640, 420, 3}}) {
        std::vector<uint8_t> kept(static_cast<size_t>(v.width) * v.height * 4), whole(kept.size());
        d.draw(v, kept.data());
        PCHECK(d.draw(v, kept.data(), true).empty());  // nothing changed
        const auto same = [&] {
            const Rect r = d.draw(v, kept.data(), true);
            parts += !r.empty() && r.w * r.h < v.width * v.height;
            Document fresh(d.state(), "copy");
            fresh.draw(v, whole.data());
            return kept == whole;
        };
        PCHECK(d.strokeBegin(Ink::Paint, {.size = 37, .hardness = 0.3f, .opacity = 0.7f}, kRed, {250, 250}).ok() && same());
        for (const Point p : {Point{262, 259}, Point{300, 330}, Point{520, 505}, Point{899, 690}, Point{-20, 300}}) { d.strokeTo(p); PCHECK(same()); }
        PCHECK(d.strokeEnd());
        d.commit("Brush");
        PCHECK(same() && did(d, "select.rectangle", R"({"x":100,"y":80,"w":300,"h":300})") && same());
        PCHECK(d.undo() && same() && d.undo() && same());
        // Another view in between: what was kept is not what the document last drew.
        d.draw({v.zoom, v.x + 1, v.y, v.width, v.height}, whole.data());
        PCHECK(same());
    }
    PCHECK(parts > 20);
}

namespace {
std::vector<uint8_t> noiseOf(size_t n, uint32_t seed) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; ++i) { seed = seed * 1664525u + 1013904223u; v[i] = i / 700 % 3 ? static_cast<uint8_t>(seed >> 24) : uint8_t{77}; }  // runs and none
    return v;
}
} // namespace

PTEST(photo_psd_keeps_every_byte_across_bands) {
    // Taller than one band of rows, with colour under clear pixels and a mask: nothing may be rounded on the way.
    constexpr int w = 301, h = 700;
    std::vector<uint8_t> px = noiseOf(size_t{w} * h * 4, 5);
    px[3] = 255;  // so the layer begins at its corner
    px[px.size() - 1] = 255;
    Document d = page(320, 720);
    PCHECK(d.addPixels("noise", {-7, 11, w, h}, px.data()) != 0);
    PCHECK(did(d, "select.ellipse", R"({"x":20,"y":10,"w":250,"h":640})") && did(d, "mask.add"));
    const std::string path = temp("bands.psd");
    PCHECK(saveFile(d, path).ok());
    auto back = openFile(path);
    PCHECK(back.ok());
    if (!back) return;
    const Layer &was = d.state().layers.back(), &is = back->state.layers.back();
    const auto of = [](const Layer& l) { return l.pixels->read({-7 - l.x, 11 - l.y, w, h}); };
    PCHECK(of(is) == of(was) && of(is) == px);
    const auto maskOf = [](const LayerMask& m) { return m.grey->read({-m.x, -m.y, 320, 720}); };
    PCHECK(is.mask && was.mask && maskOf(*is.mask) == maskOf(*was.mask));
    Document e(std::move(back->state), "Open");
    PCHECK(e.flat(e.area()) == d.flat(d.area()));
}

PTEST(photo_psd_is_the_same_file_however_little_is_held) {
    psd::Document doc;
    doc.width = 200;
    doc.height = 600;
    const std::vector<uint8_t> px = noiseOf(size_t{200} * 600 * 4, 9);
    const psd::Rows rows = [&](int y, int n, uint8_t* out) { std::copy_n(px.data() + size_t(y) * 800, size_t(n) * 800, out); return true; };
    psd::Layer l;
    l.name = "a";
    l.width = 200;
    l.height = 600;
    l.rows = rows;
    doc.layers = {l, l};
    doc.compositeRows = rows;
    const auto bytes = [](const std::string& p) { std::ifstream f(pathFromUtf8(p), std::ios::binary); return std::vector<char>(std::istreambuf_iterator<char>(f), {}); };
    PCHECK(psd::save(temp("held.psd"), doc).ok() && psd::save(temp("some.psd"), doc, 90000).ok() && psd::save(temp("none.psd"), doc, 0).ok());
    PCHECK(bytes(temp("held.psd")).size() > 100000 && bytes(temp("held.psd")) == bytes(temp("none.psd")) && bytes(temp("held.psd")) == bytes(temp("some.psd")));
    // A layer that cannot be read leaves the file that was there.
    doc.layers[1].rows = [](int, int, uint8_t*) { return false; };
    PCHECK(!psd::save(temp("held.psd"), doc).ok() && bytes(temp("held.psd")) == bytes(temp("none.psd")));
}

PTEST(photo_psd_reads_every_compression_and_refuses_a_cut_one) {
    constexpr int w = 130, h = 300;
    const std::vector<uint8_t> px = noiseOf(size_t{w} * h * 3, 3);
    for (const bool psb : {false, true})
        for (const int depth : {8, 16})
            for (int how = 0; how < 4; ++how) {
                std::vector<uint8_t> b;
                const auto put = [&](uint64_t v, int bytes) { for (int s = bytes * 8 - 8; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(v >> s)); };
                const auto word = [&](const char* s) { while (*s) b.push_back(static_cast<uint8_t>(*s++)); };
                const int wide = psb ? 8 : 4;
                std::vector<std::vector<uint8_t>> channels;
                for (int c = 0; c < 3; ++c) {
                    std::vector<uint8_t> raw;
                    for (int y = 0; y < h; ++y) {
                        int last = 0;
                        for (int x = 0; x < w; ++x) {
                            int v = px[static_cast<size_t>((y * w + x) * 3 + c)];
                            if (depth == 16) v = v << 8 | (x & 255);
                            const int step = how == 3 && x ? v - last : v;
                            last = v;
                            if (depth == 16) raw.push_back(static_cast<uint8_t>(step >> 8));
                            raw.push_back(static_cast<uint8_t>(step));
                        }
                    }
                    std::vector<uint8_t> out{0, static_cast<uint8_t>(how)};
                    if (how == 0) out.insert(out.end(), raw.begin(), raw.end());
                    if (how == 1) {  // every row as runs that are not repeated, after the sizes
                        const size_t row = raw.size() / h, packed = row + (row + 127) / 128;
                        for (int y = 0; y < h; ++y) { if (psb) { out.push_back(0); out.push_back(0); } out.push_back(static_cast<uint8_t>(packed >> 8)); out.push_back(static_cast<uint8_t>(packed)); }
                        for (int y = 0; y < h; ++y)
                            for (size_t x = 0; x < row; x += 128) {
                                const size_t n = std::min<size_t>(128, row - x);
                                out.push_back(static_cast<uint8_t>(n - 1));
                                out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(y * row + x), raw.begin() + static_cast<std::ptrdiff_t>(y * row + x + n));
                            }
                    }
                    if (how >= 2) {
                        uLongf n = compressBound(static_cast<uLong>(raw.size()));
                        out.resize(2 + n);
                        PCHECK(compress(out.data() + 2, &n, raw.data(), static_cast<uLong>(raw.size())) == Z_OK);
                        out.resize(2 + n);
                    }
                    channels.push_back(std::move(out));
                }
                word("8BPS"); put(psb ? 2 : 1, 2); put(0, 6); put(3, 2); put(h, 4); put(w, 4); put(static_cast<uint64_t>(depth), 2); put(3, 2); put(0, 4); put(0, 4);
                const size_t record = 2 + 16 + 2 + 3 * (2 + static_cast<size_t>(wide)) + 16 + 12;
                size_t data = 0;
                for (const auto& c : channels) data += c.size();
                put(record + data + static_cast<size_t>(wide), wide); put(record + data, wide); put(1, 2);
                put(0, 4); put(0, 4); put(h, 4); put(w, 4); put(3, 2);
                for (size_t c = 0; c < 3; ++c) { put(c, 2); put(channels[c].size(), wide); }
                word("8BIMnorm"); put(255, 1); put(0, 3); put(12, 4); put(0, 4); put(0, 4); put(0, 4);
                for (const auto& c : channels) b.insert(b.end(), c.begin(), c.end());
                const std::string path = temp("made.psd");
                const auto write = [&](size_t n) { std::ofstream f(pathFromUtf8(path), std::ios::binary); f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(n)); };
                write(b.size());
                auto r = openFile(path);
                PCHECK(r.ok() && r->state.layers.size() == 1);
                if (!r || r->state.layers.empty()) continue;
                const std::vector<uint8_t> got = r->state.layers[0].pixels->read({0, 0, w, h});
                bool same = true;
                for (size_t i = 0; i < size_t{w} * h; ++i) same = same && got[i * 4] == px[i * 3] && got[i * 4 + 1] == px[i * 3 + 1] && got[i * 4 + 2] == px[i * 3 + 2] && got[i * 4 + 3] == 255;
                PCHECK(same);
                // A zip's last bytes are its checksum: without them the picture is still whole.
                for (const size_t cut : {size_t{how < 2 ? 1u : 60u}, size_t{500}, data / 2, data - 1}) { write(b.size() - cut); PCHECK(!openFile(path).ok()); }
            }
}

PTEST(photo_a_picture_put_on_a_layer_shows_only_where_the_layer_is) {
    Document d = page(200, 150);
    PCHECK(did(d, "shape.new", R"({"shape":"ellipse","x":50,"y":40,"w":80,"h":60})"));
    const LayerId shape = d.active()->id;
    const std::vector<uint8_t> red = [] { std::vector<uint8_t> v; for (int i = 0; i < 200 * 150; ++i) v.insert(v.end(), {255, 0, 0, 255}); return v; }();
    const std::vector<uint8_t> blue = [] { std::vector<uint8_t> v; for (int i = 0; i < 20 * 20; ++i) v.insert(v.end(), {0, 0, 255, 255}); return v; }();
    PCHECK(d.addOnto(shape, "photo", {0, 0, 200, 150}, red.data()) == d.active()->id);
    PCHECK(d.active()->clipped && near(at(d, 90, 70), kRed) && near(at(d, 10, 10), kWhite) && near(at(d, 52, 42), kWhite));
    // A second one goes over the first, not under it.
    PCHECK(d.addOnto(shape, "second", {80, 60, 20, 20}, blue.data()) != 0);
    PCHECK(near(at(d, 90, 70), kBlue) && near(at(d, 70, 70), kRed) && d.state().layers.size() == 4 && d.state().layers[1].id == shape);
    // Into a group; just above a layer that has nothing in it, where being clipped would hide the picture.
    PCHECK(did(d, "layer.newGroup"));
    const LayerId group = d.active()->id;
    PCHECK(d.active()->children.empty() && d.state().layers.size() == 5);  // a new group is empty; it does not take the layer that was chosen
    PCHECK(d.addOnto(group, "in", {0, 0, 20, 20}, blue.data()) != 0 && d.find(group)->children.size() == 1 && !d.active()->clipped);
    PCHECK(did(d, "layer.new"));
    PCHECK(d.addOnto(d.active()->id, "on nothing", {0, 0, 20, 20}, blue.data()) != 0 && !d.active()->clipped && near(at(d, 5, 5), kBlue));
    PCHECK(d.addOnto(9999, "nowhere", {0, 0, 20, 20}, blue.data()) == 0);
}

PTEST(photo_descriptor_reads_nested_values_and_refuses_damage) {
    std::vector<uint8_t> b;
    const auto u32 = [&](uint32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(v >> s)); };
    const auto word = [&](const char* s) { while (*s) b.push_back(static_cast<uint8_t>(*s++)); };
    u32(0); u32(0); word("null"); u32(2);                   // no name, class "null", two values
    u32(0); word("Clr "); word("Objc"); u32(0); u32(0); word("RGBC"); u32(1);
    u32(0); word("Rd  "); word("doub"); u32(0x406FE000); u32(0);  // 255.0
    u32(4); word("list"); word("VlLs"); u32(2); word("long"); u32(static_cast<uint32_t>(-5)); word("bool"); b.push_back(1);
    auto j = psd::readDescriptor(b);
    PCHECK(j.ok() && j->at("Clr").at("Rd").asNumber() == 255 && j->at("list").asArray()[0].asNumber() == -5 && j->at("list").asArray()[1].asBool());
    for (size_t n = 0; n < b.size(); ++n) PCHECK(!psd::readDescriptor(std::span(b).first(n)).ok());
}

PTEST(photo_paths_have_holes_and_strokes_have_sides) {
    Document d = page(100, 100);
    PCHECK(did(d, "shape.new", R"({"shape":"path","evenOdd":true,"path":[[10,10,90,10,90,90,10,90],[40,40,60,40,60,60,40,60]],"w":1,"fillColour":"#FF0000","stroke":"#0000FF","strokeWidth":4,"side":"inside"})"));
    PCHECK(near(at(d, 50, 50), kWhite) && near(at(d, 25, 25), kRed) && near(at(d, 11, 50), kBlue) && near(at(d, 8, 50), kWhite));
    PCHECK(did(d, "shape.set", R"({"side":"outside"})") && near(at(d, 11, 50), kRed) && near(at(d, 7, 50), kBlue) && near(at(d, 42, 50), kBlue));
    std::vector<std::shared_ptr<const Raster>> rasters;
    auto s = treeFromJson(*Json::parse(treeToJson(d.state(), rasters).dump()), rasters);
    PCHECK(s.ok() && s->layers.back().shape == d.state().layers.back().shape);
}

PTEST(photo_c_api_says_why_it_cannot) {
    PCHECK(!qd_photo_new(0, 10, "") && std::string(qd_photo_last_error()).find("300000") != std::string::npos);
    const std::unique_ptr<qd_photo, decltype(&qd_photo_free)> d(qd_photo_new(64, 64, "#FFFFFF"), &qd_photo_free);
    PCHECK(d != nullptr);
    PCHECK(!qd_photo_do(d.get(), "layer.new", "{oops") && !qd_photo_do(nullptr, "layer.new", nullptr) && qd_photo_do(d.get(), "layer.new", nullptr));
    const qd_photo_brush b{20, 1, 1, 1, 0, 0, 0};
    PCHECK(!qd_photo_stroke_to(d.get(), 1, 1, 1) && !qd_photo_stroke_end(d.get(), "x"));
    PCHECK(!qd_photo_stroke_begin(d.get(), 0, &b, "#000000", NAN, 1, 1, 0, 0) && !qd_photo_stroke_begin(d.get(), 77, &b, "#000000", 1, 1, 1, 0, 0));
    PCHECK(qd_photo_stroke_begin(d.get(), QD_INK_PAINT, &b, "#FF0000", 32, 32, 1, 0, 0) && qd_photo_stroke_end(d.get(), "Brush"));
    uint8_t px[4] = {};
    PCHECK(qd_photo_pixels(d.get(), 32, 32, 1, 1, px) && px[0] == 255 && px[1] == 0);
    PCHECK(qd_photo_layer_at(d.get(), 32, 32) == 2 && qd_photo_layer_at(d.get(), 2, 2) == 1 && qd_photo_layer_at(d.get(), -5, 2) == 0);
    auto j = Json::parse(qd_photo_json(d.get()));
    PCHECK(j.ok() && j->at("layers").size() == 2 && j->at("history").size() == 3 && j->at("dirty").asBool());
    PCHECK(Json::parse(qd_photo_commands_json()).ok() && Json::parse(qd_photo_adjustments_json()).ok());
    const qd_photo_view bad{0, 0, 0, 10, 10, -1, 1};
    PCHECK(!qd_photo_draw(d.get(), &bad, px));
}

// ---------------------------------------------------------------- layer effects

namespace {
// A white page with one red square, 40..80 each way, as the active layer.
Document square() {
    Document d = page(120, 120);
    const std::vector<uint8_t> red = [] { std::vector<uint8_t> v; for (int i = 0; i < 1600; ++i) v.insert(v.end(), {220, 30, 20, 255}); return v; }();
    d.addPixels("Square", {40, 40, 40, 40}, red.data());
    d.commit("Square");
    return d;
}
bool same(const Document& a, const Document& b, int by = 0) {
    const auto x = a.flat(a.area()), y = b.flat(b.area());
    for (size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i] - y[i]) > by) return false;
    return x.size() == y.size();
}
Document afresh(const Document& d) {  // the same tree with nothing kept: its effects are made from the start
    std::vector<std::shared_ptr<const Raster>> r;
    const Json j = treeToJson(d.state(), r);
    auto s = treeFromJson(j, r);
    PCHECK(s.ok());
    return Document(std::move(*s), "again");
}
} // namespace

PTEST(photo_effects_fall_the_way_photo_editors_draw_them) {
    // The numbers are Photoshop's own: a soft edge is a tent as wide as Size, a glow twice that and cut at full.
    Document glow = square();
    PCHECK(did(glow, "effect.set", R"({"effect":"outerGlow","blend":"norm","colour":"#000000","opacity":1,"size":20})"));
    for (const int d : {1, 5, 9, 13, 19}) {
        const double v = (20 - (d + 0.5)) / 20, want = 255 * (1 - v * v);
        PCHECK(near(at(glow, 80 + d, 60), {uint8_t(want), uint8_t(want), uint8_t(want), 255}, 3));
    }
    PCHECK(at(glow, 101, 60) == (Px{255, 255, 255, 255}) && at(glow, 60, 60) == (Px{220, 30, 20, 255}));
    Document shadow = square();
    PCHECK(did(shadow, "effect.set", R"({"effect":"dropShadow","blend":"norm","opacity":1,"angle":180,"distance":10,"size":8,"spread":0})"));
    // Light from the left: the shadow's edge stands at 90, half as dark there, and ends 8 further on.
    PCHECK(near(at(shadow, 84, 60), {8, 8, 8, 255}, 9) && at(shadow, 99, 60)[0] >= 254 && std::abs(at(shadow, 89, 60)[0] + at(shadow, 90, 60)[0] - 255) < 6);
    Document hard = square();
    PCHECK(did(hard, "effect.set", R"({"effect":"dropShadow","blend":"norm","opacity":1,"angle":180,"distance":0,"size":10,"spread":1})"));
    PCHECK(at(hard, 88, 60)[0] == 0 && at(hard, 91, 60)[0] == 255);  // all spread: 10 pixels grown and no softness
}

PTEST(photo_effects_keep_to_the_shape) {
    // Strokes stand where they are told, whole pixels wide.
    for (const auto& [side, first, last] : std::initializer_list<std::tuple<const char*, int, int>>{{"outside", 80, 82}, {"inside", 77, 79}}) {
        Document d = square();
        // Built outside the check: MSVC 14.44 misreads a raw string next to an escaped quote inside a macro's argument.
        const std::string stroke = std::string(R"({"effect":"stroke","colour":"#0000FF","size":3,"side":")") + side + "\"}";
        PCHECK(did(d, "effect.set", stroke.c_str()));
        PCHECK(at(d, first, 60) == (Px{0, 0, 255, 255}) && at(d, last, 60) == (Px{0, 0, 255, 255}) && at(d, first - 1, 60)[2] == 20 && at(d, last + 1, 60)[2] == (last == 82 ? 255 : 255));
    }
    // An overlay takes the edge's softness and leaves nothing of the colour under it.
    Document soft = page(60, 60);
    std::vector<uint8_t> half;
    for (int i = 0; i < 400; ++i) half.insert(half.end(), {255, 0, 0, 128});
    soft.addPixels("Half", {20, 20, 20, 20}, half.data());
    PCHECK(did(soft, "effect.set", R"({"effect":"colourOverlay","colour":"#0000FF"})"));
    PCHECK(near(at(soft, 30, 30), {127, 127, 255, 255}, 1));
    // No fill: the layer is gone, its effects are not, and its shadow is not seen through where it was.
    Document clear = square();
    PCHECK(did(clear, "effect.set", R"({"effect":"dropShadow","blend":"norm","opacity":1,"angle":180,"distance":10,"size":0})") && did(clear, "layer.set", R"({"fill":0})"));
    PCHECK(at(clear, 60, 60) == (Px{255, 255, 255, 255}) && at(clear, 85, 60) == (Px{0, 0, 0, 255}));
    PCHECK(did(clear, "effect.set", R"({"effect":"dropShadow","knocksOut":false})") && at(clear, 60, 60) == (Px{0, 0, 0, 255}));
    // A gradient runs from edge to edge of the shape.
    Document grad = square();
    PCHECK(did(grad, "effect.set", R"({"effect":"gradientOverlay","gradient":{"angle":0,"colours":[[0,"#000000"],[1,"#FFFFFF"]]}})"));
    PCHECK(at(grad, 40, 60)[0] < 8 && at(grad, 79, 60)[0] > 247 && std::abs(at(grad, 60, 60)[0] - 131) < 5);
    // Raised, lit from above: light along the top, shade along the bottom, the middle as it was.
    Document up = square();
    PCHECK(did(up, "effect.set", R"({"effect":"bevel","angle":90,"size":8})"));
    PCHECK(at(up, 60, 42)[1] > 60 && at(up, 60, 77)[0] < 190 && at(up, 60, 60) == (Px{220, 30, 20, 255}));
}

PTEST(photo_effects_follow_what_is_done_to_the_layer) {
    Document d = square();
    for (const char* e : {"dropShadow", "innerShadow", "outerGlow", "innerGlow", "bevel", "satin", "stroke"}) PCHECK(did(d, "effect.set", (std::string("{\"effect\":\"") + e + "\"}").c_str()));
    const Document before = afresh(d);
    PCHECK(same(d, before));
    // Painted a dab at a time, the covers are what they would be made from the start.
    Brush b;
    b.size = 24;
    PCHECK(d.strokeBegin(Ink::Paint, b, {0, 90, 200, 255}, {70, 70}).ok());
    (void)d.flat(d.area());
    for (int i = 1; i <= 5; ++i) { d.strokeTo({70.0f + static_cast<float>(i) * 6, 70}); (void)d.flat(d.area()); }
    PCHECK(d.strokeEnd());
    d.commit("Brush");
    PCHECK(same(d, afresh(d)) && !same(d, before));
    PCHECK(d.undo() && same(d, before) && d.redo() && !same(d, before) && d.undo());  // the history kept its own
    // The view is drawn again as far as the effects reach, not only where the brush went.
    const View v{1, 0, 0, 120, 120};
    std::vector<uint8_t> a(120 * 120 * 4), c(a.size());
    d.draw(v, a.data());
    PCHECK(d.strokeBegin(Ink::Paint, b, {0, 90, 200, 255}, {95, 60}).ok() && d.strokeEnd());
    d.draw(v, a.data());
    Document fresh = afresh(d);
    fresh.draw(v, c.data());
    PCHECK(a == c);
    PCHECK(d.goTo(d.historyIndex()));
    // Moving moves them, a mask cuts them, a group has its own, and merging makes them pixels.
    PCHECK(did(d, "layer.nudge", R"({"dx":7,"dy":-9})") && same(d, afresh(d)));
    PCHECK(did(d, "select.rectangle", R"({"x":0,"y":0,"w":70,"h":120})") && did(d, "mask.add", R"({"from":"selection"})") && same(d, afresh(d)));
    PCHECK(did(d, "layer.group") && did(d, "effect.set", R"({"effect":"stroke","size":4,"colour":"#00AA00"})") && same(d, afresh(d)));
    const auto looks = d.flat(d.area());
    PCHECK(did(d, "layer.mergeDown") && !d.active()->effects);
    const auto merged = d.flat(d.area());
    int off = 0;
    for (size_t i = 0; i < looks.size(); ++i) off = std::max(off, std::abs(looks[i] - merged[i]));
    PCHECK(off <= 40);  // multiply and screen meet the page through one flat layer now
}

PTEST(photo_effects_are_edited_kept_and_refused) {
    Document d = square();
    PCHECK(!did(d, "effect.set", R"({"effect":"sparkles"})") && !did(d, "effect.remove", R"({"effect":"stroke"})") && !did(d, "effects.show"));
    PCHECK(did(d, "effect.set", R"({"effect":"stroke"})") && did(d, "effect.set", R"({"effect":"stroke","n":1,"size":9,"colour":"#112233"})") && did(d, "effect.set", R"({"effect":"dropShadow"})"));
    const auto list = [&] { return d.active()->effects ? d.active()->effects->list : std::vector<Effect>{}; };
    PCHECK(list().size() == 3 && list()[0].type == Effect::Type::DropShadow && list()[2].size == 9 && d.historyLabels().back() == "Drop Shadow");
    // Numbers out of range, of the wrong kind, or missing leave a layer that can still be drawn.
    PCHECK(did(d, "effect.set", R"({"effect":"stroke","size":1e30,"opacity":-4,"colour":"red","side":7,"gradient":{"colours":[[0],[5,"#FFFFFF"],"x"],"scale":0}})"));
    PCHECK(list()[1].size == 250 && list()[1].opacity == 0);
    (void)d.flat(d.area());
    PCHECK(did(d, "effect.remove", R"({"effect":"stroke"})") && list().size() == 2 && did(d, "effects.show", R"({"on":false})"));
    PCHECK(at(d, 82, 60) == (Px{255, 255, 255, 255}) && did(d, "effects.show", R"({"on":true})") && at(d, 82, 60) == (Px{0x11, 0x22, 0x33, 255}));
    const Document kept = afresh(d);
    PCHECK(*kept.active()->effects == *d.active()->effects && same(kept, d));
    const auto with = d.flat(d.area());
    PCHECK(did(d, "effects.bake") && !d.active()->effects && d.active()->kind == Kind::Pixel);
    const auto baked = d.flat(d.area());
    int off = 0;
    for (size_t i = 0; i < with.size(); ++i) off = std::max(off, std::abs(with[i] - baked[i]));
    PCHECK(off <= 2);
    PCHECK(d.undo() && did(d, "effects.clear") && !d.active()->effects && at(d, 82, 60) == (Px{255, 255, 255, 255}));
    PCHECK(d.undo() && did(d, "image.size", R"({"w":240,"h":240})") && std::fabs(list()[1].size - 18) < 0.01f);  // twice the picture, twice the stroke
}

PTEST(photo_effects_travel_in_psd_files) {
    Document d = square();
    const char* all[] = {R"({"effect":"dropShadow","angle":45,"distance":12,"size":9,"spread":0.25,"knocksOut":false,"colour":"#203040"})", R"({"effect":"innerShadow","blend":"over"})", R"({"effect":"outerGlow","range":0.7})", R"({"effect":"innerGlow","fromCentre":true})",
                         R"({"effect":"bevel","up":false,"hard":true,"depth":2.5,"soften":3,"altitude":40,"shade":"#220011"})", R"({"effect":"satin","invert":true})", R"({"effect":"colourOverlay","blend":"hue ","opacity":0.4})",
                         R"({"effect":"gradientOverlay","gradient":{"style":"radial","angle":30,"scale":0.5,"reverse":true,"colours":[[0,"#FF0000"],[0.25,"#00FF00"],[1,"#0000FF"]],"alphas":[[0,1],[1,0.5]]}})", R"({"effect":"stroke","side":"center","size":5,"useGradient":true})"};
    for (const char* e : all) PCHECK(did(d, "effect.set", e));
    PCHECK(did(d, "layer.group") && did(d, "effect.set", R"({"effect":"stroke","size":2})") && did(d, "effect.set", R"({"effect":"stroke","n":1,"size":6})"));
    const std::string path = temp("effects.psd");
    PCHECK(saveFile(d, path, {}).ok());
    auto back = openFile(path);
    PCHECK(back.ok() && back->notes.empty());
    if (!back) return;
    const Document again(std::move(back->state), "Open");
    const auto close = [](const Effects& a, const Effects& b) {
        if (a.list.size() != b.list.size() || a.on != b.on) return false;
        const auto text = [](const Effect& e) { return effectJson(effectFrom(effectJson(e), e)).dump(0); };
        for (size_t i = 0; i < a.list.size(); ++i) {
            Effect x = a.list[i], y = b.list[i];
            // What a kind does not have, a file does not hold; what it has comes back to the last step of a percent.
            for (Effect* e : {&x, &y}) { e->opacity = std::round(e->opacity * 1000); e->spread = std::round(e->spread * 1000); e->range = std::round(e->range * 1000); e->shadeOpacity = std::round(e->shadeOpacity * 1000); e->depth = std::round(e->depth * 1000); }
            if (text(x) != text(y)) return false;
        }
        return true;
    };
    const Layer &g = again.state().layers.back(), &was = d.state().layers.back();
    PCHECK(g.effects && close(*g.effects, *was.effects));
    PCHECK(!g.children.empty() && g.children.back().effects && close(*g.children.back().effects, *was.children.back().effects));
    // Damaged blocks are a note, not a crash.
    std::string key;
    std::vector<uint8_t> block = effectsToPsd(*was.effects, key);
    PCHECK(key == "lmfx");
    for (size_t n = 0; n < block.size(); n += 7) { std::vector<std::string> notes; (void)effectsFromPsd(std::span(block).first(n), 120, 30, notes); }
}

// ---------------------------------------------------------------- the menus' commands on several layers and the page

namespace {
LayerId box(Document& d, const Rect& r, Px c) {
    std::vector<uint8_t> px;
    for (int i = 0; i < r.w * r.h; ++i) px.insert(px.end(), c.begin(), c.end());
    const LayerId id = d.addPixels("box", r, px.data());
    d.commit("box");
    return id;
}
void choose(Document& d, std::vector<LayerId> ids) { (void)d.select(std::move(ids)); }
} // namespace

PTEST(photo_merge_visible_keeps_what_is_hidden) {
    Document d = page(40, 30);
    const LayerId a = box(d, {2, 2, 10, 10}, kRed), h = box(d, {20, 2, 5, 5}, kBlue), b = box(d, {8, 8, 10, 10}, kBlue);
    PCHECK(did(d, "layer.set", R"({"opacity":0.5})"));
    choose(d, {h});
    PCHECK(did(d, "layer.set", R"({"visible":false})"));
    choose(d, {a, b});
    PCHECK(did(d, "layer.group"));
    const LayerId deep = [&] { choose(d, {a}); PCHECK(did(d, "layer.duplicate")); PCHECK(did(d, "layer.set", R"({"visible":false})")); return d.active()->id; }();
    const auto before = d.flat(d.area());
    PCHECK(did(d, "layer.mergeVisible"));
    PCHECK(d.flat(d.area()) == before);
    PCHECK(d.layerCount() == 3 && d.find(h) && !d.find(h)->visible && d.find(deep) && !d.find(deep)->visible);
    PCHECK(d.active()->name == "Background");
    PCHECK(!did(d, "layer.mergeVisible"));  // one is all there is
    PCHECK(d.undo() && d.flat(d.area()) == before && d.layerCount() == 6);
}

PTEST(photo_layers_line_up_and_spread) {
    Document d = page(100, 60);
    const LayerId a = box(d, {5, 5, 10, 10}, kRed), b = box(d, {20, 30, 20, 10}, kBlue), c = box(d, {81, 12, 10, 20}, kRed);
    choose(d, {a, b, c});
    PCHECK(did(d, "layer.align", R"({"to":"top"})"));  // to each other, not to the page
    PCHECK(d.bounds(a).y == 5 && d.bounds(b).y == 5 && d.bounds(c).y == 5);
    PCHECK(did(d, "layer.distribute", R"({"to":"horizontal"})"));  // 15..81 holds one of 20: two gaps of 23
    PCHECK(d.bounds(a).x == 5 && d.bounds(b).x == 38 && d.bounds(c).x == 81);
    PCHECK(did(d, "layer.distribute", R"({"to":"left"})"));
    PCHECK(d.bounds(a).x == 5 && d.bounds(b).x == 43 && d.bounds(c).x == 81);
    PCHECK(did(d, "layer.reverse"));
    PCHECK(d.state().layers[1].id == c && d.state().layers[2].id == b && d.state().layers[3].id == a);
    choose(d, {a});
    PCHECK(did(d, "layer.align", R"({"to":"center"})") && d.bounds(a).x == 45);  // one alone: to the page
    PCHECK(!did(d, "layer.reverse") && !did(d, "layer.distribute", R"({"to":"left"})"));
    PCHECK(!did(d, "layer.align", R"({"to":"sideways"})"));
    PCHECK(did(d, "layer.all") && d.state().selected.size() == 4);
    PCHECK(did(d, "layer.none") && !d.active() && !did(d, "layer.align", R"({"to":"top"})"));
}

PTEST(photo_the_page_trims_grows_and_turns) {
    Document d = page(50, 40, {0, 0, 0, 0});
    box(d, {10, 8, 20, 12}, kRed);
    PCHECK(did(d, "image.trim", R"({"by":"transparent","left":false})"));
    PCHECK(d.width() == 30 && d.height() == 12 && at(d, 9, 0)[3] == 0 && at(d, 10, 0) == kRed && at(d, 29, 11) == kRed);
    PCHECK(!did(d, "image.trim", R"({"left":false})"));  // nothing more on the other sides
    PCHECK(did(d, "layer.nudge", R"({"dx":-15,"dy":4})"));
    PCHECK(did(d, "image.reveal") && d.width() == 35 && d.height() == 16 && at(d, 0, 4) == kRed && !did(d, "image.reveal"));

    Document w = page(30, 20);
    box(w, {4, 6, 10, 5}, kBlue);
    PCHECK(did(w, "image.trim", R"({"by":"topLeft"})") && w.width() == 10 && w.height() == 5 && at(w, 0, 0) == kBlue && at(w, 9, 4) == kBlue);
    PCHECK(!did(w, "image.trim", R"({"by":"topLeft"})"));  // it would leave nothing

    Document t = page(40, 20, kRed);
    PCHECK(did(t, "image.turn", R"({"degrees":30})"));
    PCHECK(t.width() == 45 && t.height() == 38);  // 40 cos + 20 sin, 40 sin + 20 cos, rounded up
    PCHECK(near(at(t, 22, 19), kRed) && at(t, 0, 0)[3] == 0 && at(t, 44, 0)[3] == 0);
    Document q = page(40, 20, kRed);
    PCHECK(did(q, "image.turn", R"({"degrees":-90})") && q.width() == 20 && q.height() == 40 && at(q, 0, 0) == kRed);
    PCHECK(!did(q, "image.turn", R"({"degrees":0})"));
}

PTEST(photo_auto_tone_spreads_what_is_there) {
    const auto ramp = [](int lo, int hi, std::array<int, 3> cast) {
        Document d = page(100, 10);
        std::vector<uint8_t> px;
        for (int y = 0; y < 10; ++y)
            for (int x = 0; x < 100; ++x) for (int c = 0; c < 4; ++c) px.push_back(static_cast<uint8_t>(c == 3 ? 255 : lo + (hi - lo) * x / 99 + cast[static_cast<size_t>(c)]));
        d.addPixels("ramp", {0, 0, 100, 10}, px.data());
        d.commit("ramp");
        return d;
    };
    Document c = ramp(60, 180, {20, 0, 0});
    PCHECK(did(c, "image.auto", R"({"how":"contrast"})"));
    PCHECK(at(c, 0, 0)[1] == 0 && at(c, 99, 0)[0] == 255 && at(c, 50, 0)[0] - at(c, 50, 0)[1] > 20);  // the cast stays
    PCHECK(c.historyLabels().back() == "Auto Contrast");
    Document t = ramp(60, 180, {20, 0, -10});
    PCHECK(did(t, "image.auto", R"({"how":"tone"})"));
    PCHECK(at(t, 0, 0) == Px({0, 0, 0, 255}) && at(t, 99, 0) == kWhite && near(at(t, 50, 0), {129, 129, 129, 255}, 2));
    Document flat = page(20, 20, {90, 90, 90, 255});
    PCHECK(did(flat, "image.auto", R"({"how":"tone"})") && at(flat, 3, 3) == Px({90, 90, 90, 255}));  // one tone has nothing to spread
    PCHECK(!did(flat, "image.equalize"));

    Document e = ramp(100, 140, {0, 0, 0});
    PCHECK(did(e, "image.equalize") && at(e, 0, 0)[0] == 0 && at(e, 99, 0)[0] == 255 && std::abs(at(e, 50, 0)[0] - 128) < 8);
    Document g = page(10, 10, {200, 40, 90, 255});
    PCHECK(did(g, "image.desaturate") && near(at(g, 5, 5), {120, 120, 120, 255}));  // halfway between its least and most
    // Only what is selected, and the layer keeps the rest.
    Document s = ramp(60, 180, {0, 0, 0});
    PCHECK(did(s, "select.rectangle", R"({"x":0,"y":0,"w":50,"h":10})") && did(s, "image.auto", R"({"how":"tone"})"));
    PCHECK(at(s, 49, 0)[0] == 255 && at(s, 99, 0)[0] == 180);
}

PTEST(photo_selections_grow_by_colour) {
    Document d = page(60, 20);
    box(d, {0, 0, 10, 20}, kRed);
    PCHECK(did(d, "layer.set", R"({"name":"one"})"));
    PCHECK(did(d, "select.rectangle", R"({"x":2,"y":2,"w":3,"h":3})"));
    PCHECK(did(d, "select.grow", R"({"tolerance":10,"allLayers":true})") && d.selectionBox() == Rect({0, 0, 10, 20}));
    Document e = page(60, 20);
    box(e, {0, 0, 10, 20}, kRed);
    PCHECK(did(e, "layer.mergeDown"));
    box(e, {40, 5, 6, 6}, {250, 4, 0, 255});
    PCHECK(did(e, "layer.mergeDown") && did(e, "select.rectangle", R"({"x":2,"y":2,"w":3,"h":3})"));
    PCHECK(did(e, "select.grow", R"({"tolerance":10})") && e.selectionBox() == Rect({0, 0, 10, 20}));
    PCHECK(did(e, "select.alike", R"({"tolerance":10})") && e.selectionBox() == Rect({0, 0, 46, 20}));
    PCHECK(did(e, "select.none") && !did(e, "select.grow"));
}

PTEST(photo_strokes_and_fills_stay_where_they_are_told) {
    const auto drawn = [](const char* args) {
        Document d = page(40, 40);
        PCHECK(did(d, "select.rectangle", R"({"x":10,"y":10,"w":20,"h":20})"));
        PCHECK(did(d, "edit.stroke", args));
        PCHECK(d.selectionBox() == Rect({10, 10, 20, 20}));  // the selection is what it was
        return d;
    };
    Document in = drawn(R"({"width":3,"colour":"#FF0000","side":"inside"})"), out = drawn(R"({"width":3,"colour":"#FF0000","side":"outside"})");
    PCHECK(at(in, 20, 10) == kRed && at(in, 20, 12) == kRed && at(in, 20, 13) == kWhite && at(in, 20, 9) == kWhite);
    PCHECK(at(out, 20, 9) == kRed && at(out, 20, 7) == kRed && at(out, 20, 6) == kWhite && at(out, 20, 10) == kWhite);
    Document all = drawn(R"({"width":30,"colour":"#FF0000","side":"inside"})");
    PCHECK(at(all, 20, 20) == kRed && at(all, 9, 20) == kWhite);
    Document half = page(10, 10);
    PCHECK(did(half, "edit.fill", R"({"colour":"#000000","opacity":0.5})") && near(at(half, 5, 5), {127, 127, 127, 255}));
    Document keep = page(20, 20, {0, 0, 0, 0});
    box(keep, {5, 5, 5, 5}, kRed);
    PCHECK(did(keep, "edit.fill", R"({"colour":"#0000FF","keepClear":true})") && at(keep, 6, 6) == kBlue && at(keep, 2, 2)[3] == 0);
    PCHECK(did(keep, "edit.stroke", R"({"width":2,"colour":"#FF0000","side":"outside"})") && at(keep, 4, 7) == kRed && at(keep, 6, 6) == kBlue && keep.selectionBox().empty());
}

PTEST(photo_masks_come_from_outside_and_from_transparency) {
    Document d = page(20, 20, kRed);
    PCHECK(!did(d, "mask.add", R"({"from":"notSelection"})"));
    PCHECK(did(d, "select.rectangle", R"({"x":5,"y":5,"w":5,"h":5})") && did(d, "mask.add", R"({"from":"notSelection"})"));
    PCHECK(at(d, 7, 7)[3] == 0 && at(d, 2, 2) == kRed && at(d, 19, 19) == kRed);
    Document t = page(20, 20, {0, 0, 0, 0});
    box(t, {3, 3, 8, 8}, {0, 0, 255, 100});
    const auto before = t.flat(t.area());
    PCHECK(did(t, "mask.add", R"({"from":"transparency"})") && t.flat(t.area()) == before);
    PCHECK(did(t, "layer.set", R"({"maskEnabled":false})") && at(t, 5, 5) == kBlue);  // the layer is solid, the mask holds the rest
}

PTEST(photo_cut_out_edges_are_cleaned) {
    // A red disc's edge that was blended with black, and with white: half as solid, and half the colour of what lay behind.
    for (const bool black : {true, false}) {
        Document d = page(20, 20, {0, 0, 0, 0});
        box(d, {5, 5, 6, 6}, black ? Px{127, 0, 0, 128} : Px{255, 127, 127, 128});
        PCHECK(did(d, "layer.matte", black ? R"({"from":"black"})" : R"({"from":"white"})"));
        PCHECK(near(at(d, 7, 7), {255, 0, 0, 128}, 2));
    }
    Document f = page(20, 20, {0, 0, 0, 0});
    box(f, {4, 4, 12, 12}, kBlue);
    box(f, {5, 5, 10, 10}, kRed);
    PCHECK(did(f, "layer.mergeDown"));
    PCHECK(did(f, "layer.defringe", R"({"width":1})") && at(f, 4, 9) == kRed && at(f, 9, 15) == kRed && at(f, 4, 4) == kRed && at(f, 3, 9)[3] == 0);
    PCHECK(!did(f, "layer.defringe", R"({"width":30})"));  // nothing lies further in than that
}

PTEST(photo_hidden_layers_are_deleted_together) {
    Document d = page(20, 20);
    const LayerId a = box(d, {1, 1, 3, 3}, kRed), b = box(d, {5, 5, 3, 3}, kBlue);
    PCHECK(!did(d, "layer.deleteHidden"));
    choose(d, {a});
    PCHECK(did(d, "layer.set", R"({"visible":false})"));
    choose(d, {b});
    PCHECK(did(d, "layer.deleteHidden") && !d.find(a) && d.active()->id == b && d.layerCount() == 2);
}

// ---------------------------------------------------------------- filters

namespace {
Document speckled(int w, int h) {  // a picture with something everywhere, the same every time
    Document d = page(w, h);
    std::vector<uint8_t> px;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) for (int c = 0; c < 4; ++c) px.push_back(static_cast<uint8_t>(c == 3 ? 255 : (x * (3 + c) + y * (7 - c) + (x / 9 + y / 7) % 2 * 90) % 256));
    d.addPixels("speckled", {0, 0, w, h}, px.data());
    d.commit("speckled");
    return d;
}
std::string filterArgs(const FilterType& t, const std::string& more = {}) { return "{\"type\":\"" + std::string(t.id) + "\"" + more + "}"; }
} // namespace

PTEST(photo_every_filter_keeps_its_promises) {
    for (const FilterType& t : filterTypes()) {
        std::set<std::string_view> names;
        for (const FilterValue& v : t.values) PCHECK(names.insert(v.name).second && !v.label.empty() && (!v.choices.empty() || (v.min < v.max && v.start >= v.min && v.start <= v.max)));
        // It works as it comes, adds one step called by its name, leaves an opaque picture opaque, and gives the same again.
        Document d = speckled(70, 50);
        const auto before = d.flat(d.area());
        PCHECK(did(d, "filter.run", filterArgs(t).c_str()));
        const auto after = d.flat(d.area());
        PCHECK(d.historyLabels().back() == t.label);
        PCHECK((after != before) == (t.id != "offset" && t.id != "lensCorrection"));  // which start at nought
        bool solid = true;
        for (size_t i = 3; i < after.size(); i += 4) solid = solid && after[i] == 255;
        PCHECK(solid);
        PCHECK(d.undo() && d.flat(d.area()) == before && did(d, "filter.run", filterArgs(t).c_str()) && d.flat(d.area()) == after);
        // Only inside the selection.
        Document s = speckled(70, 50);
        PCHECK(did(s, "select.rectangle", R"({"x":20,"y":10,"w":25,"h":30})") && did(s, "filter.run", filterArgs(t).c_str()));
        const auto part = s.flat(s.area());
        bool kept = true;
        for (int y = 0; y < 50; ++y)
            for (int x = 0; x < 70; ++x)
                if (x < 20 || x >= 45 || y < 10 || y >= 40) kept = kept && std::equal(part.begin() + (y * 70 + x) * 4, part.begin() + (y * 70 + x + 1) * 4, before.begin() + (y * 70 + x) * 4);
        PCHECK(kept);
        // The ends of every value, on a layer smaller than the page, and on a mask: nothing goes wrong.
        for (const bool low : {true, false}) {
            std::string more;
            for (const FilterValue& v : t.values)
                more += ",\"" + std::string(v.name) + "\":" + (v.choices.empty() ? std::to_string(low ? v.min : std::min(v.max, 300.0)) : "\"" + std::string(low ? v.choices.front().id : v.choices.back().id) + "\"");
            Document e = page(40, 30, {0, 0, 0, 0});
            box(e, {8, 6, 12, 9}, kRed);
            PCHECK(did(e, "filter.run", filterArgs(t, more).c_str()));
            Document m = speckled(40, 30);
            PCHECK(did(m, "select.ellipse", R"({"x":5,"y":5,"w":25,"h":20})") && did(m, "mask.add", R"({"from":"selection"})") && did(m, "filter.run", filterArgs(t, more).c_str()));
        }
        Document none = page(20, 20, {0, 0, 0, 0});
        PCHECK(did(none, "filter.run", filterArgs(t).c_str()) == t.page);  // clouds need nothing to start from, a blur does
    }
    Document d = speckled(10, 10);
    PCHECK(!did(d, "filter.run", R"({"type":"no such filter"})"));
}

PTEST(photo_filters_do_what_their_names_say) {
    const auto on = [](Document d, const char* args) { PCHECK(did(d, "filter.run", args)); return d; };
    // A blur meets the page's edge without fading, and keeps a flat colour flat.
    for (const char* f : {R"({"type":"gaussian","radius":9})", R"({"type":"box","radius":7})", R"({"type":"motion","distance":20,"angle":35})", R"({"type":"radial","amount":60})", R"({"type":"surface"})", R"({"type":"median","radius":4})", R"({"type":"twirl","angle":300})", R"({"type":"maximum","radius":5})"}) {
        const Document d = on(page(40, 30, {120, 60, 200, 255}), f);
        PCHECK(near(at(d, 0, 0), {120, 60, 200, 255}) && near(at(d, 39, 29), {120, 60, 200, 255}) && near(at(d, 20, 15), {120, 60, 200, 255}));
    }
    // One white pixel on black, spread as far as each says and no further.
    const auto dot = [] { Document d = page(41, 41, {0, 0, 0, 255}); box(d, {20, 20, 1, 1}, kWhite); PCHECK(did(d, "layer.mergeDown")); return d; };
    const Document b = on(dot(), R"({"type":"box","radius":2})");
    PCHECK(at(b, 18, 22)[0] == 10 && at(b, 22, 18)[0] == 10 && at(b, 17, 20)[0] == 0);  // 255 / 25
    const Document m = on(dot(), R"({"type":"motion","angle":0,"distance":10})");
    PCHECK(at(m, 16, 20)[0] > 10 && at(m, 24, 20)[0] > 10 && at(m, 20, 19)[0] == 0 && at(m, 30, 20)[0] == 0);
    const Document sq = on(dot(), R"({"type":"maximum","radius":3})"), ro = on(dot(), R"({"type":"maximum","radius":3,"keep":"round"})");
    PCHECK(at(sq, 17, 17) == kWhite && at(sq, 16, 20)[0] == 0 && at(ro, 17, 17)[0] == 0 && at(ro, 17, 20) == kWhite);
    PCHECK(at(on(dot(), R"({"type":"median"})"), 20, 20)[0] == 0 && at(on(dot(), R"({"type":"dust","threshold":255})"), 20, 20) == kWhite);

    // A picture red on the left and blue on the right.
    const auto halves = [] { Document d = page(60, 60, kBlue); box(d, {0, 0, 30, 60}, kRed); PCHECK(did(d, "layer.mergeDown")); return d; };
    const Document w = on(halves(), R"({"type":"offset","across":10})"), c = on(halves(), R"({"type":"offset","across":10,"outside":"clear"})"), p = on(halves(), R"({"type":"offset","across":10,"outside":"repeat"})");
    PCHECK(at(w, 5, 5) == kBlue && at(w, 35, 5) == kRed && at(w, 45, 5) == kBlue && at(c, 5, 5)[3] == 0 && at(p, 5, 5) == kRed);
    const Document q = on(halves(), R"({"type":"mosaic","cell":20})");
    PCHECK(at(q, 5, 5) == kRed && near(at(q, 25, 25), {128, 0, 128, 255}) && at(q, 45, 45) == kBlue);
    PCHECK(at(on(page(4, 4, {200, 100, 20, 255}), R"({"type":"solarize"})"), 1, 1) == Px({55, 100, 20, 255}));
    const Document t = on(halves(), R"({"type":"twirl","angle":180})");
    PCHECK(at(t, 0, 0) == kRed && at(t, 32, 28) == kRed && at(t, 27, 31) == kBlue);  // the middle has turned half way round
    // The top of a picture goes to the middle of the circle, and unrolling it brings it back.
    Document band = page(80, 80, kBlue);
    box(band, {0, 0, 80, 16}, kRed);
    PCHECK(did(band, "layer.mergeDown") && did(band, "filter.run", R"({"type":"polar"})"));
    PCHECK(at(band, 40, 40) == kRed && at(band, 40, 46) == kRed && at(band, 40, 52) == kBlue && at(band, 2, 2) == kBlue);
    PCHECK(did(band, "filter.run", R"({"type":"polar","way":"toRectangle"})") && at(band, 20, 6) == kRed && at(band, 20, 24) == kBlue);
    // The part that moves out grows, the part that is squeezed shrinks.
    const auto disc = [](const char* args) {
        Document d = page(80, 80, kBlue);
        box(d, {30, 30, 20, 20}, kRed);
        PCHECK(did(d, "layer.mergeDown") && did(d, "filter.run", args));
        const auto px = d.flat(d.area());
        int red = 0;
        for (size_t i = 0; i < px.size(); i += 4) red += px[i] > 128;
        return red;
    };
    PCHECK(disc(R"({"type":"spherize","amount":100})") > 600 && disc(R"({"type":"spherize","amount":-100})") < 260 && disc(R"({"type":"pinch","amount":60})") < 260 && disc(R"({"type":"pinch","amount":-60})") > 600);
    // Half as dark covers half the paper.
    const Document h = on(page(200, 200, {128, 128, 128, 255}), R"({"type":"halftone","radius":10})");
    const auto px = h.flat(h.area());
    double ink = 0;
    for (size_t i = 0; i < px.size(); i += 4) ink += 1 - px[i] / 255.0;
    PCHECK(std::fabs(ink / 40000 - 0.5) < 0.03);
}

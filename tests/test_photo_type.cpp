// Type: letters that look different from one another, paragraphs, kashida, warps, and where the caret stands. The fonts are
// whatever the machine has, so what is asked is how one result stands to another.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "../engine/src/photo/Hyphens.h"
#include "../engine/src/photo/PsdOut.h"
#include "../engine/src/photo/TypePsd.h"
#include "qd/interop/Psd.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"
#include "qd/photo/Files.h"
#include "qd/photo/Type.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define TTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define TCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
const std::string kLatin = "The quick brown fox jumps over the lazy dog and runs far away", kArabic = "بسم الله الرحمن الرحيم هذا نص عربي طويل يملأ السطر حتى حافتيه ونرى كيف تمتد الحروف";
TextSpec spec(std::string words, float size = 40, float box = 0) {
    TextSpec s;
    s.text = std::move(words);
    s.size = size;
    s.boxWidth = box;
    return s;
}
TextSet set(const TextSpec& s, bool outlines = true) { auto r = setText(s, 1, outlines); TCHECK(r.ok()); return r ? std::move(*r) : TextSet{}; }
float wide(const TextSpec& s) { const TextSet t = set(s, false); return t.right - t.left; }
size_t points(const TextSet& t) { size_t n = 0; for (const TextShape& s : t.shapes) for (const Contour& c : s.contours) n += c.size(); return n; }
Result<void> run(Document& d, const char* name, const char* json) { return qd::photo::run(d, name, *Json::parse(json)); }
}  // namespace

TTEST(photo_type_letters_have_looks_of_their_own) {
    // The spans keep to their letters while the text round them changes.
    TextSpec s = spec("one two three");
    dress(s, 4, 7, [](TextLook& l) { l.bolder = true; });
    TCHECK(s.spans.size() == 1 && s.spans[0].begin == 4 && s.spans[0].end == 7 && !s.bolder);
    typeOver(s, 0, 3, "ثلاثة");
    TCHECK(s.text == "ثلاثة two three" && s.spans[0].begin == 6 && s.spans[0].end == 9);
    typeOver(s, 9, 9, "s");
    TCHECK(s.spans[0].end == 10 && lookAt(s, 9).bolder && !lookAt(s, 10).bolder);
    typeOver(s, 7, 12, "");
    TCHECK(s.text == "ثلاثة three" || s.spans[0].end == 7);
    dress(s, 0, 100, [](TextLook& l) { l.bolder = false; });
    TCHECK(s.spans.empty() && lettersOf("aبc") == 3);

    const float plain = wide(spec(kLatin));
    TCHECK(plain > 400);
    const auto with = [&](auto&& change) { TextSpec t = spec(kLatin); change(t); return wide(t); };
    TCHECK(std::fabs(with([](TextSpec& t) { t.size = 80; }) - 2 * plain) < plain * 0.02f);
    TCHECK(std::fabs(with([](TextSpec& t) { t.wide = 0.5f; }) - plain / 2) < plain * 0.02f);
    TCHECK(std::fabs(with([](TextSpec& t) { t.tracking = 100; }) - plain - static_cast<float>(kLatin.size()) * 4) < 8);
    TCHECK(with([](TextSpec& t) { t.caps = TextLook::Caps::All; }) > plain * 1.05f && with([](TextSpec& t) { t.script = TextLook::Script::Sub; }) < plain * 0.7f);
    // Raised, underlined and leaning letters: the same place on the line, more or other ink.
    const auto inked = [](const TextSpec& t) { auto r = textRaster(t, 1); TCHECK(r.ok()); return r ? r->inked() : Rect{}; };
    const Rect a = inked(spec("noon")), b = inked([] { TextSpec t = spec("noon"); t.raise = 20; return t; }()), c = inked([] { TextSpec t = spec("noon"); t.underline = true; return t; }());
    TCHECK(a.y - b.y == 20 && a.h == b.h && c.h > a.h);
    // Digits change their script and nothing else does.
    TextSpec digits = spec("2027");
    const size_t western = points(set(digits));
    digits.digits = TextLook::Digits::Arabic;
    TCHECK(points(set(digits)) != western);
}

TTEST(photo_type_paragraphs_break_fill_and_stretch) {
    const TextSet lines = set(spec(kLatin, 40, 400), false);
    TCHECK(lines.lines.size() >= 3 && !lines.lines[0].rtl);
    for (const TextLine& l : lines.lines) TCHECK(l.right - l.left <= 400.5f && l.places.size() == l.end - l.begin + 1);
    TCHECK(lines.lines.back().end == kLatin.size());
    // Both edges straight, but for the last line.
    TextSpec s = spec(kArabic, 40, 420);
    s.para.fill = TextPara::Fill::Start;
    const TextSet spaces = set(s);
    TCHECK(spaces.lines.size() >= 3 && spaces.lines[0].rtl);
    for (size_t i = 0; i + 1 < spaces.lines.size(); ++i) TCHECK(std::fabs(spaces.lines[i].left) < 1 && std::fabs(spaces.lines[i].right - 420) < 1);
    TCHECK(spaces.lines.back().left > 1 || spaces.lines.back().right - spaces.lines.back().left > 418);
    // With kashida the letters take the room: the spaces are narrower than they were.
    s.para.kashida = 1;
    const TextSet stretched = set(s);
    TCHECK(points(stretched) > points(spaces) && stretched.lines.size() == spaces.lines.size());
    for (size_t i = 0; i + 1 < stretched.lines.size(); ++i) TCHECK(std::fabs(stretched.lines[i].right - 420) < 1);
    // Indents, space between paragraphs, and what does not fit.
    TextSpec p = spec("first line\nsecond line", 40, 400);
    const TextSet before = set(p, false);
    p.para = {.left = 30, .first = 20, .after = 25};
    const TextSet after = set(p, false);
    TCHECK(before.lines.size() == 2 && std::fabs(after.lines[0].left - 50) < 1 && std::fabs(after.lines[1].baseline - before.lines[1].baseline - 25) < 1);
    p.boxHeight = 50;
    TCHECK(set(p, false).more && points(set(p)) < points(after.lines.empty() ? after : set([&] { TextSpec q = p; q.boxHeight = 0; return q; }())));
    // Turned upright: the letters go down.
    TextSpec v = spec("ABCD");
    v.vertical = true;
    const TextSet stands = set(v, false);
    TCHECK(stands.bottom - stands.top > 150 && stands.lines[0].places[0] < stands.lines[0].places[3]);
}

TTEST(photo_type_warps_and_carets) {
    const TextSet line = set(spec("Hello world"), false);
    for (size_t i = 1; i < line.lines[0].places.size(); ++i) TCHECK(line.lines[0].places[i] > line.lines[0].places[i - 1]);
    const TextSet right = set(spec("مرحبا بكم"), false);
    for (size_t i = 1; i < right.lines[0].places.size(); ++i) TCHECK(right.lines[0].places[i] <= right.lines[0].places[i - 1]);
    // Every warp leaves a text of no bend as it was, and moves it when it bends.
    for (const std::string_view name : kWarps) {
        TextWarp w{std::string(name), 0};
        for (const Point p : {Point{0, 0}, Point{50, 20}, Point{100, 40}, Point{75, 5}}) { const Point q = bent(w, p, 0, 0, 100, 40); TCHECK(std::hypot(q.x - p.x, q.y - p.y) < 0.6f); }
        w.bend = 0.6f;
        float moved = 0;
        for (int i = 0; i <= 10; ++i) for (int k = 0; k <= 4; ++k) { const Point p{static_cast<float>(i) * 10, static_cast<float>(k) * 10}, q = bent(w, p, 0, 0, 100, 40); moved = std::max(moved, std::hypot(q.x - p.x, q.y - p.y)); TCHECK(std::isfinite(q.x) && std::isfinite(q.y)); }
        TCHECK(name == "none" ? moved == 0 : moved > 2);
    }
    // Other shapes of a letter come after the one it has; styles are in order.
    TCHECK(!alternatesOf(spec("agR"), 1).empty() && alternatesOf(spec("a"), 5).empty());
    const auto styles = stylesOf("Vazirmatn");
    TCHECK(!styles.empty() && std::ranges::is_sorted(styles, {}, &FontStyle::weight));
    TCHECK(glyphsOf("Vazirmatn", 400, false).size() > 50);
}

TTEST(photo_type_commands_keep_every_setting) {
    State st;
    st.width = 600;
    st.height = 400;
    Document d(std::move(st), "New");
    d.setTextPainter(engineText(), [](const TextSpec& s, float scale, bool outlines) { return setText(s, scale, outlines); });
    TCHECK(run(d, "text.new", R"({"text":"Hello wide\nworld","x":50,"y":200,"baseline":true,"size":60})").ok());
    const auto id = d.active()->id;
    TCHECK(std::fabs(d.textPlaces(id)->lines[0].baseline + d.active()->at.f - 200) < 1);
    TCHECK(run(d, "text.set", R"({"from":0,"to":5,"weight":700,"feature":"+dlig","colour":"#FF0000","kerning":"optical","caps":"small","script":"super","digits":"arabic","language":"ar"})").ok());
    TCHECK(run(d, "text.set", R"({"from":12,"to":12,"align":"center","kashida":0.5,"before":7,"way":"rtl"})").ok());
    TCHECK(run(d, "text.set", R"({"warp":{"style":"flag","bend":0.3,"across":0.1,"upright":true},"sharp":true})").ok());
    const TextSpec& t = d.active()->text;
    TCHECK(t.spans.size() == 1 && t.spans[0].look.weight == 700 && t.spans[0].look.features == "dlig" && t.weight == 400 && t.paras.size() == 2 && t.paras[0].align != "center" && t.paras[1].align == "center" && t.paras[1].before == 7);
    // Written out and read in, it is the same text.
    const Json all = describe(d).at("layers").asArray()[0].at("text");
    Document again(d.state(), "Copy");
    again.setTextPainter(engineText());
    TCHECK(run(again, "text.set", R"({"text":"x","align":"left","warp":{"style":"none"}})").ok());
    TCHECK(qd::photo::run(again, "text.set", all).ok() && again.active()->text == t);
    TCHECK(run(again, "text.set", R"({"from":0,"to":5,"feature":"dlig"})").ok() && again.active()->text.spans[0].look.features.empty());
    // Typed into: the new letters look as the ones before them, unless they are told otherwise.
    TCHECK(run(d, "text.type", R"({"from":5,"to":5,"insert":"!","underline":true})").ok() && lookAt(d.active()->text, 5).weight == 700 && lookAt(d.active()->text, 5).underline && !lookAt(d.active()->text, 4).underline);
    TCHECK(run(d, "text.shape", "{}").ok() && d.active()->kind == Kind::Shape && !d.active()->shape.path.empty());
}

// What a program people work in every day does with the same words: its first line in a box hangs by the letter d, its
// spaces give way before a word does, a long word is cut with a hyphen, and an arc keeps the ends of its lower edge.
TTEST(photo_type_is_set_as_photoshop_sets_it) {
    const auto cuts = [](std::u32string_view w) { return hyphensIn(w); };
    TCHECK(cuts(U"properties") == (std::vector<size_t>{4, 6}) && cuts(U"hyphenation") == (std::vector<size_t>{2, 6}) && cuts(U"table").empty() && cuts(U"كتابات").empty());
    TextSpec s = spec("dam", 100, 400);
    const auto top = [](const TextSpec& t) { auto r = textRaster(t, 1); return r ? r->inked().y : -99; };
    TCHECK(std::abs(top(s)) <= 1);  // the d touches the top of the box
    s.boxWidth = 0;
    TCHECK(top(s) > 5);
    // A line that is a little too long keeps its last word by narrower spaces, when its edges are straight.
    TextSpec p = spec("one two three four five", 40);
    const float whole = wide(p);
    p.boxWidth = whole - 6;
    TCHECK(set(p, false).lines.size() == 2);
    p.para.fill = TextPara::Fill::Start;
    const TextSet kept = set(p, false);
    TCHECK(kept.lines.size() == 1 && std::fabs(kept.lines[0].right - p.boxWidth) < 1);
    // Cut with a hyphen, which is drawn and is no letter of the text.
    TextSpec h = spec("some properties", 40);
    h.boxWidth = wide(h) - 60;
    h.para.fill = TextPara::Fill::Start;
    TCHECK(set(h, false).lines[1].begin == 5);
    h.para.hyphens = true;
    const TextSet cut = set(h, false);
    TCHECK(cut.lines.size() == 2 && (cut.lines[1].begin == 9 || cut.lines[1].begin == 11) && cut.lines.back().end == 15);
    // A line ended by hand: a new line, the same paragraph.
    TextSpec b = spec("one\u2028two\nthree");
    b.para.before = 30;
    const TextSet broken = set(b, false);
    TCHECK(broken.lines.size() == 3 && broken.lines[1].begin == 4 && std::fabs((broken.lines[2].baseline - broken.lines[1].baseline) - (broken.lines[1].baseline - broken.lines[0].baseline) - 30) < 0.5f);
    TextWarp arc{"arc", 0.28f};
    const Point left = bent(arc, {0, 40}, 0, 0, 200, 40), right = bent(arc, {200, 40}, 0, 0, 200, 40), middle = bent(arc, {100, 40}, 0, 0, 200, 40), corner = bent(arc, {0, 0}, 0, 0, 200, 40);
    TCHECK(std::hypot(left.x, left.y - 40) < 0.1f && std::hypot(right.x - 200, right.y - 40) < 0.1f && middle.y < 20 && corner.x < -10);
}

TTEST(photo_type_goes_into_psd_and_comes_back) {
    TextSpec t = spec("Hello wide (world) \\ 𝄞\nمرحبا بكم\u2028سطر", 44);
    dress(t, 6, 10, [](TextLook& l) { l.colour = {200, 30, 40, 255}; l.bolder = l.underline = true; l.tracking = 50; l.raise = 6; l.features = "-liga dlig"; });
    dress(t, 12, 17, [](TextLook& l) { l.script = TextLook::Script::Super; l.pitch = 61; l.wide = 0.8f; l.caps = TextLook::Caps::Small; });
    t.paras = {TextPara{.align = "center"}, TextPara{.align = "right", .left = 12, .first = 7, .before = 9}};
    t.para = t.paras[0];
    t.align = "center";
    t.warp = {"flag", 0.4f, 0.1f, -0.2f, true};
    Affine place{0.8, 0.6, -0.6, 0.8, 120, 80};
    TextSpec back;
    Affine at;
    std::vector<std::string> missing;
    TCHECK(textFromPsd(textToPsd(t, place), 72, back, at, missing));
    TCHECK(back.text == t.text && back.spans.size() == t.spans.size() && back.paras == t.paras && back.warp.style == "flag" && std::fabs(back.warp.bend - 0.4f) < 1e-4f && back.warp.upright);
    for (size_t i = 0; i < std::min(back.spans.size(), t.spans.size()); ++i) {
        TextSpan a = t.spans[i], b = back.spans[i];
        b.look.family = a.look.family;  // the machine may not have it, and says another
        b.look.weight = a.look.weight;
        b.look.italic = a.look.italic;
        TCHECK(a.begin == b.begin && a.end == b.end && a.look == b.look);
    }
    TCHECK(std::fabs(at.a - 0.8) < 1e-5 && std::fabs(at.b - 0.6) < 1e-5 && std::fabs(at.e - 120) < 0.6 && std::fabs(at.f - 80) < 0.6);
    TextSpec box = spec("inside a box", 30, 220);
    box.boxHeight = 90;
    box.para.fill = TextPara::Fill::Start;
    box.para.hyphens = true;
    TCHECK(textFromPsd(textToPsd(box, Affine::move(10, 20)), 300, back, at, missing) && std::fabs(back.boxWidth - 220) < 0.01f && std::fabs(back.boxHeight - 90) < 0.01f && back.para.fill == TextPara::Fill::Start && back.para.hyphens && at == Affine::move(10, 20));
    TCHECK(!textFromPsd(std::vector<uint8_t>(80, 0), 72, back, at, missing));

    // As a file: text again, looking as it did.
    State st;
    st.width = 400;
    st.height = 200;
    Document d(std::move(st), "New");
    d.setTextPainter(engineText(), [](const TextSpec& s, float scale, bool outlines) { return setText(s, scale, outlines); });
    TCHECK(run(d, "text.new", R"({"text":"Type 2027","x":30,"y":120,"baseline":true,"size":60,"colour":"#3366CC"})").ok());
    const std::string path = (std::filesystem::temp_directory_path() / "qd-type.psd").string();
    TCHECK(saveFile(d, path).ok());
    auto o = openFile(path);
    TCHECK(o.ok() && o->state.layers.size() == 1 && o->state.layers[0].kind == Kind::Text && o->state.layers[0].text.text == "Type 2027" && o->state.layers[0].text.size == 60);
    if (o) { Document again(std::move(o->state), "Open"); TCHECK(again.flat({0, 0, 400, 200}) == d.flat({0, 0, 400, 200})); }
    std::filesystem::remove(path);
}

// A fill layer that is a gradient inside an outline, with no pixels of its own in the file: nothing is seen outside of it.
TTEST(photo_psd_gradient_fill_keeps_to_its_outline) {
    PsdOut g;
    g.u32(16);
    g.open("null", 3);
    g.unit("Angl", "#Ang", 90);
    g.choice("Type", "GrdT", "Lnr ");
    g.object("Grad", "Grdn", 5);
    g.words("Nm  ", "Two"); g.choice("GrdF", "GrdF", "CstS"); g.real("Intr", 4096);
    g.list("Clrs", 2);
    for (int i = 0; i < 2; ++i) { g.item("Clrt", 4); g.object("Clr ", "RGBC", 3); g.real("Rd  ", 255 * i); g.real("Grn ", 0); g.real("Bl  ", 0); g.choice("Type", "Clry", "UsrS"); g.whole("Lctn", 4096 * i); g.whole("Mdpn", 50); }
    g.list("Trns", 2);
    for (int i = 0; i < 2; ++i) { g.item("TrnS", 3); g.unit("Opct", "#Prc", 100); g.whole("Lctn", 4096 * i); g.whole("Mdpn", 50); }
    PsdOut v;  // four corners, a quarter in from every side
    v.u32(3); v.u32(0);
    const auto record = [&](int kind, std::initializer_list<int> words) { v.u16(static_cast<uint32_t>(kind)); size_t n = 0; for (const int w : words) { v.u16(static_cast<uint32_t>(w)); ++n; } for (; n < 12; ++n) v.u16(0); };
    record(6, {});
    record(8, {});
    record(0, {4, 1, 1});
    for (const auto& [x, y] : std::initializer_list<std::pair<double, double>>{{0.25, 0.25}, {0.75, 0.25}, {0.75, 0.75}, {0.25, 0.75}}) { v.u16(2); for (int k = 0; k < 3; ++k) { v.u32(static_cast<uint32_t>(y * 16777216)); v.u32(static_cast<uint32_t>(x * 16777216)); } }
    psd::Document f;
    f.width = 600;
    f.height = 600;
    psd::Layer l;
    l.name = "Fill";
    l.blocks["CgEd"] = g.b;  // the writer keeps no such blocks: they go in by names it knows, and are renamed in the file
    l.blocks["infx"] = v.b;
    f.layers.push_back(std::move(l));
    f.compositeRows = [](int, int rows, uint8_t* px) { std::fill_n(px, static_cast<size_t>(rows) * 600 * 4, uint8_t{0}); return true; };
    const std::string path = (std::filesystem::temp_directory_path() / "qd-fill.psd").string();
    TCHECK(psd::save(path, f).ok());
    std::string bytes;
    { std::ifstream in(path, std::ios::binary); bytes.assign(std::istreambuf_iterator<char>(in), {}); }
    for (const auto& [from, to] : std::initializer_list<std::pair<const char*, const char*>>{{"8BIMCgEd", "8BIMGdFl"}, {"8BIMinfx", "8BIMvmsk"}}) if (const auto i = bytes.find(from); i != std::string::npos) bytes.replace(i, 8, to);
    { std::ofstream out(path, std::ios::binary); out << bytes; }
    auto o = openFile(path);
    TCHECK(o.ok() && o->state.layers.size() == 1);
    if (o) {
        const Document d(std::move(o->state), "Open");
        for (const int y : {20, 120, 300, 580}) TCHECK(d.flat({40, y, 1, 1})[3] == 0 && d.flat({560, y, 1, 1})[3] == 0);
        for (const int y : {160, 300, 440}) TCHECK(d.flat({300, y, 1, 1})[3] == 255);
    }
    std::filesystem::remove(path);
}

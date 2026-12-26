// Type: letters that look different from one another, paragraphs, kashida, warps, and where the caret stands. The fonts are
// whatever the machine has, so what is asked is how one result stands to another.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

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

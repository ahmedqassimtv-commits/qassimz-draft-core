// DraftUI themes: md_tokens.json is the source of sizes and colours; the design boards (amber) recolour to the
// file's dark (blue) and light themes through the tokens that hold each colour.
#include <algorithm>
#include <functional>

#include "draftui/BoardColors.h"
#include "draftui/Canvas.h"
#include "draftui/Gauges.h"
#include "draftui/Theme.h"

using namespace draftui;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DTTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DTCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

DTTEST(draftui_theme_reads_the_tokens_file) {
    bool ok = false;
    DTCHECK(parseHexColor("#4069FD", &ok) == rgb(0x4069FD) && ok);
    DTCHECK(parseHexColor("#FFFFFF14", &ok) == rgba(0xFFFFFF14) && ok);
    parseHexColor("blue", &ok);
    DTCHECK(!ok);
    auto t = ThemeTokens::load(QD_SOURCE_DIR "/draftui/tokens/md_tokens.json");
    DTCHECK(t.ok());
    if (!t) return;
    const auto names = t->themes();
    DTCHECK(names.front() == "amber");
    DTCHECK(std::find(names.begin(), names.end(), "dark") != names.end());
    DTCHECK(std::find(names.begin(), names.end(), "light") != names.end());
    DTCHECK(t->color("dark", "background-pasteboard-color") == rgb(0x111111));
    DTCHECK(t->color("light", "background-pasteboard-color") == rgb(0xE9E9E9));
    DTCHECK(t->color("dark", "accent-background-color-default") == rgb(0x4069FD));
    DTCHECK(t->color("amber", "accent-background-color-default") == rgb(0xF0A34A));
    DTCHECK(t->px("radii", "corner-radius-100", 0) == 4);
    DTCHECK(t->px("radii", "no-such-token", 7) == 7);
    DTCHECK(!ThemeTokens::load(QD_SOURCE_DIR "/draftui/tokens/missing.json").ok());
}

DTTEST(draftui_theme_recolours_the_boards) {
    auto t = ThemeTokens::load(QD_SOURCE_DIR "/draftui/tokens/md_tokens.json");
    DTCHECK(t.ok());
    if (!t) return;
    DTCHECK(!t->boardColors("amber"));  // the boards are drawn in amber: nothing to change
    const auto blue = t->boardColors("dark");
    DTCHECK(blue(rgb(0xF0A34A)) == rgb(0x4069FD));      // the accent becomes the file's blue
    DTCHECK(blue(rgb(0x1C1206)) == rgb(0xFFFFFF));      // text on the accent: white on blue
    DTCHECK(blue(rgb(0x1B1B1B)) == rgb(0x1B1B1B));      // the greys stay
    const auto light = t->boardColors("light");
    DTCHECK(light(rgb(0x1B1B1B)) == rgb(0xF8F8F8));     // gray-50 -> light gray-50
    DTCHECK(light(rgb(0x111111)) == rgb(0xFFFFFF));     // gray-25 -> light gray-25
    DTCHECK(light(rgba(0xFFFFFF14)).a() == 0x14 && light(rgba(0xFFFFFF14)).r() == 0);  // dividers turn dark
    const Color between = light(rgb(0x1E1E1E));         // between two steps of the ramp: between their targets
    DTCHECK(between.r() <= 0xF8 && between.r() >= 0xE0);
    DTCHECK(light(rgb(0x7A6FD8)) == rgb(0x7A6FD8));     // clip label colours never change
}

// What a new program gets for nothing: the darkest theme is DraftUI's, and its gauges draw.
DTTEST(draftui_darkest_is_dark_with_its_grounds_taken_down) {
    auto t = ThemeTokens::load(QD_SOURCE_DIR "/draftui/tokens/md_tokens.json");
    DTCHECK(t.ok());
    if (!t) return;
    DTCHECK(t->hasTheme(kDarkest) && !t->hasTheme("no such theme"));
    const auto dark = t->boardColors("dark", "amber"), darkest = t->boardColors(kDarkest, "amber");
    using P = BoardColors;
    DTCHECK(darkest(P::panel).r() < dark(P::panel).r() && darkest(P::control).r() < dark(P::control).r());
    DTCHECK(darkest(P::panel).r() > darkest(P::gutter).r());  // a panel still stands out of the gap
    for (const char* theme : {"dark", "light"}) {  // words on the accent are read on the accent that is there
        DTCHECK(t->boardColors(theme, "amber")(P::onAccent) == P::onAccent);
        DTCHECK(t->boardColors(theme, "blue")(P::onAccent) == t->color(theme, "on-accent-text-color"));
    }
    DTCHECK(darkest(P::text) == dark(P::text) && darkest(P::accent) == dark(P::accent) && darkest(P::meterGreen) == dark(P::meterGreen));
}

DTTEST(draftui_gauges_draw_in_any_program) {
    const Rect g = faderGrip(50, 40);
    DTCHECK(g.x == 44 && g.y == 26 && g.w == 12 && g.h == 28);
    auto made = Canvas::create(120, 100, Scale(1.0f));
    if (!made) return;  // no canvas on this machine
    Canvas& c = *made.value();
    c.begin();
    c.clear(BoardColors::panel);
    drawKnob(c, {.cx = 30, .cy = 30, .radius = 15, .t = 0.7, .fromMiddle = true}, {});
    drawFaderLine(c, 70, 10, 80, {});
    drawFaderGrip(c, 70, 40, false, {});
    drawLevel(c, {.x = 100, .top = 10, .height = 80, .now = 0.9f, .held = 1.0f}, [](double db) { return 10 + float(-db / 60) * 80; }, {});
    DTCHECK(c.end().ok());
}

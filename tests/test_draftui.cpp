// DraftUI foundation: design tokens, design-to-device pixel snapping at 100 % to 300 %, and (Windows) the
// Direct2D / DirectWrite canvas drawing sharp edges and text in Barlow, Azeret Mono and Vazirmatn.
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "draftui/Canvas.h"
#include "draftui/Scale.h"
#include "draftui/Tokens.h"

using namespace draftui;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DUTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DUCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

DUTEST(draftui_tokens_match_the_design_handoff) {
    DUCHECK(kDark.pasteboard == rgb(0x111111));
    DUCHECK(kDark.panel == rgb(0x1E1E1E));
    DUCHECK(kDark.accent == rgb(0xF0A34A));
    DUCHECK(kDark.border.a() == 0x14 && kDark.border.r() == 0xFF);
    DUCHECK(std::size(kLabels) == 16 && kLabels[0].clip == rgb(0x7A6FD8) && kLabels[0].wave == rgb(0x3D3592));
    DUCHECK(Fonts::ui() == "Barlow" && Fonts::numbers() == "Azeret Mono" && Fonts::arabic == "Vazirmatn");
    DUCHECK(Size::trackHeader == 176 && Size::menuBar == 28 && Size::header == 40 && Size::panelGap == 4);
}

DUTEST(draftui_a_line_reads_the_way_its_first_letter_does) {
    DUCHECK(readsFromRight("المشروع: Tour 20"));
    DUCHECK(readsFromRight("3 عناصر"));  // a number does not decide
    DUCHECK(readsFromRight("(لا توجد مقاطع)"));
    DUCHECK(!readsFromRight("Tour 20 مشروع"));
    DUCHECK(!readsFromRight("Émilie — مشروع"));
    DUCHECK(!readsFromRight("00:00:01:00") && !readsFromRight("١٢٣") && !readsFromRight(""));
}

DUTEST(draftui_scale_follows_windows_dpi) {
    DUCHECK(Scale::fromDpi(96).factor() == 1.0f);
    DUCHECK(Scale::fromDpi(120).factor() == 1.25f);
    DUCHECK(Scale::fromDpi(192).factor() == 2.0f);
    DUCHECK(Scale::fromDpi(0).factor() == 1.0f);
    DUCHECK(Scale(0.0f).factor() == 1.0f);
}

DUTEST(draftui_neighbouring_panels_touch_at_every_scale) {
    // Two panels side by side with the 4 px gap, and a panel directly below: at 100, 125, 150, 175, 200, 250
    // and 300 % the gap stays whole pixels and shared edges stay shared.
    for (float f : {1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f}) {
        const Scale s(f);
        const Rect a{0, 0, 333.3f, 200}, b{a.right() + Size::panelGap, 0, 401.7f, 200}, below{0, a.bottom(), 333.3f, 77};
        const PixelRect pa = s.snap(a), pb = s.snap(b), pbelow = s.snap(below);
        DUCHECK(pb.x - (pa.x + pa.w) == s.edge(b.x) - s.edge(a.right()));
        DUCHECK(pbelow.y == pa.y + pa.h);
        DUCHECK(pa.w > 0 && pb.w > 0 && pbelow.h > 0);
    }
}

DUTEST(draftui_one_pixel_lines_stay_whole_pixels) {
    DUCHECK(Scale(1.0f).stroke(1) == 1);
    DUCHECK(Scale(1.25f).stroke(1) == 1);
    DUCHECK(Scale(1.5f).stroke(1) == 2);
    DUCHECK(Scale(2.0f).stroke(1) == 2);
    DUCHECK(Scale(2.0f).stroke(Size::selection) == 3);
    DUCHECK(Scale(0.5f).stroke(1) == 1);  // never thinner than one device pixel
}

#ifdef _WIN32
namespace {
bool near(Color a, Color b, int tol = 2) {
    auto d = [](int x, int y) { return x > y ? x - y : y - x; };
    return d(a.r(), b.r()) <= tol && d(a.g(), b.g()) <= tol && d(a.b(), b.b()) <= tol && d(a.a(), b.a()) <= tol;
}
}  // namespace

DUTEST(draftui_canvas_draws_sharp_edges_at_200_percent) {
    auto made = Canvas::create(200, 100, Scale(2.0f));
    DUCHECK(made.ok());
    if (!made) return;
    Canvas& c = **made;
    c.begin();
    c.clear(kDark.pasteboard);
    c.fillRect({10, 10, 30.25f, 20}, kDark.panel);           // design 10..40.25 -> device 20..81 at 200 %
    c.strokeRect({50, 10, 40, 20}, Size::selection, rgb(0xFFFFFF));
    DUCHECK(c.end().ok());
    DUCHECK(c.pixel(20, 20) == kDark.panel);                  // first device pixel inside: full colour, no blend
    DUCHECK(c.pixel(80, 59) == kDark.panel);                  // last device pixel inside
    DUCHECK(c.pixel(19, 20) == kDark.pasteboard);             // first pixel outside: untouched
    DUCHECK(c.pixel(81, 20) == kDark.pasteboard);
    DUCHECK(c.pixel(100, 30) == rgb(0xFFFFFF));               // 1.5 px frame at 200 % = 3 whole pixels
    DUCHECK(c.pixel(102, 30) == rgb(0xFFFFFF));
    DUCHECK(c.pixel(103, 30) == kDark.pasteboard);
}

DUTEST(draftui_canvas_loads_zt_nature_and_vazirmatn) {
    auto made = Canvas::create(400, 60, Scale(1.0f));
    DUCHECK(made.ok());
    if (!made) return;
    Canvas& c = **made;
    DUCHECK(c.loadFonts(QD_DRAFTUI_FONTS).ok());
    DUCHECK(c.hasFont(Fonts::ui()));
    DUCHECK(c.hasFont(Fonts::numbers()));
    DUCHECK(c.hasFont(Fonts::arabic));
    c.begin();
    c.clear(kDark.panel);
    TextStyle style;
    style.size = TypeSize::title;
    style.color = kDark.accent;
    DUCHECK(c.text("00:01:23:12", {0, 0, 200, 60}, style).ok());
    DUCHECK(c.text("\xD9\x85\xD8\xB4\xD8\xB1\xD9\x88\xD8\xB9", {200, 0, 200, 60}, style).ok());  // "مشروع"
    DUCHECK(c.end().ok());
    int accentLatin = 0, accentArabic = 0;
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 400; ++x)
            if (near(c.pixel(x, y), kDark.accent, 12)) (x < 200 ? accentLatin : accentArabic)++;
    DUCHECK(accentLatin > 40);   // the timecode was drawn, in the accent colour
    DUCHECK(accentArabic > 40);  // and the Arabic word, through the Vazirmatn fallback
}
#else
DUTEST(draftui_canvas_says_it_needs_windows) {
    auto made = Canvas::create(10, 10, Scale(1.0f));
#ifdef QD_UI_PICTURES
    DUCHECK(made.ok());  // a developer's build that draws into pictures
#else
    DUCHECK(!made.ok() && made.error().message.find("Windows") != std::string::npos);
#endif
}
#endif

// The interface fonts are a setting: the families are read from the font files themselves, so a font an update adds
// to the folder is offered by its own name; a name that is set is kept stable for views taken before.
DUTEST(draftui_interface_fonts_come_from_the_fonts_folder) {
    const auto fams = fontFamiliesIn(QD_DRAFTUI_FONTS);
    auto has = [&](std::string_view f) { return std::find(fams.begin(), fams.end(), f) != fams.end(); };
    DUCHECK(has("Barlow") && has("Azeret Mono") && has("Vazirmatn") && has("ZT Nature"));
    DUCHECK(std::is_sorted(fams.begin(), fams.end()));
    DUCHECK(fontFamiliesIn("/no/such/folder").empty());
    const std::string_view before = Fonts::ui();
    Fonts::set("ZT Nature", "");
    DUCHECK(Fonts::ui() == "ZT Nature" && Fonts::numbers() == "Azeret Mono");
    DUCHECK(before == "Barlow");  // a view taken earlier still reads its name
    Fonts::reset();
    DUCHECK(Fonts::ui() == "Barlow" && Fonts::numbers() == "Azeret Mono");
}

// Thmanyah Sans is the default where a build carries it, and only there; a font chosen by hand still wins.
DUTEST(draftui_house_font_is_the_default_where_it_is) {
    const std::vector<std::string> with{"Barlow", "thmanyah sans"}, without{"Barlow"};
    Fonts::offer(with);
    Fonts::reset();
    DUCHECK(Fonts::ui() == Fonts::house && Fonts::numbers() == Fonts::house);
    DUCHECK(Fonts::evenDigits("00:01:02:03") && Fonts::evenDigits("-12") && !Fonts::evenDigits("A1") && !Fonts::evenDigits("-"));
    Fonts::set("Barlow", "Azeret Mono");
    DUCHECK(Fonts::ui() == "Barlow" && Fonts::numbers() == "Azeret Mono" && !Fonts::evenDigits("12"));
    Fonts::offer(without);
    Fonts::reset();
    DUCHECK(Fonts::ui() == "Barlow" && Fonts::numbers() == "Azeret Mono" && !Fonts::evenDigits("12"));
}

// Barlow's 1 is narrower than its 0, like Thmanyah's: even digits make every timecode as wide as the next one.
DUTEST(draftui_even_digits_do_not_shake) {
    auto made = Canvas::create(200, 60, Scale(1.0f));
    if (!made) return;
    Canvas& c = **made;
    DUCHECK(c.loadFonts(QD_DRAFTUI_FONTS).ok());
    TextStyle st;
    st.family = "Barlow";
    st.size = TypeSize::timecodePanel;
    DUCHECK(std::fabs(c.measureText("11:11", st) - c.measureText("00:00", st)) > 4);
    st.evenDigits = true;
    DUCHECK(std::fabs(c.measureText("11:11", st) - c.measureText("00:00", st)) < 1);
    DUCHECK(std::fabs(c.measureText("11:11", st) - c.measureText("48:37", st)) < 1);
}

// Where the letters of a line stand: from the left in English, from the right in Arabic.
DUTEST(draftui_letters_know_their_places) {
    auto made = Canvas::create(400, 60, Scale(1.5f));
    if (!made) return;
    auto& c = *made.value();
    DUCHECK(c.loadFonts(QD_DRAFTUI_FONTS).ok());
    TextStyle st;
    st.size = 12;
    const auto latin = c.letters("Job 1", st);
    DUCHECK(latin.size() == 5 && latin[0].first == 0 && latin[4].next == 5);
    for (std::size_t i = 0; i < latin.size(); ++i) DUCHECK(latin[i].first < latin[i].second);
    DUCHECK(std::fabs(latin.back().second - c.measureText("Job 1", st)) < 1.0f);
    const auto arabic = c.letters("\u0645\u0634\u0647\u062F", st);
    DUCHECK(arabic.size() == 4 && arabic[1].at == 2 && arabic[3].next == 8);
    for (std::size_t i = 0; i < arabic.size(); ++i) DUCHECK(arabic[i].first > arabic[i].second);
    DUCHECK(arabic[0].first > arabic[3].first && std::fabs(arabic[3].second) < 0.01f);
    DUCHECK(c.letters("", st).empty());
}

// The canvas may be the last one on its thread that uses COM: it lets go of everything before it says so.
DUTEST(draftui_a_canvas_closes_down_in_order) {
    int drawn = 0;
    for (int i = 0; i < 3; ++i)
        std::thread([&drawn] {
            auto made = Canvas::create(64, 64, Scale(1.0f));
            if (!made) return;
            made.value()->begin();
            made.value()->clear(rgb(0x111111));
            (void)made.value()->drawSvg(std::string(QD_SOURCE_DIR) + "/draftui/icons/sequence.svg", {8, 8, 24, 24}, rgb(0xF0A34A));
            drawn += made.value()->end().ok();
        }).join();
    DUCHECK(drawn == 0 || drawn == 3);
}

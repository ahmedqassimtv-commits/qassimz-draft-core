// DraftUI controls: every state of the C-Button, C-Field and C-Toggle boards, and (Windows) the pixels they draw.
#include <functional>

#include "draftui/Controls.h"

using namespace draftui;
using CC = ControlColors;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DCTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DCCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

DCTEST(draftui_buttons_follow_the_button_board) {
    const auto p = buttonStyle(ButtonKind::Primary, State::Default);
    DCCHECK(p.height == 24 && p.radius == 12 && p.paddingX == 12 && p.fontSize == 12 && p.weight == Weight::SemiBold);
    DCCHECK(p.fill == rgb(0xF0A34A) && p.text == rgb(0x1C1206));
    DCCHECK(buttonStyle(ButtonKind::Primary, State::Hover).fill == rgb(0xF5B366));
    DCCHECK(buttonStyle(ButtonKind::Primary, State::Pressed).fill == rgb(0xD98D35));
    const auto pd = buttonStyle(ButtonKind::Primary, State::Disabled);
    DCCHECK(pd.fill == rgb(0x3A3A3A) && pd.text == rgb(0x6D6D6D));
    const auto pm = buttonStyle(ButtonKind::Primary, State::Default, ButtonSize::M);
    DCCHECK(pm.height == 32 && pm.radius == 16 && pm.paddingX == 16 && pm.fontSize == 14);

    DCCHECK(buttonStyle(ButtonKind::Secondary, State::Default).fill == rgb(0x2C2C2C));
    DCCHECK(buttonStyle(ButtonKind::Secondary, State::Default).text == rgb(0xF2F2F2));
    DCCHECK(buttonStyle(ButtonKind::Secondary, State::Hover).fill == rgb(0x3A3A3A));
    DCCHECK(buttonStyle(ButtonKind::Secondary, State::Hover).text == rgb(0xFFFFFF));
    DCCHECK(buttonStyle(ButtonKind::Secondary, State::Pressed).fill == rgb(0x444444));
    DCCHECK(buttonStyle(ButtonKind::Secondary, State::Disabled).text == rgb(0x6D6D6D));

    const auto o = buttonStyle(ButtonKind::Outline, State::Default);
    DCCHECK(o.fill.a() == 0 && o.ring.width == 1.5f && o.ring.color == rgb(0xAFAFAF));
    DCCHECK(buttonStyle(ButtonKind::Outline, State::Hover).fill == rgba(0xFFFFFF12));
    DCCHECK(buttonStyle(ButtonKind::Outline, State::Pressed).fill == rgba(0xFFFFFF1F));
    DCCHECK(buttonStyle(ButtonKind::Outline, State::Hover).ring.color == rgb(0xDBDBDB));
    DCCHECK(buttonStyle(ButtonKind::Outline, State::Disabled).ring.color == rgb(0x444444));

    const auto d = buttonStyle(ButtonKind::Dialog, State::Default);
    DCCHECK(d.height == 26 && d.radius == 4 && d.paddingX == 16 && d.fontSize == 14);
    DCCHECK(d.ring.width == 1 && d.ring.color == rgba(0xFFFFFF1A));
    DCCHECK(buttonStyle(ButtonKind::Dialog, State::Hover).ring.color == rgba(0xFFFFFF26));
    DCCHECK(buttonStyle(ButtonKind::Dialog, State::Pressed).ring.width == 0);
}

DCTEST(draftui_fields_follow_the_field_board) {
    const auto t = fieldStyle(FieldKind::Text, State::Default);
    DCCHECK(t.height == 24 && t.radius == 4 && t.paddingX == 8 && t.fontSize == 12);
    DCCHECK(t.fill == rgb(0x111111) && t.text == rgb(0xDBDBDB));
    DCCHECK(t.ring.width == 1 && t.ring.color == rgba(0xFFFFFF14));
    DCCHECK(fieldStyle(FieldKind::Text, State::Hover).ring.color == rgba(0xFFFFFF33));
    const auto f = fieldStyle(FieldKind::Dropdown, State::Focused);
    DCCHECK(f.ring.width == 1.5f && f.ring.color == rgb(0xF0A34A));
    const auto off = fieldStyle(FieldKind::Search, State::Disabled);
    DCCHECK(off.fill == rgb(0x1B1B1B) && off.text == rgb(0x6D6D6D));
    DCCHECK(fieldStyle(FieldKind::QuietDropdown, State::Default).fill.a() == 0);
    DCCHECK(fieldStyle(FieldKind::QuietDropdown, State::Default).ring.width == 0);
    DCCHECK(fieldStyle(FieldKind::QuietDropdown, State::Hover).fill == rgb(0x2C2C2C));
    DCCHECK(fieldStyle(FieldKind::QuietDropdown, State::Focused).ring.color == rgb(0xF0A34A));
}

#ifdef _WIN32
namespace {
bool near(Color a, Color b, int tol = 3) {
    auto d = [](int x, int y) { return x > y ? x - y : y - x; };
    return d(a.r(), b.r()) <= tol && d(a.g(), b.g()) <= tol && d(a.b(), b.b()) <= tol;
}
int count(const Canvas& c, const Rect& area, Color colour, int tol = 24) {
    int n = 0;
    const PixelRect p = c.scale().snap(area);
    for (int y = p.y; y < p.y + p.h; ++y)
        for (int x = p.x; x < p.x + p.w; ++x)
            if (near(c.pixel(x, y), colour, tol)) ++n;
    return n;
}
}  // namespace

DCTEST(draftui_controls_draw_their_board_colours) {
    for (float f : {1.0f, 2.0f}) {
        auto made = Canvas::create(int(300 * f), int(120 * f), Scale(f));
        DCCHECK(made.ok());
        if (!made) return;
        Canvas& c = **made;
        DCCHECK(c.loadFonts(QD_DRAFTUI_FONTS).ok());
        c.begin();
        c.clear(kDark.panel);
        const auto primary = buttonStyle(ButtonKind::Primary, State::Default);
        const float w = buttonWidth(c, "Export", primary);
        DCCHECK(w > 2 * primary.paddingX + 20 && w < 2 * primary.paddingX + 60);  // "Export" at 12 px
        DCCHECK(drawButton(c, {10, 10, w, primary.height}, "Export", primary).ok());
        const auto field = fieldStyle(FieldKind::Text, State::Focused);
        DCCHECK(drawField(c, {10, 50, 160, field.height}, "Aswan Diaries", field).ok());
        drawCheckBox(c, 200, 10, Check::On, false);
        drawSwitch(c, 230, 10, true, false);
        drawRadio(c, 200, 40, true, false);
        DCCHECK(drawTrackToggle(c, 230, 40, TrackToggleKind::Solo, true, false).ok());
        DCCHECK(c.end().ok());

        // The pill's middle is the accent, and its dark label is drawn on it.
        DCCHECK(c.pixel(c.scale().edge(14), c.scale().edge(22)) == kDark.accent);
        DCCHECK(count(c, {10, 10, w, 24}, kDark.onAccent, 40) > int(20 * f * f));
        // The pill's corner is round: the panel shows through at the corner pixel.
        DCCHECK(near(c.pixel(c.scale().edge(10), c.scale().edge(10)), kDark.panel, 40));
        // The focused field: amber ring on its left edge, #111111 inside, its text drawn.
        DCCHECK(near(c.pixel(c.scale().edge(10), c.scale().edge(62)), kDark.accent, 30));
        DCCHECK(c.pixel(c.scale().edge(150), c.scale().edge(62)) == kDark.pasteboard);
        DCCHECK(count(c, {18, 50, 140, 24}, kDark.text, 40) > int(30 * f * f));
        // Checkbox amber with a dark check; switch on: amber track, dark knob on the right.
        DCCHECK(c.pixel(c.scale().edge(201.5f), c.scale().edge(11.5f)) == kDark.accent);
        DCCHECK(count(c, {200, 10, 14, 14}, kDark.onAccent, 40) > int(4 * f * f));
        DCCHECK(c.pixel(c.scale().edge(233), c.scale().edge(17)) == kDark.accent);
        DCCHECK(near(c.pixel(c.scale().edge(249), c.scale().edge(17)), kDark.onAccent, 10));
        // Radio selected: 4 px amber ring, panel in the centre.
        DCCHECK(near(c.pixel(c.scale().edge(201.5f), c.scale().edge(47)), kDark.accent, 30));
        DCCHECK(near(c.pixel(c.scale().edge(207), c.scale().edge(47)), kDark.panel, 30));
        // Solo on: yellow square.
        DCCHECK(c.pixel(c.scale().edge(231.5f), c.scale().edge(41.5f)) == kDark.warning);
    }
}
#endif

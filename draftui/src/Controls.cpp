// DraftUI - buttons, fields and toggles, from the C-Button, C-Field and C-Toggle boards of FilmDraft Pro 2027.
#include "draftui/Controls.h"

#include "draftui/Flow.h"

namespace draftui {
namespace {
using CC = ControlColors;

Color transparent() { return {0}; }

qd::Result<void> drawBox(Canvas& canvas, const Rect& r, std::string_view label, const BoxStyle& s, Align align) {
    if (s.fill.a() != 0) canvas.fillRoundRect(r, s.radius, s.fill);
    if (s.ring.width > 0) canvas.strokeRoundRect(r, s.radius, s.ring.width, s.ring.color);
    if (label.empty()) return {};
    TextStyle t;
    t.size = s.fontSize;
    t.weight = s.weight;
    t.color = s.text;
    t.align = align;
    return canvas.text(label, {r.x + s.paddingX, r.y, r.w - 2 * s.paddingX, r.h}, t);
}
}  // namespace

BoxStyle buttonStyle(ButtonKind kind, State state, ButtonSize size) {
    BoxStyle s;
    const bool m = size == ButtonSize::M;
    s.height = m ? Size::controlM : Size::controlS;
    s.radius = s.height / 2;  // pill: radius = height / 2
    s.paddingX = m ? 16.0f : 12.0f;
    s.fontSize = m ? TypeSize::body : TypeSize::ui;
    const bool hover = state == State::Hover, pressed = state == State::Pressed, off = state == State::Disabled;
    switch (kind) {
    case ButtonKind::Primary:
        s.weight = Weight::SemiBold;
        s.fill = off ? kDark.controlHover : pressed ? CC::accentPressed : hover ? CC::accentHover : kDark.accent;
        s.text = off ? CC::disabledText : kDark.onAccent;
        break;
    case ButtonKind::Secondary:
        s.fill = pressed ? CC::pressed : hover ? kDark.controlHover : kDark.control;
        s.text = off ? CC::disabledText : (hover || pressed) ? CC::white : kDark.textStrong;
        break;
    case ButtonKind::Outline:
        s.fill = pressed ? CC::outlineFillPressed : hover ? CC::outlineFillHover : transparent();
        s.text = off ? CC::disabledText : (hover || pressed) ? CC::white : kDark.textStrong;
        s.ring = {1.5f, off ? CC::pressed : (hover || pressed) ? CC::outlineRingHover : CC::outlineRing};
        break;
    case ButtonKind::Dialog:
        s.height = 26;
        s.radius = Size::radiusS;
        s.paddingX = 16;
        s.fontSize = TypeSize::body;
        s.fill = pressed ? CC::pressed : hover ? kDark.controlHover : kDark.control;
        s.text = off ? CC::disabledText : (hover || pressed) ? CC::white : kDark.textStrong;
        if (!pressed) s.ring = {1, hover ? CC::dialogRingHover : CC::dialogRing};
        break;
    }
    return s;
}

float buttonWidth(Canvas& canvas, std::string_view label, const BoxStyle& style) {
    TextStyle t;
    t.size = style.fontSize;
    t.weight = style.weight;
    return canvas.measureText(label, t) + 2 * style.paddingX;
}

qd::Result<void> drawButton(Canvas& canvas, const Rect& r, std::string_view label, const BoxStyle& style) {
    return drawBox(canvas, r, label, style, Align::Center);
}

BoxStyle fieldStyle(FieldKind kind, State state) {
    BoxStyle s;
    s.height = Size::controlS;
    s.radius = Size::radiusS;
    s.paddingX = 8;
    s.fontSize = TypeSize::ui;
    const bool off = state == State::Disabled;
    s.text = off ? CC::disabledText : kDark.text;
    const Ring focus{Size::focusRing, kDark.accent};
    if (kind == FieldKind::QuietDropdown) {
        s.fill = state == State::Hover ? kDark.control : transparent();
        if (state == State::Focused) s.ring = focus;
        return s;
    }
    s.fill = off ? kDark.bar : kDark.pasteboard;
    s.ring = state == State::Focused ? focus : Ring{1, state == State::Hover ? CC::ringHover : kDark.border};
    return s;
}

qd::Result<void> drawField(Canvas& canvas, const Rect& r, std::string_view text, const BoxStyle& style) {
    return drawBox(canvas, r, text, style, Align::Leading);
}

void drawColourSquare(Canvas& canvas, float x, float centre, float size, Color colour) {
    const float px = 1 / canvas.scale().factor(), edge = std::max(px, canvas.onPixel(1));
    const float side = std::max(3 * edge, canvas.onPixel(size)), x0 = canvas.onPixel(x), y0 = canvas.onPixel(centre - side / 2);
    canvas.fillRect({x0, y0, side, side}, rgba(0x000000A6));
    canvas.fillRect({x0 + edge, y0 + edge, side - 2 * edge, side - 2 * edge}, colour);
}

void drawCheckBox(Canvas& canvas, float x, float y, Check value, bool disabled) {
    const Rect box{x, y, 14, 14};
    if (value == Check::Off) {
        canvas.strokeRoundRect(box, 3, 1.5f, disabled ? CC::pressed : kDark.textFaint);
        return;
    }
    canvas.fillRoundRect(box, 3, disabled ? CC::pressed : kDark.accent);
    const Color mark = disabled ? CC::disabledText : kDark.onAccent;
    if (value == Check::Mixed) {
        canvas.fillRect({x + 3, y + 6, 8, 2}, mark);
    } else {
        canvas.polyline({{x + 3.5f, y + 7.2f}, {x + 6, y + 9.7f}, {x + 10.5f, y + 4.5f}}, 1.6f, mark);
    }
}

void drawSwitch(Canvas& canvas, float x, float y, bool on, bool disabled) {
    canvas.fillRoundRect({x, y, 26, 14}, 7, disabled ? CC::pressed : on ? kDark.accent : CC::pressed);
    const float knobX = on ? x + 14 : x + 2;
    canvas.fillRoundRect({knobX, y + 2, 10, 10}, 5, disabled ? CC::disabledText : on ? kDark.onAccent : kDark.text);
}

void drawSwitch(Canvas& canvas, const Rect& track, float on, float held, const SwitchColors& c) {
    const float round = track.h / 2, off = track.h - 8, full = track.h - 6;
    canvas.fillRoundRect(track, round, blend(c.offFill, c.on, on));
    if (on < 1) canvas.strokeRoundRect(track, round, 2, blend(c.off, c.on, on));
    // Drawn at rest where it stands when the switch is on, and brought from there: between pixels it goes evenly.
    const Rect handle{track.right() - round - full / 2, track.y + 3, full, full};
    const float size = (off + (full - off) * on) / full * (1 - (1 - motion::pressedScale(full, full)) * held);
    canvas.pushMoved({.about = handle, .scale = size, .dx = -(track.w - track.h) * (1 - on)});
    canvas.fillRoundRect(handle, full / 2, blend(c.off, c.onHandle, on));
    canvas.popMoved();
}

void drawRadio(Canvas& canvas, float x, float y, bool selected, bool disabled) {
    const Rect box{x, y, 14, 14};
    if (selected && !disabled) canvas.strokeRoundRect(box, 7, 4, kDark.accent);
    else canvas.strokeRoundRect(box, 7, 1.5f, disabled ? CC::pressed : kDark.textFaint);
}

qd::Result<void> drawTrackToggle(Canvas& canvas, float x, float y, TrackToggleKind kind, bool on, bool disabled) {
    const Rect box{x, y, 18, 18};
    const char* letter = kind == TrackToggleKind::Mute ? "M" : kind == TrackToggleKind::Solo ? "S" : "R";
    Color text = disabled ? CC::pressed : kDark.textMuted;
    if (on && !disabled) {
        const Color fill = kind == TrackToggleKind::Mute   ? kDark.accent
                           : kind == TrackToggleKind::Solo ? kDark.warning
                                                           : kDark.negative;
        canvas.fillRoundRect(box, 3, fill);
        text = kind == TrackToggleKind::Record ? CC::white : kDark.onAccent;
    }
    TextStyle t;
    t.size = 10;
    t.weight = Weight::SemiBold;
    t.align = Align::Center;
    t.color = text;
    return canvas.text(letter, box, t);
}

}  // namespace draftui

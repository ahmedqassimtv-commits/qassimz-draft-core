#pragma once
// DraftUI - buttons, fields and toggles (design boards C-Button, C-Field, C-Toggle). Each control has a style
// function that turns its kind and state into exactly the colours and sizes of its board, and a draw function that
// paints it on a Canvas. The style functions are plain data, so every state of every board is checked in tests.
#include <string_view>

#include "draftui/Canvas.h"

namespace draftui {

enum class State { Default, Hover, Pressed, Focused, Disabled };

// The border the boards draw as an inset ring (box-shadow: inset 0 0 0 <width> <color>); width 0 = none.
struct Ring {
    float width = 0;
    Color color{0};
};

struct BoxStyle {
    float height = 0, radius = 0, paddingX = 0, fontSize = 0;
    Color fill{0}, text{0};  // fill alpha 0 = transparent
    Ring ring;
    Weight weight = Weight::Regular;
};

// ---------------------------------------------------------------- buttons (C-Button)
enum class ButtonKind { Primary, Secondary, Outline, Dialog };
enum class ButtonSize { S, M };  // 24 / 32 px high; Dialog buttons are 26 px and square-cornered (radius 4)

BoxStyle buttonStyle(ButtonKind kind, State state, ButtonSize size = ButtonSize::S);
// Width that fits `label` in the style's font plus its padding, in design px (Windows measures the text).
float buttonWidth(Canvas& canvas, std::string_view label, const BoxStyle& style);
qd::Result<void> drawButton(Canvas& canvas, const Rect& r, std::string_view label, const BoxStyle& style);

// ---------------------------------------------------------------- fields (C-Field)
enum class FieldKind { Text, Dropdown, QuietDropdown, Search };

BoxStyle fieldStyle(FieldKind kind, State state);
qd::Result<void> drawField(Canvas& canvas, const Rect& r, std::string_view text, const BoxStyle& style);

// ---------------------------------------------------------------- toggles (C-Toggle)
enum class Check { Off, On, Mixed };
enum class TrackToggleKind { Mute, Solo, Record };

// A square of a colour that is chosen from a list, `size` high about `centre`: on whole pixels with a dark edge, so it is as
// sharp at 125 % as at 100 % and a pale colour ends where it ends.
void drawColourSquare(Canvas& canvas, float x, float centre, float size, Color colour);
void drawCheckBox(Canvas& canvas, float x, float y, Check value, bool disabled);  // 14 x 14
void drawSwitch(Canvas& canvas, float x, float y, bool on, bool disabled);        // 26 x 14, knob 10
// The same switch on its way: `on` 0..1 is how far the handle has gone, `held` 0..1 how far it is pressed. The handle is
// smaller while the switch is off, and grows as it travels (Spectrum 2's switch).
struct SwitchColors { Color offFill, off, on, onHandle; };  // the track's ground, its ring and handle, then those when on
void drawSwitch(Canvas& canvas, const Rect& track, float on, float held, const SwitchColors& colors);
void drawRadio(Canvas& canvas, float x, float y, bool selected, bool disabled);   // 14 x 14
// The M / S / R buttons of a track header (18 x 18): mute amber, solo yellow, record red when on.
qd::Result<void> drawTrackToggle(Canvas& canvas, float x, float y, TrackToggleKind kind, bool on, bool disabled);

// Colours the boards use beyond the palette (states of controls).
struct ControlColors {
    static constexpr Color accentHover = rgb(0xF5B366), accentPressed = rgb(0xD98D35);
    static constexpr Color pressed = rgb(0x444444), disabledText = rgb(0x6D6D6D), white = rgb(0xFFFFFF);
    static constexpr Color ringHover = rgba(0xFFFFFF33), outlineRing = rgb(0xAFAFAF), outlineRingHover = rgb(0xDBDBDB);
    static constexpr Color outlineFillHover = rgba(0xFFFFFF12), outlineFillPressed = rgba(0xFFFFFF1F);
    static constexpr Color dialogRing = rgba(0xFFFFFF1A), dialogRingHover = rgba(0xFFFFFF26);
};

}  // namespace draftui

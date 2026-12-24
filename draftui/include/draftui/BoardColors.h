#pragma once
// DraftUI - the colours every program is drawn with, by what they are for. They are the design boards' own (the dark
// theme with the amber accent); a program draws with these names and passes each through ThemeTokens::boardColors, which
// turns them into the theme and the accent the person chose. So a new program has every theme without one line about it,
// and spells no colour of its own except what only it draws.
#include "draftui/Tokens.h"

namespace draftui {

struct BoardColors {
    static constexpr Color pasteboard = rgb(0x111111), bar = rgb(0x1B1B1B), panel = rgb(0x1E1E1E);
    // The window's own gap, between panels, is not the picture's margin. Both were #111111, so the space around a
    // monitor's picture and the space between two panels were the same emptiness and the eye joined the panels into one
    // surface whatever the gap's width. The letterbox stays #111111 because it belongs to the picture; the gap is the
    // window showing through and is darker than everything it separates: panel #1E1E1E, letterbox #111111, this black.
    static constexpr Color gutter = rgb(0x000000);
    // The light theme needs the same relationship, not the same number: its pasteboard is #FFFFFF and its panels #F5F5F5,
    // so a near-black gap would be a hole. This is two steps of the light ramp below the panel - darker than the panel
    // and darker than the picture's white margin, which is the whole point of the value.
    static constexpr Color gutterLight = rgb(0xDCDCDC);
    // The panel ring is the divider's own value, white at 12 %, not the boards' 4 %: at 4 % the ring over a #1E1E1E
    // panel is #272727 against the #111111 gutter - 8 levels of 255 - and beside a monitor whose letterbox is also
    // #111111 the separation disappears completely. The geometry is unchanged: the gutter is still the layout's 4 px
    // and the ring is still 1 px. Only the value moves, and only for panels - a dialog's frame and a Home card keep
    // panelRing, because they are not panels and their screens are already agreed.
    static constexpr Color barBorder = rgba(0xFFFFFF0F), panelRing = rgba(0xFFFFFF0A), panelEdge = rgba(0xFFFFFF1F),
                         divider = rgba(0xFFFFFF1F);
    static constexpr Color textStrong = rgb(0xF2F2F2), text = rgb(0xDBDBDB), textMuted = rgb(0xAFAFAF);
    static constexpr Color textFaint = rgb(0x8A8A8A), textOff = rgb(0x6D6D6D);
    static constexpr Color accent = rgb(0xF0A34A), onAccent = rgb(0x1C1206), accentSoft = rgba(0xF0A34A33);
    static constexpr Color accentRange = rgba(0xF0A34A66), dropFill = rgba(0xF0A34A40);
    static constexpr Color control = rgb(0x2C2C2C), controlRaised = rgb(0x3A3A3A), field = rgb(0x111111);
    static constexpr Color pill = rgb(0x2A2A2A), pillRing = rgba(0xFFFFFF1A), fieldRing = rgba(0xFFFFFF14);
    static constexpr Color track = rgb(0x1A1A1A), trackLine = rgba(0xFFFFFF0A), trackSplit = rgba(0xFFFFFF26);
    static constexpr Color rulerMajor = rgba(0xFFFFFF66), rulerMinor = rgba(0xFFFFFF33), clipRing = rgba(0x0000004D);
    static constexpr Color clipSelectedFill = rgba(0xFFFFFF1F), white = rgb(0xFFFFFF), black = rgb(0x000000);
    static constexpr Color badge = rgba(0x000000B3), sliderTrack = rgb(0x444444), knobFill = rgb(0x1B1B1B);
    static constexpr Color hoverFill = rgba(0xFFFFFF12), meterBack = rgb(0x111111), peak = rgb(0xE8C23A);
    static constexpr Color meterGreen = rgb(0x099D59), meterYellow = rgb(0xE8C23A), meterRed = rgb(0xDF3422);
    static constexpr Color renderGreen = rgb(0x099D59), renderYellow = rgb(0xE8C23A), renderRed = rgb(0xDF3422);
};

}  // namespace draftui

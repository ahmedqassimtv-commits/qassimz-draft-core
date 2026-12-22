#pragma once
// FilmDraft Pro 2027 - the sizes and colours of the editing screen, read off the design boards (Main, C-Panel,
// C-Tabs, C-Menu, C-Transport, C-TrackHeader, C-Ruler, C-Clip, C-MeterScroll, C-ToolButton, C-Slider, Docking).
// Each value names the board it comes from; colours are the boards' own (the amber theme) and are mapped to the
// chosen theme when drawn.
#include "draftui/Theme.h"
#include "draftui/Tokens.h"

namespace fd {
using draftui::Color;
using draftui::rgb;
using draftui::rgba;

struct C {  // colours (boards)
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

struct S {  // sizes (design px)
    // Board Main: menu bar 28 + 1 px border, header 40 + 1 px border, 4 px around and between panel groups.
    static constexpr float menuBar = 29, header = 41;
    static constexpr float hintStrip = 22;  // what the pointer can do, and what is being worked on, under the panels
    // C-Tabs / Main: panel tabs 30 high, text 12 at 8 px, first tab at 10 px, 16 px between, underline 1 px at 26.
    // A width left over after fixed parts have taken their share, never negative and never so small that a label is a
    // single character: a panel can be dragged narrower than the sum of its own offsets, and a negative box draws text
    // backwards across the panel beside it.
    static float fit(float left) { return left < 24.0f ? 24.0f : left; }

    static constexpr float tabRow = 30, tabTextY = 6, tabX = 12, tabGap = 22, tabUnderlineY = 23, tabMenuIcon = 13;
    static constexpr float panelRadius = 4, smallPanelRadius = 6;
    // Monitors (Main, C-MonitorFooter, C-Transport): picture to 313, footer rows at 317 / 341 / 360.
    static constexpr float monitorFooter = 79;
    // Timeline (Main, C-TrackHeader, C-Ruler): ruler + toolbar 85, scrollbar 14.
    static constexpr float timelineTop = 85, vScroll = 14, hScroll = 12;
    // What the design file (draftui/tokens/md_tokens.json) says, read when the program starts: Editor::load calls
    // take(). The numbers here are the file's own, for a program that cannot find it; a test keeps the two the same.
    static inline float panelGutter = 4;   // spacing-75: between two panels
    static inline float frameMargin = 2;   // spacing-50: round all the panels
    static inline float monitorSide = 20;  // spacing-350: either side of a monitor's picture
    static inline float control = 24;      // base-height-s: a tool, a timeline button, one step of a track's header
    static inline float controlGap = 8;    // spacing-100: between two of them
    static inline float stripInset = 12;   // spacing-200: either side of the tools, and before the first button of a row
    static inline float stripTop = 16;     // spacing-300: above the first tool
    static inline float trackHeight = 40;  // base-height-l: a track, picture or sound, before anyone changes it
    static inline float trackLine = 4;     // border-width-400: between the picture tracks and the sound
    // The drawings are 24 units with about 3 left clear round the ink, so 22 gives a tool 16 px of ink in its 24.
    static constexpr float toolIcon = 22, smallIcon = 18;
    static void take(const draftui::ThemeTokens& t) {
        panelGutter = t.px("spacing", "spacing-75", panelGutter);
        frameMargin = t.px("spacing", "spacing-50", frameMargin);
        monitorSide = t.px("spacing", "spacing-350", monitorSide);
        control = t.px("sizing", "base-height-s", control);
        controlGap = t.px("spacing", "spacing-100", controlGap);
        stripInset = t.px("spacing", "spacing-200", stripInset);
        stripTop = t.px("spacing", "spacing-300", stripTop);
        trackHeight = t.px("sizing", "base-height-l", trackHeight);
        trackLine = t.px("borders", "border-width-400", trackLine);
    }
    // A track's header is steps of one control: patch, lock, target, sync, eye or mute, solo, microphone.
    static float trackHeaders() { return control * 8.5f; }
    static float headerStep(int i) { return stripInset + control * float(i); }  // where step i begins
    // Project (Main): tiles 111 x 62, 117 / 89 apart, footer 31.
    static constexpr float tileW = 114, tileH = 64;
};

}  // namespace fd

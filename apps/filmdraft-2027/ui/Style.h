#pragma once
// FilmDraft Pro 2027 - the sizes and colours of the editing screen, read off the design boards (Main, C-Panel,
// C-Tabs, C-Menu, C-Transport, C-TrackHeader, C-Ruler, C-Clip, C-MeterScroll, C-ToolButton, C-Slider, Docking).
// Each value names the board it comes from; colours are the boards' own (the amber theme) and are mapped to the
// chosen theme when drawn.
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
    // window showing through and is darker than everything it separates: panel #1E1E1E, letterbox #111111, this #050505.
    static constexpr Color gutter = rgb(0x050505);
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
    static constexpr float menuBar = 29, header = 41, frameMargin = 4;
    static constexpr float hintStrip = 18;  // what the pointer can do, and what is being worked on, under the panels
    // C-Tabs / Main: panel tabs 30 high, text 12 at 8 px, first tab at 10 px, 16 px between, underline 1 px at 26.
    // A width left over after fixed parts have taken their share, never negative and never so small that a label is a
    // single character: a panel can be dragged narrower than the sum of its own offsets, and a negative box draws text
    // backwards across the panel beside it.
    static float fit(float left) { return left < 24.0f ? 24.0f : left; }

    static constexpr float tabRow = 30, tabTextY = 8, tabX = 10, tabGap = 16, tabUnderlineY = 26, tabMenuIcon = 13;
    static constexpr float panelRadius = 4, smallPanelRadius = 6;
    // Monitors (Main, C-MonitorFooter, C-Transport): picture to 313, footer rows at 317 / 341 / 360.
    static constexpr float monitorFooter = 79;
    // Timeline (Main, C-TrackHeader, C-Ruler): headers 164, ruler + toolbar 85, scrollbar 14.
    static constexpr float trackHeaders = 164, timelineTop = 85, vScroll = 14, hScroll = 12;
    // The gap between two panels, in design pixels, in one place: the workspace layout was written out three times as
    // the literal 4 (Editor.cpp twice, Frame.cpp once), so widening it meant finding all three and a fourth written
    // later would have been 4 again. The owner has overruled the board's 4 twice: at 4 the gutter is the same colour
    // as the monitors' letterbox and the panels read as one surface.
    static constexpr float panelGutter = 8;
    static constexpr float trackCollapsed = 29, trackVideoExpanded = 52, trackAudioExpanded = 53, trackAudio = 42;
    // Project (Main): tiles 111 x 62, 117 / 89 apart, footer 31.
    static constexpr float tileW = 111, tileH = 62, tileStepX = 117, tileStepY = 89, projectFooter = 31;
    // Properties (Main): rows 28, labels at 10, controls at 114, values end 32 px from the right.
    static constexpr float propRow = 28, propControlX = 114, propValueRight = 32;
};

}  // namespace fd

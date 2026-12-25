#pragma once
// FilmDraft Pro 2027 - the sizes and colours of the editing screen, read off the design boards (Main, C-Panel,
// C-Tabs, C-Menu, C-Transport, C-TrackHeader, C-Ruler, C-Clip, C-MeterScroll, C-ToolButton, C-Slider, Docking).
// Each value names the board it comes from; colours are the boards' own (the amber theme) and are mapped to the
// chosen theme when drawn.
#include "draftui/Component.h"
#include "draftui/Layout.h"
#include "draftui/BoardColors.h"
#include "draftui/Theme.h"
#include "draftui/Tokens.h"

namespace fd {
using draftui::Color;
using draftui::rgb;
using draftui::rgba;

using C = draftui::BoardColors;  // the colours of every program, by name

struct S : draftui::Layout {  // sizes (design px): the shared ones are DraftUI's, read from the design file
    // Board Main: menu bar 28 + 1 px border, header 40 + 1 px border, 4 px around and between panel groups.
    static constexpr float menuBar = 29, header = 41;
    static constexpr float hintStrip = 22;  // what the pointer can do, and what is being worked on, under the panels
    // C-Tabs / Main: panel tabs 30 high, text 12 at 8 px, first tab at 10 px, 16 px between, underline 1 px at 26.
    // A width left over after fixed parts have taken their share, never negative and never so small that a label is a
    // single character: a panel can be dragged narrower than the sum of its own offsets, and a negative box draws text
    // backwards across the panel beside it.
    static float fit(float left) { return left < 24.0f ? 24.0f : left; }

    static constexpr float smallPanelRadius = 6;
    // Monitors (Main, C-MonitorFooter, C-Transport): picture to 313, footer rows at 317 / 341 / 360.
    static constexpr float monitorFooter = 79;
    // Timeline (Main, C-TrackHeader, C-Ruler): ruler + toolbar 85, scrollbar 14.
    static constexpr float timelineTop = 85, vScroll = 14, hScroll = 12;
    // A track's header is steps of one control: patch, lock, target, sync, eye or mute, solo, microphone.
    static float trackHeaders() { return control * 8.5f; }
    static float headerStep(int i) { return stripInset + control * float(i); }  // where step i begins
    // Project (Main): tiles 111 x 62, 117 / 89 apart, footer 31.
    static constexpr float tileW = 114, tileH = 64;
};

}  // namespace fd

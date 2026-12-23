#pragma once
// DraftUI - the distances every program is laid out with. The values are the design file's (tokens/md_tokens.json),
// taken once when a program starts; the numbers written here are the same ones, for a program that cannot find the
// file, and a test keeps the two equal. A program uses these names and never spells a distance of its own.
#include "draftui/Theme.h"

namespace draftui {

struct Layout {
    static inline float panelGutter = 4;   // spacing-75: between two panels
    static inline float frameMargin = 2;   // spacing-50: round all the panels
    static inline float monitorSide = 20;  // spacing-350: either side of a picture that stands in a panel
    static inline float control = 24;      // base-height-s: a tool, a small button, one step of a track's header
    static inline float controlGap = 8;    // spacing-100: between two of them
    static inline float stripInset = 12;   // spacing-200: either side of a strip of tools, and before a row's first button
    static inline float stripTop = 16;     // spacing-300: above the first tool
    static inline float trackHeight = 40;  // base-height-l: a track or a tall row
    static inline float trackLine = 4;     // border-width-400: between two kinds of track
    // A drawing is 24 units with about 3 left clear round the ink, so 22 gives a tool 16 px of ink in its 24.
    static constexpr float toolIcon = 22, smallIcon = 18;
    static constexpr float panelRadius = 4;
    // A panel's tabs: the row, where its text and its line stand, before the first and between two, the menu's sign.
    static constexpr float tabRow = 30, tabTextY = 6, tabX = 12, tabGap = 22, tabUnderlineY = 23, tabMenuIcon = 13;

    static void take(const ThemeTokens& t) {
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
};

}  // namespace draftui

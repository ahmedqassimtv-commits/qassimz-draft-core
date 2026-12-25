#pragma once
// DraftUI - the measures of a control by its size, and the greys of its states: what the open Spectrum 2 design data says of
// button, action button, picker, text field, checkbox, radio, switch, menu, popover and dialog on a desktop, in the dark
// theme (design/spectrum-design-data/README.md). One place, so that a field, a list and a button that stand side by side are
// as high, as round and as far from their words as each other. The accent stays the program's own.
#include "draftui/DesignTokens.h"
#include "draftui/Tokens.h"

namespace draftui {

struct ControlSize {
    float height, radius;   // of a field, a picker, an action button, a row of a menu; a button is round at both ends
    float edge;             // from the edge to the words or the icon
    float iconEdge;         // from the edge to an icon that stands alone
    float gap, boxGap;      // between an icon and the words; between a box, a ring or a switch and its label
    float icon, font, line; // the icon, the letters and the height of their line
    float box, boxRadius;   // a checkbox; a radio button is as large
    float switchWidth, switchHeight;
    float track;            // a progress bar
};
constexpr ControlSize kSmall{design::componentHeight75, design::cornerRadiusMediumSizeSmall, 10, 4, design::textToVisual75, design::textToControl75, design::workflowIconSize75, design::fontSize75, 16,
                             design::checkboxControlSizeSmall, design::cornerRadiusSmallSizeSmall, design::switchControlWidthSmall, design::switchControlHeightSmall,
                             design::progressBarThicknessSmall};
constexpr ControlSize kMedium{design::componentHeight100, design::cornerRadiusMediumSizeMedium, 12, 7, design::textToVisual100, design::textToControl100, 18, design::fontSize100, 18,
                              design::checkboxControlSizeMedium, design::cornerRadiusSmallSizeMedium, design::switchControlWidthMedium,
                              design::switchControlHeightMedium, design::progressBarThicknessMedium};
// The strips of a panel (a monitor's lists, a mixer) are lower than any size of a control: the small one's letters less a
// point, in the room there is.
constexpr ControlSize kTight{design::componentHeight50, design::cornerRadiusSmallDefault, design::componentEdgeToText50, 3, design::textToVisual50, design::textToControl75, design::workflowIconSize50,
                             design::fontSize50, 14, design::checkboxControlSizeSmall, design::cornerRadiusSmallSizeSmall, design::switchControlWidthSmall,
                             design::switchControlHeightSmall, design::progressBarThicknessSmall};
constexpr const ControlSize& controlSize(float height) { return height >= 29 ? kMedium : height >= 23 ? kSmall : kTight; }

constexpr float kFieldBorder = design::borderWidth200;    // a field that is typed in, a box, a ring, a switch
constexpr float kButtonLeast = 2.25f;                      // a button is at least this many times as wide as it is high
constexpr float kChevron = 10;
constexpr float kFocusGap = design::focusIndicatorGap, kFocusLine = design::focusIndicatorThickness;
constexpr float kPopoverRadius = design::cornerRadiusLargeDefault, kPopoverPadding = design::popoverPadding;

struct ControlInk {
    static constexpr Color ground = rgb(0x2C2C2C), groundOver = rgb(0x323232);   // a picker, a button that is not the main one
    static constexpr Color field = rgb(0x111111), border = rgb(0x393939), borderOver = rgb(0x444444);
    static constexpr Color ink = rgb(0xDBDBDB), inkOver = rgb(0xF2F2F2), quiet = rgb(0xAFAFAF), hint = rgb(0x8A8A8A);
    static constexpr Color off = rgb(0x444444);                                  // words, marks and rings of what cannot be used
    static constexpr Color popover = rgb(0x222222), popoverBorder = rgb(0x444444);
};

}  // namespace draftui

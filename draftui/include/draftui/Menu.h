#pragma once
// DraftUI - menus: the menu bar (28 px, items 12 px, the open one on a pill), and menus with the measures of Spectrum's menu
// and popover (Component.h): 8 px round everything, rows of 24 px with 2 between them, round where the pointer is, the check
// in the accent, the shortcut at the end, and a chevron for a submenu.
//
// The menus themselves (labels, shortcuts, submenus) are data: draftui/menus/menus.json, made from the boards by
// tools/draftui/extract_menus.py. The program binds rows to commands by label and decides which are enabled and
// checked.
#include <functional>
#include <string>
#include <vector>

#include "draftui/Canvas.h"
#include "draftui/Component.h"
#include "qd/core/Result.h"

namespace draftui {

struct MenuItem {
    std::string label, shortcut;
    std::string command;          // what the program does when it is chosen (empty: the label)
    bool separator = false;
    bool enabled = true;
    std::string reason;           // why a disabled row cannot run: a disabled row always says why
    bool checked = false;
    bool submenu = false;         // has a chevron (items may still be empty: filled by the program)
    Color swatch{0};              // a label colour square (Label submenu), alpha 0 = none
    std::vector<MenuItem> items;  // the submenu
};

struct Menu {
    std::string title;  // FILE, EDIT ... (or the board's caption of a context menu)
    float width = 260;  // as drawn on the board; grows when a label and its shortcut need more
    std::vector<MenuItem> items;
};

struct MenuSet {
    std::vector<Menu> menuBar;
    std::vector<Menu> context;  // CLIP IN TIMELINE · RIGHT-CLICK, TRACK HEADER, PANEL TAB ≡ MENU, PROJECT ITEM ...
    static qd::Result<MenuSet> load(const std::string& path);  // menus.json
    const Menu* contextMenu(std::string_view titleStart) const;
};

// Sizes and colours of the boards (design px).
struct MenuStyle {
    static constexpr float barHeight = 28, barPadX = 8, barGap = 18, barPill = 24;
    static constexpr float pad = kPopoverPadding, row = kSmall.height, gap = 2, separator = design::menuItemSectionDividerHeight;
    static constexpr float textX = kPopoverPadding + design::menuItemEdgeToContentNotSelectedSmall, checkX = kPopoverPadding + kSmall.edge, shortcutRight = kPopoverPadding + kSmall.edge;
    static constexpr float tightRow = design::componentHeight50, tightSeparator = 7;  // when it would not fit on the screen
    static constexpr float radius = 8, rowRadius = kSmall.radius, inset = kPopoverPadding, minWidth = 64;  // as wide as what is in it: a list of "Full", "1/2" is a narrow one
    static constexpr float labelSize = kSmall.font, shortcutSize = design::fontSize50, barTextSize = 12;
    static constexpr float reasonMaxWidth = 300;  // how much of a disabled row's reason the menu shows
    static constexpr Color fill = ControlInk::popover, border = ControlInk::popoverBorder, text = ControlInk::ink, shortcut = rgb(0xAFAFAF);
    static constexpr Color disabled = rgb(0x6D6D6D), separatorLine = rgba(0xFFFFFF1A);
    static constexpr Color hover = ControlInk::groundOver, hoverText = ControlInk::inkOver, check = rgb(0xF0A34A), barOpen = rgb(0x3A3A3A);
    static constexpr Color barOpenText = rgb(0xFFFFFF);
};

// Rows of a menu: their top in the menu (design px) and the total height.
struct MenuLayout {
    std::vector<float> rowTop;  // per item, separators included
    float width = 0, height = 0;
    float row = MenuStyle::row, gap = MenuStyle::gap, separator = MenuStyle::separator;
};
// `room`: how high it may be (0: any). One that would be higher has lower rows.
MenuLayout layoutMenu(Canvas& canvas, const std::vector<MenuItem>& items, float minWidth, float room = 0);
// The row index under y (menu-relative), or -1 (outside, or on a separator).
int menuRowAt(const MenuLayout& l, const std::vector<MenuItem>& items, float y);
// Draws the menu with its top-left at (x, y); `hover` is the row under the pointer (-1 none). `colors` maps the
// board colours to the theme.
void drawMenu(Canvas& canvas, float x, float y, const std::vector<MenuItem>& items, const MenuLayout& l, int hover,
              const std::function<Color(Color)>& colors, const std::string& iconsDir);

// Windows: shows `items` as a popup at screen point (x, y) (device px) over `owner`, with keyboard (arrows, Enter,
// Escape, Left / Right between submenus and the menu bar) and pointer, and returns the chosen item's command
// (or label) — empty when dismissed. While it is open, `barSwitch(screenX, screenY)` is asked whether the pointer
// is over another menu-bar title: it returns that title's index (-1 none) and the call returns "\x01<index>" so the
// caller opens that menu instead (Premiere's sliding between menus).
struct PopupOptions {
    void* owner = nullptr;  // HWND
    float scale = 0;        // device pixels to a design pixel; 0: what Windows shows this screen at
    std::string fontsDir, iconsDir;
    std::function<Color(Color)> colors;
    std::function<int(int screenX, int screenY)> barSwitch;
    bool toTheLeft = false;  // it ends at the place given instead of starting there (an interface that reads from the right)
};
// popupMenu's answer "\x02+1" / "\x02-1": Right / Left was pressed with nothing to open: the next / previous menu
// of the bar.
std::string popupMenu(const std::vector<MenuItem>& items, int screenX, int screenY, const PopupOptions& options);

// A window procedure cannot let an exception reach Windows: it ends the process with 0xC000041D and no diagnosis. The
// menu's own procedure catches everything and reports it here; the program installs this once and sends it to the same
// event log as every other failure, so the library never writes a log of its own. One line per distinct failure.
void setMenuErrorReporter(std::function<void(const std::string&)> reporter);

}  // namespace draftui

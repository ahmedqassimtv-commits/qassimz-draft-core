// DraftUI - menus: the data from menus.json, their layout and drawing (boards C-Menu, MenuBarAll, ContextMenus).
#include "draftui/Assets.h"
#include "draftui/Menu.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "draftui/Controls.h"
#include "draftui/Theme.h"
#include "qd/core/Json.h"

namespace draftui {
namespace {

MenuItem itemFrom(const qd::Json& j) {
    MenuItem it;
    it.separator = j.at("separator").asBool();
    if (it.separator) return it;
    it.label = j.at("label").asString();
    it.shortcut = j.at("shortcut").isString() ? j.at("shortcut").asString() : std::string();
    it.submenu = j.at("submenu").asBool();
    it.checked = j.at("checked").asBool();
    if (j.at("swatch").isString()) it.swatch = parseHexColor(j.at("swatch").asString());
    if (j.at("items").isArray())
        for (const auto& s : j.at("items").asArray()) it.items.push_back(itemFrom(s));
    return it;
}

std::vector<Menu> menusFrom(const qd::Json& arr) {
    std::vector<Menu> out;
    if (!arr.isArray()) return out;
    for (const auto& m : arr.asArray()) {
        Menu menu;
        menu.title = m.at("title").asString();
        menu.width = float(m.at("width").asNumber(260));
        for (const auto& i : m.at("items").asArray()) menu.items.push_back(itemFrom(i));
        out.push_back(std::move(menu));
    }
    return out;
}

TextStyle labelStyle(Color c) {
    TextStyle t;
    t.size = MenuStyle::labelSize;
    t.color = c;
    return t;
}
TextStyle shortcutStyle(Color c) {
    TextStyle t;
    t.family = Fonts::numbers();
    t.size = MenuStyle::shortcutSize;
    t.color = c;
    t.align = Align::Trailing;
    return t;
}

}  // namespace

qd::Result<MenuSet> MenuSet::load(const std::string& path) {
    const auto text = assets::readText(path);
    if (!text) return qd::makeError("draftui: menus file missing: " + path);
    auto j = qd::Json::parse(*text);
    if (!j) return qd::makeError("draftui: menus file unreadable: " + j.error().message);
    MenuSet set;
    set.menuBar = menusFrom(j.value().at("menuBar"));
    set.context = menusFrom(j.value().at("context"));
    if (set.menuBar.empty()) return qd::makeError("draftui: the menus file has no menu bar");
    return set;
}

const Menu* MenuSet::contextMenu(std::string_view titleStart) const {
    for (const auto& m : context)
        if (std::string_view(m.title).substr(0, titleStart.size()) == titleStart) return &m;
    return nullptr;
}

MenuLayout layoutMenu(Canvas& canvas, const std::vector<MenuItem>& items, float minWidth, float room) {
    MenuLayout l;
    const auto lines = float(std::ranges::count_if(items, &MenuItem::separator)), rows = float(items.size()) - lines;
    if (room > 0 && 2 * MenuStyle::pad + rows * (l.row + l.gap) + lines * l.separator > room) l.row = MenuStyle::tightRow, l.gap = 0, l.separator = MenuStyle::tightSeparator;
    float y = MenuStyle::pad, widest = 0;
    for (const auto& it : items) {
        l.rowTop.push_back(y);
        if (it.separator) {
            y += l.separator;
            continue;
        }
        y += l.row + l.gap;
        float w = MenuStyle::textX + canvas.measureText(it.label, labelStyle(MenuStyle::text)) + MenuStyle::shortcutRight;
        if (!it.shortcut.empty()) w += 24 + canvas.measureText(it.shortcut, shortcutStyle(MenuStyle::shortcut));
        // A disabled row says why: the reason sits where the shortcut goes, in the disabled colour, up to a cap so a
        // long sentence cannot make the menu wider than the window.
        if (!it.enabled && !it.reason.empty()) {
            const float rw = std::min(canvas.measureText(it.reason, shortcutStyle(MenuStyle::disabled)), MenuStyle::reasonMaxWidth);
            w = std::max(w, MenuStyle::textX + canvas.measureText(it.label, labelStyle(MenuStyle::text)) + 24 + rw + MenuStyle::shortcutRight);
        }
        if (it.submenu) w += 24;
        if (it.swatch.a()) w += 18;
        widest = std::max(widest, w);
    }
    l.height = y - (items.empty() || items.back().separator ? 0 : l.gap) + MenuStyle::pad;
    l.width = std::ceil(std::max({minWidth, MenuStyle::minWidth, widest}));
    return l;
}

int menuRowAt(const MenuLayout& l, const std::vector<MenuItem>& items, float y) {
    for (std::size_t i = 0; i < items.size(); ++i) {
        const float h = items[i].separator ? l.separator : l.row + l.gap;
        if (y >= l.rowTop[i] && y < l.rowTop[i] + h) return items[i].separator ? -1 : int(i);
    }
    return -1;
}

void drawMenu(Canvas& canvas, float x, float y, const std::vector<MenuItem>& items, const MenuLayout& l, int hover,
              const std::function<Color(Color)>& colors, const std::string& iconsDir) {
    auto T = [&](Color c) { return colors ? colors(c) : c; };
    canvas.fillRoundRect({x, y, l.width, l.height}, MenuStyle::radius, T(MenuStyle::fill));
    canvas.strokeRoundRect({x, y, l.width, l.height}, MenuStyle::radius, 1, T(MenuStyle::border));
    for (std::size_t i = 0; i < items.size(); ++i) {
        const MenuItem& it = items[i];
        const float top = y + l.rowTop[i];
        if (it.separator) {
            canvas.fillRect({x + MenuStyle::inset, top - l.gap / 2 + std::floor(l.separator / 2), l.width - 2 * MenuStyle::inset, 1}, T(MenuStyle::separatorLine));
            continue;
        }
        const bool hot = int(i) == hover && it.enabled;
        if (hot)
            canvas.fillRoundRect({x + MenuStyle::inset, top, l.width - 2 * MenuStyle::inset, l.row}, MenuStyle::rowRadius,
                                 T(MenuStyle::hover));
        const Color text = !it.enabled ? T(MenuStyle::disabled) : hot ? T(MenuStyle::hoverText) : T(MenuStyle::text);
        const Color dim = !it.enabled ? T(MenuStyle::disabled) : hot ? T(MenuStyle::hoverText) : T(MenuStyle::shortcut);
        // Every mark in a row is centred on the row, which is the label's own box and therefore the label's ink centre.
        const float markCentre = top + l.row / 2.0f;
        if (it.checked) canvas.drawSvg(iconsDir + "/check.svg", {x + MenuStyle::checkX, markCentre - 5.0f, kChevron, kChevron}, it.enabled ? T(MenuStyle::check) : text);
        float labelX = x + MenuStyle::textX;
        if (it.swatch.a()) {
            drawColourSquare(canvas, x + MenuStyle::textX, markCentre, 12, it.swatch);
            labelX += 18;
        }
        (void)canvas.text(it.label, {labelX, top, l.width - (labelX - x) - MenuStyle::shortcutRight, l.row},
                          labelStyle(text));
        if (it.submenu)
            canvas.drawSvg(iconsDir + "/chevron-right.svg", {x + l.width - MenuStyle::shortcutRight - kChevron, markCentre - 5.0f, 10, 10}, dim);
        else if (!it.enabled && !it.reason.empty()) {
            // Why it cannot run, right-aligned where the shortcut would be (board rule: a disabled row says why).
            std::string why = it.reason;
            while (!why.empty() && canvas.measureText(why, shortcutStyle(dim)) > MenuStyle::reasonMaxWidth)
                why.erase(why.size() - 2);
            if (why.size() != it.reason.size()) why += "…";
            const float rw = canvas.measureText(why, shortcutStyle(dim));
            (void)canvas.text(why, {x + l.width - MenuStyle::shortcutRight - rw, top, rw + 2, l.row}, shortcutStyle(dim));
        } else if (!it.shortcut.empty())
            (void)canvas.text(it.shortcut, {x + MenuStyle::textX, top, l.width - MenuStyle::textX - MenuStyle::shortcutRight, l.row},
                              shortcutStyle(dim));
    }
}

}  // namespace draftui

// FotoDraft 2027 - drawing: controls, the window's bars, the picture and what lies over it.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

// ---------------------------------------------------------------- controls
// How they look is DraftUI's (Widgets.h); here is which one the pointer is on, and what a press does.
void Editor::text(std::string_view s, const Rect& r, float size, Color c, int weight, int align, bool mono) { m_widgets.words(s, r, size, c, weight, static_cast<Side>(align), mono); }
float Editor::measure(std::string_view s, float size, int weight, bool mono) { return m_widgets.measure(s, size, weight, mono); }
void Editor::icon(std::string_view name, const Rect& r, Color c) { m_widgets.icon(name, r, c); }
Editor::Hit& Editor::hit(const Rect& r, std::string id, Cursor cursor) {
    m_nextHits.push_back({r, std::move(id), cursor, {}, {}, {}, {}, {}, {}});
    return m_nextHits.back();
}
void Editor::panel(const Rect& r) { m_c->fillRoundRect(r, S::panelRadius, C::panel); }

void Editor::iconButton(const std::string& id, std::string_view name, const Rect& r, const std::string& tip, std::function<void()> go, bool on, std::string_view off, float size) {
    const bool can = off.empty();
    m_widgets.iconButton(r, name, feel(id, can), on, size);
    Hit& h = hit(r, id);
    h.tip = can ? tip : tip + ": " + std::string(off);
    h.down = [this, go = std::move(go), off = std::string(off), tip](const Mouse&) { if (off.empty()) { if (go) go(); } else say(tip + ": " + off); };
}

void Editor::button(const std::string& id, std::string_view label, const Rect& r, std::function<void()> go, bool primary, std::string_view iconName, std::string_view off) {
    const bool can = off.empty();
    m_widgets.button(r, label, feel(id, can), primary, iconName);
    Hit& k = hit(r, id);
    if (!can) k.tip = std::string(label) + ": " + std::string(off);
    k.down = [this, go = std::move(go), off = std::string(off)](const Mouse&) { if (off.empty()) { if (go) go(); } else say(off); };
}

void Editor::checkbox(const std::string& id, std::string_view label, float x, float y, float h, bool on, std::function<void()> go) {
    const float w = m_widgets.checkbox(x, y, h, label, flow(id + "/on", on ? 1.0f : 0.0f), feel(id));
    hit({x - 3, y, w + 6, h}, id).down = [go = std::move(go)](const Mouse&) { go(); };
}

void Editor::fieldBox(const std::string& id, const Rect& r, bool typing) { m_widgets.field(r, feel(id), typing); }
void Editor::card(const Rect& r, const std::string& title) { m_widgets.card(r, title); }

void Editor::editing(const Rect& in, float size, bool mono, int align) {
    const Field& f = *m_field;
    const float w = measure(f.text, size, 400, mono), x = align == 1 ? in.x + (in.w - w) / 2 : align == 2 ? std::max(in.x, in.right() - w) : in.x;
    m_c->pushClip(in);
    if (f.all && !f.text.empty()) m_c->fillRect({x - 1, in.y + 4, w + 2, in.h - 8}, C::accent);
    text(f.text, {x, in.y, w + 6, in.h}, size, C::textStrong, 400, 0, mono);
    if (!f.all && m_ticks / 32 % 2 == 0) m_c->fillRect({x + (f.caret ? measure(f.text.substr(0, f.caret), size, 400, mono) : 0), in.y + 5, 1, in.h - 10}, C::textStrong);
    m_c->popClip();
}

void Editor::number(const std::string& id, std::string_view label, const Rect& r, double value, double min, double max, double step, std::string_view unit, std::function<void(double, bool)> set, int digits) {
    // The label drags the value; the box is typed into, and the wheel steps it.
    const bool typing = m_field && m_field->id == id;
    fieldBox(hot(id + "~") ? id + "~" : id, r, typing);
    const float lw = label.empty() ? 0 : measure(label, 12) + 8;
    if (lw > 0) text(label, {r.x + 8, r.y, lw, r.h}, 12, C::textMuted);
    const Rect in{r.x + 6 + lw, r.y, r.w - lw - 12, r.h};
    std::string shown = trimmed(value, digits);
    if (!unit.empty()) shown += (unit == "%" || unit == "\u00B0" ? "" : " ") + std::string(unit);
    if (typing) editing(in, 12, true, label.empty() ? 1 : 2);
    else text(shown, in, 12, C::textStrong, 400, label.empty() ? 1 : 2, true);
    const auto keep = [min, max](double v) { return std::clamp(v, min, max); };
    Hit& h = hit(r, id, Cursor::Text);
    h.wheel = [=](float t) { set(keep(value + (t > 0 ? step : -step)), false); };
    h.down = [this, id, value, digits, step, set, keep](const Mouse&) {
        if (m_field && m_field->id == id) { m_field->all = false; return; }
        m_field = Field{id, trimmed(value, digits), 0, true, true, step, [set, keep](const std::string& t, bool done) {
            char* end = nullptr;
            const double v = std::strtod(t.c_str(), &end);
            if (end != t.c_str() && std::isfinite(v)) set(keep(v), !done);
        }};
    };
    if (lw > 0) {
        Hit& k = hit({r.x, r.y, lw + 6, r.h}, id + "~", Cursor::SizeWE);
        k.down = [this](const Mouse&) { m_drag.x0 = m_mouse.x; m_drag.viewX = 0; };
        const double from = value;
        k.drag = [=, this](const Mouse& m) { m_drag.viewX = m.x - m_drag.x0; set(keep(from + std::round(m_drag.viewX / 2) * step), true); };
        k.up = [=, this](const Mouse&) { if (m_drag.viewX != 0) set(keep(from + std::round(m_drag.viewX / 2) * step), false); };
    }
}

void Editor::slider(const std::string& id, const Rect& r, double value, double min, double max, std::function<void(double, bool)> set) {
    const float x0 = r.x + 6, w = r.w - 12;
    const auto at = [&](double v) { return static_cast<float>((std::clamp(v, min, max) - min) / (max - min)); };
    m_widgets.slider(r, at(value), at(0), feel(id));
    Hit& h = hit(r, id);
    const auto from = [=](const Mouse& m) { return min + std::clamp((m.x - x0) / w, 0.0f, 1.0f) * (max - min); };
    h.down = [=](const Mouse& m) { set(m.twice ? std::clamp(0.0, min, max) : from(m), true); };
    h.drag = [=](const Mouse& m) { set(from(m), true); };
    h.up = [=](const Mouse& m) { set(m.twice ? std::clamp(0.0, min, max) : from(m), false); };
}

void Editor::dropdown(const std::string& id, std::string_view label, const Rect& r, std::function<void()> open, std::string_view off) {
    const bool can = off.empty();
    m_widgets.picker(r, label, feel(id, can));
    Hit& h = hit(r, id);
    if (!off.empty()) h.tip = off;
    h.down = [this, open = std::move(open), off = std::string(off)](const Mouse&) { if (off.empty()) open(); else say(off); };
}

void Editor::textField(const std::string& id, const Rect& r, const std::string& value, std::function<void(const std::string&, bool)> apply, std::string_view hint, bool mono) {
    const bool typing = m_field && m_field->id == id;
    fieldBox(id, r, typing);
    const Rect in{r.x + 9, r.y, r.w - 18, r.h};
    if (typing) editing(in, 12, mono, 0);
    else text(value.empty() ? hint : std::string_view(value), in, 12, value.empty() ? C::textFaint : C::textStrong, 400, 0, mono);
    hit(r, id, Cursor::Text).down = [this, id, value, apply = std::move(apply)](const Mouse&) {
        if (m_field && m_field->id == id) { m_field->all = false; m_field->caret = m_field->text.size(); return; }
        m_field = Field{id, value, value.size(), true, false, 1, apply};
    };
}

void Editor::swatch(const Rect& r, const std::string& colour, float radius) {
    const auto [a, b, c] = rgbOf(colour);
    m_widgets.swatch(r, rgb(static_cast<std::uint32_t>(a << 16 | b << 8 | c)), radius);
}

void Editor::scrollbar(const std::string& id, const Rect& area, float content, float& at) {
    const float most = std::max(0.0f, content - area.h);
    at = std::clamp(at, 0.0f, most);
    if (const auto it = m_drift.find(&at); it != m_drift.end()) it->second = std::clamp(it->second, 0.0f, most);
    if (most <= 0) return;
    const float h = std::max(24.0f, area.h * area.h / content), y = area.y + (area.h - h) * at / most;
    m_widgets.scrollThumb({area.right() - 7, y, 4, h}, hot(id) || (m_held && m_held->id == id));
    Hit& k = hit({area.right() - 10, area.y, 10, area.h}, id);
    float* where = &at;
    const float track = area.h - h;
    k.down = [this, where](const Mouse& m) { m_drift.erase(where); m_drag.viewY = m.y; m_drag.viewX = *where; };
    k.drag = [this, where, track, most](const Mouse& m) { *where = std::clamp(static_cast<float>(m_drag.viewX) + (m.y - static_cast<float>(m_drag.viewY)) / track * most, 0.0f, most); };
}

// ---------------------------------------------------------------- the window
void Editor::paint(Canvas& c, float w, float h) {
    m_painting = true;
    m_painter.on(c);
    m_c = &m_painter;
    m_w = w;
    m_h = h;
    m_nextHits.clear();
    m_flow.mark();
    m_flow.begin(Flow::Clock::time_point(std::chrono::duration_cast<Flow::Clock::duration>(std::chrono::duration<double, std::milli>(m_clock))));
    c.clear(m_theme == "light" ? C::gutterLight : C::gutter);  // the relationship to the panels is what holds, so it is not mapped
    const float g = S::panelGutter;
    const bool home = atHome(), alone = m_screen == 2 && !m_docs.empty() && !home;  // the picture and nothing else; F or Esc comes back
    float x = g, y = g, right = w - g;
    if (!alone) {
        drawTop({g, g, w - 2 * g, S::top});
        y += S::top + g;
        // Under the menus: at home the program's sign and the search, at work what the tool can do.
        if (const bool start = home || m_docs.empty(); start || m_optionsOn || (m_field && m_field->id == "search")) { const float high = start ? S::homeBar : S::options; drawOptions({g, y, w - 2 * g, high}); y += high + g; }
    }
    const float bottom = h - g - y;
    if (m_panels && m_toolsOn && !alone && !home) {
        const float wide = flow("tools:wide", S::tools(turnedOn("tools.columns")), motion::slideMs);
        drawTools({x, y, wide, bottom});
        x += wide + g;
    }
    if (m_panels && m_dockOn && !alone && !home) {
        if (std::ranges::any_of(m_groups, [](const Group& k) { return k.open && !k.icons; })) {
            // The picture keeps room to work in, however wide the dock was pulled in a larger window.
            const float dock = std::min(m_dockW, std::max(S::dock, right - x - S::strip - g - 420));
            drawDock({right - dock, y, dock, bottom});
            right -= dock + g;
        }
        if (std::ranges::any_of(m_groups, [](const Group& k) { return k.open && k.icons; })) {
            drawStrip({right - S::strip, y, S::strip, bottom});
            right -= S::strip + g;
            const bool brush = m_flyout.starts_with("brush");
            const float wide = brush ? std::max(m_dockW, 392.0f) : m_dockW;
            m_flyRect = {right - wide, y, wide, std::min(bottom, brush ? 640.0f : 420.0f)};
        } else m_flyout.clear();
    }
    if (alone) {
        placeView({0, 0, w, h});
        drawView(m_view);
    } else {
        const float in = fresh("screen", home ? "home" : "work", motion::overlayMs);  // one screen comes in where the other was
        m_painter.place(in, 0);
        if (home) {
            m_view = {};
            drawHome({x, y, right - x, bottom});
        } else drawDocument({x, y, right - x, bottom});
        m_painter.place(1, 0);
        if (m_panels && m_dockOn && !home) drawFlyout();
    }
    if (home || m_docs.empty()) m_picker.reset();
    if (m_docs.empty() && m_raw && m_raw->path.empty()) m_raw.reset();
    if (m_docs.empty()) { m_liquid.reset(); m_gallery.reset(); m_warping.reset(); }
    drawPicker();
    drawTabDrag();
    drawStyle();
    drawRaw();
    drawLiquify();
    drawGallery();
    drawForm();
    drawSheet();
    drawPlugin();
    drawToast();
    drawPopups();
    drawTip();
    drawAbout();
    if (m_flow.moving()) m_again = true;
    m_hits.swap(m_nextHits);
    m_painting = false;
}

// The menus, by themselves in the first row.
void Editor::drawTop(const Rect& r) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    m_c->drawImageFile(m_paths.logo, {r.x + 7, r.y + 6, 18, 18});
    float x = r.x + 32;
    for (std::size_t i = 0; i < m_spec.menus.size(); ++i) {
        const float tw = measure(m_spec.menus[i].title, 13), bw = tw + 16;
        const std::string id = "bar:" + std::to_string(i);
        const bool open = !m_popups.empty() && m_popups.front().bar == static_cast<int>(i);
        const Rect b{x, r.y + 3, bw, 24};
        if (open) m_c->fillRoundRect(b, MenuStyle::barPill / 2, MenuStyle::barOpen); else lit(b, MenuStyle::barPill / 2, id);
        text(m_spec.menus[i].title, b, 13, open || hot(id) ? C::textStrong : C::text, 400, 1);
        const auto show = [this, i, b] { openMenu(m_spec.menus[i].items, b.x, b.bottom() + 4, {}, static_cast<int>(i)); };
        // Under an open menu the click would close it first, so the bar answers as part of the menu.
        Hit& h = hit(b, open ? "menubar" : id);
        h.down = [this, open, show](const Mouse&) { if (open) closeMenus(); else show(); };
        if (!open && !m_popups.empty() && m_popups.front().bar >= 0 && inside(b, m_mouse.x, m_mouse.y) && !m_held) m_popups.front().bar = -2 - static_cast<int>(i);  // slid on to
        x += bw + 2;
    }
    if (!m_popups.empty() && m_popups.front().bar <= -2) {
        const int i = -2 - m_popups.front().bar;
        for (const Hit& h : m_nextHits)
            if (h.id == "bar:" + std::to_string(i)) { openMenu(m_spec.menus[static_cast<std::size_t>(i)].items, h.r.x, h.r.bottom() + 4, {}, i); break; }
    }
}

std::function<void(const Mouse&)> Editor::searchIn(const Rect& b) {
    return [this, b](const Mouse&) {
        m_field = Field{"search", "", 0, false, false, 1, [this, b](const std::string& t, bool done) {
            std::vector<Row> rows;
            const auto fold = [](std::string s) { for (char& ch : s) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + 32); return s; };
            const std::string want = fold(t);
            if (want.empty()) { m_popups.clear(); return; }
            for (const auto& group : m_spec.tools)
                for (const Tool& k : group)
                    if (rows.size() < 14 && fold(k.label).find(want) != std::string::npos) { Row q; q.label = k.label + " tool"; q.key = k.key; q.ui = "tool:" + k.id; q.later = k.later; rows.push_back(q); }
            const auto look = [&](const auto& self, const std::vector<Row>& in, const std::string& up) -> void {
                for (const Row& k : in) {
                    if (rows.size() < 14 && k.items.empty() && !k.separator && fold(k.label).find(want) != std::string::npos) { Row q = k; q.label = up.empty() ? k.label : up + " > " + k.label; rows.push_back(q); }
                    self(self, k.items, k.label);
                }
            };
            for (const Menu& m : m_spec.menus) look(look, m.items, "");
            const auto go = [this](const Row& k) { m_field.reset(); if (k.ui.rfind("tool:", 0) == 0) setTool(k.ui.substr(5)); else choose(k); };
            if (done) { m_popups.clear(); if (!rows.empty()) go(rows[0]); return; }
            openMenu(std::move(rows), b.x, b.bottom() + 4, go);
        }};
    };
}

void Editor::drawSearch(const Rect& r) {
    const bool typing = m_field && m_field->id == "search";
    const Rect b = r;
    fieldBox("search", b, typing);
    icon("search", {b.x + 9, b.y + 7, 14, 14}, C::textMuted);
    if (typing) editing({b.x + 30, b.y, b.w - 40, b.h}, 12, false, 0);
    else {
        text("Search tools and commands", {b.x + 30, b.y, b.w - 84, b.h}, 12, C::textFaint);
        if (b.w > 220) text("Ctrl+F", {b.right() - 54, b.y, 46, b.h}, 11, C::textFaint, 400, 2, true);
    }
    hit(b, "search", Cursor::Text).down = searchIn(b);
}

void Editor::columns(const Rect& r, bool wide, const std::string& id, const std::string& tip, std::function<void()> go) {
    // Two small arrows at the edge the panel grows to or from.
    const Rect b{r.right() - 26, r.y, 22, r.h};
    icon(wide ? "expand" : "collapse", {b.x + 5, b.y + (b.h - 12) / 2, 12, 12}, ink(id, C::textStrong, C::textMuted));
    Hit& h = hit(b, id);
    h.tip = tip;
    h.down = [go = std::move(go)](const Mouse&) { go(); };
}

void Editor::drawOptions(const Rect& r) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    const bool home = atHome(), working = !home && !m_docs.empty();
    // From the right: who is at work, the arrangement of the panels, search, share. At home only what belongs to no picture.
    float right = r.right() - (working ? 6.0f : 40.0f);
    const float by = r.y + (r.h - 28) / 2;
    constexpr const char* account = "The EffectDraft account is not connected to this program yet";
    const float gap = working ? 30.0f : 56.0f, big = working ? 18.0f : 24.0f;  // at home there is room, and they are larger
    const auto place = [&](const char* id, const char* name, const char* tip, std::function<void()> go, const char* off = "") { right -= gap; iconButton(id, name, {right, by, 28, 28}, tip, std::move(go), false, off, big); };
    place("account", "account", "Account", {}, account);
    if (working) {
        const Rect b{right - 44, by, 42, 28};
        lit(b, kSmall.radius, "space");
        icon("panel", {b.x + 5, b.y + 5, 18, 18}, C::text);
        icon("chevron-down", {b.right() - 15, b.y + 9, 10, 10}, C::textMuted);
        Hit& k = hit(b, "space");
        k.tip = "Workspace: " + m_workspace;
        k.down = [this, b](const Mouse&) {
            std::vector<Row> rows;
            for (const Menu& m : m_spec.menus)  // the same rows as Window > Workspace
                for (const Row& q : m.items) if (q.label == "Workspace") rows = q.items;
            openMenu(rows, b.x, b.bottom() + 4);
        };
        right -= 46;
    }
    const float open = flow("search:open", m_field && m_field->id == "search" ? 1.0f : 0.0f, motion::slideMs);
    if (open > 0) {
        const float sw = 30 + (std::min(300.0f, r.w / 3) - 30) * open;
        right -= sw + 4;
        drawSearch({right, by, sw, 28});
    } else {
        right -= gap;
        const Rect b{right, by, 28, 28};
        iconButton("search", "search", b, "Search tools and commands  (Ctrl+F)", {}, false, {}, big);
        // The field it turns into answers to the same name, so what opens it is what it does.
        const float sw = std::min(300.0f, r.w / 3);
        m_nextHits.back().down = searchIn({right + 28 - sw, by, sw, 28});
    }
    if (working) place("share", "import", "Share", {}, "Sharing needs the EffectDraft account, which is not connected to this program yet");
    right -= 8;
    const float h = 26, y = r.y + (r.h - h) / 2, end = right;
    float x = r.x + 8;
    if (!working) {
        m_c->drawImageFile(m_paths.logo, {r.x + 19, r.y + (r.h - 36) / 2, 36, 36});
        return;
    }
    iconButton("home", "home", {x, by, 30, 28}, "Home", [this] { act("app.home"); }, false, {}, 18);
    x += 38;
    m_c->fillRect({x, r.y + 9, 1, r.h - 18}, C::divider);
    x += 9;
    if (!m_optionsOn) return;
    // Controls stand 10 apart, groups 10 either side of a rule. What has no room is left out from the end, never squeezed.
    const auto fits = [&](float w) { return x + w <= end; };
    const auto rule = [&] { if (fits(1)) { m_c->fillRect({x, r.y + 9, 1, r.h - 18}, C::divider); x += 11; } };
    const auto label = [&](std::string_view s) { const float w = measure(s, 13); if (!fits(w)) return false; text(s, {x, r.y, w + 2, r.h}, 13, C::textMuted); x += w + 7; return true; };
    const auto num = [&](const char* id, const char* name, float w, float& v, double min, double max, const char* unit, double step = 1) {
        if (!fits(measure(name, 13) + 7 + w)) { x = end; return; }
        (void)label(name);
        float* p = &v;
        number(std::string("opt:") + id, "", {x, y, w, h}, v, min, max, step, unit, [this, p](double k, bool) { *p = static_cast<float>(k); redraw(); });
        x += w + 10;
    };
    const auto chk = [&](const char* id, const char* name, bool& v) {
        const float w = measure(name, Widgets::capsuleFont(r.h - 10)) + 23;
        if (!fits(w)) { x = end; return; }
        bool* p = &v;
        checkbox(std::string("opt:") + id, name, x, r.y, r.h, v, [this, p] { *p = !*p; redraw(); });
        x += w + 12;
    };
    const auto pickOne = [&](const std::string& id, const char* name, float w, std::vector<std::pair<std::string, std::string>> choices, const std::string& now, std::function<void(const std::string&)> pick) {
        const float lw = *name ? measure(name, 13) + 7 : 0;
        if (!fits(lw + w)) { x = end; return; }
        if (*name) (void)label(name);
        std::string shown = now;
        for (const auto& [k, n] : choices) if (k == now) shown = n;
        const Rect b{x, y, w, h};
        dropdown("opt:" + id, shown, b, [this, b, choices, now, pick] {
            std::vector<Row> rows;
            for (const auto& [k, n] : choices) { Row q; q.label = n; q.ui = k; q.check = k == now ? "on" : ""; rows.push_back(q); }
            openMenu(rows, b.x, b.bottom() + 4, [this, pick](const Row& q) { pick(q.ui); redraw(); });
        });
        x += w + 10;
    };
    const auto btn = [&](const std::string& id, const char* name, std::function<void()> go, bool primary = false, std::string_view off = {}) {
        const float w = measure(name, Widgets::capsuleFont(h), 650) + 28;
        if (!fits(w)) { x = end; return; }
        button("opt:" + id, name, {x, y, w, h}, std::move(go), primary, {}, off);
        x += w + 8;
    };
    const auto ic = [&](const std::string& id, const char* name, const char* tip, std::function<void()> go, bool on = false) {
        if (!fits(26)) { x = end; return; }
        iconButton("opt:" + id, name, {x, y, 26, 26}, tip, std::move(go), on);
        x += 28;
    };

    const Tool* t = m_spec.tool(m_tool);
    if (!t) return;
    // The tool's own sign: what it does can be put back as it comes from here.
    const Rect sign{x, y, 38, h};
    lit(sign, kSmall.radius, "opt:tool");
    icon(t->icon, {x + 4, y + 4, 18, 18}, C::textStrong);
    icon("chevron-down", {x + 26, y + 9, 8, 8}, C::textMuted);
    Hit& own = hit(sign, "opt:tool");
    own.tip = "Reset this tool, or all of them";
    own.down = [this, sign](const Mouse&) {
        Row one, all;
        one.label = "Reset Tool"; one.ui = "tool.reset";
        all.label = "Reset All Tools"; all.ui = "tool.resetAll";
        openMenu({one, all}, sign.x, sign.bottom() + 4);
    };
    x += 46;
    const std::string title = m_warping ? m_warping->planes ? "Perspective Warp" : "Puppet Warp" : m_box ? m_box->how == 2 ? "Transform Selection" : m_box->mode == "warp" ? "Warp" : "Free Transform" : t->label;
    const float tw = measure(title, 13, 600);
    text(title, {x, r.y, tw + 2, r.h}, 13, C::textStrong, 600);
    x += tw + 12;
    rule();
    if (m_warping) {
        const Warping& k = *m_warping;
        const auto again = [this] { m_warping->dirty = true; redraw(); };
        if (k.planes) {
            btn("layout", "Layout", [this] { layPlanes(false); }, !k.laid);
            btn("warp", "Warp", [this] { layPlanes(true); }, k.laid, k.plane.empty() ? "Draw a plane on the picture first" : "");
            rule();
            for (const auto& [id, name, tip, level, upright] : std::initializer_list<std::tuple<const char*, const char*, const char*, bool, bool>>{{"upright", "stand-upright", "Straighten the nearly vertical sides", false, true}, {"level", "stand-level", "Level the nearly horizontal sides", true, false}, {"both", "stand-both", "Both of them", true, true}})
                ic(std::string("straight.") + id, name, tip, [this, level, upright] { if (m_warping->laid) straightenPlanes(level, upright); else say("Press Warp first: the planes are only being laid now"); });
            ic("planes.clear", "undo", "Take all planes away", [this, again] { m_warping->plane.clear(); m_warping->straight.clear(); m_warping->laid = m_warping->wasLaid = false; again(); });
        } else {
            pickOne("mode", "Mode", 90, {{"rigid", "Rigid"}, {"normal", "Normal"}, {"distort", "Distort"}}, k.mode, [this, again](const std::string& v) { m_warping->mode = v; again(); });
            pickOne("density", "Density", 118, {{"0", "Fewer Points"}, {"1", "Normal"}, {"2", "More Points"}}, std::to_string(k.density), [this, again](const std::string& v) { m_warping->density = std::atoi(v.c_str()); again(); });
            if (fits(measure("Expansion", 13) + 67)) {
                (void)label("Expansion");
                number("opt:expansion", "", {x, y, 60, h}, k.expansion, -100, 100, 1, "px", [this, again](double v, bool) { if (m_warping) { m_warping->expansion = v; again(); } });
                x += 70;
            }
            chk("mesh", "Show Mesh", m_warping->mesh);
            rule();
            const bool one_ = k.chosen.size() == 1;
            (void)label("Pin Depth");
            ic("pin.front", "pin-front", "Bring the pin forward", [this] { warpingDo("front"); });
            ic("pin.back", "pin-back", "Send the pin back", [this] { warpingDo("back"); });
            x += 6;
            pickOne("rotate", "Rotate", 80, {{"auto", "Auto"}, {"fixed", "Fixed"}}, one_ && k.pins[k.chosen[0]].fixed ? "fixed" : "auto", [this, again](const std::string& v) { for (const std::size_t n : m_warping->chosen) { Warping::Pin& p = m_warping->pins[n]; if (v == "fixed" && !p.fixed) p.turn = std::round(turnAt(p)); p.fixed = v == "fixed"; } again(); });
            if (one_ && fits(70)) {
                number("opt:pinTurn", "", {x, y, 60, h}, k.pins[k.chosen[0]].fixed ? k.pins[k.chosen[0]].turn : turnAt(k.pins[k.chosen[0]]), -180, 180, 1, "\u00B0", [this, again](double v, bool) { if (m_warping && m_warping->chosen.size() == 1) { m_warping->pins[m_warping->chosen[0]].turn = v; m_warping->pins[m_warping->chosen[0]].fixed = true; again(); } });
                x += 70;
            }
            ic("pins.clear", "undo", "Remove all pins", [this] { warpingDo("clear"); });
        }
        rule();
        btn("cancel", "Cancel", [this] { closeWarping(false); });
        btn("done", "Done", [this] { closeWarping(true); }, true);
        return;
    }
    if (m_box) {
        const Box& k = *m_box;
        const auto set = [this](auto change) { return [this, change](double v, bool) { if (m_box) { change(*m_box, v); sendTransform(); } }; };
        const auto one = [&](const char* id, const char* name, double v, double min, double max, const char* unit, float w, std::function<void(double, bool)> fn, int digits = 0) {
            if (!fits(measure(name, 13) + 7 + w)) { x = end; return; }
            (void)label(name);
            number(std::string("box:") + id, "", {x, y, w, h}, v, min, max, 1, unit, std::move(fn), digits);
            x += w + 10;
        };
        if (k.mode == "warp") {
            (void)label("Split");
            for (const auto& [way, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"both", "split-both", "Split the warp crosswise"}, {"upright", "split-upright", "Split the warp vertically"}, {"level", "split-level", "Split the warp horizontally"}})
                ic(std::string("split.") + way, name, tip, [this, w = std::string(way)] { m_split = m_split == w ? std::string() : w; redraw(); }, m_split == way);
            x += 6;
            const std::string grid = std::to_string(k.across.size() + 1) + "x" + std::to_string(k.down.size() + 1);
            pickOne("grid", "Grid", 88, {{"1x1", "Default"}, {"3x3", "3 x 3"}, {"4x4", "4 x 4"}, {"5x5", "5 x 5"}, {"own", "Custom\u2026"}}, grid, [this](const std::string& g) {
                const auto parts = [this](double c, double r) { Json p = Json::array(); p.push(Json(c)); p.push(Json(r)); warpMesh(object({{"parts", std::move(p)}})); };
                if (g != "own") { parts(std::atof(g.c_str()), std::atof(g.c_str() + 2)); return; }
                Form f;
                f.title = "Custom Grid Size";
                for (const auto& [key, name, was] : std::initializer_list<std::tuple<const char*, const char*, std::size_t>>{{"cols", "Columns", m_box->across.size()}, {"rows", "Rows", m_box->down.size()}}) {
                    FormItem i;
                    i.key = key; i.label = name; i.min = 1; i.max = 50; i.value = static_cast<double>(was + 1);
                    f.items.push_back(i);
                }
                f.done = [parts](Form& form) { parts(form.number("cols"), form.number("rows")); return true; };
                openForm(std::move(f));
            });
            pickOne("warp", "Warp", 110, {{"none", "None"}, {"custom", "Custom"}, {"arc", "Arc"}, {"arcLower", "Arc Lower"}, {"arcUpper", "Arc Upper"}, {"arch", "Arch"}, {"bulge", "Bulge"}, {"shellLower", "Shell Lower"}, {"shellUpper", "Shell Upper"}, {"flag", "Flag"}, {"wave", "Wave"}, {"fish", "Fish"}, {"rise", "Rise"}, {"fisheye", "Fisheye"}, {"inflate", "Inflate"}, {"squeeze", "Squeeze"}, {"twist", "Twist"}, {"cylinder", "Cylinder"}},
                    k.style == "none" && !k.mesh.empty() ? "custom" : k.style, [this](const std::string& s) { warpStyle(s); });
            if (k.style != "none") {
                if (k.style != "cylinder") ic("warp.way", "way-turn", "Turn the way it bends", [this] { m_box->upright = !m_box->upright; sendTransform(); }, k.upright);
                one("bend", "Bend", k.bend_, -100, 100, "%", 62, set([](Box& b, double v) { b.bend_ = v; }));
                one("across", "H", k.across_, -100, 100, "%", 62, set([](Box& b, double v) { b.across_ = v; }));
                one("down", "V", k.down_, -100, 100, "%", 62, set([](Box& b, double v) { b.down_ = v; }));
            }
        } else {
            // Where the place it turns about is, how large, which way round and how slanted.
            const auto p = k.at({{k.rx, k.ry}}, false)[0];
            const auto about = [this](auto change) { return [this, change](double v, bool) { if (!m_box) return; Box& b = *m_box; const auto was = b.at({{b.rx, b.ry}}, false)[0]; change(b, v); const auto now = b.at({{b.rx, b.ry}}, false)[0]; b.cx += was[0] - now[0]; b.cy += was[1] - now[1]; sendTransform(); }; };
            ic("pivot", "pivot", "Show the reference point", [this] { m_pivot = !m_pivot; redraw(); }, m_pivot);
            one("x", "X", p[0], -100000, 100000, "px", 78, set([at = p[0]](Box& b, double v) { b.cx += v - at; }), 1);
            one("y", "Y", p[1], -100000, 100000, "px", 78, set([at = p[1]](Box& b, double v) { b.cy += v - at; }), 1);
            one("w", "W", k.sx * 100, -10000, 10000, "%", 68, about([this](Box& b, double v) { if (v == 0) return; if (m_boxLinked) b.sy *= v / 100 / b.sx; b.sx = v / 100; }), 1);
            ic("link", "chain", "Keep the proportion", [this] { m_boxLinked = !m_boxLinked; redraw(); }, m_boxLinked);
            one("h", "H", k.sy * 100, -10000, 10000, "%", 68, about([this](Box& b, double v) { if (v == 0) return; if (m_boxLinked) b.sx *= v / 100 / b.sy; b.sy = v / 100; }), 1);
            one("turn", "Angle", k.turn * 180 / 3.14159265358979, -360, 360, "\u00B0", 60, about([](Box& b, double v) { b.turn = v * 3.14159265358979 / 180; }), 1);
            one("slantX", "H", k.kx * 180 / 3.14159265358979, -89, 89, "\u00B0", 60, about([](Box& b, double v) { b.kx = v * 3.14159265358979 / 180; }), 1);
            one("slantY", "V", k.ky * 180 / 3.14159265358979, -89, 89, "\u00B0", 60, about([](Box& b, double v) { b.ky = v * 3.14159265358979 / 180; }), 1);
        }
        ic("warp", "warp-mode", "Switch between free transform and warp", [this] { beginTransform(m_box->mode == "warp" ? "free" : "warp"); }, k.mode == "warp");
        rule();
        btn("cancel", "Cancel", [this] { finishTool(false); });
        btn("done", "Done", [this] { finishTool(true); }, true);
        return;
    }
    const std::string& id = m_tool;
    const bool brush = brushes(id), local = id == "blur" || id == "sharpen" || id == "dodge" || id == "burn" || id == "sponge", mends = id == "heal" || id == "remove" || id == "healingBrush" || id == "replace" || id == "backgroundEraser";
    if (id == "marquee" || id == "ellipseMarquee" || id == "lasso" || id == "polygonLasso" || id == "wand") {
        for (const auto& [mode, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"new", "sel-new", "New selection"}, {"add", "sel-add", "Add to the selection (Shift)"}, {"subtract", "sel-sub", "Take away from it (Alt)"}, {"intersect", "sel-int", "Keep only what both hold (Shift+Alt)"}})
            ic(std::string("mode.") + mode, name, tip, [this, m = std::string(mode)] { m_opt.mode = m; }, m_opt.mode == mode);
        x += 6;
        rule();
        if (id == "wand") {
            num("tolerance", "Tolerance", 46, m_opt.tolerance, 0, 255, "");
            chk("contiguous", "Contiguous", m_opt.contiguous);
            chk("all", "Sample all layers", m_opt.allLayers);
        } else {
            num("feather", "Feather", 62, m_opt.feather, 0, 1000, "px");
            chk("antialias", "Anti-alias", m_opt.antialias);
            if (id == "marquee" || id == "ellipseMarquee") {
                rule();
                pickOne("style", "Style", 104, {{"normal", "Normal"}, {"ratio", "Fixed ratio"}, {"size", "Fixed size"}}, m_opt.style, [this](const std::string& k) { if (k == "size" && m_opt.style != "size") { m_opt.across = 64; m_opt.down = 64; } if (k == "ratio" && m_opt.style != "ratio") { m_opt.across = 1; m_opt.down = 1; } m_opt.style = k; });
                if (m_opt.style != "normal") {
                    const bool size = m_opt.style == "size";
                    num("across", "Width", 62, m_opt.across, size ? 1 : 0.01, 30000, size ? "px" : "");
                    ic("swap", "swap", "Swap width and height", [this] { std::swap(m_opt.across, m_opt.down); });
                    num("down", "Height", 62, m_opt.down, size ? 1 : 0.01, 30000, size ? "px" : "");
                }
            }
        }
        rule();
        btn("subject", "Select Subject", {}, false, "Not in this version yet");
        btn("refine", "Select and Mask\u2026", {}, false, "Not in this version yet");
    } else if (id == "move") {
        chk("auto", "Auto-select", m_opt.autoSelect);
        pickOne("what", "", 78, {{"layer", "Layer"}, {"group", "Group"}}, m_opt.groups ? "group" : "layer", [this](const std::string& k) { m_opt.groups = k == "group"; });
        rule();
        chk("controls", "Show Transform Controls", m_opt.controls);
        rule();
        for (const auto& [to, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"left", "obj-l", "Align left edges"}, {"center", "obj-c", "Align horizontal centers"}, {"right", "obj-r", "Align right edges"}, {"top", "obj-t", "Align top edges"}, {"middle", "obj-m", "Align vertical centers"}, {"bottom", "obj-b", "Align bottom edges"}})
            ic(std::string("align.") + to, name, tip, [this, k = std::string(to)] { if (photo()) run("layer.align", object({{"to", Json(k)}})); });
        if (fits(28)) {
            const float mx = x;
            ic("align.more", "more", "Distribute", [this, mx, y, h] {
                for (const Menu& m : m_spec.menus) for (const Row& k : m.items) if (k.label == "Distribute") { openMenu(k.items, mx, y + h + 4); return; }
            });
        }
        x += 6;
        rule();
        btn("transform", "Free Transform", [this] { act("edit.transform"); });
    } else if (brush || local || mends) {
        if (fits(54)) {  // the tip and its size; pressed, every brush there is
            const Rect b{x, y, 50, h};
            const bool open = m_picker.has_value();
            if (open) m_c->fillRoundRect(b, kSmall.radius, ControlInk::groundOver); else lit(b, kSmall.radius, "opt:tip");
            qd::Json shown = m_brush.isObject() ? m_brush : object({{"size", Json(1)}});
            shown["size"] = Json(std::clamp(m_opt.size / 5, 5.0f, 16.0f));
            shown["hardness"] = Json(local ? 0.0 : m_opt.hardness / 100.0);
            if (local) shown["tip"] = Json("");
            m_brushMade = 0;
            brushPicture(shown, true, {b.x + 8, b.y + 1, 16, 16});
            text(std::to_string(static_cast<int>(std::lround(m_opt.size))), {b.x + 1, b.y + 16, 30, 11}, 10, C::textMuted, 400, 1);
            icon("chevron-down", {b.right() - 14, b.y + 9, 8, 8}, C::textMuted);
            Hit& tip = hit(b, "opt:tip");
            tip.tip = "Brush presets, size and hardness";
            tip.down = [this, b](const Mouse&) { if (m_picker) { m_picker.reset(); redraw(); } else openPicker(b.x, b.bottom() + 6); };
            x += 54;
        }
        if (brush) ic("settings", "brush-settings", "Brush Settings (F5)", [this] { show("brushSettings", true); }, shown("brushSettings"));
        rule();
        if (mends) {
            const auto percent = [&](const char* key, const char* name, double start) {
                if (!fits(measure(name, 13) + 7 + 54)) { x = end; return; }
                (void)label(name);
                number(std::string("opt:") + key, "", {x, y, 54, h}, brushAt(key).asNumber(start) * 100, 1, 100, 1, "%", [this, k = std::string(key)](double v, bool) { brushSet(k, Json(v / 100)); });
                x += 64;
            };
            const auto flag = [&](const char* key, const char* name, bool start) { bool v = brushAt(key).isBool() ? brushAt(key).asBool() : start; const float w = measure(name, Widgets::capsuleFont(r.h - 10)) + 23; if (!fits(w)) { x = end; return; } checkbox(std::string("opt:") + key, name, x, r.y, r.h, v, [this, k = std::string(key), v] { brushSet(k, Json(!v)); }); x += w + 12; };
            if (id == "heal") {
                const bool pieces = !brushAt("pieces").isBool() || brushAt("pieces").asBool();
                pickOne("pieces", "Type:", 124, {{"1", "Content-Aware"}, {"0", "Proximity Match"}}, pieces ? "1" : "0", [this](const std::string& k) { brushSet("pieces", Json(k == "1")); });
            } else if (id == "healingBrush") chk("aligned", "Aligned", m_opt.aligned);
            else if (id == "replace" || id == "backgroundEraser") {
                if (id == "replace") {
                    const std::string now = brushAt("mode").asString();
                    pickOne("replaces", "Mode:", 96, {{"hue ", "Hue"}, {"sat ", "Saturation"}, {"norm", "Color"}, {"lum ", "Luminosity"}}, now == "hue " || now == "sat " || now == "lum " ? now : "norm", [this](const std::string& k) { brushSet("mode", Json(k)); });
                }
                pickOne("look", "Sampling:", 122, {{"always", "Continuous"}, {"once", "Once"}, {"back", "Background Swatch"}}, brushAt("look").isString() ? brushAt("look").asString() : "always", [this](const std::string& k) { brushSet("look", Json(k)); });
                percent("tolerance", "Tolerance:", id == "replace" ? 0.3 : 0.5);
                if (id == "backgroundEraser") flag("sparesFront", "Protect Foreground Color", false);
            }
        } else if (id == "patternStamp") {
            std::vector<std::pair<std::string, std::string>> all;
            if (auto list = Json::parse(qd_photo_patterns_json())) for (const Json& q : list->asArray()) all.emplace_back(q.at("id").asString(), q.at("name").asString());
            pickOne("pattern", "Pattern:", 128, all, m_opt.pattern, [this](const std::string& k) { m_opt.pattern = k; });
        } else if (id == "mixer") {
            const auto percent = [&](const char* key, const char* name, double start) {
                if (!fits(measure(name, 13) + 7 + 54)) { x = end; return; }
                (void)label(name);
                number(std::string("opt:") + key, "", {x, y, 54, h}, brushAt(key).asNumber(start) * 100, 0, 100, 1, "%", [this, k = std::string(key)](double v, bool) { brushSet(k, Json(v / 100)); });
                x += 64;
            };
            percent("wet", "Wet:", 0.8);
            percent("load", "Load:", 0.5);
            percent("mix", "Mix:", 0.5);
        } else if (id == "smudge") {
            num("strength", "Strength:", 54, m_opt.strength, 1, 100, "%");
            const bool on = brushAt("finger").asBool();
            const float w = measure("Finger Painting", Widgets::capsuleFont(r.h - 10)) + 23;
            if (fits(w)) { checkbox("opt:finger", "Finger Painting", x, r.y, r.h, on, [this, on] { brushSet("finger", Json(!on)); }); x += w + 12; }
        }
        if (id == "stamp") chk("aligned", "Aligned", m_opt.aligned);
        if (id == "eraser") pickOne("eraser", "Mode:", 84, {{"brush", "Brush"}, {"pencil", "Pencil"}, {"block", "Block"}}, m_opt.eraser, [this](const std::string& k) { m_opt.eraser = k; });
        else if (id == "brush" || id == "pencil") {
            const std::string now = brushAt("under").asString() == "behind" ? "behind" : brushAt("under").asString() == "clear" ? "clear" : brushAt("mode").isString() ? brushAt("mode").asString() : "norm";
            const float lw = measure("Mode:", 13) + 7;
            if (fits(lw + 108)) {
                (void)label("Mode:");
                const Rect b{x, y, 108, h};
                dropdown("opt:mode", now == "behind" ? "Behind" : now == "clear" ? "Clear" : blendName(now), b, [this, b, now] {
                    std::vector<Row> rows = blendRows(now, false);
                    for (Row& k : rows) if (!k.separator && k.ui.empty()) k.ui = k.args.at("blend").asString();
                    std::vector<Row> under(2);
                    under[0].label = "Behind"; under[0].ui = "behind"; under[0].check = now == "behind" ? "on" : "";
                    under[1].label = "Clear"; under[1].ui = "clear"; under[1].check = now == "clear" ? "on" : "";
                    rows.insert(rows.begin() + std::min<std::ptrdiff_t>(2, static_cast<std::ptrdiff_t>(rows.size())), under.begin(), under.end());
                    openMenu(rows, b.x, b.bottom() + 4, [this](const Row& q) {
                        const bool own = q.ui == "behind" || q.ui == "clear";
                        brushSet("under", Json(own ? q.ui : "no"));
                        if (!own) brushSet("mode", Json(q.ui));
                    });
                });
                x += 118;
            } else x = end;
        }
        if (mends || id == "smudge") {}
        else if (brush) {
            num("opacity", "Opacity:", 54, m_opt.opacity, 1, 100, "%");
            const bool by = brushAt("transfers").asBool() && brushAt("opacities.by").asString() == "pressure";
            ic("presses", "pressure", "The pen's pressure sets the opacity", [this, by] { brushSet("transfers", Json(true)); brushSet("opacities.by", Json(by ? "off" : "pressure")); }, by);
        } else num("strength", id == "sponge" ? "Flow:" : id == "dodge" || id == "burn" ? "Exposure:" : "Strength:", 54, m_opt.strength, 1, 100, "%");
        if (brush && id != "pencil" && id != "smudge") {
            num("flow", "Flow:", 54, m_opt.flow, 1, 100, "%");
            ic("airbrush", "airbrush", "Airbrush: paint goes on coming while the pointer stands still", [this] { brushSet("buildUp", Json(!brushAt("buildUp").asBool())); }, brushAt("buildUp").asBool());
        }
        if (brush) {
            rule();
            const float lw = measure("Smoothing:", 13) + 7;
            if (fits(lw + 54)) {
                (void)label("Smoothing:");
                number("opt:smoothing", "", {x, y, 54, h}, brushAt("smoothing").asNumber() * 100, 0, 100, 1, "%", [this](double v, bool) { brushSet("smooth", Json(true)); brushSet("smoothing", Json(v / 100)); });
                x += 60;
                ic("smooth", "gear", "How the line is smoothed", [this, mx = x - 26, y, h] { smoothMenu(mx, y + h + 4); });
            } else x = end;
            if (fits(22 + 50)) {
                icon("angle", {x, y + 5, 16, 16}, C::textMuted);
                x += 20;
                number("opt:angle", "", {x, y, 48, h}, brushAt("angle").asNumber(), -180, 180, 1, "\u00B0", [this](double v, bool) { brushSet("angle", Json(v)); });
                x += 56;
            } else x = end;
        }
        rule();
        ic("pressure", "pressure-size", "The pen's pressure sets the size, whatever the brush says", [this] { m_opt.pressure = !m_opt.pressure; redraw(); }, m_opt.pressure);
        if (id == "brush" || id == "pencil" || id == "eraser") {
            const bool folded = brushAt("fold").isString() && brushAt("fold").asString() != "off";
            ic("fold", "symmetry", "Symmetry", [this, mx = x, y, h] { foldMenu(mx, y + h + 4); }, folded);
        }
    } else if (id == "patch") {
        pickOne("patchWay", "Patch:", 104, {{"source", "Source"}, {"destination", "Destination"}}, m_opt.patchThere ? "destination" : "source", [this](const std::string& k) { m_opt.patchThere = k == "destination"; });
        btn("patchFill", "Content-Aware Fill", [this] { run("edit.fillLike"); }, false, m_info.contains("selection") && m_info.at("selection").isArray() ? "" : "Draw round what is to go first");
    } else if (id == "redEye") {
        num("pupil", "Pupil Size:", 54, m_opt.pupil, 1, 100, "%");
        num("darken", "Darken Amount:", 54, m_opt.darken, 1, 100, "%");
    } else if (id == "magicEraser") {
        num("tolerance", "Tolerance:", 46, m_opt.tolerance, 0, 255, "");
        chk("contiguous", "Contiguous", m_opt.contiguous);
        chk("allLayers", "Sample All Layers", m_opt.allLayers);
        num("opacity", "Opacity:", 54, m_opt.opacity, 1, 100, "%");
    } else if (id == "gradient") {
        if (fits(96)) {
            const Rect b{x, y + 3, 90, 20};
            for (int i = 0; i < 90; ++i) {
                const auto a = rgbOf(m_front), z = rgbOf(m_back);
                const auto mix = [&](std::size_t c) { return static_cast<std::uint32_t>(a[c] + (z[c] - a[c]) * i / 89); };
                const Painter::Plain plain(m_painter);
                m_c->fillRect({b.x + static_cast<float>(i), b.y, 1, b.h}, rgb(mix(0) << 16 | mix(1) << 8 | mix(2)));
            }
            m_c->strokeRect(b, 1, ControlInk::border);
            x += 100;
        }
        ic("linear", "gradient", "Linear gradient", [this] { m_opt.radial = false; }, !m_opt.radial);
        ic("radial", "radial", "Radial gradient", [this] { m_opt.radial = true; }, m_opt.radial);
        ic("swap", "swap", "Turn the colours round (X)", [this] { std::swap(m_front, m_back); setColour(m_front); });
    } else if (id == "bucket") {
        num("tolerance", "Tolerance", 46, m_opt.tolerance, 0, 255, "");
        chk("contiguous", "Contiguous", m_opt.contiguous);
    } else if (id == "crop") {
        pickOne("ratio", "", 128, {{"free", "Any ratio"}, {"size", "W \u00D7 H \u00D7 Resolution"}, {"original", "Original ratio"}, {"1:1", "1 : 1 (Square)"}, {"4:5", "4 : 5"}, {"5:7", "5 : 7"}, {"2:3", "2 : 3"}, {"3:4", "3 : 4"}, {"9:16", "9 : 16"}, {"5:4", "5 : 4"}, {"7:5", "7 : 5"}, {"3:2", "3 : 2"}, {"4:3", "4 : 3"}, {"16:9", "16 : 9"}}, m_opt.ratio, [this](const std::string& k) { m_opt.ratio = k; fitCrop(); });
        if (m_opt.ratio.find(':') != std::string::npos) ic("turn", "swap", "Turn the ratio round", [this] { const auto i = m_opt.ratio.find(':'); m_opt.ratio = m_opt.ratio.substr(i + 1) + ":" + m_opt.ratio.substr(0, i); fitCrop(); });
        if (m_opt.ratio == "size") {
            const auto size = [&](const char* key, const char* name, float& v, const char* unit) { number(std::string("opt:") + key, name, {x, y, 104, h}, v, 1, 30000, 1, unit, [this, &v](double n, bool) { v = static_cast<float>(n); fitCrop(); }); x += 110; };
            if (fits(224)) { size("cropW", "W", m_opt.cropW, "px"); size("cropH", "H", m_opt.cropH, "px"); }
            if (fits(110)) size("cropPpi", "", m_opt.cropPpi, "ppi");
            ic("turn", "swap", "Swap width and height  (X)", [this] { std::swap(m_opt.cropW, m_opt.cropH); fitCrop(); });
        }
        if (m_opt.ratio != "free") btn("clear", "Clear", [this] { m_opt.ratio = "free"; });
        rule();
        ic("level", "ruler", "Straighten: draw a line along what should be level  (Ctrl)", [this] { m_levelling = !m_levelling && m_crop; }, m_levelling);
        if (fits(60)) {
            const float gx = x;
            ic("overlay", "swatches", "Lines over the crop  (O)", [this, gx, y, h] {
                std::vector<Row> rows;
                for (const auto& [k, n] : {std::pair{"thirds", "Rule of Thirds"}, {"grid", "Grid"}, {"diagonal", "Diagonal"}, {"triangle", "Triangle"}, {"golden", "Golden Ratio"}, {"spiral", "Golden Spiral"}}) { Row q; q.label = n; q.ui = k; q.check = setting("crop.overlay") == k ? "on" : ""; rows.push_back(q); }
                Row line;
                line.separator = true;
                rows.push_back(line);
                for (const auto& [k, n] : {std::pair{"auto", "Auto Show Overlay"}, {"always", "Always Show Overlay"}, {"never", "Never Show Overlay"}}) { Row q; q.label = n; q.ui = std::string("show:") + k; q.check = setting("crop.show") == k ? "on" : ""; rows.push_back(q); }
                openMenu(rows, gx, y + h + 4, [this](const Row& q) { if (q.ui.starts_with("show:")) set("crop.show", q.ui.substr(5)); else set("crop.overlay", q.ui); });
            });
            const float sx = x;
            ic("gear", "adjust", "Crop settings", [this, sx, y, h] { cropMenu(sx, y + h + 4); });
        }
        rule();
        chk("delete", "Delete cropped pixels", m_opt.deleteCropped);
        pickOne("cropFill", "Fill", 122, {{"clear", "Transparent"}, {"back", "Background colour"}}, m_opt.cropFill, [this](const std::string& k) { m_opt.cropFill = k; });
        rule();
        if (m_crop) {
            btn("cancel", "Cancel", [this] { finishTool(false); });
            btn("done", "Crop", [this] { finishTool(true); }, true);
        }
    } else if (id == "rectangle" || id == "ellipse" || id == "line") {
        if (id != "line") chk("filled", "Fill", m_opt.filled);
        num("stroke", "Stroke", 62, m_opt.strokeWidth, 0, 1000, "px");
        if (id == "rectangle") num("radius", "Radius", 62, m_opt.radius, 0, 2000, "px");
    } else if (types(id)) {
        const Json now = typeNow();
        ic("turn", "type-turn", "Turn the text upright or level", [this] { act("type.turn"); }, now.at("vertical").asBool());
        x += 4;
        if (fits(150)) { typeFamily("opt:", {x, y, 144, h}); x += 150; }
        if (fits(110)) { typeStyle("opt:", {x, y, 104, h}); x += 112; }
        if (fits(98)) { dial("opt:text", "type-size", "Font size", {x, y, 98, h}, now.at("size").asNumber(), 1, 5000, 1, "px", [this](double v, bool live) { typeSet(object({{"size", Json(v)}}), live); }, 1); x += 104; }
        pickOne("soft", "", 84, {{"smooth", "Smooth"}, {"none", "None"}}, now.at("sharp").asBool() ? "none" : "smooth", [this](const std::string& k) { typeSet(object({{"sharp", Json(k == "none")}}), false); });
        const std::string al = now.at("align").asString();
        for (const auto& [to, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"left", "align-l", "Left align text"}, {"center", "align-c", "Center text"}, {"right", "align-r", "Right align text"}})
            ic(std::string("text.") + to, name, tip, [this, k = std::string(to)] { typeSet(object({{"align", Json(k)}}), false); }, al == to || (al == "start" && typeSide() == to));
        x += 6;
        if (fits(34)) {
            const Rect sw{x, y + 3, 28, h - 6};
            swatch(sw, now.at("colour").asString(), 4);
            Hit& s = hit(sw, "opt:colour");
            s.tip = "Text color";
            s.down = [this, c = now.at("colour").asString()](const Mouse&) { typeColour(c); };
            x += 36;
        }
        ic("warp", "type-warp", typeLayer() ? "Warp Text" : m_spec.needs.at("text").c_str(), [this] { if (typeLayer()) act("type.warp"); else say(m_spec.needs.at("text")); });
        ic("panels", "properties", "Character and Paragraph panels", [this] { act("type.panels"); }, shown("character") || shown("paragraph"));
        x += 6;
        if (m_typing) {
            rule();
            btn("cancel", "Cancel", [this] { finishTool(false); });
            btn("done", "Done", [this] { finishTool(true); }, true);
        }
    } else if (id == "hand" || id == "zoom") {
        if (id == "zoom") {
            ic("in", "plus", "Zoom in", [this] { act("view.in"); });
            ic("out", "minus", "Zoom out", [this] { act("view.out"); });
            rule();
            chk("scrubby", "Scrubby Zoom", m_opt.scrubby);
            rule();
        }
        btn("actual", "100%", [this] { act("view.actual"); });
        btn("fit", "Fit Screen", [this] { act("view.fit"); });
        btn("fill", "Fill Screen", [this] { act("view.fill"); });
    } else if (id == "eyedropper") {
        (void)label("Click for the foreground colour, Alt+click for the background");
    }
}

void Editor::drawTools(const Rect& r) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    const bool two = turnedOn("tools.columns");
    columns({r.x, r.y, r.w, S::head}, !two, "tools:columns", two ? "One column" : "Two columns", [this, two] { set("tools.columns", two ? "0" : "1"); });
    // The tools and the colours in the height there is: DraftUI's step from one to the next, closer in a short window.
    int lines = 0, rules = 0, along = 0;
    for (const auto& g : m_spec.tools) { if (g.empty()) { ++rules; along = 0; } else if (!two || along++ % 2 == 0) ++lines; }
    const float foot = two ? 104.0f : 142.0f, step = std::clamp((r.h - S::head - 22 - foot - static_cast<float>(rules) * 9) / static_cast<float>(std::max(1, lines)), 18.0f, S::control + S::controlGap), size = std::min(S::control, step - 1);
    const float shape = std::min(S::toolIcon, size - 2), middle = r.x + r.w / 2;
    int column = 0;
    float y = r.y + S::head + 2;
    for (std::size_t g = 0; g < m_spec.tools.size(); ++g) {
        const auto& group = m_spec.tools[g];
        if (group.empty()) { if (std::exchange(column, 0)) y += step; m_c->fillRect({r.x + 9, y + 4, r.w - 18, 1}, C::divider); y += 9; continue; }
        const Tool* t = m_spec.tool(m_groupTool[static_cast<int>(g)]);
        if (!t) t = &group[0];
        const bool on = std::ranges::any_of(group, [&](const Tool& k) { return k.id == m_tool; });
        const std::string id = "tool:" + t->id;
        const Rect b{std::round(two ? middle + (column ? S::controlGap / 2 : -S::control - S::controlGap / 2) : middle - S::control / 2), y, S::control, size};
        // The ground of the chosen tool comes and goes; the pictures that stand on it change at once.
        const float chosen = flow("chosen:" + std::to_string(g), on ? 1.0f : 0.0f);
        if (chosen < 1) lit(b, kTight.radius, id, t->later.empty());
        if (chosen > 0) { Color a = m_painter.tone(C::accent); a.rgba = (a.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(std::lround(a.a() * chosen)); const Painter::Plain plain(m_painter); m_c->fillRoundRect(b, kTight.radius, a); }
        icon(t->icon, {b.x + (b.w - shape) / 2, b.y + (b.h - shape) / 2, shape, shape}, !t->later.empty() ? C::textOff : on ? C::onAccent : C::text);
        if (group.size() > 1) m_c->fillPolygon({{b.right(), b.bottom() - 4}, {b.right(), b.bottom()}, {b.right() - 4, b.bottom()}}, on ? C::onAccent : C::text);
        Hit& h = hit(b, id);
        h.tip = t->label + (t->key.empty() ? "" : "  (" + t->key + ")") + (t->later.empty() ? "" : ": " + t->later);
        const auto more = [this, g, b, r] {
            std::vector<Row> rows;
            for (const Tool& k : m_spec.tools[g]) { Row q; q.label = k.label; q.key = k.key; q.ui = k.id; q.later = k.later; q.check = k.id == m_tool ? "on" : ""; rows.push_back(q); }
            openMenu(rows, r.right() + S::panelGutter, b.y - MenuStyle::pad, [this](const Row& q) { setTool(q.ui); });
        };
        if (group.size() > 1) h.hover = more;
        h.down = [this, k = t->id, on, many = group.size() > 1, more](const Mouse& m) {
            if (many && (m.button == 1 || on)) more();  // the chosen tool, clicked again, shows the others of its group
            else setTool(k);
        };
        if (!two || column) y += step;
        if (two) column ^= 1;
    }
    // The two colours, and the small marks beside them.
    const float cx = middle, cy = r.bottom() - foot + 6;
    iconButton("tools:more", "more", {cx - 12, r.bottom() - foot - 18, 24, 18}, "Edit Toolbar", [this, r, foot] {
        std::vector<Row> rows;
        for (const Tool& k : m_spec.extra) { Row q; q.label = k.label; q.key = k.key; q.ui = k.id; q.later = k.later; q.check = k.id == m_tool ? "on" : ""; rows.push_back(q); }
        if (!rows.empty()) { Row line; line.separator = true; rows.push_back(line); }
        Row edit;
        edit.label = "Edit Toolbar\u2026";
        rows.push_back(edit);
        openMenu(rows, r.right() + S::panelGutter, r.bottom() - foot - 18, [this](const Row& q) { if (q.ui.empty()) act("app.toolbar"); else setTool(q.ui); });
    }, false, {}, 14);
    iconButton("colours:default", "fgbg", {cx - 17, cy - 4, 16, 16}, "Black and white  (D)", [this] { m_back = "#FFFFFF"; setColour("#000000"); }, false, {}, 11);
    iconButton("colours:swap", "swap", {cx + 1, cy - 4, 16, 16}, "Swap the colours  (X)", [this] { std::swap(m_front, m_back); setColour(m_front); }, false, {}, 11);
    const Rect back{cx - 3, cy + 25, 18, 18}, front{cx - 14, cy + 15, 18, 18};
    swatch(back, m_back, 4);
    Hit& bh = hit(back, "colours:back");
    bh.tip = "Background colour: " + m_back;
    bh.down = [this](const Mouse&) { std::swap(m_front, m_back); setColour(m_front); };
    m_c->fillRoundRect({front.x - 1.5f, front.y - 1.5f, front.w + 3, front.h + 3}, 5, C::bar);
    swatch(front, m_front, 4);
    Hit& fh = hit(front, "colours:front");
    fh.tip = "Foreground colour: " + m_front;
    fh.down = [this](const Mouse&) { show("color"); };
    // One under another, or beside each other in two columns.
    float at = cy + 49;
    int nth = 0;
    const auto mark = [&](const char* id, const char* name, const char* tip, std::function<void()> go, bool on, const char* off) {
        iconButton(id, name, {two ? middle + (nth % 2 ? 1.0f : -25.0f) : cx - 12, at, 24, 22}, tip, std::move(go), on, off, 16);
        if (!two || nth % 2) at += 24;
        ++nth;
    };
    mark("quickmask", "quick-mask", "Quick Mask  (Q)", {}, false, "Not in this version yet");
    mark("compare:tool", "compare", "Quick Compare: beside the picture as it was opened", [this] { act("view.compare"); }, m_compare.has_value(), m_docs.empty() ? "Open a picture first" : "");
    mark("screen", "screen", "Screen Mode  (F)", [this, x = r.right() + S::panelGutter, y = at] {
        std::vector<Row> rows;
        for (const auto& [n, mode, name] : {std::tuple{0, "", "Standard Screen Mode"}, {1, "full", "Full Screen Mode With Menu Bar"}, {2, "picture", "Full Screen Mode"}}) { Row q; q.label = name; q.ui = "view.screen"; q.args = object({{"mode", Json(mode)}}); q.check = m_screen == n ? "on" : ""; rows.push_back(q); }
        openMenu(rows, x, y - 70);
    }, m_screen != 0, "");
}

// ---------------------------------------------------------------- the picture
void Editor::drawDocument(const Rect& r) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    if (m_docs.empty()) { m_view = {}; drawStart(r); return; }
    const std::vector<Rect> tiles = tileRects(r);
    if (tiles.empty()) { drawPane(r, false); return; }
    m_c->fillRect(r, m_theme == "light" ? C::gutterLight : C::gutter);
    for (std::size_t i = 0; i < tiles.size() && i < m_tiles.size(); ++i) {
        const auto it = std::ranges::find(m_docs, m_tiles[i], &Doc::key);
        if (it == m_docs.end()) continue;
        if (static_cast<std::size_t>(it - m_docs.begin()) == m_at) drawPane(tiles[i], true); else drawQuiet(*it, tiles[i]);
    }
}
void Editor::drawPane(const Rect& r, bool alone) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    float x = r.x + 6;
    for (std::size_t i = 0; i < m_docs.size(); ++i) {
        const Doc& d = m_docs[i];
        if (alone && i != m_at) continue;
        const bool on = i == m_at;
        std::string s = d.name;
        if (on) {
            s += " @ " + trimmed(goal().zoom * m_c->scale().factor() * 100, 1) + "%";
            if (const Json* a = activeLayer()) s += " (" + a->at("name").asString() + ", RGB/8)";
            if (m_info.at("dirty").asBool()) s += " *";
        }
        const float w = std::min(measure(s, 12, on ? 500 : 400) + 42, 340.0f);
        if (x + w > r.right() - 6) break;
        const Rect b{x, r.y + 4, w, S::tabRow - 4};
        const std::string id = "tab:" + std::to_string(i);
        if (on) {
            m_c->fillRoundRect(b, kSmall.radius, C::control);
            const Rect line = flow("tabline:documents", Rect{b.x - r.x + 8, 0, b.w - 16, 2});
            m_c->fillRoundRect({r.x + line.x, b.y, line.w, line.h}, 1, C::accent);
        } else lit(b, kSmall.radius, id);
        text(s, {b.x + 12, b.y, b.w - 38, b.h}, 12, on ? C::textStrong : C::textMuted, on ? 500 : 400);
        Hit& tab = hit(b, id);
        tab.down = [this, i, b](const Mouse& m) {
            if (m.button == 2) { closeDoc(i); return; }
            if (i != m_at) { finishTool(true); land(); m_at = i; refresh(); }
            if (m.button != 1) return;
            const auto row = [](const char* label, const char* ui, const char* later = "", const char* key = "") { Row k; k.label = label; k.ui = ui; k.later = later; k.key = key; return k; };
            Row line;
            line.separator = true;
            openMenu({row("Close", "file.close", "", "Ctrl+W"), row("Close All", "file.closeAll", "", "Ctrl+Alt+W"), row("Close Others", "file.closeOthers", m_docs.size() < 2 ? "It is the only one open" : "", "Ctrl+Alt+P"), line,
                      row("Move to New Window", "", "Windows of their own are not in this version yet"), line, row("New Document\u2026", "file.new", "", "Ctrl+N"), row("Open\u2026", "file.open", "", "Ctrl+O"), line,
                      row("Show in Explorer", "file.reveal", m_docs[i].path.empty() ? "The picture was not saved yet" : "")}, m.x, b.bottom() + 4);
        };
        if (!alone) tab.drag = [this](const Mouse& m) {  // along the row: past the middle of a neighbour it takes its place
            for (const Hit& h : m_hits) {
                if (!h.id.starts_with("tab:") || h.id.ends_with(".close") || !inside(h.r, m.x, m.y)) continue;
                const auto j = static_cast<std::size_t>(std::atoi(h.id.c_str() + 4));
                const float mid = h.r.x + h.r.w / 2;
                if (j >= m_docs.size() || j == m_at || (j > m_at ? m.x < mid : m.x > mid)) return;
                land();
                std::swap(m_docs[m_at], m_docs[j]);  // one at a time, so the others keep their order
                m_at = j;
                m_drawnOf = nullptr;
                redraw();
                return;
            }
        };
        iconButton(id + ".close", "close", {b.right() - 24, b.y + 5, 18, 18}, "Close  (Ctrl+W)", [this, i] { closeDoc(i); }, false, {}, 11);
        x += w + 4;
    }
    const Rect status{r.x, r.bottom() - S::status, r.w, S::status};
    const float inset = m_rulers ? S::ruler : 0, top = r.y + S::tabRow + 2;
    const Rect whole{r.x + 1, top, r.w - 2, status.y - top}, all{whole.x, whole.y, whole.w - S::bars, whole.h};
    m_c->fillRect(all, C::pasteboard);
    placeView({all.x + inset, all.y + inset, all.w - inset, all.h - inset});
    drawView(m_view);
    if (m_rulers) drawRulers(all);
    if (m_compare) drawCompareChoice();
    else if (m_barOn) drawTaskBar();
    drawStatus(status);
    drawBars(whole, status);
}

void Editor::placeView(const Rect& r) {
    const Rect was = std::exchange(m_view, r);
    if (was.w == r.w && was.h == r.h && was.x == r.x) return;
    if (Doc* d = doc(); d && d->fitted) fit();
}

void Editor::drawView(const Rect& r) {
    const float f = m_c->scale().factor();
    const int w = static_cast<int>(std::round(r.right() * f) - std::round(r.x * f)), h = static_cast<int>(std::round(r.bottom() * f) - std::round(r.y * f));
    if (w < 2 || h < 2) return;
    const Doc& d = m_docs[m_at];
    const std::size_t need = static_cast<std::size_t>(w) * h * 4;
    if (m_pixels.size() != need) m_pixels.resize(need);
    // The corner lands on a whole pixel, so a picture at 100% is drawn as it is.
    const qd_photo_view v{d.zoom * f, std::round(d.x * f), std::round(d.y * f), w, h, m_extras && m_antsOn && !m_box ? m_ants : -1, f};
    // A light under a button or a menu that fades does not change the picture, and drawing that is the dear part.
    const std::array<double, 7> now{v.zoom, v.x, v.y, static_cast<double>(w), static_cast<double>(h), static_cast<double>(v.ants), static_cast<double>(m_at)};
    // The same view of the same document: only what changed in it is drawn again.
    const bool same = now == m_drawn && m_drawnOf == photo();
    if (m_stale || !same) m_stale = !(same ? qd_photo_redraw(photo(), &v, m_pixels.data(), nullptr) : qd_photo_draw(photo(), &v, m_pixels.data()));
    m_drawn = now;
    m_drawnOf = photo();
    if (!m_stale) m_c->drawImage(m_pixels.data(), w, h, w * 4, r);
    m_c->pushClip(r);
    if (m_compare) drawCompare(v);
    if (m_extras) { drawGrids(); drawGuides(); }
    drawOver();
    m_c->popClip();
    Hit& k = hit(r, "view", Cursor::Cross);
    k.down = [this](const Mouse& m) { viewDown(m); };
    k.drag = [this](const Mouse& m) { viewDrag(m); };
    k.up = [this](const Mouse& m) { viewUp(m); };
    if (m_compare) { m_c->pushClip(r); drawCompareBar(); m_c->popClip(); }
}

// The grid, the pixels' own when they are large enough to tell apart, and the edge of the active layer.
void Editor::drawGrids() {
    const Painter::Plain plain(m_painter);  // it lies on the photograph, not on the interface
    const Doc& d = m_docs[m_at];
    const double W = m_info.at("width").asNumber(), H = m_info.at("height").asNumber();
    const auto a = toScreen(0, 0), b = toScreen(W, H);
    const float l = std::max(m_view.x, a[0]), t = std::max(m_view.y, a[1]), r = std::min(m_view.right(), b[0]), e = std::min(m_view.bottom(), b[1]);
    if (r <= l || e <= t) return;
    const auto lines = [&](double every, Color c, int skip) {
        const auto p0 = toDoc(l, t), p1 = toDoc(r, e);
        for (double k = std::ceil(p0[0] / every); k * every < std::min(p1[0], W); ++k)
            if (k > 0 && (!skip || std::fmod(k, skip) != 0)) { const float x = toScreen(k * every, 0)[0]; m_c->line({x, t}, {x, e}, 1, c); }
        for (double k = std::ceil(p0[1] / every); k * every < std::min(p1[1], H); ++k)
            if (k > 0 && (!skip || std::fmod(k, skip) != 0)) { const float y = toScreen(0, k * every)[1]; m_c->line({l, y}, {r, y}, 1, c); }
    };
    const auto faint = [](unsigned alpha) { return rgba((C::textFaint.rgba & ~0xFFu) | alpha); };  // a middle grey: seen on white and on black
    if (m_pixelGrid && d.zoom * m_c->scale().factor() >= 6) lines(1, faint(0x50), 0);
    if (m_grid) {
        // A line every 100 pixels and three between, doubled while they are too close together to see through.
        double every = settingNumber("grid.every");
        const auto parts = static_cast<int>(settingNumber("grid.parts"));
        while (every * d.zoom < 32) every *= 2;
        if (parts > 1 && every * d.zoom / parts >= 8) lines(every / parts, faint(0x50), parts);
        lines(every, faint(0xB0), 0);
    }
    if (m_edges && m_info.contains("bounds")) {
        const Json& q = m_info.at("bounds");
        const auto n = [&](std::size_t i) { return q.asArray()[i].asNumber(); };
        if (n(2) > 0) { const auto p = toScreen(n(0), n(1)), z = toScreen(n(0) + n(2), n(1) + n(3)); m_c->strokeRect({p[0], p[1], z[0] - p[0], z[1] - p[1]}, 1, m_painter.tone(C::accent)); }
    }
}

void Editor::drawOver() {
    const Color accent = m_painter.tone(C::accent), accentLine = m_painter.tone(ControlColors::accentHover);
    const Painter::Plain plain(m_painter);  // it lies on the photograph, not on the interface
    const auto P = [&](const std::array<float, 2>& p) { return Canvas::Point{p[0], p[1]}; };
    const auto two = [&](const std::vector<Canvas::Point>& p) { m_c->polyline(p, 2.4f, rgba(0x00000088)); m_c->polyline(p, 1.1f, C::white); };
    const auto round = [&](float cx, float cy, float rx, float ry) {
        std::vector<Canvas::Point> p;
        const int n = std::clamp(static_cast<int>(std::max(rx, ry)), 24, 160);
        for (int i = 0; i <= n; ++i) { const float t = static_cast<float>(i) / static_cast<float>(n) * 6.2831853f; p.push_back({cx + rx * std::cos(t), cy + ry * std::sin(t)}); }
        return p;
    };
    if (m_drag.on && m_drag.moved) {
        const auto a = toScreen(m_drag.x0, m_drag.y0), b = toScreen(m_drag.x1, m_drag.y1);
        const std::string& t = m_drag.tool;
        if (t == "marquee" || t == "rectangle" || t == "type" || (t == "zoom" && !m_opt.scrubby)) two({P(a), {b[0], a[1]}, P(b), {a[0], b[1]}, P(a)});
        else if (t == "ellipseMarquee" || t == "ellipse") two(round((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, std::fabs(b[0] - a[0]) / 2, std::fabs(b[1] - a[1]) / 2));
        else if (t == "line" || t == "gradient") two({P(a), P(b)});
        else if (t == "level") {
            two({P(a), P(b)});
            double by = std::atan2(m_drag.y1 - m_drag.y0, m_drag.x1 - m_drag.x0) * 180 / std::numbers::pi;
            while (by > 45) by -= 90;
            while (by <= -45) by += 90;
            const std::string s = trimmed(by, 1) + "\u00B0";
            const float w = measure(s, 11, 400, true) + 16;
            const Rect tag{std::min(m_mouse.x + 14, m_view.right() - w - 4), std::min(m_mouse.y + 16, m_view.bottom() - 28), w, 22};
            m_c->fillRoundRect(tag, 5, rgba(0x111111E6));
            text(s, tag, 11, C::white, 400, 1, true);
        }
        else if (t == "patch" && m_drag.handle == 1 && m_drag.moved) {  // where it is taken from
            const Json& b = m_info.at("selection");
            if (b.isArray()) {
                const auto n = [&](std::size_t i) { return b.asArray()[i].asNumber(); };
                const double dx = m_drag.x1 - m_drag.x0, dy = m_drag.y1 - m_drag.y0;
                const auto p = toScreen(n(0) + dx, n(1) + dy), q = toScreen(n(0) + n(2) + dx, n(1) + n(3) + dy);
                two({{p[0], p[1]}, {q[0], p[1]}, {q[0], q[1]}, {p[0], q[1]}, {p[0], p[1]}});
            }
        }
        else if (t == "lasso" || t == "patch") { std::vector<Canvas::Point> p; for (const auto& [x, y] : m_drag.points) p.push_back(P(toScreen(x, y))); if (p.size() > 1) two(p); }
        if (t == "marquee" || t == "ellipseMarquee" || t == "rectangle" || t == "ellipse" || t == "move" || t == "line") {  // the size, or how far, beside the pointer
            const std::string s = trimmed(t == "move" ? m_drag.x1 - m_drag.x0 : std::fabs(m_drag.x1 - m_drag.x0), 0) + (t == "move" ? ", " : " \u00D7 ") + trimmed(t == "move" ? m_drag.y1 - m_drag.y0 : std::fabs(m_drag.y1 - m_drag.y0), 0) + " px";
            const float w = measure(s, 11, 400, true) + 16;
            const Rect q{std::min(m_mouse.x + 14, m_view.right() - w - 4), std::min(m_mouse.y + 16, m_view.bottom() - 28), w, 22};
            m_c->fillRoundRect(q, 5, rgba(0x111111E6));
            text(s, q, 11, C::white, 400, 1, true);
        }
    }
    if (!m_polygon.empty()) {
        std::vector<Canvas::Point> p;
        for (const auto& [x, y] : m_polygon) p.push_back(P(toScreen(x, y)));
        m_c->fillRoundRect({p[0].x - 3, p[0].y - 3, 6, 6}, 3, C::white);
        p.push_back({m_mouse.x, m_mouse.y});
        two(p);
    }
    if (auto k = controlsBox()) {  // asked for in the options, before anything is transformed
        m_box = k;
        const auto q = boxOnScreen();
        m_box.reset();
        m_c->polyline({P(q[0]), P(q[1]), P(q[2]), P(q[3]), P(q[0])}, 1, accentLine);
        for (std::size_t i = 0; i < 8; ++i) {
            const auto &a = q[i / 2], &b = q[(i / 2 + 1) % 4];
            const float x = i % 2 ? (a[0] + b[0]) / 2 : a[0], y = i % 2 ? (a[1] + b[1]) / 2 : a[1];
            m_c->fillRoundRect({x - 4, y - 4, 8, 8}, 1.5f, accent);
            m_c->fillRoundRect({x - 3, y - 3, 6, 6}, 1, C::white);
        }
    }
    if (m_box || m_crop) {
        const auto q = boxOnScreen();
        if (m_crop) {
            const auto dark = static_cast<unsigned>(std::lround(std::clamp(settingNumber("crop.opacity"), 0.0, 100.0) * 2.55));
            const Color shade = !turnedOn("crop.outside") ? C::pasteboard : turnedOn("crop.shield") ? Color{(C::black.rgba & ~0xFFu) | dark} : Color{C::black.rgba & ~0xFFu};
            const float l = q[0][0], t = q[0][1], r = q[2][0], b = q[2][1];
            m_c->fillRect({m_view.x, m_view.y, m_view.w, t - m_view.y}, shade);
            m_c->fillRect({m_view.x, b, m_view.w, m_view.bottom() - b}, shade);
            m_c->fillRect({m_view.x, t, l - m_view.x, b - t}, shade);
            m_c->fillRect({r, t, m_view.right() - r, b - t}, shade);
            drawCropGuide({l, t, r - l, b - t});
        }
        if (m_box) drawBox(); else drawBoxFrame();
    }
    drawWarping();
    if (m_typing) drawTyping();
    drawFolds();
    // The brush as large as it paints.
    const std::string t = toolNow(m_mouse.mods);
    if (m_inside && (m_hot == "view" || (m_held && m_held->id == "view")) && (brushes(t) || t == "heal" || t == "remove" || t == "healingBrush" || t == "replace" || t == "backgroundEraser" || t == "blur" || t == "sharpen" || t == "dodge" || t == "burn" || t == "sponge")) {
        const float r = std::max(1.0f, static_cast<float>(m_opt.size / 2 * m_docs[m_at].zoom));
        const std::string how = setting("cursors.brush");
        if (how == "tip" && r >= 3) {
            if (!brushes(t) || !drawTip(m_mouse.x, m_mouse.y)) two(round(m_mouse.x, m_mouse.y, r, r));
            if (turnedOn("cursors.cross") && r > 8) { two({{m_mouse.x - 4, m_mouse.y}, {m_mouse.x + 4, m_mouse.y}}); two({{m_mouse.x, m_mouse.y - 4}, {m_mouse.x, m_mouse.y + 4}}); }
        } else { two({{m_mouse.x - 6, m_mouse.y}, {m_mouse.x + 6, m_mouse.y}}); two({{m_mouse.x, m_mouse.y - 6}, {m_mouse.x, m_mouse.y + 6}}); }
        if ((t == "stamp" || t == "healingBrush") && m_cloneFrom) {
            const auto [px, py] = toDoc(m_mouse.x, m_mouse.y);
            const auto s = m_cloneOffset ? toScreen(px + (*m_cloneOffset)[0], py + (*m_cloneOffset)[1]) : toScreen((*m_cloneFrom)[0], (*m_cloneFrom)[1]);
            two({{s[0] - 7, s[1]}, {s[0] + 7, s[1]}});
            two({{s[0], s[1] - 7}, {s[0], s[1] + 7}});
        }
    }
}

void Editor::drawTaskBar() {
    if (m_form || m_style || m_drag.on || m_box || m_crop || m_warping || m_typing || !m_popups.empty()) return;
    const bool sel = m_info.at("selection").isArray();
    const Json* a = activeLayer();
    if (!a) return;
    struct Act { const char *id, *name, *icon; std::function<void()> go; std::string off; };
    const auto why = [&](const char* needs) { Row k; k.needs = needs; return whyNot(k); };
    std::vector<Act> acts;
    const bool blank = !sel && m_docs[m_at].path.empty() && m_info.at("history").size() < 2;  // new, and nothing in it yet
    if (blank) {
        acts = {{"generate", "Generate image", "sparkle", {}, "Needs Draft AI, which is not connected to this program yet"},
                {"add", "Add from device", "add-image", [this] { act("file.place"); }, ""}};
    } else if (sel) {
        acts = {{"fill", "Generative Fill", "sparkle", {}, "Needs Draft AI, which is not connected to this program yet"},
                {"modify", "Modify", "marquee", {}, ""},
                {"mask", "Create mask", "mask", [this] { run("mask.add", object({{"from", Json("selection")}})); }, a->contains("mask") ? "The layer already has a mask" : ""},
                {"invert", "Invert", "invert", [this] { run("select.inverse"); }, ""},
                {"paint", "Fill", "bucket", [this] { act("edit.fillFront"); }, ""},
                {"none", "Deselect", "close", [this] { run("select.none"); }, ""}};
    } else {
        acts = {{"subject", "Select subject", "quick-sel", {}, "Needs Draft AI, which is not connected to this program yet"},
                {"transform", "Transform", "transform", [this] { beginTransform(); }, why("layer")},
                {"adjust", "Adjust", "adjust", [this] { show("adjustments"); }, ""},
                {"crop", "Crop", "crop", [this] { setTool("crop"); }, ""}};
    }
    acts.push_back({"more", "", "more", {}, ""});
    constexpr float high = 36, tall = 26;
    float w = 22 + 4;
    std::vector<float> wide;
    for (const Act& k : acts) { wide.push_back(*k.name ? measure(k.name, 13, 500) + 40 : 30); w += wide.back() + 6; }
    while (w > m_view.w - 24 && acts.size() > 2) { w -= wide[wide.size() - 2] + 6; wide.erase(wide.end() - 2); acts.erase(acts.end() - 2); }
    // Under the picture, in the middle of it, until it is taken by its grip and put elsewhere.
    const Doc& d = m_docs[m_at];
    const float left = m_view.x + 4, below = m_view.bottom() - high - 8;
    Rect r{std::round(m_view.x + static_cast<float>(d.x + d.width * d.zoom / 2) - w / 2), std::round(m_view.y + static_cast<float>(d.y + d.height * d.zoom) + 10), w, high};
    if (m_barAt) { r.x += (*m_barAt)[0]; r.y += (*m_barAt)[1]; }
    r.x = std::clamp(r.x, left, std::max(left, m_view.right() - w - 4));
    r.y = std::clamp(r.y, m_view.y + 4, std::max(m_view.y + 4, below));
    m_c->fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 3}, kSmall.radius + 1, rgba(0x00000066));
    m_c->fillRoundRect(r, kSmall.radius, C::control);
    m_c->strokeRoundRect(r, kSmall.radius, 1, C::controlRaised);
    hit(r, "task");
    icon("grip", {r.x + 2, r.y + (high - 20) / 2, 20, 20}, ink("task:grip", C::textStrong, C::textMuted));
    Hit& grip = hit({r.x, r.y, 22, r.h}, "task:grip", Cursor::Move);
    grip.tip = "Drag to move this bar";
    grip.down = [this](const Mouse& m) { const auto at = m_barAt.value_or(std::array<float, 2>{}); m_drag.sx = m.x - at[0]; m_drag.sy = m.y - at[1]; };
    grip.drag = [this](const Mouse& m) { m_barAt = {m.x - m_drag.sx, m.y - m_drag.sy}; };
    float x = r.x + 22;
    for (std::size_t i = 0; i < acts.size(); ++i) {
        Act& k = acts[i];
        const std::string id = std::string("task:") + k.id;
        const Rect b{x, r.y + (high - tall) / 2, wide[i], tall};
        const bool off = !k.off.empty();
        {
            const Pressed press(*this, off ? std::string() : id, b);
            lit(b, kSmall.radius, id, !off);
            const Color c = off ? C::textOff : C::textStrong;
            if (*k.name) {
                m_c->strokeRoundRect(b, kSmall.radius, 1, off ? C::controlRaised : C::textOff);
                icon(k.icon, {b.x + 7, b.y + 4, 18, 18}, c);
                text(k.name, {b.x + 30, b.y, b.w - 34, b.h}, 13, c, 500);
            } else icon(k.icon, {b.x + 6, b.y + 4, 18, 18}, c);
        }
        Hit& h = hit(b, id);
        if (off) h.tip = std::string(k.name) + ": " + k.off;
        if (std::string_view(k.id) == "more") {
            h.tip = "More";
            h.down = [this, b](const Mouse&) {
                Row hide, back;
                hide.label = "Hide This Bar"; hide.ui = "hide";
                back.label = "Put It Back in Its Place"; back.ui = "back"; back.later = m_barAt ? "" : "It is in its place";
                openMenu({hide, back}, b.x, b.y - 82, [this](const Row& q) { if (q.ui == "hide") { m_barOn = false; say("Window > Contextual Task Bar brings it back"); } else m_barAt.reset(); });
            };
        } else if (std::string_view(k.id) == "modify")
            h.down = [this, b](const Mouse&) {
                for (const Menu& m : m_spec.menus)
                    for (const Row& q : m.items)
                        if (!q.items.empty() && q.items[0].ui == "dialog.selection") openMenu(q.items, b.x, b.y - 8 - 2 * MenuStyle::pad - static_cast<float>(q.items.size()) * (MenuStyle::row + MenuStyle::gap));
            };
        else h.down = [this, go = k.go, why = k.off](const Mouse&) { if (why.empty()) go(); else say(why); };
        x += wide[i] + 6;
    }
}

void Editor::drawBars(const Rect& all, const Rect& status) {
    // A picture can be pushed until a little of it is left at the edge: that is the way there is, and the thumb is the
    // part of it that is seen.
    Doc& d = m_docs[m_at];
    const auto one = [&](const Rect& track, bool down, double size, double seen, double& at) {
        constexpr double left = 40;
        const double way = size + 2 * seen - 2 * left, from = seen - left - at;  // 0: the picture hangs at the far edge
        const float length = down ? track.h : track.w, thumb = std::clamp(static_cast<float>(seen / way) * length, 28.0f, length);
        const float place = static_cast<float>(std::clamp(from / std::max(1.0, way - seen), 0.0, 1.0)) * (length - thumb);
        const std::string id = down ? "bar:down" : "bar:across";
        const float g = std::max(over(id), held(id));
        Color c = m_painter.tone(C::textFaint);
        c.rgba = (c.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(90 + 90 * g);
        const float thin = 6 + 2 * g;
        {
            const Painter::Plain plain(m_painter);
            m_c->fillRoundRect(down ? Rect{track.x + (track.w - thin) / 2, track.y + place, thin, thumb} : Rect{track.x + place, track.y + (track.h - thin) / 2, thumb, thin}, thin / 2, c);
        }
        Hit& h = hit(track, id);
        h.down = [this, down, id, place, thumb, track, &at](const Mouse& m) {
            land();
            m_drag.viewX = at;
            m_drag.viewY = down ? m.y : m.x;
            const float p = static_cast<float>(m_drag.viewY) - (down ? track.y : track.x);
            m_drag.x0 = p >= place && p <= place + thumb ? 0 : 1;  // beside the thumb: a windowful that way
            if (m_drag.x0 > 0) { doc()->fitted = false; at += (p < place ? 1 : -1) * 0.9 * (down ? track.h : track.w); }
        };
        h.drag = [this, down, way, seen, size, length, thumb, &at](const Mouse& m) {
            if (m_drag.x0 > 0) return;
            doc()->fitted = false;
            at = std::clamp(m_drag.viewX - ((down ? m.y : m.x) - m_drag.viewY) / std::max(1.0f, length - thumb) * (way - seen), left - size, seen - left);
        };
    };
    one({all.right() - S::bars, all.y, S::bars, all.h}, true, d.height * d.zoom, m_view.h, d.y);
    if (const Rect low{status.x + std::max(420.0f, status.w * 0.45f), status.y, status.w * 0.55f - 190, status.h}; low.w > 120) one(low, false, d.width * d.zoom, m_view.w, d.x);
}

void Editor::drawStatus(const Rect& r) {
    const float f = m_c->scale().factor();
    number("zoom", "", {r.x + 2, r.y + 1, 62, 18}, goal().zoom * f * 100, 0.2, 6400, 10, "%", [this, f](double v, bool live) { if (!live) zoomTo(v / 100 / f, m_view.w / 2, m_view.h / 2); }, goal().zoom * f >= 1 ? 1 : 2);
    const std::string said = readout(setting("status.shows"));
    const float sw = std::min(measure(said, 11.5f) + 2, 300.0f);
    text(said, {r.x + 76, r.y, sw, r.h}, 11.5f, C::textMuted);
    iconButton("status.menu", "chevron-right", {r.x + 86 + sw, r.y, 20, 20}, "What is shown here", [this, x = r.x + 86 + sw, y = r.y] {
        std::vector<Row> rows;
        const std::string now = setting("status.shows");
        for (const auto& [id, n] : {std::pair{"size", "Document Dimensions"}, {"sizes", "Document Sizes"}, {"profile", "Document Profile"}, {"timing", "Timing"}, {"layers", "Layer Count"}, {"tool", "Current Tool"}}) { Row q; q.label = n; q.ui = id; q.check = now == id ? "on" : ""; rows.push_back(q); }
        openMenu(rows, x, y - 6 * 32 - 14, [this](const Row& q) { set("status.shows", q.ui); });
    }, false, {}, 11);
    if (const auto j = std::ranges::find(m_jobs, false, &Job::silent); j != m_jobs.end()) text("Saving " + j->name + "\u2026", {r.x + 122 + sw, r.y, 260, r.h}, 11.5f, C::text);
    if (m_inside && m_hot == "view" && r.w > 520) {
        const auto [x, y] = toDoc(m_mouse.x, m_mouse.y);
        text("X " + trimmed(std::floor(x), 0) + "   Y " + trimmed(std::floor(y), 0), {r.right() - 170, r.y, 158, r.h}, 11, C::textMuted, 400, 2, true);
    }
}

void Editor::drawRulers(const Rect& r) {
    const float s = S::ruler;
    m_c->fillRect({r.x, r.y, r.w, s}, C::bar);
    m_c->fillRect({r.x, r.y, s, r.h}, C::bar);
    const Doc& d = m_docs[m_at];
    // One of the unit in pixels of the picture; a percent is of each side by itself.
    const std::string unit = setting("units.rulers");
    const double ppi = m_info.at("ppi").asNumber(72), one = unit == "in" ? ppi : unit == "cm" ? ppi / 2.54 : unit == "mm" ? ppi / 25.4 : unit == "pt" ? ppi / 72 : unit == "pc" ? ppi / 6 : 1;
    const double oneX = unit == "%" ? m_info.at("width").asNumber(1) / 100 : one, oneY = unit == "%" ? m_info.at("height").asNumber(1) / 100 : one;
    const auto stepFor = [&](double by) {
    double step = 1;
    for (const double k : {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1., 2., 5., 10., 20., 50., 100., 200., 500., 1000., 2000., 5000., 10000., 20000., 50000.}) { step = k; if (k * by * d.zoom >= 66 && (k >= 1 || by > 1)) break; }
    return step;
    };
    const double stepX = stepFor(oneX), stepY = stepFor(oneY);
    m_rulerStep = {stepX / 5 * oneX, stepY / 5 * oneY};
    const auto name = [](double v) { return std::fabs(v) >= 10000 ? trimmed(v / 1000, 1) + "k" : trimmed(v, 2); };
    const Color tick = C::rulerMinor;
    m_c->pushClip({r.x + s, r.y, r.w - s, s});
    // Counted in fifths, so that a tenth added a hundred times is still where it should be.
    for (double n = std::floor(-d.x / d.zoom / oneX / stepX) * 5; m_view.x + d.x + n * stepX / 5 * oneX * d.zoom < r.right(); ++n) {
        const double v = n * stepX / 5;
        const float x = static_cast<float>(m_view.x + d.x + v * oneX * d.zoom);
        const bool big = std::fmod(n, 5) == 0;
        m_c->fillRect({x, big ? r.y : r.y + s - 5, 1, big ? s : 5}, big ? C::rulerMajor : tick);
        if (big) text(name(v), {x + 4, r.y, 60, s - 3}, 9.5f, C::textMuted, 400, 0, true);
    }
    m_c->popClip();
    m_c->pushClip({r.x, r.y + s, s, r.h - s});
    for (double n = std::floor(-d.y / d.zoom / oneY / stepY) * 5; m_view.y + d.y + n * stepY / 5 * oneY * d.zoom < r.bottom(); ++n) {
        const double v = n * stepY / 5;
        const float y = static_cast<float>(m_view.y + d.y + v * oneY * d.zoom);
        const bool big = std::fmod(n, 5) == 0;
        m_c->fillRect({big ? r.x : r.x + s - 5, y, big ? s : 5, 1}, big ? C::rulerMajor : tick);
        if (big) {  // one digit under another, as upright rulers are read
            const std::string t = name(v);
            for (std::size_t i = 0; i < t.size(); ++i) text(t.substr(i, 1), {r.x + 2, y + 2 + static_cast<float>(i) * 9, s - 6, 10}, 9, C::textMuted, 400, 1, true);
        }
    }
    m_c->popClip();
    m_c->fillRect({r.x, r.y, s, s}, C::bar);
    if (m_inside && inside(m_view, m_mouse.x, m_mouse.y)) {  // where the pointer is
        m_c->fillRect({m_mouse.x, r.y, 1, s}, C::accent);
        m_c->fillRect({r.x, m_mouse.y, s, 1}, C::accent);
    }
    // A guide comes out of them; the other button says what they count in.
    for (const bool vertical : {false, true}) {
        Hit& k = hit(vertical ? Rect{r.x, r.y + s, s, r.h - s} : Rect{r.x + s, r.y, r.w - s, s}, vertical ? "ruler:left" : "ruler:top");
        k.down = [this, vertical](const Mouse& m) {
            if (m.button == 0) { guideDown(-1, vertical, m); return; }
            std::vector<Row> rows;
            const std::string now = setting("units.rulers");
            for (const auto& [id, n] : {std::pair{"px", "Pixels"}, {"in", "Inches"}, {"cm", "Centimeters"}, {"mm", "Millimeters"}, {"pt", "Points"}, {"pc", "Picas"}, {"%", "Percent"}}) { Row q; q.label = n; q.ui = id; q.check = now == id ? "on" : ""; rows.push_back(q); }
            openMenu(rows, m.x, m.y, [this](const Row& q) { set("units.rulers", q.ui); });
        };
        k.drag = [this](const Mouse& m) { guideDrag(m); };
        k.up = [this](const Mouse& m) { guideUp(m); };
    }
}

void Editor::drawStart(const Rect& r) {
    const float w = std::min(460.0f, r.w - 48), x = std::round(r.x + (r.w - w) / 2);
    float y = std::round(r.y + std::max(40.0f, (r.h - 340) / 2));
    m_c->drawImageFile(m_paths.logo, {x, y, 52, 52});
    text("FotoDraft", {x + 68, y + 2, w - 68, 28}, 22, C::textStrong, 650);
    text("Open a picture, a .psd or a .ftd, or drop one here.", {x + 68, y + 30, w - 68, 20}, 13, C::textMuted);
    y += 80;
    button("start:new", "New\u2026", {x, y, 110, 34}, [this] { act("file.new"); }, true, "plus");
    button("start:open", "Open\u2026", {x + 122, y, 110, 34}, [this] { act("file.open"); }, false, "folder");
}

// ---------------------------------------------------------------- menus, messages, hints
void Editor::openMenu(std::vector<Row> rows, float x, float y, std::function<void(const Row&)> pick, int bar) {
    // Sliding along the bar, or typing in the search, one menu takes the place of another: that does not move.
    const bool taken = !m_popups.empty();
    m_popups.clear();
    if (rows.empty()) { redraw(); return; }
    // The open pictures take the place of the row that stands for them.
    if (const auto it = std::ranges::find(rows, "documents", &Row::dynamic); it != rows.end()) {
        std::vector<Row> open;
        for (std::size_t i = 0; i < m_docs.size(); ++i) { Row k; k.label = m_docs[i].name; k.ui = "view.document"; k.args = object({{"index", Json(static_cast<double>(i))}}); k.check = i == m_at ? "on" : ""; open.push_back(std::move(k)); }
        if (!open.empty()) { Row line; line.separator = true; open.insert(open.begin(), std::move(line)); }
        rows.insert(rows.erase(it), open.begin(), open.end());
    }
    // What the person took out of a menu; the last row brings it back until the menu closes.
    if (!pick && !m_allRows) {
        const auto thin = [](const auto& self, std::vector<Row>& in) -> bool {
            bool any = false;
            for (Row& k : in) any = self(self, k.items) || any;
            any = std::erase_if(in, [](const Row& k) { return k.hidden; }) > 0 || any;
            while (!in.empty() && in.front().separator) in.erase(in.begin());
            while (!in.empty() && in.back().separator) in.pop_back();
            in.erase(std::unique(in.begin(), in.end(), [](const Row& a, const Row& b) { return a.separator && b.separator; }), in.end());
            return any;
        };
        if (thin(thin, rows) && bar >= 0) { Row line, all; line.separator = true; all.label = "Show All Menu Items"; all.ui = "menu.all"; all.args = object({{"bar", Json(bar)}}); rows.push_back(line); rows.push_back(all); }
    }
    m_allRows = false;
    if (const auto it = std::ranges::find(rows, "workspace.reset", &Row::ui); it != rows.end()) {
        std::vector<Row> own;
        for (const Space& k : m_spaces) { Row q; q.label = k.name; q.ui = "workspace"; q.args = object({{"name", Json(k.name)}}); q.check = "space." + k.name; own.push_back(std::move(q)); }
        if (!own.empty()) { Row line; line.separator = true; own.insert(own.begin(), std::move(line)); }
        rows.insert(it - 1, own.begin(), own.end());  // before the line that is over Reset
    }
    Popup p;
    if (!taken) p.born = m_clock;
    p.rows = std::move(rows);
    p.x = x;
    p.y = y;
    p.bar = bar;
    p.pick = std::move(pick);
    m_popups.push_back(std::move(p));
    redraw();
}

void Editor::closeMenus() {
    if (!m_popups.empty() && m_motion) { m_leaving = std::move(m_popups); m_menusLeft = m_clock; }
    m_popups.clear();
    redraw();
}

void Editor::drawPopups() {
    if (!m_leaving.empty() && m_popups.empty()) {
        std::swap(m_popups, m_leaving);
        ghost(m_menusLeft, motion::closeMs, [this] { for (std::size_t at = 0; at < m_popups.size(); ++at) drawPopup(at); });
        std::swap(m_popups, m_leaving);
    }
    for (std::size_t at = 0; at < m_popups.size(); ++at) {
        const float in = since(m_popups[at].born, motion::overlayMs);
        m_painter.place(in, (in - 1) * motion::overlayRise);
        drawPopup(at);  // a row that opens another menu adds it at the end
        m_painter.place(1, 0);
    }
}

// What a menu holds is worked out here; how it looks and what it measures is DraftUI's (Menu.h).
void Editor::drawPopup(std::size_t at) {
    Popup& p = m_popups[at];
    if (!m_ghost) {  // one that is leaving goes as it was, whatever its last row changed
        p.items.clear();
        p.why.clear();
        // A long list (the fonts) shows what the window holds of it; the wheel moves it.
        if (const auto most = static_cast<std::size_t>(std::max(6.0f, (m_h - 40) / (MenuStyle::tightRow + 1))); p.all.empty() && p.rows.size() > most) p.all = p.rows;
        if (!p.all.empty()) {
            const auto most = std::min(p.all.size(), static_cast<std::size_t>(std::max(6.0f, std::min(m_h - 40, 560.0f) / (MenuStyle::tightRow + 1))));
            p.first = std::min(p.first, p.all.size() - most);
            p.rows.assign(p.all.begin() + static_cast<std::ptrdiff_t>(p.first), p.all.begin() + static_cast<std::ptrdiff_t>(p.first + most));
        }
        for (Row& k : p.rows) {
            if (k.dynamic == "recent" && k.items.empty())
                for (const Recent& f : m_recent) {
                    if (k.items.size() >= 20) break;
                    Row q; q.label = f.path.substr(f.path.find_last_of("/\\") + 1); q.ui = "file.recent"; q.args = object({{"path", Json(f.path)}});
                    k.items.push_back(q);
                }
            if (k.dynamic == "recent" && !k.items.empty() && k.items.back().ui != "recent.clear") { Row line, q; line.separator = true; q.label = "Clear This List"; q.ui = "recent.clear"; k.items.push_back(line); k.items.push_back(q); }
            p.why.push_back(k.separator || !k.items.empty() ? "" : k.dynamic == "recent" ? "Nothing was opened yet" : p.pick ? k.later : whyNot(k));
            MenuItem it;
            it.label = k.label;
            it.shortcut = k.key;
            it.separator = k.separator;
            it.enabled = p.why.back().empty();
            it.reason = p.why.back();
            it.submenu = !k.items.empty();
            it.checked = k.check == "on" || (k.check == "extras" && m_extras) || (k.check == "guides" && m_guidesOn) || (k.check == "compare" && m_compare) || (k.check.starts_with("set:") && turnedOn(k.check.substr(4))) || (k.check.starts_with("tiles:") && !m_tiling.empty() && k.check.substr(6) == m_tiling) || (k.check == "rulers" && m_rulers) || (k.check == "edges" && m_edges) || (k.check == "ants" && m_antsOn) || (k.check == "grid" && m_grid) || (k.check == "pixelGrid" && m_pixelGrid) ||
                         (k.check == "options" && m_optionsOn) || (k.check == "tools" && m_toolsOn) || (k.check == "taskbar" && m_barOn) || k.check == "screen." + std::to_string(m_screen) || k.check == "space." + m_workspace || (k.check == "lock" && turnedOn("workspace.lock")) || k.check == "theme." + m_theme || k.check == "accent." + m_accent ||
                         (k.check.rfind("panel.", 0) == 0 && shown(std::string_view(k.check).substr(6))) || (k.check == "type" && typeChecked(k));
            p.items.push_back(std::move(it));
        }
        p.layout = layoutMenu(m_painter.canvas(), p.items, MenuStyle::minWidth, m_h - 12);
        const float w = std::min(p.layout.width, m_w - 16), h = p.layout.height;
        float x = p.x, y = p.y;
        if (x + w > m_w - 6) x = at ? m_popups[at - 1].r.x - w + 4 : m_w - 6 - w;
        x = std::max(6.0f, x);
        if (y + h > m_h - 6) y = std::max(6.0f, m_h - 6 - h);
        p.r = {x, y, w, h};
    }
    hit(p.r, "menu");
    const auto row = [&p](std::size_t i) { return Rect{p.r.x + MenuStyle::inset, p.r.y + p.layout.rowTop[i], p.r.w - 2 * MenuStyle::inset, p.layout.row}; };
    if (!m_ghost)
        for (std::size_t i = 0; i < p.rows.size(); ++i) {
            const Row& k = p.rows[i];
            if (k.separator || p.hover == static_cast<int>(i) || !hot("menu:" + std::to_string(at) + ":" + std::to_string(i))) continue;
            p.hover = static_cast<int>(i);
            if (at + 1 < m_popups.size()) { m_popups.resize(at + 1); redraw(); }
            if (!k.items.empty()) {
                const Rect b = row(i);
                Popup sub;
                sub.rows = k.items;
                sub.x = b.right() + MenuStyle::inset;
                sub.y = b.y - MenuStyle::pad;
                sub.pick = p.pick;
                sub.born = m_clock;
                m_popups.push_back(std::move(sub));
                redraw();
                return drawPopup(at);
            }
        }
    m_c->fillRoundRect({p.r.x - 1, p.r.y - 1, p.r.w + 2, p.r.h + 4}, MenuStyle::radius + 1, rgba(0x00000070));
    drawMenu(m_painter.canvas(), p.r.x, p.r.y, p.items, p.layout, p.hover, [this](Color c) { return m_painter.tone(c); }, m_paths.icons);
    for (std::size_t i = 0; i < p.rows.size(); ++i) {
        const Row& k = p.rows[i];
        if (k.separator) continue;
        const Rect b = row(i);
        if (!k.tint.empty() && turnedOn("interface.menuColours")) if (const auto tint = tintOf(k.tint)) {
            const Painter::Plain plain(m_painter);
            m_c->fillRoundRect({b.x + 2, b.y + 1, b.w - 4, b.h - 2}, 4, Color{(tint->rgba & ~0xFFu) | 0x48u});
        }
        hit({b.x, b.y, b.w, b.h + p.layout.gap}, "menu:" + std::to_string(at) + ":" + std::to_string(i)).down = [this, k, pick = p.pick, reason = p.why[i], sub = !k.items.empty()](const Mouse&) {
            if (sub) return;
            if (!reason.empty()) { say(k.label + ": " + reason); return; }
            if (k.ui == "menu.all") {  // the same menu, with all there is in it
                const auto i = static_cast<std::size_t>(k.args.at("bar").asNumber());
                const float x = m_popups.front().x, y = m_popups.front().y;
                m_allRows = true;
                openMenu(m_spec.menus[i].items, x, y, {}, static_cast<int>(i));
                return;
            }
            closeMenus();
            pick ? pick(k) : choose(k);
        };
    }
}

void Editor::drawToast() {
    if (m_toast.empty()) {
        if (m_toastLeaving.empty()) return;
        std::swap(m_toast, m_toastLeaving);
        ghost(m_toastGone, motion::closeMs, [this] { drawToast(); });
        std::swap(m_toast, m_toastLeaving);
        return;
    }
    if (!m_ghost) { const float in = since(m_toastBorn, motion::overlayMs); m_painter.place(in, (in - 1) * motion::overlayRise); }
    const float w = std::min(measure(m_toast, kMedium.font, 500) + 32, m_w - 80), y = m_view.w > 0 ? m_view.y + 14 : 110, mid = m_view.w > 0 ? m_view.x + m_view.w / 2 : m_w / 2;
    const Rect r{std::round(mid - w / 2), y, w, kMedium.height};
    m_c->fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 3}, kMedium.radius + 1, rgba(0x00000066));
    m_c->fillRoundRect(r, kMedium.radius, ControlInk::popover);
    m_c->strokeRoundRect(r, kMedium.radius, 1, ControlInk::popoverBorder);
    text(m_toast, {r.x + 16, r.y, r.w - 30, r.h}, kMedium.font, C::textStrong, 500);
    hit(r, "toast").down = [this](const Mouse&) { m_toastLeft = 1; };
    if (!m_ghost) m_painter.place(1, 0);
}

void Editor::drawAbout() {
    if (!m_about) return;
    const float w = opening::Opening::kWidth, h = opening::Opening::kHeight, x = std::round((m_w - w) / 2), y = std::round((m_h - h) / 2);
    m_c->fillRect({0, 0, m_w, m_h}, rgba(0x000000A0));
    hit({0, 0, m_w, m_h}, "about.behind").down = [this](const Mouse&) { m_about.reset(); };
    m_about->paint(m_painter.canvas(), x, y, (m_clock - m_aboutBorn) / 1000, std::string("Draft Core ") + qd_version(), -1, !m_motion);
    hit({x, y, w, h}, "about");
    iconButton("about.close", "close", {x + w - 40, y + 12, 28, 28}, "Close  (Esc)", [this] { m_about.reset(); }, false, {}, 12);
}

void Editor::drawTip() {
    if (m_tipFor.empty() || !m_popups.empty() || m_about) return;
    const auto it = std::ranges::find(m_nextHits, m_tipFor, &Hit::id);
    if (it == m_nextHits.end() || it->tip.empty()) return;
    // "Swap the colours  (X)": the key stands on a chip of its own.
    std::string what = it->tip, keys;
    if (const std::size_t open = what.rfind("  ("); open != std::string::npos && what.back() == ')') {
        keys = what.substr(open + 3, what.size() - open - 4);
        what.resize(open);
    }
    const float pad = kSmall.edge, chip = keys.empty() ? 0 : measure(keys, design::fontSize50, 500) + 10, h = kSmall.height;
    const float w = std::min(measure(what, design::fontSize75) + 2 * pad + (chip > 0 ? chip + 8 : 0), 420.0f);
    const bool side = it->r.x < 60 || it->r.x > m_w - 60, left = it->r.x < 60;
    float x = side ? (left ? it->r.right() + 8 : it->r.x - w - 8) : it->r.x + (it->r.w - w) / 2;
    float y = side ? it->r.y + (it->r.h - h) / 2 : it->r.bottom() + design::spacing75;
    const bool above = !side && y + h > m_h - 6;
    if (above) y = it->r.y - h - design::spacing75;
    x = std::clamp(x, 6.0f, std::max(6.0f, m_w - w - 6));
    const float in = since(m_tipBorn, motion::overlayMs);
    m_painter.place(in, side ? 0 : (1 - in) * (above ? motion::overlayRise : -motion::overlayRise));
    m_c->fillRoundRect({x, y, w, h}, design::cornerRadiusMediumDefault, ControlInk::ink);  // light on a dark screen, and the other way round
    text(what, {x + pad, y, w - 2 * pad - (chip > 0 ? chip + 8 : 0) + 2, h}, design::fontSize75, ControlInk::field);
    if (chip > 0) {
        const Rect c{x + w - pad - chip + 4, y + 4, chip, h - 8};
        m_c->fillRoundRect(c, 3, C::textMuted);
        text(keys, c, design::fontSize50, ControlInk::field, 500, 1);
    }
    m_painter.place(1, 0);
    m_tipSeen = m_clock;
}

}  // namespace foto

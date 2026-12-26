// FotoDraft 2027 - the dock: groups of panels one over another, their sizes, tabs that move between them, and the file
// that brings the arrangement and the recent pictures back the next time.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kNarrow = 268, kWide = 480;
struct Known { const char *id, *name, *later, *icon; };
// The last ten are closed until they are asked for; the others always have their place.
constexpr std::size_t kAlways = 9;
constexpr std::array<Known, 19> kPanels{{{"color", "Color", "", "palette"}, {"swatches", "Swatches", "", "swatches"}, {"gradients", "Gradients", "Not in this version yet", "gradient"},
                                        {"properties", "Properties", "", "properties"}, {"adjustments", "Adjustments", "", "adjust"}, {"history", "History", "", "history"},
                                        {"layers", "Layers", "", "layers"}, {"channels", "Channels", "Not in this version yet", "channels"}, {"paths", "Paths", "Not in this version yet", "pen"},
                                        {"navigator", "Navigator", "", "fit"}, {"histogram", "Histogram", "", "levels"}, {"info", "Info", "", "info"},
                                        {"brushSettings", "Brush Settings", "", "brush-settings"}, {"brushes", "Brushes", "", "brush"},
                                        {"character", "Character", "", "type"}, {"paragraph", "Paragraph", "", "align-l"}, {"glyphs", "Glyphs", "", "glyphs"},
                                        {"characterStyles", "Character Styles", "", "caps-small"}, {"paragraphStyles", "Paragraph Styles", "", "fill-start"}}};
const Known* known(std::string_view id) {
    const auto i = std::ranges::find_if(kPanels, [&](const Known& k) { return id == k.id; });
    return i == kPanels.end() ? nullptr : &*i;
}
// The tab a group comes to when its front one leaves: the first that works.
std::string firstOf(const std::vector<std::string>& tabs) {
    for (const std::string& t : tabs)
        if (!*known(t)->later) return t;
    return tabs.empty() ? std::string() : tabs.front();
}
// The layers' own controls take 140 of it, and a list of one row is not a list.
float leastOf(const std::vector<std::string>& tabs) {
    const auto has = [&](const char* p) { return std::ranges::find(tabs, p) != tabs.end(); };
    return has("layers") ? 220.0f : has("brushes") || has("glyphs") || has("character") ? 240.0f : has("navigator") || has("histogram") || has("info") ? 170.0f : has("color") ? 130.0f : 96.0f;
}
std::filesystem::path fileAt(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }
}  // namespace

// ---------------------------------------------------------------- which panels are open
void Editor::workspace(const std::string& name) {
    if (const auto it = std::ranges::find(m_spaces, name, &Space::name); it != m_spaces.end()) {
        m_workspace = name;
        m_groups = it->groups;
        m_dockW = it->dock;
        m_panels = m_dockOn = true;
        if (it->keys) m_keys = *it->keys;
        if (it->bar) m_bar = *it->bar;
        if (it->keys || it->bar) customise();
        remind();
        return;
    }
    m_workspace = name;
    m_dockOn = true;
    m_groups = {{{"color", "swatches", "gradients"}, name == "Painting" ? "swatches" : "color", name != "Photography", 0},
                {{"properties", "adjustments"}, name == "Photography" ? "adjustments" : "properties", true, 0},
                {{"layers", "channels", "paths"}, "layers", true, 0},
                {{"history"}, "history", true, 0, true}};
    m_flyout.clear();
    m_dockW = S::dock;
    m_panels = true;
    remind();
}
Editor::Group* Editor::groupOf(std::string_view panel) {
    for (Group& g : m_groups)
        if (std::ranges::find(g.tabs, panel) != g.tabs.end()) return &g;
    return nullptr;
}
bool Editor::shown(std::string_view panel) const {
    return std::ranges::any_of(m_groups, [&](const Group& g) { return g.open && (g.icons ? m_flyout == panel : g.front == panel); });
}
std::string Editor::arrangement() const {
    std::string s;
    for (const Group& g : m_groups) {
        if (!s.empty()) s += "|";
        s += !g.open ? "(" : g.icons ? "[" : "";
        for (std::size_t i = 0; i < g.tabs.size(); ++i) s += (i ? "," : "") + g.tabs[i] + (g.tabs[i] == g.front ? "*" : "");
        s += !g.open ? ")" : g.icons ? "]" : "";
    }
    return s;
}
void Editor::show(const std::string& panel, bool orHide) {
    Group* g = groupOf(panel);
    if (!g) {  // asked for the first time: over the others, with the two that go with it
        if (std::ranges::none_of(kPanels, [&](const Known& k) { return panel == k.id; })) return;
        const std::array<std::vector<std::string>, 5> together{{{"brushSettings", "brushes"}, {"character", "paragraph"}, {"characterStyles", "paragraphStyles"}, {"glyphs"}, {"navigator", "histogram", "info"}}};
        const auto with = std::ranges::find_if(together, [&](const auto& t) { return std::ranges::find(t, panel) != t.end(); });
        if (with == together.end()) return;
        m_groups.insert(m_groups.begin(), Group{*with, panel, false, 0, true});
        for (Group& k : m_groups) k.share = 0;
        g = &m_groups.front();
    }
    if (!m_dockOn) { m_dockOn = true; orHide = false; }
    if (g->icons) {  // it comes out beside the strip, and goes back in the same way
        const bool out = g->open && m_panels && m_flyout == panel;
        g->open = m_panels = true;
        g->front = panel;
        m_flyout = out && orHide ? std::string() : panel;
    } else if (orHide && m_panels && g->open && g->front == panel) g->open = false;
    else {
        g->open = true;
        g->front = panel;
        m_panels = true;
        if (panel == "properties") m_propScroll = 0;
    }
    remind();
    redraw();
}

// ---------------------------------------------------------------- sizes
std::vector<float> Editor::groupHeights(float room) const {
    std::vector<float> h(m_groups.size(), 0);
    float sum = 0, least = 0;
    int open = 0;
    for (const Group& g : m_groups) open += g.open && !g.icons;
    if (!open) return h;
    room -= static_cast<float>(open - 1) * S::panelGutter;
    const bool dragged = std::ranges::any_of(m_groups, [](const Group& g) { return g.open && !g.icons && g.share > 0; });
    const auto has = [](const Group& g, std::string_view p) { return std::ranges::find(g.tabs, p) != g.tabs.end(); };
    // As it comes: three groups share the height evenly, and the colour needs no more than its square does.
    const float colour = std::min(290.0f, room / 3), watch = std::min(210.0f, room * 0.28f);
    float left = room, parts = 0;
    if (!dragged)
        for (const Group& g : m_groups)
            if (g.open && !g.icons) { if (has(g, "color") && open > 1) left -= colour; else if (has(g, "navigator") && open > 1) left -= watch; else parts += 1; }
    for (std::size_t i = 0; i < h.size(); ++i) {
        const Group& g = m_groups[i];
        if (!g.open || g.icons) continue;
        h[i] = dragged ? (g.share > 0 ? g.share : 160) : has(g, "color") && open > 1 ? colour : has(g, "navigator") && open > 1 ? watch : left / parts;
        sum += h[i];
    }
    if (dragged) {
        // Sizes set by hand keep their proportions in a window of another height, and nobody goes under the least.
        float need = 0;
        for (const Group& g : m_groups) if (g.open && !g.icons) need += leastOf(g.tabs);
        const float k = room / sum, tight = std::min(1.0f, room / need);
        std::vector<float> each(h.size(), 0);
        sum = 0;
        for (std::size_t i = 0; i < h.size(); ++i)
            if (h[i] > 0) { each[i] = leastOf(m_groups[i].tabs) * tight; h[i] = std::max(each[i], h[i] * k); sum += h[i]; least += h[i] - each[i]; }
        if (const float over = sum - room; over > 0.5f && least > 0)
            for (std::size_t i = 0; i < h.size(); ++i) if (h[i] > 0) h[i] -= (h[i] - each[i]) * over / least;
    }
    float y = 0, whole = 0;  // on whole pixels, the last to the very end
    for (float& v : h) if (v > 0) { y += v; const float to = std::round(y); v = to - whole; whole = to; }
    return h;
}
void Editor::keepHeights() {
    for (std::size_t i = 0; i < m_groups.size() && i < m_groupH.size(); ++i)
        if (m_groups[i].open && !m_groups[i].icons) m_groups[i].share = m_groupH[i];
}

// ---------------------------------------------------------------- drawing
Rect Editor::tabHeader(const Rect& r, std::size_t at) {
    Group& g = m_groups[at];
    panel(r);
    m_c->fillRoundRect({r.x, r.y, r.w, S::tabRow}, S::panelRadius, C::bar);
    std::vector<float> w;
    float all = 0;
    for (const std::string& id : g.tabs) { w.push_back(measure(known(id)->name, 12, 600) + S::tabGap); all += w.back(); }
    const float room = r.w - S::tabX - 34.0f, squeeze = std::min(1.0f, room / all);  // many tabs in one group get shorter names
    float x = r.x + S::tabX;
    for (std::size_t i = 0; i < g.tabs.size(); ++i) {
        const std::string id = g.tabs[i], key = "tab." + id;
        const Known& k = *known(id);
        const bool on = g.front == id, off = *k.later != 0;
        const float tw = w[i] * squeeze;
        const Rect b{x - S::tabGap / 2, r.y, tw, S::tabRow};
        const float words = tw - S::tabGap * squeeze;
        if (on) {  // the ground goes from the tab that was to the tab that is, and its line with it
            const Rect at = flow("tabline:" + g.tabs.front(), Rect{b.x - r.x + 4, 0, tw - 8, S::tabRow});
            m_c->fillRoundRect({r.x + at.x, r.y + 2, at.w, at.h - 2}, S::panelRadius, C::panel);
            m_c->fillRect({r.x + at.x, r.y + 8, at.w, at.h - 8}, C::panel);
            m_c->fillRoundRect({r.x + at.x + 6, r.y + S::tabUnderlineY + 2, at.w - 12, 2}, 1, C::accent);
        }
        {
            const Color c = off ? m_painter.tone(C::textOff) : on ? m_painter.tone(C::textStrong) : ink(key, C::textStrong, C::textMuted);
            const Painter::Plain plain(m_painter);
            text(k.name, {x, r.y + 2, words + 1, S::tabRow - 4}, 12, c, on ? 600 : 400);
        }
        if (m_tabDrag && m_tabDrag->y >= r.y && m_tabDrag->y < r.y + S::tabRow && m_tabDrag->x >= r.x && m_tabDrag->x < r.right()) {
            if (m_tabDrag->x < x + tw / 2 && m_drop.group != static_cast<int>(at)) { m_drop = {static_cast<int>(at), static_cast<int>(i), false}; m_dropMark = {x - 2, r.y + 5, 3, S::tabRow - 10}; }
            else if (i + 1 == g.tabs.size() && m_drop.group != static_cast<int>(at)) { m_drop = {static_cast<int>(at), static_cast<int>(i) + 1, false}; m_dropMark = {x + tw, r.y + 5, 3, S::tabRow - 10}; }
        }
        Hit& h = hit(b, key);
        h.tip = off ? std::string(k.name) + ": " + k.later : squeeze < 0.8f ? std::string(k.name) : std::string();
        h.down = [this, id, off, k](const Mouse& m) {
            m_drag.sx = m.x;
            m_drag.sy = m.y;
            if (off) say(std::string(k.name) + ": " + k.later); else show(id, false);
        };
        if (!turnedOn("workspace.lock")) h.drag = [this, id](const Mouse& m) { if (m_tabDrag || std::hypot(m.x - m_drag.sx, m.y - m_drag.sy) > 6) m_tabDrag = TabDrag{id, m.x, m.y}; };
        h.up = [this](const Mouse&) { if (m_tabDrag) dropTab(); };
        x += tw;
    }
    iconButton("panel.menu:" + g.front, "menu", {r.right() - 28, r.y + 4, 22, 22}, "Panel menu", [this, front = g.front, x = r.right() - 28, y = r.y + 28] { panelMenu(front, x, y); }, false, {}, 13);
    return {r.x, r.y + S::tabRow, r.w, r.h - S::tabRow};
}

void Editor::drawPanel(const std::string& id, const Rect& r) {
    if (*known(id)->later) text(known(id)->later, {r.x + 12, r.y + 10, r.w - 24, 20}, 12, C::textFaint);
    else if (id == "color") drawColour(r);
    else if (id == "swatches") drawSwatches(r);
    else if (id == "adjustments") drawAdjustments(r);
    else if (id == "history") drawHistory(r);
    else if (id == "layers") drawLayers(r);
    else if (id == "navigator") drawNavigator(r);
    else if (id == "histogram") drawHistogram(r);
    else if (id == "info") drawInfo(r);
    else if (id == "brushes") drawBrushes(r);
    else if (id == "brushSettings") drawBrushSettings(r);
    else if (id == "character") drawCharacter(r);
    else if (id == "paragraph") drawParagraph(r);
    else if (id == "glyphs") drawGlyphs(r);
    else if (id == "characterStyles" || id == "paragraphStyles") drawTypeStyles(r, id == "paragraphStyles");
    else drawProperties(r);
}

// The signs of the panels that are folded away, a rule between two groups; one press and the panel is out beside them.
void Editor::drawStrip(const Rect& r) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    columns({r.x, r.y, r.w, S::head}, false, "strip:expand", "Put the panels in the dock", [this] {
        for (Group& g : m_groups) if (g.open) g.icons = false;
        for (Group& g : m_groups) g.share = 0;
        m_flyout.clear();
        remind();
    });
    float y = r.y + S::head + 4;
    bool first = true;
    for (const Group& g : m_groups) {
        if (!g.open || !g.icons) continue;
        if (!std::exchange(first, false)) { m_c->fillRect({r.x + 9, y, r.w - 18, 1}, C::divider); y += 8; }
        for (const std::string& t : g.tabs) {
            const Known& k = *known(t);
            iconButton("strip:" + t, k.icon, {std::round(r.x + (r.w - 28) / 2), y, 28, 28}, k.name, [this, t] { show(t, true); }, m_flyout == t, k.later, 17);
            y += 32;
        }
    }
}

void Editor::drawFlyout() {
    if (m_flyout.empty()) return;
    const Group* g = groupOf(m_flyout);
    if (!g || !g->open || !g->icons) { m_flyout.clear(); return; }
    const float in = fresh("flyout", m_flyout, motion::overlayMs);
    m_painter.place(in, 0);
    const Rect r = m_flyRect;
    m_c->fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 4}, S::panelRadius + 1, rgba(0x00000080));
    hit(r, "flyout").wheel = [](float) {};
    const Rect q = tabHeader(r, static_cast<std::size_t>(g - m_groups.data()));
    m_c->pushClip(q);
    drawPanel(m_flyout, q);
    m_c->popClip();
    m_painter.place(1, 0);
}

void Editor::drawDock(const Rect& whole) {
    m_c->fillRoundRect({whole.x, whole.y, whole.w, S::head}, S::panelRadius, C::bar);
    columns({whole.x, whole.y, whole.w, S::head}, true, "dock:collapse", "Fold the panels into their signs", [this] {
        for (Group& g : m_groups) if (g.open) g.icons = true;
        m_flyout.clear();
        remind();
    });
    const Rect r{whole.x, whole.y + S::head + S::panelGutter, whole.w, whole.h - S::head - S::panelGutter};
    m_drop = {};
    m_dropMark = {};
    m_groupH = groupHeights(r.h);
    // Opened, closed or put elsewhere, the groups slide to their new places; with the window or a hand they go at once.
    const bool slides = m_motion && m_dockTall == r.h && m_dockWide == r.w && !(m_held && (m_held->id.starts_with("seam:") || m_held->id == "dock.edge"));
    m_dockTall = r.h;
    m_dockWide = r.w;
    float y = r.y;
    int before = -1;
    for (std::size_t i = 0; i < m_groups.size(); ++i) {
        if (!m_groups[i].open || m_groups[i].icons) continue;
        const Rect to{0, y - r.y, 0, m_groupH[i]}, now = m_motion ? m_flow.to("dock:" + m_groups[i].tabs.front(), to, slides ? motion::slideMs : 0.0f) : to;
        const Rect b{r.x, r.y + now.y, r.w, now.h};
        const Rect q = tabHeader(b, i);
        const std::string front = m_groups[i].front;
        const float in = fresh("dock:" + m_groups[i].tabs.front(), front);
        m_painter.place(in, 0);
        m_c->pushClip(q);
        drawPanel(front, q);
        m_c->popClip();
        m_painter.place(1, 0);
        if (m_tabDrag && m_drop.group < 0 && inside(q, m_tabDrag->x, m_tabDrag->y)) {  // over a panel: a group of its own, above or under
            const bool above = m_tabDrag->y < q.y + q.h / 2;
            m_drop = {static_cast<int>(i), -1, above};
            m_dropMark = {b.x, above ? b.y : b.y + b.h / 2, b.w, b.h / 2};
        }
        if (before >= 0) {  // the seam between this group and the one over it
            Hit& s = hit({r.x, b.y - 6, r.w, 8}, "seam:" + std::to_string(before), Cursor::SizeNS);
            const auto a = static_cast<std::size_t>(before);
            s.down = [this, a, i](const Mouse& m) { keepHeights(); m_drag.sy = m.y; m_drag.viewX = m_groups[a].share; m_drag.viewY = m_groups[i].share; };
            s.drag = [this, a, i](const Mouse& m) {
                const double one = m_drag.viewX, two = m_drag.viewY, by = std::clamp(static_cast<double>(m.y - m_drag.sy), std::min(0.0, leastOf(m_groups[a].tabs) - one), std::max(0.0, two - leastOf(m_groups[i].tabs)));
                m_groups[a].share = static_cast<float>(one + by);
                m_groups[i].share = static_cast<float>(two - by);
            };
            s.up = [this](const Mouse& m) { if (m.twice) for (Group& g : m_groups) g.share = 0; remind(); };
            if (hot(s.id) || (m_held && m_held->id == s.id)) m_c->fillRoundRect({r.x + 8, b.y - 3, r.w - 16, 2}, 1, C::accent);
        }
        before = static_cast<int>(i);
        y += to.h + S::panelGutter;
    }
    // The dock's edge: drag it for width, twice for the width it came with.
    Hit& e = hit({r.x - S::panelGutter - 1, r.y, 7, r.h}, "dock.edge", Cursor::SizeWE);
    e.down = [this](const Mouse& m) { m_drag.sx = m.x; m_drag.viewX = m_dockW; };
    e.drag = [this](const Mouse& m) { m_dockW = std::clamp(static_cast<float>(m_drag.viewX) - (m.x - m_drag.sx), kNarrow, kWide); };
    e.up = [this](const Mouse& m) { if (m.twice) m_dockW = S::dock; remind(); };
    if (hot("dock.edge") || (m_held && m_held->id == "dock.edge")) m_c->fillRoundRect({r.x - 3, r.y + 8, 2, r.h - 16}, 1, C::accent);
    if (!m_tabDrag) return;
    if (m_drop.group >= 0) {
        if (m_drop.index < 0) { m_c->fillRoundRect(m_dropMark, S::panelRadius, C::dropFill); m_c->strokeRoundRect(m_dropMark, S::panelRadius, 1, C::accent); }
        else m_c->fillRoundRect(m_dropMark, 1.5f, C::accent);
    }
}

void Editor::drawTabDrag() {  // the tab in the hand, over everything
    if (!m_tabDrag) return;
    const char* name = known(m_tabDrag->id)->name;
    const float w = measure(name, 12.5f, 600) + 24;
    const Rect b{m_tabDrag->x + 10, m_tabDrag->y + 8, w, 28};
    m_c->fillRoundRect({b.x - 1, b.y - 1, b.w + 2, b.h + 4}, kSmall.radius + 1, rgba(0x00000070));
    m_c->fillRoundRect(b, kSmall.radius, ControlInk::popover);
    m_c->strokeRoundRect(b, kSmall.radius, 1, C::accent);
    text(name, b, 12.5f, C::textStrong, 600, 1);
}

void Editor::dropTab() {
    const std::string id = std::exchange(m_tabDrag, std::nullopt)->id;
    const Drop to = m_drop;
    m_drop = {};
    Group* from = groupOf(id);
    if (to.group < 0 || !from) return;
    const auto source = from - m_groups.data();
    auto target = static_cast<std::ptrdiff_t>(to.group);
    if (to.index < 0 && source == target && from->tabs.size() == 1) return;  // it is a group of its own already
    keepHeights();
    const auto was = std::ranges::find(from->tabs, id) - from->tabs.begin();
    from->tabs.erase(from->tabs.begin() + was);
    if (from->front == id) from->front = firstOf(from->tabs);
    if (to.index >= 0) {
        Group& g = m_groups[static_cast<std::size_t>(target)];
        const auto n = static_cast<std::ptrdiff_t>(to.index) - (source == target && was < to.index ? 1 : 0);
        g.tabs.insert(g.tabs.begin() + std::clamp<std::ptrdiff_t>(n, 0, static_cast<std::ptrdiff_t>(g.tabs.size())), id);
        if (!*known(id)->later) g.front = id;
    } else {
        Group& g = m_groups[static_cast<std::size_t>(target)];
        g.share /= 2;
        const float half = g.share;
        const bool icons = g.icons;
        m_groups.insert(m_groups.begin() + target + (to.before ? 0 : 1), Group{{id}, id, true, half, icons});
    }
    std::erase_if(m_groups, [](const Group& g) { return g.tabs.empty(); });
    if (const Group* now = groupOf(m_flyout); !now || !now->icons) m_flyout.clear();
    remind();
    redraw();
}

// ---------------------------------------------------------------- what is kept between two runs
void Editor::remind() { m_keepIn = 45; }

// The groups of panels as they were written; none when they cannot be read.
std::vector<Editor::Group> Editor::groupsFrom(const Json& d) {
    if (!d.isObject() || !d.contains("groups") || !d.at("groups").isArray()) return {};
    std::vector<Group> groups;
    std::vector<std::string> seen;
    for (const Json& g : d.at("groups").asArray()) {
        Group k;
        if (!g.isObject() || !g.at("tabs").isArray()) continue;
        for (const Json& t : g.at("tabs").asArray())
            if (t.isString() && known(t.asString()) && std::ranges::find(seen, t.asString()) == seen.end()) { k.tabs.push_back(t.asString()); seen.push_back(t.asString()); }
        if (k.tabs.empty()) continue;
        k.front = g.at("front").asString();
        if (std::ranges::find(k.tabs, k.front) == k.tabs.end() || *known(k.front)->later) k.front = firstOf(k.tabs);
        k.open = g.at("open").asBool();
        k.icons = g.at("icons").asBool();
        const double share = g.at("share").asNumber();
        k.share = share > 0 && share < 10000 ? static_cast<float>(share) : 0.0f;
        groups.push_back(std::move(k));
    }
    if (groups.empty()) return {};
    for (const Known& k : std::span(kPanels).first(kAlways))  // a panel that is new since the file was written
        if (std::ranges::find(seen, k.id) == seen.end()) groups.back().tabs.emplace_back(k.id);
    return groups;
}

void Editor::recall() {
    if (m_paths.settings.empty()) return;
    std::ifstream in(fileAt(m_paths.settings), std::ios::binary);
    if (!in) return;
    auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    if (!j || !j->isObject()) return;  // a damaged file is a first run, never a program that does not start
    if (j->contains("recent") && j->at("recent").isArray())
        for (const Json& p : j->at("recent").asArray()) {
            Recent k;
            if (p.isString()) k.path = p.asString();  // how they were written at first
            else if (p.isObject()) k = {p.at("path").asString(), p.at("picture").asString(), static_cast<std::int64_t>(p.at("when").asNumber()), static_cast<int>(p.at("width").asNumber()), static_cast<int>(p.at("height").asNumber())};
            if (!k.path.empty() && m_recent.size() < 100) m_recent.push_back(std::move(k));
        }
    const auto objects = [&](const Json& from, const char* key, auto&& each) { if (from.contains(key) && from.at(key).isArray()) for (const Json& k : from.at(key).asArray()) if (k.isObject()) each(k); };
    const auto words = [](const Json& o) { std::map<std::string, std::string> m; if (o.isObject()) for (const auto& [k, v] : o.asObject()) if (v.isString()) m[k] = v.asString(); return m; };
    const auto strip = [](const Json& a) { std::vector<std::vector<std::string>> out; if (a.isArray()) for (const Json& g : a.asArray()) { if (!g.isArray()) continue; std::vector<std::string> ids; for (const Json& t : g.asArray()) if (t.isString()) ids.push_back(t.asString()); if (!ids.empty()) out.push_back(std::move(ids)); } return out; };
    if (j->contains("settings")) for (const auto& [k, v] : words(j->at("settings"))) set(k, v);
    if (j->contains("keys")) m_keys = words(j->at("keys"));
    if (j->contains("toolbar")) m_bar = strip(j->at("toolbar"));
    if (j->contains("menus")) m_menus = words(j->at("menus"));
    const auto sizes = [&](const char* key, std::vector<Preset>& into) { objects(*j, key, [&](const Json& p) { if (p.at("width").asNumber() > 0 && p.at("height").asNumber() > 0 && into.size() < 200) into.push_back({p.at("name").asString(), p.at("width").asNumber(), p.at("height").asNumber(), p.at("unit").asString(), std::clamp(p.at("ppi").asNumber(72), 1.0, 2400.0)}); }); };
    sizes("sizes", m_presets);
    sizes("lastSizes", m_lastSizes);
    if (j->contains("home") && j->at("home").isObject()) {
        const Json& h = j->at("home");
        m_homeList = h.at("list").asBool();
        m_homeTips = h.at("tips").asBool(true);
        m_homeTurned = h.at("turned").asBool();
        for (const char* k : {"last", "name", "size", "kind"}) if (h.at("sort").asString() == k) m_homeSort = k;
    }
    objects(*j, "workspaces", [&](const Json& p) {
        Space k;
        k.name = p.at("name").asString();
        k.groups = groupsFrom(p.at("dock"));
        k.dock = static_cast<float>(std::clamp(p.at("dock").at("width").asNumber(S::dock), double(kNarrow), double(kWide)));
        if (p.contains("keys")) k.keys = words(p.at("keys"));
        if (p.contains("toolbar")) k.bar = strip(p.at("toolbar"));
        if (!k.name.empty() && !k.groups.empty()) m_spaces.push_back(std::move(k));
    });
    for (const char* k : {"theme", "accent"}) if (j->contains(k)) set(std::string("interface.") + k, j->at(k).asString());
    if (j->contains("rulers")) m_rulers = j->at("rulers").asBool();
    if (j->contains("workspace")) { const std::string w = j->at("workspace").asString(); if (w == "Painting" || w == "Photography" || std::ranges::any_of(m_spaces, [&](const Space& k) { return k.name == w; })) m_workspace = w; }
    if (!j->contains("dock") || !j->at("dock").isObject()) return;
    const Json& d = j->at("dock");
    m_dockW = std::clamp(static_cast<float>(d.at("width").asNumber(S::dock)), kNarrow, kWide);
    if (auto groups = groupsFrom(d); !groups.empty()) m_groups = std::move(groups);
}

Json Editor::groupsJson(const std::vector<Group>& list, float width) {
    Json groups = Json::array();
    for (const Group& g : list) {
        Json tabs = Json::array();
        for (const std::string& t : g.tabs) tabs.push(Json(t));
        groups.push(object({{"tabs", tabs}, {"front", Json(g.front)}, {"open", Json(g.open)}, {"share", Json(static_cast<double>(g.share))}, {"icons", Json(g.icons)}}));
    }
    return object({{"width", Json(static_cast<double>(width))}, {"groups", groups}});
}

void Editor::keep() {
    m_keepIn = 0;
    if (m_paths.settings.empty()) return;
    const auto words = [](const std::map<std::string, std::string>& m) { Json o = Json::object(); for (const auto& [k, v] : m) o[k] = Json(v); return o; };
    const auto strip = [](const std::vector<std::vector<std::string>>& b) { Json a = Json::array(); for (const auto& g : b) { Json ids = Json::array(); for (const std::string& t : g) ids.push(Json(t)); a.push(std::move(ids)); } return a; };
    const auto sizes = [](const std::vector<Preset>& l) { Json a = Json::array(); for (const Preset& p : l) a.push(object({{"name", Json(p.name)}, {"width", Json(p.width)}, {"height", Json(p.height)}, {"unit", Json(p.unit)}, {"ppi", Json(p.ppi)}})); return a; };
    Json recent = Json::array(), spaces = Json::array();
    for (const Recent& p : m_recent) recent.push(object({{"path", Json(p.path)}, {"picture", Json(p.picture)}, {"when", Json(static_cast<double>(p.when))}, {"width", Json(p.width)}, {"height", Json(p.height)}}));
    for (const Space& k : m_spaces) {
        Json o = object({{"name", Json(k.name)}, {"dock", groupsJson(k.groups, k.dock)}});
        if (k.keys) o["keys"] = words(*k.keys);
        if (k.bar) o["toolbar"] = strip(*k.bar);
        spaces.push(std::move(o));
    }
    const Json all = object({{"version", Json(2)}, {"recent", recent}, {"rulers", Json(m_rulers)}, {"workspace", Json(m_workspace)}, {"dock", groupsJson(m_groups, m_dockW)}, {"settings", words(m_settings)}, {"keys", words(m_keys)}, {"menus", words(m_menus)}, {"toolbar", strip(m_bar)},
                             {"workspaces", spaces}, {"sizes", sizes(m_presets)}, {"lastSizes", sizes(m_lastSizes)}, {"home", object({{"list", Json(m_homeList)}, {"tips", Json(m_homeTips)}, {"sort", Json(m_homeSort)}, {"turned", Json(m_homeTurned)}})}});
    const std::filesystem::path to = fileAt(m_paths.settings);
    std::filesystem::path half = to;
    half += ".new";
    std::error_code e;
    std::filesystem::create_directories(to.parent_path(), e);
    {
        std::ofstream out(half, std::ios::binary | std::ios::trunc);
        out << all.dump(1);
        if (!out.flush()) return;  // the old file stays
    }
    std::filesystem::rename(half, to, e);
    if (e) std::filesystem::remove(half, e);
}

}  // namespace foto

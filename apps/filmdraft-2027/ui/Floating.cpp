// FilmDraft Pro 2027 - panels in windows of their own (Undock Panel). A floating panel is out of the workspace's layout and
// is drawn into its own window by the host; it goes back when its window is closed, by its menu, by a double-click on its
// tab, or when a layout that holds it is opened. Each window is a surface: it has its own controls, size and pointer, and
// the program works on one of them at a time.
#include <algorithm>
#include <utility>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kNowhere = -1e5f;  // where the pointer is for a window it is not over
}

void Editor::useSurface(const std::string& surface) {
    if (surface == m_surface) return;
    const auto trade = [this](Surface& s) {
        m_hits.swap(s.hits);
        std::swap(m_w, s.w);
        std::swap(m_h, s.h);
        std::swap(m_mouse, s.mouse);
    };
    trade(m_surfaces[m_surface]);
    m_surface = surface;
    trade(m_surfaces[m_surface]);
}

void Editor::pointerOn(const std::string& surface) {
    if (surface == m_surface) return;
    m_mouse = {kNowhere, kNowhere, 0};
    useSurface(surface.empty() || floats(surface) ? surface : std::string());
}

Editor::Floating* Editor::floats(const std::string& panel) {
    const auto at = std::ranges::find(m_floating, panel, &Floating::panel);
    return at == m_floating.end() ? nullptr : &*at;
}
const Editor::Floating* Editor::floats(const std::string& panel) const { return const_cast<Editor*>(this)->floats(panel); }

bool Editor::here(const std::string& panel) const { return m_surface == (floats(panel) ? panel : std::string()); }

std::vector<Editor::Floating> Editor::floating() const {
    if (m_home || m_firstRun || m_fullScreen || m_mode == "import" || m_mode == "export" || signInShown()) return {};  // no workspace, no panels
    std::vector<Floating> out = m_floating;
    for (Floating& f : out) f.title = isSoundWindow(f.panel) ? soundWindowTitle(f.panel) : shownText(panelTitle(f.panel));
    // The picture alone on the monitors that were chosen for it (Preferences > Playback).
    for (const Host::Screen& s : outputs()) {
        Floating f;
        f.panel = std::string(kOutput) + s.id;
        f.title = "FilmDraft Pro";
        out.push_back(f);
    }
    return out;
}

std::vector<Host::Screen> Editor::outputs() const {
    if (!m_seq || !prefBool("Playback", kTransmit, true) || (!m_front && prefBool("Playback", "Disable video output when in background", true))) return {};
    // Asked at every tick of the clock: the monitors themselves are looked up only when one was ever chosen.
    constexpr std::string_view kKey = "Playback/Video stream ";
    if (!m_prefs.isObject() || std::ranges::none_of(m_prefs.asObject(), [&](const auto& p) { return p.first.starts_with(kKey) && p.second.isBool() && p.second.asBool(); })) return {};
    auto all = m_host.screens();
    std::erase_if(all, [this](const Host::Screen& s) { return s.ours || !sendsTo(s.id); });
    return all;
}

bool Editor::sendsTo(const std::string& screen) const { return prefBool("Playback", "Video stream " + screen, false); }

void Editor::setForeground(bool on) {
    if (std::exchange(m_front, on) != on) m_host.invalidate();
}

bool Editor::undock(const std::string& panel, std::optional<Mouse> at) {
    if (m_groups.empty() && !m_workspace.isNull()) {
        if (m_area.w <= 0 || m_area.h <= 0) {
            const float w = m_w > 0 ? m_w : 1440.f, h = m_h > 0 ? m_h : 900.f;
            m_area = {S::frameMargin, S::menuBar + S::header + S::frameMargin, w - 2 * S::frameMargin,
                      h - S::menuBar - S::header - 2 * S::frameMargin - S::hintStrip};
        }
        relayout();
    }
    const Group* g = groupOf(panel);
    std::size_t open = 0;
    for (const auto& x : m_groups) open += x.panels.size();
    if (!g || floats(panel) || open < 2) return false;
    Floating f;
    f.panel = panel;
    f.title = g->titles[std::size_t(std::ranges::find(g->panels, panel) - g->panels.begin())];
    for (const auto& p : g->panels)
        if (p != panel) f.beside = p;
    f.w = std::max(320.f, g->r.w);
    f.h = std::max(220.f, g->r.h);
    f.x = at ? at->x - 60 : g->r.x + 40;
    f.y = at ? at->y - 14 : g->r.y + 40;
    workspaceCall("workspace.close", "\"panel\":\"" + panel + "\"");
    if (groupOf(panel)) return false;
    m_floating.push_back(std::move(f));
    m_maximized.clear();
    m_focus = panel;
    saveWorkspace();
    keepFloating();
    m_host.invalidate();
    return true;
}

void Editor::dockPanel(const std::string& panel) {
    const Floating* f = floats(panel);
    if (!f) return;
    if (isSoundWindow(panel)) return dropFloating(panel);  // it has no place in the workspace: it closes
    const std::string beside = f->beside;
    dropFloating(panel);
    workspaceCall("workspace.open", "\"panel\":\"" + panel + "\"" + (!beside.empty() && groupOf(beside) ? ",\"near\":\"" + beside + "\"" : ""));
    workspaceCall("workspace.activate", "\"panel\":\"" + panel + "\"");
    m_focus = panel;
    saveWorkspace();
    m_host.invalidate();
}

void Editor::dropFloating(const std::string& panel) {
    if (m_surface == panel) pointerOn("");
    m_surfaces.erase(panel);
    std::erase_if(m_floating, [&](const Floating& f) { return f.panel == panel; });
    keepFloating();
}

void Editor::floatMoved(const std::string& panel, float x, float y, float w, float h) {
    Floating* f = floats(panel);
    if (!f) return;
    f->x = x, f->y = y, f->w = w, f->h = h;
    f->onScreen = true;
    keepFloating();
}

// Where the windows stand is this computer's, not the project's.
void Editor::keepFloating() {
    Json all = Json::array();
    for (const Floating& f : m_floating) {
        if (isSoundWindow(f.panel)) continue;  // it goes with its effect, not with the workspace
        if (!f.onScreen) continue;  // its window reports its place as soon as it stands
        Json o = Json::object();
        o["panel"] = f.panel;
        o["title"] = f.title;
        o["beside"] = f.beside;
        o["x"] = double(f.x);
        o["y"] = double(f.y);
        o["w"] = double(f.w);
        o["h"] = double(f.h);
        all.push(std::move(o));
    }
    m_prefs[prefKey("Workspace", "Floating")] = std::move(all);
    savePrefs();
}

void Editor::loadFloating() {
    m_floating.clear();
    const Json& all = m_prefs.at(prefKey("Workspace", "Floating"));
    if (!all.isArray()) return;
    for (const Json& o : all.asArray()) {
        Floating f;
        f.panel = o.at("panel").asString();
        f.title = o.at("title").asString();
        f.beside = o.at("beside").asString();
        f.x = float(o.at("x").asNumber());
        f.y = float(o.at("y").asNumber());
        f.w = std::clamp(float(o.at("w").asNumber(480)), 240.f, 10000.f);
        f.h = std::clamp(float(o.at("h").asNumber(320)), 160.f, 10000.f);
        f.onScreen = true;
        if (!f.panel.empty() && !floats(f.panel)) m_floating.push_back(std::move(f));
    }
}

void Editor::paintFloating(Canvas& c, const std::string& panel, float width, float height) {
    dragNow();
    if (panel.starts_with(kOutput)) {  // nothing but the picture, as large as the monitor takes it
        const OnSurface on(*this, panel);
        m_c = &c;
        const float dots = c.scale().factor();
        m_outputW = std::max(m_outputW, int(std::ceil(width * dots))), m_outputH = std::max(m_outputH, int(std::ceil(height * dots)));
        c.setMirror(m_mirrored = false);
        c.clear(rgb(0x000000));
        takePicture(true);
        const float k = m_seqW > 0 && m_seqH > 0 ? std::min(width / float(m_seqW), height / float(m_seqH)) : 0, w = float(m_seqW) * k, h = float(m_seqH) * k;
        if (k > 0) drawPicture(true, {(width - w) / 2, (height - h) / 2, w, h});
        m_c = nullptr;
        return;
    }
    const Floating* f = floats(panel);
    if (!f) return;
    const OnSurface on(*this, panel);
    m_c = &c;
    m_w = width;
    m_h = height;
    m_nextHits.clear();
    m_flow.begin();
    m_flow.mark();
    struct Moves {  // a window of its own is always painted whole: it only has to be known that it is to be painted again
        Editor& e;
        ~Moves() { e.m_floatMoves = std::max(e.m_floatMoves, e.m_flow.until()); }
    } moves{*this};
    c.setMirror(m_mirrored = m_rtl);
    c.clear(gutter());
    if (isSoundWindow(panel)) {  // a scale runs from the left in every language, as the timeline does
        c.setMirror(m_mirrored = false);
        c.clear(gutter());
        paintSoundWindow(panel, {0, 0, width, height});
        paintTooltip(width, height);
        m_hits.swap(m_nextHits);
        m_c = nullptr;
        return;
    }
    if (panel == "properties" || panel == "color_controls") readColour(false);
    Group g;
    g.stack = "float:" + panel;
    g.r = {2, 2, width - 4, height - 4};
    g.panels = {panel};
    g.titles = {f->title};
    const auto tabs = m_tabs;  // those of the workspace, which a carried tab is dropped between
    paintGroup(g);
    m_tabs = tabs;
    for (auto& h : m_nextHits)
        if (h.id == "tab:" + panel) h.dbl = [this, panel](const Mouse&) { dockPanel(panel); };
    paintTooltip(width, height);
    m_hits.swap(m_nextHits);
    m_c = nullptr;
}

}  // namespace fd

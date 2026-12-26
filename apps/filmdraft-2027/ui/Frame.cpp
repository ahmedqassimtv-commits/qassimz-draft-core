// FilmDraft Pro 2027 - the frame: Home (board "Home"), the menu bar (C-Menu, without the logo: it is in the window
// title, as in Adobe's programs), the header (Main: Home, Import / Edit / Export, the project's name, the
// workspaces), and the workspace: the engine's panel groups with their tabs (C-Tabs, C-Panel), the 4 px gaps that
// resize them, drag and drop of panels onto groups and edges (Docking), and ` to maximize a group.
#include <utility>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iterator>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
const char* kBarTitles[] = {"File", "Edit", "Clip", "Sequence", "Markers", "Graphics and Titles", "View", "Window", "Help"};
constexpr float kBarFirstX = 15;  // the first title's text (its open pill starts at 8, where the logo was)

std::string u8name(const std::string& path, bool stem) {
    const auto p = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
    const auto s = (stem ? p.stem() : p.parent_path()).u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
}  // namespace

// Most paints come from the playhead: a frame, a meter, a step of the view. The panels that only hold files, effects or
// lists have nothing to say about it, and they with the menus and the header were half of what a paint cost.
bool Editor::paintMoving(float width, float height) {
    const auto works = [this] {  // held on a control whose panel is painted here
        for (const std::string_view own : {"tl:", "pgm:", "src:"})
            if (m_pressed.starts_with(own)) return true;
        return m_drag ? m_drag->paced : m_pressed.empty();  // a value changes what it is shown in and the picture, nothing else
    };
    if (width != m_w || height != m_h || m_groupHits.size() != m_groups.size() || m_groupMoves.size() != m_groups.size() || m_groups.empty() || m_restStale ||
        m_restMoves != Flow::Clock::time_point{} || !m_maximized.empty() || m_home || m_firstRun ||
        m_fullScreen || m_dialog || m_btnEdit.open || (m_work.beside && !prefBool("Timeline", kWorkBelow, false)) || m_tipShown || m_openBar >= 0 || !m_mode.empty() && m_mode != "edit" || signInShown() || m_carried != Carried::None ||
        m_layoutFollow || !works() || m_glide.moving(docking::Clock::now()) || m_rtl != m_mirroredBefore)
        return false;
    m_c->setMirror(m_mirrored = m_rtl);
    const auto tabs = m_tabs;
    std::deque<Hit> hits;
    std::size_t kept = 0;
    const auto keep = [&](std::size_t to) {
        for (; kept < to; ++kept) hits.push_back(std::move(m_hits[kept]));
    };
    for (std::size_t i = 0; i < m_groups.size(); ++i) {
        const Group& g = m_groups[i];
        const std::string& front = g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))];
        Span& span = m_groupHits[i];
        keep(span.from);
        const std::size_t from = hits.size();
        static constexpr std::string_view kStill[] = {"project", "effects", "media_browser", "history", "markers", "learn", "libraries", "tools"};
        if (!m_groupStale[i] && m_groupMoves[i] == Flow::Clock::time_point{} && std::ranges::find(kStill, front) != std::end(kStill)) {
            keep(span.to);
        } else {
            m_nextHits.clear();
            m_c->pushClip(g.r);
            m_c->fillRect(g.r, gutter());
            m_flow.mark();
            paintGroup(g);
            m_groupMoves[i] = m_flow.until();
            m_groupStale[i] = false;
            m_c->popClip();
            std::ranges::move(m_nextHits, std::back_inserter(hits));
            kept = span.to;
        }
        span = {from, hits.size()};
    }
    keep(m_hits.size());
    m_hits = std::move(hits);
    m_nextHits.clear();
    m_tabs = tabs;
    paintHints({0, height - S::hintStrip, width, S::hintStrip});  // it tells of what is under the pointer
    return true;
}

void Editor::paint(Canvas& c, float width, float height, bool movingOnly) {
    dragNow();
    struct Took {
        double& ms;
        std::chrono::steady_clock::time_point from = std::chrono::steady_clock::now();
        ~Took() { ms += (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() - ms) * 0.2; }
    } took{m_paintMs};
    const OnSurface on(*this, "");
    m_paintedPosition = m_position;
    m_c = &c;
    c.setPictureAccent(m_pictureAccent);
    if (m_paintedOn != &c || m_paintedScale != c.scale().factor() || width != m_w || height != m_h) m_wholePaints = 0;
    m_paintedOn = &c, m_paintedScale = c.scale().factor();
    m_flow.begin();
    if (m_dialogAt.w > 0 && !m_dialog && !m_dialogUnder && m_dialogGoes == Flow::Clock::time_point{} && !reducedMotion()) {
        c.setMirror(m_rtl);
        if (c.keep(m_dialogAt)) m_dialogGoes = Flow::Clock::now();  // what the last paint shows of it
        else m_dialogAt = {};
    }
    if (m_dragging && m_carried == Carried::Panel && m_carriedFrom.w <= 0)
        if (const Group* g = groupOf(m_dragPanel)) {  // the panel as it looks now goes with the hand
            c.setMirror(m_rtl);
            m_carriedFrom = c.keep(g->r) ? g->r : Rect{0, 0, 0, 0};
        }
    m_paintedWhole = !(movingOnly && m_wholePaints >= 3 && paintMoving(width, height));
    if (!m_paintedWhole) {
        m_c = nullptr;
        return;
    }
    m_groupHits.clear();
    m_groupMoves.clear();
    m_groupStale.assign(m_groups.size(), 0);
    m_restStale = false;
    m_flow.mark();
    struct Rest {  // what moves outside the panels, whichever way this paint ends
        Editor& e;
        ~Rest() { e.m_restMoves = e.m_flow.until(); }
    } rest{*this};
    ++m_wholePaints;
    m_w = width;
    m_h = height;
    m_nextHits.clear();
    // Board RTL-Rules: the layout mirrors as one piece. Read here rather than on every preference change, so the
    // screen follows the two switches the moment they are ticked, and there is no path that forgets to re-read them.
    applyLanguage();
    c.setMirror(m_rtl);
    m_mirrored = m_mirroredBefore = m_rtl;
    if (signInShown()) {  // the release build opens only signed in (AccountUi.cpp)
        paintSignIn(width, height);
        m_hits.swap(m_nextHits);
        return;
    }
    if (m_fullScreen && m_seq && !m_home) {
        c.setMirror(m_mirrored = false);
        paintFullScreen(width, height);
        m_hits.swap(m_nextHits);
        m_c = nullptr;
        return;
    }
    c.clear(gutter());  // the window's gap, darker than the panels and than a picture's letterbox
    if (m_firstRun) {  // board FirstRun, before anything else (FirstRun.cpp)
        paintFirstRun(width, height);
        paintCarriedEffect(width, height);
        paintTooltip(width, height);
        m_hits.swap(m_nextHits);
        m_c = nullptr;
        return;
    }
    if (m_home) {
        // Home has no menu bar at all: New project and Open project are buttons on the screen, so there is nothing for a
        // menu strip to add. The bar belongs to the workspace, not to every screen.
        m_barTitles.clear();
        paintHome(width, height);
    } else {
        paintMenuBar(width);
        paintHeader(width);
        if (m_mode == "import") {
            paintImportPage({0, S::menuBar + S::header, width, height - S::menuBar - S::header});
        } else if (m_mode == "export") {
            paintExportPage({0, S::menuBar + S::header, width, height - S::menuBar - S::header});
        } else {
            m_area = {S::frameMargin, S::menuBar + S::header + S::frameMargin, width - 2 * S::frameMargin,
                      height - S::menuBar - S::header - 2 * S::frameMargin - S::hintStrip};
            relayout();
            if (colourMode() || std::any_of(m_groups.begin(), m_groups.end(), [](const Group& g) { return g.panels.size() && std::find(g.panels.begin(), g.panels.end(), "properties") != g.panels.end(); })) readColour(false);
            paintWorkspace(m_area);
            paintHints({0, height - S::hintStrip, width, S::hintStrip});
        }
    }
    m_dialogHits = m_nextHits.size();
    if (m_dialog) m_dialogGoes = {};
    if (!m_dialog && m_dialogUnder) {
        m_dialog = std::move(m_dialogUnder);
        m_dialogUnder.reset();
    }
    paintDialog(width, height);
    paintKeyed();
    paintCarriedEffect(width, height);
    paintTooltip(width, height);
    m_hits.swap(m_nextHits);
    m_c = nullptr;
}

// ---------------------------------------------------------------- menu bar
// What answers a press by itself: a control goes back under the finger, in its own shape (Pressed). Nothing is laid over
// the rest: the place that takes a press is often larger than what is drawn in it, and a block of that size is a shape
// nothing on the screen has.
std::optional<Rect> Editor::pressMark(const Hit& h) const {
    if (!h.down || !h.gives || h.id == m_editId) return std::nullopt;
    return h.r;
}

bool Editor::pressControl(const std::string& id) {
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (it->id == id && it->down) {
            const auto fn = it->down;  // copied: the handler repaints, which rebuilds the hit list
            m_pressed = id;
            m_host.invalidate();
            const bool was = std::exchange(m_handlesMirrored, it->mirrored);
            fn(mouseIn(m_handlesMirrored));
            m_handlesMirrored = was;
            m_pressed.clear();
            return true;
        }
    // Which controls the last paint actually registered: a picture step that names the wrong one says so, with the list,
    // instead of silently taking a picture of a closed menu.
    std::fprintf(stderr, "pressControl: no control \"%s\". Registered:", id.c_str());
    for (const auto& h : m_hits) std::fprintf(stderr, " %s", h.id.c_str());
    std::fprintf(stderr, "\n");
    return false;
}

bool Editor::controlPoint(const std::string& id, float* x, float* y) const {
    for (const auto& h : m_hits)
        if (h.id == id) {
            if (x) *x = h.mirrored ? m_w - h.r.x - h.r.w * 0.5f : h.r.x + h.r.w * 0.5f;
            if (y) *y = h.r.y + h.r.h * 0.5f;
            return true;
        }
    return false;
}

void Editor::paintMenuBar(float w) {
    m_c->fillRect({0, 0, w, S::menuBar - 1}, T(C::bar));
    m_c->fillRect({0, S::menuBar - 1, w, 1}, T(C::barBorder));
    m_barTitles.clear();
    // The menus that do not fit fold into "»" (board Responsive: below 1100 px the bar wraps its last menus).
    const int total = int(std::size(kBarTitles));
    auto endX = [&](int count) {
        float e = kBarFirstX;
        for (int i = 0; i < count; ++i) e += measure(kBarTitles[i], 12) + 18;
        return e;
    };
    int shown = total;
    while (shown > 0 && endX(shown) > w - 8) --shown;
    float x = kBarFirstX;
    for (int i = 0; i < shown; ++i) {
        if (!barTitleShown(i)) continue;  // on Home only File, View, Window and Help exist
        const float tw = measure(kBarTitles[i], 12);
        const Rect pill{x - 7, 2, tw + 14, 24};
        const std::string id = std::string("bar:") + kBarTitles[i];
        const bool open = m_openBar == i, h = hot(id);
        if (open || h) m_c->fillRoundRect(pill, 3, T(C::controlRaised));
        text(kBarTitles[i], {x, 7, tw + 2, 14}, 12, open || h ? C::white : C::text);
        m_barTitles.push_back({pill, i});
        auto& ht = hit(pill, id);
        ht.down = [this, i](const Mouse&) { openBarMenu(i); };
        x += tw + 18;
    }
    if (shown < total) {
        const std::string oid = "bar:more";
        const Rect pill{x - 7, 2, 26, 24};
        hoverGround(oid, pill, 3, C::controlRaised);
        text("»", {x, 4, 22, 18}, 15, lit(oid, C::white, C::text));
        auto& ht = hit(pill, oid);
        ht.down = [this, shown, x](const Mouse&) {
            std::vector<MenuItem> items;
            for (int i = shown; i < int(std::size(kBarTitles)); ++i) {
                MenuItem it;
                it.label = kBarTitles[i];
                it.submenu = true;
                it.items = barItems(i);
                items.push_back(it);
            }
            const std::string c = menu(items, x - 7, S::menuBar - 1);
            if (!c.empty()) command(c);
        };
        x += 36;
    }
    // The project and where it is (right edge), as on the board.
    if (m_project) {
        std::string where = projectFileName();
        if (!m_projectPath.empty()) where += " · " + u8name(m_projectPath, false);
        text(where, {x + 20, 7, w - 8 - x - 20, 14}, 11, C::textFaint, 400, 2);
    }
}

// The menu bar exists only in the workspace. Home and every other pre-project screen have no strip at all - Home carries
// New project and Open project as buttons - so this is a property of the screen, not a list of which menus to keep.
bool Editor::menuBarShown() const { return !m_home; }

bool Editor::barTitleShown(int index) const {
    const int n = int(std::size(kBarTitles));
    return menuBarShown() && index >= 0 && index < n;
}

int Editor::barTitleAt(float x, float y) const {
    if (m_rtl) x = m_w - x;
    for (const auto& [r, i] : m_barTitles)
        if (x >= r.x && y >= r.y && x < r.right() && y < r.bottom()) return i;
    return -1;
}

void Editor::openBarMenu(int index) {
    int i = index;
    for (int guard = 0; guard < 32; ++guard) {
        m_openBar = i;
        m_host.invalidate();
        const auto items = barItems(i);
        const Rect pill = m_barTitles[std::size_t(i)].first;
        const std::string r = m_host.popupMenu(items, m_rtl ? m_w - pill.x : pill.x, S::menuBar - 1, i);
        if (!r.empty() && r[0] == '\x01') { i = std::stoi(r.substr(1)); continue; }
        // Left and right walk the menus that exist right now, not the ones the board draws.
        if (r == "\x02+1" || r == "\x02-1") {
            const int n = int(std::size(kBarTitles)), step = r == "\x02+1" ? 1 : -1;
            for (int k = 1; k <= n; ++k) {
                const int cand = ((i + step * k) % n + n) % n;
                if (barTitleShown(cand)) { i = cand; break; }
            }
            continue;
        }
        m_openBar = -1;
        m_host.invalidate();
        command(r);
        return;
    }
    m_openBar = -1;
}

std::vector<MenuItem> Editor::barItems(int index) {
    std::vector<MenuItem> items = m_menus.menuBar[std::size_t(index)].items;
    auto sub = [&](const std::string& label) -> MenuItem* {
        for (auto& it : items)
            if (it.label == label) return &it;
        return nullptr;
    };
    auto row = [](std::string label, std::string cmd, std::string shortcut = {}) {
        MenuItem it;
        it.label = std::move(label);
        it.command = std::move(cmd);
        it.shortcut = std::move(shortcut);
        return it;
    };
    if (auto* n = sub("New")) n->items = newItemRows(true);
    if (auto* r = sub("Open Recent")) {
        r->items.clear();
        for (const auto& p : recent()) r->items.push_back(row(u8name(p, true), "open:" + p));
    }
    if (auto* e = sub("Export")) {
        draftui::MenuItem line;
        line.separator = true;
        e->items = {row("Media…", "Media…", "Ctrl+M"), line, row("Markers…", "Export Markers…"), line, row("EDL…", "timeline:edl"), row("Final Cut Pro XML…", "timeline:xml"), row("FCPXML…", "timeline:fcpxml"), row("OpenTimelineIO…", "timeline:otio")};
    }
    // Graphics and Titles > New Layer and Sequence > Captions: the layers the Text generator makes.
    if (auto* l = sub("New Layer")) l->items = {row("Text", "layer:text", "Ctrl+T"), row("Vertical Text", "newlayer:Vertical Text"), row("Rectangle", "newlayer:Rectangle", "Ctrl+Alt+R"), row("Ellipse", "newlayer:Ellipse", "Ctrl+Alt+E"), row("Polygon", "newlayer:Polygon"), row("Star", "newlayer:Star"), row("From File…", "newlayer:From File")};
    // Help: the Draft Space account (sign-in; the boards' Help menu has no row for it)
    if (index == int(m_menus.menuBar.size()) - 1) {
        draftui::MenuItem sep;
        sep.separator = true;
        items.push_back(sep);
        if (m_account.payload.empty()) items.push_back(row("Sign In…", "account:sign-in"));
        else items.push_back(row("Sign Out (" + m_account.email + ")", "account:sign-out"));
    }
    if (auto* c = sub("Captions")) c->items = {row("Add Caption", "layer:caption"), row("Create Captions…", "Create Captions…"), row("Import Captions…", "Import Captions…")};
    if (auto* p = sub("Preferences")) {
        p->items.clear();
        for (const char* page : {"General", "Appearance", "Audio", "Audio Hardware", "Auto Save", "Capture", "Collaboration", "Graphics",
                                 "Labels", "Media", "Media Cache", "Memory", "Playback", "Timeline", "Trim", "Transcription"})
            p->items.push_back(row(std::string(page) + "…", std::string("prefs:") + page));
    }
    if (auto* l = sub("Label")) {
        // The label colours of the clip context menu (board ContextMenus), for the selected Project items.
        l->items = labelItems("label:", -1, "None");
    }
    if (auto* w = sub("Workspaces")) {
        w->items.clear();
        const Json r = Json::parse(qd_bridge_call(nullptr, R"({"id":1,"method":"workspace.presets","params":{"app":"effect"}})", ""))
                           .value()
                           .at("result");
        if (r.isArray())
            for (const auto& n : r.asArray()) w->items.push_back(row(n.asString(), "workspace:" + n.asString()));
        draftui::MenuItem line;
        line.separator = true;
        const auto own = ownWorkspaces();
        if (!own.empty()) w->items.push_back(line);
        for (const auto& n : own) w->items.push_back(row(n, "workspace:" + n));
        w->items.push_back(line);
        for (const char* c : {"Reset to Saved Layout", "Save Changes to this Workspace", "Save as New Workspace…", "Delete this Workspace", "Lock Workspace"})
            w->items.push_back(row(c, c));
    }
    bind(items);
    return items;
}

void Editor::bind(std::vector<MenuItem>& items) {
    for (auto& it : items) {
        if (it.separator) continue;
        if (it.command.empty()) it.command = it.label;
        if (it.submenu && it.items.empty()) {  // submenus whose rows depend on the project (Premiere's)
            auto row = [](const std::string& label) {
                MenuItem m;
                m.label = label;
                return m;
            };
            if (it.label == "Playback Resolution" || it.label == "Paused Resolution") {
                const std::string what = it.label == "Playback Resolution" ? "quality:" : "paused:";
                for (const auto& [name, size] : {std::pair{"Full", "1"}, std::pair{"1/2", "0.5"}, std::pair{"1/4", "0.25"}, std::pair{"1/8", "0.125"}, std::pair{"1/16", "0.0625"}}) {
                    it.items.push_back(row(name));
                    it.items.back().command = what + size;
                }
            } else if (it.label == "Replace With Clip")
                it.items = {row("From Source Monitor"), row("From Source Monitor, Match Frame"), row("From Bin")};
            else if (it.label == "Multi-Camera") {
                it.items = {row("Multi-Camera View")};
                const auto angles = cameraAngles();
                if (!angles.empty()) {
                    MenuItem sep;
                    sep.separator = true;
                    it.items.push_back(sep);
                }
                for (std::size_t i = 0; i < angles.size(); ++i) it.items.push_back(row("Select Camera " + std::to_string(i + 1)));
            } else
                it.items = submenuRows(it.label);
        }
        if (it.submenu) {
            bind(it.items);
            it.enabled = std::any_of(it.items.begin(), it.items.end(), [](const MenuItem& s) { return !s.separator && s.enabled; });
            it.reason = it.enabled ? std::string() : std::string("nothing in it can be used right now");
            it.checked = false;
            continue;
        }
        it.enabled = enabled(it.command);
        it.checked = checked(it.command);
        if (it.command == "Unlink" && it.enabled && !anyLinked()) it.label = "Link";  // the same command joins what is apart
        // A row the menus disable says why: the engine has no way, the program does not call it yet, or the project
        // is in a state that rules it out.
        it.reason = it.enabled ? std::string() : disabledReason(it.command);
        // the shortcut shown is the one the keyboard really has (Keyboard Shortcuts can change it)
        if (const std::string k = shortcutOf(it.label); !k.empty()) it.shortcut = k;
        else if (!it.shortcut.empty() && !commandOfKey(it.shortcut).empty() && commandOfKey(it.shortcut) != it.label)
            it.shortcut.clear();
    }
}

// ---------------------------------------------------------------- header (board Main, y 29..70)
void Editor::paintHeader(float w) {
    const float y0 = S::menuBar;
    m_c->fillRect({0, y0, w, S::header - 1}, T(C::bar));
    m_c->fillRect({0, y0 + S::header - 1, w, 1}, T(C::barBorder));
    iconButton("hdr:home", "home", {8, y0 + 6, 28, 28}, 16, C::text, [this] { m_home = true; m_host.invalidate(); });
    // Import / Edit / Export (C-Tabs: mode tabs 13 px, the active one semibold with a 2 px amber underline).
    float x = 54;
    for (const char* mode : {"Import", "Edit", "Export"}) {
        std::string key = mode;
        key[0] = char(std::tolower(static_cast<unsigned char>(key[0])));
        const bool active = m_mode == key;
        const float tw = measure(mode, 13, active ? 600 : 400);
        const std::string id = std::string("mode:") + mode;
        text(mode, {x, y0 + 12, tw + 2, 15}, 13, active ? Ink(C::textStrong) : lit(id, C::textStrong, C::textMuted), active ? 600 : 400);
        if (active) m_c->fillRect(chosenPlace("hdr:line", {0, y0, w, S::header}, {x - 3, y0 + 36, tw + 6, 2}), T(C::accent));
        auto& ht = hit({x - 8, y0 + 4, tw + 16, 32}, id);
        ht.down = [this, key](const Mouse&) {
            m_mode = key;
            m_editId.clear();
            m_editText = nullptr;
        };
        x += tw + 20;
    }
    // Right: the whole screen, what is heard, notifications, export, search (36 apart), a divider, the workspaces and their menu.
    const char* icons[] = {"fullscreen", "speaker", "bell", "progress", "export", "search"};
    float ix = w - 30;
    for (const char* ic : icons) {
        const std::string id = std::string("hdr:") + ic;
        std::function<void()> act;
        const std::string_view what = ic;
        if (what == "bell" && !prefBool("General", "Show events indicator", true)) continue;
        const bool busy = what == "progress" && (m_exporting || m_rendering || m_sandboxBusy);
        if (what == "progress") act = [this] { m_mode = "edit"; command("Progress"); };
        if (what == "export") act = [this] { m_mode = "export"; };
        else if (what == "bell") act = [this] { m_mode = "edit"; command("Events"); };
        else if (what == "search" && m_project) act = [this] { m_mode = "edit"; command("Find…"); };
        else if (what == "speaker") act = [this] { m_quiet = !m_quiet; m_host.invalidate(); };
        else if (what == "fullscreen" && m_seq) act = [this] { command("Toggle Full Screen"); };
        iconButton(id, what == "speaker" && m_quiet ? "speaker-off" : ic, {ix - 6, y0 + 6, 28, 28}, 16, !act ? C::textOff : busy || (what == "speaker" && m_quiet) ? C::accent : C::text, act);
        m_nextHits.back().tip = shownText(what == "progress" ? "Progress" : what == "bell" ? "Events" : what == "search" ? "Find…" : what == "export" ? "Export" : what == "speaker" ? m_quiet ? "Sound is off: click to hear again" : "Turn the sound off" : "Full Screen");
        if (!act) m_nextHits.back().tipWhy = shownText(what == "fullscreen" ? "open a sequence first" : "open or make a project first");
        ix -= 36;
    }
    m_c->fillRect({ix + 15, y0 + 12, 1, 16}, T(C::divider));
    float wx = ix - 8;
    iconButton("hdr:workspaces", "chevron-down", {wx - 14, y0 + 8, 24, 24}, 12, C::text, [this, wx, y0] {
        std::vector<MenuItem> items = barItems(7);
        for (auto& it : items)
            if (it.label == "Workspaces") {
                MenuItem line, tabs = optionRow("Show Workspace Label");
                line.separator = true;
                tabs.enabled = !shows("Workspaces Bar");
                if (!tabs.enabled) tabs.reason = "the workspaces stand side by side already";
                it.items.insert(it.items.begin(), {tabs, MenuItem{}, line});
                it.items[1].label = "Show Workspace Tabs", it.items[1].command = "Workspaces Bar", it.items[1].checked = shows("Workspaces Bar");
                command(menu(it.items, wx - 120, y0 + 34));
                return;
            }
    });
    wx -= 30;
    if (!shows("Workspaces Bar") && option("Show Workspace Label")) {
        const float tw = measure(m_workspaceName, 12);
        text(m_workspaceName, {wx - tw, y0 + 13, tw + 2, 14}, 12, C::textStrong);
        wx -= tw + 18;
    }
    const char* spaces[] = {"Captions and Graphics", "Audio", "Color", "Editing"};
    if (shows("Workspaces Bar")) {  // the ground behind the one that is open, under all the names it passes on its way
        float end = wx;
        for (const char* s : spaces) {
            const float tw = measure(s, 12);
            if (m_workspaceName == s) m_c->fillRoundRect(chosenPlace("hdr:space", {w, y0, 0, S::header}, {end - tw - 8, y0 + 8, tw + 16, 24}), 4, T(C::control));
            end -= tw + 18;
        }
    }
    for (const char* s : spaces) {
        if (!shows("Workspaces Bar")) break;  // Window > Workspaces Bar; the arrow keeps the list
        const float tw = measure(s, 12);
        const float tx = wx - tw;
        const bool active = m_workspaceName == s;
        const std::string id = std::string("ws:") + s;
        text(s, {tx, y0 + 13, tw + 2, 14}, 12, active ? Ink(C::textStrong) : lit(id, C::textStrong, C::textMuted));
        auto& ht = hit({tx - 8, y0 + 8, tw + 16, 24}, id);
        ht.down = [this, name = std::string(s)](const Mouse&) { if (name != m_workspaceName) switchWorkspace(name); };
        ht.dbl = [this](const Mouse&) { command("Reset to Saved Layout"); };
        wx = tx - 18;
    }
    // The project's name and whether it is saved, centred in the room that is actually left between the modes on the
    // left and the workspaces on the right. It used to be centred on the window, and at a narrow width it was drawn
    // straight over the modes - "Aswan Diaries" printed across "Editing" and cutting "Color" to "d Color". A name that
    // does not fit is shortened with an ellipsis, and the saved state is dropped before the name is.
    const std::string name = m_projectName, state = m_exporting ? "Exporting " + std::to_string(int(m_exportProgress * 100)) + " %"
                                                    : m_dirty ? "Not saved" : "Saved";
    const float nw = measure(name, 13, 600), sw = measure(state, 12);
    // The bar reads as three separate things: the modes, the project's name, the workspaces. The board defines no gap of
    // its own between those three groups, so the gap it does define - the one between two tabs, S::tabGap - is used on
    // both sides of the name. The name's box is inside those gaps, so shortening it with an ellipsis can never eat into
    // them: the pill and the workspaces keep their distance whatever the window is.
    const float barGap = S::tabGap;
    const float leftBound = x + barGap, rightBound = wx + 30 - barGap;
    const float span = rightBound - leftBound;
    if (span > 60) {
        const float need = nw + 6 + sw;
        const float nameW = std::min(nw, span);
        // Centred in the gap the bar gives it, not on the window: the window's centre is where the modes are at a
        // narrow width, which is what drew the name across them.
        const float cx = leftBound + std::max(0.0f, (span - std::min(need, span)) / 2.0f);
        text(name, {cx, y0 + 12, nameW + 2, 15}, 13, C::textStrong, 600);
        if (need <= span) text(state, {cx + nameW + 6, y0 + 13, sw + 2, 14}, 12, C::textFaint);
    }
}

// ---------------------------------------------------------------- Home (board "Home")
void Editor::paintHome(float w, float h) {
    const float top = menuBarShown() ? S::menuBar : 0.0f;  // no strip above Home, so the screen starts at the top
    // One surface for the whole screen, the design system's own; its parts are divided by lines. The black behind a
    // workspace is the space between panels and does not belong here (owner, 23 December 2026).
    m_c->fillRect({0, top, w, h - top}, T(C::bar));
    // Sidebar 220 wide.
    m_c->fillRect({219, top, 1, h - top}, T(C::barBorder));
    m_c->drawImageFile(m_paths.boards + "/assets/7a99f647718fd95f.png", {18, top + 20, 28, 28});
    text("FilmDraft Pro", {56, top + 17, 150, 17}, 14, C::textStrong, 700);
    text("2027", {56, top + 35, 60, 13}, 11, C::accent);
    struct Nav { const char* label; const char* icon; };
    const Nav nav[] = {{"Home", "home"}, {"Learn", "info"}, {"Projects", "folder"}, {"Shared with you", "cloud-sync"}};
    float y = top + 72;
    for (const auto& n : nav) {
        const bool active = std::string_view(n.label) == "Home";
        const std::string id = std::string("nav:") + n.label;
        if (active || hot(id)) m_c->fillRoundRect({12, y, 195, 32}, 6, T(active ? C::control : C::hoverFill));
        const Rect navLabel{48, y + 8, 150, 15};
        iconOnLabel(n.icon, 22, navLabel, 16, active ? C::textStrong : C::textMuted);
        text(n.label, navLabel, 13, active ? C::textStrong : C::textMuted, active ? 600 : 400);
        hit({12, y, 195, 32}, id);
        y += 36;
    }
    // "New in 2027" column (360 wide on the right), the design's copy. Each card can be put away on its own, and when
    // the last one goes the column goes with it: the Recent table then keeps the whole width instead of stopping 32 px
    // short of a column that is no longer drawn.
    // The column is 360 wide and the board measures it for a 1440 window. A narrow window keeps the table and drops the
    // column - the least important thing on this screen - rather than squeezing both until their text runs together.
    const bool newsColumn = (w - 360 - 32 - 252) >= 520 && homeNewsColumnShown();
    const float rx = newsColumn ? w - 360 : w;
    if (newsColumn) {
        m_c->fillRect({rx, top, 1, h - top}, T(C::barBorder));
        text("New in 2027", {rx + 25, top + 27, 200, 17}, 14, C::textStrong, 600);
    }
    struct News { const char* id; const char* title; const char* body; const char* icon; float h; };
    const News news[] = {{"object-mask", "Object mask", "Select a person or object with one click and track it through the shot.", "obj-mask", 76},
                         {"enhance-speech", "Enhance Speech", "Clean up dialogue right in the Properties panel, on this computer.", "voice-iso", 76},
                         {"text-based-editing", "Text-based editing", "Cut your video by editing its transcript.", "transcript", 59},
                         {"auto-reframe", "Auto Reframe", "Make 9:16 and 1:1 versions that follow the subject.", "reframe", 76}};
    float ny = top + 54;
    for (const auto& n : news) {
        if (!newsColumn) break;
        if (newsDismissed(n.id)) continue;
        const Rect card{rx + 25, ny, 311, n.h};
        m_c->fillRoundRect(card, 8, T(rgb(0x222222)));
        m_c->strokeRoundRect(card, 8, 1, T(C::panelRing));
        m_c->fillRoundRect({card.x + 12, card.y + 12, 32, 32}, 6, T(rgba(0xF0A34A26)));
        const Rect cardTitle{card.x + 54, card.y + 12, 240, 15};
        icon(n.icon, {card.x + 20, card.y + 20, 16, 16}, C::accent);  // the middle of its tile
        text(n.title, cardTitle, 13, C::textStrong, 600);
        TextStyle body;
        body.size = 12;
        body.color = T(C::textMuted);
        body.wrap = true;
        body.lineHeight = 15.5f;
        // In the Arabic interface this sentence has no Arabic on the board, so it is drawn as it is - and it is longer
        // than the Arabic the box was drawn for. It ends in an ellipsis rather than being cut mid-word at the box's
        // edge, so the picture says "there is more here" instead of showing half a letter.
        if (m_arabic) body.ellipsis = true;
        (void)m_c->text(m_arabic ? arabicShown(n.body) : std::string_view(n.body),
                        {card.x + 54, card.y + 31, card.w - 70, card.h - 36}, body);
        // The control the board already uses to close a panel tab: a bare 10 px glyph, muted, with no background. Its
        // hit area is 24 px so it can be hit, and it sits on the card's title line.
        const std::string closeId = std::string("home:news:") + n.id;
        const Rect closeR{card.right() - 34, card.y + 8, 24, 24};
        icon("close", {closeR.x + 7, closeR.y + 7, 10, 10}, lit(closeId, C::text, C::textMuted));
        hit(closeR, closeId).down = [this, id = std::string(n.id)](const Mouse&) { dismissNews(id); };
        ny += n.h + 10;
    }
    // Main column: from 252 to 32 px before the right column.
    const float x0 = 252, x1 = rx - 32;
    // A box is as wide as the room it has, never wider: the heading, its line and the empty-state sentence were
    // measured on the board at 1440, and at 1024 those boxes ran into whatever sat beside them.
    const float mainW = x1 - x0;
    text("Welcome back", {x0, top + 28, std::min(400.f, mainW), 30}, 25, C::textStrong, 700);
    text("Pick up where you left off, or start something new.", {x0, top + 62, std::min(500.f, mainW), 15}, 13, C::textMuted);
    // Buttons, right-aligned to the column, below the heading and its line: Open project (#2C2C2C), New project
    // (amber), radius 16. The board draws them on the heading's own band, which works at its 1440 width where the text
    // column ends at 544 and the buttons start at 804; in a narrower window the right-aligned buttons landed on top of
    // the heading and covered the line under it. The heading and its line get the width to themselves, and the buttons
    // sit under them at every size.
    const float ow = measure("Open project", 13) + 32, nw = measure("New project", 13, 600) + 52;
    const float by = top + 92;  // under the line at top + 62, which is 15 px tall
    const Rect openR{x1 - ow, by, ow, 32}, newR{openR.x - 8 - nw, by, nw, 32};
    m_c->fillRoundRect(newR, 16, T(lit("home:new", rgb(0xF5B366), C::accent)));
    const Rect newLabel{newR.x + 36, newR.y + 8, nw - 40, 15};
    iconOnLabel("plus", newR.x + 16, newLabel, 14, C::onAccent);
    text("New project", newLabel, 13, C::onAccent, 600);
    hit(newR, "home:new").down = [this](const Mouse&) { openDialog("new-project"); };
    m_c->fillRoundRect(openR, 16, T(lit("home:open", C::controlRaised, C::control)));
    text("Open project", {openR.x + 16, openR.y + 9, ow - 20, 15}, 13, C::textStrong);
    hit(openR, "home:open").down = [this](const Mouse&) { openDialog(); };
    // Recent: header row and the projects opened on this computer. Everything below the buttons moves down with them.
    text("Recent", {x0, top + 142, 200, 17}, 14, C::textStrong, 600);
    // The columns are the board's, measured for its 796 px column. A narrower window cannot hold them at those
    // offsets - "Last opened" was drawn at x0 + 522, which is inside the "New in 2027" column as soon as the window is
    // less than about 1300 px wide - so a column that does not fit is dropped rather than drawn over its neighbour.
    const float colW = x1 - x0;
    const bool showLast = colW >= 620, showSize = colW >= 420;
    const auto list = recent();
    if (!list.empty()) text("Name", {x0 + 112, top + 186, 200, 14}, 11.5f, C::textFaint);  // no columns over an empty list
    if (showLast && !list.empty()) text("Last opened", {x0 + 522, top + 186, 120, 14}, 11.5f, C::textFaint);
    if (showSize && !list.empty()) text("Size", {x1 - 80, top + 186, 70, 14}, 11.5f, C::textFaint, 400, 2);
    float ry = top + 223;
    for (std::size_t i = 0; i < list.size() && ry + 60 < h; ++i) {
        const std::string& p = list[i];
        const auto fp = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(p.data()), p.size()));
        std::error_code ec;
        const bool exists = std::filesystem::exists(fp, ec);
        const Rect row{x0, ry, x1 - x0, 60};
        const std::string id = "recent:" + std::to_string(i);
        hoverGround(id, row, 6, C::control);
        m_c->fillRoundRect({x0 + 10, ry + 5, 88, 50}, 4, T(C::field));
        icon("film", {x0 + 44, ry + 20, 20, 20}, C::textFaint);
        const float nameW = std::max(80.0f, (showLast ? 390.0f : colW - 122.0f));
        text(u8name(p, true), {x0 + 112, ry + 14, nameW, 15}, 13, exists ? C::textStrong : C::textOff);
        text(u8name(p, false), {x0 + 112, ry + 31, nameW, 14}, 11.5f, C::textFaint);
        if (exists) {
            const auto when = std::filesystem::last_write_time(fp, ec);
            const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(when);
            const std::time_t tt = std::chrono::system_clock::to_time_t(sys);
            char buf[64];
            std::tm tmv{};
#ifdef _WIN32
            localtime_s(&tmv, &tt);
#else
            localtime_r(&tt, &tmv);
#endif
            std::strftime(buf, sizeof buf, "%d %b %Y, %H:%M", &tmv);
            if (showLast) text(buf, {x0 + 522, ry + 23, 200, 14}, 12, C::textMuted);
            const double mb = double(std::filesystem::file_size(fp, ec)) / (1024.0 * 1024.0);
            char sz[32];
            if (mb >= 1024) std::snprintf(sz, sizeof sz, "%.1f GB", mb / 1024);
            else if (mb >= 1) std::snprintf(sz, sizeof sz, "%.0f MB", mb);
            else std::snprintf(sz, sizeof sz, "%.0f KB", mb * 1024);
            if (showSize) text(sz, {x1 - 120, ry + 23, 110, 13}, 11, C::textMuted, 400, 2);
        } else {
            if (showLast) text("Missing", {x0 + 522, ry + 23, 200, 14}, 12, C::textOff);
        }
        hit(row, id).down = [this, p](const Mouse&) { openProject(p); };
        ry += 62;
    }
    if (list.empty())
        text("No projects yet: start with New project, or open one.", {x0, top + 229, std::min(500.f, mainW), 16}, 13, C::textFaint);
}

// ---------------------------------------------------------------- workspace
std::vector<Editor::GroupInfo> Editor::groups() const {
    std::vector<GroupInfo> out;
    for (const auto& g : m_groups) out.push_back({g.stack, g.r, g.panels});
    return out;
}

std::string Editor::panelTitle(const std::string& id) const {
    if (id == "source") return m_src.name.empty() ? shownText("Source: ") + shownText("(no clips)")
                                                  : shownText("Source: ") + m_src.name;
    if (id == "program")
        return m_seq ? shownText("Program: ") + m_seqName : shownText("Program: ") + shownText("(no sequences)");
    if (id == "project") return shownText("Project: ") + (m_projectName == "Untitled" ? shownText("Untitled") : m_projectName);
    if (const qd_id bin = binPanel(id)) return shownText("Bin: ") + (binOf(bin) ? binOf(bin)->name : std::string());
    if (id == "timeline") return m_seq ? m_seqName : shownText("Timeline: ") + shownText("(no sequences)");
    for (const auto& g : m_groups)
        for (std::size_t i = 0; i < g.panels.size(); ++i)
            if (g.panels[i] == id) return g.titles[i];
    if (const Floating* f = floats(id)) return f->title;
    return id;
}

void Editor::paintWorkspace(const Rect& area) {
    if (!m_maximized.empty()) {
        for (const auto& g : m_groups)
            if (g.stack == m_maximized) {
                Group full = g;
                full.r = area;
                paintGroup(full);
                return;
            }
        m_maximized.clear();
    }
    const auto now = docking::Clock::now();
    const bool follow = m_layoutFollow || (m_drag && m_pressed.rfind("gap:", 0) == 0);
    m_layoutFollow = false;
    m_tabs.clear();
    const auto before = m_flow.until();
    for (const auto& g : m_groups) {
        Group shown = g;
        shown.r = m_glide.at(g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))], g.r, now, follow || reducedMotion());
        const std::size_t from = m_nextHits.size();
        m_flow.mark();
        paintGroup(shown);
        m_groupMoves.push_back(m_flow.until());
        m_groupHits.push_back({from, m_nextHits.size()});
    }
    m_groupStale.assign(m_groups.size(), 0);
    m_flow.mark(before);
    if (m_glide.moving(now)) animatingFor(docking::kGlideMs);
    // Gaps: dragging resizes both neighbours, a double-click makes them equal, and the seam is the whole of the
    // affordance: no circle, no arrow and no box under the pointer. The panels themselves follow the hand.
    for (const auto& gap : m_gaps) {
        const Rect band = gap.horizontal ? Rect{gap.r.x - 1, gap.r.y, gap.r.w + 2, gap.r.h} : Rect{gap.r.x, gap.r.y - 1, gap.r.w, gap.r.h + 2};
        const std::string id = "gap:" + gap.split + ":" + std::to_string(gap.index);
        if (workspaceLocked()) continue;
        auto& ht = hit(band, id, gap.horizontal ? Cursor::SizeWE : Cursor::SizeNS);
        ht.down = [this, gap, id](const Mouse&) {
            m_pressed = id;
            startDrag([this, gap](const Mouse& m) {
                          const int pos = int(std::lround(gap.horizontal ? m.x - m_area.x : m.y - m_area.y));
                          workspaceCall("workspace.resize", "\"split\":\"" + gap.split + "\",\"index\":" + std::to_string(gap.index) +
                                                               ",\"position\":" + std::to_string(pos));
                      },
                      [this](const Mouse&) { saveWorkspace(); }, gap.horizontal ? Cursor::SizeWE : Cursor::SizeNS);
        };
        ht.dbl = [this, gap](const Mouse&) {
            workspaceCall("workspace.equalize", "\"split\":\"" + gap.split + "\",\"index\":" + std::to_string(gap.index));
            saveWorkspace();
        };
    }
    cornerHits();
    paintCarried(now);
}

void Editor::paintGroup(const Group& g) {
    const Rect& r = g.r;
    const bool tools = g.panels.size() == 1 && (g.panels[0] == "tools" || g.panels[0] == "audio_meters");
    // Tools and Audio Meters are slim strips without tabs (board Main: #1B1B1B, radius 6).
    if (tools) {
        m_c->fillRoundRect(r, S::panelRadius, T(C::panel));
        m_c->pushClip(r);
        const std::string strip = g.panels[0];
        const auto carry = [this, strip](const Mouse& m) {
            m_focus = strip;
            carryPanels({strip}, m);
        };
        const auto offer = [this, strip](const Mouse& m) { panelMenu(strip, m.x, m.y); };
        auto& ground = hit(r, "strip:" + strip);  // whatever has nothing on it carries the strip
        ground.container = true;
        ground.down = carry;
        ground.right = offer;
        paintPanel(strip, r);
        // The grip at its top: two rows of dots, which is where a hand looks for it.
        const std::string id = "grip:" + strip;
        const Rect top{r.x, r.y, r.w, S::stripTop - 1};
        const float dots = std::round(r.x + r.w / 2) - 8;
        for (int i = 0; i < 10; ++i) m_c->fillRect({dots + float(i % 5) * 4, r.y + 3 + float(i / 5) * 3, 1, 1}, T(lit(id, C::textStrong, C::textFaint)));
        auto& grip = hit(top, id, Cursor::Hand);
        grip.down = carry;
        grip.right = offer;
        grip.dbl = [this](const Mouse&) { command("Maximize Frame"); };
        m_c->popClip();
        return;
    }
    m_c->fillRoundRect(r, S::panelRadius, T(C::panel));
    // Tabs (C-Tabs): 12 px, 16 apart from 10; the active one #F2F2F2 with the ≡ menu and a 1 px amber underline.
    m_c->pushClip({r.x, r.y, r.w, S::tabRow});
    // The row itself, under the tabs: what is empty in it carries the whole group, and the wheel goes through the tabs.
    auto& rowHit = hit({r.x, r.y, r.w, S::tabRow}, "tabrow:" + g.stack);
    rowHit.down = [this, g](const Mouse& m) {
        std::vector<std::string> all{g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))]};
        for (const auto& p : g.panels)
            if (p != all.front()) all.push_back(p);
        m_focus = all.front();
        carryPanels(std::move(all), m);
    };
    rowHit.wheel = [this, g](float notches, unsigned) {
        const int n = int(g.panels.size()), to = std::clamp(g.active + (notches < 0 ? 1 : -1), 0, n - 1);
        if (to == g.active) return;
        m_focus = g.panels[std::size_t(to)];
        workspaceCall("workspace.activate", "\"panel\":\"" + m_focus + "\"");
        saveWorkspace();
    };
    float x = r.x + S::tabX;
    bool overflow = false;
    std::vector<int> hidden;
    constexpr float kSeqLead = 32;  // a sequence's tab: what closes it, and its colour in the project
    const auto seqTab = [&](qd_id seq, float at, const std::string& name, const Ink& ink) {
        const std::string close = "tab:close:" + std::to_string(seq);
        const Rect box{at + kSeqLead, r.y + S::tabTextY, std::min(measure(name, 12), r.w - 60) + 1, 14};
        hoverGround(close, {at - 3, box.y - 1, 16, 16}, 3, C::hoverFill);
        iconOnLabel("close", at, box, 10, lit(close, C::textStrong, C::textMuted));
        m_c->fillRect({at + 17, box.y + 2, 9, 9}, T(sequenceColour()));
        text(name, box, 12, ink);
        return box;
    };
    const auto seqClose = [&](qd_id seq, float at) {
        auto& h = hit({at - 4, r.y + 4, 17, S::tabRow - 8}, "tab:close:" + std::to_string(seq));
        h.tip = "Close the sequence's tab";
        h.down = [this, seq](const Mouse&) { closeSequence(seq); };
    };
    // The other sequences that are open have a tab each beside the one on screen (Premiere).
    const auto others = [&](bool before) {
        std::vector<std::pair<qd_id, std::string>> out;
        bool past = false;
        for (const OpenSequence& o : m_openSeqs) {
            if (o.id == m_seq) past = true;
            else if (past != before)
                if (const auto s = std::ranges::find(m_sequences, o.id, &SequenceView::id); s != m_sequences.end()) out.emplace_back(o.id, s->name);
        }
        return out;
    };
    std::vector<std::pair<qd_id, std::string>> hiddenSeqs;
    std::function<void()> overRow;  // the tab in the hand, drawn after the rest of them
    const auto tabNeed = [&](int i) {
        const std::string& p = g.panels[std::size_t(i)];
        return (p == "timeline" && m_seq ? kSeqLead : 0.f) + std::min(measure(panelTitle(p), 12), r.w - 60) + (i == std::clamp(g.active, 0, int(g.panels.size()) - 1) ? 6 + S::tabMenuIcon : 0.f);
    };
    // Only the tab in front has a menu beside its name, so only it takes the room of one; and the arrows for the rest take
    // theirs only when there is a rest.
    float every = S::tabX;
    for (int i = 0; i < int(g.panels.size()); ++i) every += tabNeed(i) + S::tabGap;
    if (std::ranges::find(g.panels, "timeline") != g.panels.end())
        for (const bool before : {true, false})
            for (const auto& [seq, name] : others(before)) every += kSeqLead + measure(name, 12) + S::tabGap;
    const float end = every - S::tabGap <= r.w - 8 ? r.right() - 8 : r.right() - 40;
    // The panel in front always has its tab in the row: the ones before it give way when there is no room for all.
    const int front = std::clamp(g.active, 0, int(g.panels.size()) - 1);
    const float frontNeed = tabNeed(front) + S::tabGap;
    for (int i = 0; i < int(g.panels.size()); ++i) {
        const std::string& p = g.panels[std::size_t(i)];
        const std::string title = panelTitle(p);
        const bool active = i == g.active, isTimeline = p == "timeline";
        const float tw = std::min(measure(title, 12), r.w - 60);
        const float lead = isTimeline && m_seq ? kSeqLead : 0.f;
        const float need = tabNeed(i);
        const auto paintOthers = [&](bool before) {
            for (const auto& [seq, name] : others(before)) {
                const float w = kSeqLead + std::min(measure(name, 12), r.w - 60);
                if (overflow || x + w + S::tabGap + (before ? need : 0) > end) {
                    overflow = true;
                    hiddenSeqs.emplace_back(seq, name);
                    continue;
                }
                const std::string sid = "tab:seq:" + std::to_string(seq);
                seqTab(seq, x, name, lit(sid, C::textStrong, C::textMuted));
                hit({x - 4, r.y, w + 8, S::tabRow}, sid).down = [this, seq](const Mouse&) {
                    m_focus = "timeline";
                    workspaceCall("workspace.activate", "\"panel\":\"timeline\"");
                    openSequence(seq);
                };
                seqClose(seq, x);
                x += w + S::tabGap;
            }
        };
        const bool full = overflow;
        if (isTimeline) {
            paintOthers(true);
            overflow = overflow && full;  // the one on screen has its place whatever did not fit before it
        }
        const float keep = i < front ? frontNeed : 0;
        if (i != front && (overflow || x + need + keep > end)) {
            overflow = true;
            hidden.push_back(i);
            continue;
        }
        const std::string id = "tab:" + p;
        // A tab carried along its own row is where the hand holds it, over the others; they step aside, each to its place.
        const bool carried = m_dragging && m_carried == Carried::Panel && m_dragGroup.size() == 1 && m_dragPanel == p && m_dropZone == "tabs" && m_dropStack == g.stack;
        const float hand = std::clamp(mouseIn(m_mirrored).x - m_dragGrab, r.x + S::tabX - 4, std::max(r.x + S::tabX, r.right() - need - 8));
        const std::string place = "tabat:" + g.stack + ":" + p;
        const float shown = m_flow.to(place, (carried ? hand : x) - r.x, carried ? 0.f : motion::slideMs, design::easeOut) + r.x;
        // The line goes to the place the tab is on its way to, over the same time: aimed at the tab itself, which moves, it
        // set out again with every frame and jumped back at the end.
        const Rect rests{(carried ? hand : x) - r.x, S::tabUnderlineY, need, 1};
        const Rect flows = active ? m_flow.to("tabline:" + g.stack, rests, carried ? 0.f : motion::slideMs, design::easeOut) : Rect{};
        if (active) m_tabLine[g.stack] = flows.x;
        const auto paintTab = [this, &g, &r, &seqTab, p, title, id, tw, lead, active, isTimeline, flows](float x) {
            const Rect tabLabel{x + lead, r.y + S::tabTextY, tw + 1, 14};
            const Ink ink = active ? Ink(C::textStrong) : lit(id, C::textStrong, C::textMuted);
            if (lead > 0) seqTab(m_seq, x, title, ink);
            else text(title, tabLabel, 12, ink);
            if (active) {
                if (!isTimeline) m_c->fillRect({r.x + flows.x, r.y + flows.y, flows.w, flows.h}, T(C::accent));
                const Rect mr{x + lead + tw + 6, r.y + S::tabTextY, S::tabMenuIcon, S::tabMenuIcon};
                iconOnLabel("menu", mr.x, tabLabel, S::tabMenuIcon, lit("tabmenu:" + p, C::textStrong, C::textMuted));
                auto& mh = hit({mr.x - 3, mr.y - 3, mr.w + 6, mr.h + 6}, "tabmenu:" + p);
                mh.down = [this, p, mr](const Mouse&) { panelMenu(p, mr.x, mr.bottom() + 4); };
            }
        };
        if (carried) overRow = [this, &r, paintTab, shown, need] {
            const Rect box{shown - 8, r.y + 3, need + 16, S::tabRow - 5};
            m_c->fillRoundRect(box, 5, T(C::controlRaised));
            paintTab(shown);
        };
        else paintTab(shown);
        m_tabs.push_back({g.stack, p, i, {x - 4, r.y, lead + tw + 8, S::tabRow}});
        auto& ht = hit({x - 4, r.y, lead + tw + 8, S::tabRow}, id);
        ht.down = [this, p, x](const Mouse& m) {
            m_focus = p;
            workspaceCall("workspace.activate", "\"panel\":\"" + p + "\"");
            carryPanels({p}, m);
            m_dragGrab = m.x - x;
        };
        ht.dbl = [this](const Mouse&) { command("Maximize Frame"); };
        ht.right = [this, p](const Mouse& m) { panelMenu(p, m.x, m.y); };
        if (lead > 0) seqClose(m_seq, x);
        x += need + S::tabGap;
        if (isTimeline) paintOthers(false);
    }
    if (overRow) overRow();
    if (overflow || !hiddenSeqs.empty()) {
        const Rect o{r.right() - 28, r.y + 7, 24, 12};
        m_c->fillRect({r.right() - 36, r.y + 5, 1, 16}, T(C::divider));
        icon("chevron-right", {o.x, o.y, 12, 12}, C::textMuted);
        icon("chevron-right", {o.x + 7, o.y, 12, 12}, C::textMuted);
        auto& oh = hit({o.x - 4, r.y + 2, 32, 26}, "overflow:" + g.stack);
        oh.down = [this, g, hidden, hiddenSeqs, o](const Mouse&) {
            std::vector<MenuItem> items;
            for (int i : hidden) {
                MenuItem it;
                it.label = panelTitle(g.panels[std::size_t(i)]);
                it.command = "activate:" + g.panels[std::size_t(i)];
                items.push_back(it);
            }
            for (const auto& [seq, name] : hiddenSeqs) {
                MenuItem it;
                it.label = name;
                it.command = "seq:" + std::to_string(seq);
                items.push_back(it);
            }
            const std::string c = menu(items, o.x, o.bottom() + 6);
            if (c.rfind("seq:", 0) == 0) openSequence(qd_id(std::strtoull(c.c_str() + 4, nullptr, 10)));
            if (c.rfind("activate:", 0) == 0) {
                m_focus = c.substr(9);
                workspaceCall("workspace.activate", "\"panel\":\"" + m_focus + "\"");
                saveWorkspace();
            }
        };
    }
    m_c->popClip();
    // Body: what the active panel draws; a click anywhere in it gives the group the focus.
    const Rect body{r.x, r.y + S::tabRow, r.w, r.h - S::tabRow};
    const std::string& active = g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))];
    auto& focusHit = hit(body, "body:" + g.stack);
    // The panel's own background is a container: a press that lands here is a press on empty panel space, not on a
    // control. The flag existed and nothing ever set it, so the check that photographs the pressed look had no way to
    // find empty panel space and reported that there was none on any screen.
    focusHit.container = true;  // the group's body is an area, not a control: it takes the focus, never the press look
    focusHit.down = [this, active](const Mouse&) { m_focus = active; };
    m_c->pushClip(body);
    paintPanel(active, body);
    m_c->popClip();
    // The focused group (keyboard goes here): a 1 px amber ring (C-Panel), drawn last so it is never covered.
    if (std::find(g.panels.begin(), g.panels.end(), m_focus) != g.panels.end())
        m_c->strokeRoundRect(r, S::panelRadius, 1, focusColour());
}

void Editor::panelMenu(const std::string& panel, float x, float y) {
    m_focus = panel;
    const Menu* m = m_menus.contextMenu("PANEL TAB");
    if (!m) return;
    std::vector<MenuItem> items = m->items;
    for (auto& it : items) {
        if (it.label == "Thumbnails" || it.label == "List" || it.label == "Font Size") it.enabled = panel == "project" || binPanel(panel);
    }
    bind(items);
    for (auto& it : items) {
        if (it.label == "Thumbnails") { it.enabled = panel == "project" || binPanel(panel); it.checked = it.enabled && !m_listView && !m_freeView; }
        if (it.label == "List") { it.enabled = panel == "project" || binPanel(panel); it.checked = it.enabled && m_listView; }
        if (it.label == "Close Panel" || it.label == "Close Other Panels in Group" || it.label == "Maximize Panel") it.enabled = true;
        if (it.label == "Undock Panel") {
            it.enabled = true;
            if (floats(panel)) it.label = it.command = "Dock Panel";
        }
    }
    if (panel == "project" || binPanel(panel))
        for (MenuItem& it : projectPanelRows()) items.push_back(std::move(it));
    if (panel == "effects") {
        MenuItem line, take;
        line.separator = true;
        take.label = "Import Presets…";
        take.command = "opt:preset-import";
        items.push_back(line);
        items.push_back(take);
    }
    if (panel == "effect_controls") {
        MenuItem line, all, none, timed;
        line.separator = true;
        all.label = "Save All as Preset…", all.command = "opt:preset-all";
        none.label = none.command = "Remove Attributes…";
        all.enabled = none.enabled = m_selected.size() == 1;
        if (!all.enabled) all.reason = none.reason = "select one clip first";
        timed.label = "Show Timeline View", timed.command = "opt:ec-timeline";
        timed.checked = prefBool("Effect Controls", "Show Timeline View", true);
        MenuItem pin;
        pin.label = "Pin to Clip", pin.command = "opt:Pin to Clip";
        pin.checked = option("Pin to Clip");
        // The effect whose bar is chosen.
        const auto chosen = std::ranges::find(m_effectRows, m_effectChosen, [](const auto& r) { return r.id; });
        MenuItem plays, gone;
        plays.label = "Effect Enabled", plays.command = "opt:fx-enabled";
        gone.label = "Remove Selected Effect", gone.command = "opt:fx-remove";
        plays.enabled = gone.enabled = chosen != m_effectRows.end() && chosen->fx != 0;
        if (!plays.enabled) plays.reason = gone.reason = "choose an effect first";
        else plays.checked = effectPlays(chosen->fx);
        for (const MenuItem& it : {line, all, plays, gone, none, line, timed, pin}) items.push_back(it);
    }
    if (panel == "audio_mixer" || panel == "timeline") {
        MenuItem line;
        line.separator = true;
        items.push_back(line);
        for (const char* habit : {"Soft Audio Cuts", "Automation Follows Clips"}) {
            MenuItem row;
            row.label = row.command = habit;
            row.enabled = enabled(habit), row.checked = row.enabled && checked(habit);
            if (!row.enabled) row.reason = "open a sequence first";
            items.push_back(row);
        }
    }
    if (panel == "program" || panel == "source")
        for (MenuItem& it : monitorRows(panel == "program")) items.push_back(std::move(it));
    if (panel == "lumetri_color") {
        MenuItem line, one;
        line.separator = true;
        one.label = "Solo Mode";
        one.checked = prefBool("Lumetri", "Solo Mode", true);
        items.push_back(line);
        items.push_back(one);
    }
    const std::string chosen = menu(items, x, y);
    if (chosen == "Solo Mode") {
        m_prefs[prefKey("Lumetri", "Solo Mode")] = !prefBool("Lumetri", "Solo Mode", true);
        savePrefs();
        m_host.invalidate();
        return;
    }
    command(chosen);
}

}  // namespace fd

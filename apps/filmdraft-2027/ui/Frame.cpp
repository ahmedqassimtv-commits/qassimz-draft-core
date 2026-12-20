// FilmDraft Pro 2027 - the frame: Home (board "Home"), the menu bar (C-Menu, without the logo: it is in the window
// title, as in Adobe's programs), the header (Main: Home, Import / Edit / Export, the project's name, the
// workspaces), and the workspace: the engine's panel groups with their tabs (C-Tabs, C-Panel), the 4 px gaps that
// resize them, drag and drop of panels onto groups and edges (Docking), and ` to maximize a group.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>

#include "Editor.h"
#include "Motion.h"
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

void Editor::paint(Canvas& c, float width, float height) {
    m_c = &c;
    m_w = width;
    m_h = height;
    m_nextHits.clear();
    // Board RTL-Rules: the layout mirrors as one piece. Read here rather than on every preference change, so the
    // screen follows the two switches the moment they are ticked, and there is no path that forgets to re-read them.
    applyLanguage();
    c.setMirror(m_rtl);
    if (signInShown()) {  // the release build opens only signed in (AccountUi.cpp)
        paintSignIn(width, height);
        m_hits.swap(m_nextHits);
        return;
    }
    c.clear(T(C::pasteboard));
    if (m_firstRun) {  // board FirstRun, before anything else (FirstRun.cpp)
        paintFirstRun(width, height);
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
                      height - S::menuBar - S::header - 2 * S::frameMargin};
            relayout();
            paintWorkspace(m_area);
        }
    }
    paintDialog(width, height);
    // The pressed state, in one place for every control. A control that acknowledges the press is the difference
    // between a program that reacts and one that feels dead; doing it here means a new control cannot be drawn without
    // it. The wash is the design system's own down colour (#131313, the "down" tokens) at 30 %, so a pressed control
    // goes down and darkens whatever it is drawn on, and it is gone the moment the button is released.
    if (!m_pressed.empty())
        for (const auto& h : m_nextHits)
            if (h.id == m_pressed) {
                m_c->fillRect(h.r, rgba(0x1313134D));
                break;
            }
    // A dialog fades in over motion::openMs instead of appearing in one step: the layer that has just been drawn is
    // washed with the pasteboard colour, thinning to nothing as the change settles. Reduced motion finishes it at once.
    if (m_dialog && motion::openMs > 0.0f) {
        const float t = easeOut(progress(m_dialog->openedAt, motion::openMs));
        if (t < 1.0f) m_c->fillRect({0, 0, width, height}, rgba(0x1E1E1E00u | unsigned(std::lround((1.0f - t) * 255.0f))));
    }
    paintTooltip(width, height);
    m_hits.swap(m_nextHits);
    m_c = nullptr;
}

// ---------------------------------------------------------------- menu bar
bool Editor::pressControl(const std::string& id) {
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (it->id == id && it->down) {
            const auto fn = it->down;  // copied: the handler repaints, which rebuilds the hit list
            m_pressed = id;
            m_host.invalidate();
            fn(m_mouse);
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
            if (x) *x = h.r.x + h.r.w * 0.5f;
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
        if (hot(oid)) m_c->fillRoundRect(pill, 3, T(C::controlRaised));
        text("»", {x, 4, 22, 18}, 15, hot(oid) ? C::white : C::text);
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
        const std::string r = m_host.popupMenu(items, pill.x, S::menuBar - 1, i);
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
    if (auto* n = sub("New")) n->items = {row("Project…", "Project…", "Ctrl+Alt+N"), row("Sequence…", "Sequence…", "Ctrl+N")};
    if (auto* r = sub("Open Recent")) {
        r->items.clear();
        for (const auto& p : recent()) r->items.push_back(row(u8name(p, true), "open:" + p));
    }
    if (auto* e = sub("Export")) e->items = {row("Media…", "Media…", "Ctrl+M")};
    // Graphics and Titles > New Layer and Sequence > Captions: the layers the Text generator makes.
    if (auto* l = sub("New Layer")) l->items = {row("Text", "layer:text", "Ctrl+T")};
    // Help: the Draft Space account (sign-in; the boards' Help menu has no row for it)
    if (index == int(m_menus.menuBar.size()) - 1) {
        draftui::MenuItem sep;
        sep.separator = true;
        items.push_back(sep);
        if (m_account.payload.empty()) items.push_back(row("Sign In…", "account:sign-in"));
        else items.push_back(row("Sign Out (" + m_account.email + ")", "account:sign-out"));
    }
    if (auto* c = sub("Captions")) c->items = {row("Add Caption", "layer:caption")};
    if (auto* p = sub("Preferences")) {
        p->items.clear();
        for (const char* page : {"General", "Appearance", "Audio", "Audio Hardware", "Auto Save", "Capture", "Collaboration", "Graphics",
                                 "Labels", "Media", "Media Cache", "Memory", "Playback", "Timeline", "Trim", "Transcription"})
            p->items.push_back(row(std::string(page) + "…", std::string("prefs:") + page));
    }
    if (auto* q = sub("Playback Resolution"))
        q->items = {row("Full", "quality:1"), row("1/2", "quality:0.5"), row("1/4", "quality:0.25")};
    if (auto* l = sub("Label")) {
        // The label colours of the clip context menu (board ContextMenus), for the selected Project items.
        if (const Menu* clipMenu = m_menus.contextMenu("CLIP IN TIMELINE"))
            for (const auto& it : clipMenu->items)
                if (it.label == "Label") {
                    l->items = it.items;
                    for (std::size_t k = 0; k < l->items.size(); ++k) l->items[k].command = "label:" + std::to_string(k + 1);
                }
    }
    if (auto* w = sub("Workspaces")) {
        w->items.clear();
        const Json r = Json::parse(qd_bridge_call(nullptr, R"({"id":1,"method":"workspace.presets","params":{"app":"effect"}})", ""))
                           .value()
                           .at("result");
        if (r.isArray())
            for (const auto& n : r.asArray()) w->items.push_back(row(n.asString(), "workspace:" + n.asString()));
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
            if (it.label == "Replace With Clip")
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
            }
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
        text(mode, {x, y0 + 12, tw + 2, 15}, 13, active || hot(id) ? C::textStrong : C::textMuted, active ? 600 : 400);
        if (active) m_c->fillRect({x - 3, y0 + 36, tw + 6, 2}, T(C::accent));
        auto& ht = hit({x - 8, y0 + 4, tw + 16, 32}, id);
        ht.down = [this, key](const Mouse&) {
            m_mode = key;
            m_editId.clear();
            m_editText = nullptr;
        };
        x += tw + 20;
    }
    // Right: notifications, comments, export, search (36 apart), a divider, the workspaces and their menu.
    const char* icons[] = {"bell", "review", "export", "search"};
    float ix = w - 30;
    for (const char* ic : icons) {
        const std::string id = std::string("hdr:") + ic;
        std::function<void()> act;
        if (std::string_view(ic) == "export") act = [this] { m_mode = "export"; };
        iconButton(id, ic, {ix - 6, y0 + 6, 28, 28}, 16, C::text, act);
        ix -= 36;
    }
    m_c->fillRect({ix + 15, y0 + 12, 1, 16}, T(C::divider));
    float wx = ix - 8;
    iconButton("hdr:workspaces", "chevron-down", {wx - 14, y0 + 8, 24, 24}, 12, C::text, [this, wx, y0] {
        std::vector<MenuItem> items = barItems(7);
        for (auto& it : items)
            if (it.label == "Workspaces") {
                command(menu(it.items, wx - 120, y0 + 34));
                return;
            }
    });
    wx -= 30;
    const char* spaces[] = {"Captions and Graphics", "Audio", "Color", "Editing"};
    for (const char* s : spaces) {
        const float tw = measure(s, 12);
        const float tx = wx - tw;
        const bool active = m_workspaceName == s;
        const std::string id = std::string("ws:") + s;
        if (active) m_c->fillRoundRect({tx - 8, y0 + 8, tw + 16, 24}, 4, T(C::control));
        text(s, {tx, y0 + 13, tw + 2, 14}, 12, active || hot(id) ? C::textStrong : C::textMuted);
        auto& ht = hit({tx - 8, y0 + 8, tw + 16, 24}, id);
        ht.down = [this, name = std::string(s)](const Mouse&) { switchWorkspace(name); };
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
namespace {
// A colour at a fraction of its own alpha, for a card that is on its way out. The theme is applied first, so a palette
// colour still resolves in the light theme before it is faded.
Color fadeColor(Color c, float a) {
    const float al = std::clamp(float(c.a()) * std::clamp(a, 0.0f, 1.0f), 0.0f, 255.0f);
    return {(c.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(std::lround(al))};
}
}  // namespace

void Editor::paintHome(float w, float h) {
    const float top = menuBarShown() ? S::menuBar : 0.0f;  // no strip above Home, so the screen starts at the top
    // Sidebar 220 wide.
    m_c->fillRect({0, top, 220, h - top}, T(C::bar));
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
    // Motion: a card that is put away fades out over the first half of 160 ms and then collapses over the second half,
    // and the cards under it move up by the height it has left, so the gap closes rather than jumps. When the last card
    // is the one leaving, the column's own width comes off on the same 160 ms and the table grows into it, because the
    // table's right edge is worked out from the width the column currently has. Nothing here bounces or overshoots, and
    // with reduced motion every one of these is finished on the first frame. A window too narrow for the column drops it
    // at once: there is no card leaving in that case, and a 160 ms slide would be motion with nothing to explain.
    const bool newsFits = (w - 360 - 32 - 252) >= 520;
    const auto closeFor = std::chrono::milliseconds(static_cast<int>(motion::closeMs));
    float newsColumnW = 360.0f;
    if (!(newsFits && homeNewsColumnShown())) {
        float left = 1.0f;  // how much of the last card is still standing
        for (const auto& c : m_newsClosing) left = std::min(left, progress(c.second.start + closeFor, motion::closeMs));
        newsColumnW = 360.0f * (1.0f - easeOut(left));
    }
    const float rx = w - newsColumnW;
    if (newsColumnW > 0.5f) {
        const float a = std::clamp(newsColumnW / 360.0f, 0.0f, 1.0f);
        m_c->fillRect({rx, top, newsColumnW, h - top}, fadeColor(T(rgb(0x161616)), a));
        m_c->fillRect({rx, top, 1, h - top}, fadeColor(T(C::barBorder), a));
        text("New in 2027", {rx + 25, top + 27, 200, 17}, 14, fadeColor(T(C::textStrong), a), 600);
    }
    struct News { const char* id; const char* title; const char* body; const char* icon; float h; };
    const News news[] = {{"object-mask", "Object mask", "Select a person or object with one click and track it through the shot.", "obj-mask", 76},
                         {"enhance-speech", "Enhance Speech", "Clean up dialogue right in the Properties panel, on this computer.", "voice-iso", 76},
                         {"text-based-editing", "Text-based editing", "Cut your video by editing its transcript.", "transcript", 59},
                         {"auto-reframe", "Auto Reframe", "Make 9:16 and 1:1 versions that follow the subject.", "reframe", 76}};
    float ny = top + 54;
    for (const auto& n : news) {
        if (!newsFits) break;
        const auto closing = m_newsClosing.find(n.id);
        if (closing == m_newsClosing.end() && newsDismissed(n.id)) continue;
        // How far this card's own leaving has come: it fades over the first 160 ms and collapses over the second.
        float alpha = 1.0f, left = 1.0f;
        if (closing != m_newsClosing.end()) {
            const auto start = closing->second.start;
            alpha = 1.0f - easeOut(progress(start, motion::closeMs));
            left = 1.0f - easeOut(progress(start + closeFor, motion::closeMs));
            if (progress(start + closeFor, motion::closeMs) >= 1.0f) m_newsClosing.erase(closing);
        }
        const float cardH = n.h * left;
        if (cardH > 0.5f) {
            const Rect card{rx + 25, ny, 311, cardH};
            m_c->fillRoundRect(card, 8, fadeColor(T(rgb(0x222222)), alpha));
            m_c->strokeRoundRect(card, 8, 1, fadeColor(T(C::panelRing), alpha));
            m_c->fillRoundRect({card.x + 12, card.y + 12, 32, 32}, 6, fadeColor(T(rgba(0xF0A34A26)), alpha));
            const Rect cardTitle{card.x + 54, card.y + 12, card.w - 100, 15};
            iconOnLabel(n.icon, card.x + 20, cardTitle, 16, fadeColor(T(C::accent), alpha));
            text(n.title, cardTitle, 13, fadeColor(T(C::textStrong), alpha), 600);
            TextStyle body;
            body.size = 12;
            body.color = fadeColor(T(C::textMuted), alpha);
            body.wrap = true;
            body.lineHeight = 15.5f;
            // In the Arabic interface this sentence has no Arabic on the board, so it is drawn as it is - and it is
            // longer than the Arabic the box was drawn for. It ends in an ellipsis rather than being cut mid-word at the
            // box's edge, so the picture says "there is more here" instead of showing half a letter.
            if (m_arabic) body.ellipsis = true;
            (void)m_c->text(m_arabic ? arabicShown(n.body) : std::string_view(n.body),
                            {card.x + 54, card.y + 31, card.w - 70, card.h - 36}, body);
            // The control the board already uses to close a panel tab: a bare 10 px glyph, muted, with no background.
            // Its hit area is 24 px so it can be hit, and it sits on the card's title line.
            if (closing == m_newsClosing.end()) {
                const std::string closeId = std::string("home:news:") + n.id;
                const Rect closeR{card.right() - 34, card.y + 8, 24, 24};
                icon("close", {closeR.x + 7, closeR.y + 7, 10, 10}, hot(closeId) ? C::text : fadeColor(T(C::textMuted), alpha));
                hit(closeR, closeId).down = [this, id = std::string(n.id)](const Mouse&) { dismissNews(id); };
            }
        }
        ny += cardH + 10;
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
    m_c->fillRoundRect(newR, 16, T(hot("home:new") ? rgb(0xF5B366) : C::accent));
    const Rect newLabel{newR.x + 36, newR.y + 8, nw - 40, 15};
    iconOnLabel("plus", newR.x + 16, newLabel, 14, C::onAccent);
    text("New project", newLabel, 13, C::onAccent, 600);
    hit(newR, "home:new").down = [this](const Mouse&) { openDialog("new-project"); };
    m_c->fillRoundRect(openR, 16, T(hot("home:open") ? C::controlRaised : C::control));
    text("Open project", {openR.x + 16, openR.y + 9, ow - 20, 15}, 13, C::textStrong);
    hit(openR, "home:open").down = [this](const Mouse&) { openDialog(); };
    // Recent: header row and the projects opened on this computer. Everything below the buttons moves down with them.
    text("Recent", {x0, top + 142, 200, 17}, 14, C::textStrong, 600);
    // The columns are the board's, measured for its 796 px column. A narrower window cannot hold them at those
    // offsets - "Last opened" was drawn at x0 + 522, which is inside the "New in 2027" column as soon as the window is
    // less than about 1300 px wide - so a column that does not fit is dropped rather than drawn over its neighbour.
    const float colW = x1 - x0;
    const bool showLast = colW >= 620, showSize = colW >= 420;
    text("Name", {x0 + 112, top + 186, 200, 14}, 11.5f, C::textFaint);
    if (showLast) text("Last opened", {x0 + 522, top + 186, 120, 14}, 11.5f, C::textFaint);
    if (showSize) text("Size", {x1 - 80, top + 186, 70, 14}, 11.5f, C::textFaint, 400, 2);
    const auto list = recent();
    float ry = top + 223;
    for (std::size_t i = 0; i < list.size() && ry + 60 < h; ++i) {
        const std::string& p = list[i];
        const auto fp = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(p.data()), p.size()));
        std::error_code ec;
        const bool exists = std::filesystem::exists(fp, ec);
        const Rect row{x0, ry, x1 - x0, 60};
        const std::string id = "recent:" + std::to_string(i);
        if (hot(id)) m_c->fillRoundRect(row, 6, T(C::control));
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
    if (id == "project") return shownText("Project: ") + m_projectName;
    if (id == "timeline") return m_seq ? m_seqName : shownText("Timeline: ") + shownText("(no sequences)");
    for (const auto& g : m_groups)
        for (std::size_t i = 0; i < g.panels.size(); ++i)
            if (g.panels[i] == id) return g.titles[i];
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
    for (const auto& g : m_groups) paintGroup(g);
    // Gaps: hovering shows an amber line, dragging resizes both neighbours, a double-click makes them equal.
    for (const auto& gap : m_gaps) {
        const Rect band = gap.horizontal ? Rect{gap.r.x - 1, gap.r.y, gap.r.w + 2, gap.r.h} : Rect{gap.r.x, gap.r.y - 1, gap.r.w, gap.r.h + 2};
        const std::string id = "gap:" + gap.split + ":" + std::to_string(gap.index);
        const bool active = hot(id) || (m_drag && m_pressed == id);
        if (active) {
            const Rect line = gap.horizontal ? Rect{gap.r.x + 1, gap.r.y, 2, gap.r.h} : Rect{gap.r.x, gap.r.y + 1, gap.r.w, 2};
            m_c->fillRect(line, T(C::accent));
            const float cx = gap.r.x + gap.r.w / 2, cy = gap.r.y + gap.r.h / 2;
            const float mx = gap.horizontal ? cx : std::clamp(m_mouse.x, gap.r.x + 9, gap.r.right() - 9);
            const float my = gap.horizontal ? std::clamp(m_mouse.y, gap.r.y + 9, gap.r.bottom() - 9) : cy;
            m_c->fillRoundRect({mx - 9, my - 9, 18, 18}, 9, T(C::accent));
            text(gap.horizontal ? "↔" : "↕", {mx - 9, my - 9, 18, 18}, 11, C::onAccent, 700, 1);
        }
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
    // A panel being dragged: where it would go (amber 25 % with a 1.5 px amber ring) and its tab under the pointer.
    if (m_dragging && !m_dragPanel.empty()) {
        if (m_dropPreview.w > 0) {
            m_c->fillRect(m_dropPreview, T(C::dropFill));
            m_c->strokeRect(m_dropPreview, 1.5f, T(C::accent));
        }
        const std::string t = panelTitle(m_dragPanel);
        const float tw = measure(t, 12);
        const Rect ghost{m_mouse.x + 12, m_mouse.y + 8, tw + 20, 24};
        m_c->fillRoundRect(ghost, 4, T(C::control));
        m_c->strokeRoundRect(ghost, 4, 1, T(C::accent));
        text(t, {ghost.x + 10, ghost.y, tw + 4, 24}, 12, C::textStrong);
    }
}

void Editor::paintGroup(const Group& g) {
    const Rect& r = g.r;
    const bool tools = g.panels.size() == 1 && (g.panels[0] == "tools" || g.panels[0] == "audio_meters");
    // Tools and Audio Meters are slim strips without tabs (board Main: #1B1B1B, radius 6).
    if (tools) {
        m_c->fillRoundRect(r, S::smallPanelRadius, T(C::bar));
        m_c->strokeRoundRect(r, S::smallPanelRadius, 1, T(C::panelRing));
        m_c->pushClip(r);
        paintPanel(g.panels[0], r);
        m_c->popClip();
        return;
    }
    m_c->fillRoundRect(r, S::panelRadius, T(C::panel));
    m_c->strokeRoundRect(r, S::panelRadius, 1, T(C::panelRing));
    // Tabs (C-Tabs): 12 px, 16 apart from 10; the active one #F2F2F2 with the ≡ menu and a 1 px amber underline.
    m_c->pushClip({r.x, r.y, r.w, S::tabRow});
    float x = r.x + S::tabX;
    bool overflow = false;
    std::vector<int> hidden;
    for (int i = 0; i < int(g.panels.size()); ++i) {
        const std::string& p = g.panels[std::size_t(i)];
        const std::string title = panelTitle(p);
        const bool active = i == g.active, isTimeline = p == "timeline";
        const float tw = std::min(measure(title, 12), r.w - 60);
        const float lead = isTimeline ? 16.f : 0.f;  // the sequence tab's close button (C-Tabs)
        const float need = lead + tw + (active ? 6 + S::tabMenuIcon : 0);
        if (overflow || x + need > r.right() - 34) {
            overflow = true;
            hidden.push_back(i);
            continue;
        }
        const std::string id = "tab:" + p;
        const Rect tabLabel{x + lead, r.y + S::tabTextY, tw + 1, 14};
        if (isTimeline) iconOnLabel("close", x, tabLabel, 10, C::textMuted);
        text(title, tabLabel, 12, active || hot(id) ? C::textStrong : C::textMuted);
        if (active) {
            m_c->fillRect({x, r.y + S::tabUnderlineY, lead + tw, 1}, T(C::accent));
            const Rect mr{x + lead + tw + 6, r.y + 8, S::tabMenuIcon, S::tabMenuIcon};
            iconOnLabel("menu", mr.x, tabLabel, S::tabMenuIcon, hot("tabmenu:" + p) ? C::textStrong : C::textMuted);
            auto& mh = hit({mr.x - 3, mr.y - 3, mr.w + 6, mr.h + 6}, "tabmenu:" + p);
            mh.down = [this, p, mr](const Mouse&) { panelMenu(p, mr.x, mr.bottom() + 4); };
        }
        auto& ht = hit({x - 4, r.y, lead + tw + 8, S::tabRow}, id);
        ht.down = [this, p](const Mouse& m) {
            m_focus = p;
            workspaceCall("workspace.activate", "\"panel\":\"" + p + "\"");
            m_dragPanel = p;
            m_dragging = false;
            m_dragX0 = m.x;
            m_dragY0 = m.y;
            startDrag(
                [this](const Mouse& mm) {
                    if (!m_dragging && std::hypot(mm.x - m_dragX0, mm.y - m_dragY0) < 4) return;
                    m_dragging = true;
                    const std::string req = "{\"id\":1,\"method\":\"workspace.dropTarget\",\"params\":{\"workspace\":" + m_workspace.dump(0) +
                                            ",\"x\":" + std::to_string(int(mm.x - m_area.x)) + ",\"y\":" + std::to_string(int(mm.y - m_area.y)) +
                                            ",\"width\":" + std::to_string(int(m_area.w)) + ",\"height\":" + std::to_string(int(m_area.h)) +
                                            ",\"gutter\":4}}";
                    auto r = Json::parse(qd_bridge_call(nullptr, req.c_str(), ""));
                    m_dropPreview = {};
                    m_dropZone.clear();
                    if (r && r.value().at("result").isObject()) {
                        const Json& t = r.value().at("result");
                        m_dropZone = t.at("zone").asString();
                        m_dropStack = t.at("stack").asString();
                        m_dropPreview = {m_area.x + float(t.at("x").asNumber()), m_area.y + float(t.at("y").asNumber()),
                                         float(t.at("w").asNumber()), float(t.at("h").asNumber())};
                    }
                },
                [this](const Mouse&) {
                    if (m_dragging && !m_dropZone.empty())
                        if (workspaceCall("workspace.dock", "\"panel\":\"" + m_dragPanel + "\",\"stack\":\"" + m_dropStack + "\",\"zone\":\"" +
                                                                m_dropZone + "\""))
                            saveWorkspace();
                    m_dragging = false;
                    m_dragPanel.clear();
                    m_dropPreview = {};
                },
                Cursor::Arrow);
        };
        ht.right = [this, p](const Mouse& m) { panelMenu(p, m.x, m.y); };
        x += lead + tw + (active ? 6 + S::tabMenuIcon : 0) + S::tabGap;
    }
    if (overflow) {
        const Rect o{r.right() - 30, r.y + 9, 24, 12};
        icon("chevron-right", {o.x, o.y, 12, 12}, C::textMuted);
        icon("chevron-right", {o.x + 7, o.y, 12, 12}, C::textMuted);
        auto& oh = hit({o.x - 4, r.y + 2, 32, 26}, "overflow:" + g.stack);
        oh.down = [this, g, hidden, o](const Mouse&) {
            std::vector<MenuItem> items;
            for (int i : hidden) {
                MenuItem it;
                it.label = panelTitle(g.panels[std::size_t(i)]);
                it.command = "activate:" + g.panels[std::size_t(i)];
                items.push_back(it);
            }
            const std::string c = menu(items, o.x, o.bottom() + 6);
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
    focusHit.down = [this, active](const Mouse&) { m_focus = active; };
    m_c->pushClip(body);
    paintPanel(active, body);
    m_c->popClip();
    // The focused group (keyboard goes here): a 1 px amber ring (C-Panel), drawn last so it is never covered.
    if (std::find(g.panels.begin(), g.panels.end(), m_focus) != g.panels.end())
        m_c->strokeRoundRect(r, S::panelRadius, 1, T(C::accent));
}

void Editor::panelMenu(const std::string& panel, float x, float y) {
    m_focus = panel;
    const Menu* m = m_menus.contextMenu("PANEL TAB");
    if (!m) return;
    std::vector<MenuItem> items = m->items;
    for (auto& it : items) {
        if (it.label == "Thumbnails" || it.label == "List" || it.label == "Font Size") it.enabled = panel == "project";
    }
    bind(items);
    for (auto& it : items) {
        if (it.label == "Thumbnails") { it.enabled = panel == "project"; it.checked = panel == "project" && !m_listView; }
        if (it.label == "List") { it.enabled = panel == "project"; it.checked = panel == "project" && m_listView; }
        if (it.label == "Close Panel" || it.label == "Close Other Panels in Group" || it.label == "Maximize Panel") it.enabled = true;
    }
    command(menu(items, x, y));
}

}  // namespace fd

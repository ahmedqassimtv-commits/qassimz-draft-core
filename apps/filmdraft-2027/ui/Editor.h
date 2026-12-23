#pragma once
// FilmDraft Pro 2027 - the program's interface, independent of the window system: it draws on a draftui::Canvas,
// takes pointer and keys in design px, and asks its Host (the Win32 shell) for what only the system can do (menus
// as windows, file dialogs, the cursor). The engine is reached through the C API only.
//
// Screens: Home (board "Home") and Edit (board "Main"): menu bar, header, then the workspace — the engine's docked
// panel groups (board "Docking") with their tabs, drag and drop, gaps and maximize — and the panels themselves.
#include <atomic>
#include <cstdint>
#include <deque>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "draftui/Board.h"
#include "Motion.h"
#include "draftui/Canvas.h"
#include "draftui/Menu.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace fd {

// A preference control is either wired to something that reads it, or it states why it cannot be used (PrefsPages.cpp).
// Empty means wired. prefWired is the same question the other way round, for the test that keeps it that way.
const char* prefWhyNot(const std::string& key);
// Arabic interface (Arabic.cpp): the boards' own strings, and whether a string needs the Arabic font.
std::string arabicShown(std::string_view en);
bool hasArabic(std::string_view s);
bool prefReadByCode(const std::string& key);
using draftui::Canvas;
using draftui::Color;
using draftui::Rect;

// The name of a playback resolution: the Program monitor, the Source monitor and the Reference Monitor show it the same
// way, and every resolution the engine can render is named rather than rounded to one of three (Panels.cpp).
const char* qualityLabel(float quality);

enum class Cursor { Arrow, Hand, SizeWE, SizeNS, Move, IBeam, Blade, No };

enum Mod : unsigned { ModShift = 1, ModCtrl = 2, ModAlt = 4 };

// Virtual keys (Windows' values).
enum Key : int {
    KeyBack = 0x08, KeyTab = 0x09, KeyEnter = 0x0D, KeyEscape = 0x1B, KeySpace = 0x20, KeyEnd = 0x23, KeyHome = 0x24,
    KeyLeft = 0x25, KeyUp = 0x26, KeyRight = 0x27, KeyDown = 0x28, KeyDelete = 0x2E, KeyF1 = 0x70,
    KeyPlus = 0xBB, KeyComma = 0xBC, KeyMinus = 0xBD, KeyPeriod = 0xBE, KeySlash = 0xBF, KeyBacktick = 0xC0,
    KeySemicolon = 0xBA, KeyQuote = 0xDE, KeyBackslash = 0xDC, KeyBracketL = 0xDB, KeyBracketR = 0xDD,
};

struct FileType {
    std::string name, pattern;  // "FilmDraft Pro project", "*.fdproj"
};

struct HttpReply {
    int status = 0;          // 0: the request did not reach the server
    std::string body, error;
};

// The program's own trace for a scripted run (FILMDRAFT_SCRIPT_TRACE): one line per step, opened and closed each time,
// so a run that hangs leaves the step it stopped in. Used by the script's steps and by the calls a click reaches.
void scriptTrace(const char* fmt, ...);

class Host {
public:
    virtual ~Host() = default;
    // Sign-in (AccountUi.cpp): HTTPS to the account server, secrets kept for this Windows user (DPAPI), the browser.
    virtual HttpReply http(const std::string& method, const std::string& url, const std::string& body, const std::string& auth) {
        (void)method, (void)url, (void)body, (void)auth;
        return {0, {}, "no network here"};
    }
    virtual std::string protect(const std::string& plain) { return plain; }
    virtual std::string unprotect(const std::string& sealed) { return sealed; }
    virtual void openUrl(const std::string& url) { (void)url; }
    virtual void invalidate() = 0;
    // Paints the window now, before returning, and says whether it did. The regions a click uses are the ones the
    // last paint registered, and a check script changes what is drawn between its own steps, so the click step asks
    // for a fresh frame. False where there is no window to paint (the tests).
    virtual bool paintNow() { return false; }
    // A menu as a popup at window point (x, y) (design px); returns the chosen command, "" when dismissed.
    // `barIndex` >= 0: a menu-bar menu (the host lets the pointer slide to the other titles: "\x01<i>").
    virtual std::string popupMenu(const std::vector<draftui::MenuItem>& items, float x, float y, int barIndex) = 0;
    virtual void setCursor(Cursor c) = 0;
    virtual void capture(bool on) = 0;
    virtual std::vector<std::string> openFiles(const std::string& title, const std::vector<FileType>& types, bool many) = 0;
    virtual std::string saveFile(const std::string& title, const std::vector<FileType>& types, const std::string& ext,
                                 const std::string& name) = 0;
    // 0 = first button (OK / Yes), 1 = second (No), 2 = Cancel. `labels` names them (Yes, No, Cancel order).
    virtual int ask(const std::string& title, const std::string& text, int buttons /* 1 OK, 2 Yes No, 3 Yes No Cancel */,
                    const std::vector<std::string>& labels = {}) = 0;
    virtual void about() = 0;                        // board "About"
    virtual void post(std::function<void()> fn) = 0; // runs fn on the interface thread
    virtual void quit() = 0;
    virtual void reveal(const std::string& path) = 0;  // shows the file in Explorer
    virtual std::string settingsDir() = 0;            // %LOCALAPPDATA%/FilmDraft Pro (UTF-8)
    // Where unsaved work is kept for crash recovery (one folder per process; the engine opens it once).
    virtual std::string recoveryDir() { return settingsDir() + "/Recovery"; }
    virtual std::string chooseFolder(const std::string& title, const std::string& start) = 0;
    virtual std::string documentsDir() = 0;
};

struct Paths {
    std::string fonts, icons, menus, boards, tokens;
};

struct Mouse {
    float x = 0, y = 0;
    unsigned mods = 0;
};

class Editor {
public:
    Editor(Host& host, Paths paths);
    ~Editor();
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    bool load(std::string& error);  // menus, tokens, workspace, recent projects
    void setTheme(const std::string& name);
    // Appearance > Accent colour: the boards' amber (#F0A34A, the default) or the token blue. A list, so a third
    // colour is one entry, and it is the theme's mapping that applies it - no call site knows which one is chosen.
    struct AccentChoice {
        const char* label;
        const char* id;
    };
    static const std::vector<AccentChoice>& accentChoices();
    // Home's "New in 2027" column: the owner asked for each card to be dismissible on its own, for the dismissal
    // to survive a restart, and for the column to go - with the Recent table taking its width - when the last card
    // is dismissed. The board draws no close control on these cards, so the control is the one the board already
    // uses to close a panel tab: a bare 10 px close glyph in the muted colour, with no background of its own.
    bool newsDismissed(const std::string& id) const { return m_dismissedNews.count(id) != 0; }
    void dismissNews(const std::string& id);
    bool homeNewsColumnShown() const;

    // The colour a board colour becomes under the current theme: what the test reads to prove a theme really changed
    // the colours rather than only the stored name.
    Color themeColor(Color board) const { return T(board); }
    const std::string& theme() const { return m_theme; }

    // screens and projects
    bool newProject();
    // The device run's check (FILMDRAFT_SCRIPT): steps project.create {name, location}, media.import {files},
    // media.newBin, sequence.fromMedia, project.save. Returns "" or what failed.
    std::string runCheckScript(const std::string& stepsJson);
    // The acceptance run's own steps (see AcceptanceScript.cpp): std::nullopt when the step is not one of them, an
    // empty string when it ran, otherwise what failed.
    std::optional<std::string> runAcceptanceStep(const std::string& name, const qd::Json& prm);
    // The effects sweep (EffectsSweep.cpp): every effect in the catalog added to a clip and read back.
    std::optional<std::string> runEffectsSweep(const qd::Json& prm);
    std::optional<std::string> runEffectsProbe(const qd::Json& prm);
    bool openProject(const std::string& path);
    bool canClose();  // asks to save changes
    void dropFiles(const std::vector<std::string>& paths, float x, float y);

    // drawing and input (design px)
    void paint(Canvas& c, float width, float height);
    void mouseDown(float x, float y, int button /* 0 left, 1 right */, bool dbl, unsigned mods);
    void mouseMove(float x, float y, unsigned mods, bool leftDown);
    void mouseUp(float x, float y, int button);
    void mouseLeave();
    void wheel(float x, float y, float notches, unsigned mods);
    bool key(int vk, unsigned mods);
    void tick();  // ~60 Hz: playback, meters
    // A typed character (UTF-32) for the text field being edited; false when no field takes it.
    bool character(std::uint32_t cp);
    void command(const std::string& cmd);

    // Export progress / end, thumbnails ready (posted from worker threads through Host::post).
    bool exporting() const { return m_exporting; }
    bool rendering() const { return m_rendering; }  // the preview render on its worker
    // The same render call on this thread, for the suite: the worker is a wrapper around it, and a test that
    // waited on a thread would be testing the scheduler as much as the render.
    void renderNowForTests(double from, double to) {
        if (!m_project || to <= from) return;
        (void)qd_render_previews(m_project, m_seq, from, to, 0, nullptr, nullptr);
    }

    // The rows of a menu-bar menu (0 File .. 8 Help) as they are shown: the board's rows, bound to commands,
    // enabled and checked from the program's state.
    std::vector<draftui::MenuItem> barItems(int index);
    // The docked groups as laid out by the last paint (stack path, rectangle in design px, panels).
    struct GroupInfo {
        std::string stack;
        Rect r;
        std::vector<std::string> panels;
    };
    std::vector<GroupInfo> groups() const;
    bool home() const { return m_home; }
    // The menu-bar title under (x, y) (design px), or -1: the host slides an open menu to it.
    int barTitleAt(float x, float y) const;
    // Whether a menu bar title exists right now: on Home (no project) only File, View, Window and Help do.
    bool menuBarShown() const;
    bool barTitleShown(int index) const;
    const std::string& projectName() const { return m_projectName; }
    // First run (board FirstRun): shown once, before Home, until it is finished (tests drive it directly).
    bool firstRunShown() const { return m_firstRun; }
    void firstRunChoose(int i) { m_firstRunWorkspace = i; }
    void firstRunFinish(bool skip) { finishFirstRun(skip); }
    // The Project panel as the tests see it (board ProjectList): one line per row,
    // "depth|bin|name|frameRate|mediaStart|mediaDuration|videoInfo|codec", and the header that was clicked.
    std::vector<std::string> projectListRows();
    void projectSort(int column, bool up) { m_sortColumn = column; m_sortUp = up; }
    void projectSearch(const std::string& q) { m_search = q; }
    std::string dialogOpen() const { return m_dialog ? m_dialog->kind : std::string(); }
    std::vector<std::string> textLayerTexts();
    bool trimModeOn() const { return m_trim.active; }  // tests
    qd_project* projectForTests() const { return m_project; }
    // Hooks for the tests: the same entry points the mouse uses, without a window.
    void importFilesForTests(const std::vector<std::string>& paths) { importFiles(paths); }
    // The Properties panel's empty state, as the painter and the tests both see it. The sentence gets the room its own
    // font needs: a panel too narrow for one line wraps it, and no line ends in "...". It used to be one ellipsised
    // line, which at the narrowest window read "Select a clip in the Timeline to see its prop...".
    struct EmptyState {
        float size = 12;
        float lineHeight = 16;
        bool wrap = true;
        bool ellipsis = false;
    };
    EmptyState propertiesEmptyStyle() const { return {}; }
    // The import a person actually takes: the checker first, then the files it accepted. Every wait happens on a
    // thread of its own, so the window keeps painting while a file is checked.
    void importThroughCheckerForTests(const std::vector<std::string>& paths) { checkThenImportAndWait(paths); }
    // The interface's own entry point, without the script's wait: what pressing Import calls.
    void importThroughCheckerNoWaitForTests(const std::vector<std::string>& paths) { checkThenImport(paths); }
    int sandboxStateForTests() const { return m_sandboxState; }
    bool sandboxBusyForTests() const { return m_sandboxBusy; }
    std::vector<std::string> mediaPathsForTests() const {
        std::vector<std::string> o;
        for (const auto& m : m_media) o.push_back(m.path);
        return o;
    }
    void openInSourceForTests(int i) { openInSource(i); }
    void applyRenderBackend();  // the Graphics page's renderer choice, to the engine
    // The centre of a control as the last paint laid it out (design px): the picture hook clicks a control to open it.
    bool controlPoint(const std::string& id, float* x, float* y) const;
    // Press a control the way the mouse does - by running the handler the last paint registered for it - so a picture can
    // show what it opens without depending on where the control happens to be on screen.
    bool pressControl(const std::string& id);
    qd_id sequenceForTests() const { return m_seq; }
    void refreshForTests() { refresh(); }
    // A Slip or Slide drag of `delta` seconds on a clip, through the same path the mouse takes.
    const std::string& toolForTests() const { return m_tool; }
    // What the pressed look would be drawn on: empty when the press is not on a control.
    const std::string& pressedForTests() const { return m_pressed; }
    // The top-most hit at a point after the last paint, so a test can press a real spot rather than a name it guessed.
    bool hitAtForTests(float x, float y, std::string* id, bool* container) const {
        for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
            if (x < it->r.x || y < it->r.y || x >= it->r.right() || y >= it->r.bottom()) continue;
            if (id) *id = it->id;
            if (container) *container = it->container;
            return true;
        }
        return false;
    }
    // A point inside the largest panel container with nothing drawn on top of it: the spot an owner's press on empty
    // panel space lands. Chosen from the interface that was actually drawn, not from a coordinate someone guessed, so a
    // layout change moves the press with the panels instead of leaving it pointing at nothing. The centre is not enough:
    // a panel's centre usually has a clip or a control on it, so the container is walked on a coarse grid until a point
    // is found where the container itself is what the pointer is over.
    // Every hit the last paint registered, for a check that has to know what is on screen rather than guess.
    const auto& hitsForTests() const { return m_hits; }
    bool emptyPanelPointForTests(float* px, float* py) const {
        // Every container, largest first, and inside each one the first point where the container itself is what the
        // pointer is over. The largest container alone is not enough: on a real workspace it is the timeline, whose whole
        // face is covered by its own clip area, so the search has to be able to move on to the next panel.
        std::vector<const Hit*> containers;
        for (const auto& h : m_hits)
            if (h.container) containers.push_back(&h);
        std::sort(containers.begin(), containers.end(), [](const Hit* a, const Hit* b) {
            return (a->r.right() - a->r.x) * (a->r.bottom() - a->r.y) > (b->r.right() - b->r.x) * (b->r.bottom() - b->r.y);
        });
        for (const Hit* c : containers) {
            const float inset = 6;
            const float x0 = c->r.x + inset, x1 = c->r.right() - inset;
            const float y0 = c->r.y + inset, y1 = c->r.bottom() - inset;
            if (x1 <= x0 || y1 <= y0) continue;
            for (int j = 1; j <= 11; ++j) {
                for (int i = 1; i <= 11; ++i) {
                    const float cx = x0 + (x1 - x0) * float(i) / 12.0f;
                    const float cy = y0 + (y1 - y0) * float(j) / 12.0f;
                    std::string top;
                    bool cont = false;
                    if (!hitAtForTests(cx, cy, &top, &cont)) continue;
                    if (!cont || top != c->id) continue;
                    if (px) *px = cx;
                    if (py) *py = cy;
                    return true;
                }
            }
        }
        return false;
    }
    // The rectangle of the top-most hit at a point. A picture check uses it to say the pressed look stayed inside the
    // control the press landed on, instead of somewhere else on the same screen.
    bool hitRectAtForTests(float x, float y, float* rx, float* ry, float* rw, float* rh) const {
        for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
            if (x < it->r.x || y < it->r.y || x >= it->r.right() || y >= it->r.bottom()) continue;
            if (rx) *rx = it->r.x;
            if (ry) *ry = it->r.y;
            if (rw) *rw = it->r.right() - it->r.x;
            if (rh) *rh = it->r.bottom() - it->r.y;
            return true;
        }
        return false;
    }
    bool toolDragForTests(const std::string& tool, qd_id clip, double delta) {
        m_tool = tool;
        return toolDragClip(clip, delta);
    }
    void reloadPrefsForTests() { loadPrefs(); }
    // Appearance > Accent colour, as the tests see it: the list, the id the mapping takes, and the colour the accent
    // token actually comes out as.
    std::vector<std::string> accentChoicesForTests() const {
        std::vector<std::string> o;
        for (const auto& c : accentChoices()) o.push_back(c.label);
        return o;
    }
    std::string accentIdForTests() const { return accentId(); }
    Color accentColorForTests() const;  // the accent token as the theme maps it, which is the whole point
    void setAccentForTests(const std::string& label) {
        m_prefs[prefKey("Appearance", "Accent colour")] = label;
        applyAccent();
    }
    std::vector<std::string> interfaceFontChoicesForTests() const { return interfaceFontChoices(); }
    // Opens a panel the way the Window menu does, by its id (the menu supplies the placement hint a bare
    // workspace.open does not). Returns false when no menu row names that panel.
    bool openPanelById(const std::string& id);
    std::pair<int, int> trimShiftForTests() const { return {m_trim.shiftOut, m_trim.shiftIn}; }
    void trimForTests(int frames, int side) { trimBy(frames, side); }
    const auto& referenceForTests() const { return m_ref; }
    const auto& markersForTests() const { return m_markers; }
    bool enabledForTests(const std::string& cmd) const { return enabled(cmd); }
    std::string disabledReasonForTests(const std::string& cmd) const { return disabledReason(cmd); }
    bool clipboardFilledForTests() const { return m_attrClip.filled; }
    qd_id clipboardClipForTests() const { return m_attrClip.clip; }
    qd_id clipboardSequenceForTests() const { return m_attrClip.sequence; }
    float qualityForTests() const { return m_quality; }
    std::size_t clipCountForTests() const { return m_clips.size(); }
    bool clipEnabledForTests(qd_id clip) const {
        for (const auto& c : m_clips)
            if (c.id == clip) return c.enabled;
        return false;
    }
    void seekForTests(double t) { seek(t); }
    bool openInSourceForTests(const std::string& path) {
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (m_media[i].path == path) { openInSource(int(i)); return true; }
        return false;
    }
    void sourceSeekForTests(double t) { sourceSeek(t); }
    void setInOutForTests(double in, double out) { m_in = in; m_out = out; }
    const std::string& selectedMarkerForTests() const { return m_selectedMarker; }
    bool multicamOn() const { return m_multicam.on; }
    void selectForTests(std::set<qd_id> clips) { m_selected = std::move(clips); }
    // Click on an empty stretch of a track, as the mouse does: selects the gap there if there is one.
    bool selectGapForTests(qd_id track, double at) { return selectGap(track, at); }
    bool gapSelectedForTests() const { return m_gap.track != 0; }
    bool selectMediaForTests(const std::string& path) {
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (m_media[i].path == path) { m_selectedMedia = int(i); return true; }
        return false;
    }
    std::map<std::string, std::string>* dialogTextForTests() { return m_dialog ? &m_dialog->text : nullptr; }
    std::map<std::string, int>* dialogChoiceForTests() { return m_dialog ? &m_dialog->choice : nullptr; }
    std::map<std::string, bool>* dialogFlagsForTests() { return m_dialog ? &m_dialog->flag : nullptr; }
    bool acceptClipDialogForTests() { return acceptClipDialog(); }
    std::size_t linkRowsForTests() const { return m_link.rows.size(); }
    std::size_t recoverVersionsForTests() const { return m_recover.size(); }
    void openCrashRecoveryForTests(const qd::Json& left) { openCrashRecovery(left); }
    bool snapshotForTests() {
        m_snapshotDue = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        const long long before = m_changesInSnapshot;
        keepRecoveryCopy();
        return m_changesInSnapshot != before;
    }
    const std::string& recoveryKeyForTests() const { return m_recoveryKey; }
    void editedForTests() { edited(); }
    void setLinkRowForTests(const std::string& name, const std::string& path) {
        m_link = LinkState{};
        m_link.rows.push_back({name, path, false, {}});
        Dialog d;
        d.kind = "link-media";
        d.flag["name"] = d.flag["ext"] = d.flag["auto"] = true;
        m_dialog = d;
    }
    bool relinkForTests(std::size_t row, const std::string& file) { return relinkRow(row, file); }
    std::string linkMatchForTests(const std::string& dir, const std::string& path) const { return linkMatch(dir, path); }
    std::vector<std::string> barForTests(bool program) { return monitorBar(program); }
    bool buttonEditorOpen() const { return m_btnEdit.open; }
    void openButtonEditorForTests(bool program) { openButtonEditor(program); }
    void dragButtonForTests(const std::string& cmd, int fromBar, float x, float y) {
        m_btnEdit.dragging = cmd;
        m_btnEdit.dragFromBar = fromBar;
        dropMonitorButton(x, y);
    }
    std::pair<draftui::Rect, std::vector<float>> barGeometryForTests() const { return {m_btnEdit.barRect, m_btnEdit.barCentres}; }
    void closeButtonEditorForTests(bool keep) { closeButtonEditor(keep); }
    int activeAngleForTests() const { return activeAngle(); }
    // ---- right to left (boards RTL-Home, RTL-Main, RTL-Rules). Arabic strings and the mirrored layout are two
    // switches, as they are on the boards: Preferences › Appearance has Interface language and Right-to-left panel
    // layout separately.
    bool arabicUi() const { return m_arabic; }
    // A piece of a composed label - a panel title, the reference line - in the interface language. Text built by
    // joining pieces cannot match a whole-string entry in the table, so each piece goes through here before it is
    // joined.
    std::string shownText(std::string_view s) const { return m_arabic ? arabicShown(s) : std::string(s); }
    bool rtlLayout() const { return m_rtl; }
    // What a string is drawn as, by the same rule text() uses.
    std::string shownForTests(std::string_view s) const { return m_arabic ? arabicShown(s) : std::string(s); }
    double positionForTests() const { return m_position; }
    // The Title tool's own writes, for the tests (a handle drag needs a painted window; these are what it calls)
    void titleMoveForTests(double dx, double dy) { moveTitleGroup(m_title, dx, dy); }
    void titleScaleForTests(double k) {
        scaleTitleGroup(m_title, m_title.plateX + m_title.plateW / 2, m_title.plateY + m_title.plateH / 2, k);
    }
    void titleSetWidthForTests(double w) { setTitleWidth(w); }
    double titleNumForTests(const char* key) const;  // the name line's own values, from the engine
    std::vector<double> titlePlateForTests() const;  // the plate: x, y, w, h
    qd_id titleClipForTests() const { return m_titleClip; }
    int titleToolForTests() const { return m_titleTool; }
    std::string titleDumpForTests() const;
    // Sign-in: the release build opens only signed in (QD_REQUIRE_SIGN_IN); tests set it.
    void requireSignIn(bool on) { m_requireSignIn = on; updateGate(); }
    int accountGate() const { return m_gate; }
    bool signInShown() const { return m_requireSignIn && m_gate != 0; }
    void startAccount();  // at launch: the stored session, checked; checks in with the server when it is time
    std::string signInWith(const std::string& email, const std::string& password) {  // tests
        m_signInEmail = email;
        m_signInPassword = password;
        signIn();
        return m_signInError;
    }
    const qd::Json* effectSpec(const std::string& type) { return fxSpec(type); }  // tests: the effect's board
    std::string fxDescription(const std::string& type) {  // tests
        const qd::Json* s = fxSpec(type);
        return s ? s->at("description").asString() : std::string();
    }
    std::vector<std::string> paletteLabels(const std::string& q) {  // what the command palette finds (tests)
        std::vector<std::string> out;
        for (const auto& p : paletteItems(q)) out.push_back(p.section + ":" + p.label);
        return out;
    }
    std::vector<std::string> eventTitles() const {  // the Events panel, newest first (tests)
        std::vector<std::string> out;
        for (const auto& e : m_events) out.push_back(e.title);
        return out;
    }
    // The controls a Preferences page board makes, as "kind:label" (tests).
    std::vector<std::string> prefsPageControls(const std::string& page);
    const char* prefPageWhy(const std::string& page);  // "" when the page can change something (Dialogs.cpp)  // the sequence's text layers' words, in time order (tests)
    std::pair<int, int> sequenceSize() const { return {m_seqW, m_seqH}; }

private:
    friend struct Ui;
    struct Hit {
        Rect r;
        std::string id;
        // A container is a hit that covers an area so presses inside it reach the panel (its background, its group
        // body) - not a control. A container never takes the pressed look: the wash belongs to the control under the
        // pointer, and a container's rectangle is the whole panel or the whole group.
        bool container = false;
        Cursor cursor = Cursor::Arrow;
        std::function<void(const Mouse&)> down, dbl, right;
        std::function<void(float notches, unsigned mods)> wheel;
        // Tooltip (board Tooltips): title, keys, a line of description, why it is disabled (amber)
        std::string tip, tipKeys, tipBody, tipWhy;
    };
    struct Drag {
        std::function<void(const Mouse&)> move;
        std::function<void(const Mouse&)> up;
        Cursor cursor = Cursor::Arrow;
    };
    struct Group {
        std::string stack;
        Rect r;
        std::vector<std::string> panels, titles;
        int active = 0;
    };
    struct GapView {
        std::string split;
        int index = 0;
        bool horizontal = true;
        Rect r;
    };
    struct TrackView {
        qd_id id = 0;
        std::string label;
        bool video = true, muted = false, locked = false, solo = false, target = false;
        double volumeDb = 0, pan = 0;  // Audio Track Mixer
        float y = 0, h = 0;  // in the timeline's track area
    };
    struct ClipView {
        qd_id id = 0;
        std::string name, kind;
        double start = 0, duration = 0, sourceIn = 0;
        std::string media;
        std::size_t track = 0;
        bool fx = false;
        bool enabled = true;
        double speed = 1;                      // board ClipTypes: "[150 %]", "[-100 %]" when reversed
        bool reverse = false, remapped = false;
    };
    struct MediaView {
        qd_id id = 0;
        std::string name, path;
        double duration = 0;
        bool hasVideo = false, hasAudio = false, online = true, still = false;
        int label = 0;
        // board ProjectList's columns, as qd_panel_json reports them (no extra probing)
        qd_id bin = 0;
        double fps = 0;
        int width = 0, height = 0, sampleRate = 0;
        std::string videoCodec, audioCodec;
    };
    struct BinView {
        qd_id id = 0, parent = 0;
        std::string name;
    };
    // One row of the Project panel's list view (board ProjectList): a bin, or an item with its six columns.
    struct ProjectRow {
        int depth = 0;
        bool bin = false;
        qd_id id = 0;
        int item = -1;  // index into m_media
        std::string name, rate, start, duration, video, codec;
        bool offline = false;
        double rateNum = 0, seconds = 0;
        long long pixels = 0;
    };
    struct Thumb {
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
        bool asked = false;
    };
    struct SourceMonitor {
        std::string path, name;
        double duration = 0, position = 0, in = -1, out = -1, fps = 25;
        qd_project* project = nullptr;
        qd_id seq = 0;
        qd_playback* pb = nullptr;
        std::vector<std::uint8_t> frame;
        int w = 0, h = 0;
        long long index = -2;
        bool hasVideo = false, hasAudio = false;
        bool offline = false;  // the project's media is not on this computer (board States: Media Offline)
    };

    void applyLanguage();  // reads the two switches from the preferences; paint() calls it every frame

    // ---- drawing helpers (Ui.cpp)
    Color T(Color c) const;
    // The colour of the window's own gap between panels. Not run through T(): the theme map moves a colour to the same
    // step of the other ramp, and there is no step below the darkest one, so a near-black gap would come out white on the
    // light theme. The relationship is what has to hold - the gap darker than the panel and darker than a picture's
    // margin - and each theme gets the value that gives it.
    Color gutter() const;
    void text(std::string_view s, const Rect& r, float size, Color c, int weight = 400, int align = 0, bool mono = false);
    float measure(std::string_view s, float size, int weight = 400, bool mono = false);
    void icon(std::string_view name, const Rect& r, Color c);
    // An icon drawn beside a label is centred on the label's ink, never on the row or the button it sits in: the
    // label's ink is centred in its own text box (Canvas::text), so the label's centre is that box's centre, and the
    // icon is placed on that same line. One rule, one place - every control that draws a mark beside a label uses it.
    void iconOnLabel(std::string_view name, float x, const Rect& labelBox, float size, Color c);
    bool hot(const std::string& id) const { return m_hover == id; }
    Hit& hit(const Rect& r, std::string id, Cursor cursor = Cursor::Arrow);
    bool iconButton(const std::string& id, std::string_view iconName, const Rect& r, float iconSize, Color c,
                    std::function<void()> action, bool on = false, Color onFill = {0});
    void dropdown(const std::string& id, const Rect& r, std::string_view label, std::function<void()> open);
    void startDrag(std::function<void(const Mouse&)> move, std::function<void(const Mouse&)> up, Cursor cursor);
    std::string menu(const std::vector<draftui::MenuItem>& items, float x, float y);

    // ---- frame (Frame.cpp)
    void paintHome(float w, float h);
    // FirstRun.cpp: the one step of board FirstRun that is drawn (Workspace), and the end of it.
    void paintFirstRun(float w, float h);
    void finishFirstRun(bool skipped);
    bool m_firstRun = false;
    int m_firstRunWorkspace = 0;
    bool m_firstRunTips = true;
    std::shared_ptr<draftui::Board> m_firstRunBoard;
    void paintMenuBar(float w);
    void paintHeader(float w);
    void paintWorkspace(const Rect& area);
    void paintGroup(const Group& g);
    void openBarMenu(int index);
    void bind(std::vector<draftui::MenuItem>& items);
    bool enabled(const std::string& cmd) const;
    // Why a command cannot run, in the words the interface shows (empty when it can). Every row the menus disable
    // carries one: a disabled row that says nothing is a row the user cannot act on or understand.
    std::string disabledReason(const std::string& cmd) const;
    bool checked(const std::string& cmd) const;
    void panelMenu(const std::string& panel, float x, float y);
    void relayout();
    void saveWorkspace();
    bool workspaceCall(const std::string& method, const std::string& extra);
    void switchWorkspace(const std::string& name);

    // ---- panels (Panels.cpp)
    void paintPanel(const std::string& id, const Rect& body);
    // Color and Audio workspaces (ColorAudio.cpp)
    void paintLumetri(const Rect& b);
    void paintScopes(const Rect& b);
    void paintAudioMixer(const Rect& b);
    void paintEssentialSound(const Rect& b);
    // Captions and Graphics workspace (Graphics.cpp)
    struct TextLayer {
        qd_id clip = 0, node = 0;
        double start = 0, duration = 0;
        std::string text, track;
    };
    std::vector<TextLayer> textLayers();
    void paintTextPanel(const Rect& b, bool captions);
    void paintEssentialGraphics(const Rect& b);
    qd_id addTextLayer(const std::string& text, bool caption);  // the new clip, or 0
    void sliderRow(const std::string& id, const Rect& row, const char* label, double value, double lo, double hi, const std::string& shown,
                   std::function<void(double)> set, std::function<void()> done, bool enabled, float trackX, float trackW);
    qd_id clipEffect(const std::string& type, bool create);
    double effectParam(const std::string& type, const std::string& key, double fallback) const;
    void reloadClip();
    void autoSave();
    // AccountUi.cpp: sign-in (docs/ACCOUNT_API.md)
    struct AccountState {
        std::string payload, signature;  // the session as the server signed it
        std::string email, name, user;
        long long issued = 0, lastSeen = 0;
        long long highWater = 0;  // the latest time this computer's clock has shown since the session was issued
        bool banned = false, deviceBanned = false;
    };
    AccountState m_account;
    int m_gate = 1;                      // qd_account_gate: 0 open, 1 sign in, 2 check in, 3 banned
    bool m_requireSignIn = false;        // release builds: the app opens only signed in
    std::string m_signInError, m_signInEmail, m_signInPassword;
    bool m_signInBusy = false, m_keepSignedIn = true;
    std::string accountServer() const;
    std::string accountFile() const;
    void loadAccount();
    void saveAccount();
    void updateGate();
    bool acceptSession(const std::string& reply, std::string& error);
    void signIn();
    void checkIn();
    void signOut();
    void paintSignIn(float w, float h);
    // Effect Controls keyframes (board Keyframes)
    struct KeyframeCopy {
        bool valid = false;
        qd_id effect = 0;
        std::string prop;
        int kind = 0;
        std::vector<double> values;
    };
    KeyframeCopy m_kfCopy;
    std::string m_kfSelected;
    void keyframeMenu(qd_id clip, qd_id fx, const std::string& prop, double clipStart, double k, int kind, float x, float y);
    // proxies being played (board ClipTypes' PROXY badge): refreshed with the timeline
    bool m_proxiesOn = false;
    bool proxyFor(const std::string& media) const {
        const char* s = m_project ? qd_proxy_for(m_project, media.c_str()) : nullptr;
        return s && *s;
    }
    void replaceSelected(const std::string& how);  // Replace With Clip › From Source Monitor / From Bin
    // CrashRecovery.cpp (board CrashRecovery), on the engine's recovery service
    struct RecoverVersion {
        std::string title, when, note, path;  // path "" = the recovered snapshot
    };
    std::vector<RecoverVersion> m_recover;
    bool m_recoveryOn = false;
    std::string m_recoveryKey, m_crashKey;
    long long m_changesSinceSave = 0, m_changesInSnapshot = 0;
    std::chrono::steady_clock::time_point m_snapshotDue{};
    std::string autoSaveFolder() const;
    void openRecovery();
    void startRecovery(const std::string& key);
    void endRecovery();
    void savedForRecovery();
    void keepRecoveryCopy();
    void openCrashRecovery(const qd::Json& left);
    void paintCrashRecovery(const Rect& card);
    void keepRecoveredInAutoSave();
    void acceptCrashRecovery();
    bool adoptProject(qd_project* p, const std::string& path, const std::string& name, bool dirty, const std::string& recoveryKey);
    // LinkMedia.cpp (board Relink)
    struct LinkRow {
        std::string name, path;
        bool found = false;
        std::string now;  // where it was found
    };
    struct LinkState {
        std::vector<LinkRow> rows;
        std::size_t current = 0;
        int scroll = 0;
    };
    LinkState m_link;
    void openLinkMedia();
    void paintLinkMedia(const Rect& card);
    std::string linkMatch(const std::filesystem::path& dir, const std::string& path) const;
    bool relinkRow(std::size_t row, const std::string& file);
    void locateLinkRow();
    void nextLinkRow();
    void finishLinkMedia();
    // ClipDialogs.cpp (boards ClipDialogs, ClipDialogs2)
    void openClipDialog(const std::string& kind);  // "speed", "gain", "nest", "proxies", "export-frame"
    void paintClipDialog(const Rect& card);
    bool acceptClipDialog();
    void radio(const std::string& id, float x, float y, bool on, std::string_view label, std::function<void()> pick);
    qd::Json clipState(qd_id clip) const;  // clip.get at the playhead
    double clipPeakDb(qd_id clip) const;
    // MonitorButtons.cpp (board Monitor): the monitors' button bars and the Button Editor
    struct MonitorButton {
        const char* icon;
        std::string cmd;
    };
    struct MonitorBar {
        bool loaded = false;
        std::vector<std::string> buttons;
    };
    struct ButtonEditorState {
        bool open = false, program = true;
        std::vector<std::string> before;  // the bar when the editor opened (Cancel)
        std::string dragging;             // the button being dragged
        int dragFromBar = -1;             // its place in the bar, when dragged from there
        struct { float x = 0, y = 0; } dragAt;
        Rect anchor{};                     // the monitor's picture, where the card opens
        Rect barRect{};
        std::vector<float> barCentres;    // where the bar's buttons are, for a drop
    };
    MonitorBar m_bars[2];  // 0 Source, 1 Program
    ButtonEditorState m_btnEdit;
    static const std::vector<MonitorButton>& monitorButtons();
    static const MonitorButton* monitorButton(const std::string& cmd);
    static std::string monitorButtonTip(const std::string& cmd);
    static std::vector<std::string> defaultBar(bool program);
    std::vector<std::string>& monitorBar(bool program);
    bool monitorButtonEnabled(const std::string& cmd) const;
    void pressMonitorButton(bool program, const std::string& cmd);
    void openButtonEditor(bool program);
    void closeButtonEditor(bool keep);
    std::size_t barSlot(float x) const;
    // The Button Editor is an overlay: it is drawn in the layer above the panels, anchored over the monitor that
    // opened it and clamped to the window, never to the panel - a popup cut to a panel's bounds is the defect the
    // owner reported.
    void paintButtonEditor(float w, float h);
    void dropMonitorButton(float x, float y);
    // Multicam.cpp (board Multicam): Multi-Camera View in the Program monitor
    struct MulticamState {
        bool on = false;
        long long renderedAt = -1;
        struct Frame {
            std::vector<std::uint8_t> px;
            int w = 0, h = 0;
        };
        std::vector<Frame> frames;
    };
    MulticamState m_multicam;
    std::vector<std::size_t> cameraAngles() const;  // m_tracks indexes of the angles, V1 first
    int activeAngle() const;                         // the angle the program shows at the playhead, or -1
    bool switchCamera(int index);
    void paintMulticam(const Rect& b);
    // ReferenceMonitor.cpp (board ReferenceMonitor)
    struct RefImage {
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
        bool square = false;
    };
    struct ReferenceState {
        int gang = 0, view = 0;  // gang 1 Program, 2 Source; view 0 composite, 1 alpha, 2 all scopes, 3 vector, 4 wave, 5 parade
        bool transport = true;
        float quality = 1.f;
        double time = 0;
        long long renderedAt = -1;
        std::vector<RefImage> images;
    };
    ReferenceState m_ref;
    void paintReferenceMonitor(const Rect& b);
    void referenceMenu(float x, float y);
    // TrimMode.cpp (board TrimMode)
    struct TrimState {
        bool active = false, roll = false;
        qd_id out = 0, in = 0;      // the outgoing and incoming clips
        double edit = 0;            // the edit's time
        int shiftOut = 0, shiftIn = 0, side = 0, dragBase = 0;
        std::vector<std::uint8_t> outPx, inPx;
        int outW = 0, outH = 0, inW = 0, inH = 0;
        double outAt = -1, inAt = -1;
    };
    TrimState m_trim;
    bool findTrimEdit();
    void toggleTrimMode();
    void trimBy(int frames, int side);
    void paintTrimMode(const Rect& b);
    // Shortcuts.cpp
    std::vector<std::pair<std::string, std::string>> m_keys, m_keysBefore;  // command, key
    std::string m_kbKey, m_kbAssign, m_kbCommand;
    unsigned m_kbMods = 0;
    float m_kbScroll = 0;
    std::shared_ptr<draftui::Board> m_kbBoard;
    std::string shortcutFile() const;
    void loadShortcuts();
    void saveShortcuts();
    std::string shortcutOf(const std::string& command) const;
    std::string commandOfKey(const std::string& keyCombo) const;
    bool runShortcut(const std::string& cmd);
    bool shortcutKey(int vk, unsigned mods);
    void openShortcuts();
    bool shortcutsDialogKey(int vk, unsigned mods);
    void paintShortcuts(const Rect& card);
    // Tooltips.cpp
    void paintTooltip(float w, float h);
    std::chrono::steady_clock::time_point m_hoverSince{};
    // The frame clock: the window repaints while a change is still settling and stops when nothing is animating, so an
    // idle window costs nothing.
    std::chrono::steady_clock::time_point m_motionUntil{};
    void animatingFor(float ms);
    bool m_tipShown = false;
    // Palette.cpp
    struct PaletteItem {
        std::string section, label, where, shortcut, command;
    };
    std::vector<PaletteItem> paletteItems(const std::string& query);
    void openPalette();
    void runPaletteItem(const PaletteItem& p);
    bool paletteKey(int vk, unsigned mods);
    void paintPalette(float w, float h);
    int m_paletteIndex = 0;
    bool m_paletteShortcuts = false;
    // MorePanels.cpp
    struct EventItem {
        std::string title, detail, time;
    };
    std::vector<EventItem> m_events;
    void logEvent(const std::string& title, const std::string& detail);
    void paintAudioClipMixer(const Rect& b);
    void paintTimecode(const Rect& b);
    void paintProgress(const Rect& b);
    // Export Queue (MorePanels.cpp): one row per job in qd_export_queue_list_json.
    void paintExportQueue(const Rect& b);
    void paintEvents(const Rect& b);
    const qd::Json* fxSpec(const std::string& type);
    std::map<std::string, qd::Json> m_fxSpecs;
    bool m_fxSpecsLoaded = false;
    void applyEffect(const std::string& type, const std::string& kind, qd_id clip, qd_id track);
    std::string m_fxSearch, m_fxSelected;
    unsigned m_fxFilter = 0;
    std::set<std::string> m_fxOpen{"Video Effects"};
    float m_fxScroll = 0;
    std::chrono::steady_clock::time_point m_lastAutoSave{};
    void paintMonitor(bool program, const Rect& b);
    void paintProject(const Rect& b);
    // Project panel: the list view of board ProjectList and the states of board States.
    std::vector<ProjectRow> projectRows();
    void paintProjectList(const Rect& area, const std::vector<ProjectRow>& rows);
    void paintProjectGrid(const Rect& area, const std::vector<ProjectRow>& rows);
    void paintProjectEmpty(const Rect& area);
    void paintProjectNoResults(const Rect& area);
    std::vector<BinView> m_bins;
    std::set<qd_id> m_collapsedBins;
    int m_sortColumn = 0;  // ProjectList's headers: 0 Name, 1 Frame rate, 2 Media start, 3 Media duration, 4 Video info, 5 Codec
    bool m_sortUp = true;
    void paintTimeline(const Rect& b);
    void paintProperties(const Rect& b);
    void paintEffectControls(const Rect& b);
    void paintMarkers(const Rect& b);
    void paintHistory(const Rect& b);
    void paintInfo(const Rect& b);
    void paintMetadata(const Rect& b);
    void paintMediaBrowser(const Rect& b);
    void searchField(const std::string& id, const Rect& r, std::string_view placeholder);
    void searchField(const std::string& id, const Rect& r, std::string& value, std::string_view placeholder);  // one you type in

    // ---- dialogs drawn in the window from their boards (Dialogs.cpp)
    struct Dialog {
        std::string kind;  // "new-project", "new-sequence", "preferences"
        float w = 560, h = 550;
        std::map<std::string, std::string> text;  // text fields by id
        std::map<std::string, bool> flag;         // checkboxes by id
        std::map<std::string, int> choice;        // dropdowns / lists by id
        std::string page;                          // Preferences: the page shown
        std::function<void()> primary;             // what Enter does (the amber button)
        std::string title;                         // "edit-text": the card's title
        std::function<void(const std::string&)> onText;  // "edit-text": what OK does with the text
        std::chrono::steady_clock::time_point openedAt{};  // the fade-in (Motion.h)
    };
    void askText(const std::string& title, const std::string& value, std::function<void(const std::string&)> done);
    // Copy fills this and nothing else reads it: the last copied clip's attributes as the engine reports them
    // (clip.get), plus where they came from. Paste Attributes is the only command that uses it, and a project close
    // empties it, because an attribute set from a project you closed is not something to paste into the next one.
    struct AttrClipboard {
        bool filled = false;
        qd_id sequence = 0;
        qd_id clip = 0;
        std::string name;
        qd::Json attrs;
    };
    AttrClipboard m_attrClip;
    void copyAttributes();    // Edit > Copy: the selected clip's attributes into the clipboard
    void createMulticam(const std::string& name);  // Sequence > Create Multi-Camera: one video track per selected clip
    std::string timelineName() const;              // the open sequence's name
    qd_id m_multicamSource = 0;                    // the sequence the multicam dialog was opened from
    double measureTrackLufs(qd_id track, bool& ok);  // one audio track's own mix, other tracks muted for it
    qd_id trackOfClip(qd_id clip) const;  // the audio track a clip sits on, or 0 when it is not on one
    void normalizeMixTrack();  // Clip > Audio Options > Normalize Mix Track
    bool autoDuck(double level, double under, double fade, std::string& why);  // Clip > Audio Options > Auto Ducking
    void makeSubsequence();   // Sequence > Make Subsequence: the marked range as its own sequence
    void askAddTracks();      // Sequence > Add Tracks: how many video and how many audio
    void acceptAddTracks();
    void acceptDialog();  // the amber button / Enter
    void acceptNewProject();
    void acceptNewSequence();
    bool dialogKey(int vk, unsigned mods);
    void openDialog(const std::string& kind);
    void paintDialog(float w, float h);
    void paintNewProject(const Rect& card);
    void paintNewSequence(const Rect& card);
    void paintPreferences(const Rect& card);
    // ---- the Title tool (TitleEdit.cpp, board TitleEdit): one graphic of four nodes - the plate, the amber bar,
    // the role line and the name - so the whole lower third moves and scales as one object
    struct TitleState {
        bool ok = false;
        qd_id plate = 0, bar = 0, name = 0, role = 0;  // the graphic's nodes, by id
        double plateX = 0, plateY = 0, plateW = 0, plateH = 0;
        double barX = 0, barY = 0, barW = 0, barH = 0;
        double nameX = 0, nameY = 0, nameSize = 0, nameW = 0;
        double roleX = 0, roleY = 0, roleSize = 0, roleW = 0;
        std::string nameText, roleText;
    };
    struct TitleDragState {
        float mx = 0, my = 0;  // where the drag started, in card px
        double x = 0, y = 0, maxWidth = 0;
        double scale = 1;      // sequence px per card px at that moment
    };
    qd_id m_titleClip = 0;
    qd_id m_titleTrack = 0;  // the track a new title goes on
    int m_titleTool = 1;     // 0 Select, 1 Type, 2 Box, 3 Pen (the board's four tools)
    TitleState m_title;
    TitleDragState m_titleDrag;
    Rect m_titleBlock;  // where the graphic's box is drawn (for the hit targets and the tests)
    float m_titleScale = 1;
    qd_id addTitleGraphic(const std::string& name, const std::string& role);
    void openTitleTool(qd_id clip);
    void refreshTitleLayer();
    std::string titleTextNow() const;
    std::string titleRoleNow() const;
    void commitTitleText();
    void paintTitleEdit(const Rect& card);
    Rect titleGroupBox(const Rect& picture) const;
    void startTitleMove(const Mouse& m);
    void startTitleResize(const Mouse& m, bool width);
    void moveTitleGroup(const TitleState& from, double dx, double dy);
    void scaleTitleGroup(const TitleState& from, double cx, double cy, double k);
    void setTitleWidth(double width);
    Rect dialogFrame(const Rect& card, const std::string& title);
    void dialogButton(const std::string& id, const Rect& r, std::string_view label, bool primary, std::function<void()> action);
    void textField(const std::string& id, const Rect& r, std::string& value, std::string_view placeholder = {});
    // A numeric field: the same field, plus a scrub. Press and drag left or right and the number moves; press and let
    // go still types, and a field being typed in never scrubs. One rule for every number in the program.
    void numericField(const std::string& id, const Rect& r, std::string& value, double step, double min, double max,
                      std::function<void()> changed);
    void checkBox(const std::string& id, float x, float y, bool& value, std::string_view label, bool enabled = true,
                  std::function<void(bool)> changed = {});
    void choiceField(const std::string& id, const Rect& r, const std::vector<std::string>& options, int& value,
                     std::function<void(int)> changed = {});
    // Preferences pages from their boards (PrefsPages.cpp)
    struct PrefPage {
        bool loaded = false;
        std::shared_ptr<std::vector<struct PrefWidget>> widgets;
    };
    void paintPrefsPage(const Rect& card, const std::string& page);
    std::string prefKey(const std::string& page, const std::string& label) const;
    std::string liveText(const std::string& page, const std::string& s);
    void loadPrefs();
    std::vector<std::string> interfaceFontChoices() const;
    void applyInterfaceFonts();
    void savePrefs();
    bool m_arabic = false, m_rtl = false;  // interface language is Arabic / the layout is mirrored
    bool m_arabicFont = true;              // Arabic in Vazirmatn rather than the interface font (the board's default)
    std::set<std::string> m_dismissedNews;  // the "New in 2027" cards this computer has put away
    std::set<std::string> m_writeWarned;    // the interface documents already reported as unsaveable this session
    std::string prefString(const std::string& page, const std::string& label, const std::string& fallback) const;
    bool prefBool(const std::string& page, const std::string& label, bool fallback) const;
    std::vector<std::string> prefChoices(const std::string& page, const std::string& label, const std::string& boardValue);
    std::string prefDefault(const std::string& page, const std::string& label, const std::string& boardValue);
    std::map<std::string, PrefPage> m_prefBoards;
    qd::Json m_prefs, m_prefsBefore;
    void createSequence(const std::string& name, int w, int h, int fpsNum, int fpsDen);

    // ---- the Import and Export pages (Modes.cpp)
    void paintImportPage(const Rect& area);
    void paintExportPage(const Rect& area);
    void importChosen();
    void sequenceFromFiles(const std::vector<std::string>& paths, const std::string& name);
    void exportFromPage();
    void toggleSwitch(const std::string& id, float x, float y, bool& value, bool enabled = true);
    void askProbe(const std::string& path);
    void paintTools(const Rect& b);
    void paintMeters(const Rect& b);
    void paintEffects(const Rect& b);
    void paintEmpty(const Rect& b, std::string_view title);
    void timelineDown(const Mouse& m, const Rect& tracks, bool dbl);
    void clipMenu(qd_id clip, float x, float y);
    // A gap is the empty stretch between two clips on one track (or from the start to the first clip).
    // [from, to) of the gap on `track` that contains `at`; false when `at` is on a clip or after the last one.
    bool gapAt(qd_id track, double at, double& from, double& to) const;
    bool selectGap(qd_id track, double at);
    bool toolDragClip(qd_id clip, double delta);  // end of a Slip / Slide drag
    void trackMenu(std::size_t track, float x, float y);
    void projectItemMenu(int item, float x, float y);
    double timeToX(double t) const { return m_tlArea.x + (t - m_scrollSec) * m_pxPerSec; }
    double xToTime(float x) const { return std::max(0.0, m_scrollSec + double(x - m_tlArea.x) / m_pxPerSec); }
    std::string panelTitle(const std::string& id) const;

    // ---- engine (Editor.cpp)
    void refresh();
    void edited();
    void startPlayback();

    void stopPlayback();
    void seek(double t);
    void togglePlay();
    void shuttle(double rate);
    void step(int frames);
    void split();
    void removeSelected(bool ripple);
    void undo(bool redo);
    void importDialog();
    void importFiles(const std::vector<std::string>& paths);
    // ---- the isolated media checker (board Progress; issue #75). Windows only in effect: elsewhere the engine says
    // UNAVAILABLE and the files are read in-process as they always were, with one line in the log saying so.
    void startSandbox();                        // once per process, on a thread of its own: the call waits up to 20 s
    void checkThenImport(const std::vector<std::string>& paths);  // the checker's verdict first, then the import
    // The same, waited for: every file's verdict is in and applied before this returns. A script step has no window
    // to paint between its steps, so media.import uses this - without it the step after it read a project the import
    // had not reached yet.
    void checkThenImportAndWait(const std::vector<std::string>& paths);
    void drainSandbox();                        // the interface thread: verdicts in, accepted files imported
    void refuseOnCheckerFailure(const std::string& why);  // the checker thread threw: refuse the file, do not end
    bool sandboxBusy() const { return m_sandboxBusy; }
    // 0 not started, 3 starting, 1 running, 2 unavailable (no worker on this platform, or it failed verification)
    bool sandboxUnavailable() const { return m_sandboxState == 2; }
    std::size_t sandboxTotal() const { return m_sandboxTotal; }
    std::size_t sandboxFinished() const { return m_sandboxFinished; }
    const std::string& sandboxCurrent() const { return m_sandboxCurrent; }
    int sandboxState() const { return m_sandboxState; }  // 0 not started, 3 starting, 1 running, 2 unavailable
    void openInSource(int media);
    void closeSource();
    void sourceSeek(double t);
    void edit(bool insert);  // Source In..Out to the Program playhead
    void liftExtract(bool extract);
    void exportMedia();
    void openDialog();
    void save(bool as);
    // Every document the interface owns (preferences, theme, recent list, workspaces, shortcut sets, the account
    // record) is written through the engine's crash-safe writer: one step, never half a file, and a failure is said
    // once per path rather than dropped on the floor.
    bool writeOwned(const std::string& path, const std::string& text, const char* what);
    bool writeOwned(const std::filesystem::path& path, const std::string& text, const char* what);
    void reportWriteFailure(const std::string& path, const char* what);
    void rememberRecent(const std::string& path);
    std::vector<std::string> recent() const;
    void askThumb(const MediaView& m);
    void markIn(bool program, bool out);
    void addMarker();
    void deleteRenderFilesInToOut();  // the stored frames over In to Out, gone
    void renderPreviews(double from, double to);  // render and store what does not play, on a worker
    float renderProgress() const { return m_renderProgress; }
    void duplicateSelected();      // a copy of each selected clip, after it on its own track
    void extendEditToPlayhead();   // the selected clips' out edge, out to the playhead
    void applyTransition(bool video);  // the cross dissolve at the in point, on the selection's clips of that kind
    bool anySelectedOnTrack(bool video) const;
    void markSelection();      // a marker spanning In to Out
    void clearSelectedMarker();
    void editSelectedMarker(); // the comment, in the text dialog
    int selectedMarkerRow() const;  // index in m_markers, -1 when none is selected
    void zoomToSequence();
    // The zoom the timeline would use to fit the whole sequence in the panel. Every percentage on the ladder is a
    // fraction of this, so 100 % means "the whole sequence fills the panel" and 400 % is four times that - which is
    // what a Premiere user means by the number, and why the ladder was dead: nothing computed it, so only Fit could
    // be honoured and every other row was greyed out rather than lying about what it would do.
    double fitPxPerSec() const;
    void setZoomPercent(double percent);  // 0 means Fit
    std::string zoomLabel() const;
    std::string projectFileName() const;

    Host& m_host;
    Paths m_paths;
    Canvas* m_c = nullptr;  // during paint
    std::function<Color(Color)> m_colors;
    // Dark and light only: the accent is a setting of its own, so "amber" is no longer a theme - a saved one falls
    // back to dark, which draws the same greys the boards do with the accent on top.
    std::string m_theme = "dark";
    std::string accentId() const;  // the stored label as the id the mapping takes; unknown or unset is amber
    void applyAccent();            // rebuild the colour map with the chosen accent
    void rebuildColors();
    draftui::MenuSet m_menus;

    // frame state
    float m_w = 0, m_h = 0;
    bool m_home = true;
    // A deque, not a vector: hit() hands out a reference to the Hit it just added, and paint code holds that
    // reference while later hit() and iconButton() calls add more. A vector moves its elements when it grows, so every
    // reference taken before the last hit() in a paint would dangle - which is what the timeline took inside WM_PAINT
    // (0xC0000005 in fd::Editor::paintTimeline, in a block with no line record: the inlined std::function copy). A
    // deque never moves an element that is already in it, so a reference stays valid for the whole paint.
    std::deque<Hit> m_hits, m_nextHits;
    std::string m_hover, m_pressed;
    Mouse m_mouse;
    bool m_mouseIn = false;
    std::optional<Drag> m_drag;
    std::vector<std::pair<Rect, int>> m_barTitles;  // menu-bar titles, for sliding between open menus
    int m_openBar = -1;

    // workspace
    std::string m_workspaceName = "Editing";
    qd::Json m_workspace;  // {"name","layout"} as the engine keeps it
    std::vector<Group> m_groups;
    std::vector<GapView> m_gaps;
    Rect m_area;
    float m_layoutW = -1, m_layoutH = -1;
    bool m_layoutDirty = true;
    std::string m_focus = "timeline";  // the focused panel (amber ring on its group)
    std::string m_maximized;           // ` : the stack shown alone
    // panel drag and drop
    // What is being carried. Only a panel in m_dragPanel is a panel: a clip dragged out of the Project panel and an
    // effect dragged out of the Effects panel used to write their own names into m_dragPanel, which made the screen
    // draw a panel ghost - the Media Browser's title following the pointer while a clip was being carried. The kind is
    // recorded here so the ghost can only ever be a panel.
    enum class Carried { None, Panel, Media, Effect };
    Carried m_carried = Carried::None;
    std::string m_dragPanel;
    bool m_dragging = false;
    float m_dragX0 = 0, m_dragY0 = 0;
    Rect m_dropPreview;
    std::string m_dropStack, m_dropZone;

    // engine
    qd_project* m_project = nullptr;
    qd_id m_seq = 0;
    qd_playback* m_pb = nullptr;
    // The audio device is opened on its own thread: opening one can block on hardware (a busy or exclusive-mode
    // device holds it until it answers), and nothing that can block on hardware runs on the interface thread. The slot
    // outlives the opener, so a device that answers after the editor has let go closes its own handle instead of
    // touching a dead object, and the playback it belongs to is freed by whoever still owns it.
public:
    struct AudioSlot {
        std::mutex m;
        qd_playback* pb = nullptr;      // the playback the device belongs to, owned here until the open finishes
        qd_audio_output* out = nullptr; // the device, once it answers
        bool closed = false;            // the editor let go (stopPlayback, project close, another sequence)
        bool opening = true;            // the opener has not answered yet
        bool gaveUp = false;            // the wait is over: play silently, do not open another one for this playback
    };
    std::shared_ptr<AudioSlot> m_audio;
    std::chrono::steady_clock::time_point m_audioAsked;  // when the open was started
    bool m_audioWarned = false;                          // the one thing said when the device does not answer
    // For the test: what the opener does when the device answers after the editor has let go. Returns true when the
    // caller must close the handle it was given (the editor is gone, or gave up waiting).
    friend bool audioSlotDeliversAfterTheEditorLetGo(AudioSlot& slot, qd_audio_output* out);

private:
    std::string m_projectPath, m_projectName = "Untitled", m_seqName = "Sequence 01";
    bool m_dirty = false;    double m_fps = 25, m_duration = 0, m_position = 0, m_in = -1, m_out = -1;
    int m_seqW = 1920, m_seqH = 1080;
    float m_quality = 0.5f;  // Program playback resolution: 1/2 (Premiere's default)
    std::vector<TrackView> m_tracks;
    std::vector<ClipView> m_clips;
    std::vector<MediaView> m_media;
    std::vector<qd::Json> m_markers;
    std::string m_selectedMarker;  // marker id, set by adding one or clicking its row in the Markers panel
    qd::Json m_clipInfo;  // clip.get of the selected clip
    std::set<qd_id> m_selected;
    int m_selectedMedia = -1;
    std::vector<std::uint8_t> m_frame;
    int m_frameW = 0, m_frameH = 0;
    long long m_frameIndex = -2;
    int m_soundKind = 0, m_scopeBright = 1, m_scopeDepth = 32;
    unsigned m_scopeShow = 4;  // Lumetri Scopes: 1 vectorscope YUV, 2 histogram, 4 parade, 8 waveform
    bool m_scopeWaveRgb = false;
    long long m_scopeKey = -1;
    struct ScopeImage {
        int w = 0, h = 0;
        std::vector<std::uint8_t> rgba;
    };
    std::vector<ScopeImage> m_scopes;
    double m_lastLufs = -100;
    std::string m_transcriptSearch;
    float m_textScroll = 0;
    bool m_graphicsEdit = false;
    std::vector<float> m_peaks{0, 0}, m_peakHold{0, 0};
    SourceMonitor m_src;
    bool m_sourceActive = false;  // keys go to Source (last clicked monitor)

    // timeline view
    double m_pxPerSec = 16, m_scrollSec = 0;
    float m_trackScroll = 0;
    Rect m_tlArea;  // the clips area (right of the headers, under the ruler)
    bool m_snap = true, m_linked = true;
    std::string m_tool = "select";
    bool m_gpuReported = false;  // the one thing said when no graphics device could be created
    struct { qd_id track = 0; double at = 0; } m_gap;  // the selected gap, if any
    qd_id m_dragClip = 0;
    double m_dragStart = 0, m_dragOffset = 0;
    bool m_dragMoved = false;
    // project panel
    std::string m_search;
    bool m_listView = false;
    float m_tileZoom = 1;
    std::map<std::string, Thumb> m_thumbs;
    std::mutex m_thumbMutex;
    std::vector<std::thread> m_threads;

    std::optional<Dialog> m_dialog;
    std::string m_editId;  // the text field being typed in
    std::size_t m_caret = 0;
    std::string* m_editText = nullptr;

    // Info / Metadata: what each file is (probed once)
    struct Probe {
        bool done = false, ok = false;
        qd_media_info info{};
    };
    std::map<std::string, Probe> m_probe;
    std::set<std::string> m_probeAsked;
    // Import / Export pages
    std::string m_mode = "edit";  // the header's mode tab: import, edit, export
    std::string m_importDir;
    float m_importScroll = 0;
    std::set<std::string> m_importChosen;
    std::map<std::string, bool> m_importFlags, m_exportFlags;
    std::map<std::string, std::string> m_importText, m_exportText;
    std::map<std::string, int> m_exportChoice;
    // What the Export page offers: the engine's own list (qd_export_formats_json), read once. A format this
    // machine cannot run keeps its row here so the page can say why, and is not offered in the list.
    struct ExportRow {
        std::string id, label, group, extension, reason;
        // The sound codings this container takes, as the engine lists them (codec, label), the default first.
        struct Sound { std::string codec, label; };
        std::vector<Sound> audioOptions;
        bool available = false;
        bool hardware = false;
        // Whether this format's encoder has a quality setting at all, and the sentence to show when it has none.
        bool qualityControl = true;
        std::string qualityReason;
    };
    const std::vector<ExportRow>& exportRows();
    // The format the page last showed: when it changes, the settings that belong to the old one are reset to the new
    // format's defaults instead of being carried across.
    std::string m_exportLastFormat;
    // Media Browser
    std::string m_browseDir;
    float m_browseScroll = 0;

    // export
    std::thread m_exportThread;
    // The isolated media checker: one thread for start, one for the files being checked, and the verdicts the
    // interface thread drains. Nothing here is touched from two threads without m_sandboxLock.
    std::thread m_sandboxStart;
    std::thread m_sandboxThread;
    std::mutex m_sandboxLock;
    struct SandboxVerdict {
        std::string path, reason;
        int verdict = 4;  // qd_sandbox_verdict
    };
    std::vector<SandboxVerdict> m_sandboxDone;
    std::vector<std::string> m_sandboxPending;  // files waiting for the checker thread, in the order they were asked for
    std::atomic<bool> m_sandboxRunning{false};  // a checker thread is alive; guarded by m_sandboxLock when set
    std::atomic<int> m_sandboxState{0};
    std::atomic<std::size_t> m_sandboxTotal{0}, m_sandboxFinished{0};
    std::atomic<bool> m_sandboxBusy{false};
    std::string m_sandboxCurrent;  // the file being checked, for the progress row
    bool m_sandboxSelectFirst = false;  // the next import was a drop: select the first file it brings in
    std::size_t m_sandboxSelectFrom = 0;  // ... the index that first file lands at
    bool m_sandboxLogged = false;         // the "read in-process" line is written once, not once per file
    std::string m_sandboxWhy;      // the last refusal, for the log
    std::thread m_renderThread;
    std::atomic<bool> m_rendering{false};
    std::atomic<float> m_renderProgress{0.f};
    std::atomic<bool> m_exporting{false};
    double m_exportProgress = 0;
};

// What the audio opener does when the device answers, with the slot's lock held: hand the handle over, or close it
// itself because the editor let go (or gave up waiting). True means the caller must close the handle it was given.
bool audioSlotDeliversAfterTheEditorLetGo(Editor::AudioSlot& slot, qd_audio_output* out);

// The value a scrub lands on, for the test: the field's own text moved by dx at step per pixel, fine with Shift,
// coarse with Ctrl or Alt, held inside min..max, in the field's own number of decimals.
std::string scrubValueForTest(const std::string& start, float dx, double step, unsigned mods, double min, double max);

// Effect Controls row order for one effect (EffectControls.cpp): the board's rows first, engine parameters after.
std::vector<std::string> effectRowPlan(const qd::Json& spec, const std::vector<std::string>& engineLabels);

// The default keyboard set (Shortcuts.cpp): the keys Premiere has, as command -> key. Every pair of DIFFERENT
// commands that share one key is a conflict, because one of the two would be unreachable with nothing saying which;
// two rows for the same command are that command's aliases and are not a conflict.
std::vector<std::pair<std::string, std::string>> premiereDefaultKeys();
std::vector<std::string> shortcutConflicts(const std::vector<std::pair<std::string, std::string>>& keys);
std::vector<std::string> defaultShortcutConflicts();

// A shortcut set as one `.edkeys` file (docs/DRAFTUI_CUSTOMIZATION.md, item 6): the whole set, with its own format,
// and refused when it puts two different commands on one key. Reading is validated; writing takes the set as it is.
struct ShortcutSet {
    std::string name;                                       // what the set is called ("FilmDraft Pro Default", "Premiere")
    std::vector<std::pair<std::string, std::string>> keys;  // command -> key; a command repeats for its aliases
    std::string path;                                       // the file it was read from ("" for a set not yet written)
};
bool writeShortcutSet(const std::string& path, const ShortcutSet& set, std::string* error);
std::optional<ShortcutSet> readShortcutSet(const std::string& path, std::string* error);
// One job of the export queue as the Export Queue panel draws it: the queue's own JSON (qd_export_queue_list_json)
// turned into a row, with the words the panel shows and the actions that make sense for that job's state. A failed
// job carries its reason; a waiting or exporting job can be canceled; a failed or canceled one can be retried; a
// finished one offers nothing (Clear Finished takes them all away). Kept out of the paint so a test can read it.
struct ExportQueueRow {
    qd_id id = 0;
    std::string title;   // "Sequence · H.264 · MP4"
    std::string detail;  // "clip.mp4 · 42 % · 2 min left"
    std::string state;   // waiting, exporting, done, failed, canceled
    std::string reason;  // why it failed ("" when it did not)
    double progress = 0;
    bool canPause = false;   // the queue is running and this job is exporting
    bool canCancel = false;  // waiting or exporting
    bool canRetry = false;   // failed or canceled
};
std::vector<ExportQueueRow> exportQueueRows(const std::string& queueJson, bool* paused);

}  // namespace fd

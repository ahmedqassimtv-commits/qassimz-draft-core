#pragma once
// FilmDraft Pro 2027 - the program's interface, independent of the window system: it draws on a draftui::Canvas,
// takes pointer and keys in design px, and asks its Host (the Win32 shell) for what only the system can do (menus
// as windows, file dialogs, the cursor). The engine is reached through the C API only.
//
// Screens: Home (board "Home") and Edit (board "Main"): menu bar, header, then the workspace — the engine's docked
// panel groups (board "Docking") with their tabs, drag and drop, gaps and maximize — and the panels themselves.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <array>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <tuple>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "SpeedRamp.h"
#include "Background.h"
#include "AudioFxRows.h"
#include "../../shared/Curve.h"
#include "../../shared/Docking.h"
#include "../../shared/TimelineView.h"
#include "../../shared/EditPointer.h"
#include "draftui/Board.h"
#include "Motion.h"
#include "draftui/Canvas.h"
#include "draftui/Component.h"
#include "draftui/Theme.h"
#include "draftui/Menu.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace fd {

// A preference control is either wired to something that reads it, or it states why it cannot be used (PrefsPages.cpp).
// Empty means wired. prefWired is the same question the other way round, for the test that keeps it that way.
const char* prefWhyNot(const std::string& key);
// Arabic interface (Arabic.cpp): the boards' own strings, and whether a string needs the Arabic font.
std::string arabicShown(std::string_view en);
// A colour as a picture stores it (sRGB, 0..1), and as light.
inline double lightOf(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
inline double codeOf(double v) { return v <= 0.0031308 ? std::max(0.0, v) * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; }
// A control by the start of its id, or by its start and its end with "*" between them (an effect's id is another one every time).
inline bool hitNamed(std::string_view id, std::string_view wanted) {
    const auto star = wanted.find('*');
    return id.starts_with(wanted.substr(0, star)) && (star == std::string_view::npos || id.ends_with(wanted.substr(star + 1)));
}
bool hasArabic(std::string_view s);
bool prefReadByCode(const std::string& key);
using draftui::Canvas;
using draftui::Color;
using draftui::Rect;
using draftui::kButtonLeast;
using draftui::kSmall;

// The name of a playback resolution: the Program monitor, the Source monitor and the Reference Monitor show it the same
// way, and every resolution the engine can render is named rather than rounded to one of three (Panels.cpp).
const char* qualityLabel(float quality);

enum class Cursor { Arrow, Hand, SizeWE, SizeNS, Move, IBeam, Blade, No, Cross, Number, Rotate };  // Number: it is pulled to the sides

constexpr int kMenuToTheLeft = -2;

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
    // Edit Original: a media file in the program this computer opens it with. Files that are not media are not opened.
    virtual void openFile(const std::string& path) { (void)path; }
    virtual void setFullScreen(bool on) { (void)on; }  // the window without its frame, over the whole screen
    // The monitors of this computer. `ours`: the program's own window stands on it.
    struct Screen { std::string id, name; int width = 0, height = 0; bool ours = false; };
    virtual std::vector<Screen> screens() { return {}; }
    virtual void raisePanel(const std::string& panel) { (void)panel; }  // the window of a floating panel, to the front
    virtual void copyText(const std::string& text) { (void)text; }  // onto the clipboard
    virtual std::string clipboardText() { return {}; }              // the words on it
    virtual void interfaceScaleChanged() {}  // read again from the editor
    virtual void themeChanged() {}           // light or dark, for what Windows draws of the window
    virtual void invalidate() = 0;
    // Only what follows the playhead and the view of the timeline has changed: the pictures, the timeline, the meters and
    // the values at the playhead. Menus, header and the panels of files and effects stay as they are on the screen.
    virtual void invalidateMoving() { invalidate(); }
    // Paints the window now, before returning, and says whether it did. The regions a click uses are the ones the
    // last paint registered, and a check script changes what is drawn between its own steps, so the click step asks
    // for a fresh frame. False where there is no window to paint (the tests).
    virtual bool paintNow() { return false; }
    // For a scripted run: a picture of the window in the middle of the steps, and letting the program run for a while.
    virtual bool shot(const std::string& path) { (void)path; return false; }
    virtual void settle(int ms) { (void)ms; }
    // Runs for a while and says what it cost: paints and ticks in that time, their mean and worst milliseconds.
    virtual std::string measured(int ms) { settle(ms); return {}; }
    // A menu as a popup at window point (x, y) (design px); returns the chosen command, "" when dismissed.
    // `barIndex` >= 0: a menu-bar menu (the host lets the pointer slide to the other titles: "\x01<i>").
    // barIndex: the title of the menu bar it opens from, -1 for none, kMenuToTheLeft for one that ends at x (a mirrored
    // interface opens its menus that way, its bar's too).
    virtual std::string popupMenu(const std::vector<draftui::MenuItem>& items, float x, float y, int barIndex) = 0;
    virtual void setCursor(Cursor c) = 0;
    // The timeline's own pointer (apps/shared/EditPointer.h). False when the host draws none: setCursor is used then.
    virtual bool setEditPointer(pointer::Edit) { return false; }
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

// The rows Effect Controls draws for one effect: the effect's board supplies the rows and their order, the engine
// supplies the parameters. "live:<index>" is a row the engine drives; "board:<label>" is a row it has nothing behind,
// which is drawn disabled with its reason rather than hidden. Declared here so a test can hold it to that.
std::vector<std::string> effectRowPlan(const qd::Json& spec, const std::vector<std::string>& engineLabels);
// FxNames.cpp: the board's name for a parameter and the engine's name for the same one, generated from the audit's own
// output. Declared here so the panel and the audit consult the same table.
const char* fxEngineName(const std::string& type, const std::string& board);

class Editor {
public:
    Editor(Host& host, Paths paths);
    ~Editor();
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    bool load(std::string& error);  // menus, tokens, workspace, recent projects
    void setTheme(const std::string& name);
    float interfaceScale() const;  // Preferences > Appearance: 1, or what the person chose
    // Appearance > Accent colour: the boards' amber (#F0A34A, the default) or the token blue. A list, so a third
    // colour is one entry, and it is the theme's mapping that applies it - no call site knows which one is chosen.
    struct AccentChoice {
        const char* label;
        const char* id;
    };
    static const std::vector<AccentChoice>& accentChoices();
    // The colours for a window that is not painted here (a menu, a question); empty: the boards' own colours.
    const std::function<Color(Color)>& palette() const { return m_colors; }
    static constexpr const char* kFromStart = "At playback end, return to beginning when restarting playback";
    static constexpr const char* kTransmit = "Show the picture on other monitors";
    static constexpr const char* kPlayRendered = "Play after rendering previews";
    static constexpr const char* kFocusEdits = "Set focus on the Timeline when performing Insert or Overwrite edits";
    static constexpr const char* kRestoreTabs = "Restore open sequences when opening projects";
    void openAtStart();  // Preferences > General > Show: Home, or the project worked on last
    bool lightTheme() const { return m_theme == "light"; }
    Color pictureAccent() const { return m_pictureAccent; }  // what the program's own pictures are drawn in; alpha 0: as they are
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
    // movingOnly: see Host::invalidateMoving. The canvas must still hold the last paint. Where that is not enough (a dialog,
    // a tooltip, a panel under way) the whole window is painted all the same.
    void paint(Canvas& c, float width, float height, bool movingOnly = false);
    bool paintedWholeForTests() const { return m_paintedWhole; }
    void newProjectForTests() { openDialog("new-project"); }
    void mouseDown(float x, float y, int button /* 0 left, 1 right */, bool dbl, unsigned mods);
    void mouseMove(float x, float y, unsigned mods, bool leftDown);
    void mouseUp(float x, float y, int button);
    void mouseLeave();
    // A panel in a window of its own (Undock Panel). The host keeps one window for each: it calls pointerOn before what the
    // pointer does in it, paintFloating to draw it, floatMoved when it has been moved, dockPanel when it is closed.
    struct Floating {
        std::string panel, title, beside;  // beside: a panel it was in a group with
        float x = 0, y = 0, w = 0, h = 0;  // on the screen; until it has stood there, in the program's window
        bool onScreen = false;
    };
    draftui::Rect leastWindow(const std::string& panel) const;  // how small the window of a floating panel may be made
    static bool isSoundWindow(const std::string& panel);  // the window of one sound effect
    std::vector<Floating> floating() const;  // the windows there should be now
    static constexpr std::string_view kOutput = "output:";  // a window that is only the picture, over the monitor of that id
    void setForeground(bool on);  // another program came to the front, or this one is back
    void paintFloating(draftui::Canvas& c, const std::string& panel, float width, float height);
    void pointerOn(const std::string& surface);
    void floatMoved(const std::string& panel, float x, float y, float w, float h);
    void dockPanel(const std::string& panel);
    void dragNow();  // what a pulled value has come to, before a picture is made
    bool dragsFar() const { return m_drag && m_drag->endless; }
    bool dragsAcross() const { return m_drag && m_carried != Carried::None; }  // what is in the hand can be let go in another window
    bool undockForTests(const std::string& panel) { return undock(panel); }
    void modifiers(unsigned mods);  // Ctrl, Shift or Alt went down or up while the pointer stands still
    void wheel(float x, float y, float notches, unsigned mods);
    void wheelAcross(float x, float y, float notches);  // > 0: to the right
    bool key(int vk, unsigned mods);
    float projectScrollForTests() const { return m_projectScroll; }
    bool inMotion() const;  // something is on its way: the window wants a frame with every one the screen shows
    void tick();  // ~60 Hz: playback, meters
    // A typed character (UTF-32) for the text field being edited; false when no field takes it.
    bool character(std::uint32_t cp);
    void command(const std::string& cmd);

    // Export progress / end, thumbnails ready (posted from worker threads through Host::post).
    bool exporting() const { return m_exporting; }
    void exportForTests() { exportMedia(); }
    void renderForTests(double from, double to) { renderPreviews(from, to); }
    bool rendering() const { return m_rendering; }  // the preview render on its worker
    // The window is closing: true when nothing is running. While an export or a render runs the person is asked once
    // whether to stop it; a yes stops it and closes the window as soon as it has let go (false until then).
    bool mayStopWork();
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
    int firstRunChoice() const { return m_firstRunWorkspace; }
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
    void pickMediaForTests(int item, unsigned mods) { pickMedia(item, mods); }
    std::size_t pickedCountForTests() const { return m_picked.size(); }
    std::pair<int, int> rowsForTests() {  // the Project panel's rows: files, and sequences
        int files = 0, sequences = 0;
        for (const auto& r : projectRows()) files += r.item >= 0, sequences += r.sequence;
        return {files, sequences};
    }
    bool putOnFileForTests(const std::string& type) { return putOnFile(type, "video"); }
    void remixForTests(qd_id clip, double seconds) { remixClip(clip, seconds, 0.5, 0.5); }
    void timelineViewMenuForTests(float x, float y) { timelineView(x, y); }
    void preferForTests(const std::string& page, const std::string& label, const std::string& value) { m_prefs[prefKey(page, label)] = value; }
    std::vector<std::string> mediaPathsForTests() const {
        std::vector<std::string> o;
        for (const auto& m : m_media) o.push_back(m.path);
        return o;
    }
    void openInSourceForTests(int i) { openInSource(i); sourceOpened(true); }
    void applyRenderBackend();  // the Graphics page's renderer choice, to the engine
    // The centre of a control as the last paint laid it out (design px): the picture hook clicks a control to open it.
    bool controlPoint(const std::string& id, float* x, float* y) const;
    // Press a control the way the mouse does - by running the handler the last paint registered for it - so a picture can
    // show what it opens without depending on where the control happens to be on screen.
    bool pressControl(const std::string& id);
    qd_id sequenceForTests() const { return m_seq; }
    void refreshForTests() { refresh(); }
    void openSequenceForTests(qd_id seq) { openSequence(seq); }
    const std::set<qd_id>& selectionForTests() const { return m_selected; }
    void openBinForTests(qd_id bin, const char* how) {
        m_prefs[prefKey("General", "Double-click")] = std::string(how);
        openBinAs(bin, 0);
    }
    void pickTransitionForTests(qd_id clip, bool out) { m_pickedTransition = {clip, out}, m_selected.clear(), refresh(); }
    draftui::Rect pictureForTests() const { return m_picture; }
    std::vector<std::pair<double, bool>> guidesForTests() const {
        std::vector<std::pair<double, bool>> all;
        for (const Guide& g : guides()) all.emplace_back(g.at, g.vertical);
        return all;
    }
    std::size_t clipCountForTests() const { return m_clips.size(); }
    struct PlacedClip { qd_id id; bool picture; double start, end; };
    std::vector<PlacedClip> placedForTests() const {
        std::vector<PlacedClip> out;
        for (const auto& c : m_clips) out.push_back({c.id, m_tracks[c.track].video, c.start, c.start + c.duration});
        return out;
    }
    qd_id clipIdAtForTests(std::size_t i) const { return i < m_clips.size() ? m_clips[i].id : 0; }
    void seekForTests(double t) { seek(t); }
    static double typedTimeForTests(const char* typed, double rate, double from) { return typedTime(typed, rate, from).value_or(-1); }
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
    bool clipEnabledForTests(qd_id clip) const {
        for (const auto& c : m_clips)
            if (c.id == clip) return c.enabled;
        return false;
    }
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
    std::vector<curve::Point> curveForTests(qd_id id, bool opacity) const {
        for (const auto& c : m_clips)
            if (c.id == id) return opacity ? c.opacityCurve : c.volumeCurve;
        return {};
    }
    std::vector<std::tuple<qd_id, bool, double, double>> transitionsForTests() const {
        std::vector<std::tuple<qd_id, bool, double, double>> out;
        for (const auto& t : m_transitions) out.push_back({t.clip, t.out, t.from, t.to});
        return out;
    }
    Rect fadeHandleForTests(qd_id id, bool out) const {
        for (const auto& c : m_clips)
            if (c.id == id) return fadeHandle(c, out);
        return {};
    }
    Rect lineAreaForTests(qd_id id) const {
        for (const auto& c : m_clips)
            if (c.id == id) return lineArea(c);
        return {};
    }
    // The control that is pressed and shows it, if there is one.
    std::optional<Rect> pressMarkForTests() const {
        for (const auto& h : m_hits)
            if (h.id == m_pressed) return pressMark(h);
        return std::nullopt;
    }
    std::vector<std::pair<std::string, Rect>> hitPlacesForTests() const {
        std::vector<std::pair<std::string, Rect>> out;
        for (const auto& h : m_hits) out.push_back({h.id, h.mirrored ? Rect{m_w - h.r.x - h.r.w, h.r.y, h.r.w, h.r.h} : h.r});  // where it is in the window
        return out;
    }
    draftui::Color clipColourForTests(qd_id id) const {
        for (const auto& c : m_clips)
            if (c.id == id) return clipLabel(c);
        return {};
    }
    void spectralMade(bool wait = false);  // the picture of the Spectral Repair panel
    void openSoundWindowForTests(qd_id owner, qd_id effect) { openSoundWindow(owner, effect); }
    // The fx mark of a clip: 0 as it came, 1 changed, 2 with effects, 3 both.
    int fxMarkForTests(qd_id id) const {
        for (const auto& c : m_clips)
            if (c.id == id) return (c.changed ? 1 : 0) + (c.fx ? 2 : 0);
        return -1;
    }
    std::pair<float, float> clipPointForTests(qd_id id) const {
        for (const auto& c : m_clips)
            if (c.id == id && c.track < m_tracks.size()) return {float(timeToX(c.start + c.duration / 2)), m_tlTracks.y + m_tracks[c.track].y + m_tracks[c.track].h / 2};
        return {-1, -1};
    }
    bool workingForTests() const { return m_rendering || m_exporting; }
    const std::string& keyedForTests() const { return m_keyed; }
    std::string typingForTests() const { return m_typing ? m_typing->id : std::string(); }
    std::string dialogForTests() const { return m_dialog ? m_dialog->kind : std::string(); }
    // A right-click menu as it would open now, by the start of its title.
    std::vector<draftui::MenuItem> contextItemsForTests(const std::string& name) {
        const draftui::Menu* m = m_menus.contextMenu(name);
        if (!m) return {};
        auto items = m->items;
        itemRows(items, name.rfind("CLIP", 0) == 0 ? "clip:" : "item:");
        bind(items);
        return items;
    }
    double positionForTests() const { return m_position; }
    double fpsForTests() const { return m_fps; }
    void nextTimeShownForTests() { nextTimeShown(); }
    qd_id addTitleForTests(const std::string& t) { return addTextLayer(t, false); }
    double readTimeForTests(const char* typed) const { return readTime(typed, m_fps, 0).value_or(-1); }
    std::vector<draftui::MenuItem> submenuForTests(const std::string& label) {
        auto rows = submenuRows(label);
        bind(rows);
        return rows;
    }
    bool playingForTests() const { return playing(); }
    std::string shownTimeForTests(double t) const { return shownTime(t); }
    Rect clipLineAreaForTests(qd_id id) const {
        for (const auto& c : m_clips)
            if (c.id == id) return lineArea(c);
        return {};
    }
    std::string searchForTests() const { return m_search; }
    float fieldStartForTests() const { return m_fieldStart; }
    std::string shortcutForTests(const std::string& command) const { return shortcutOf(command); }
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
    // where the last paint put things on the timeline
    void settleForTests() { rollOn(1e9); m_flow.finish(); sourceOpened(true); scopesMeasured(true); lookMade(true); while (m_view.on()) { const auto v = m_view.step({1 / m_pxPerSec, m_scrollSec}, {}, 1, true); m_pxPerSec = 1 / v.perPixel; m_scrollSec = v.scroll; } }
    std::pair<int, int> coveredForTests() const { return m_covered; }
    float movedForTests(const std::string& key, float target) { return m_flow.to(key, target); }
    float tabLineForTests(const std::string& panel) {  // where the line under its group's tabs is now
        const Group* g = groupOf(panel);
        return g ? m_tabLine[g->stack] : -1;
    }
    bool travellingForTests() const { return m_view.on(); }
    std::string saidForTests() const { return m_said; }
    std::string hintForTests() const { return hintText(); }
    std::set<qd_id> selectedForTests() const { return m_selected; }
    float timeXForTests(double t) const { return float(timeToX(t)); }
    float trackYForTests(qd_id id) const {
        for (const auto& t : m_tracks)
            if (t.id == id) return m_tlTracks.y + t.y + t.h * 0.7f;
        return -1;
    }
    float trackHeightForTests(qd_id id) const {
        for (const auto& t : m_tracks)
            if (t.id == id) return t.h;
        return 0;
    }
    qd_id trackForTests(const std::string& label) const {
        for (const auto& t : m_tracks)
            if (t.label == label) return t.id;
        return 0;
    }
    qd_id trackOfForTests(qd_id clip) const {
        for (const auto& c : m_clips)
            if (c.id == clip && c.track < m_tracks.size()) return m_tracks[c.track].id;
        return 0;
    }
    // Sign-in: the release build opens only signed in (QD_REQUIRE_SIGN_IN); tests set it.
    void requireSignIn(bool on) { m_requireSignIn = on; updateGate(); }
    bool checkedForTests(const std::string& cmd) const { return checked(cmd); }
    std::vector<std::string> eventsForTests() const {
        std::vector<std::string> all;
        for (const auto& e : m_events) all.push_back(e.title);
        return all;
    }
    int accountGate() const { return m_gate; }
    bool signInShown() const { return m_requireSignIn && m_gate != 0; }
    void startSandbox();  // the isolated media checker, on a thread of its own; once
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
        // body) - not a control. A container never takes the pressed look.
        bool container = false;
        Cursor cursor = Cursor::Arrow;
        std::function<void(const Mouse&)> down, dbl, right;
        std::function<void(float notches, unsigned mods)> wheel;
        // Tooltip (board Tooltips): title, keys, a line of description, why it is disabled (amber)
        std::string tip, tipKeys, tipBody, tipWhy;
        float round = 4;  // its corners, for the ring of the keyboard
        bool number = false;  // it is typed in with one press, and Tab goes from one to the next
        bool gives = false;  // it shows a press itself: it goes back under the finger (Pressed)
        bool mirrored = false;  // drawn from the right: its place, and the pointer it is given, count from there
    };
    std::optional<Rect> pressMark(const Hit& h) const;
    struct Drag {
        std::function<void(const Mouse&)> move;
        std::function<void(const Mouse&)> up;
        Cursor cursor = Cursor::Arrow;
        // A control that may be taken in hand: pressed and let go in one place it goes on following the pointer until
        // the next press. cancel gives back what was there (Escape).
        bool stays = false, inHand = false;
        // A value that is pulled. The mouse tells of its moves far more often than the screen shows a picture, and each value
        // makes a frame: so the last place alone is acted on, once for each picture. endless: a number, which has no end to
        // its track - the pointer goes on from the other side of the screen.
        bool paced = false, due = false, endless = false;
        bool mirrored = false;  // begun in a mirrored panel, whose places it goes on reading
        float x0 = 0, y0 = 0;
        std::function<void()> cancel;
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
        std::string name;  // the one it was given, or nothing
        int colour = 0;  // its colour, 1..16; label is its short name
        bool video = true, muted = false, locked = false, solo = false, target = false, synced = true;
        double volumeDb = 0, pan = 0;  // Audio Track Mixer
        float y = 0, h = 0;  // in the timeline's track area
    };
    struct ClipView {
        qd_id id = 0;
        std::string name, kind;
        double start = 0, duration = 0, sourceIn = 0;
        double keepIn = 0, keepOut = 0;  // Restrict Trims to Subclip: the part of the file its edges stay in; 0: all of it
        std::string media;
        std::vector<std::pair<double, double>> pieces;  // music that was remixed: from .first of the new sound on, .second of the file
        std::vector<std::array<double, 5>> repairs;  // sounds taken out: from and to in the file, lowest and highest pitch, how much
        double pictureLate = 0;  // while one piece of it is drawn: how far into the clip that is
        qd_id nested = 0;  // the sequence it shows
        std::size_t track = 0;
        bool fx = false;       // it carries effects: of the picture, or of the sound on a sound track
        bool changed = false;  // its place, size, opacity or level is not as it was
        int channels = 0;      // Audio Channels: 0 as recorded, 1 left, 2 right, 3 swapped, 4 mono
        bool adjusts = false;  // a clip used as an adjustment layer: it can be itself again
        bool enabled = true;
        double speed = 1;                      // board ClipTypes: "[150 %]", "[-100 %]" when reversed
        bool reverse = false, remapped = false;
        qd_id group = 0;
        qd_id link = 0;  // what its picture and its sound share
        int label = 0;  // its own colour, 1..16
        int soundKind = -1;  // what Essential Sound was told it is: speech, music, an effect, a place
        double volumeDb = 0;
        double opacity = 1;
        double fadeIn = 0, fadeOut = 0;
        struct Mix { std::string type; double duration = 0, before = 0; };
        Mix transIn, transOut;  // the transitions at its two ends
        std::vector<curve::Point> volumeCurve, opacityCurve;
        std::vector<speed::Key> speedKeys;  // Time Remapping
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
        bool held = false;     // Restrict Trims to Subclip
        bool sub = false;      // a subclip: `duration` seconds of the file from `in`
        double in = 0;
        double assumedFps = 0, fileFps = 0;  // Interpret Footage: the rate it is read at (0: its own), and its own
        bool ignoreAlpha = false, invertAlpha = false;
        float x = -1, y = -1;  // its place in the freeform view, in tiles
    };
    struct BinView {
        qd_id id = 0, parent = 0;
        std::string name;
        std::string search;  // a search bin shows what matches these words
    };
    // One row of the Project panel's list view (board ProjectList): a bin, or an item with its six columns.
    struct ProjectRow {
        int depth = 0;
        bool bin = false;
        qd_id id = 0;
        int item = -1;  // index into m_media
        bool sequence = false;  // id is a sequence of the project
        std::string name, rate, start, end, duration, video, codec;
        bool offline = false;
        double rateNum = 0, startNum = 0, seconds = 0;
        long long pixels = 0;
    };
    struct SequenceView {
        qd_id id = 0;
        std::string name;
        int width = 0, height = 0;
        double fps = 25, duration = 0;
        bool picture = false, sound = false;
    };
    std::vector<SequenceView> m_sequences;
    qd_id m_pickedSequence = 0;   // selected in the Project panel
    bool m_nestDrops = true;      // a sequence dropped into another goes in as one clip; off: as the clips it holds
    struct Thumb {
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
        double seconds = 0;  // how long the file is, where somebody shows it
        bool asked = false;
        std::uint64_t stamp = 0;
    };
    // A monitor's picture as it lies on the graphics card (0: it is in memory, in m_frame or m_src.frame).
    struct CardPicture { void* handle = nullptr; unsigned long long serial = 0; };
    struct SourceMonitor {
        std::string path, name;
        double duration = 0, position = 0, in = -1, out = -1, fps = 25;
        double split[4] = {-1, -1, -1, -1};  // the picture's own in and out, the sound's own in and out (Mark Split); -1: none
        double base = 0;  // where in the file it begins: a subclip's start
        bool held = false;  // and clips made of it stay in it
        qd_project* project = nullptr;
        qd_id seq = 0;
        qd_playback* pb = nullptr;
        std::vector<std::uint8_t> frame;
        int w = 0, h = 0;
        int wide = 1920, high = 1080;  // the file's own; w and h are the picture's as it is made now
        long long index = -2;
        CardPicture onCard;
        unsigned long long picture = 0, seen = 0;  // as m_framePicture and m_seenPicture
        bool hasVideo = false, hasAudio = false;
        bool offline = false;  // the project's media is not on this computer (board States: Media Offline)
    };

    void applyLanguage();  // reads the two switches from the preferences; paint() calls it every frame

    // ---- drawing helpers (Ui.cpp)
    Color T(Color c) const;
    // A colour on its way from one of the boards' to another. Each end goes through the theme by itself, for a colour in
    // between is in no table; so everything that takes a board's colour takes one of these as well.
    struct Ink {
        Color rest{}, there{};
        float t = 0;
        Ink(Color c) : rest(c), there(c) {}
        Ink(Color from, Color to, float at) : rest(from), there(to), t(at) {}
    };
    Color T(const Ink& i) const { return i.t <= 0 ? T(i.rest) : i.t >= 1 ? T(i.there) : blend(T(i.rest), T(i.there), i.t); }
    // The colour of the window's own gap between panels. Not run through T(): the theme map moves a colour to the same
    // step of the other ramp, and there is no step below the darkest one, so a near-black gap would come out white on the
    // light theme. The relationship is what has to hold - the gap darker than the panel and darker than a picture's
    // margin - and each theme gets the value that gives it.
    Color gutter() const;
    void text(std::string_view s, const Rect& r, float size, const Ink& c, int weight = 400, int align = 0, bool mono = false);
    void ownText(std::string_view s, const Rect& r, float size, const Ink& c, int weight = 400, int align = 0, bool mono = false);
    float measure(std::string_view s, float size, int weight = 400, bool mono = false);
    bool own(std::string_view s) const;  // a name typed by a person: shown as it is
    bool m_own = false;
    void icon(std::string_view name, const Rect& r, const Ink& c);
    // An icon drawn beside a label is centred on the label's ink, never on the row or the button it sits in: the
    // label's ink is centred in its own text box (Canvas::text), so the label's centre is that box's centre, and the
    // icon is placed on that same line. One rule, one place - every control that draws a mark beside a label uses it.
    void iconOnLabel(std::string_view name, float x, const Rect& labelBox, float size, const Ink& c);
    bool hot(const std::string& id) const { return m_hover == id; }
    // ---- motion (Moves.cpp): what the pointer and the hand do to a control, on its way there and back.
    float over(const std::string& id) { return stepped(m_flow.to(id, hot(id) ? 1.f : 0.f)); }
    float held(const std::string& id) { return m_flow.to(id + "/held", m_pressed == id ? 1.f : 0.f); }
    Ink lit(const std::string& id, Color under, Color rest) { return {rest, under, over(id)}; }  // `under` the pointer
    void hoverGround(const std::string& id, const Rect& r, float radius, Color c, bool can = true);
    // The one slider of the program: a thin line, open around the ring that stands at `k` (0..1). Nothing is filled: the
    // number beside it says how much. `paint` colours a line that leads somewhere (blue to orange), by place 0..1.
    void sliderMark(const std::string& id, float x0, float x1, float cy, double k, bool can = true, const std::function<Color(double)>& paint = {});
    // The triangle of something that opens: it turns from the side to down.
    void chevron(const std::string& id, bool open, const Rect& r, const Ink& c);
    // The box of a field that is typed in, and a picker: its ground, the words from `lead` on, its arrow. The size of both
    // follows their height (Component.h). The place of the picker is handed back, for what a press on it does.
    void fieldBox(const std::string& id, const Rect& r, bool editing, bool round = false);
    float pickerWidth(std::string_view shown, float height);  // as wide as its words need
    Hit& picker(const std::string& id, const Rect& r, std::string_view shown, bool can = true, float lead = 0);
    void switchMark(const std::string& id, const Rect& track, bool on, bool enabled);
    // The line under the chosen one of several, or the ground behind it: it goes over to the next one chosen. `in` is what
    // it belongs to; the place is kept from there, so a panel that is moved takes its line along at once.
    Rect chosenPlace(const std::string& key, const Rect& in, const Rect& place);
    // While it lives, what is drawn is a control that goes back under the finger.
    struct Pressed {
        Canvas* c = nullptr;
        Pressed(Editor& e, const std::string& id, const Rect& r);
        ~Pressed() { if (c) c->popMoved(); }
        Pressed(const Pressed&) = delete;
        Pressed& operator=(const Pressed&) = delete;
    };
    // Few steps between two colours: an icon is made once for each colour it is drawn in.
    static float stepped(float t) { return std::round(t * 8) / 8; }
    Flow m_flow;
    std::vector<Flow::Clock::time_point> m_groupMoves;  // until when something in each of m_groups moves
    std::vector<char> m_groupStale;                     // to be painted once more: the pointer came or went, or the last step
    Flow::Clock::time_point m_restMoves{};              // the same for everything that is not in a group
    bool m_restStale = false;
    Flow::Clock::time_point m_floatMoves{};             // and for the panels in windows of their own
    bool flowing();                                     // tick: whether a paint is due for any of it
    void hovered(const std::string& from, const std::string& to);
    // The keyboard in a dialog: Tab goes from one control to the next, Shift+Tab back, Space and Enter do what a press
    // does. The one it is on has a line round it; the pointer takes the line away.
    std::string m_keyed;
    std::size_t m_dialogHits = 0;  // where the dialog's own places begin in the hit list
    bool keyedKey(int vk, unsigned mods);
    void paintKeyed();
    Hit& hit(const Rect& r, std::string id, Cursor cursor = Cursor::Arrow);
    bool iconButton(const std::string& id, std::string_view iconName, const Rect& r, float iconSize, const Ink& c,
                    std::function<void()> action, bool on = false, Color onFill = {0});
    void dropdown(const std::string& id, const Rect& r, std::string_view label, std::function<void()> open);
    void beginStep();
    void endStep();
    void startDrag(std::function<void(const Mouse&)> move, std::function<void(const Mouse&)> up, Cursor cursor);
    std::string menu(const std::vector<draftui::MenuItem>& items, float x, float y);

    // ---- frame (Frame.cpp)
    void paintHome(float w, float h);
    // FirstRun.cpp: the one step of board FirstRun that is drawn (Workspace), and the end of it.
    void paintFirstRun(float w, float h);
    void paintFirstRunCard(int i, const Rect& r, float in, double t);
    // A stretch of a timeline as the timeline draws one, playing at `at` of an eight-second loop.
    struct DemoClip { double from, to; const char* name; const char* photo; };  // photo: the picture along the clip, or none
    struct DemoTrack { const char* label; float h; int colour; const std::uint8_t* sound; std::vector<DemoClip> clips; };  // colour: of kLabels
    void paintDemoTimeline(const Rect& r, const std::vector<DemoTrack>& tracks, double at, float show);
    void paintDemoColour(const Rect& panel, float show);
    void gradeDemo(double t);  // the photo of the Color card through its three wheels
    void paintLook(float x0, float x1, float& y);
    void paintLumetriSettings(const Rect& b);
    void drawColourWheel(const Rect& w, double dx, double dy, const std::function<Color(Color)>& tone);
    bool firstRunKey(int vk);
    void finishFirstRun(bool skipped);
    bool m_firstRun = false;
    int m_firstRunWorkspace = 0;
    bool m_firstRunTips = true;
    struct FirstRunView {  // how far each of the four has opened, and since when the screen is up
        bool on = false;
        std::chrono::steady_clock::time_point since{}, last{};
        std::array<float, 4> open{};
        // The Color card's picture: read off the interface thread, graded again whenever the wheels have moved.
        struct Photo { std::vector<std::uint8_t> px; int w = 0, h = 0; };
        std::future<Photo> reading;
        Photo flat, graded;
        std::vector<std::uint8_t> parade;
        std::array<std::array<double, 2>, 3> wheel{}, made{{{9, 9}, {9, 9}, {9, 9}}};  // where they stand; what `graded` was made with
        std::uint64_t stamp = 0;
        bool held = false;  // the person has taken a wheel: they stay where they are put
    } m_firstRunView;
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
    // Workspace.cpp: panels moved by hand, and workspaces saved, reset, deleted and locked
    bool workspaceLocked() const;
    const Group* groupOf(const std::string& panel) const;
    void carryPanels(std::vector<std::string> panels, const Mouse& m);
    void findDrop(const Mouse& m);
    void dropCarried();
    void paintCarried(docking::Clock::time_point now);
    void cornerHits();
    std::vector<std::string> ownWorkspaces() const;
    void keepWorkspace();
    void keepWorkspaceAs(const std::string& name);
    void resetWorkspace();
    void deleteWorkspace(const std::string& name);
    bool workspaceCall(const std::string& method, const std::string& extra);
    void switchWorkspace(const std::string& name);

    // ---- panels (Panels.cpp)
    void paintPanel(const std::string& id, const Rect& body);
    void paintPanelBody(const std::string& id, const Rect& body);
    std::map<std::string, std::pair<int, double>> m_paintCost;  // a scripted run's ui.perf: paints and ms by panel
    bool m_measure = false;
    // Color and Audio workspaces (ColorAudio.cpp)
    void paintLumetri(const Rect& b);  // LumetriPanel.cpp
    std::string effectText(const std::string& type, const std::string& key) const;
    void setEffectNumber(const std::string& type, const std::string& key, double v);
    // ---- Color Mode (ColorMode.cpp: the controls, the scope, the clips; ColorMasks.cpp: masks and the numbers)
    struct GridPicture {
        std::vector<std::uint8_t> px;
        int w = 0, h = 0, high = 0;
        unsigned edit = 0;
        std::string file;
    };
    struct ColorMode {
        qd::Json info;               // clip.get of what is graded, read at every paint that shows it
        qd_id clip = 0, effect = 0, mask = 0;
        bool sequence = false;       // the sequence's own grade, not the clip's
        int part = 0, hue = 0;       // which tones, which colour
        std::string tool = "select", maskTool = "ellipse";
        std::string knob, knobKey, knobSide;  // the control in hand
        std::vector<double> suggested;        // the colours of the picture
        std::string copied;                   // an adjustment
        bool any = false;            // the masks of any effect are worked on, from Effect Controls
        bool direct = true;          // masks are shown on the picture and answer there
        bool colourTab = true;       // Properties shows the grade
        bool lasso = true, take = true;
        std::vector<draftui::Canvas::Point> lassoLine;
        std::vector<std::array<double, 6>> path;  // a pen mask being drawn: point, handle in, handle out
        std::optional<std::pair<Mouse, Mouse>> rubber;
        float scroll = 0, gridScroll = 0, propScroll = 0, propLength = 0;
        std::vector<std::uint8_t> hud, view;
        std::string hudKey, viewKey;
        unsigned hudStamp = 0;
        int viewW = 0, viewH = 0;
        std::map<qd_id, GridPicture> pictures;
    } m_cm;
    struct ColourWork;
    std::shared_ptr<ColourWork> m_colourWork;
    unsigned m_editStamp = 0, m_pictureStamp = 0;  // edits; frames shown on the Program monitor
    bool m_fineValue = false;
    bool m_tenths = false;  // the numbers of a grade: 0.0
    void paintColorControls(const Rect& b);
    void paintColourHud();
    void paintClipGrid(const Rect& b);
    void paintMasksOnPicture();
    float paintMaskList(const qd::Json& effect, qd_id fx, float labelX, float right, float y);
    void workOnMasks(qd_id fx);
    void paintMaskTools(qd_id fx, float x, float cy);
    void maskMenu(qd_id id, float x, float y);
    std::string m_maskKept;  // a copied mask
    void paintColourProperties(const Rect& b);
    const GridPicture* gridPicture(const ClipView& c, int high, bool& one);
    bool colourMode() const;  // its controls are on the screen
    qd_id colourClip() const;
    void readColour(bool force = true);
    std::tuple<qd_id, qd_id, unsigned, long long, bool> m_colourReadKey{0, 0, ~0u, -1, false};
    qd::Json readClip(qd_id clip) const;
    const qd::Json* colourEffect() const;
    const qd::Json* colourMask() const;
    double colourValue(const std::string& key, double rest) const;
    qd_id colourAdjust();
    void setColour(const std::string& key, double v);
    void colourChanged();
    std::vector<double> colourHues() const;
    void keepHues(const std::vector<double>& hues);
    void addHue(double hue);
    void removeHue(std::size_t i, const std::vector<double>& hues);
    void addAdjustment(const char* name = nullptr);
    void pasteAdjustment(const std::string& kept, int at = -1);
    void adjustmentMenu(qd_id effect, bool on, float x, float y);
    void addMenu(float x, float y);
    void autoColour();
    void holdKnob(const char* id, const std::string& key, const std::string& side, double v, double s, const Mouse& m);
    bool putMasks(const std::function<void(qd::Json::Array&)>& change);
    void addMask(const std::string& kind, const std::string& shape, const qd::Json& key);
    void removeMask(qd_id id);
    void changeMask(const char* key, const qd::Json& value);
    void setMaskKey(const std::vector<std::pair<const char*, double>>& values);
    void setMaskShape(const std::string& shape);
    void setMaskValue(const char* what, double v);
    double maskClock() const;
    void pickedForMask(const std::string& what, float x, float y);
    void maskColour(const std::string& what, double r, double g, double b);
    void findObject(const std::vector<std::pair<double, double>>& points, bool take);
    void trackMask(int way);  // -2 to the start, -1 a frame back, 0 both ways, 1 a frame on, 2 to the end
    void closePath();
    bool colourKey(int vk);
    void colourTick();
    void stopColourWork();
    draftui::Color faint(draftui::Color c) const;
    void diamondAt(const std::string& id, float cx, float cy, bool on, bool some, std::function<void()> act);
    void numberCell(const std::string& id, float x, float cy, double v, const char* unit, double lo, double hi, double perPx, std::function<void(double)> set);
    void rangeStrip(const std::string& id, const char* label, const Rect& r, double lo, double hi, double soft, const std::function<draftui::Color(double)>& paint, std::function<void(double, double, double)> put);
    bool playing() const { return m_pb && qd_playback_is_playing(m_pb); }

    void makeItem(const std::string& kind);  // ItemCommands.cpp: bars, black, a matte, a leader, an adjustment layer
    bool colourMatte(int item);
    std::vector<draftui::MenuItem> newItemRows(bool all) const;
    void pickColour(const std::string& what);
    void colourPicked(float x, float y);
    void applyAuto(double intensity);
    struct AutoTone { qd_id clip = 0; qd_tone tone{}; double intensity = 50; };
    std::optional<AutoTone> m_auto;
    // A colour taken from the clip's picture before an effect (Effect Controls' dropper): of which clip, before which effect.
    struct Picked {
        qd_id clip = 0, effect = 0;
        std::function<void(const std::array<double, 3>&)> take;
    } m_colourTaker;
    void paintEffectPoints();  // the places an effect's settings name, on the picture, to be pulled there
    bool clipPoint(float x, float y, double& px, double& py) const;  // a place on the Program monitor, in the clip's picture
    bool screenPoint(double px, double py, float& x, float& y) const;
    // ColourPicker.cpp
    struct ColourPick {
        std::array<double, 3> first{}, now{};    // straight sRGB
        double hue = 0, sat = 0, value = 0;      // kept apart, so a grey keeps its hue while it is looked for
        std::string hex;
        std::function<void(const std::array<double, 3>&)> set;
    } m_colourPick;
    void pickFrom(const std::array<double, 3>& now, std::function<void(const std::array<double, 3>&)> set);
    void colourPicking(const std::array<double, 3>& to, bool figures);
    void paintColourPicker(const Rect& card);
    void closeColourPicker(bool keep);
    std::string m_pick;                          // what the next click on the picture is for: "wb", "key", or nothing
    Rect m_picture{0, 0, 0, 0};                  // the frame on the Program monitor
    std::pair<std::string, int> m_curveHeld{"", -1};
    int m_curveChannel = 0;
    float m_lumScroll = 0, m_lumLength = 0;
    bool m_lumSettings = false, m_lumThree = false;  // the panel's second page; HSL Secondary corrected with three wheels
    // The look on the clip's own picture: made beside the interface, the last one shown until the next is ready.
    struct LookPicture {
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
        std::string key;
    };
    struct LookWork {
        LookPicture picture;
        std::thread thread;
        std::atomic<bool> done{false};
        ~LookWork() { if (thread.joinable()) thread.join(); }
    };
    LookPicture m_look1;
    std::unique_ptr<LookWork> m_lookWork;
    unsigned m_lookStamp = 0;
    void lookMade(bool wait = false);
    std::map<int, std::vector<std::uint8_t>> m_wheels;  // the ring of a colour wheel, by its size in pixels
    void paintScopes(const Rect& b);
    // TrackMixer.cpp
    void paintAudioMixer(const Rect& b);
    static const qd::Json& soundEffects();  // every sound effect: type, name, category
    void paintKnob(const std::string& id, float cx, float cy, float radius, double t, bool fromMiddle, bool live, std::function<void(double)> set,
                   std::function<void()> let, std::function<void()> home, bool ring = false);
    struct StripLevel { std::array<float, 2> heard{}, now{}, held{}; };
    std::map<qd_id, StripLevel> m_stripLevels;
    void paintFader(const std::string& grip, float left, float ft, float fb, double db, const StripLevel& l, std::function<void(double)> put, std::function<void()> let);
    float m_clipMixerX = 0, m_clipMixerY = 0;
    std::set<qd_id> m_clipWrites;  // the tracks whose clips keep what the Clip Mixer's fader does as keyframes
    struct Riding {  // a level that is being written while the sequence plays
        qd_id strip = 0;
        bool pan = false;
        int mode = 0;
        double from = 0, last = 0, value = 0;
        std::vector<double> points;  // time, value, time, value...
        bool byHand = false;
    };
    std::vector<Riding> m_riding;
    bool m_mixerPlaying = false;
    void moveLevel(const qd::Json& strip, bool pan, double v);
    void releaseLevel(qd_id strip, bool pan);
    void endRide(std::size_t i);
    bool mixerTick(bool playing);
    std::chrono::steady_clock::time_point m_mixerSeen{};
    std::map<qd_id, std::pair<int, int>> m_mixerPick;  // which slot of a strip is set below, and which of its settings
    float m_mixerX = 0, m_mixerY = 0;
    qd_id m_armed = 0;  // the track the mixer records on
    // SoundWindow.cpp: a window for one sound effect of a clip or of a strip
    struct SoundParam {
        std::string label;
        double value = 0, first = 0;  // first: what it came with
        audiofx::Limits limits;
        bool keyed = false;
    };
    struct SoundView {
        qd_id owner = 0, effect = 0;
        bool strip = false, on = true;  // the owner is a strip of the mixer, not a clip
        std::string type, name, place;
        int number = 0;       // its place among the owner's effects
        double local = 0;     // the playhead, in the owner's own time
        std::vector<std::string> order;
        std::map<std::string, SoundParam> params;
    };
    std::optional<SoundView> soundView(qd_id owner, qd_id effect) const;
    void openSoundWindow(qd_id owner, qd_id effect);
    std::string soundWindowTitle(const std::string& panel) const;
    void closeLostSoundWindows();
    unsigned m_soundStamp = 0;
    void paintSoundWindow(const std::string& panel, const Rect& b);
    void paintAnalogDelay(const SoundView& v, const Rect& r);
    void paintHardLimiter(const SoundView& v, const Rect& r);
    void paintMultiband(const SoundView& v, const Rect& r);
    struct PitchGraph {  // pitch across, level up
        draftui::Rect in;
        double lo, hi;
        float x(double hz) const;
        float y(double db) const;
        double hz(float at) const;
        double db(float at) const;
    };
    PitchGraph paintPitchGraph(const SoundView& v, const Rect& r, double lo, double hi, const std::function<double(double)>& level);
    void pitchNode(const SoundView& v, const PitchGraph& g, const std::string& name, const std::string& hz, const std::string& gain, const std::string& width, bool on);
    void bandColumn(const SoundView& v, const Rect& r, const std::string& name, const std::array<std::string, 3>& keys, const std::string& on);
    void paintParametricEq(const SoundView& v, const Rect& r);
    void paintNotches(const SoundView& v, const Rect& r);
    void paintScientific(const SoundView& v, const Rect& r);
    void paintFftFilter(const SoundView& v, const Rect& r);
    void paintMastering(const SoundView& v, const Rect& r);
    float paintFilterLine(const SoundView& v, const Rect& r);
    static std::pair<float, float> soundWindowRoom(const std::string& type);
    void paintDynamicsCurve(const SoundView& v, const Rect& r);
    void paintGraphicEq(const SoundView& v, const Rect& r);
    void sendSound(const SoundView& v, const std::string& key, double value);
    void soundSlider(const SoundView& v, const std::string& key, const std::string& label, const Rect& r);
    void soundSwitch(const SoundView& v, const std::string& key, const std::string& label, float x, float y);
    void soundRadio(const std::string& id, float x, float y, bool on, const std::string& label, std::function<void()> pick);
    struct SoundSpectrum {
        std::vector<float> db;
        double position = -1;
        unsigned stamp = 0;
        bool after = false;
        std::chrono::steady_clock::time_point made{};
    };
    std::map<qd_id, SoundSpectrum> m_spectra;
    const std::vector<float>& soundSpectrum(const SoundView& v, bool after);
    std::map<qd_id, float> m_soundScroll, m_soundLine;  // how far down, and what the line over the sliders takes
    std::map<qd_id, bool> m_soundTab;  // Dynamics Processing: Settings instead of the curve
    std::map<qd_id, int> m_soundPoint;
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
    // SoundRack.cpp
    std::vector<draftui::MenuItem> soundEffectRows();
    void paintSoundRack(const Rect& b, bool ofTrack);
    qd_id m_rackTrack = 0;
    float m_rackScroll = 0;
    // ProjectJobs.cpp
    static bool isJobDialog(std::string_view kind);
    void eachGraphic(const std::function<void(qd_id seq, qd_id clip, qd::Json& graph)>& each) const;
    bool jobCommand(const std::string& cmd);
    std::optional<bool> jobEnabled(const std::string& cmd) const;
    std::string jobWhy(const std::string& cmd) const;
    void exportTemplate();
    void paintJobDialog(const Rect& card);
    void acceptJob();
    // GraphicLayers.cpp
    float m_graphicScroll = 0, m_graphicLength = 0;
    qd_id m_layer = 0;  // the chosen layer of the chosen graphic
    std::vector<qd::Json> layersOf(qd_id clip) const;
    bool setLayers(qd_id clip, const std::vector<qd::Json>& layers);
    qd::Json newLayer(const std::string& kind) const;
    void addLayer(const std::string& kind);
    qd_id putLayer(const qd::Json& made, const std::string& kind);
    bool drawsOnPicture() const;
    void paintDrawTools(const Rect& seen);
    void finishPath();
    std::vector<std::array<double, 6>> m_drawPath;  // what the pen has drawn: point, handle in, handle out, in the frame's pixels
    std::optional<std::pair<Mouse, Mouse>> m_drawBox;
    // PictureHands.cpp: a clip or a layer taken on the program's picture, and words written there
    struct PictureHold {
        qd_id clip = 0;
        qd::Json info, node;                              // node: the layer of a graphic; null: the clip itself
        std::array<double, 6> way{};                      // from the clip's picture to the window
        std::array<std::array<double, 2>, 4> corner{};    // on the window, from the top left one round
        std::array<double, 2> pivot{};                    // what it turns and grows about
    };
    struct Words {
        qd_id clip = 0, layer = 0;
        qd_project* project = nullptr;
        std::string text, sent;
        std::size_t caret = 0, anchor = 0;  // what is chosen runs from one to the other
        std::vector<std::pair<std::string, std::size_t>> steps;  // for Undo while writing
        bool made = false;   // the layer came with it: nothing written, nothing left
        bool alone = false;  // and the clip with the layer
        bool aside = false;  // the keyboard is in a panel or a dialog for a moment
    };
    std::optional<Words> m_writing;
    bool m_layerInHand = false;  // the chosen layer, not the clip as a whole
    std::array<std::optional<float>, 2> m_heldLines;  // the lines of the frame what is held lies on
    std::array<double, 6> placeOnPicture(const qd::Json& info) const;
    qd::Json clipJson(qd_id clip) const;
    // Effect Controls on the clip's file: what is put on it there is seen wherever the file is used.
    qd_id m_fileOf = 0;       // the clip whose file it is; 0: the clip itself
    qd::Json readClipInfo();  // of the first selected clip, or, on its file, of what holds the file's effects
    bool onFile() const { return m_clipInfo.isObject() && m_clipInfo.at("ofFile").asBool(false); }
    const std::vector<std::string>& fontNames();  // every family there is
    std::optional<std::array<std::array<double, 2>, 5>> layerCorners(qd_id clip, const qd::Json& node) const;
    qd_id clipInHand() const;
    std::pair<qd_id, qd_id> seenAt(float x, float y) const;
    std::optional<PictureHold> pictureHold() const;
    void putHeld(const PictureHold& h, const char* key, double x, double y);
    void heldChanged();
    std::array<double, 2> snapHeld(const std::array<std::array<double, 2>, 4>& corner, std::array<double, 2> by, unsigned mods);
    void pressPicture(const Mouse& m);
    void pullPictureSide(int which, const Mouse& m);
    void turnPicture(const Mouse& m);
    std::vector<std::array<double, 6>> knotsOf(const PictureHold& h) const;
    void putKnots(const PictureHold& h, const std::vector<std::array<double, 6>>& knots);
    void paintWay(const PictureHold& h);
    void setWayKind(int kind);
    std::size_t m_wayStop = 0;  // the keyframe on the way whose handles are shown
    void paintKnots(const PictureHold& h);
    std::size_t m_knot = 0;  // the point whose curve is shown
    void paintPictureHands();
    void beginWords(qd_id clip, qd_id layer, bool made = false);
    void endWords();
    void wordsChanged();
    void sendWords();
    std::vector<std::array<double, 8>> wordPlaces() const;
    std::optional<std::size_t> letterNear(float x, float y) const;
    void placeInWords(const Mouse& m);
    void paintWords();
    bool wordsKey(int vk, unsigned mods);
    std::optional<std::pair<std::size_t, std::size_t>> chosenLetters(qd_id layer) const;
    void takeWords();
    void dressWords(std::size_t at);
    std::optional<qd::Json> writtenLayer() const;
    struct { std::string text, looks; } m_copiedWords;  // of the last words that were copied from the picture
    std::optional<std::size_t> kernPlace() const;
    double kernNow() const;
    void setKern(double to);
    void kernBy(double step);
    int layerAt(const std::vector<qd::Json>& layers) const;  // where the chosen one is among them, or -1
    void selectGraphic(const std::string& which);
    qd::Json textStyles() const;
    qd::Json styleOf(const qd::Json& node) const;
    int followStyle(const std::string& name);
    void styleMenu(qd_id clip, const qd::Json& node, float x, float y);
    std::vector<std::string> m_fontNames;
    void openFontList(const std::string& now, std::function<void(const std::string&)> done);
    void paintFontList(const Rect& card);
    float paintLayers(const Rect& b, float top, qd_id clip);
    void alignLayer(qd_id clip, qd_id node, const std::string& way);
    void pinLayer(qd_id clip, qd_id node, const std::string& to, int edges);  // to: a layer's id, "frame", or "" for none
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
    struct KeyAt { qd_id clip = 0, effect = 0; std::string prop; double time = 0; };  // as the engine is asked for it
    struct KeySpot { KeyAt at; float x, y; };
    struct KeyCopy { KeyAt from; std::string type; double after = 0; int kind = 0; std::vector<double> values; std::array<double, 4> ease; };
    std::vector<KeyAt> m_chosenKeys;          // the ones that are chosen
    std::vector<KeySpot> m_keySpots;    // where the last paint drew them all
    std::vector<KeyCopy> m_keyCopies;
    std::optional<draftui::Rect> m_keyFrame;  // the frame being pulled around some
    bool keyChosen(const KeyAt& at) const;
    std::vector<double> keyTimes(const KeyAt& of) const;
    std::string effectTypeOf(qd_id effect) const;
    void pressKey(const KeyAt& at, const Mouse& m, double cStart, double cDur, double perPixel);
    void markKeys(const Mouse& m);
    void chooseAllKeys();
    void copyKeys();
    void pasteKeys(qd_id clip, double at);
    bool deleteKeyframe();
    // KeyGraph.cpp: the value of an animated setting over the clip, how fast it changes, and the handles of its curve
    void paintKeyGraph(const Rect& r, qd_id clip, qd_id fx, const std::string& prop, const std::function<float(double)>& xOf);
    void keyframeMenu(const KeyAt& at, double clipStart, int kind, float x, float y);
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
    void openClipDialog(const std::string& kind);
    // The kinds ClipDialogs.cpp draws and answers. One list: a kind missing from either of two lists was a dialog that
    // dimmed the program and drew nothing.
    static bool isClipDialog(std::string_view kind) {
        for (const std::string_view k : {"speed", "gain", "nest", "proxies", "export-frame", "multicam", "normalize-track", "auto-duck", "measured", "paste-attrs",
                                         "remove-attrs", "sync", "frame-hold", "guide"})
            if (k == kind) return true;
        return isToolDialog(kind);
    }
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
        bool record = true;  // Multi-Camera Record: presses while playing cut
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
    bool switchCamera(int index, bool cut = false);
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
    // Comparison View (Comparison.cpp)
    struct Compare {
        bool on = false, effects = false, swapped = false;  // effects: the same frame before and after them, in place of two moments
        int layout = 0;                                     // side by side, cut upright, cut across
        float at = 0.5f;                                    // where the cut is
        double time = 0;                                    // the reference's
        qd_playback* pb = nullptr;
        double asked = -1;
        unsigned stamp = 0;
        bool muted = false;
        unsigned long long picture = 0;
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
    };
    Compare m_compare;
    void closeComparison();
    // The rows of the submenus that follow the project (MenuRows.cpp)
    std::vector<draftui::MenuItem> submenuRows(const std::string& label);
    bool moreCommand(const std::string& cmd);
    std::optional<bool> moreEnabled(const std::string& command) const;
    std::string moreDisabledReason(const std::string& command) const;
    bool moreChecked(const std::string& command) const;
    std::vector<std::string> recentMedia() const;
    void rememberMedia(const std::vector<std::string>& paths);
    qd::Json guideTemplates() const;
    std::optional<double> gapFrom(bool next, bool oneTrack) const;
    void showProperties(const std::vector<std::string>& paths);
    void editSplit(bool insert, qd_id video, qd_id audio, double in, double out);  // the picture and the sound begin or end apart
    void alignText(const std::string& way);                                        // Graphics.cpp
    void arrangeGraphic(const std::string& way);
    bool oneGraphic() const;
    enum class TimeShown { Timecode, Feet16, Feet35, Frames, NonDrop };  // NonDrop: at 29.97 and 59.94 only
    std::vector<std::string> timeFormats(double fps) const;
    TimeShown timeShown() const;
    static std::vector<std::string> rendererChoices() { return {"Automatic", "GPU", "Software only"}; }
    void nextTimeShown();  // Ctrl+click on a time
    std::optional<double> readTime(const std::string& typed, double rate, double from) const;
    bool headerShows(const char* what) const;  // a button of the track headers (Customize)
    bool takeComparison(int wide, int high);
    void compareAtCut(bool next);
    void paintComparison(const Rect& pic, const Rect& row);
    void paintReferenceMonitor(const Rect& b);
    void referenceMenu(float x, float y);
    // TrimMode.cpp (board TrimMode)
    struct TrimState {
        bool active = false, roll = false, loops = false;
        qd_id out = 0, in = 0;      // the outgoing and incoming clips
        double edit = 0;            // the edit's time
        int shiftOut = 0, shiftIn = 0, side = 0, dragBase = 0;
        std::vector<std::uint8_t> outPx, inPx;
        int outW = 0, outH = 0, inW = 0, inH = 0;
        double outAt = -1, inAt = -1;
    };
    TrimState m_trim;
    void loopTrim(bool on);
    bool findTrimEdit();
    void toggleTrimMode();
    void trimBy(int frames, int side);
    void paintTrimMode(const Rect& b);
    // Shortcuts.cpp
    std::vector<std::pair<std::string, std::string>> m_keys, m_keysBefore;  // command, key
    // Sets of shortcuts kept under a name (Keyboard Shortcuts > Save As…), in the settings folder.
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> m_keySets;
    bool m_kbNaming = false;  // Save As… waits for the name
    std::string shortcutSetsFile() const;
    void loadShortcutSets();
    bool saveShortcutSets();
    std::string shortcutSetNow() const;  // the set the keys are now: "" the program's own, "?" none of them
    void nameShortcutSet();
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
    // Something in the timeline or in the strip under it is being made by another thread (a picture, a waveform): those are
    // painted again in a moment, ten times a second and not at every step of the timer, and the rest of the window is not.
    void lookAgain() { if (m_lookAgain == std::chrono::steady_clock::time_point{}) m_lookAgain = std::chrono::steady_clock::now() + std::chrono::milliseconds(100); }
    std::chrono::steady_clock::time_point m_lookAgain{};
    bool m_tipShown = false;
    // What is pressed is known: its description goes at the press and stays away until the pointer has left the control. The
    // place is kept too, because a press can put another control under a pointer that has not moved (Play, then Pause).
    std::optional<std::pair<float, float>> m_tipQuiet;
    void quietTip() { m_tipShown = false; m_tipQuiet = std::pair{m_mouse.x, m_mouse.y}; }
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
    float m_eventsScroll = 0;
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
    bool putOnFile(const std::string& type, const std::string& kind);
    void applyEffect(const std::string& type, const std::string& kind, qd_id clip, qd_id track);
    std::string m_fxSearch, m_fxSelected;
    unsigned m_fxFilter = 0;
    std::set<std::string> m_fxOpen{"Video Effects"};
    float m_fxScroll = 0;
    std::string m_fxBin;  // the chosen custom bin
    // EditView.cpp
    void paintClipFrame(const Rect& r, const ClipView* c, double local, const std::string& said, bool lit);
    void paintSourceFrame(const Rect& r, const ClipView* c, double at, const std::string& said);
    struct RampSeen { ClipView clip; double from = 0, to = 0; };  // seconds of the file
    std::optional<RampSeen> m_rampSeen;                           // while a speed ramp is pulled
    bool paintEditView(const Rect& pic);
    bool lacksFrames(qd_id clip, double length, double before) const;
    bool copyTransition();
    bool pasteTransition();
    struct KeptTransition { std::string type; double length = 0, before = 0; std::string look; } m_mixKept;
    // ImportWays.cpp
    static std::vector<std::string> numberedFrom(const std::string& first);
    void importNumbered(const std::string& first);
    void importLayers(const std::string& file);
    std::string pickedLayered() const;
    std::vector<std::string> browseFavourites() const;
    void turnFavourite(const std::string& dir);
    // EffectPresets.cpp
    struct EffectPreset { std::string file, name, about; bool sound = false; };
    const std::vector<EffectPreset>& effectPresets();
    void askEffectPreset(qd_id clip, qd_id effect, const std::string& name);
    void paintEffectPresetDialog(const Rect& card);
    void presetFile(const std::string& what, const std::string& file);
    bool applyEffectPreset(const std::string& file, const std::vector<qd_id>& clips);
    std::vector<EffectPreset> m_effectPresets;
    std::filesystem::file_time_type m_effectPresetsAt{};
    // PanelOptions.cpp: what a panel's menu turns on and off
    bool option(std::string_view label) const;
    std::vector<draftui::MenuItem> trackRows(std::size_t track);
    bool trackCommand(const std::string& cmd, std::size_t track);
    draftui::MenuItem optionRow(const char* label) const;
    bool optionCommand(const std::string& cmd);
    std::vector<draftui::MenuItem> monitorRows(bool program);
    int overlayAt(int corner) const;
    void paintOverlays(const Rect& r);
    const std::vector<std::uint8_t>& channelPicture();
    int floorShown();
    void gang(bool programMoved, double by);
    struct ProjectColumn { const char* label; float w; int index; };
    static constexpr std::array<ProjectColumn, 12> kProjectColumns{{{"Frame rate", 82, 1}, {"Media start", 98, 2}, {"Media end", 98, 6}, {"Media duration", 110, 3}, {"Video info", 104, 4},
        {"Codec", 90, 5}, {"Audio info", 130, 7}, {"Media type", 90, 8}, {"Label", 84, 9}, {"File path", 280, 10}, {"Status", 74, 11}, {"Uses in sequence", 116, 12}}};
    std::vector<int> projectColumns() const;
    void keepColumns(const std::vector<int>& columns);
    qd::Json viewPresets() const;
    std::string projectCell(const ProjectRow& r, int column) const;
    std::string tileLine(int which) const;
    std::vector<draftui::MenuItem> projectPanelRows();
    bool hoverScrub(const MediaView& m, const std::string& id, const Rect& tile);
    void paintPreviewArea(const Rect& r);
    static qd_id binPanel(std::string_view panel);
    void openBinAs(qd_id bin, unsigned mods);
    void closeBinPanels();
    struct FindLine { int column = 0, how = 0; std::string words; };
    struct FindRule { FindLine first, second; bool any = false, exact = false; };
    std::optional<FindRule> m_findRule;  // while the Find card looks
    static std::vector<std::string> findColumns();
    bool findAgrees(const std::function<std::string(int)>& said) const;
    ProjectRow rowOfMedia(int item) const;
    void swapBin(const std::string& panel);
    void doIn(const std::string& panel, const std::function<void()>& what);
    void paintBinPanel(const std::string& panel, const Rect& b);
    static bool isOptionDialog(std::string_view kind);
    void paintOptionDialog(const Rect& card);
    int m_channel = 0, m_channelIs = 0;  // the program's picture: 0 as it is, 1..3 one channel, 4 its brightness
    unsigned long long m_channelOf = 0;
    std::vector<std::uint8_t> m_channelPx;
    bool m_ganging = false;
    int m_columnHeld = -1, m_columnAt = -1;  // a column of the project list in the hand, and where it would go
    struct BinPanelView {
        qd_id open = 0;
        float scroll = 0, length = 0;
        std::string search;
        Rect area{};
        std::vector<std::pair<qd_id, Rect>> places;
    };
    std::map<std::string, BinPanelView> m_binViews;
    std::string m_inBin;  // the bin's panel something is being done in now
    long long m_droppedFrom[2] = {0, 0};  // of each monitor, when it was last looked at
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
    qd_id m_openBin = 0;  // the bin the panel is inside; 0 is the project itself
    std::vector<std::pair<qd_id, Rect>> m_binPlaces;
    float m_projectScroll = 0, m_projectLength = 0;
    void openBin(qd_id bin);
    void carryMedia(int item, const Mouse& m);  // onto the timeline, or into a bin
    bool oneTake() const { return m_selected.size() == 1 || (m_selected.size() == 2 && isPair()); }
    bool isPair() const {
        for (const auto& c : m_clips)
            if (m_selected.count(c.id)) {
                const auto with = partnersOf(c);
                return std::any_of(with.begin(), with.end(), [this](qd_id o) { return m_selected.count(o) != 0; });
            }
        return false;
    }
    int m_sortColumn = 0;  // ProjectList's headers: 0 Name, 1 Frame rate, 2 Media start, 3 Media duration, 4 Video info, 5 Codec, 6 Media end
    float m_projectNameW = 230, m_projectAcross = 0;  // how wide the name is, and how far the other columns are moved
    bool m_sortUp = true;
    void paintTimeline(const Rect& b);
    void paintProperties(const Rect& b);
    void paintEffectControls(const Rect& b);
    void syncBySound(std::vector<qd_id> clips, bool drift);  // the first stays, the others come to it (Remix.cpp)
    // Music made to last another time (Remix.cpp).
    bool canRemix(const ClipView& c) const;
    void remixClip(qd_id clip, double seconds, double segments, double variations, double start = -1);
    float remixRows(const Rect& b, float y, float sliderX, float sliderW);  // Essential Sound > Duration; how far down it went
    void fitSound(qd_id clip, double seconds, bool stretch, double segments, double variations, double whole);
    float m_remixSegments = 0.5f, m_remixVariations = 0.5f;  // of the next one
    bool m_remixStretch = false;
    std::string m_soundSeek;  // the part of Essential Sound to be brought to the top
    double m_remixWanted = 0;                      // the length that is being pulled
    std::pair<std::string, double> m_remixPull;    // the slider that is being pulled, and where it is
    void paintSeams(const ClipView& c, const Rect& r, Color ink);
    void analyzeShake(qd_id clip, qd_id fx);  // Warp Stabilizer: how the camera shook, found on a thread of its own
    qd_id m_stabilizing = 0;
    void editEffect(qd_id fx, const char* what, int value);
    void dropEffect(qd_id fx, bool audio, int from);
    bool removeChosenEffect();
    bool effectPlays(qd_id fx) const;
    static const std::vector<std::pair<std::string, std::string>>& blendModes();  // the engine's name, the shown one
    struct EffectRow {
        std::string id;
        qd_id fx = 0;
        bool audio = false;
        int place = 0;
        float y = 0;
    };
    std::vector<EffectRow> m_effectRows;   // the bars of the added effects, as the last paint put them
    std::set<std::string> m_effectSliders;  // the settings whose slider is open
    std::set<qd_id> m_scaleApart;           // clips whose height and width are scaled apart
    std::set<std::string> m_effectsClosed;
    std::string m_effectChosen;
    qd_id m_effectClip = 0;
    float m_effectScroll = 0, m_effectLength = 0, m_effectDropAt = -1;
    std::array<double, 2> m_effectSpan{0, 1};  // the part of the clip Effect Controls shows along its timeline
    qd_id m_effectSpanOf = 0;
    double m_hearUntil = -1;  // where Play the audio of this clip stops
    void paintMarkers(const Rect& b);
    // SearchPanel.cpp: words looked for in the whole project.
    void paintSearch(const Rect& b);
    void goToFound(const qd::Json& one);
    std::string m_findWords, m_findDone;   // what is in its field, and what the list below answers
    bool m_findStale = true;               // the project changed since
    qd::Json m_foundAll = qd::Json::array();
    int m_findScope = 0, m_findPlace = 0;  // Everything, Text...; All, Source, Sequence
    float m_findScroll = 0;
    std::set<std::string> m_findClosed;    // groups folded up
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
        float dx = 0, dy = 0;                     // how far it was pulled from the middle by its title
        std::map<std::string, std::string> text;  // text fields by id
        std::map<std::string, bool> flag;         // checkboxes by id
        std::map<std::string, int> choice;        // dropdowns / lists by id
        std::string page;                          // Preferences: the page shown
        std::function<void()> primary;             // what Enter does (the amber button)
        std::string title;                         // "edit-text": the card's title
        std::function<void(const std::string&)> onText;  // "edit-text": what OK does with the text
        std::chrono::steady_clock::time_point openedAt{};  // the fade-in (Motion.h)
        bool painted = false;                      // it begins to come in when it has been drawn once: that can take a while
        std::shared_ptr<void> hold;                // lives as long as the card: the undo step of what is done in it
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
    static constexpr float kAttrRow = 26;
    struct AttrRow {
        std::string key, label, of;  // no key: a heading; of: the row of all the effects it is one of
        bool here = true;
    };
    std::vector<AttrRow> attrRows(bool pastes) const;
    bool attrOn(const AttrRow& r) const;
    void setAttr(const AttrRow& r, bool now);
    float m_attrScroll = 0;
    void copyAttributes();    // Edit > Copy: the selected clip's attributes into the clipboard
    int m_cameraNames = 0;  // how its cameras are named: counted, by clip, by track
    void createMulticam(const std::string& name);  // Sequence > Create Multi-Camera: one video track per selected clip
    std::string timelineName() const;              // the open sequence's name
    qd_id m_multicamSource = 0;                    // the sequence the multicam dialog was opened from
    double measureTrackLufs(qd_id track, bool& ok, qd_id clip = 0);  // one audio track alone, or one clip alone
    void measureSound(int what);  // Measure Loudness: 0 the clip, 1 its track, 2 the sequence; from In to Out where they are set
    void fillRoomTone();
    std::vector<std::pair<double, double>> soundGaps(std::size_t track) const;
    qd_id trackOfClip(qd_id clip) const;  // the audio track a clip sits on, or 0 when it is not on one
    void normalizeMixTrack();  // Clip > Audio Options > Normalize Mix Track
    bool autoDuck(double level, double under, double fade, std::string& why);  // Clip > Audio Options > Auto Ducking
    void makeSubsequence();   // Sequence > Make Subsequence: the marked range as its own sequence
    // The card over the window while an export or a render runs: how far it is, how long is left, and Cancel.
    // `beside`: the card stands over the picture and holds nothing up; it can be put down to the line at the bottom.
    void beginWork(const std::string& title, const std::string& what, bool beside = false);
    void paintWorkBeside(float w, float h);
    static constexpr const char* kWorkBelow = "Renders go on at the bottom";
    void cancelWork();
    void sendCancel();     // to the engine; again with every step it reports, as one sent before it began is forgotten
    enum class WorkEnd { Finished, Cancelled, Quitting };
    WorkEnd endWork();     // takes the card away; Quitting has already asked the window to close
    void paintWork(const Rect& card);
    struct Work {
        std::string title, what;
        std::chrono::steady_clock::time_point since{};
        bool cancelled = false, thenQuit = false, beside = false;
        long long frames = 0;  // how many it makes, where it makes frames
    } m_work;
    void askAddTracks();      // Sequence > Add Tracks: how many video and how many audio
    void acceptAddTracks();
    void acceptDialog();  // the amber button / Enter
    void acceptNewProject();
    void acceptNewSequence();
    bool dialogKey(int vk, unsigned mods);
    struct Roll { std::string id, surface; float left = 0; unsigned mods = 0; float x = 0, y = 0; } m_roll;  // what the wheel still has to give
    void rollOn(double seconds);
    draftui::Rect m_dialogAt{};               // where the last paint drew a dialog, for it to go from
    Flow::Clock::time_point m_dialogGoes{};   // since when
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
    // The two buttons at the foot of a dialog: as wide as their words in this language need, and never touching.
    // The answer first and the way out after it, at the right end of the foot (Windows' order).
    draftui::Rect cancelRect(const draftui::Rect& card, float y) { const float w = buttonWidth("Cancel", 59, 700); return {card.right() - 16 - w, y, w, 24}; }
    draftui::Rect okRect(const draftui::Rect& card, float y) { const float w = buttonWidth("OK", 53, 700); return {cancelRect(card, y).x - 8 - w, y, w, 24}; }
    float buttonWidth(std::string_view label, float least, int weight) { return std::max({least, kButtonLeast * kSmall.height, std::ceil(measure(label, kSmall.font, std::max(weight, 700))) + kSmall.height}); }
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
    float m_prefScroll = 0;  // how far a page that is longer than the window has gone up
    int cacheLimit() const;
    void resetPrefs();
    double reservedRam() const;
    double ownRam() const;  // this program's part of what is left, beside the ones it shares it with  // GB, for the rest of the computer
    void applyMemory();
    bool sendsTo(const std::string& screen) const;
    std::vector<Host::Screen> outputs() const;  // the monitors the picture is on now, besides the program's own
    bool m_front = true;
    int m_outputW = 0, m_outputH = 0;  // pixels of the largest monitor the picture is sent to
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
    void exportFromPage(bool queued = false);  // queued: it waits its turn in the export queue and editing goes on
    void watchExportQueue();                   // says what the queue finished, and keeps its panel moving
    bool queueBusy() const;                    // a job is being written, or waits and will be
    std::set<qd_id> m_queueOpen;               // the jobs whose end has not been told yet
    std::chrono::steady_clock::time_point m_queueLooked{};
    void toggleSwitch(const std::string& id, float x, float y, bool& value, bool enabled = true);
    void askProbe(const std::string& path);
    void paintTools(const Rect& b);
    void paintMeters(const Rect& b);
    void paintEffects(const Rect& b);
    void paintEmpty(const Rect& b, std::string_view title);
    void timelineDown(const Mouse& m, const Rect& tracks, bool dbl);
    // TimelineEdit.cpp: what the pointer would do here, the edit under the hand while it is made, and its end
    const ClipView* clipAt(float x, float y, const Rect& tracks) const;
    pointer::Edit editAt(const Mouse& m) const;
    struct Placed {
        double start = 0, duration = 0;
        std::size_t track = 0;
    };
    Placed placed(const ClipView& c) const;
    void paintTimelineGesture(const Rect& tracks);
    void paintWaveform(const ClipView& c, const Rect& wave, Color colour);
    void beginGesture(const Mouse& m, const Rect& tracks, const ClipView& c, pointer::Edit edit);
    void moveGesture(const Mouse& m);
    void endGesture();
    double onFrame(double t) const { return std::round(t * m_fps) / std::max(1.0, m_fps); }
    double gestureLimit(double delta) const;
    std::vector<qd_id> partnersOf(const ClipView& c) const;  // what is linked to it, while linked selection is on
    bool anyLinked() const;  // among the selected clips
    bool plays(const ClipView& c) const;
    struct Gesture {
        bool on = false, moved = false, copy = false;
        bool only = false;  // a plain press on a clip: let go without moving, it is the one that is selected
        pointer::Edit edit = pointer::Edit::None;
        ClipView clip;
        std::set<qd_id> clips, partners;
        double grab = 0, delta = 0;
        int trackShift = 0;
        int newTrack = 0;  // +1: create new video track above top; -1: create new audio track below bottom
        bool insert = false, close = false, swap = false;  // Ctrl while dropping, Ctrl when picked up, Ctrl+Alt
        std::optional<Rect> box;  // choosing clips with a rectangle
    };
    Gesture m_gesture;
    Placed targetOf(const ClipView& c) const;  // where a clip being carried would land
    // Everything done while one of these lives is one undo step.
    struct Step {
        explicit Step(Editor& e) : ed(e), p(e.m_project) { if (p) qd_history_group(p, 1, nullptr); }
        ~Step() { if (p && ed.m_project == p) qd_history_group(p, 0, nullptr); }
        Step(const Step&) = delete;
        Step& operator=(const Step&) = delete;
        Editor& ed;
        qd_project* p;
    };
    qd_project* m_dragStep = nullptr;  // the project a drag opened its undo step in
    // TimelineClips.cpp: clipboard, groups, tracks, what the timeline shows
    std::string m_clipboard;
    void copyClips();
    void cutClips();
    void pasteClips(bool insert);
    void withGroups(std::set<qd_id>& ids) const;
    void groupSelected(bool on);
    void askDeleteTracks();
    void acceptDeleteTracks();
    void deleteTracks(std::vector<qd_id> ids);
    void timelineView(float x, float y);  // the wrench
    bool shows(const char* what, bool fallback = true) const { return prefBool("Timeline view", what, fallback); }
    void followPlayhead();
    double cutTime(float x) const;
    int labelPref(const std::string& what) const;
    qd_id addTrack(qd_id sequence, bool video);
    void paintLabelsPage(const Rect& card);
    Color clipLabel(const ClipView& c) const;  // the colour a clip is drawn in
    std::vector<draftui::MenuItem> labelItems(const std::string& command, int now, const char* none) const;
    bool throughEdit(const ClipView& a, const ClipView& b) const;
    // The line on a clip: its volume on a sound track, its opacity on a picture track (TimelineLines.cpp).
    struct LineHit {
        const ClipView* clip = nullptr;
        Rect area;
        bool opacity = false, onLine = false;
        int point = -1;  // the point under the pointer
    };
    bool hasLine(const ClipView& c) const;
    Rect lineArea(const ClipView& c) const;
    std::optional<LineHit> lineAt(const Mouse& m) const;
    float lineY(bool opacity, double value, const Rect& area) const;
    double lineValue(bool opacity, float y, const Rect& area) const;
    void pressLine(const Mouse& m, const LineHit& hit);
    void dragPoints(const Mouse& m, qd_id clip, const Rect& area, bool opacity, std::vector<curve::Point> from, std::set<std::size_t> which, std::size_t held, bool sideways);
    bool setCurve(qd_id clip, bool opacity, const std::vector<curve::Point>& points);
    void paintLine(const ClipView& c, const Rect& area);
    void lineMenu(const LineHit& hit, float x, float y);
    bool deletePoints();
    // One setting as a line on the clip (KeyLines.cpp).
    struct KeyLine {
        qd_id effect = 0;  // 0: of the clip's motion
        std::string prop, label;
        double still = 0, lo = 0, hi = 1;
        std::vector<curve::Point> points;
        unsigned stamp = 0;
        bool known = false;
    };
    struct KeyLineHit { qd_id clip = 0; double start = 0; Rect area; int point = -1; bool onLine = false; };
    std::map<qd_id, KeyLine> m_keyLines;
    std::string m_keyLineNow;  // what is said beside the hand
    qd::Json clipSays(qd_id clip) const;
    KeyLine* keyLineOf(const ClipView& c);
    std::optional<KeyLineHit> keyLineAt(const Mouse& m);
    bool setKeyLine(qd_id clip, const KeyLine& l, double value, double time);
    void pressKeyLine(const Mouse& m, const KeyLineHit& hit);
    std::string keyLineFigure(const KeyLine& l, double v) const;
    void paintKeyLine(const ClipView& c, const Rect& area);
    void keyLineMenu(qd_id clip, float x, float y);
    // The speed line (SpeedLines.cpp).
    struct SpeedHit { const ClipView* clip = nullptr; Rect area; int joint = -1, half = 0, part = 0; };
    struct SpeedNow { double speed = 1, time = -1; };
    struct SpeedKeyAt { qd_id clip = 0; int joint = -1; };
    std::map<qd_id, bool> m_speedShown;  // where it was asked for or put away; else it is on clips that have one
    std::optional<SpeedNow> m_speedNow;
    SpeedKeyAt m_speedKey;  // the chosen keyframe
    speed::Ramp rampOf(const ClipView& c) const;
    bool canRamp(const ClipView& c) const;
    bool hasSpeedLine(const ClipView& c) const;
    bool setRamp(qd_id clip, const speed::Ramp& r);
    void removeRamp(qd_id clip);
    std::optional<SpeedHit> speedAt(const Mouse& m) const;
    void pressSpeed(const Mouse& m, const SpeedHit& hit);
    bool deleteSpeedKey();
    void speedMenu(const SpeedHit& hit, float x, float y);
    void paintSpeed(const ClipView& c, const Rect& area);
    std::string speedSaid() const;
    void paintSpeedGraph(const Rect& r, qd_id clip, const std::function<float(double)>& xOf);
    void addVolume(qd_id clip, double db);           // the whole line higher or lower, points and all
    void setVolumeHere(qd_id clip, double db);       // a point at the playhead where the volume moves, else the one value
    struct { qd_id clip = 0; bool opacity = false; std::vector<double> times; } m_points;  // the chosen points
    struct Reading { bool opacity = false; double value = 0, time = -1; };
    // The fade at a clip's end: a handle in its upper corner, pulled into the clip for as long as the fade lasts.
    struct FadeHit { const ClipView* clip; bool out; };
    std::optional<FadeHit> fadeAt(const Mouse& m) const;
    // Transitions on the timeline (Transitions.cpp).
    struct TransitionView {
        qd_id clip = 0, other = 0;  // the clip it belongs to, and the one that goes at a cut
        bool out = false;           // at the clip's end, to nothing
        std::size_t track = 0;
        std::string type, name;
        double cut = 0, from = 0, to = 0;
    };
    struct TransitionHit { const TransitionView* at; int part; };  // -1 its left end, 1 its right end, 0 between them
    struct Landing { qd_id clip; bool out; double from, length, before; std::size_t track; };
    std::vector<TransitionView> m_transitions;
    std::pair<qd_id, bool> m_pickedTransition{};
    std::optional<double> m_transitionNow;  // the length shown beside the pointer while one is pulled
    static std::string transitionName(const std::string& type);
    const ClipView* touching(const ClipView& c, bool after) const;
    void collectTransitions();
    const TransitionView* pickedTransition() const;
    Rect transitionBox(const TransitionView& t) const;
    void paintEndBox(const Rect& r, bool out, std::string_view name, bool picked, bool ghost);
    std::string defaultTransition(bool sound) const;
    bool endTaken(const ClipView& c, bool out) const;
    void pressEnd(const Mouse& m, const FadeHit& hit, bool dbl);
    void paintTransitions(bool pictures);
    std::optional<TransitionHit> transitionUnder(const Mouse& m) const;
    bool setTransition(qd_id clip, bool out, const std::string& type, double duration, double before);
    void pressTransition(const Mouse& m, const TransitionHit& hit, bool dbl);
    bool removeTransition();
    void showEffectControls();
    double beforeCut(const ClipView& prev, const ClipView& next, double duration) const;
    double transitionLength(bool sound) const;
    std::optional<Landing> transitionLanding(const std::string& type, const Mouse& m) const;
    void dropTransition(const std::string& type, const Mouse& m);
    int putTransition(qd_id clip, const std::string& type);
    void transitionMenu(const TransitionHit& hit, float x, float y);
    void paintTransitionControls(const Rect& b, const TransitionView& t);  // TransitionControls.cpp, with the four below
    int mixAt(qd_id clip, bool out, const std::string& type, double duration, double before);
    bool changeTransition(const std::string& changes);
    void surpriseTransition(const qd::Json& mix);
    void transitionLooks(const qd::Json& mix, float x, float y);
    float m_mixScroll = 0, m_mixLength = 0;
    // An open track's header (TrackHeader.cpp): its name, and the keyframes of the line on its clips.
    void paintTrackKeys(std::size_t track, float left, float cy);
    const ClipView* clipUnderPlayhead(std::size_t track) const;
    std::vector<double> trackKeys(std::size_t track) const;  // where the line bends, in sequence time
    void jumpToKey(std::size_t track, int direction);
    void toggleKey(std::size_t track);
    void keysMenu(std::size_t track, float x, float y);
    // Voice-over: the microphone recorded onto a track while the sequence plays.
    struct CaptureCloser { void operator()(qd_audio_capture* c) const { qd_audio_capture_free(c); } };
    struct Voice { std::unique_ptr<qd_audio_capture, CaptureCloser> capture; qd_id track = 0; double from = 0; std::string path; };
    std::optional<Voice> m_voice;
    void startVoice(std::size_t track);
    struct CountIn { qd_id track = 0; std::chrono::steady_clock::time_point begins; };
    std::optional<CountIn> m_countIn;
    void paintCountIn(const Rect& over);
    void beginVoice(std::size_t track);  // after the count-in, if there is one
    void finishVoice(bool keep);
    Rect fadeHandle(const ClipView& c, bool out) const;
    void pressFade(const Mouse& m, const FadeHit& hit);
    void paintFades(const ClipView& c, const Rect& area);
    double m_fadeNow = -1;  // the length shown beside the pointer while one is pulled
    std::optional<Reading> m_lineNow;  // shown beside the pointer while the line is dragged
    void say(std::string what);         // one line in the strip under the panels, for a few seconds
    std::string m_said;
    std::chrono::steady_clock::time_point m_saidAt{};
    std::string hintText() const;
    void paintHints(const Rect& r);
    Rect m_tlTracks;
    static constexpr float kOpenTrack = 1.6f;  // of a track: room for its buttons, its name and its keyframes, and for a picture and a waveform that can be read
    static constexpr float kMixRow = 26;
    float m_videoHeight = kOpenTrack, m_audioHeight = kOpenTrack;
    std::map<qd_id, float> m_trackHeights;  // the tracks that were made taller or lower by themselves
    float& trackHeight(const TrackView& t);  // its own from now on
    void timelineHeights(const std::string& command);  // the kept ones: use:, gone:, or Save Preset…
    std::vector<draftui::MenuItem> timelineHeightRows() const;
    // The lines of the Timecode panel, by name.
    std::vector<std::string> timeLines() const;
    void timecodeMenu(std::size_t line, float x, float y);
    std::string timeOfLine(const std::string& what) const;
    void markSync();
    std::map<qd_id, double> m_outOfSync;  // how late a clip runs against the picture or sound it came with, in seconds
    std::string cacheDir() const;  // Preferences > Media Cache > Cache files
    void tidyCache(bool all = false);
    int manyFrames(const char* page, const char* label) const;
    void keepTrackHeights();  // as the person left them, the next time too
    void paintMixRow(const Rect& row);
    qd::Json m_mixStrip;  // the mix as the mixer has it, read again when the project changed
    std::uint64_t m_mixStripRev = ~0ull;
    qd_id m_mixStripSeq = 0;
    // The sequences that are open in the timeline, each as it was left: where the playhead stood and what was on screen.
    struct OpenSequence {
        qd_id id = 0;
        bool left = false;
        double position = 0, scroll = 0, pxPerSec = 0, in = -1, out = -1;
        float videoScroll = 0, audioScroll = 0;
        std::array<qd_id, 2> patchTo{};          // where the Source clip goes, of each sequence
        std::array<bool, 2> patch{true, true};
    };
    std::vector<OpenSequence> m_openSeqs;
    void leaveSequence();
    void keepOpenSequences();     // beside the project's path, when it is saved
    void restoreOpenSequences();  // Preferences > Timeline > Restore open sequences
    void closeSequence(qd_id seq);
    Color sequenceColour() const;  // of its label in the project
    struct StillsCloser { void operator()(qd_stills* s) const { qd_stills_free(s); } };
    std::unique_ptr<qd_stills, StillsCloser> m_stills;  // the pictures on the clips
    void paintPictures(const ClipView& c, const Rect& area);
    struct WaveCloser { void operator()(qd_waveform* w) const { qd_waveform_free(w); } };
    std::map<std::string, std::unique_ptr<qd_waveform, WaveCloser>> m_waves;
    std::vector<qd_peak> m_waveColumns;
    std::vector<std::uint8_t> m_wavePixels;
    struct RenderBarRun { double start = 0, end = 0; int state = 0; };
    std::vector<RenderBarRun> m_renderBar;
    std::uint64_t m_uiRevision = 0, m_renderBarRev = ~0ULL;
    qd_id m_renderBarSeq = 0;
    double m_renderBarFrom = 0, m_renderBarTo = -1;
    std::chrono::steady_clock::time_point m_renderBarAt{};
    std::vector<std::pair<std::size_t, double>> m_throughEdits;
    void clipMenu(qd_id clip, float x, float y);
    // A gap is the empty stretch between two clips on one track (or from the start to the first clip).
    // [from, to) of the gap on `track` that contains `at`; false when `at` is on a clip or after the last one.
    bool gapAt(qd_id track, double at, double& from, double& to) const;
    bool selectGap(qd_id track, double at);
    bool toolDragClip(qd_id clip, double delta);  // end of a Slip / Slide drag
    void trackMenu(std::size_t track, float x, float y);
    void projectItemMenu(int item, float x, float y);
    // The view a zoom or a scroll starts from: where the last one is going, so quick presses add up.
    double zoomGoal() const { return m_view.on() ? 1 / m_view.to().perPixel : m_pxPerSec; }
    double scrollGoal() const { return m_view.on() ? m_view.to().scroll : m_scrollSec; }
    void viewTo(double pxPerSec, double scroll);
    void zoomAbout(double pxPerSec, double at);  // `at` stays where it is on screen
    void stepView();
    double zoomAnchor() const;
    bool edgeScroll(double seconds);
    struct Drop {  // where a file dragged over the timeline would go
        qd_id video = 0, audio = 0;
        double at = 0, length = 0;
        int newTrack = 0;  // +1: new video track above top; -1: new audio track below bottom
    };
    // What a drop would cover: the stretches of other clips that would go, and how many of those clips cannot be seen now.
    struct Covered {
        struct Part { std::size_t track; double from, to; };
        std::vector<Part> parts;
        int clips = 0, unseen = 0;
    };
    Covered coveredBy(const std::vector<Covered::Part>& places, const std::set<qd_id>& moving) const;
    void paintCovered(const Covered& c, const Rect& tracks);
    std::string coveredText(const Covered& c) const;
    std::optional<Drop> timelineDropFor(bool hasVideo, bool hasAudio, double length, const Mouse& m, double before = 0);
    std::optional<Drop> mediaDrop(int item, const Mouse& m);
    std::optional<Drop> sourceDrop(int mode /* 0 both, 1 video, 2 audio */, const Mouse& m);
    void carrySource(int mode /* 0 both, 1 video, 2 audio */, const Mouse& m0);
    bool createSequenceForMedia(const std::vector<int>& items);
    void placeMediaOnTimeline(const std::vector<int>& items, const Drop& drop, bool insert);
    // Sequences.cpp: the sequences of the project in its panel
    void paintSequenceTile(const Rect& area, const ProjectRow& r, float x, float y);
    void sequenceHits(Hit& h, qd_id seq);
    void sequenceMenu(qd_id seq, float x, float y);
    std::optional<Drop> sequenceDrop(const Mouse& m);
    void dropSequence(const Drop& at, bool insert);
    void removeSequence(qd_id seq);
    // The Project panel has the keyboard and something is chosen in it: Clear and Rename are for that, not for the timeline.
    bool projectChosen() const { return m_project && m_focus == "project" && (m_pickedSequence || m_selectedMedia >= 0); }
    void clearProjectChoice();
    void renameProjectChoice();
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
    void sourceIntoProject();
    void openInSource(int media);
    void openInSource(const MediaView& of);
    // Reading a file, its sound and its first picture takes as long as the disk and the file take: the parts of the Source
    // monitor are made on a thread of their own, and put in place by tick(). What it showed before is taken down the same way.
    struct SourceOpening {
        SourceMonitor made;
        std::string error;
        std::atomic<bool> done{false};
        std::thread thread;
        ~SourceOpening() { if (thread.joinable()) thread.join(); }
    };
    std::shared_ptr<SourceOpening> m_opening;
    std::vector<std::future<void>> m_takenDown;
    void sourceOpened(bool wait = false);
    void takeDown(SourceMonitor&& s);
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
    // ProjectTools.cpp
    static bool isToolDialog(std::string_view kind);
    bool openToolDialog(const std::string& kind);
    void removePauses(const Dialog& d);
    void paintToolDialog(const draftui::Rect& card);
    bool acceptToolDialog();
    bool toolCommand(const std::string& cmd);
    std::optional<bool> toolEnabled(const std::string& cmd) const;
    std::string toolDisabledReason(const std::string& cmd) const;
    // ItemCommands.cpp: what the right-click menus of clips and Project items add
    bool itemCommand(const std::string& cmd);
    // SequenceTools.cpp
    bool sequenceToolCommand(const std::string& cmd);
    std::optional<bool> sequenceToolEnabled(const std::string& cmd) const;
    std::string sequenceToolWhy(const std::string& cmd) const;
    struct SequenceIndex {
        std::string words;
        std::set<std::string> kinds;  // the filters that are on
        bool any = false;             // one of them is enough
        int label = 0;
        float size = 1, scroll = 0, across = 0;
        std::set<qd_id> picked;
        qd_id last = 0;
        std::map<qd_id, bool> fontless;  // asked once a clip, until something changes
    } m_index;
    bool indexKind(const ClipView& c, const std::string& kind);
    std::vector<const ClipView*> indexRows();
    std::vector<std::string> indexCells(const ClipView& c, std::size_t number) const;
    void paintSequenceIndex(const Rect& b);
    int joinThroughEdits(const std::set<qd_id>& only);
    int closeGaps();
    std::vector<qd_id> unusedMedia() const;
    void openSimplify();
    void reframeSequence(const Dialog& d);  // ProjectJobs.cpp
    void bringIntoSync(qd_id clip, bool slip);  // TimelineEdit.cpp
    void paintSimplify(const Rect& card);
    void simplifySequence(const Dialog& d);
    std::optional<bool> itemEnabled(const std::string& cmd) const;
    bool itemChecked(const std::string& cmd) const;
    void scrubTo(double t, bool program);
    std::string shownTime(double seconds, double rate = 0) const;
    int m_seqRate = 48000;  // samples of the sequence in a second
    bool m_effectsMuted = false;  // Global FX Mute: the Program monitor without effects; never saved, never exported
    std::string itemDisabledReason(const std::string& cmd) const;
    static void itemRows(std::vector<draftui::MenuItem>& items, const std::string& of);
    int itemOfSelectedClip() const;
    std::vector<qd_id> adjustable() const;  // the selected pictures Clip > Adjustment Layer works on
    void showProperties(const std::string& name, const std::string& path, const MediaView* m, const ClipView* c);
    void sequenceFromItem(const MediaView& m);
    // A frame rate as the engine writes it: whole, or the 1001 family of television.
    static std::pair<int, int> rateOf(double fps);
    double fileSeconds(const std::string& path) const;  // seconds of the file in one second as the project reads it
    bool openInterpret();  // Interpret Footage
    void paintInterpret(const Rect& card);
    bool acceptInterpret(const Dialog& d);
    // Transcription.cpp: speech into captions, and captions from a file
    bool openTranscribe(int item);  // an item of the Project panel, or -1 for the sequence
    void paintTranscribe(const Rect& card);
    bool acceptTranscribe(const Dialog& d);
    void importCaptions();
    std::string captionStyle(int characters, int lines) const;
    std::atomic<bool> m_workCancel{false};  // the person asked the work on its own thread to stop
    static double typedTime(const std::string& s, double fps);
    const BinView* binOf(qd_id id) const;
    bool shownIn(const MediaView& m, qd_id bin) const;
    void pickMedia(int item, unsigned mods);
    std::vector<int> pickedMedia() const;  // the items picked in the Project panel, in the order they were picked
    bool isPicked(int item) const;
    std::vector<std::string> pickedFiles() const;
    std::vector<qd_id> m_picked;
    void findNext(const std::string& words, bool timeline);
    std::string m_foundWords;
    qd_id m_foundLast = 0;
    bool m_showItem = false;  // the next paint of the Project panel scrolls to the selected item
    void openSequence(qd_id seq);
    void makeSubclip();
    void openSubclipDialog(qd_id item, const std::string& path, const std::string& name, double in, double out, double fps);
    // Work on a thread of its own, with its progress and Cancel. `work` answers "" or what went wrong.
    void runWork(const std::string& title, const std::string& what, std::function<std::string(const std::function<void(double)>&)> work,
                 std::function<void(const std::string&)> done);
    void renderAudio();
    void detectScenes(const std::string& path, double from, double to, double sensitivity, std::function<void(std::vector<double>)> then);
    bool m_scenesOnTimeline = true;
    void automateToSequence(const Dialog& d);
    void acceptScenes(const Dialog& d);
    bool targeted(qd_id track) const;
    void newFormat();
    void keepFormat();
    std::tuple<int, int, double> m_pbFormat{};  // what the playback was made for
    std::set<std::string> m_browsePicked;  // files picked in the Media Browser
    std::optional<std::pair<double, double>> m_around;  // Play Around: where it stops, and where the playhead goes back to
    bool m_fullScreen = false;
    void paintFullScreen(float w, float h);
    void takePicture(bool program);
    CardPicture m_onCard;                               // the Program monitor's; the Source monitor's is in m_src
    CardPicture& cardOf(bool program) { return program ? m_onCard : m_src.onCard; }
    bool m_cardRefused = false;                         // the window could not open one: memory from then on
    bool hasPicture(bool program) const;
    bool drawPicture(bool program, const Rect& r);      // the one takePicture took
    const std::vector<std::uint8_t>& pictureBytes(bool program);  // its pixels, fetched when they are not here yet
    int m_hear = 0;         // a channel heard alone: 1 left, 2 right
    bool m_quiet = false;   // nothing is heard, whatever plays
    qd_id m_patchTo[2] = {0, 0};  // the track the Source clip's picture (sound) goes to; 0: the first that is targeted
    std::size_t patchTrack(bool video) const;
    bool m_patch[2] = {true, true};  // the Source clip's picture and sound go to the timeline
    bool m_freeView = false;         // Freeform View of the Project panel
    Rect m_projectArea{};
    void paintProjectTile(const Rect& area, const ProjectRow& r, float x, float y);
    void paintProjectFree(const Rect& area, const std::vector<ProjectRow>& rows);
    std::map<qd_id, std::string> m_queueSends;    // queued exports whose file goes to the services switched on
    std::map<qd_id, std::vector<std::string>> m_queueImports;  // queued exports whose files come into the project
    void renderPreviews(double from, double to, bool redOnly = false);  // render and store what does not play, on a worker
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
    // How near a monitor looks at its picture (Panels.cpp): 0 the whole of it, else percent, 100 being a pixel of the picture
    // on a pixel of the screen; and how far the view is carried from the middle, in design px.
    struct View { double percent = 0; float dx = 0, dy = 0; };
    enum LookAt { LookProgram, LookSource, LookReference };
    std::array<View, 3> m_look;
    float m_lookScale = 1;  // the window's scale at the last paint
    Rect lookRect(LookAt which, const Rect& room, double width, double height);  // where the whole picture then stands
    void lookBars(LookAt which, const Rect& room, const Rect& picture);          // the bars that carry the view, while it is larger
    void lookChip(LookAt which, const std::string& id, const Rect& r);           // "Fit", "100%" and the rest
    void lookNearer(LookAt which, const Rect& room, const Rect& picture, float notches);  // about the pointer
    static std::string lookLabel(const View& l) { return l.percent <= 0 ? std::string("Fit") : std::to_string(int(std::lround(l.percent))) + "%"; }
    Rect m_pictureSeen{0, 0, 0, 0};  // the part of m_picture that is on the Program monitor
    std::string projectFileName() const;

    Host& m_host;
    Paths m_paths;
    Canvas* m_c = nullptr;  // during paint
    std::function<Color(Color)> m_colors;
    mutable std::array<std::pair<std::uint32_t, Color>, 512> m_toned{};  // T's last answers, by colour
    mutable std::array<bool, 512> m_tonedKnown{};
    Color m_pictureAccent{0}, m_words{0};  // m_words: the accent as words are written in it, where its own could not be read
    std::optional<draftui::ThemeTokens> m_tokens;
    Color readable(Color c) const;
    Color focusColour() const;  // the ring that says where the keys go
    void applyLabels();
    qd::Json labelSet() const;
    void setLabels(const qd::Json& set);
    int labelOf(const std::string& what) const;  // what a thing of this kind is when nobody chose: 1..16
    int labelOf(const MediaView& m) const;
    std::map<std::string, std::function<Color(Color)>> m_themeCards;  // each theme in small, by its name and the accent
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
    Mouse m_mouse;               // where the pointer is in the window
    bool m_handlesMirrored = false;  // the handler that runs now belongs to a mirrored part of the screen
    // The pointer as a mirrored part of the screen sees it. Drawing is mirrored by the canvas; the pointer is not.
    Mouse mouseIn(bool mirrored) const { return mirrored ? Mouse{m_w - m_mouse.x, m_mouse.y, m_mouse.mods} : m_mouse; }
    bool under(const Hit& h, float x, float y) const {
        if (h.mirrored) x = m_w - x;
        return x >= h.r.x && y >= h.r.y && x < h.r.right() && y < h.r.bottom();
    }
    bool m_mouseIn = false;
    // Floating.cpp: what one window has of its own; "" is the program's window, else the panel that floats in it
    struct Surface {
        std::deque<Hit> hits;
        float w = 0, h = 0;
        Mouse mouse{-1e5f, -1e5f, 0};
    };
    std::map<std::string, Surface> m_surfaces;  // of the ones that are not being worked on
    std::string m_surface;
    std::vector<Floating> m_floating;
    void useSurface(const std::string& surface);
    struct OnSurface {  // for as long as it lives
        Editor& ed;
        std::string was;
        OnSurface(Editor& e, const std::string& s) : ed(e), was(e.m_surface) { ed.useSurface(s); }
        ~OnSurface() { ed.useSurface(was.empty() || ed.floats(was) ? was : std::string()); }
        OnSurface(const OnSurface&) = delete;
        OnSurface& operator=(const OnSurface&) = delete;
    };
    Floating* floats(const std::string& panel);
    const Floating* floats(const std::string& panel) const;
    bool here(const std::string& panel) const;  // the panel is in the window the pointer is in
    bool undock(const std::string& panel, std::optional<Mouse> at = {});
    void dropFloating(const std::string& panel);
    void keepFloating();
    void loadFloating();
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
    bool m_layoutFollow = false;  // the next layout is the window's own (a resize, another workspace): nothing glides
    std::string m_focus = "timeline";  // the focused panel (amber ring on its group)
    std::string m_maximized;           // ` : the stack shown alone
    // panel drag and drop
    // What is being carried. Only a panel in m_dragPanel is a panel: a clip dragged out of the Project panel and an
    // effect dragged out of the Effects panel used to write their own names into m_dragPanel, which made the screen
    // draw a panel ghost - the Media Browser's title following the pointer while a clip was being carried. The kind is
    // recorded here so the ghost can only ever be a panel.
    enum class Carried { None, Panel, Media, Effect, Sequence, SourceBoth, SourceVideo, SourceAudio };
    Carried m_carried = Carried::None;
    float m_heldX = 0.5f, m_heldY = 0.5f;  // where on its picture the carried thing was taken hold of
    void takeHold(const std::string& id, const Mouse& at);
    static constexpr double kCarriedWide = 128;
    double heldBefore(double length) const;  // how much of what lies on the timeline is before the pointer, in seconds
    bool m_carriedLands = false;  // it can be let go where the pointer is
    bool holdPointer();
    void paintThemeCard(const Rect& r, const std::string& theme);
    std::string m_dragPanel;
    bool m_dragging = false;
    float m_dragX0 = 0, m_dragY0 = 0;
    draftui::Rect m_carriedFrom{};  // where the panel in the hand was taken from: Canvas::keep has its picture
    float m_dragGrab = 14;  // how far into its tab a carried panel is held
    Rect m_dropPreview;
    std::string m_dropStack, m_dropZone;
    std::vector<std::string> m_dragGroup;  // everything being carried: one tab, or a whole group
    int m_dropIndex = -1;                  // the place among the tabs, when m_dropZone is "tabs"
    struct TabPlace {
        std::string stack, panel;
        int index = 0;
        Rect r;
    };
    struct Span { std::size_t from = 0, to = 0; };
    std::vector<Span> m_groupHits;  // which of m_hits each of m_groups made; empty when the last paint had no workspace
    bool m_paintedWhole = true, m_mirroredBefore = false;
    // Whole paints since the window, its size or its scale became what it is. A first one lays out by what it measures on
    // the way, so what it drew is not left standing: the parts a moving paint keeps are those of a later one.
    int m_wholePaints = 0;
    const Canvas* m_paintedOn = nullptr;
    float m_paintedScale = 0;
    bool paintMoving(float width, float height);
    std::map<std::string, float> m_tabLine;  // and the line under the tab in front, by its group
    std::vector<TabPlace> m_tabs;  // where the last paint put each tab
    docking::Light m_light;
    docking::Glide m_glide;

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
    void openSound();            // the device Preferences name, or the one Windows plays to
    static constexpr const char* kWindowsSound = "Same as Windows";
    std::string m_soundName;     // what the open device was asked for by
    bool m_soundChanged = false; // another device was chosen: opened at the next tick that finds none being opened
    // The sound devices, asked for off the interface thread: Windows can take a second to list them, and Preferences
    // read the list several times in every paint, which froze the program on a page with one. The page shows what is
    // known and is painted again when the answer comes; the list is asked for again when it is older than a few seconds.
    struct DeviceList {
        std::mutex m;
        qd::Json devices = qd::Json::array();
        qd::Json inputs = qd::Json::array();  // the microphones
        bool asking = false, fresh = false;
        std::chrono::steady_clock::time_point at{};
    };
    std::shared_ptr<DeviceList> m_devices = std::make_shared<DeviceList>();
    qd::Json audioDevices();
    std::chrono::steady_clock::time_point m_audioAsked;  // when the open was started
    bool m_audioWarned = false;                          // the one thing said when the device does not answer
    // For the test: what the opener does when the device answers after the editor has let go. Returns true when the
    // caller must close the handle it was given (the editor is gone, or gave up waiting).
    friend bool audioSlotDeliversAfterTheEditorLetGo(AudioSlot& slot, qd_audio_output* out);

private:
    std::string m_projectPath, m_projectName = "Untitled", m_seqName = "Sequence 01";
    bool m_dirty = false;    double m_fps = 25, m_duration = 0, m_position = 0, m_in = -1, m_out = -1;
    int m_seqW = 1920, m_seqH = 1080;
    float m_pausedQuality = 1.f;  // Paused Resolution: the Program monitor standing still
    float m_quality = 1.f, m_sourceQuality = 1.f;  // playback resolution of the Program and Source monitors: Full until a person asks for less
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
    unsigned long long m_framePicture = 0;  // qd_playback_picture of what m_frame holds
    unsigned long long m_seenPicture = 0;   // and of the one tick() has asked a paint for
    int m_scopeBright = 1, m_scopeDepth = 32;
    unsigned m_scopeShow = 4;  // Draft Scopes: 1 vectorscope YUV, 2 histogram, 4 parade, 8 waveform
    bool m_scopeWaveRgb = false;
    long long m_scopeKey = -1;
    struct ScopeImage {
        int w = 0, h = 0;
        std::vector<std::uint8_t> rgba;
    };
    std::vector<ScopeImage> m_scopes;
    // Measuring a frame draws it: that is done on a thread of its own, one frame at a time, and the scopes show the last
    // one that is ready. What came in between is passed over, never queued.
    struct ScopeWork {
        struct One { std::size_t cell; std::string name; ScopeImage image; };
        long long key = 0;
        std::vector<One> cells;
        std::atomic<bool> done{false};
        std::thread thread;
        ~ScopeWork() { if (thread.joinable()) thread.join(); }
    };
    std::unique_ptr<ScopeWork> m_scopeWork;
    // Sequences.cpp: what a sequence shows, on its tile in the project
    struct SequencePicture {
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
        std::uint64_t stamp = 0;
        long long asked = 0;  // at which change of the project
    };
    struct SequencePictureWork {
        qd_id sequence = 0;
        std::vector<std::uint8_t> px;
        int w = 0, h = 0;
        std::atomic<bool> done{false};
        std::thread thread;
        ~SequencePictureWork() { if (thread.joinable()) thread.join(); }
    };
    std::map<qd_id, SequencePicture> m_seqPictures;
    std::unique_ptr<SequencePictureWork> m_seqPictureWork;
    long long m_changes = 0;  // goes up with every change, and with undo
    void askSequencePicture(qd_id sequence, double duration);
    void sequencePictureMade(bool wait = false);
    void exportTimeline(const std::string& kind);  // ProjectTools.cpp: edl, xml, fcpxml, otio
    void exportMarkers();
    // SpectralPanel.cpp
    struct SpectralWork {
        qd_id clip = 0;
        double from = 0, to = 0;
        int wide = 0, high = 0;
        std::vector<std::uint8_t> seen;
        std::atomic<bool> done{false}, stop{false};
        std::thread thread;
        ~SpectralWork() { stop = true; if (thread.joinable()) thread.join(); }
    };
    struct SpectralView {
        qd_id clip = 0, shownClip = 0;
        double from = 0, to = 0, shownFrom = 0, shownTo = 0;  // seconds of the file
        bool whole = true;
        int wide = 0, high = 0, chosen = -1;
        int pulling = -2;  // -2 nothing, -1 a new place, else which one
        std::array<double, 4> pulled{};
        std::vector<std::uint8_t> shown, rgba;
        std::string key, drawn;
        std::uint64_t stamp = 0, pictures = 0;
    };
    SpectralView m_spec;
    std::unique_ptr<SpectralWork> m_specWork;
    const ClipView* spectralClip() const;
    void setRepairs(qd_id clip, const std::vector<std::array<double, 5>>& places);
    bool removeRepair();
    void paintSpectral(const Rect& b);
    void scopesMeasured(bool wait = false);
    std::chrono::steady_clock::time_point m_scopeAgain{};  // when one that could not be measured is tried once more
    std::string m_carriedType;  // the effect in the hand
    void paintCarriedEffect(float w, float h);
    bool takesEffect(const std::string& type, const ClipView& c) const;
    void paintCarriedMedia(float w, float h, bool lands);
    std::string m_carriedName, m_carriedIcon;
    std::map<qd_id, double> m_matched;  // Essential Sound: the clips matched to a loudness, and to which
    std::set<std::string> m_soundFolded;
    qd::Json m_soundInfo;  // the first sound clip Essential Sound is about
    float m_soundPanelScroll = 0, m_soundPanelLength = 0;
    std::string m_transcriptSearch;
    float m_textScroll = 0;
    bool m_graphicsEdit = false;
    std::vector<float> m_peaks{0, 0}, m_peakHold{0, 0};
    SourceMonitor m_src;
    bool m_sourceActive = false;  // keys go to Source (last clicked monitor)

    // timeline view
    double m_pxPerSec = 16, m_scrollSec = 0;  // what is on screen
    timeline::Travel m_view;                  // where a zoom or a scroll is taking it
    std::optional<double> m_snapLine;         // the time the hand has just snapped to
    bool m_scrubbing = false;                 // the playhead is being dragged along the ruler
    std::chrono::steady_clock::time_point m_lastTick{};
    std::chrono::steady_clock::time_point m_lastRepaint{};  // the last one tick() asked for
    double m_paintMs = 8;          // what a paint of the window has been taking
    double m_paintedPosition = -1;  // where the playhead was in the last one
    float m_trackScrollMax = 0;
    std::pair<int, int> m_covered{0, 0};      // clips the drop being made would cover, and how many are out of sight
    // The picture tracks and the sound tracks are two views, one over the other: V1 stands on the line between them and A1
    // hangs from it, and each scrolls and grows by itself. TrackView::y is where a track is now.
    float m_videoScroll = 0, m_audioScroll = 0;  // away from the line, in px
    float m_audioScrollMax = 0;
    float m_split = -1;                          // the line, as a share of the height; below 0: where the tracks put it
    Rect m_videoLanes, m_audioLanes;             // on screen
    const Rect& lanesOf(const TrackView& t) const { return t.video ? m_videoLanes : m_audioLanes; }
    bool onTrack(const TrackView& t, float y) const {
        const float top = m_tlTracks.y + t.y;
        const Rect& v = lanesOf(t);
        return y >= top && y < top + t.h && y >= v.y && y < v.bottom();
    }
    void scrollTracks(bool video, float by);
    void clipHits(std::size_t from, const Rect& to);  // controls drawn since `from` answer only inside `to`
    Rect m_tlArea;  // the clips area (right of the headers, under the ruler)
    Rect m_tlDropArea{}, m_srcDropArea{};  // whole timeline and source monitor panel bounds for drag-and-drop
    struct PendingDrop {
        enum class Where { Project, Timeline, Source } where = Where::Project;
        double at = 0;
        qd_id video = 0, audio = 0, bin = 0;
        int newTrack = 0;
        bool insert = false;
        std::vector<std::string> paths;
    };
    std::optional<PendingDrop> m_pendingDrop;
    bool m_snap = true, m_linked = true;
    std::string m_tool = "select";
    bool m_gpuReported = false;  // the one thing said when no graphics device could be created
    struct { qd_id track = 0; double at = 0; } m_gap;  // the selected gap, if any
    // project panel
    std::string m_search;
    bool m_listView = false;
    float m_tileZoom = 1;
    std::map<std::string, Thumb> m_thumbs;
    std::atomic<std::uint64_t> m_thumbStamp{1};
    std::mutex m_thumbMutex;
    Background m_background;
    // The Import page's folder, read away from the window: a slow or sleeping disk must not hold a frame.
    struct Folder {
        struct File { std::string path, name; double size = 0; };
        std::string path;
        bool ready = false;
        std::vector<File> folders, files;
        std::chrono::steady_clock::time_point asked{};
    };
    Folder m_folder;
    std::vector<std::pair<std::string, std::string>> m_places;  // the page's locations that are there: label, path
    bool m_placesAsked = false;
    std::map<std::string, double> m_importSizes;  // of what was chosen, whichever folder it lies in
    void readImportFolder();
    void readImportPlaces();
    // The first clip put on an empty sequence of another size or rate: the person says which of the two gives way.
    void fitToFirst(int width, int height, double fps);

    std::optional<Dialog> m_dialog;
    std::optional<Dialog> m_dialogUnder;  // the dialog a question or a colour was asked from: it is back when that closes
    void askOver(const std::function<void()>& open);
    std::string m_editId;  // the text field being typed in
    std::size_t m_caret = 0;
    // FieldEdit.cpp: what every field one types in has in common. The selection runs from `anchor` to the caret, and is
    // over as soon as the caret or the field is another one.
    struct Selection {
        std::string id;
        std::size_t anchor = 0, caret = 0;
    } m_selection;
    float m_fieldScroll = 0;  // how far a text longer than its field is drawn past its start
    std::string m_scrolledId;
    float m_fieldStart = 0;  // where the text of the field being typed in begins
    std::pair<std::size_t, std::size_t> selected() const;  // first byte and the one after the last; equal: nothing
    void moveCaret(std::size_t to, bool extend);
    void typeInto(const std::string& id, std::string& value);  // begins typing with all of it selected
    void typeWhenOpen(const std::string& id, const std::string& value);  // the same for a dialog about to be shown
    bool eraseSelected();
    bool fieldKey(int vk, unsigned mods);
    void insertText(const std::string& s);
    // One line of text at `room`, with the caret and the selection while it is typed in. `secret`: dots.
    void fieldLine(const std::string& id, std::string& value, const Rect& room, const Rect& press, float size, Color colour, bool secret = false);
    // A number typed into a panel: written when Enter, Tab or a click elsewhere ends the typing; Escape drops it.
    struct Typing {
        std::string id, text;
        double lo = 0, hi = 0;
        std::function<void(double)> set;
        double rate = 0;  // a time: pictures in a second. It is typed as 1000 for ten seconds, or +100 from where it stands
        double from = 0;
    };
    std::optional<Typing> m_typing;
    void commitTyping();
    // A time that is pulled by pictures and typed in; `set` takes seconds. Returns where it ends.
    float timeCell(const std::string& id, float x, float cy, float size, const std::string& shown, double seconds, double most, double rate, std::function<void(double)> set);
    static std::optional<double> typedTime(const std::string& typed, double rate, double from);
    float valueCell(const std::string& id, float x, float cy, double value, const char* unit, double lo, double hi, double perPx, bool on,
                    std::function<void(double)> set);
    float m_propScroll = 0, m_propLength = 0;
    std::set<std::string> m_propFolded;  // the parts of Properties that are not as they are at first
    bool m_scaleLinked = true;
    bool m_mirrored = false;  // what is being drawn now runs from the right
    // The stretch of a monitor's ruler on screen, as parts of the whole, and the length it was set for.
    struct MonitorView { double from = 0, to = 1, of = -1; };
    MonitorView m_monitorView[2];
    // ---- rulers, guides and the short commands (ViewCommands.cpp)
    struct Guide { bool vertical = false; double at = 0; };  // in parts of the picture
    std::vector<Guide> guides() const;
    void keepGuides(const std::vector<Guide>& all);
    double snapGuide(double at, bool vertical, int except) const;
    void dragGuide(int index, bool vertical);
    draftui::Rect insideRulers(const draftui::Rect& r) const;
    void paintRulers(const draftui::Rect& area);
    bool rulersShown() const { return shows("Show Rulers", false); }
    bool guidesShown() const { return shows("Show Guides"); }
    bool guidesLocked() const { return shows("Lock Guides", false); }
    bool oneSelectedAtPlayhead() const;
    void addFrameHold();
    void addMarkerOf(const char* type, const char* colour);
    bool viewCommand(const std::string& cmd);
    std::optional<bool> viewEnabled(const std::string& cmd) const;
    std::string viewDisabledReason(const std::string& cmd) const;
    std::optional<std::pair<int, Guide>> m_guideDrag;  // which one, and where it is now (below 0: off the picture)
    bool safeMargins() const { return prefBool("Monitor", "Safe Margins", false); }
    bool titleMargins() const {  // while a title is worked on (Preferences > Graphics)
        return prefBool("Graphics", "Show safe margins when a text layer is selected", true) &&
               std::ranges::any_of(m_clips, [this](const ClipView& c) { return c.kind == "generator" && m_selected.count(c.id) != 0; });
    }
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
    std::string m_importDir, m_importSearch;
    float m_importScroll = 0;
    std::set<std::string> m_importChosen;
    std::map<std::string, bool> m_importFlags, m_exportFlags;
    std::map<std::string, std::string> m_importText, m_exportText;
    std::map<std::string, int> m_exportChoice;
    std::map<std::string, double> m_exportNumber;  // the bit rates (Mbps) and the key frame distance
    std::pair<int, int> m_exportSize{0, 0};        // the sequence the preset's numbers were worked out for
    float m_exportScroll = 0;
    void applyExportPreset();
    // What the Export page offers: the engine's own list (qd_export_formats_json), read once. A format this
    // machine cannot run keeps its row here so the page can say why, and is not offered in the list.
    struct ExportRow {
        std::string id, label, group, extension, reason, codec;
        // The sound codings this container takes, as the engine lists them (codec, label), the default first.
        struct Sound { std::string codec, label; };
        std::vector<Sound> audioOptions;
        bool available = false;
        bool hardware = false;
        // Whether this format's encoder has a quality setting at all, and the sentence to show when it has none.
        bool qualityControl = true;
        std::string qualityReason;
        bool gpuQuality = false;  // the quality counts while the GPU may encode, even when the software encoder has none
    };
    const std::vector<ExportRow>& exportRows();
    std::vector<qd::Json>& exportPresets();  // the person's own, read once
    void writeExportPresets();
    void saveExportPreset(const std::string& name);
    std::pair<double, double> exportSpan() const;  // of the page's Range
    std::pair<int, int> exportFrame();
    void openPresetManager();
    void paintPresetManager(const Rect& card);
    float m_presetScroll = 0;
    std::string exportExtras(const std::string& group);
    static bool captionTrack(const TrackView& t);
    void writeCaptionsFile(const std::string& path);
    void queueAlso(const std::string& path, const char* format, const qd::Json& extras);
    void queueStems(const std::string& dir, const std::string& base);
    void queueShorts(const std::string& dir, const std::string& base);
    std::pair<double, double> exportRange() const;
    bool sendToServices(const std::string& path);
    std::optional<std::vector<qd::Json>> m_exportPresets;
    std::vector<const ExportRow*> exportOffered();  // those this machine writes, by name
    // The format the page last showed: when it changes, the settings that belong to the old one are reset to the new
    // format's defaults instead of being carried across.
    std::string m_exportLastFormat;
    // Media Browser
    std::string m_browseDir, m_browseSearch, m_browseLast;
    std::vector<std::string> m_browseBack, m_browseAhead;
    int m_browseKind = 0;  // 0 all, 1 video, 2 sound, 3 pictures
    bool m_browsePrefs = false, m_browseRows = false;
    float m_browseZoom = 1;
    struct BrowseList {
        std::string dir;
        std::vector<std::string> dirs;
        std::vector<std::pair<std::string, int>> files;  // and what each is, as m_browseKind says it
        std::chrono::steady_clock::time_point read{};
    };
    BrowseList m_browseList;
    const BrowseList& browseList();
    void browseTo(const std::string& dir);
    void browseOpen(const std::string& path);
    std::set<std::string> m_onlyLookAt;  // files on their way to the Source monitor, not into the project (m_sandboxLock)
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
    // Ingest: what becomes of a file on its way into the project.
    static std::vector<std::string> ingestWays() { return {"None", "Copy", "Transcode", "Create Proxies", "Copy and Create Proxies"}; }
    int ingestWay() const;
    std::string ingested(const std::string& path, int way, const std::string& to, std::string& why);  // on the checker's thread: where the file is now
    int m_ingest = 0;          // as it was when the import began, with where to
    std::string m_ingestTo;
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

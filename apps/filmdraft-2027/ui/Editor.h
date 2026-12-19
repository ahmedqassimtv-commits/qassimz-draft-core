#pragma once
// FilmDraft Pro 2027 - the program's interface, independent of the window system: it draws on a draftui::Canvas,
// takes pointer and keys in design px, and asks its Host (the Win32 shell) for what only the system can do (menus
// as windows, file dialogs, the cursor). The engine is reached through the C API only.
//
// Screens: Home (board "Home") and Edit (board "Main"): menu bar, header, then the workspace — the engine's docked
// panel groups (board "Docking") with their tabs, drag and drop, gaps and maximize — and the panels themselves.
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "draftui/Canvas.h"
#include "draftui/Menu.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace fd {
using draftui::Canvas;
using draftui::Color;
using draftui::Rect;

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

class Host {
public:
    virtual ~Host() = default;
    virtual void invalidate() = 0;
    // A menu as a popup at window point (x, y) (design px); returns the chosen command, "" when dismissed.
    // `barIndex` >= 0: a menu-bar menu (the host lets the pointer slide to the other titles: "\x01<i>").
    virtual std::string popupMenu(const std::vector<draftui::MenuItem>& items, float x, float y, int barIndex) = 0;
    virtual void setCursor(Cursor c) = 0;
    virtual void capture(bool on) = 0;
    virtual std::vector<std::string> openFiles(const std::string& title, const std::vector<FileType>& types, bool many) = 0;
    virtual std::string saveFile(const std::string& title, const std::vector<FileType>& types, const std::string& ext,
                                 const std::string& name) = 0;
    // 0 = first button (OK / Yes), 1 = second (No), 2 = Cancel.
    virtual int ask(const std::string& title, const std::string& text, int buttons /* 1 OK, 2 Yes No, 3 Yes No Cancel */) = 0;
    virtual void about() = 0;                        // board "About"
    virtual void post(std::function<void()> fn) = 0; // runs fn on the interface thread
    virtual void quit() = 0;
    virtual void reveal(const std::string& path) = 0;  // shows the file in Explorer
    virtual std::string settingsDir() = 0;            // %LOCALAPPDATA%/FilmDraft Pro (UTF-8)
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
    const std::string& theme() const { return m_theme; }

    // screens and projects
    bool newProject();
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
    void command(const std::string& cmd);

    // Export progress / end, thumbnails ready (posted from worker threads through Host::post).
    bool exporting() const { return m_exporting; }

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
    const std::string& projectName() const { return m_projectName; }

private:
    friend struct Ui;
    struct Hit {
        Rect r;
        std::string id;
        Cursor cursor = Cursor::Arrow;
        std::function<void(const Mouse&)> down, dbl, right;
        std::function<void(float notches, unsigned mods)> wheel;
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
        float y = 0, h = 0;  // in the timeline's track area
    };
    struct ClipView {
        qd_id id = 0;
        std::string name, kind;
        double start = 0, duration = 0, sourceIn = 0;
        std::string media;
        std::size_t track = 0;
        bool fx = false;
    };
    struct MediaView {
        qd_id id = 0;
        std::string name, path;
        double duration = 0;
        bool hasVideo = false, hasAudio = false, online = true, still = false;
        int label = 0;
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
    };

    // ---- drawing helpers (Ui.cpp)
    Color T(Color c) const;
    void text(std::string_view s, const Rect& r, float size, Color c, int weight = 400, int align = 0, bool mono = false);
    float measure(std::string_view s, float size, int weight = 400, bool mono = false);
    void icon(std::string_view name, const Rect& r, Color c);
    bool hot(const std::string& id) const { return m_hover == id; }
    Hit& hit(const Rect& r, std::string id, Cursor cursor = Cursor::Arrow);
    bool iconButton(const std::string& id, std::string_view iconName, const Rect& r, float iconSize, Color c,
                    std::function<void()> action, bool on = false, Color onFill = {0});
    void dropdown(const std::string& id, const Rect& r, std::string_view label, std::function<void()> open);
    void startDrag(std::function<void(const Mouse&)> move, std::function<void(const Mouse&)> up, Cursor cursor);
    std::string menu(const std::vector<draftui::MenuItem>& items, float x, float y);

    // ---- frame (Frame.cpp)
    void paintHome(float w, float h);
    void paintMenuBar(float w);
    void paintHeader(float w);
    void paintWorkspace(const Rect& area);
    void paintGroup(const Group& g);
    void openBarMenu(int index);
    void bind(std::vector<draftui::MenuItem>& items);
    bool enabled(const std::string& cmd) const;
    bool checked(const std::string& cmd) const;
    void panelMenu(const std::string& panel, float x, float y);
    void relayout();
    void saveWorkspace();
    bool workspaceCall(const std::string& method, const std::string& extra);
    void switchWorkspace(const std::string& name);

    // ---- panels (Panels.cpp)
    void paintPanel(const std::string& id, const Rect& body);
    void paintMonitor(bool program, const Rect& b);
    void paintProject(const Rect& b);
    void paintTimeline(const Rect& b);
    void paintProperties(const Rect& b);
    void paintEffectControls(const Rect& b);
    void paintMarkers(const Rect& b);
    void paintHistory(const Rect& b);
    void paintInfo(const Rect& b);
    void paintMetadata(const Rect& b);
    void paintMediaBrowser(const Rect& b);
    void searchField(const std::string& id, const Rect& r, std::string_view placeholder);
    void paintTools(const Rect& b);
    void paintMeters(const Rect& b);
    void paintEffects(const Rect& b);
    void paintEmpty(const Rect& b, std::string_view title);
    void timelineDown(const Mouse& m, const Rect& tracks, bool dbl);
    void clipMenu(qd_id clip, float x, float y);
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
    void openInSource(int media);
    void closeSource();
    void sourceSeek(double t);
    void edit(bool insert);  // Source In..Out to the Program playhead
    void liftExtract(bool extract);
    void exportMedia();
    void openDialog();
    void save(bool as);
    void rememberRecent(const std::string& path);
    std::vector<std::string> recent() const;
    void askThumb(const MediaView& m);
    void markIn(bool program, bool out);
    void addMarker();
    void zoomToSequence();
    std::string projectFileName() const;

    Host& m_host;
    Paths m_paths;
    Canvas* m_c = nullptr;  // during paint
    std::function<Color(Color)> m_colors;
    std::string m_theme = "amber";
    draftui::MenuSet m_menus;

    // frame state
    float m_w = 0, m_h = 0;
    bool m_home = true;
    std::vector<Hit> m_hits, m_nextHits;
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
    std::string m_dragPanel;
    bool m_dragging = false;
    float m_dragX0 = 0, m_dragY0 = 0;
    Rect m_dropPreview;
    std::string m_dropStack, m_dropZone;

    // engine
    qd_project* m_project = nullptr;
    qd_id m_seq = 0;
    qd_playback* m_pb = nullptr;
    qd_audio_output* m_audio = nullptr;
    std::string m_projectPath, m_projectName = "Untitled", m_seqName = "Sequence 01";
    bool m_dirty = false;
    double m_fps = 25, m_duration = 0, m_position = 0, m_in = -1, m_out = -1;
    int m_seqW = 1920, m_seqH = 1080;
    float m_quality = 0.5f;  // Program playback resolution: 1/2 (Premiere's default)
    std::vector<TrackView> m_tracks;
    std::vector<ClipView> m_clips;
    std::vector<MediaView> m_media;
    std::vector<qd::Json> m_markers;
    qd::Json m_clipInfo;  // clip.get of the selected clip
    std::set<qd_id> m_selected;
    int m_selectedMedia = -1;
    std::vector<std::uint8_t> m_frame;
    int m_frameW = 0, m_frameH = 0;
    long long m_frameIndex = -2;
    std::vector<float> m_peaks{0, 0}, m_peakHold{0, 0};
    SourceMonitor m_src;
    bool m_sourceActive = false;  // keys go to Source (last clicked monitor)

    // timeline view
    double m_pxPerSec = 16, m_scrollSec = 0;
    float m_trackScroll = 0;
    Rect m_tlArea;  // the clips area (right of the headers, under the ruler)
    bool m_snap = true, m_linked = true;
    std::string m_tool = "select";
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

    // Info / Metadata: what each file is (probed once)
    struct Probe {
        bool done = false, ok = false;
        qd_media_info info{};
    };
    std::map<std::string, Probe> m_probe;
    // Media Browser
    std::string m_browseDir;
    float m_browseScroll = 0;

    // export
    std::thread m_exportThread;
    std::atomic<bool> m_exporting{false};
    double m_exportProgress = 0;
};

}  // namespace fd

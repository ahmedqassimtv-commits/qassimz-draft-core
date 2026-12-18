// FilmDraft Pro 2027 - the program on DraftUI, its screens drawn from the FilmDraft Pro 2027 design boards
// (draftui/boards, made by tools/draftui/extract_boards.py) and driven by the engine through the C API only.
// Splash (real loading steps), Home (new / open, recent projects) and Edit (board "Main"): the Program monitor shows
// the engine's frame, the timeline shows the sequence's real clips on the board's tracks, Project shows the real
// media; timecodes, names and transport are live. Keys follow Premiere (Space, J K L, arrows, C, Delete, Ctrl+Z ...).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "draftui/Board.h"
#include "draftui/Canvas.h"
#include "draftui/Controls.h"
#include "draftui/Theme.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace {
using namespace draftui;
using qd::Json;

constexpr UINT kMsgExportProgress = WM_APP + 1;
constexpr UINT kMsgExportDone = WM_APP + 2;
constexpr UINT kMsgThumb = WM_APP + 3;
constexpr UINT_PTR kTimer = 1;

std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(std::size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
std::string utf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(std::size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::string lastError() {
    const char* e = qd_last_error();
    return e ? e : "unknown error";
}
Json parse(const char* text) {
    if (!text) return Json::object();
    auto r = Json::parse(text);
    return r ? r.value() : Json::object();
}
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }

std::string timecode(double seconds, double fps) {
    if (seconds < 0) seconds = 0;
    const long long rate = std::max(1LL, (long long)std::lround(fps));
    const long long total = (long long)std::floor(seconds * fps + 1e-6);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld:%02lld", total / rate / 3600, (total / rate / 60) % 60,
                  (total / rate) % 60, total % rate);
    return buf;
}

bool inside(const Rect& r, float x, float y) { return x >= r.x && x < r.right() && y >= r.y && y < r.bottom(); }
bool within(const Rect& outer, const Rect& r) {
    const float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    return inside(outer, cx, cy);
}

struct TrackView {
    qd_id id = 0;
    std::string label;  // V1, A1 ...
    bool video = true, muted = false, locked = false;
    float y = 0, h = 0;  // board px (row on the board)
};
struct ClipView {
    qd_id id = 0;
    std::string name;
    double start = 0, duration = 0;
    std::size_t track = 0;
    bool fx = false;
};
struct MediaView {
    qd_id id = 0;
    std::string name, path;
    double duration = 0;
    bool hasVideo = false, hasAudio = false, online = true;
};
struct Thumb {
    std::vector<std::uint8_t> px;
    int w = 0, h = 0;
    bool asked = false;
};

enum class Screen { Home, Edit };

class App {
public:
    bool init(HINSTANCE inst, const std::wstring& openPath);
    int run();

private:
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l);
    static LRESULT CALLBACK splashProc(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT handle(UINT m, WPARAM w, LPARAM l);

    // start-up
    void showSplash(HINSTANCE inst);
    void splashStep(const char* text, float progress);
    void paintSplash();

    // engine
    bool newProject();
    bool openProject(const std::string& path);
    void openDialog();
    void save(bool as);
    void importDialog();
    void importFiles(const std::vector<std::string>& paths);
    void placeMedia(const MediaView& m);
    void exportDialog();
    void refresh();
    void startPlayback();
    void stopPlayback();
    void seek(double t);
    void togglePlay();
    void split();
    void removeSelected();
    void undo(bool redo);
    void edited();
    bool confirmDiscard();
    void layout();
    void rememberRecent(const std::string& path);
    std::vector<std::string> recent() const;
    void askThumb(std::size_t i);

    // drawing
    void paint();
    void paintHome();
    void paintEdit();
    void liveText(const BoardItem& it, const std::string& s, Color c = {0});
    void showMenu(int index, float x, float y);
    Rect toBoard(const Rect& r) const { return {ox + r.x * zoom, oy + r.y * zoom, r.w * zoom, r.h * zoom}; }
    float timeToX(double t) const { return clipArea.x + float((t - scrollSec) * pxPerSec); }
    double xToTime(float x) const { return std::max(0.0, scrollSec + double(x - clipArea.x) / pxPerSec); }

    // input (board px)
    void mouseDown(float x, float y, bool dbl);
    void mouseMove(float x, float y, bool left);
    void mouseUp();
    void key(WPARAM vk);

    HWND hwnd = nullptr, splash = nullptr;
    std::unique_ptr<Canvas> canvas, splashCanvas;
    Scale scale;
    std::string fontsDir, boardsDir, splashText = "Starting…";
    float splashProgress = 0;
    Board splashBoard, homeBoard, mainBoard;
    Screen screen = Screen::Home;
    ThemeTokens tokens;
    std::string theme = "amber";            // amber (the design), dark (blue) or light: View > Theme
    std::function<Color(Color)> colors;     // board colours for the theme
    Color T(Color c) const { return colors ? colors(c) : c; }
    void setTheme(const std::string& name);
    float zoom = 1, ox = 0, oy = 0;  // board -> window (design px)

    qd_project* project = nullptr;
    qd_id seq = 0;
    qd_playback* pb = nullptr;
    qd_audio_output* audio = nullptr;
    std::string projectPath, projectName = "Untitled";
    bool dirty = false;
    double fps = 25, duration = 0, position = 0;
    int seqWidth = 1920, seqHeight = 1080;

    std::vector<TrackView> tracks;
    std::vector<ClipView> clips;
    std::vector<MediaView> media;
    std::map<std::string, Thumb> thumbs;
    std::mutex thumbMutex;
    std::vector<std::thread> thumbThreads;
    qd_id selected = 0;
    int selectedMedia = -1;

    double pxPerSec = 16, scrollSec = 0;
    bool dragClip = false, dragPlayhead = false, dragMoved = false;
    double dragOffset = 0, dragStart = 0;
    std::vector<std::uint8_t> frame;
    int frameW = 0, frameH = 0;
    long long frameIndex = -2;

    std::thread exportThread;
    std::atomic<bool> exporting{false};
    double exportProgress = 0;

    // Regions of the Main board (board px) found from its items at load.
    Rect programImage, clipArea, rulerArea, projectGrid, menuBar, playButton;
    std::vector<std::pair<Rect, int>> menuHits;
    std::vector<std::pair<std::string, Rect>> rowsOnBoard;  // track label -> its row
    Rect homeNew, homeOpen, homeTable;
};

App* g_app = nullptr;

const char* kMenus[] = {"File", "Edit", "Clip", "Sequence", "Markers", "Graphics and Titles", "View", "Window", "Help"};
enum Cmd : UINT {
    CmdNew = 100, CmdOpen, CmdSave, CmdSaveAs, CmdImport, CmdExport, CmdExit, CmdHome,
    CmdUndo = 200, CmdRedo, CmdClear,
    CmdAddEdit = 300, CmdPlace,
    CmdZoomIn = 400, CmdZoomOut, CmdZoomFit,
    CmdAbout = 500,
    CmdThemeAmber = 600, CmdThemeDark, CmdThemeLight,
};

// ---------------------------------------------------------------- start-up: the splash with what really loads
void App::showSplash(HINSTANCE inst) {
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = &App::splashProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"FilmDraftPro2027Splash";
    RegisterClassExW(&wc);
    POINT pt{};
    GetCursorPos(&pt);
    const HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    UINT dx = 96, dy = 96;
    using GetDpi = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (auto f = reinterpret_cast<GetDpi>(GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor"))) f(mon, 0, &dx, &dy);
    const Scale s = Scale::fromDpi(dx);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    const int w = int(std::lround(splashBoard.w * s.factor())), h = int(std::lround(splashBoard.h * s.factor()));
    const int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;
    splash = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"FilmDraft Pro", WS_POPUP, x, y, w, h,
                             nullptr, nullptr, inst, nullptr);
    // Rounded like the board (radius 10).
    SetWindowRgn(splash, CreateRoundRectRgn(0, 0, w + 1, h + 1, int(20 * s.factor()), int(20 * s.factor())), FALSE);
    if (auto c = Canvas::createForWindow(splash, s)) {
        splashCanvas = std::move(c.value());
        (void)splashCanvas->loadFonts(fontsDir);
    }
    ShowWindow(splash, SW_SHOWNOACTIVATE);
    UpdateWindow(splash);
}

void App::splashStep(const char* text, float progress) {
    splashText = text;
    splashProgress = progress;
    if (!splash) return;
    paintSplash();
    MSG msg;  // keep the splash responsive while the steps run
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void App::paintSplash() {
    if (!splashCanvas) return;
    const BoardItem* status = splashBoard.findText("Loading audio plug-ins…");
    splashCanvas->begin();
    splashCanvas->clear(rgb(0x0D0B09));
    // The board, except its sample status line and progress fill (both live).
    drawBoard(*splashCanvas, splashBoard, 0, 0, 1, [&](const BoardItem& it) {
        if (&it == status) return true;
        return it.kind == BoardItem::Kind::Box && it.fill == kDark.accent && it.r.h <= 3;
    });
    if (status) {
        TextStyle t;
        t.size = status->size;
        t.color = status->color;
        (void)splashCanvas->text(splashText, {status->r.x, status->r.y, 400, status->r.h}, t);
    }
    for (const auto& it : splashBoard.items)  // the progress track: 340 px; the fill follows the real steps
        if (it.kind == BoardItem::Kind::Box && it.r.h <= 3 && it.r.w > 200)
            splashCanvas->fillRect({it.r.x, it.r.y, it.r.w * std::clamp(splashProgress, 0.02f, 1.0f), it.r.h}, kDark.accent);
    (void)splashCanvas->end();
}

bool App::init(HINSTANCE inst, const std::wstring& openPath) {
    g_app = this;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t exe[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    const std::filesystem::path dir = std::filesystem::path(std::wstring(exe, n)).parent_path();
    fontsDir = utf8((dir / L"fonts").wstring());
    boardsDir = utf8((dir / L"boards").wstring());

    auto sb = loadBoard(boardsDir, "Splash");
    if (!sb) {
        MessageBoxW(nullptr, wide(sb.error().message).c_str(), L"FilmDraft Pro", MB_ICONERROR);
        return false;
    }
    splashBoard = std::move(sb.value());
    showSplash(inst);

    // What the splash says is what is loading (the rest loads when it is first used).
    splashStep("Loading the interface…", 0.10f);
    auto hb = loadBoard(boardsDir, "Home");
    auto mb = loadBoard(boardsDir, "Main");
    if (!hb || !mb) {
        MessageBoxW(nullptr, L"The interface files are missing (boards).", L"FilmDraft Pro", MB_ICONERROR);
        return false;
    }
    homeBoard = std::move(hb.value());
    mainBoard = std::move(mb.value());
    if (auto t = ThemeTokens::load(utf8((dir / L"tokens" / L"md_tokens.json").wstring()))) tokens = std::move(t.value());
    {
        PWSTR local = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
            std::ifstream in(std::filesystem::path(local) / L"FilmDraft Pro" / L"theme.txt");
            CoTaskMemFree(local);
            std::string name;
            if (std::getline(in, name) && tokens.hasTheme(name)) setTheme(name);
        }
    }
    layout();
    splashStep("Loading effects…", 0.35f);
    (void)qd_node_types_json();
    splashStep("Loading plug-ins…", 0.55f);
    {
        PWSTR local = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
            const std::filesystem::path plugins = std::filesystem::path(local) / L"FilmDraft Pro" / L"Plugins";
            CoTaskMemFree(local);
            std::error_code ec;
            if (std::filesystem::is_directory(plugins, ec)) (void)qd_plugins_scan(utf8(plugins.wstring()).c_str());
        }
    }
    splashStep("Finding audio devices…", 0.75f);
    (void)qd_audio_devices_json();

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = &App::proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"FilmDraftPro2027";
    RegisterClassExW(&wc);
    hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"FilmDraft Pro", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                           CW_USEDEFAULT, 1440, 900, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;
    scale = Scale::fromDpi(GetDpiForWindow(hwnd));
    splashStep("Preparing the workspace…", 0.9f);
    auto c = Canvas::createForWindow(hwnd, scale);
    if (!c) {
        MessageBoxW(nullptr, wide(c.error().message).c_str(), L"FilmDraft Pro", MB_ICONERROR);
        return false;
    }
    canvas = std::move(c.value());
    (void)canvas->loadFonts(fontsDir);
    if (!openPath.empty() && openProject(utf8(openPath))) screen = Screen::Edit;
    splashStep("Ready", 1.0f);
    if (splash) DestroyWindow(splash);
    splash = nullptr;
    splashCanvas.reset();
    ShowWindow(hwnd, SW_SHOWMAXIMIZED);
    SetTimer(hwnd, kTimer, 15, nullptr);
    return true;
}

int App::run() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (exportThread.joinable()) exportThread.join();
    for (auto& t : thumbThreads)
        if (t.joinable()) t.join();
    stopPlayback();
    if (project) qd_project_free(project);
    return 0;
}

LRESULT CALLBACK App::splashProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT && g_app) {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        g_app->paintSplash();
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- engine
bool App::newProject() {
    if (!confirmDiscard()) return false;
    stopPlayback();
    if (project) qd_project_free(project);
    project = qd_project_new("Untitled");
    seq = qd_sequence_add(project, "Sequence 01", 1920, 1080, 25, 1);
    const Json t = parse(qd_sequence_tracks_json(project, seq));
    if (!t.isArray() || t.size() == 0) {
        for (int i = 0; i < 3; ++i) qd_track_add(project, seq, QD_TRACK_VIDEO);
        for (int i = 0; i < 3; ++i) qd_track_add(project, seq, QD_TRACK_AUDIO);
    }
    qd_history_clear(project);
    projectPath.clear();
    projectName = "Untitled";
    dirty = false;
    selected = 0;
    selectedMedia = -1;
    scrollSec = 0;
    refresh();
    startPlayback();
    return true;
}

bool App::openProject(const std::string& path) {
    qd_project* p = qd_project_open(path.c_str());
    if (!p) {
        MessageBoxW(hwnd, wide("Could not open the project:\n" + lastError()).c_str(), L"FilmDraft Pro", MB_ICONERROR);
        return false;
    }
    stopPlayback();
    if (project) qd_project_free(project);
    project = p;
    seq = qd_sequence_at(project, 0);
    if (!seq) {
        seq = qd_sequence_add(project, "Sequence 01", 1920, 1080, 25, 1);
        for (int i = 0; i < 3; ++i) qd_track_add(project, seq, QD_TRACK_VIDEO);
        for (int i = 0; i < 3; ++i) qd_track_add(project, seq, QD_TRACK_AUDIO);
    }
    projectPath = path;
    projectName = utf8(std::filesystem::path(wide(path)).stem().wstring());
    rememberRecent(path);
    dirty = false;
    selected = 0;
    selectedMedia = -1;
    refresh();
    startPlayback();
    return true;
}

bool App::confirmDiscard() {
    if (!dirty || !project) return true;
    const int r = MessageBoxW(hwnd, L"Save changes to the project before closing it?", L"FilmDraft Pro",
                              MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) {
        save(false);
        return !dirty;
    }
    return true;
}

std::wstring fileDialog(HWND owner, bool saving, const wchar_t* title, const std::vector<COMDLG_FILTERSPEC>& types,
                        const wchar_t* defExt, bool multi, std::vector<std::wstring>* many) {
    IFileDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(saving ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dlg))))
        return {};
    dlg->SetTitle(title);
    dlg->SetFileTypes(UINT(types.size()), types.data());
    if (defExt) dlg->SetDefaultExtension(defExt);
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (multi ? FOS_ALLOWMULTISELECT : 0));
    std::wstring out;
    if (SUCCEEDED(dlg->Show(owner))) {
        if (multi && many) {
            IShellItemArray* items = nullptr;
            if (SUCCEEDED(static_cast<IFileOpenDialog*>(dlg)->GetResults(&items))) {
                DWORD count = 0;
                items->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* it = nullptr;
                    PWSTR p = nullptr;
                    if (SUCCEEDED(items->GetItemAt(i, &it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                        many->push_back(p);
                        CoTaskMemFree(p);
                    }
                    if (it) it->Release();
                }
                items->Release();
            }
        } else {
            IShellItem* it = nullptr;
            PWSTR p = nullptr;
            if (SUCCEEDED(dlg->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                out = p;
                CoTaskMemFree(p);
            }
            if (it) it->Release();
        }
    }
    dlg->Release();
    return out;
}

void App::openDialog() {
    if (!confirmDiscard()) return;
    const auto p = fileDialog(hwnd, false, L"Open Project", {{L"FilmDraft Pro project", L"*.qdmovie"}}, nullptr, false,
                              nullptr);
    if (!p.empty() && openProject(utf8(p))) screen = Screen::Edit;
}

void App::save(bool as) {
    if (exporting) return;
    std::string path = projectPath;
    if (as || path.empty()) {
        const auto p = fileDialog(hwnd, true, L"Save Project", {{L"FilmDraft Pro project", L"*.qdmovie"}}, L"qdmovie",
                                  false, nullptr);
        if (p.empty()) return;
        path = utf8(p);
    }
    if (qd_project_save(project, path.c_str(), QD_DOC_MOVIE, 0) != 1) {
        MessageBoxW(hwnd, wide("The project was not saved:\n" + lastError()).c_str(), L"FilmDraft Pro", MB_ICONERROR);
        return;
    }
    projectPath = path;
    projectName = utf8(std::filesystem::path(wide(path)).stem().wstring());
    qd_project_set_name(project, projectName.c_str());
    rememberRecent(path);
    dirty = false;
    InvalidateRect(hwnd, nullptr, FALSE);
}

void App::importDialog() {
    std::vector<std::wstring> files;
    fileDialog(hwnd, false, L"Import",
               {{L"Media files", L"*.mp4;*.mov;*.mkv;*.avi;*.mxf;*.webm;*.m4v;*.wav;*.mp3;*.aac;*.m4a;*.flac;*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.psd;*.exr"},
                {L"All files", L"*.*"}},
               nullptr, true, &files);
    std::vector<std::string> paths;
    for (const auto& f : files) paths.push_back(utf8(f));
    importFiles(paths);
}

void App::importFiles(const std::vector<std::string>& paths) {
    if (paths.empty() || exporting) return;
    std::vector<const char*> ptrs;
    for (const auto& p : paths) ptrs.push_back(p.c_str());
    const Json r = parse(qd_media_import(project, ptrs.data(), int(ptrs.size()), 0));
    std::string failed;
    for (const Json& f : r.at("failed").isArray() ? r.at("failed").asArray() : Json::Array{})
        failed += "\n" + f.at("path").asString() + ": " + f.at("reason").asString();
    if (!failed.empty()) MessageBoxW(hwnd, wide("Some files were not imported:" + failed).c_str(), L"Import", MB_ICONWARNING);
    edited();
}

void App::placeMedia(const MediaView& m) {
    if (exporting) return;
    qd_id v = 0, a = 0;
    for (const auto& t : tracks) {
        if (t.label == "V1") v = t.id;
        if (t.label == "A1") a = t.id;
    }
    // Overwrite at the playhead, the whole file, onto V1 / A1 (Premiere's default patch).
    qd_id ids[8];
    const double out = m.duration > 0 ? m.duration : 5.0;  // stills: 5 s
    if (qd_edit_overwrite(project, seq, m.path.c_str(), 0, out, position, m.hasVideo ? v : 0, m.hasAudio ? a : 0, ids, 8) < 0)
        MessageBoxW(hwnd, wide("The clip was not placed:\n" + lastError()).c_str(), L"FilmDraft Pro", MB_ICONWARNING);
    edited();
}

void onExportProgress(double p, void* user) {
    PostMessageW(static_cast<HWND>(user), kMsgExportProgress, 0, LPARAM(p * 1000));
}

void App::exportDialog() {
    if (exporting) return;
    if (duration <= 0) {
        MessageBoxW(hwnd, L"The sequence is empty: place a clip on the timeline first.", L"Export", MB_ICONINFORMATION);
        return;
    }
    const auto p = fileDialog(hwnd, true, L"Export Media", {{L"H.264 (MP4)", L"*.mp4"}}, L"mp4", false, nullptr);
    if (p.empty()) return;
    if (pb) qd_playback_pause(pb);
    exporting = true;
    exportProgress = 0;
    if (exportThread.joinable()) exportThread.join();
    const std::string path = utf8(p);
    HWND h = hwnd;
    exportThread = std::thread([this, path, h] {
        const int ok = qd_export(project, seq, path.c_str(), 18, &onExportProgress, h);
        auto* msg = new std::string(ok == 1 ? path : "!" + lastError());
        PostMessageW(h, kMsgExportDone, 0, LPARAM(msg));
    });
}

void App::refresh() {
    const Json info = parse(qd_project_info_json(project));
    for (const Json& s : info.at("sequences").isArray() ? info.at("sequences").asArray() : Json::Array{}) {
        if (idOf(s.at("id")) != seq) continue;
        fps = std::max(1.0, s.at("fps").asNumber(25));
        seqWidth = int(s.at("width").asNumber(1920));
        seqHeight = int(s.at("height").asNumber(1080));
    }
    duration = qd_sequence_duration(project, seq);
    tracks.clear();
    clips.clear();
    const std::string req = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}";
    const Json tl = parse(qd_bridge_call(project, req.c_str(), "project.read")).at("result");
    auto take = [&](const Json& arr, bool video) {
        if (!arr.isArray()) return;
        const auto& a = arr.asArray();
        for (std::size_t i = 0; i < a.size(); ++i) {
            TrackView t;
            t.id = idOf(a[i].at("id"));
            t.video = video;
            t.label = (video ? "V" : "A") + std::to_string(i + 1);
            t.muted = a[i].at("muted").asBool();
            t.locked = a[i].at("locked").asBool();
            tracks.push_back(t);
            for (const Json& c : a[i].at("clips").isArray() ? a[i].at("clips").asArray() : Json::Array{}) {
                ClipView v;
                v.id = idOf(c.at("id"));
                v.name = c.at("name").asString();
                v.start = c.at("start").asNumber();
                v.duration = c.at("duration").asNumber();
                v.track = tracks.size() - 1;
                v.fx = c.at("effects").isArray() && c.at("effects").size() > 0;
                clips.push_back(v);
            }
        }
    };
    take(tl.at("videoTracks"), true);
    take(tl.at("audioTracks"), false);
    media.clear();
    const Json panel = parse(qd_panel_json(project));
    for (const Json& it : panel.at("items").isArray() ? panel.at("items").asArray() : Json::Array{}) {
        MediaView m;
        m.id = idOf(it.at("id"));
        m.name = it.at("name").asString();
        m.path = it.at("path").asString();
        m.duration = it.at("duration").asNumber();
        m.hasVideo = it.at("hasVideo").asBool() || it.at("still").asBool();
        m.hasAudio = it.at("hasAudio").asBool();
        const Json& on = it.at("online");
        m.online = on.isNumber() ? on.asNumber() != 0 : on.asBool(true);
        media.push_back(m);
    }
    if (selectedMedia >= int(media.size())) selectedMedia = -1;
    if (std::none_of(clips.begin(), clips.end(), [&](const ClipView& c) { return c.id == selected; })) selected = 0;
    layout();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void App::edited() {
    dirty = true;
    refresh();
    if (pb) qd_playback_seek(pb, position);  // the picture under the playhead may have changed
}

void App::startPlayback() {
    if (pb || !seq) return;
    pb = qd_playback_create(project, seq, 0.5f);  // Half, Premiere's default playback resolution
    if (!pb) return;
    audio = qd_audio_output_open(pb, nullptr);
    qd_playback_seek(pb, 0);
    position = 0;
}

void App::stopPlayback() {
    if (audio) qd_audio_output_close(audio);
    audio = nullptr;
    if (pb) qd_playback_free(pb);
    pb = nullptr;
    frameIndex = -2;
}

void App::seek(double t) {
    position = std::clamp(t, 0.0, std::max(duration, 0.0));
    if (pb) qd_playback_seek(pb, position);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void App::togglePlay() {
    if (!pb || exporting) return;
    if (qd_playback_is_playing(pb)) qd_playback_pause(pb);
    else {
        if (position >= duration - 1e-3) seek(0);
        qd_playback_play(pb, 1.0);
    }
}

void App::split() {
    if (exporting) return;
    // The selected clip when the playhead is on it, else every clip under the playhead (Add Edit).
    bool any = false;
    for (const auto& c : clips) {
        if (position <= c.start + 1e-6 || position >= c.start + c.duration - 1e-6) continue;
        if (selected && c.id != selected) continue;
        if (qd_clip_split(project, seq, c.id, position)) any = true;
    }
    if (any) edited();
}

void App::removeSelected() {
    if (!selected || exporting) return;
    if (qd_clip_remove(project, seq, selected) == 1) {
        selected = 0;
        edited();
    }
}

void App::undo(bool redo) {
    if (exporting) return;
    if ((redo ? qd_redo(project) : qd_undo(project)) == 1) edited();
}

// ---------------------------------------------------------------- the boards: regions, live parts
void App::layout() {
    // Regions of the Main board, found from its own items (board px).
    menuHits.clear();
    for (int i = 0; i < int(std::size(kMenus)); ++i)
        if (const BoardItem* t = mainBoard.findText(kMenus[i])) menuHits.push_back({{t->r.x - 6, 0, t->r.w + 12, 28}, i});
    menuBar = {0, 0, mainBoard.w, 28};
    // Program monitor: the largest picture between the Program tab and its timecode row.
    const BoardItem* progTab = nullptr;
    for (const auto& it : mainBoard.items)
        if (it.kind == BoardItem::Kind::Text && it.text.rfind("Program:", 0) == 0) { progTab = &it; break; }
    programImage = {};
    if (progTab) {
        float best = 0;
        for (const auto& it : mainBoard.items)
            if (it.kind == BoardItem::Kind::Image && it.r.x >= progTab->r.x - 20 && it.r.y > progTab->r.bottom() &&
                it.r.y < progTab->r.y + 330 && it.r.w * it.r.h > best) {
                best = it.r.w * it.r.h;
                programImage = it.r;
            }
    }
    // Timeline: the ruler starts at its first "00:00:00:00"; the tracks are the rows labelled C1, V3 ... A4.
    const BoardItem* zero = mainBoard.findText("00:00:00:00");
    std::vector<const BoardItem*> labels;
    for (const auto& it : mainBoard.items)
        if (it.kind == BoardItem::Kind::Text && it.r.x > 440 && it.r.x < 480 && it.text.size() == 2 &&
            (it.text[0] == 'V' || it.text[0] == 'A' || it.text[0] == 'C') && std::isdigit(static_cast<unsigned char>(it.text[1])))
            labels.push_back(&it);
    std::sort(labels.begin(), labels.end(), [](auto* a, auto* b) { return a->r.y < b->r.y; });
    rowsOnBoard.clear();
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const float cy = labels[i]->r.y + labels[i]->r.h / 2;
        const float prev = i ? labels[i - 1]->r.y + labels[i - 1]->r.h / 2 : cy - 14;
        const float next = i + 1 < labels.size() ? labels[i + 1]->r.y + labels[i + 1]->r.h / 2 : cy + 21;
        const float top = (prev + cy) / 2, bottom = (cy + next) / 2;
        rowsOnBoard.push_back({labels[i]->text, {0, i ? top : cy - (bottom - cy), 0, 0}});
        rowsOnBoard.back().second.h = bottom - rowsOnBoard.back().second.y;
    }
    const float left = zero ? zero->r.x - 3 : 572;
    const float top = rowsOnBoard.empty() ? 555 : rowsOnBoard.front().second.y;
    const float bottom = rowsOnBoard.empty() ? 870 : rowsOnBoard.back().second.bottom();
    clipArea = {left, top, 1384 - left, bottom - top};
    rulerArea = {left, zero ? zero->r.y - 8 : 505, clipArea.w, top - (zero ? zero->r.y - 8 : 505)};
    // Project panel: the thumbnails grid, from the first media name to the panel's foot.
    const BoardItem* firstMedia = mainBoard.findText("Felucca_Wide.mov");
    projectGrid = firstMedia ? Rect{4, firstMedia->r.y - 70, 362, 860 - (firstMedia->r.y - 70)} : Rect{4, 554, 362, 306};
    playButton = {programImage.x + programImage.w / 2 - 20, programImage.bottom() + 54, 40, 30};
    // Home: its two buttons and the recent-projects table.
    if (const BoardItem* t = homeBoard.findText("New project")) homeNew = {t->r.x - 22, t->r.y - 8, t->r.w + 44, t->r.h + 16};
    if (const BoardItem* t = homeBoard.findText("Open project")) homeOpen = {t->r.x - 16, t->r.y - 8, t->r.w + 32, t->r.h + 16};
    const BoardItem* nameHead = homeBoard.findText("Name");
    homeTable = nameHead ? Rect{252, nameHead->r.bottom() + 12, 796, 420} : Rect{252, 210, 796, 420};

    // The sequence's tracks onto the board's rows (V1..V3 and A1..A4 by name).
    for (auto& t : tracks) {
        t.y = t.h = 0;
        for (const auto& [label, row] : rowsOnBoard)
            if (label == t.label) { t.y = row.y; t.h = row.h; }
    }
}

void App::setTheme(const std::string& name) {
    if (!tokens.hasTheme(name)) return;
    theme = name;
    colors = tokens.boardColors(theme);
    PWSTR local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        const auto dir = std::filesystem::path(local) / L"FilmDraft Pro";
        CoTaskMemFree(local);
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        std::ofstream(dir / L"theme.txt", std::ios::trunc) << theme << "\n";
    }
    if (hwnd) InvalidateRect(hwnd, nullptr, FALSE);
}

std::vector<std::string> App::recent() const {
    std::vector<std::string> out;
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return out;
    std::ifstream in(std::filesystem::path(local) / L"FilmDraft Pro" / L"recent.txt");
    CoTaskMemFree(local);
    for (std::string line; std::getline(in, line) && out.size() < 8;)
        if (!line.empty()) out.push_back(line);
    return out;
}

void App::rememberRecent(const std::string& path) {
    auto list = recent();
    list.erase(std::remove(list.begin(), list.end(), path), list.end());
    list.insert(list.begin(), path);
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return;
    const auto dir = std::filesystem::path(local) / L"FilmDraft Pro";
    CoTaskMemFree(local);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream out(dir / L"recent.txt", std::ios::trunc);
    for (std::size_t i = 0; i < list.size() && i < 8; ++i) out << list[i] << "\n";
}

void App::askThumb(std::size_t i) {
    const MediaView m = media[i];
    {
        std::lock_guard lock(thumbMutex);
        Thumb& t = thumbs[m.path];
        if (t.asked || !m.hasVideo) return;
        t.asked = true;
    }
    HWND h = hwnd;
    thumbThreads.emplace_back([this, m, h] {  // decoding never runs on the interface thread
        int w = 0, hh = 0;
        std::vector<std::uint8_t> px;
        const double at = std::min(1.0, m.duration / 2);
        if (qd_media_thumbnail(m.path.c_str(), at, 320, 180, nullptr, 0, &w, &hh) == 1) {
            px.resize(std::size_t(w) * std::size_t(hh) * 4);
            if (qd_media_thumbnail(m.path.c_str(), at, 320, 180, px.data(), w * 4, &w, &hh) != 1) px.clear();
        }
        std::lock_guard lock(thumbMutex);
        Thumb& t = thumbs[m.path];
        t.px = std::move(px);
        t.w = w;
        t.h = hh;
        PostMessageW(h, kMsgThumb, 0, 0);
    });
}

void App::liveText(const BoardItem& it, const std::string& s, Color c) {
    TextStyle t;
    t.family = it.mono ? Fonts::numbers : Fonts::ui;
    t.size = it.size * zoom;
    t.weight = it.weight >= 650 ? Weight::Bold : it.weight >= 550 ? Weight::SemiBold : it.weight >= 450 ? Weight::Medium : Weight::Regular;
    t.color = c.a() ? c : T(it.color);
    t.align = it.align;
    const Rect r = toBoard(it.r);
    (void)canvas->text(s, {r.x, r.y, std::max(r.w, 300 * zoom), r.h}, t);
}

void App::paint() {
    if (!canvas) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float W = float(rc.right) / scale.factor(), H = float(rc.bottom) / scale.factor();
    const Board& b = screen == Screen::Home ? homeBoard : mainBoard;
    zoom = std::min(W / b.w, H / b.h);  // the whole board, as designed, at the largest size the window allows
    ox = std::floor((W - b.w * zoom) / 2);
    oy = std::floor((H - b.h * zoom) / 2);
    canvas->begin();
    canvas->clear(T(kDark.pasteboard));
    if (screen == Screen::Home) paintHome();
    else paintEdit();
    if (!canvas->end()) {  // the graphics device was reset: start the window target again
        if (auto c = Canvas::createForWindow(hwnd, scale)) {
            canvas = std::move(c.value());
            (void)canvas->loadFonts(fontsDir);
        }
    }
}

void App::paintHome() {
    // The recent-projects rows are this machine's; the rest is the board.
    drawBoard(*canvas, homeBoard, ox, oy, zoom, [&](const BoardItem& it) { return within(homeTable, it.r); }, colors);
    const auto list = recent();
    float y = homeTable.y;
    TextStyle name;
    name.size = 13 * zoom;
    name.color = T(kDark.textStrong);
    TextStyle path = name;
    path.size = 11 * zoom;
    path.color = T(kDark.textFaint);
    for (const auto& p : list) {
        const std::filesystem::path fp(wide(p));
        (void)canvas->text(utf8(fp.stem().wstring()), toBoard({364, y + 14, 400, 16}), name);
        (void)canvas->text(utf8(fp.parent_path().wstring()), toBoard({364, y + 32, 400, 14}), path);
        y += 62;
    }
    if (list.empty()) {
        TextStyle t;
        t.size = 13 * zoom;
        t.color = T(kDark.textFaint);
        (void)canvas->text("No recent projects yet. Start with New project.", toBoard({364, homeTable.y + 20, 500, 20}), t);
    }
}

void App::paintEdit() {
    // Live parts replace the board's sample content: the program picture, the clips on the tracks, the ruler's
    // marks and playhead, and the media in Project.
    drawBoard(*canvas, mainBoard, ox, oy, zoom, [&](const BoardItem& it) {
        if (programImage.w > 0 && it.kind == BoardItem::Kind::Image && std::fabs(it.r.x - programImage.x) < 1 &&
            std::fabs(it.r.y - programImage.y) < 1)
            return true;
        if (within(clipArea, it.r) || within(rulerArea, it.r) || within(projectGrid, it.r)) return true;
        // The sample texts that the engine's values replace.
        if (it.kind == BoardItem::Kind::Text &&
            (it.text == "00:00:19:10" || it.text == "00:00:48:00" || it.text.rfind("Program:", 0) == 0 ||
             it.text.rfind("Project:", 0) == 0 || it.text == "Aswan Diaries · Episode 3" || it.text == "Episode 3 · Main"))
            return true;
        return false;
    }, colors);
    for (const auto& it : mainBoard.items) {
        if (it.kind != BoardItem::Kind::Text) continue;
        if (it.text == "00:00:19:10") liveText(it, timecode(position, fps));
        else if (it.text == "00:00:48:00") liveText(it, timecode(duration, fps));
        else if (it.text.rfind("Program:", 0) == 0) liveText(it, "Program: Sequence 01");
        else if (it.text.rfind("Project:", 0) == 0) liveText(it, "Project: " + projectName);
        else if (it.text == "Aswan Diaries · Episode 3") liveText(it, projectName);
        else if (it.text == "Episode 3 · Main" && it.r.y > 400 && it.r.y < 500) liveText(it, "Sequence 01");
    }
    // Program monitor: the engine's frame at the sequence's aspect, black around it.
    if (programImage.w > 0) {
        const Rect area = toBoard(programImage);
        canvas->fillRect(area, rgb(0x000000));
        if (pb) {
            int w = 0, h = 0;
            if (qd_playback_frame(pb, nullptr, 0, &w, &h) >= 0 && w > 0 && h > 0) {
                if (w != frameW || h != frameH) frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
                frameW = w;
                frameH = h;
                frameIndex = qd_playback_frame(pb, frame.data(), w * 4, &w, &h);
            }
        }
        if (!frame.empty() && frameIndex >= 0) canvas->drawImage(frame.data(), frameW, frameH, frameW * 4, area);
    }
    // Ruler marks: a labelled mark every N seconds from the zoom.
    double step = 1;
    for (double s : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0})
        if ((step = s) * pxPerSec >= 80) break;
    canvas->pushClip(toBoard(rulerArea));
    TextStyle rl;
    rl.family = Fonts::numbers;
    rl.size = 9.5f * zoom;
    rl.color = T(kDark.textMuted);
    for (double t = std::floor(scrollSec / step) * step; timeToX(t) < rulerArea.right(); t += step) {
        const float x = timeToX(t);
        canvas->line({ox + x * zoom, oy + (rulerArea.bottom() - 8) * zoom}, {ox + x * zoom, oy + rulerArea.bottom() * zoom}, 1, T(kDark.textFaint));
        (void)canvas->text(timecode(t, fps), toBoard({x + 3, rulerArea.y + 2, 80, 12}), rl);
    }
    canvas->popClip();
    // Clips on their rows: label colours from the board (Violet video, Caribbean audio), names, selection.
    canvas->pushClip(toBoard(clipArea));
    for (const ClipView& c : clips) {
        const TrackView& t = tracks[c.track];
        if (t.h <= 0) continue;
        const double start = (dragClip && c.id == selected) ? dragStart : c.start;
        const Rect r{timeToX(start), t.y + 1, float(c.duration * pxPerSec), t.h - 2};
        if (r.right() < clipArea.x || r.x > clipArea.right()) continue;
        const LabelColor& lc = t.video ? kLabels[0] : kLabels[2];
        const Rect br = toBoard(r);
        canvas->fillRoundRect(br, 2 * zoom, lc.clip);
        if (!t.video) canvas->fillRect({br.x + zoom, br.y + br.h * 0.45f, std::max(0.f, br.w - 2 * zoom), br.h * 0.55f - zoom}, lc.wave);
        TextStyle n;
        n.size = 11 * zoom;
        n.color = rgb(0xFFFFFF);
        (void)canvas->text(c.name, {br.x + 6 * zoom, br.y, std::max(0.f, br.w - 12 * zoom), std::min(br.h, 18 * zoom)}, n);
        if (c.id == selected) canvas->strokeRect(br, Size::selection * zoom, rgb(0xFFFFFF));
    }
    canvas->popClip();
    // Playhead: pointed head on the ruler's bottom edge, amber line through the tracks.
    const float px = timeToX(position);
    if (px >= clipArea.x && px <= clipArea.right()) {
        const float X = ox + px * zoom, yr = oy + rulerArea.bottom() * zoom;
        canvas->line({X, yr}, {X, oy + clipArea.bottom() * zoom}, 1, T(kDark.accent));
        canvas->fillPolygon({{X - 5.5f * zoom, yr - 16 * zoom}, {X + 5.5f * zoom, yr - 16 * zoom}, {X + 5.5f * zoom, yr - 6 * zoom},
                             {X, yr}, {X - 5.5f * zoom, yr - 6 * zoom}},
                            T(kDark.accent));
    }
    if (clips.empty()) {
        TextStyle t;
        t.align = Align::Center;
        t.size = 12 * zoom;
        t.color = T(kDark.textFaint);
        (void)canvas->text("Double-click media in Project, or drop files here", toBoard(clipArea), t);
    }
    // Project: the real media as the board's tiles (picture 111 x 62, duration badge, name under it).
    const float tileW = 111, tileH = 62, gapX = 6, gapY = 27;
    for (std::size_t i = 0; i < media.size(); ++i) {
        const float x = 12 + float(i % 3) * (tileW + gapX), y = projectGrid.y + 4 + float(i / 3) * (tileH + gapY);
        if (y + tileH > projectGrid.bottom()) break;
        const Rect tile = toBoard({x, y, tileW, tileH});
        canvas->fillRoundRect(tile, 3 * zoom, rgb(0x000000));
        askThumb(i);
        {
            std::lock_guard lock(thumbMutex);
            const Thumb& th = thumbs[media[i].path];
            if (!th.px.empty()) canvas->drawImage(th.px.data(), th.w, th.h, th.w * 4, tile);
        }
        if (int(i) == selectedMedia) canvas->strokeRoundRect(tile, 3 * zoom, 2 * zoom, T(kDark.accent));
        TextStyle d;
        d.family = Fonts::numbers;
        d.size = 10 * zoom;
        d.color = rgb(0xFFFFFF);
        d.align = Align::Trailing;
        (void)canvas->text(timecode(media[i].duration, fps).substr(3, 5), toBoard({x, y + tileH - 16, tileW - 6, 14}), d);
        TextStyle nm;
        nm.size = 11 * zoom;
        nm.color = media[i].online ? T(kDark.text) : T(kDark.negative);
        (void)canvas->text(media[i].name, toBoard({x, y + tileH + 4, tileW, 16}), nm);
    }
    if (media.empty()) {
        TextStyle t;
        t.align = Align::Center;
        t.size = 12 * zoom;
        t.color = T(kDark.textFaint);
        (void)canvas->text("Import media to start (Ctrl+I, or drop files here)", toBoard({4, projectGrid.y + 40, 362, 20}), t);
    }
}

// ---------------------------------------------------------------- input (board px)
void App::showMenu(int index, float x, float y) {
    HMENU m = CreatePopupMenu();
    auto add = [&](UINT id, const wchar_t* text, bool on = true) { AppendMenuW(m, MF_STRING | (on ? 0 : MF_GRAYED), id, text); };
    const bool idle = !exporting;
    switch (index) {
    case 0:
        add(CmdNew, L"New Project\tCtrl+Alt+N", idle);
        add(CmdOpen, L"Open Project...\tCtrl+O", idle);
        add(CmdHome, L"Home", idle);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        add(CmdSave, L"Save\tCtrl+S", idle);
        add(CmdSaveAs, L"Save As...\tCtrl+Shift+S", idle);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        add(CmdImport, L"Import...\tCtrl+I", idle);
        add(CmdExport, L"Export Media...\tCtrl+M", idle);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        add(CmdExit, L"Exit\tCtrl+Q");
        break;
    case 1:
        add(CmdUndo, L"Undo\tCtrl+Z", idle);
        add(CmdRedo, L"Redo\tCtrl+Shift+Z", idle);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        add(CmdClear, L"Clear\tDelete", idle && selected != 0);
        break;
    case 2: add(CmdPlace, L"Overwrite\t.", idle && selectedMedia >= 0); break;
    case 3: add(CmdAddEdit, L"Add Edit\tCtrl+K", idle); break;
    case 6:
        add(CmdZoomIn, L"Zoom In\t=");
        add(CmdZoomOut, L"Zoom Out\t-");
        add(CmdZoomFit, L"Zoom to Sequence\t\\");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING | (theme == "amber" ? MF_CHECKED : 0), CmdThemeAmber, L"Theme: FilmDraft (amber)");
        AppendMenuW(m, MF_STRING | (theme == "dark" ? MF_CHECKED : 0), CmdThemeDark, L"Theme: Dark (blue)");
        AppendMenuW(m, MF_STRING | (theme == "light" ? MF_CHECKED : 0), CmdThemeLight, L"Theme: Light");
        break;
    case 8: add(CmdAbout, L"About FilmDraft Pro"); break;
    default: add(0, L"(next)", false); break;
    }
    POINT pt{LONG((ox + x * zoom) * scale.factor()), LONG((oy + y * zoom) * scale.factor())};
    ClientToScreen(hwnd, &pt);
    TrackPopupMenuEx(m, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, hwnd, nullptr);
    DestroyMenu(m);
}

void App::mouseDown(float x, float y, bool dbl) {
    if (screen == Screen::Home) {
        if (inside(homeNew, x, y)) { if (newProject()) screen = Screen::Edit; }
        else if (inside(homeOpen, x, y)) openDialog();
        else if (inside(homeTable, x, y)) {
            const auto list = recent();
            const int row = int((y - homeTable.y) / 62);
            if (row >= 0 && row < int(list.size()) && openProject(list[std::size_t(row)])) screen = Screen::Edit;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    for (const auto& [r, i] : menuHits)
        if (inside(r, x, y)) { showMenu(i, r.x, r.bottom()); return; }
    SetCapture(hwnd);
    if (inside(playButton, x, y)) { togglePlay(); return; }
    if (inside(programImage, x, y)) { togglePlay(); return; }
    if (inside(projectGrid, x, y)) {
        const int col = int((x - 12) / 117), row = int((y - projectGrid.y - 4) / 89);
        const int i = row * 3 + col;
        if (col >= 0 && col < 3 && i >= 0 && i < int(media.size())) {
            selectedMedia = i;
            if (dbl) placeMedia(media[std::size_t(i)]);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (inside(rulerArea, x, y)) {
        dragPlayhead = true;
        seek(xToTime(x));
        return;
    }
    if (inside(clipArea, x, y)) {
        for (const auto& c : clips) {
            const TrackView& t = tracks[c.track];
            if (t.h <= 0 || y < t.y || y >= t.y + t.h) continue;
            const float cx = timeToX(c.start), cw = float(c.duration * pxPerSec);
            if (x >= cx && x < cx + cw) {
                selected = c.id;
                dragClip = !t.locked && !exporting;
                dragMoved = false;
                dragOffset = xToTime(x) - c.start;
                dragStart = c.start;
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
        }
        selected = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void App::mouseMove(float x, float, bool left) {
    if (!left) return;
    if (dragPlayhead) seek(xToTime(x));
    if (dragClip) {
        double s = std::max(0.0, xToTime(x) - dragOffset);
        const double tol = 6 / pxPerSec;  // snapping (Premiere's S), on by default
        std::vector<double> edges{position, 0};
        double len = 0;
        for (const auto& c : clips) {
            if (c.id == selected) { len = c.duration; continue; }
            edges.push_back(c.start);
            edges.push_back(c.start + c.duration);
        }
        for (double e : edges) {
            if (std::fabs(s - e) < tol) { s = e; break; }
            if (std::fabs(s + len - e) < tol) { s = e - len; break; }
        }
        dragMoved = dragMoved || std::fabs(s - dragStart) > 1e-9;
        dragStart = s;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void App::mouseUp() {
    ReleaseCapture();
    dragPlayhead = false;
    if (dragClip) {
        dragClip = false;
        if (dragMoved) {
            if (qd_clip_move(project, seq, selected, dragStart, 0) != 1)
                MessageBoxW(hwnd, wide("The clip did not move:\n" + lastError()).c_str(), L"FilmDraft Pro", MB_ICONWARNING);
            edited();
        }
    }
}

void App::key(WPARAM vk) {
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (ctrl) {
        switch (vk) {
        case 'N': if (alt && newProject()) screen = Screen::Edit; return;
        case 'O': openDialog(); return;
        case 'S': save(shift); return;
        case 'I': importDialog(); return;
        case 'M': exportDialog(); return;
        case 'Z': undo(shift); return;
        case 'Y': undo(true); return;
        case 'K': split(); return;
        case 'Q': PostMessageW(hwnd, WM_CLOSE, 0, 0); return;
        }
        return;
    }
    if (screen != Screen::Edit) return;
    switch (vk) {
    case VK_SPACE: togglePlay(); break;
    case 'K': if (pb) qd_playback_pause(pb); break;
    case 'L': if (pb && !exporting) qd_playback_play(pb, 1.0); break;
    case 'J': if (pb && !exporting) qd_playback_play(pb, -1.0); break;
    case VK_LEFT: if (pb) qd_playback_step(pb, shift ? -5 : -1); break;
    case VK_RIGHT: if (pb) qd_playback_step(pb, shift ? 5 : 1); break;
    case VK_HOME: seek(0); break;
    case VK_END: seek(duration); break;
    case VK_DELETE: case VK_BACK: removeSelected(); break;
    case 'C': split(); break;
    case VK_OEM_PERIOD: if (selectedMedia >= 0) placeMedia(media[std::size_t(selectedMedia)]); break;
    case VK_OEM_PLUS: pxPerSec = std::min(2000.0, pxPerSec * 1.5); break;
    case VK_OEM_MINUS: pxPerSec = std::max(0.5, pxPerSec / 1.5); break;
    case VK_OEM_5:
        if (duration > 0) { pxPerSec = std::max(0.5, double(clipArea.w - 40) / duration); scrollSec = 0; }
        break;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------- window procedure
LRESULT CALLBACK App::proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_app && g_app->hwnd == h) return g_app->handle(m, w, l);
    return DefWindowProcW(h, m, w, l);
}

LRESULT App::handle(UINT m, WPARAM w, LPARAM l) {
    const float f = scale.factor();
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        paint();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (canvas) canvas->resize(LOWORD(l), HIWORD(l));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED: {
        scale = Scale::fromDpi(HIWORD(w));
        if (canvas) canvas->setScale(scale);
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(l);
        mm->ptMinTrackSize = {LONG(Size::minWindowWidth * f), LONG(Size::minWindowHeight * f)};
        return 0;
    }
    case WM_TIMER: {
        if (!pb) return 0;
        const double p = qd_playback_position(pb);
        int fw = 0, fh = 0;
        const long long idx = qd_playback_frame(pb, nullptr, 0, &fw, &fh);
        if (p != position || idx != frameIndex) {
            position = p;
            // Keep the playhead in view while playing (page by page, like Premiere).
            if (qd_playback_is_playing(pb) && timeToX(position) > clipArea.right() - 20)
                scrollSec = position - 20 / pxPerSec;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    // Window px -> board px (the board is drawn at `zoom`, its corner at ox, oy).
    case WM_LBUTTONDOWN: mouseDown((GET_X_LPARAM(l) / f - ox) / zoom, (GET_Y_LPARAM(l) / f - oy) / zoom, false); return 0;
    case WM_LBUTTONDBLCLK: mouseDown((GET_X_LPARAM(l) / f - ox) / zoom, (GET_Y_LPARAM(l) / f - oy) / zoom, true); return 0;
    case WM_MOUSEMOVE: mouseMove((GET_X_LPARAM(l) / f - ox) / zoom, (GET_Y_LPARAM(l) / f - oy) / zoom, (w & MK_LBUTTON) != 0); return 0;
    case WM_LBUTTONUP: mouseUp(); return 0;
    case kMsgThumb: InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL: {
        const int d = GET_WHEEL_DELTA_WPARAM(w);
        if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) pxPerSec = std::clamp(pxPerSec * (d > 0 ? 1.25 : 0.8), 1.0, 2000.0);
        else scrollSec = std::max(0.0, scrollSec - d / 120.0 * 60 / pxPerSec);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN: key(w); return 0;
    case WM_SYSKEYDOWN:
        if (w == 'N' && GetKeyState(VK_CONTROL) < 0) { if (newProject()) screen = Screen::Edit; return 0; }
        break;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case CmdNew: if (newProject()) screen = Screen::Edit; break;
        case CmdHome: screen = Screen::Home; InvalidateRect(hwnd, nullptr, FALSE); break;
        case CmdThemeAmber: setTheme("amber"); break;
        case CmdThemeDark: setTheme("dark"); break;
        case CmdThemeLight: setTheme("light"); break;
        case CmdOpen: openDialog(); break;
        case CmdSave: save(false); break;
        case CmdSaveAs: save(true); break;
        case CmdImport: importDialog(); break;
        case CmdExport: exportDialog(); break;
        case CmdExit: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
        case CmdUndo: undo(false); break;
        case CmdRedo: undo(true); break;
        case CmdClear: removeSelected(); break;
        case CmdAddEdit: split(); break;
        case CmdPlace: if (selectedMedia >= 0) placeMedia(media[std::size_t(selectedMedia)]); break;
        case CmdZoomIn: key(VK_OEM_PLUS); break;
        case CmdZoomOut: key(VK_OEM_MINUS); break;
        case CmdZoomFit: key(VK_OEM_5); break;
        case CmdAbout: {
            const std::string text = std::string("FilmDraft Pro 2027\nDraft Core ") + qd_version() + "\n\nAn EffectDraft product.";
            MessageBoxW(hwnd, wide(text).c_str(), L"About FilmDraft Pro", MB_ICONINFORMATION);
            break;
        }
        }
        return 0;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(w);
        std::vector<std::string> paths;
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            wchar_t buf[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, buf, UINT(std::size(buf)))) paths.push_back(utf8(buf));
        }
        DragFinish(drop);
        if (screen == Screen::Home && newProject()) screen = Screen::Edit;
        const std::size_t before = media.size();
        importFiles(paths);
        for (std::size_t i = before; i < media.size(); ++i) placeMedia(media[i]);  // dropped files go on the timeline
        return 0;
    }
    case kMsgExportProgress:
        exportProgress = double(l) / 1000.0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case kMsgExportDone: {
        std::unique_ptr<std::string> msg(reinterpret_cast<std::string*>(l));
        if (exportThread.joinable()) exportThread.join();
        exporting = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        if (!msg->empty() && (*msg)[0] == '!')
            MessageBoxW(hwnd, wide("The export failed:\n" + msg->substr(1)).c_str(), L"Export", MB_ICONERROR);
        else if (MessageBoxW(hwnd, wide("Exported:\n" + *msg + "\n\nShow it in its folder?").c_str(), L"Export",
                             MB_YESNO | MB_ICONINFORMATION) == IDYES)
            ShellExecuteW(nullptr, L"open", L"explorer.exe", wide("/select,\"" + *msg + "\"").c_str(), nullptr, SW_SHOWNORMAL);
        return 0;
    }
    case WM_CLOSE:
        if (exporting) {
            MessageBoxW(hwnd, L"Wait for the export to finish.", L"FilmDraft Pro", MB_ICONINFORMATION);
            return 0;
        }
        if (!confirmDiscard()) return 0;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, kTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, m, w, l);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring open = cmd ? cmd : L"";
    if (open.size() >= 2 && open.front() == L'"' && open.back() == L'"') open = open.substr(1, open.size() - 2);
    App app;
    if (!app.init(inst, open)) return 1;
    const int rc = app.run();
    CoUninitialize();
    return rc;
}

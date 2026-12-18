// FilmDraft Pro 2027 - the Editing workspace on DraftUI, driven by the engine through the C API only.
// Layout from the FilmDraft Pro 2027 handoff (board "Main"): menu bar 28, header 40, then Source / Program /
// Properties over Project / Tools / Timeline / Meters. What works here: new / open / save, import (menu, button,
// drag from Explorer), placing media on the timeline (double-click), playback with sound, J K L, frame steps,
// selecting / moving / cutting / deleting clips, undo / redo, zoom, export to MP4.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "draftui/Canvas.h"
#include "draftui/Controls.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace {
using namespace draftui;
using qd::Json;

constexpr UINT kMsgExportProgress = WM_APP + 1;
constexpr UINT kMsgExportDone = WM_APP + 2;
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
    const long long total = (long long)std::floor(seconds * fps + 1e-6);
    const int f = int(total % (long long)std::lround(fps));
    const long long s = total / (long long)std::lround(fps);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld:%02d", s / 3600, (s / 60) % 60, s % 60, f);
    return buf;
}

bool inside(const Rect& r, float x, float y) { return x >= r.x && x < r.right() && y >= r.y && y < r.bottom(); }

struct TrackView {
    qd_id id = 0;
    std::string label;  // V1, A1 ...
    bool video = true, muted = false, locked = false;
    float y = 0, h = 0;  // design px, inside the tracks area
};
struct ClipView {
    qd_id id = 0;
    std::string name;
    double start = 0, duration = 0;
    std::size_t track = 0;  // index into tracks
    bool fx = false;
};
struct MediaView {
    qd_id id = 0;
    std::string name, path;
    double duration = 0;
    bool hasVideo = false, hasAudio = false, online = true;
};

class App {
public:
    bool init(HINSTANCE inst, const std::wstring& openPath);
    int run();

private:
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT handle(UINT m, WPARAM w, LPARAM l);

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

    // drawing
    void layout();
    void paint();
    void drawMenuBar();
    void drawHeader();
    void drawPanel(const Rect& r, std::string_view title);
    void drawSource();
    void drawProgram();
    void drawProperties();
    void drawProject();
    void drawTools();
    void drawTimeline();
    void drawMeters();
    float timeToX(double t) const { return tracksArea.x + float((t - scrollSec) * pxPerSec); }
    double xToTime(float x) const { return std::max(0.0, scrollSec + double(x - tracksArea.x) / pxPerSec); }
    void showMenu(int index, float x, float y);

    // input
    void mouseDown(float x, float y, bool dbl);
    void mouseMove(float x, float y, bool left);
    void mouseUp(float x, float y);
    void key(WPARAM vk);

    HWND hwnd = nullptr;
    std::unique_ptr<Canvas> canvas;
    Scale scale;
    std::string fontsDir;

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
    qd_id selected = 0;
    int selectedMedia = -1;

    double pxPerSec = 40, scrollSec = 0;
    bool dragClip = false, dragPlayhead = false, dragMoved = false;
    double dragOffset = 0, dragStart = 0;
    std::vector<std::uint8_t> frame;
    int frameW = 0, frameH = 0;
    long long frameIndex = -2;
    // The Source thumbnail is decoded on a thread of its own (opening a file can take a while), then shown.
    std::mutex thumbMutex;
    std::vector<std::uint8_t> thumb;
    int thumbW = 0, thumbH = 0, thumbFor = -2;
    std::thread thumbThread;

    std::thread exportThread;
    std::atomic<bool> exporting{false};
    double exportProgress = 0;
    std::string status;

    // layout (design px)
    float W = 1440, H = 900;
    Rect menuBar, header, source, program, props, projectPanel, tools, timeline, meters;
    Rect monitorImage, transportPlay, rulerArea, tracksArea, headerColumn, importButton, exportButton;
    std::vector<std::pair<Rect, int>> menuHits;
};

App* g_app = nullptr;

const char* kMenus[] = {"File", "Edit", "Clip", "Sequence", "Markers", "Graphics and Titles", "View", "Window", "Help"};
enum Cmd : UINT {
    CmdNew = 100, CmdOpen, CmdSave, CmdSaveAs, CmdImport, CmdExport, CmdExit,
    CmdUndo = 200, CmdRedo, CmdClear,
    CmdAddEdit = 300, CmdPlace,
    CmdZoomIn = 400, CmdZoomOut, CmdZoomFit,
    CmdAbout = 500,
};

// ---------------------------------------------------------------- start-up
bool App::init(HINSTANCE inst, const std::wstring& openPath) {
    g_app = this;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t exe[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    const std::filesystem::path dir = std::filesystem::path(std::wstring(exe, n)).parent_path();
    fontsDir = utf8((dir / L"fonts").wstring());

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
    // 1440 x 900 design px at this monitor's scale, kept inside the work area.
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int ww = std::min(int(1440 * scale.factor()), int(work.right - work.left));
    const int wh = std::min(int(900 * scale.factor()), int(work.bottom - work.top));
    SetWindowPos(hwnd, nullptr, work.left + (work.right - work.left - ww) / 2, work.top + (work.bottom - work.top - wh) / 2,
                 ww, wh, SWP_NOZORDER);
    auto c = Canvas::createForWindow(hwnd, scale);
    if (!c) {
        MessageBoxW(hwnd, wide(c.error().message).c_str(), L"FilmDraft Pro", MB_ICONERROR);
        return false;
    }
    canvas = std::move(c.value());
    if (auto f = canvas->loadFonts(fontsDir); !f)
        MessageBoxW(hwnd, wide(f.error().message).c_str(), L"FilmDraft Pro", MB_ICONWARNING);
    if (openPath.empty() || !openProject(utf8(openPath))) newProject();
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
    if (thumbThread.joinable()) thumbThread.join();
    stopPlayback();
    if (project) qd_project_free(project);
    return 0;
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
    if (!p.empty()) openProject(utf8(p));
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

// ---------------------------------------------------------------- layout and drawing
void App::layout() {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    W = float(rc.right) / scale.factor();
    H = float(rc.bottom) / scale.factor();
    const float g = Size::panelGap;
    menuBar = {0, 0, W, Size::menuBar};
    header = {0, menuBar.bottom(), W, Size::header};
    const float top = header.bottom() + g, avail = H - top - g;
    const float topH = std::floor(avail * 0.52f), botY = top + topH + g, botH = H - botY - g;
    const float propsW = 300, sourceW = std::floor((W - propsW - 4 * g) * 0.42f);
    source = {g, top, sourceW, topH};
    program = {source.right() + g, top, W - propsW - sourceW - 4 * g, topH};
    props = {program.right() + g, top, propsW, topH};
    const float projectW = std::floor(W * 0.24f);
    projectPanel = {g, botY, projectW, botH};
    tools = {projectPanel.right() + g, botY, 36, botH};
    meters = {W - g - 40, botY, 40, botH};
    timeline = {tools.right() + g, botY, meters.x - g - tools.right() - g, botH};
    // Program monitor: tab 30, footer 28, transport 34.
    monitorImage = {program.x, program.y + Size::panelTabs, program.w, program.h - Size::panelTabs - 28 - 34};
    transportPlay = {program.x + program.w / 2 - 16, program.bottom() - 31, 32, 28};
    // Timeline: tab 30, timecode row 30, ruler 24, then tracks; header column 176.
    headerColumn = {timeline.x, timeline.y + Size::panelTabs + 30 + 24, Size::trackHeader, 0};
    rulerArea = {timeline.x + Size::trackHeader, timeline.y + Size::panelTabs + 30, timeline.w - Size::trackHeader - 14, 24};
    tracksArea = {rulerArea.x, rulerArea.bottom(), rulerArea.w, timeline.bottom() - rulerArea.bottom()};
    headerColumn.h = tracksArea.h;
    // Track heights (2027 timeline): V3 / V2 28, V1 50, A1 52, A2..A4 41; videos from the top in reverse order.
    float y = 0;
    std::vector<std::size_t> order;
    for (std::size_t i = tracks.size(); i-- > 0;)
        if (tracks[i].video) order.push_back(i);
    for (std::size_t i = 0; i < tracks.size(); ++i)
        if (!tracks[i].video) order.push_back(i);
    for (std::size_t i : order) {
        TrackView& t = tracks[i];
        t.h = t.label == "V1" ? 50.f : t.label == "A1" ? 52.f : t.video ? 28.f : 41.f;
        t.y = y;
        y += t.h + 1;
    }
    exportButton = {W - 12 - 72, header.y + 8, 72, 24};
}

void App::drawPanel(const Rect& r, std::string_view title) {
    canvas->fillRoundRect(r, Size::radiusS, kDark.panel);
    TextStyle t;
    t.color = kDark.textStrong;
    t.weight = Weight::Medium;
    TextStyle measure = t;
    const float w = canvas->measureText(title, measure);
    (void)canvas->text(title, {r.x + 12, r.y, w + 2, Size::panelTabs}, t);
    canvas->fillRect({r.x + 12, r.y + Size::panelTabs - 1, w, 1}, kDark.accent);  // active tab: 1 px amber
    canvas->fillRect({r.x, r.y + Size::panelTabs, r.w, 1}, kDark.border);
}

void App::drawMenuBar() {
    canvas->fillRect(menuBar, kDark.bar);
    menuHits.clear();
    float x = 10;
    TextStyle t;
    t.color = kDark.text;
    for (int i = 0; i < int(std::size(kMenus)); ++i) {
        const float w = canvas->measureText(kMenus[i], t) + 16;
        (void)canvas->text(kMenus[i], {x + 8, 0, w - 16, Size::menuBar}, t);
        menuHits.push_back({{x, 0, w, Size::menuBar}, i});
        x += w;
    }
}

void App::drawHeader() {
    canvas->fillRect(header, kDark.bar);
    canvas->fillRect({0, header.bottom() - 1, W, 1}, kDark.border);
    TextStyle t;
    t.color = kDark.textMuted;
    (void)canvas->text("Home", {12, header.y, 40, header.h}, t);
    // Mode tabs Import / Edit / Export; the active one has the slanted amber indicator.
    TextStyle mode;
    mode.size = TypeSize::modeTab;
    mode.weight = Weight::Medium;
    float x = 72;
    for (const char* name : {"Import", "Edit", "Export"}) {
        const bool active = std::string_view(name) == "Edit";
        mode.color = active ? kDark.textStrong : kDark.textMuted;
        const float w = canvas->measureText(name, mode);
        (void)canvas->text(name, {x, header.y, w + 2, header.h}, mode);
        if (active) {
            const float y0 = header.bottom() - 3, y1 = header.bottom() - 1;
            const float slant = 2 * std::tan(kSlantDegrees * 3.14159265f / 180.f);
            canvas->fillPolygon({{x + slant, y0}, {x + w + slant, y0}, {x + w, y1}, {x, y1}}, kDark.accent);
        }
        x += w + 24;
    }
    // Project name and save state in the middle.
    TextStyle name;
    name.align = Align::Center;
    name.color = kDark.textStrong;
    name.weight = Weight::Medium;
    std::string title = projectName + (exporting ? "  ·  Exporting " + std::to_string(int(exportProgress * 100)) + " %"
                                                 : dirty ? "  ·  Edited" : "  ·  Saved");
    (void)canvas->text(title, {W / 2 - 240, header.y, 480, header.h}, name);
    // Workspaces (Editing is the one built so far).
    TextStyle ws;
    float wx = W / 2 + 260;
    for (const char* n : {"Editing", "Color", "Audio", "Captions and Graphics"}) {
        const bool active = std::string_view(n) == "Editing";
        ws.color = active ? kDark.accent : kDark.textFaint;
        const float w = canvas->measureText(n, ws);
        if (wx + w > exportButton.x - 12) break;
        (void)canvas->text(n, {wx, header.y, w + 2, header.h}, ws);
        wx += w + 18;
    }
    const auto style = buttonStyle(ButtonKind::Primary, exporting ? State::Disabled : State::Default);
    (void)drawButton(*canvas, exportButton, "Export", style);
}

void App::drawSource() {
    drawPanel(source, "Source");
    const Rect area{source.x, source.y + Size::panelTabs, source.w, source.h - Size::panelTabs - 28};
    canvas->fillRect(area, kDark.pasteboard);
    TextStyle t;
    t.align = Align::Center;
    t.color = kDark.textFaint;
    if (selectedMedia < 0) {
        (void)canvas->text("Double-click a clip in Project to place it", area, t);
        return;
    }
    const MediaView& m = media[std::size_t(selectedMedia)];
    if (thumbFor != selectedMedia) {
        {
            std::lock_guard lock(thumbMutex);
            thumbFor = selectedMedia;
            thumb.clear();
        }
        if (thumbThread.joinable()) thumbThread.join();
        if (m.hasVideo) {
            const std::string path = m.path;
            const double at = std::min(1.0, m.duration / 2);
            const int want = selectedMedia;
            HWND h = hwnd;
            thumbThread = std::thread([this, path, at, want, h] {
                int w = 0, hh = 0;
                std::vector<std::uint8_t> px;
                if (qd_media_thumbnail(path.c_str(), at, 960, 540, nullptr, 0, &w, &hh) == 1) {
                    px.resize(std::size_t(w) * std::size_t(hh) * 4);
                    if (qd_media_thumbnail(path.c_str(), at, 960, 540, px.data(), w * 4, &w, &hh) != 1) px.clear();
                }
                std::lock_guard lock(thumbMutex);
                if (thumbFor != want) return;
                thumb = std::move(px);
                thumbW = w;
                thumbH = hh;
                InvalidateRect(h, nullptr, FALSE);
            });
        }
    }
    std::lock_guard lock(thumbMutex);
    if (!thumb.empty()) canvas->drawImage(thumb.data(), thumbW, thumbH, thumbW * 4, {area.x + 8, area.y + 8, area.w - 16, area.h - 16});
    else (void)canvas->text(m.hasAudio ? "Audio" : "No picture", area, t);
    TextStyle tc;
    tc.color = kDark.accent;
    tc.family = Fonts::numbers;
    (void)canvas->text(timecode(0, fps), {source.x + 10, source.bottom() - 28, 120, 28}, tc);
    tc.color = kDark.text;
    tc.align = Align::Trailing;
    (void)canvas->text(timecode(m.duration, fps), {source.right() - 130, source.bottom() - 28, 120, 28}, tc);
}

void App::drawProgram() {
    drawPanel(program, "Program: Sequence 01");
    canvas->fillRect(monitorImage, kDark.pasteboard);
    if (pb) {
        int w = 0, h = 0;
        const long long idx = qd_playback_frame(pb, nullptr, 0, &w, &h);
        if (idx >= 0 && w > 0 && h > 0) {
            if (w != frameW || h != frameH) frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
            frameW = w;
            frameH = h;
            frameIndex = qd_playback_frame(pb, frame.data(), w * 4, &w, &h);
        }
    }
    // The sequence frame (black where nothing is) at the sequence's aspect.
    const float aspect = float(seqWidth) / float(seqHeight);
    Rect box{monitorImage.x + 8, monitorImage.y + 8, monitorImage.w - 16, monitorImage.h - 16};
    if (box.w / box.h > aspect) { const float w = box.h * aspect; box.x += (box.w - w) / 2; box.w = w; }
    else { const float h = box.w / aspect; box.y += (box.h - h) / 2; box.h = h; }
    canvas->fillRect(box, rgb(0x000000));
    if (!frame.empty() && frameIndex >= 0) canvas->drawImage(frame.data(), frameW, frameH, frameW * 4, box);
    // Footer: current timecode (amber) left, duration right; scrubber line with the playhead.
    const float fy = monitorImage.bottom();
    TextStyle tc;
    tc.family = Fonts::numbers;
    tc.color = kDark.accent;
    (void)canvas->text(timecode(position, fps), {program.x + 10, fy, 140, 28}, tc);
    tc.color = kDark.text;
    tc.align = Align::Trailing;
    (void)canvas->text(timecode(duration, fps), {program.right() - 150, fy, 140, 28}, tc);
    const Rect scrub{program.x + 10, fy + 26, program.w - 20, 2};
    canvas->fillRect(scrub, kDark.control);
    if (duration > 0) {
        const float px = scrub.x + float(position / duration) * scrub.w;
        canvas->fillPolygon({{px - 5, fy + 20}, {px + 5, fy + 20}, {px, fy + 27}}, kDark.accent);
    }
    // Transport: step back, play / pause, step forward.
    const bool playing = pb && qd_playback_is_playing(pb);
    const Rect& p = transportPlay;
    canvas->fillRoundRect(p, Size::radiusS, kDark.control);
    if (playing) {
        canvas->fillRect({p.x + 11, p.y + 8, 3, 12}, kDark.textStrong);
        canvas->fillRect({p.x + 18, p.y + 8, 3, 12}, kDark.textStrong);
    } else {
        canvas->fillPolygon({{p.x + 12, p.y + 7}, {p.x + 22, p.y + 14}, {p.x + 12, p.y + 21}}, kDark.textStrong);
    }
    const float by = p.y + 7;
    const float lx = p.x - 34;
    canvas->fillRect({lx + 7, by, 2, 14}, kDark.text);
    canvas->fillPolygon({{lx + 19, by}, {lx + 19, by + 14}, {lx + 10, by + 7}}, kDark.text);
    const float rx = p.right() + 8;
    canvas->fillPolygon({{rx + 7, by}, {rx + 7, by + 14}, {rx + 16, by + 7}}, kDark.text);
    canvas->fillRect({rx + 17, by, 2, 14}, kDark.text);
}

void App::drawProperties() {
    drawPanel(props, "Properties");
    TextStyle label;
    label.color = kDark.textMuted;
    TextStyle value;
    value.color = kDark.accent;
    value.family = Fonts::numbers;
    auto it = std::find_if(clips.begin(), clips.end(), [&](const ClipView& c) { return c.id == selected; });
    float y = props.y + Size::panelTabs + 12;
    if (it == clips.end()) {
        TextStyle t;
        t.color = kDark.textFaint;
        t.align = Align::Center;
        (void)canvas->text("No clip selected", {props.x, props.y + Size::panelTabs, props.w, 60}, t);
        return;
    }
    TextStyle name;
    name.color = kDark.textStrong;
    name.weight = Weight::SemiBold;
    name.size = TypeSize::body;
    (void)canvas->text(it->name, {props.x + 12, y, props.w - 24, 24}, name);
    y += 32;
    const std::pair<const char*, std::string> rows[] = {
        {"Track", tracks[it->track].label},
        {"Start", timecode(it->start, fps)},
        {"End", timecode(it->start + it->duration, fps)},
        {"Duration", timecode(it->duration, fps)},
        {"Effects", it->fx ? "yes" : "none"},
    };
    for (const auto& [k, v] : rows) {
        (void)canvas->text(k, {props.x + 12, y, Size::propertyLabel, 24}, label);
        (void)canvas->text(v, {props.x + 12 + Size::propertyLabel, y, props.w - 24 - Size::propertyLabel, 24}, value);
        y += 24;
    }
}

void App::drawProject() {
    drawPanel(projectPanel, "Project: " + projectName);
    const float top = projectPanel.y + Size::panelTabs + 6;
    if (media.empty()) {
        TextStyle t;
        t.align = Align::Center;
        t.color = kDark.textFaint;
        (void)canvas->text("Import media to start", {projectPanel.x, top + 30, projectPanel.w, 24}, t);
        const auto style = buttonStyle(ButtonKind::Secondary, State::Default);
        importButton = {projectPanel.x + projectPanel.w / 2 - 40, top + 62, 80, style.height};
        (void)drawButton(*canvas, importButton, "Import", style);
        return;
    }
    importButton = {};
    TextStyle head;
    head.color = kDark.textFaint;
    head.size = TypeSize::caption;
    (void)canvas->text("Name", {projectPanel.x + 12, top, 200, 20}, head);
    head.align = Align::Trailing;
    (void)canvas->text("Duration", {projectPanel.right() - 112, top, 100, 20}, head);
    float y = top + 22;
    canvas->pushClip({projectPanel.x, y, projectPanel.w, projectPanel.bottom() - y - 4});
    for (std::size_t i = 0; i < media.size(); ++i) {
        const MediaView& m = media[i];
        const Rect row{projectPanel.x + 4, y, projectPanel.w - 8, 24};
        if (int(i) == selectedMedia) canvas->fillRoundRect(row, 2, kDark.raised);
        canvas->fillRect({row.x + 8, y + 8, 8, 8}, m.hasVideo ? kLabels[0].clip : kLabels[2].clip);
        TextStyle t;
        t.color = m.online ? kDark.text : kDark.negative;
        (void)canvas->text(m.name, {row.x + 24, y, row.w - 130, 24}, t);
        TextStyle d;
        d.color = kDark.textMuted;
        d.family = Fonts::numbers;
        d.align = Align::Trailing;
        (void)canvas->text(timecode(m.duration, fps), {row.right() - 108, y, 100, 24}, d);
        y += 24;
    }
    canvas->popClip();
}

void App::drawTools() {
    canvas->fillRoundRect(tools, Size::radiusS, kDark.panel);
    // Selection (active) and Razor: drawn marks until the icon set is wired in.
    const Rect sel{tools.x + 4, tools.y + 8, 28, 28};
    canvas->fillRoundRect(sel, Size::radiusS, kDark.accent);
    canvas->fillPolygon({{sel.x + 10, sel.y + 7}, {sel.x + 10, sel.y + 21}, {sel.x + 14, sel.y + 17}, {sel.x + 19, sel.y + 19}},
                        kDark.onAccent);
    const Rect razor{tools.x + 4, tools.y + 40, 28, 28};
    canvas->line({razor.x + 14, razor.y + 6}, {razor.x + 14, razor.y + 22}, 1.5f, kDark.text);
}

void App::drawMeters() {
    canvas->fillRoundRect(meters, Size::radiusS, kDark.panel);
    const float y0 = meters.y + Size::panelTabs + 8, y1 = meters.bottom() - 20;
    canvas->fillRect({meters.x + 12, y0, 6, y1 - y0}, kDark.pasteboard);
    canvas->fillRect({meters.x + 22, y0, 6, y1 - y0}, kDark.pasteboard);
}

void App::drawTimeline() {
    drawPanel(timeline, "Sequence 01");
    TextStyle tc;
    tc.family = Fonts::numbers;
    tc.size = TypeSize::timecodeTimeline;
    tc.color = kDark.accent;
    (void)canvas->text(timecode(position, fps), {timeline.x + 12, timeline.y + Size::panelTabs, 160, 30}, tc);

    // Ruler: a labelled mark every N seconds, N picked from the zoom.
    canvas->fillRect({timeline.x, rulerArea.y, timeline.w, rulerArea.h}, kDark.raised);
    double step = 1;
    for (double s : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0})
        if ((step = s) * pxPerSec >= 90) break;
    canvas->pushClip(rulerArea);
    TextStyle rl;
    rl.family = Fonts::numbers;
    rl.size = TypeSize::timecodeTable;
    rl.color = kDark.textMuted;
    for (double t = std::floor(scrollSec / step) * step; timeToX(t) < rulerArea.right(); t += step) {
        const float x = timeToX(t);
        canvas->line({x, rulerArea.bottom() - 8}, {x, rulerArea.bottom()}, 1, kDark.textFaint);
        (void)canvas->text(timecode(t, fps), {x + 3, rulerArea.y, 100, 16}, rl);
        for (int k = 1; k < 5; ++k) {
            const float sx = timeToX(t + step * k / 5);
            canvas->line({sx, rulerArea.bottom() - 4}, {sx, rulerArea.bottom()}, 1, kDark.textFaint);
        }
    }
    canvas->popClip();

    // Track headers and lanes.
    canvas->pushClip({timeline.x, tracksArea.y, timeline.w, tracksArea.h});
    for (const TrackView& t : tracks) {
        const float y = tracksArea.y + t.y;
        canvas->fillRect({headerColumn.x, y, headerColumn.w - 1, t.h}, kDark.raised);
        canvas->fillRect({tracksArea.x, y, tracksArea.w, t.h}, rgb(0x191919));
        TextStyle l;
        l.color = kDark.textMuted;
        l.weight = Weight::Medium;
        (void)canvas->text(t.label, {headerColumn.x + 12, y, 30, std::min(t.h, 28.f)}, l);
        if (!t.video) {
            (void)drawTrackToggle(*canvas, headerColumn.x + 108, y + 5, TrackToggleKind::Mute, t.muted, false);
            (void)drawTrackToggle(*canvas, headerColumn.x + 130, y + 5, TrackToggleKind::Solo, false, false);
        }
        canvas->fillRect({timeline.x, y + t.h, timeline.w, 1}, kDark.pasteboard);
    }
    // Clips.
    canvas->pushClip(tracksArea);
    for (const ClipView& c : clips) {
        const TrackView& t = tracks[c.track];
        const double start = (dragClip && c.id == selected) ? dragStart : c.start;
        const Rect r{timeToX(start), tracksArea.y + t.y + 1, float(c.duration * pxPerSec), t.h - 2};
        if (r.right() < tracksArea.x || r.x > tracksArea.right()) continue;
        const LabelColor& lc = t.video ? kLabels[0] : kLabels[2];  // Violet video, Caribbean audio
        canvas->fillRoundRect(r, 2, lc.clip);
        if (!t.video) canvas->fillRect({r.x + 1, r.y + r.h * 0.45f, std::max(0.f, r.w - 2), r.h * 0.55f - 1}, lc.wave);
        TextStyle n;
        n.size = TypeSize::caption;
        n.color = rgb(0xFFFFFF);
        (void)canvas->text(c.name, {r.x + 6, r.y, std::max(0.f, r.w - 12), std::min(r.h, 18.f)}, n);
        if (c.fx) (void)canvas->text("fx", {r.right() - 18, r.y, 14, 16}, n);
        if (c.id == selected) canvas->strokeRect(r, Size::selection, rgb(0xFFFFFF));
    }
    canvas->popClip();
    canvas->popClip();

    // Playhead: pointed head on the ruler's bottom edge (11 x 16), amber line through the tracks.
    const float px = timeToX(position);
    if (px >= rulerArea.x && px <= rulerArea.right()) {
        canvas->line({px, rulerArea.y}, {px, timeline.bottom() - 4}, 1, kDark.accent);
        canvas->fillPolygon({{px - 5.5f, rulerArea.bottom() - 16}, {px + 5.5f, rulerArea.bottom() - 16},
                             {px + 5.5f, rulerArea.bottom() - 6}, {px, rulerArea.bottom()},
                             {px - 5.5f, rulerArea.bottom() - 6}},
                            kDark.accent);
    }
    if (clips.empty()) {
        TextStyle t;
        t.align = Align::Center;
        t.color = kDark.textFaint;
        (void)canvas->text("Double-click media in Project, or drop files here", tracksArea, t);
    }
}

void App::paint() {
    if (!canvas) return;
    layout();
    canvas->begin();
    canvas->clear(kDark.pasteboard);
    drawMenuBar();
    drawHeader();
    drawSource();
    drawProgram();
    drawProperties();
    drawProject();
    drawTools();
    drawTimeline();
    drawMeters();
    if (!canvas->end()) {  // the GPU device was lost: start the window target again
        RECT rc{};
        GetClientRect(hwnd, &rc);
        if (auto c = Canvas::createForWindow(hwnd, scale)) {
            canvas = std::move(c.value());
            (void)canvas->loadFonts(fontsDir);
        }
    }
}

// ---------------------------------------------------------------- input
void App::showMenu(int index, float x, float y) {
    HMENU m = CreatePopupMenu();
    auto add = [&](UINT id, const wchar_t* text, bool on = true) { AppendMenuW(m, MF_STRING | (on ? 0 : MF_GRAYED), id, text); };
    const bool idle = !exporting;
    switch (index) {
    case 0:
        add(CmdNew, L"New Project\tCtrl+Alt+N", idle);
        add(CmdOpen, L"Open Project...\tCtrl+O", idle);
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
    case 2:
        add(CmdPlace, L"Overwrite\t.", idle && selectedMedia >= 0);
        break;
    case 3:
        add(CmdAddEdit, L"Add Edit\tCtrl+K", idle);
        break;
    case 6:
        add(CmdZoomIn, L"Zoom In\t=");
        add(CmdZoomOut, L"Zoom Out\t-");
        add(CmdZoomFit, L"Zoom to Sequence\t\\");
        break;
    case 8:
        add(CmdAbout, L"About FilmDraft Pro");
        break;
    default:
        add(0, L"(coming with the next screens)", false);
        break;
    }
    POINT pt{LONG(x * scale.factor()), LONG(y * scale.factor())};
    ClientToScreen(hwnd, &pt);
    TrackPopupMenuEx(m, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, hwnd, nullptr);
    DestroyMenu(m);
}

void App::mouseDown(float x, float y, bool dbl) {
    SetCapture(hwnd);
    for (const auto& [r, i] : menuHits)
        if (inside(r, x, y)) { showMenu(i, r.x, r.bottom()); return; }
    if (inside(exportButton, x, y)) { exportDialog(); return; }
    if (importButton.w > 0 && inside(importButton, x, y)) { importDialog(); return; }
    if (inside(transportPlay, x, y)) { togglePlay(); return; }
    if (inside({transportPlay.x - 34, transportPlay.y, 28, 28}, x, y)) { if (pb) qd_playback_step(pb, -1); return; }
    if (inside({transportPlay.right() + 6, transportPlay.y, 28, 28}, x, y)) { if (pb) qd_playback_step(pb, 1); return; }
    if (inside(projectPanel, x, y)) {
        const float top = projectPanel.y + Size::panelTabs + 6 + 22;
        const int row = int((y - top) / 24);
        if (y >= top && row >= 0 && row < int(media.size())) {
            selectedMedia = row;
            if (dbl) placeMedia(media[std::size_t(row)]);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (inside({rulerArea.x, rulerArea.y, rulerArea.w, rulerArea.h}, x, y)) {
        dragPlayhead = true;
        seek(xToTime(x));
        return;
    }
    if (inside(tracksArea, x, y)) {
        for (auto& t : tracks) {
            const float ty = tracksArea.y + t.y;
            if (y < ty || y >= ty + t.h) continue;
            for (const auto& c : clips) {
                if (&tracks[c.track] != &t) continue;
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
        }
        selected = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (inside(headerColumn, x, y)) {
        for (auto& t : tracks) {
            const float ty = tracksArea.y + t.y;
            if (!t.video && y >= ty + 5 && y < ty + 23 && x >= headerColumn.x + 108 && x < headerColumn.x + 126) {
                qd_track_set(project, seq, t.id, "muted", t.muted ? 0 : 1);
                edited();
            }
        }
    }
}

void App::mouseMove(float x, float, bool left) {
    if (!left) return;
    if (dragPlayhead) seek(xToTime(x));
    if (dragClip) {
        double s = std::max(0.0, xToTime(x) - dragOffset);
        // Snap to the playhead and to clip edges within 6 px (S toggles snapping in Premiere; on by default).
        const double tol = 6 / pxPerSec;
        std::vector<double> edges{position, 0};
        for (const auto& c : clips)
            if (c.id != selected) { edges.push_back(c.start); edges.push_back(c.start + c.duration); }
        auto it = std::find_if(clips.begin(), clips.end(), [&](const ClipView& c) { return c.id == selected; });
        const double len = it != clips.end() ? it->duration : 0;
        for (double e : edges) {
            if (std::fabs(s - e) < tol) { s = e; break; }
            if (std::fabs(s + len - e) < tol) { s = e - len; break; }
        }
        dragMoved = dragMoved || std::fabs(s - dragStart) > 1e-9;
        dragStart = s;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void App::mouseUp(float, float) {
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
        case 'N': if (alt) newProject(); return;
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
    case VK_OEM_PLUS: pxPerSec = std::min(2000.0, pxPerSec * 1.5); InvalidateRect(hwnd, nullptr, FALSE); break;
    case VK_OEM_MINUS: pxPerSec = std::max(1.0, pxPerSec / 1.5); InvalidateRect(hwnd, nullptr, FALSE); break;
    case VK_OEM_5:  // backslash: zoom to the sequence
        if (duration > 0) { pxPerSec = std::max(1.0, double(tracksArea.w - 40) / duration); scrollSec = 0; }
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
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
            if (qd_playback_is_playing(pb) && timeToX(position) > tracksArea.right() - 20)
                scrollSec = position - 20 / pxPerSec;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: mouseDown(GET_X_LPARAM(l) / f, GET_Y_LPARAM(l) / f, false); return 0;
    case WM_LBUTTONDBLCLK: mouseDown(GET_X_LPARAM(l) / f, GET_Y_LPARAM(l) / f, true); return 0;
    case WM_MOUSEMOVE: mouseMove(GET_X_LPARAM(l) / f, GET_Y_LPARAM(l) / f, (w & MK_LBUTTON) != 0); return 0;
    case WM_LBUTTONUP: mouseUp(GET_X_LPARAM(l) / f, GET_Y_LPARAM(l) / f); return 0;
    case WM_MOUSEWHEEL: {
        const int d = GET_WHEEL_DELTA_WPARAM(w);
        if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) pxPerSec = std::clamp(pxPerSec * (d > 0 ? 1.25 : 0.8), 1.0, 2000.0);
        else scrollSec = std::max(0.0, scrollSec - d / 120.0 * 60 / pxPerSec);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN: key(w); return 0;
    case WM_SYSKEYDOWN:
        if (w == 'N' && GetKeyState(VK_CONTROL) < 0) { newProject(); return 0; }
        break;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case CmdNew: newProject(); break;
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

// FilmDraft Pro 2027 - the Windows program around its interface (ui/Editor): the window, the splash that says what
// is really loading (board "Splash"), the menus as popup windows drawn like the boards, file dialogs, the About
// dialog drawn from its board, and the engine through the C API only.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ui/Events.h"
#include <windows.h>
#include <commdlg.h>
#include <dbghelp.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#include <iterator>
#include <chrono>
#include <cstdio>

#include "../shared/StartWindow.h"
#include "FileTypes_win.h"
#include "draftui/Assets.h"
#include "Editor.h"
#include "Version.h"
#include "draftui/Board.h"
#include "draftui/Canvas.h"
#include "draftui/Menu.h"
#include "draftui/Theme.h"
#include "qassimz/draft.h"
#include "qd/core/Json.h"

namespace {
using namespace draftui;

constexpr UINT kMsgPost = WM_APP + 10;
constexpr ULONG_PTR kOpenHere = 0x46443237;  // WM_COPYDATA: a project path from a second start
constexpr UINT kFrameMessage = WM_APP + 77;  // one more picture of the screen is due (FrameClock)
constexpr UINT_PTR kTimer = 1, kShotTimer = 2, kShotMenuTimer = 3, kFrontTimer = 4;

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
std::string knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = utf8(p);
    CoTaskMemFree(p);
    return out;
}

// Every message that reaches the screen is written down first - including the ones that come before the interface
// exists, a damaged interface pack or a board that will not load. Those are exactly the messages a person cannot read
// again: the program stops right after showing one, so nothing else would record what it said.
void sayAndLog(const std::wstring& title, const std::string& text) {
    fd::appendEventLine(knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro", "Message: " + utf8(title), text);
    MessageBoxW(nullptr, wide(text).c_str(), title.c_str(), MB_ICONERROR);
}

// Every window procedure goes through these two. Windows calls across that boundary, and an exception that leaves it
// kills the process with 0xC000041D and says nothing about which window or which message - the panels step and the
// dropdown step have both died that way. Each procedure now names itself in the line it writes.
void procFailure(const char* proc, UINT msg, const std::string& what) {
    static std::string last;
    const std::string line = std::string(proc) + " WM_" + std::to_string(unsigned(msg)) + ": " + what;
    if (line == last) return;  // one line per distinct failure, not one per message
    last = line;
    fd::appendEventLine(knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro", "Message failed", line);
    std::fprintf(stderr, "message failed in %s\n", line.c_str());
}

template <typename F>
LRESULT guardedProc(const char* proc, UINT msg, F&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        procFailure(proc, msg, e.what());
        return 0;
    } catch (...) {
        procFailure(proc, msg, "an unknown exception");
        return 0;
    }
}

// ---------------------------------------------------------------- stall watchdog
// FILMDRAFT_WATCHDOG=<seconds>: off unless it is set, so it costs nothing in normal use. The window's timer beats
// every 15 ms; if the beat stops for that many seconds the program is hung, and a minidump of the whole process is
// written so the interface thread's stack can be read instead of guessed at. It runs on its own thread, touches no
// interface state and holds no lock the interface thread can want, so it cannot deadlock the program it watches. It
// writes one dump and then stops: the dump is the hard limit on what it costs.
std::atomic<unsigned long long> g_beat{0};
std::atomic<bool> g_watchdogStop{false};

void startWatchdog(std::wstring dumpPath, int seconds) {
    std::thread([path = std::move(dumpPath), seconds] {
        unsigned long long last = 0;
        int still = 0;
        while (!g_watchdogStop.load(std::memory_order_relaxed)) {
            Sleep(1000);
            const unsigned long long now = g_beat.load(std::memory_order_relaxed);
            if (now != last) { last = now; still = 0; continue; }
            if (++still < seconds) continue;
            const HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                (void)MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, nullptr, nullptr, nullptr);
                CloseHandle(f);
            }
            std::ofstream(path + L".txt") << "the interface thread made no progress for " << seconds << " s\n";
            return;
        }
    }).detach();
}

// Writes 32-bit BGR pixels as a PNG. The pixels as a WIC bitmap: WriteSource converts them to whatever the PNG encoder
// takes (writing them raw gave a striped picture when the encoder chose another format).
static bool encodePng(void* bits, int w, int h, const std::wstring& path) {
    bool ok = false;
    IWICImagingFactory* wic = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        IWICStream* stream = nullptr;
        IWICBitmapEncoder* enc = nullptr;
        IWICBitmapFrameEncode* frame = nullptr;
        IWICBitmap* source = nullptr;
        // The pixels as a WIC bitmap: WriteSource converts them to whatever the PNG encoder takes (writing them raw
        // gave a striped picture when the encoder chose another format).
        if (SUCCEEDED(wic->CreateBitmapFromMemory(UINT(w), UINT(h), GUID_WICPixelFormat32bppBGR, UINT(w) * 4, UINT(w) * 4 * UINT(h),
                                                  static_cast<BYTE*>(bits), &source)) &&
            SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(UINT(w), UINT(h)))) {
            WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
            ok = SUCCEEDED(frame->SetPixelFormat(&fmt)) && SUCCEEDED(frame->WriteSource(source, nullptr)) && SUCCEEDED(frame->Commit()) &&
                 SUCCEEDED(enc->Commit());
        }
        if (source) source->Release();
        if (frame) frame->Release();
        if (enc) enc->Release();
        if (stream) stream->Release();
        wic->Release();
    }
    return ok;
}

// The device run's pictures (FILMDRAFT_SHOT, FILMDRAFT_SPLASH_SHOT): a window as it is on screen, saved as PNG.
bool saveWindowPng(HWND hwnd, const std::wstring& path) {
    // Its caption as that of the window in front, whether or not another program came forward meanwhile: two pictures of one
    // screen are then the same.
    SendMessageW(hwnd, WM_NCACTIVATE, TRUE, 0);
    DwmFlush();
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return false;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    if (!PrintWindow(hwnd, mem, 2 /* PW_RENDERFULLCONTENT: the GPU-drawn content too */))
        BitBlt(mem, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY);
    SelectObject(mem, old);
    const bool ok = encodePng(bits, w, h, path);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

// A picture at the board's own size (FILMDRAFT_SHOT_SIZE=1440x900): the screen is drawn into an offscreen canvas at
// that design size and saved, so what is compared against the board is the layout at the width the board was measured
// for, not the width this machine's window happens to have. The window is not involved at all.
bool saveBoardSizePng(fd::Editor& ed, const std::string& fonts, int w, int h, float scale, const std::wstring& path) {
    auto canvas = draftui::Canvas::create(w, h, draftui::Scale(scale));
    if (!canvas.ok()) return false;
    (void)canvas.value()->loadFonts(fonts);
    canvas.value()->begin();
    ed.paint(*canvas.value(), float(w), float(h));
    if (!canvas.value()->end().ok()) return false;
    std::vector<unsigned char> bgra(std::size_t(w) * std::size_t(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const draftui::Color c = canvas.value()->pixel(x, y);
            const std::size_t i = (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4;
            bgra[i] = c.b();
            bgra[i + 1] = c.g();
            bgra[i + 2] = c.r();
            bgra[i + 3] = c.a();
        }
    return encodePng(bgra.data(), w, h, path);
}

// A menu is its own window, so a picture of the program with a menu open has to come from the screen, over the union of
// the window and the open menu (FILMDRAFT_SHOT_SCREEN).
struct MenuSearch {
    HWND found = nullptr;
};
static BOOL CALLBACK findMenuWindow(HWND h, LPARAM lp) {
    wchar_t cls[64]{};
    GetClassNameW(h, cls, 64);
    if (std::wstring(cls) == L"DraftUIMenu" && IsWindowVisible(h)) {
        reinterpret_cast<MenuSearch*>(lp)->found = h;
        return FALSE;
    }
    return TRUE;
}
bool saveScreenPng(HWND hwnd, const std::wstring& path) {
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    MenuSearch search;
    EnumWindows(&findMenuWindow, reinterpret_cast<LPARAM>(&search));
    if (search.found) {
        RECT mr{};
        GetWindowRect(search.found, &mr);
        rc.left = std::min(rc.left, mr.left);
        rc.top = std::min(rc.top, mr.top);
        rc.right = std::max(rc.right, mr.right);
        rc.bottom = std::max(rc.bottom, mr.bottom);
    }
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return false;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    const bool copied = BitBlt(mem, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY) != 0;
    SelectObject(mem, old);
    const bool ok = copied && encodePng(bits, w, h, path);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

std::wstring envVar(const wchar_t* name) {
    wchar_t buf[2048];
    const DWORD n = GetEnvironmentVariableW(name, buf, 2048);
    return n > 0 && n < 2048 ? std::wstring(buf, n) : std::wstring();
}

// A test seam's variable. The picture-and-script family - FILMDRAFT_SHOT, FILMDRAFT_SCRIPT, FILMDRAFT_CLICK and the
// rest - drives the program from outside: it takes pictures, runs a script that imports media and presses controls,
// and clicks. That belongs to the builds that test the program, not to the one a person installs. In a build without
// QD_UI_TEST_SEAMS every name in that family reads as unset here, so nothing in it can do anything - not because each
// site remembers to check, but because there is one door and it is shut.
std::wstring seamVar(const wchar_t* name) {
#if QD_UI_TEST_SEAMS
    return envVar(name);
#else
    (void)name;
    return std::wstring();
#endif
}

// The end of a scripted run (FILMDRAFT_SCRIPT with no picture to take). It does not go through WM_CLOSE: closing the
// window asks the editor whether it may close, and a scripted run has unsaved edits by design, so that question turned
// into a dialog nobody could answer and the process never ended. The run's answer is the exit code, and std::exit
// flushes the log and the trace the driver reads before the process goes.
// FILMDRAFT_FRAME_STATS: once a second, how many paints and ticks happened and how long each took. Off unless it is
// set, so it costs nothing in normal use. It exists because "the program feels like four frames a second" is a number
// and not an opinion: a paint that takes 200 ms and a tick that takes 3 ms are different defects with different fixes,
// and neither can be settled by looking at the code.
struct FrameStats {
    std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
    int paints = 0, ticks = 0;
    double paintTotal = 0, paintWorst = 0, tickTotal = 0, tickWorst = 0;
};
FrameStats g_frameStats;
bool g_measuring = false;  // a scripted run is counting, whatever the variable says

bool frameStatsOn() {
    static const bool on = !envVar(L"FILMDRAFT_FRAME_STATS").empty();
    return on || g_measuring;
}

// With the variable set the same line also goes to frame-stats.log beside the executable, so a run leaves the number
// in a file instead of in a console someone has to copy from.
void frameStatsToFile(const std::string& line) {
    static const std::wstring path = [] {
        wchar_t buf[MAX_PATH];
        const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
        std::wstring p(buf, n > 0 ? n : 0);
        const auto slash = p.find_last_of(L'\\');
        if (slash != std::wstring::npos) p = p.substr(0, slash + 1);
        return p + L"frame-stats.log";
    }();
    std::ofstream(std::filesystem::path(path), std::ios::app) << line;
}

void frameStatsReport() {
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_frameStats.since).count();
    if (secs < 1.0 || g_measuring) return;
    char line[256];
    std::snprintf(line, sizeof line,
                  "frame stats: %.1f s, %d paints (mean %.1f ms, worst %.1f ms), %d ticks (mean %.2f ms, worst %.2f ms)\n",
                  secs, g_frameStats.paints, g_frameStats.paints ? g_frameStats.paintTotal / g_frameStats.paints : 0.0,
                  g_frameStats.paintWorst, g_frameStats.ticks,
                  g_frameStats.ticks ? g_frameStats.tickTotal / g_frameStats.ticks : 0.0, g_frameStats.tickWorst);
    std::fprintf(stderr, "%s", line);
    frameStatsToFile(line);
    g_frameStats = FrameStats{};
}

[[noreturn]] void endScriptedRun(int code) {
    std::fflush(nullptr);
    std::exit(code);
}

void copyToClipboard(HWND owner, const std::string& text) {
    const std::wstring w = wide(text);
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t))) {
        if (void* at = GlobalLock(mem)) {
            std::memcpy(at, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(mem);
        }
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);  // Windows owns it once it has taken it
    }
    CloseClipboard();
}

std::string textOnClipboard(HWND owner) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(owner)) return {};
    std::wstring w;
    if (const HANDLE mem = GetClipboardData(CF_UNICODETEXT))
        if (const auto* at = static_cast<const wchar_t*>(GlobalLock(mem))) {
            w.assign(at, wcsnlen(at, GlobalSize(mem) / sizeof(wchar_t)));  // not every program ends it with a zero
            GlobalUnlock(mem);
        }
    CloseClipboard();
    return utf8(w);
}

struct FileAsk;  // one question of Windows' own file windows

// While something moves the window is painted with every picture the screen shows: sixty a second, or a hundred and twenty
// where the monitor does that. Windows' timers go by a clock of their own, some sixty-four a second at best, so what they
// drive stumbles. A thread of its own waits for the screen and says when; it sleeps while nothing moves.
class FrameClock {
public:
    void start(HWND h) {
        m_hwnd = h;
        m_thread = std::thread([this] {
            while (true) {
                {
                    std::unique_lock lk(m_mutex);
                    m_wake.wait(lk, [this] { return m_end || m_run; });
                    if (m_end) return;
                }
                const auto before = std::chrono::steady_clock::now();
                if (FAILED(DwmFlush()) || std::chrono::steady_clock::now() - before < std::chrono::microseconds(500)) Sleep(4);
                if (m_run && !m_due.exchange(true)) PostMessageW(m_hwnd, kFrameMessage, 0, 0);
            }
        });
    }
    void run(bool on) {
        if (m_run == on) return;
        {
            const std::lock_guard lk(m_mutex);
            m_run = on;
        }
        m_wake.notify_one();
    }
    void taken() { m_due = false; }
    ~FrameClock() {
        {
            const std::lock_guard lk(m_mutex);
            m_end = true;
        }
        m_wake.notify_one();
        if (m_thread.joinable()) m_thread.join();
    }

private:
    HWND m_hwnd = nullptr;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_end = false;
    std::atomic<bool> m_run{false}, m_due{false};
    std::thread m_thread;
};

class AppShell final : public fd::Host {
public:
    ~AppShell() {
        m_start.reset();  // its thread draws from the members below; it goes first
        if (m_warmThread.joinable()) m_warmThread.join();
    }
    bool init(HINSTANCE inst, const std::wstring& openPath);
    int run();
    // One frame into the window's target, the same path WM_PAINT takes.
    void paintFrame();
    std::atomic<bool> m_painting{false}, m_paintAgain{false};  // see invalidate()
    FrameClock m_frames;
    std::chrono::steady_clock::time_point m_framed{};  // when the last picture of a motion was made
    // A throw inside the paint used to leave the window procedure as an unhandled exception, which Windows turns
    // into 0xC000041D and the program is gone with no word about what it was drawing. It is a line in events.log now,
    // and the program keeps running. The window procedures are guarded separately, in guardedProc.
    void paintFailure(const std::string& what);

    // fd::Host
    // Asked for while the window is being painted (an animation always wants one more frame), it waits for the next tick.
    // Windows hands out WM_TIMER only when nothing is left to paint, so a paint that asked for the next one at once kept
    // a core busy and stopped the clock: the meters, the saving and the scripts all stood still until the motion ended.
    void invalidate() override {
        if (m_painting) m_paintAgain = true;
        else repaintAll();
    }
    void invalidateMoving() override {
        if (m_painting) { m_paintAgain = true; return; }
        m_moving = true;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        for (const auto& [panel, p] : m_panels) InvalidateRect(p->hwnd, nullptr, FALSE);
    }
    // What the next paint is for. A paint that nobody asked for (the window was uncovered, a menu went) is a whole one.
    bool m_moving = false, m_whole = false;
    bool paintNow() override {
        if (!m_hwnd || !m_canvas || !m_editor) return false;
        paintFrame();
        return true;
    }
    std::string popupMenu(const std::vector<MenuItem>& items, float x, float y, int barIndex) override;
    void setCursor(fd::Cursor c) override;
    bool setEditPointer(pointer::Edit e) override;
    void capture(bool on) override { if (on) SetCapture(activeWindow()); else ReleaseCapture(); }
    void raisePanel(const std::string& panel) override;
    std::vector<std::string> openFiles(const std::string& title, const std::vector<fd::FileType>& types, bool many) override;
    std::string saveFile(const std::string& title, const std::vector<fd::FileType>& types, const std::string& ext,
                         const std::string& name) override;
    int ask(const std::string& title, const std::string& text, int buttons, const std::vector<std::string>& labels) override;
    std::string chooseFolder(const std::string& title, const std::string& start) override;
    std::vector<std::string> askForFiles(std::shared_ptr<FileAsk> ask);
    std::string documentsDir() override { return knownFolder(FOLDERID_Documents); }
    // Sign-in (ui/AccountUi.cpp): HTTPS to the account server with WinHTTP (system proxy, TLS checked by Windows),
    // the session sealed for this Windows user with DPAPI, the browser for "Forgot password?" and company sign-in.
    fd::HttpReply http(const std::string& method, const std::string& url, const std::string& body, const std::string& auth) override {
        fd::HttpReply out;
        const std::wstring wurl = wide(url);
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof uc;
        wchar_t host[256] = {}, path[2048] = {};
        uc.lpszHostName = host;
        uc.dwHostNameLength = 256;
        uc.lpszUrlPath = path;
        uc.dwUrlPathLength = 2048;
        if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
            out.error = "the account server must be an https:// address";
            return out;
        }
        HINTERNET session = WinHttpOpen(L"FilmDraftPro/2027", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) return out;
        WinHttpSetTimeouts(session, 5000, 5000, 10000, 15000);
        HINTERNET conn = WinHttpConnect(session, host, uc.nPort, 0);
        HINTERNET req = conn ? WinHttpOpenRequest(conn, wide(method).c_str(), path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                  WINHTTP_FLAG_SECURE)
                             : nullptr;
        std::wstring headers = L"Content-Type: application/json\r\n";
        if (!auth.empty()) headers += L"Authorization: " + wide(auth) + L"\r\n";
        if (req && WinHttpSendRequest(req, headers.c_str(), DWORD(-1), const_cast<char*>(body.data()), DWORD(body.size()), DWORD(body.size()), 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, size = sizeof status;
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
            out.status = int(status);
            for (DWORD avail = 0; WinHttpQueryDataAvailable(req, &avail) && avail > 0;) {
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(req, chunk.data(), avail, &read)) break;
                out.body.append(chunk.data(), read);
                if (out.body.size() > (8u << 20)) break;  // an account reply is small
            }
        } else {
            out.error = "the account server cannot be reached";
        }
        if (req) WinHttpCloseHandle(req);
        if (conn) WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session);
        return out;
    }
    std::string protect(const std::string& plain) override {
        DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))}, out{};
        if (!CryptProtectData(&in, L"FilmDraft Pro account", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
        std::string sealed(reinterpret_cast<char*>(out.pbData), out.cbData);
        LocalFree(out.pbData);
        return sealed;
    }
    std::string unprotect(const std::string& sealed) override {
        DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE*>(const_cast<char*>(sealed.data()))}, out{};
        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
        std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
        LocalFree(out.pbData);
        return plain;
    }
    void copyText(const std::string& text) override { copyToClipboard(m_hwnd, text); }
    std::string clipboardText() override { return textOnClipboard(m_hwnd); }
    void openUrl(const std::string& url) override {
        if (url.rfind("https://", 0) == 0) ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    void openFile(const std::string& path) override {
        // A project can name any file; only what is media is handed to Windows to open.
        static constexpr const wchar_t* kMedia[] = {L".mp4", L".mov", L".m4v", L".mkv", L".avi", L".mxf", L".webm", L".mts", L".m2ts", L".mpg", L".mpeg",
                                                    L".wav", L".mp3", L".aac", L".m4a", L".flac", L".aif", L".aiff", L".ogg", L".opus",
                                                    L".png", L".jpg", L".jpeg", L".tif", L".tiff", L".webp", L".bmp", L".gif", L".psd", L".exr", L".tga", L".dpx"};
        const std::filesystem::path file(wide(path));
        const std::wstring ext = file.extension().wstring();
        if (!file.is_absolute() || std::none_of(std::begin(kMedia), std::end(kMedia), [&](const wchar_t* e) { return _wcsicmp(e, ext.c_str()) == 0; })) return reveal(path);
        if (INT_PTR(ShellExecuteW(m_hwnd, L"edit", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32 &&
            INT_PTR(ShellExecuteW(m_hwnd, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            reveal(path);
    }
    struct ScreenList { HMONITOR ours = nullptr; std::vector<Screen> found; };
    static BOOL CALLBACK addScreen(HMONITOR monitor, HDC, LPRECT, LPARAM to) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof info;
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;
        auto& list = *reinterpret_cast<ScreenList*>(to);
        Screen s;
        s.id = utf8(info.szDevice);
        s.width = info.rcMonitor.right - info.rcMonitor.left;
        s.height = info.rcMonitor.bottom - info.rcMonitor.top;
        s.name = "Monitor " + std::to_string(list.found.size() + 1) + ": " + std::to_string(s.width) + " x " + std::to_string(s.height);
        s.ours = list.ours == monitor;
        list.found.push_back(std::move(s));
        return TRUE;
    }
    std::vector<Screen> screens() override {
        ScreenList list{m_hwnd ? MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST) : nullptr, {}};
        EnumDisplayMonitors(nullptr, nullptr, addScreen, reinterpret_cast<LPARAM>(&list));
        return std::move(list.found);
    }
    void setFullScreen(bool on) override {
        if (on == m_full) return;
        if (on) {
            MONITORINFO info{sizeof info};
            m_before.length = sizeof m_before;
            if (!GetWindowPlacement(m_hwnd, &m_before) || !GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &info)) return;
            m_styleBefore = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
            m_full = true;
            SetWindowLongPtrW(m_hwnd, GWL_STYLE, m_styleBefore & ~LONG_PTR(WS_OVERLAPPEDWINDOW));
            SetWindowPos(m_hwnd, HWND_TOP, info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right - info.rcMonitor.left,
                         info.rcMonitor.bottom - info.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        } else {
            m_full = false;
            SetWindowLongPtrW(m_hwnd, GWL_STYLE, m_styleBefore);
            SetWindowPlacement(m_hwnd, &m_before);
            SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    }
    void about() override;
    void post(std::function<void()> fn) override {
        PostMessageW(m_hwnd, kMsgPost, 0, reinterpret_cast<LPARAM>(new std::function<void()>(std::move(fn))));
    }
    void quit() override { PostMessageW(m_hwnd, WM_CLOSE, 0, 0); }
    void reveal(const std::string& path) override {
        ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + wide(path) + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    }
    std::string settingsDir() override {
        // FILMDRAFT_SETTINGS: a scripted run keeps its settings in a folder of its own, not in the user's.
        if (const std::wstring own = seamVar(L"FILMDRAFT_SETTINGS"); !own.empty()) return utf8(own);
        return knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro";
    }
    bool shot(const std::string& path) override { return paintNow() && boardShot(wide(path)); }
    void settle(int ms) override {
        const auto end = GetTickCount64() + ULONGLONG(std::max(0, ms));
        do {
            for (MSG msg; PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE);) {
                if (msg.message == WM_QUIT) {  // for the program's own loop: taken here, the program never ended
                    PostQuitMessage(int(msg.wParam));
                    return;
                }
                // The run's own pointer is the only one: a mouse moving over the window would hover and click in it.
                if ((msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST) || msg.message == WM_MOUSELEAVE) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                if (GetTickCount64() >= end) break;  // an animation always has one more frame to paint
            }
            Sleep(5);
        } while (GetTickCount64() < end);
    }
    std::string measured(int ms) override {
        g_frameStats = FrameStats{};
        g_measuring = true;
        settle(ms);
        g_measuring = false;
        const auto& s = g_frameStats;
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.since).count();
        char line[256];
        std::snprintf(line, sizeof line, "%.1f s, %.1f paints/s (mean %.1f ms, worst %.1f), %.1f ticks/s (mean %.2f ms, worst %.2f)", secs,
                      s.paints / secs, s.paints ? s.paintTotal / s.paints : 0.0, s.paintWorst, s.ticks / secs,
                      s.ticks ? s.tickTotal / s.ticks : 0.0, s.tickWorst);
        return line;
    }

private:
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l);
    // The body, in a member so it can reach the class's own paint; the procedure above is the guarded entry point.
    LRESULT handle(UINT m, WPARAM w, LPARAM l);
    // Starting (apps/shared/StartWindow.h): the stages it really has, and the screen that shows them.
    void openStartScreen();
    bool stage(const char* id, const char* text);  // false: it was given up
    void endStart();
    std::unique_ptr<start::Progress> m_startProgress;
    std::unique_ptr<start::Window> m_start;
    unsigned mods() const {
        return (GetKeyState(VK_SHIFT) < 0 ? fd::ModShift : 0u) | (GetKeyState(VK_CONTROL) < 0 ? fd::ModCtrl : 0u) |
               (GetKeyState(VK_MENU) < 0 ? fd::ModAlt : 0u);
    }
    float f() const { return m_scale.factor(); }
    // Windows' own scale of the screen, times the person's (Preferences > Appearance > Interface scale).
    Scale scaleFor(unsigned dpi) const { return Scale(Scale::fromDpi(dpi).factor() * (m_editor ? m_editor->interfaceScale() : 1.f)); }
    void themeChanged() override {
        if (!m_editor) return;
        const BOOL dark = !m_editor->lightTheme();  // the title bar is Windows' to draw
        for (const HWND h : {m_hwnd}) DwmSetWindowAttribute(h, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
        for (const auto& [panel, p] : m_panels) DwmSetWindowAttribute(p->hwnd, 20, &dark, sizeof dark);
    }
    void interfaceScaleChanged() override {
        if (!m_canvas) return;
        m_scale = scaleFor(GetDpiForWindow(m_hwnd));
        m_canvas->setScale(m_scale);
        for (auto& [panel, p] : m_panels)
            if (p->canvas) p->scale = scaleFor(GetDpiForWindow(p->hwnd)), p->canvas->setScale(p->scale);
        invalidate();
    }

    // A panel in a window of its own.
    struct PanelWindow {
        std::string panel;
        std::wstring title;
        HWND hwnd = nullptr;
        std::unique_ptr<Canvas> canvas;
        Scale scale;
    };
    std::map<std::string, std::unique_ptr<PanelWindow>> m_panels;
    HWND m_active = nullptr;   // the window the pointer last did something in: menus and drags belong to it
    HWND m_tracked = nullptr;  // the one that tells when the pointer leaves it
    float m_wayRound = 0;      // how far a pulled number has gone past the edges of the screen
    int m_panelsOff = 0;       // questions that wait for an answer
    HWND activeWindow() { return m_active && (m_active == m_hwnd || panelWindow(m_active)) ? m_active : m_hwnd; }
    PanelWindow* panelWindow(HWND h);
    void repaintAll() {
        m_whole = true;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        for (const auto& [panel, p] : m_panels) InvalidateRect(p->hwnd, nullptr, FALSE);
    }
    void matchPanels();
    void paintPanelWindow(PanelWindow& p);
    void panelsEnabled(bool on);
    struct PanelsWait {  // while a question of the program's own is on the screen
        AppShell& shell;
        explicit PanelsWait(AppShell& s) : shell(s) { shell.panelsEnabled(false); }
        ~PanelsWait() { shell.panelsEnabled(true); }
        PanelsWait(const PanelsWait&) = delete;
        PanelsWait& operator=(const PanelsWait&) = delete;
    };
    static LRESULT CALLBACK panelProc(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT handlePanel(PanelWindow& p, UINT m, WPARAM w, LPARAM l);
    void pointer(HWND from, UINT m, WPARAM w, LPARAM l);
    bool takeKey(UINT m, WPARAM w, LPARAM l);

    HWND m_hwnd = nullptr;
    bool m_full = false;             // the picture over the whole screen, and what the window was before
    LONG_PTR m_styleBefore = 0;
    WINDOWPLACEMENT m_before{};
    std::wstring m_shot;        // FILMDRAFT_SHOT
    bool m_shotScreen = false;  // FILMDRAFT_SHOT_SCREEN: capture the screen, so an open menu is in the picture
    std::wstring m_clickTarget; // FILMDRAFT_CLICK: the control to click once drawn (e.g. "program:quality")
    std::wstring m_shotMenu;    // FILMDRAFT_SHOT_MENU: the control to press before the picture, e.g. "program:quality"
    bool m_menuPressed = false;
    bool m_clicked = false;
    // The picture this step asked for: the screen drawn at the board's own size when FILMDRAFT_SHOT_SIZE says so,
    // otherwise the window as it is on screen.
    bool boardShot(const std::wstring& path) {
        const std::wstring size = seamVar(L"FILMDRAFT_SHOT_SIZE");
        if (!size.empty() && m_editor) {
            int w = 0, h = 0;
            // FILMDRAFT_SHOT_SCALE: the same screen at a Windows display scale. A mark a box has room for at 100 %
            // can lose its top row at 125 %, because the box and the glyphs round to different device pixels, so a
            // picture at one scale cannot stand for the others.
            float scale = 1.0f;
            const std::wstring sc = seamVar(L"FILMDRAFT_SHOT_SCALE");
            if (!sc.empty()) {
                wchar_t* end = nullptr;
                const double v = wcstod(sc.c_str(), &end);
                if (end && end != sc.c_str() && v >= 0.5 && v <= 4.0) scale = float(v);
            }
            if (swscanf_s(size.c_str(), L"%dx%d", &w, &h) == 2 && w > 0 && h > 0)
                return saveBoardSizePng(*m_editor, m_paths.fonts, w, h, scale, path);
        }
        return m_shotScreen ? saveScreenPng(m_hwnd, path) : saveWindowPng(m_hwnd, path);
    }
    std::string m_checkError;   // FILMDRAFT_SCRIPT's failure, if any
    bool m_scriptRuns = false;       // its steps are being done now
    std::string m_scriptAfterPaint;  // FILMDRAFT_SCRIPT held back until the window has painted once
    int m_exitCode = 0;
    HINSTANCE m_inst = nullptr;
    std::unique_ptr<Canvas> m_canvas;
    Scale m_scale;
    fd::Paths m_paths;
    std::unique_ptr<fd::Editor> m_editor;
    Board m_splashBoard;
    std::thread m_warmThread;
    bool m_fileModal = false;
    std::atomic<HWND> m_fileDialogHwnd{nullptr};
    HCURSOR m_cursor = LoadCursorW(nullptr, IDC_ARROW);
    // The timeline's pointers, drawn once for each screen scale and kept (apps/shared/EditPointer.h).
    struct CursorCloser { void operator()(HCURSOR c) const { if (c) DestroyCursor(c); } };
    std::map<std::pair<int, int>, std::unique_ptr<std::remove_pointer_t<HCURSOR>, CursorCloser>> m_editCursors;
};

AppShell* g_shell = nullptr;

// A program started from another window (Explorer, a terminal, an installer) is not given the right to take the
// foreground, so ShowWindow alone leaves the new window behind the one that launched it. This is the supported
// sequence: attach to the foreground thread's input queue, which is what makes SetForegroundWindow allowed, bring the
// window to the top of the z-order and activate it, then detach at once. If the system still refuses - it does when
// the foreground window belongs to another process that is not responding - one retry is scheduled shortly after,
// which is the nudge that lands once that window has finished what it was doing.
void bringToFront(HWND hwnd) {
    if (!hwnd) return;
    const HWND fg = GetForegroundWindow();
    if (fg == hwnd) return;
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD myThread = GetCurrentThreadId();
    const bool attached = fgThread && fgThread != myThread && AttachThreadInput(fgThread, myThread, TRUE) != 0;
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetActiveWindow(hwnd);
    if (attached) AttachThreadInput(fgThread, myThread, FALSE);
    if (GetForegroundWindow() != hwnd) SetTimer(hwnd, kFrontTimer, 120, nullptr);  // one retry, then let it be
}

// ---------------------------------------------------------------- the start screen
// Beside the settings: how long each stage took, so the bar's shares are this computer's own.
static std::filesystem::path startTimes(const std::string& settings) { return std::filesystem::path(wide(settings)) / L"start-times.json"; }

void AppShell::openStartScreen() {
    std::map<std::string, double> known;
    {
        std::ifstream in(startTimes(settingsDir()), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (const auto j = qd::Json::parse(text); j && j.value().isObject())
            for (const auto& [id, v] : j.value().asObject()) known[id] = v.asNumber(-1);
    }
    m_startProgress = std::make_unique<start::Progress>(
        std::vector<start::Progress::Stage>{{"core", 0.2}, {"settings", 0.4}, {"effects", 0.4}, {"plugins", 0.6}, {"account", 0.1}, {"interface", 0.5}, {"project", 0.8}, {"workspace", 0.6}}, known);
    m_startProgress->begin("core", "Starting FilmDraft Pro…");
    start::Window::Look look;
    look.title = L"FilmDraft Pro";
    look.width = m_splashBoard.w;
    look.height = m_splashBoard.h;
    look.fonts = m_paths.fonts;
    look.icon = LoadIconW(m_inst, MAKEINTRESOURCEW(1));
    // The editor is not there yet, so the accent is read here: the opening picture, its mark and its words are of one
    // colour, the one everything after them is in. It is a dark picture, whatever the theme.
    std::function<Color(Color)> colours;
    Color accent{0};
    {
        std::ifstream in(std::filesystem::path(wide(settingsDir())) / "preferences.json", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto prefs = qd::Json::parse(text);
        const std::string chosen = prefs && prefs.value().isObject() && prefs.value().at("Appearance/Accent colour").isString() ? prefs.value().at("Appearance/Accent colour").asString() : "";
        for (const auto& a : fd::Editor::accentChoices())
            if (chosen == a.label && a.id != "amber")
                if (const auto t = draftui::ThemeTokens::load(m_paths.tokens)) colours = t.value().boardColors("dark", a.id), accent = colours(kDark.accent);
    }
    look.paint = [this, colours, accent](Canvas& c, const start::Progress::Now& now, double shown, double seconds, bool still) {
        const auto T = [&colours](Color as) { return colours ? colours(as) : as; };
        c.setPictureAccent(accent);
        // The design as it is (board "Splash"); only its line of words and the filled part of its bar are the program's.
        const BoardItem* status = m_splashBoard.findText("Loading audio plug-ins…");
        c.begin();
        c.clear(rgb(0x0D0B09));
        drawBoard(c, m_splashBoard, 0, 0, 1, [&](const BoardItem& it) { return &it == status || (it.kind == BoardItem::Kind::Box && it.fill == kDark.accent && it.r.h <= 3); }, colours);
        if (status) {
            TextStyle t;
            t.size = status->size;
            t.color = T(status->color);
            (void)c.text(now.slow ? now.text + "  (this is taking longer than usual)" : now.text, {status->r.x, status->r.y, 480, status->r.h}, t);
        }
        for (const auto& it : m_splashBoard.items)
            if (it.kind == BoardItem::Kind::Box && it.r.h <= 3 && it.r.w > 200) {
                const float full = it.r.w * float(std::clamp(shown, 0.0, 1.0));
                if (full >= 0.5f) c.fillRect({it.r.x, it.r.y, full, it.r.h}, T(kDark.accent));
                // How much is left of a stage is not known. While one goes on, a light passes over the whole of the bar: it
                // is at work, and nothing is said of how far it is.
                if (!still && now.running > 1.5 && !now.ready) {
                    const float wide = 60, x = float(std::fmod(seconds / 1.6, 1.0)) * (it.r.w + wide) - wide;
                    const float a = std::max(0.f, x), z = std::min(it.r.w, x + wide);
                    if (z > a) c.fillRect({it.r.x + a, it.r.y, z - a, it.r.h}, rgba(0xFFFFFF40));
                }
            }
        (void)c.end();
    };
    m_start = std::make_unique<start::Window>(std::move(look), *m_startProgress);
}

bool AppShell::stage(const char* id, const char* text) {
    if (m_start && m_start->givenUp()) return false;
    m_startProgress->begin(id, m_editor ? m_editor->shownText(text) : text);
    return true;
}

// The window is there and drawn: the bar is full, the screen goes, and what it took is kept for the next time.
void AppShell::endStart() {
    if (m_start)
        if (const std::string held = m_start->close(true); !held.empty()) {
            std::fprintf(stderr, "%s\n", held.c_str());
            m_startProgress->note(held);
        }
    m_start.reset();
    qd::Json took = qd::Json::object();
    for (const auto& [id, seconds] : m_startProgress->took()) took[id] = seconds;
    std::error_code ec;
    std::filesystem::create_directories(startTimes(settingsDir()).parent_path(), ec);
    std::ofstream(startTimes(settingsDir()), std::ios::binary) << took.dump(1);
    for (const std::string& what : m_startProgress->notes()) fd::appendEventLine(settingsDir(), "Start", what);
}

bool AppShell::init(HINSTANCE inst, const std::wstring& openPath) {
    g_shell = this;
    m_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t exe[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    const std::filesystem::path dir = std::filesystem::path(std::wstring(exe, n)).parent_path();
    // An installed program carries its interface sealed in ui.edpak (owner: nothing of the interface is a loose file
    // the user can open). A pack that does not open is refused, never drawn around: the program stops and says so.
    // A development build has no pack and reads the folders beside the executable.
    if (const auto pack = dir / L"ui.edpak"; std::filesystem::exists(pack)) {
        if (auto r = draftui::assets::mount(pack, dir); !r) {
            sayAndLog(L"FilmDraft Pro", "The program's interface file is damaged or was changed. Reinstall FilmDraft Pro.\n\n" + r.error().message);
            return false;
        }
    }
    m_paths.fonts = utf8((dir / L"fonts").wstring());
    m_paths.boards = utf8((dir / L"boards").wstring());
    m_paths.icons = utf8((dir / L"icons").wstring());
    m_paths.menus = utf8((dir / L"menus" / L"menus.json").wstring());
    m_paths.tokens = utf8((dir / L"tokens" / L"md_tokens.json").wstring());

    auto sb = loadBoard(m_paths.boards, "Splash");
    if (!sb) {
        sayAndLog(L"FilmDraft Pro", sb.error().message);
        return false;
    }
    m_splashBoard = std::move(sb.value());
    openStartScreen();
    // Everything below runs here, one stage after the other; the screen lives on its own thread and is never held up.
    // Something that cannot be done without closes it and says why. Something that can (one plug-in, one effect) is
    // written down, and the program opens.
    const auto stopped = [this](const std::string& why) {
        m_start.reset();
        if (!why.empty()) sayAndLog(L"FilmDraft Pro", why);
        return false;
    };
    const auto tried = [this](const char* what, auto&& work) {
        try {
            work();
        } catch (const std::exception& e) {
            m_startProgress->note(std::string(what) + ": " + e.what());
        } catch (...) {
            m_startProgress->note(std::string(what) + ": an unknown failure");
        }
    };
    qd_gpu_prepare();  // goes on in the background: no shader is waited for
    m_editor = std::make_unique<fd::Editor>(*this, m_paths);
    const std::string settings = settingsDir();
    const std::string shippedEffects = utf8((dir / L"effects").wstring());
    if (!stage("settings", "Loading settings…")) return false;
    std::string loadErr;
    bool loaded = false;
    try {
        loaded = m_editor->load(loadErr);
    } catch (const std::exception& e) {
        loadErr = e.what();
    }
    if (!loaded) return stopped("The interface could not be loaded:\n" + loadErr);
    if (!stage("effects", "Loading effects…")) return false;
    tried("Effects", [&] {
        (void)qd_node_types_json();
        if (qd_effects_scan((settings + "\\Effects").c_str(), shippedEffects.c_str()) < 0) m_startProgress->note(std::string("Effects: ") + qd_last_error());
    });
    if (!stage("plugins", "Loading plug-ins…")) return false;
    tried("Plug-ins", [&] {
        const std::filesystem::path plugins = wide(settings + "\\Plugins");
        std::error_code ec;
        if (std::filesystem::is_directory(plugins, ec) && qd_plugins_scan(utf8(plugins.wstring()).c_str()) < 0) m_startProgress->note(std::string("Plug-ins: ") + qd_last_error());
    });
    if (!stage("account", "Checking your account…")) return false;
    tried("Account", [&] { m_editor->startAccount(); });
    tried("File checking", [&] { m_editor->startSandbox(); });
    if (!stage("interface", "Preparing the interface…")) return false;

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = &AppShell::proc;
    wc.hInstance = inst;
    wc.hCursor = nullptr;  // the interface sets it
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"FilmDraftPro2027";
    RegisterClassExW(&wc);
    WNDCLASSEXW panels = wc;
    panels.lpfnWndProc = &AppShell::panelProc;
    panels.lpszClassName = L"FilmDraftPro2027Panel";
    RegisterClassExW(&panels);
    POINT here{};
    GetCursorPos(&here);
    MONITORINFO screen{sizeof screen};
    if (!GetMonitorInfoW(MonitorFromPoint(here, MONITOR_DEFAULTTONEAREST), &screen)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &screen.rcWork, 0);
    const int freeW = int(screen.rcWork.right - screen.rcWork.left), freeH = int(screen.rcWork.bottom - screen.rcWork.top);
    const float dpi = float(GetDpiForSystem()) / 96.0f;
    int winW = std::min(int(1440 * dpi), freeW), winH = std::min(int(900 * dpi), freeH);
    if (const std::wstring size = seamVar(L"FILMDRAFT_SIZE"); !size.empty()) {
        const std::size_t x = size.find(L'x');
        if (x != std::wstring::npos) {
            try {
                winW = std::max(1024, std::stoi(size.substr(0, x)));
                winH = std::max(640, std::stoi(size.substr(x + 1)));
            } catch (const std::exception&) {
                std::fprintf(stderr, "FILMDRAFT_SIZE is not <w>x<h>\n");
            }
        }
    }
    m_hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"FilmDraft Pro", WS_OVERLAPPEDWINDOW, int(screen.rcWork.left) + std::max(0, (freeW - winW) / 2),
                             int(screen.rcWork.top) + std::max(0, (freeH - winH) / 2),
                             winW, winH, nullptr, nullptr, inst, nullptr);
    if (!m_hwnd) return stopped("The program's window could not be opened (Windows error " + std::to_string(GetLastError()) + ").");
    const BOOL dark = !m_editor || !m_editor->lightTheme();
    DwmSetWindowAttribute(m_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
    m_scale = scaleFor(GetDpiForWindow(m_hwnd));
    auto c = Canvas::createForWindow(m_hwnd, m_scale, true);
    if (!c) return stopped(c.error().message);
    m_canvas = std::move(c.value());
    (void)m_canvas->loadFonts(m_paths.fonts);
    if (!openPath.empty()) {
        if (!stage("project", "Opening the project…")) return false;
        m_editor->openProject(utf8(openPath));
    }
    if (openPath.empty() && seamVar(L"FILMDRAFT_SCRIPT").empty()) m_editor->openAtStart();
    if (!stage("workspace", "Preparing the workspace…")) return false;
    if (const std::wstring theme = seamVar(L"FILMDRAFT_THEME"); !theme.empty()) m_editor->setTheme(utf8(theme));
    if (const std::wstring script = seamVar(L"FILMDRAFT_SCRIPT"); !script.empty()) {
        std::ifstream in(std::filesystem::path(script), std::ios::binary);
        const std::string steps((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::string text = steps.size() >= 3 && steps.compare(0, 3, "\xEF\xBB\xBF") == 0 ? steps.substr(3) : steps;
        if (seamVar(L"FILMDRAFT_SCRIPT_AFTER_PAINT").empty()) {
            m_checkError = m_editor->runCheckScript(text);
            if (seamVar(L"FILMDRAFT_SHOT").empty()) {
                if (!m_checkError.empty())
                    std::fprintf(stderr, "script: %s\n", m_checkError.c_str());
                m_exitCode = m_checkError.empty() ? 0 : 2;
                m_start.reset();  // its thread still draws: a process that leaves under it can hang on what it held
                endScriptedRun(m_exitCode);
            }
        } else {
            m_scriptAfterPaint = text;
        }
    }
    if (const std::wstring shot = seamVar(L"FILMDRAFT_SPLASH_SHOT"); !shot.empty() && m_start) {
        for (int i = 0; i < 200 && !m_start->handle(); ++i) Sleep(25);
        Sleep(400);  // it has come up by then
        const bool saved = saveWindowPng(static_cast<HWND>(m_start->handle()), shot);
        m_start.reset();
        ExitProcess(saved ? 0 : 3);
    }
    // Warm up system fonts and audio device lists in the background after the workspace is ready to show.
    m_warmThread = std::thread([] {
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        (void)qd_fonts_json();
        (void)qd_audio_devices_json();
        (void)qd_audio_capture_devices_json();
        (void)qd_export_formats_json();  // tries every encoder of this computer, which takes seconds: the Export page finds it done
        if (SUCCEEDED(comHr)) CoUninitialize();
    });
    // The first frame is drawn while the start-up screen still stands, so the window opens already painted.
    paintFrame();
    if (m_start && m_start->givenUp()) return false;
    m_startProgress->ready(m_editor->shownText("Ready"));
    if (m_start && m_start->handle())  // over the window that opens now, until it has faded
        SetWindowPos(static_cast<HWND>(m_start->handle()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(m_hwnd, seamVar(L"FILMDRAFT_SIZE").empty() ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    if (seamVar(L"FILMDRAFT_SIZE").empty() && !IsZoomed(m_hwnd)) ShowWindow(m_hwnd, SW_MAXIMIZE);
    UpdateWindow(m_hwnd);
    // The hang watchdog, off unless FILMDRAFT_WATCHDOG names a stall in seconds. Its dump goes beside the settings so
    // a user can find it: %LOCALAPPDATA%\FilmDraft Pro\hang.dmp
    {  // always: a window that stops says where, and the next version does not
        const std::wstring wd = envVar(L"FILMDRAFT_WATCHDOG");
        const int seconds = wd.empty() ? 10 : std::max(5, std::atoi(utf8(wd).c_str()));
        startWatchdog(wide(knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro\\hang.dmp"), seconds);
    }
    paintFrame();  // at the size it has now, before anything over it goes
    endStart();
    bringToFront(m_hwnd);
    SetTimer(m_hwnd, kTimer, 15, nullptr);
    m_frames.start(m_hwnd);
    // FILMDRAFT_SHOT: a picture of the window once it has drawn (3 s), then the program closes; exit code 2 when
    // the check's steps failed (the reason is written beside the picture).
    m_shot = seamVar(L"FILMDRAFT_SHOT");
    m_shotScreen = !seamVar(L"FILMDRAFT_SHOT_SCREEN").empty();
    m_clickTarget = seamVar(L"FILMDRAFT_CLICK");
    m_shotMenu = seamVar(L"FILMDRAFT_SHOT_MENU");
    if (!m_shot.empty()) SetTimer(m_hwnd, kShotTimer, 3000, nullptr);
    return true;
}

// The next message of a loop inside the program's own. The end of the program comes out of GetMessage once: a loop that
// takes it hands it on, or the program's own loop would wait for it for ever.
static bool nextMessage(MSG& msg) {
    const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
    if (got == 0) PostQuitMessage(int(msg.wParam));
    return got > 0;
}

int AppShell::run() {
    // Windows hands out the clock and the painting only when no input is left, and a mouse that moves in a hand never
    // stops asking: the monitor, the playhead and the meters stood still for as long as something was dragged. So once
    // a sixtieth of a second has gone by without them, both have their turn before the next move is taken.
    using Clock = std::chrono::steady_clock;
    constexpr auto kTurn = std::chrono::milliseconds(16);
    auto ticked = Clock::now();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_TIMER && msg.hwnd == m_hwnd && msg.wParam == kTimer) {
            ticked = Clock::now();
        } else if (msg.message == WM_MOUSEMOVE && Clock::now() - ticked >= kTurn && IsWindow(m_hwnd)) {
            SendMessageW(m_hwnd, WM_TIMER, kTimer, 0);
            if (IsWindow(m_hwnd)) UpdateWindow(m_hwnd);
            for (const auto& [panel, p] : m_panels) UpdateWindow(p->hwnd);
            ticked = Clock::now();
        }
    }
    if (m_warmThread.joinable()) m_warmThread.join();
    // The watchdog is stopped after the editor is destroyed, not before: shutdown is where a hang hid - the picture
    // was saved, the window closed, and the process never exited, with no dump to read because the watchdog had been
    // disarmed on this very line. Whatever blocks in the editor's destruction now leaves a dump that names it.
    m_editor.reset();
    g_watchdogStop.store(true, std::memory_order_relaxed);
    return m_exitCode;
}

// ---------------------------------------------------------------- host services
std::string AppShell::popupMenu(const std::vector<MenuItem>& items, float x, float y, int barIndex) {
    const HWND owner = activeWindow();
    const PanelWindow* panel = panelWindow(owner);
    const float k = panel ? panel->scale.factor() : f();
    POINT pt{LONG(std::lround(x * k)), LONG(std::lround(y * k))};
    ClientToScreen(owner, &pt);
    PopupOptions o;
    o.owner = owner;
    o.scale = k;
    o.fontsDir = m_paths.fonts;
    o.iconsDir = m_paths.icons;
    o.toTheLeft = barIndex == fd::kMenuToTheLeft || (barIndex >= 0 && m_editor && m_editor->rtlLayout());
    if (barIndex >= 0)
        o.barSwitch = [this, barIndex](int sx, int sy) {
            POINT p{sx, sy};
            ScreenToClient(m_hwnd, &p);
            const int i = m_editor->barTitleAt(float(p.x) / f(), float(p.y) / f());
            return i == barIndex ? -1 : i;
        };
    if (m_editor) o.colors = m_editor->palette();  // a menu is in the theme and the accent of what it opened from
    return draftui::popupMenu(items, pt.x, pt.y, o);
}

void AppShell::setCursor(fd::Cursor c) {
    if (c == fd::Cursor::Number && setEditPointer(pointer::Edit::Number)) return;
    if (c == fd::Cursor::Rotate && setEditPointer(pointer::Edit::Rotate)) return;
    const wchar_t* id = IDC_ARROW;
    switch (c) {
    case fd::Cursor::Hand: id = IDC_HAND; break;
    case fd::Cursor::Number:
    case fd::Cursor::SizeWE: id = IDC_SIZEWE; break;
    case fd::Cursor::SizeNS: id = IDC_SIZENS; break;
    case fd::Cursor::Rotate:
    case fd::Cursor::Move: id = IDC_SIZEALL; break;
    case fd::Cursor::IBeam: id = IDC_IBEAM; break;
    case fd::Cursor::Cross:
    case fd::Cursor::Blade: id = IDC_CROSS; break;
    case fd::Cursor::No: id = IDC_NO; break;
    default: break;
    }
    m_cursor = LoadCursorW(nullptr, id);
    SetCursor(m_cursor);
}

bool AppShell::setEditPointer(pointer::Edit e) {
    if (e == pointer::Edit::Pan || e == pointer::Edit::Text || e == pointer::Edit::Zoom || e == pointer::Edit::ZoomOut || e == pointer::Edit::Pen ||
        e == pointer::Edit::None || e == pointer::Edit::Move) {
        const wchar_t* id = e == pointer::Edit::Pan ? IDC_HAND : e == pointer::Edit::Text ? IDC_IBEAM
                          : e == pointer::Edit::Zoom || e == pointer::Edit::ZoomOut || e == pointer::Edit::Pen ? IDC_CROSS : IDC_ARROW;
        m_cursor = LoadCursorW(nullptr, id);
        SetCursor(m_cursor);
        return true;
    }
    const float scale = m_scale.factor();
    auto& held = m_editCursors[{int(e), int(std::lround(scale * 100))}];
    if (!held) {
        const pointer::Picture p = pointer::draw(e, scale);
        if (p.empty()) return false;
        // a 32-bit colour bitmap with its own alpha; Windows wants a mask beside it and does not use it
        BITMAPV5HEADER h{};
        h.bV5Size = sizeof h;
        h.bV5Width = p.width;
        h.bV5Height = -p.height;  // top row first
        h.bV5Planes = 1;
        h.bV5BitCount = 32;
        h.bV5Compression = BI_BITFIELDS;
        h.bV5RedMask = 0x00FF0000;
        h.bV5GreenMask = 0x0000FF00;
        h.bV5BlueMask = 0x000000FF;
        h.bV5AlphaMask = 0xFF000000;
        void* bits = nullptr;
        HDC dc = GetDC(nullptr);
        HBITMAP colour = CreateDIBSection(dc, reinterpret_cast<const BITMAPINFO*>(&h), DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, dc);
        HBITMAP mask = CreateBitmap(p.width, p.height, 1, 1, nullptr);
        if (colour && mask && bits) {
            auto* out = static_cast<std::uint8_t*>(bits);
            for (std::size_t i = 0; i + 3 < p.rgba.size(); i += 4) {
                out[i] = p.rgba[i + 2];
                out[i + 1] = p.rgba[i + 1];
                out[i + 2] = p.rgba[i];
                out[i + 3] = p.rgba[i + 3];
            }
            ICONINFO info{};
            info.fIcon = FALSE;
            info.xHotspot = DWORD(p.hotX);
            info.yHotspot = DWORD(p.hotY);
            info.hbmMask = mask;
            info.hbmColor = colour;
            held.reset(static_cast<HCURSOR>(CreateIconIndirect(&info)));
        }
        if (colour) DeleteObject(colour);
        if (mask) DeleteObject(mask);
        if (!held) return false;
    }
    m_cursor = held.get();
    SetCursor(m_cursor);
    return true;
}

// ---------------------------------------------------------------- Windows' own file windows
// They run on a thread of their own while this one goes on painting. From Windows 11's build 26xxx on they belong to
// another program, and the call that shows one comes back only when it is closed: made from this thread it stopped the
// whole interface, and on the owner's computer it never came back at all. When Windows' window has not come to the front
// after a few seconds, the older one, which lives inside this program, is shown instead, and is used from then on.
struct FileAsk {
    enum Kind { Open, Save, Folder } kind = Open;
    std::wstring title, ext, name, start;
    std::vector<std::pair<std::wstring, std::wstring>> types;
    bool many = false;
    std::vector<std::string> out;
    std::atomic<HWND> dialogHwnd{nullptr};
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~FileAsk() { if (done) CloseHandle(done); }
};

static void askWindows(FileAsk& a) {
    IFileDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(a.kind == FileAsk::Save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    dlg->SetTitle(a.title.c_str());
    std::vector<COMDLG_FILTERSPEC> f;
    for (const auto& [name, pattern] : a.types) f.push_back({name.c_str(), pattern.c_str()});
    if (!f.empty()) dlg->SetFileTypes(UINT(f.size()), f.data());
    if (!a.ext.empty()) dlg->SetDefaultExtension(a.ext.c_str());
    if (!a.name.empty()) dlg->SetFileName(a.name.c_str());
    if (!a.start.empty()) {
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(a.start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
            dlg->SetFolder(folder);
            folder->Release();
        }
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (a.many ? FOS_ALLOWMULTISELECT : 0) | (a.kind == FileAsk::Folder ? FOS_PICKFOLDERS : 0) | (a.kind == FileAsk::Save ? FOS_OVERWRITEPROMPT : 0));
    const auto take = [&a](IShellItem* it) {
        PWSTR p = nullptr;
        if (it && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            a.out.push_back(utf8(p));
            CoTaskMemFree(p);
        }
        if (it) it->Release();
    };
    if (SUCCEEDED(dlg->Show(nullptr))) {
        IFileOpenDialog* open = nullptr;
        IShellItemArray* items = nullptr;
        if (a.many && SUCCEEDED(dlg->QueryInterface(IID_PPV_ARGS(&open))) && SUCCEEDED(open->GetResults(&items))) {
            DWORD count = 0;
            items->GetCount(&count);
            for (DWORD i = 0; i < count; ++i) {
                IShellItem* it = nullptr;
                if (SUCCEEDED(items->GetItemAt(i, &it))) take(it);
            }
        } else {
            IShellItem* it = nullptr;
            if (SUCCEEDED(dlg->GetResult(&it))) take(it);
        }
        if (items) items->Release();
        if (open) open->Release();
    }
    dlg->Release();
}

static UINT_PTR CALLBACK olderFileWindow(HWND h, UINT m, WPARAM, LPARAM l) {
    if (m == WM_INITDIALOG) {
        const HWND top = GetParent(h);
        if (const auto* o = reinterpret_cast<const OPENFILENAMEW*>(l); o && o->lCustData)
            reinterpret_cast<FileAsk*>(o->lCustData)->dialogHwnd.store(top, std::memory_order_release);
        SetForegroundWindow(top);
    }
    return 0;
}

// With a hook of its own the file window is the one inside comdlg32, never another program's.
static void askInside(FileAsk& a) {
    if (a.kind == FileAsk::Folder) {
        BROWSEINFOW b{};
        b.lpszTitle = a.title.c_str();
        b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_EDITBOX;
        if (PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&b)) {
            wchar_t path[MAX_PATH]{};
            if (SHGetPathFromIDListW(id, path)) a.out.push_back(utf8(path));
            CoTaskMemFree(id);
        }
        return;
    }
    std::wstring filter;
    for (const auto& [name, pattern] : a.types) filter += name + L'\0' + pattern + L'\0';
    filter += L'\0';
    std::vector<wchar_t> file(65536);
    std::copy_n(a.name.begin(), std::min(a.name.size(), file.size() - 1), file.begin());
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.lpstrFilter = filter.c_str();
    o.lpstrFile = file.data();
    o.nMaxFile = DWORD(file.size());
    o.lpstrTitle = a.title.c_str();
    o.lpstrInitialDir = a.start.empty() ? nullptr : a.start.c_str();
    o.lpstrDefExt = a.ext.empty() ? nullptr : a.ext.c_str();
    o.lCustData = reinterpret_cast<LPARAM>(&a);
    o.lpfnHook = olderFileWindow;
    o.Flags = OFN_EXPLORER | OFN_ENABLEHOOK | OFN_ENABLESIZING | OFN_NOCHANGEDIR | OFN_HIDEREADONLY |
              (a.kind == FileAsk::Save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST | (a.many ? OFN_ALLOWMULTISELECT : 0));
    if (!(a.kind == FileAsk::Save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o))) return;
    // One file: its path. Several: their folder, then each name, an empty one after the last.
    const std::wstring first = file.data();
    const wchar_t* next = file.data() + first.size() + 1;
    if (!a.many || !*next) {
        a.out.push_back(utf8(first));
        return;
    }
    for (; *next; next += std::wcslen(next) + 1) a.out.push_back(utf8((std::filesystem::path(first) / next).wstring()));
}

std::vector<std::string> AppShell::askForFiles(std::shared_ptr<FileAsk> ask) {
    static bool inside = envVar(L"FILMDRAFT_OLDER_FILE_WINDOW") == L"1";
    // Keep m_hwnd enabled at the Win32 level so Windows never pushes it behind other apps when an unowned cross-thread
    // file dialog closes; m_fileModal blocks user input cleanly while the dialog is up.
    struct ModalGuard {
        bool& modal;
        std::atomic<HWND>& dlg;
        ModalGuard(bool& m, std::atomic<HWND>& d) : modal(m), dlg(d) { modal = true; dlg.store(nullptr, std::memory_order_release); }
        ~ModalGuard() { modal = false; dlg.store(nullptr, std::memory_order_release); }
    } modalGuard(m_fileModal, m_fileDialogHwnd);
    for (;;) {
        ResetEvent(ask->done);
        ask->dialogHwnd.store(nullptr, std::memory_order_release);
        std::thread([ask, here = inside] {  // on its own: one that never comes back is left behind, not waited for
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            here ? askInside(*ask) : askWindows(*ask);
            SetEvent(ask->done);
            CoUninitialize();
        }).detach();
        AllowSetForegroundWindow(ASFW_ANY);
        const auto asked = std::chrono::steady_clock::now();
        bool came = false, gaveUp = false;
        for (;;) {
            const DWORD what = MsgWaitForMultipleObjects(1, &ask->done, FALSE, 50, QS_ALLINPUT);
            if (what == WAIT_OBJECT_0) break;
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    PostQuitMessage(int(msg.wParam));
                    return {};
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (const HWND dh = ask->dialogHwnd.load(std::memory_order_acquire)) {
                m_fileDialogHwnd.store(dh, std::memory_order_release);
                came = true;
            } else if (const HWND fg = GetForegroundWindow(); fg && fg != m_hwnd && !panelWindow(fg)) {
                m_fileDialogHwnd.store(fg, std::memory_order_release);
                came = true;
            }
            if (!inside && !came && std::chrono::steady_clock::now() - asked > std::chrono::seconds(4)) { gaveUp = true; break; }
        }
        if (!gaveUp) break;
        fd::appendEventLine(knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro", "File window", "Windows' own did not come; the older one is used");
        inside = true;
        auto again = std::make_shared<FileAsk>();  // the first one may still be written to by the thread that was left
        again->kind = ask->kind, again->title = ask->title, again->ext = ask->ext, again->name = ask->name, again->start = ask->start;
        again->types = ask->types, again->many = ask->many;
        ask = std::move(again);
    }
    if (GetForegroundWindow() != m_hwnd) SetForegroundWindow(m_hwnd);
    return ask->out;
}

static std::shared_ptr<FileAsk> fileAsk(FileAsk::Kind kind, const std::string& title, const std::vector<fd::FileType>& types = {}) {
    auto a = std::make_shared<FileAsk>();
    a->kind = kind, a->title = wide(title);
    for (const auto& t : types) a->types.emplace_back(wide(t.name), wide(t.pattern));
    return a;
}

std::vector<std::string> AppShell::openFiles(const std::string& title, const std::vector<fd::FileType>& types, bool many) {
    const auto a = fileAsk(FileAsk::Open, title, types);
    a->many = many;
    return askForFiles(a);
}

std::string AppShell::saveFile(const std::string& title, const std::vector<fd::FileType>& types, const std::string& ext,
                            const std::string& name) {
    const auto a = fileAsk(FileAsk::Save, title, types);
    a->ext = wide(ext), a->name = wide(name);
    const auto out = askForFiles(a);
    return out.empty() ? std::string() : out.front();
}

// ---------------------------------------------------------------- questions (board NewProject: "Save changes?")
// A 400 px card: the title bar (41), the message, the buttons on a 49 px footer: the first (Yes / OK) amber on the
// right, Cancel beside it, No ("Don't Save") on the left.
struct AskDialog {
    HWND hwnd = nullptr;
    std::unique_ptr<Canvas> canvas;
    std::string title, text;
    std::vector<std::string> labels;  // Yes, No, Cancel order
    int buttons = 1, result = 2, hover = -1;
    bool done = false;
    std::function<Color(Color)> colors;  // the theme's; empty: the board's own
    float w = 400, h = 172;
    Rect button(int i) const {  // i: 0 Yes, 1 No, 2 Cancel
        float right = w - 16;  // in the order they are read, the last of them at the end of the foot
        for (int k = buttons - 1; k > i; --k) right -= wide[std::size_t(k)] + 8;
        return {right - wide[std::size_t(i)], h - 37, wide[std::size_t(i)], 24};
    }
    std::array<float, 3> wide{53, 53, 53};
    static TextStyle labelStyle() {
        TextStyle b;
        b.size = 12;
        b.align = Align::Center;
        b.weight = Weight::Bold;
        return b;
    }
    // As wide as the words on the buttons are when they are drawn, in any language, and the window as wide as they need.
    void fit(Canvas& c) {
        float all = 32;
        for (int k = 0; k < buttons; ++k) wide[std::size_t(k)] = std::max(53.f, std::ceil(c.measureText(labels[std::size_t(k)], labelStyle())) + 30), all += wide[std::size_t(k)] + (k ? 8 : 0);
        w = std::max(400.f, all);
        TextStyle m;
        m.size = 12.5f;
        float lines = 0;
        for (std::size_t from = 0; from <= text.size();) {
            const std::size_t to = std::min(text.find('\n', from), text.size());
            lines += std::max(1.f, std::ceil(c.measureText(std::string_view(text).substr(from, to - from), m) * 1.06f / (w - 66)));
            from = to + 1;
        }
        h = std::max(172.f, 41 + 15 + lines * 18 + 30 + 49);
    }
};

LRESULT CALLBACK askProc(HWND h, UINT m, WPARAM w, LPARAM l);

void paintAsk(AskDialog& d) {
    Canvas& c = *d.canvas;
    const auto T = [&d](Color as) { return d.colors ? d.colors(as) : as; };
    c.begin();
    c.clear(T(rgb(0x1E1E1E)));
    TextStyle t;
    t.size = 13;
    t.weight = Weight::SemiBold;
    t.color = T(rgb(0xF2F2F2));
    (void)c.text(d.title, {16, 12, d.w - 32, 16}, t);
    c.fillRect({0, 40, d.w, 1}, T(rgba(0xFFFFFF14)));
    TextStyle m;
    m.size = 12.5f;
    m.color = T(rgb(0xDBDBDB));
    m.wrap = true;
    m.lineHeight = 18;
    (void)c.text(d.text, {50, 56, d.w - 66, d.h - 56 - 56}, m);
    c.fillRect({0, d.h - 49, d.w, 1}, T(rgba(0xFFFFFF14)));
    for (int i = 0; i < 3; ++i) {
        if ((d.buttons == 1 && i != 0) || (d.buttons == 2 && i == 2)) continue;
        const Rect r = d.button(i);
        const bool primary = i == 0, hot = d.hover == i;
        if (primary) c.fillRoundRect(r, r.h / 2, T(hot ? rgb(0xF5B366) : rgb(0xF0A34A)));  // as in the program's dialogs (Editor::dialogButton)
        else c.strokeRoundRect(r, r.h / 2, 2, T(hot ? rgb(0x8A8A8A) : rgb(0x444444)));
        TextStyle b = AskDialog::labelStyle();
        b.color = T(primary ? rgb(0x1C1206) : hot ? rgb(0xF2F2F2) : rgb(0xDBDBDB));
        (void)c.text(d.labels[std::size_t(i)], r, b);
    }
    (void)c.end();
}

int AppShell::ask(const std::string& title, const std::string& text, int buttons, const std::vector<std::string>& labels) {
    // The host's own messages are written down before they are shown. This is the one path to the screen that did not
    // go through Editor::logEvent: a dialog that appears over a program that is about to crash leaves nothing behind,
    // and a message nobody can read afterwards is the same as no message.
    fd::appendEventLine(knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro", "Message: " + title, text);
    AskDialog d;
    if (m_editor) d.colors = m_editor->palette();
    d.title = title;
    d.text = text;
    d.buttons = std::clamp(buttons, 1, 3);
    d.labels = labels;
    const std::vector<std::string> def = d.buttons == 1 ? std::vector<std::string>{"OK", "", ""} : std::vector<std::string>{"Yes", "No", "Cancel"};
    for (std::size_t i = d.labels.size(); i < 3; ++i) d.labels.push_back(def[i]);
    d.result = d.buttons == 1 ? 0 : d.buttons == 2 ? 1 : 2;  // closing it = OK / No / Cancel
    if (m_canvas) d.fit(*m_canvas);
    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = &askProc;
    wc.hInstance = m_inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"FilmDraftPro2027Ask";
    RegisterClassExW(&wc);
    const int pw = int(std::lround(d.w * f())), ph = int(std::lround(d.h * f()));
    RECT owner{};
    GetWindowRect(m_hwnd, &owner);
    d.hwnd = CreateWindowExW(WS_EX_LAYERED, wc.lpszClassName, wide(title).c_str(), WS_POPUP, (owner.left + owner.right - pw) / 2,
                             (owner.top + owner.bottom - ph) / 2, pw, ph, m_hwnd, nullptr, m_inst, nullptr);
    SetWindowLongPtrW(d.hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&d));
    const DWORD corner = 2;
    DwmSetWindowAttribute(d.hwnd, 33, &corner, sizeof corner);
    auto c = Canvas::createForWindow(d.hwnd, m_scale);
    if (!c) {
        DestroyWindow(d.hwnd);
        const int r = MessageBoxW(m_hwnd, wide(text).c_str(), wide(title).c_str(), MB_OK);
        return r == IDOK ? 0 : 2;
    }
    d.canvas = std::move(c.value());
    (void)d.canvas->loadFonts(m_paths.fonts);
    const PanelsWait wait(*this);
    const bool wasEnabled = IsWindowEnabled(m_hwnd) != FALSE;
    EnableWindow(m_hwnd, FALSE);
    // It comes up into its place and goes the same way, as the program's own dialogs do.
    const auto fade = [&](bool in) {
        const float ms = fd::reducedMotion() ? 0.f : in ? fd::motion::openMs : fd::motion::closeMs;
        RECT at{};
        GetWindowRect(d.hwnd, &at);
        const auto began = fd::Flow::Clock::now();
        for (float t = ms > 0 ? 0.f : 1.f;; t = fd::progress(began, ms)) {
            const float shown = in ? fd::easeOut(t) : 1 - fd::easeOut(t);
            SetLayeredWindowAttributes(d.hwnd, 0, BYTE(std::lround(255 * shown)), LWA_ALPHA);
            if (in) SetWindowPos(d.hwnd, nullptr, at.left, at.top + int(std::lround((1 - shown) * 8 * f())), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (t >= 1) break;
            DwmFlush();
        }
    };
    SetLayeredWindowAttributes(d.hwnd, 0, 0, LWA_ALPHA);
    ShowWindow(d.hwnd, SW_SHOW);
    SetForegroundWindow(d.hwnd);
    paintAsk(d);
    fade(true);
    MSG msg;
    while (!d.done && nextMessage(msg)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { d.done = true; continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) { d.result = 0; d.done = true; continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    fade(false);
    if (wasEnabled) EnableWindow(m_hwnd, TRUE);
    DestroyWindow(d.hwnd);
    SetForegroundWindow(m_hwnd);
    return d.result;
}

static LRESULT CALLBACK askProcBody(HWND h, UINT m, WPARAM w, LPARAM l);
LRESULT CALLBACK askProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return guardedProc("ask", m, [&] { return askProcBody(h, m, w, l); });
}
LRESULT CALLBACK askProcBody(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* d = reinterpret_cast<AskDialog*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!d) return DefWindowProcW(h, m, w, l);
    const float f = d->canvas ? d->canvas->scale().factor() : 1.0f;
    auto which = [&](LPARAM lp) {
        const float x = GET_X_LPARAM(lp) / f, y = GET_Y_LPARAM(lp) / f;
        for (int i = 0; i < 3; ++i) {
            if ((d->buttons == 1 && i != 0) || (d->buttons == 2 && i == 2)) continue;
            const Rect r = d->button(i);
            if (x >= r.x && x < r.right() && y >= r.y && y < r.bottom()) return i;
        }
        return -1;
    };
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        if (d->canvas) paintAsk(*d);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: {  // it is moved by its title
        POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(h, &at);
        return float(at.y) / f < 40 ? HTCAPTION : HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        const int o = which(l);
        if (o != d->hover) { d->hover = o; paintAsk(*d); }
        return 0;
    }
    case WM_LBUTTONUP: {
        const int o = which(l);
        if (o >= 0) { d->result = o; d->done = true; }
        return 0;
    }
    case WM_CLOSE: d->done = true; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

std::string AppShell::chooseFolder(const std::string& title, const std::string& start) {
    const auto a = fileAsk(FileAsk::Folder, title);
    a->start = wide(start);
    const auto out = askForFiles(a);
    return out.empty() ? std::string() : out.front();
}

// ---------------------------------------------------------------- About (board "About")
struct AboutDialog {
    HWND hwnd = nullptr;
    std::unique_ptr<Canvas> canvas;
    Board board;
    Rect card;  // the dialog on the board (its card), drawn at 0,0
    std::map<std::string, std::string> live;  // board text -> what this machine says
    std::string hover;
    bool done = false;
    std::function<Color(Color)> colors;  // the theme's
    Color accent{0};                     // of its pictures
};

LRESULT CALLBACK aboutProc(HWND h, UINT m, WPARAM w, LPARAM l);

void paintAbout(AboutDialog& d) {
    const auto T = [&d](Color as) { return d.colors ? d.colors(as) : as; };
    d.canvas->begin();
    d.canvas->setPictureAccent(d.accent);
    d.canvas->clear(T(rgb(0x1E1E1E)));
    drawBoard(*d.canvas, d.board, -d.card.x, -d.card.y, 1, [&](const BoardItem& it) {
        if (it.r.x < d.card.x - 1 || it.r.y < d.card.y - 1 || it.r.right() > d.card.right() + 1 || it.r.bottom() > d.card.bottom() + 1)
            return true;  // the board's backdrop
        return it.kind == BoardItem::Kind::Text && d.live.count(it.text) > 0;
    }, d.colors);
    for (const auto& it : d.board.items) {
        if (it.kind != BoardItem::Kind::Text) continue;
        auto f = d.live.find(it.text);
        if (f == d.live.end()) continue;
        TextStyle t;
        t.size = it.size;
        t.color = T(it.color);
        t.align = it.align;
        t.weight = it.weight >= 650 ? Weight::Bold : it.weight >= 550 ? Weight::SemiBold : Weight::Regular;
        // The live line is longer than the board's example, so it gets room to the right - but a centred line stays
        // centred on the shape it belongs to (the same rule drawBoard applies to every pill label).
        const float x = it.r.x - d.card.x, y = it.r.y - d.card.y;
        if (it.align == Align::Center)
            (void)d.canvas->text(f->second, {x - 40, y, it.r.w + 80, it.r.h}, t);
        else
            (void)d.canvas->text(f->second, {x, y, d.card.w - x - 20, it.r.h}, t);
    }
    // Hover on the two buttons (C-Button: the pill lightens).
    for (const char* label : {"Copy system info", "OK"}) {
        const BoardItem* t = d.board.findText(label);
        if (!t || d.hover != label) continue;
        d.canvas->strokeRoundRect({t->r.x - d.card.x - 10, t->r.y - d.card.y - 5, t->r.w + 20, 24}, 12, 1, T(rgba(0xFFFFFF33)));
    }
    (void)d.canvas->end();
}

void AppShell::about() {
    auto b = loadBoard(m_paths.boards, "About");
    if (!b) return;
    AboutDialog d;
    if (m_editor) d.colors = m_editor->palette(), d.accent = m_editor->pictureAccent();
    d.board = std::move(b.value());
    for (const auto& it : d.board.items)
        if (it.kind == BoardItem::Kind::Box && it.radius >= 6 && it.r.w > 300 && it.r.w < d.board.w - 10) { d.card = it.r; break; }
    if (d.card.w <= 0) return;
    // This machine's facts in place of the board's example lines.
    // The product's version, not the engine's: the splash draws "Version 27.0.1" and this line must agree with it.
    const std::string version = FILMDRAFT_VERSION;
    std::string gpu = "CPU";
    if (auto g = qd::Json::parse(qd_gpu_list_json()); g && g.value().isArray() && g.value().size() > 0)
        gpu = g.value().asArray()[0].at("name").asString();
    MEMORYSTATUSEX mem{sizeof mem};
    GlobalMemoryStatusEx(&mem);
    char memText[64];
    std::snprintf(memText, sizeof memText, "%.0f GB memory", double(mem.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0));
    for (const auto& it : d.board.items) {
        if (it.kind != BoardItem::Kind::Text) continue;
        if (it.text.rfind("· Version", 0) == 0) d.live[it.text] = "· Version " + version;
        else if (it.text.rfind("Licence:", 0) == 0) d.live[it.text] = "Licence: free";
        else if (it.text.rfind("Renderer:", 0) == 0) d.live[it.text] = "Renderer: " + gpu + " · " + memText;
    }
    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = &aboutProc;
    wc.hInstance = m_inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"FilmDraftPro2027About";
    RegisterClassExW(&wc);
    const int w = int(std::lround(d.card.w * f())), h = int(std::lround(d.card.h * f()));
    RECT owner{};
    GetWindowRect(m_hwnd, &owner);
    const int x = (owner.left + owner.right - w) / 2, y = (owner.top + owner.bottom - h) / 2;
    d.hwnd = CreateWindowExW(0, wc.lpszClassName, L"About FilmDraft Pro", WS_POPUP, x, y, w, h, m_hwnd, nullptr,
                             m_inst, nullptr);
    SetWindowLongPtrW(d.hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&d));
    const DWORD corner = 2;  // DWMWCP_ROUND (the board's radius 6)
    DwmSetWindowAttribute(d.hwnd, 33, &corner, sizeof corner);
    auto c = Canvas::createForWindow(d.hwnd, m_scale);
    if (!c) { DestroyWindow(d.hwnd); return; }
    d.canvas = std::move(c.value());
    (void)d.canvas->loadFonts(m_paths.fonts);
    // The board draws its pictures from boards/: the logo is one of them.
    const PanelsWait wait(*this);
    EnableWindow(m_hwnd, FALSE);
    ShowWindow(d.hwnd, SW_SHOW);
    paintAbout(d);
    // FILMDRAFT_ABOUT_SHOT=<file.png>: the dialog as it is on screen, saved, then the program closes. It is the only
    // way to look at this dialog outside Windows, and it catches a label that is not centred in its pill.
    if (const std::wstring shot = seamVar(L"FILMDRAFT_ABOUT_SHOT"); !shot.empty()) {
        UpdateWindow(d.hwnd);
        RedrawWindow(d.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        paintAbout(d);
        const bool saved = saveWindowPng(d.hwnd, shot);
        d.done = true;
        EnableWindow(m_hwnd, TRUE);
        DestroyWindow(d.hwnd);
        SetForegroundWindow(m_hwnd);
        m_exitCode = saved ? 0 : 3;
        return;
    }
    MSG msg;
    while (!d.done && nextMessage(msg)) {
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN)) { d.done = true; continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(m_hwnd, TRUE);
    DestroyWindow(d.hwnd);
    SetForegroundWindow(m_hwnd);
}

static LRESULT CALLBACK aboutProcBody(HWND h, UINT m, WPARAM w, LPARAM l);
LRESULT CALLBACK aboutProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return guardedProc("about", m, [&] { return aboutProcBody(h, m, w, l); });
}
LRESULT CALLBACK aboutProcBody(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* d = reinterpret_cast<AboutDialog*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!d) return DefWindowProcW(h, m, w, l);
    const float f = d->canvas ? d->canvas->scale().factor() : 1.0f;
    auto over = [&](LPARAM lp) -> std::string {
        const float x = GET_X_LPARAM(lp) / f + d->card.x, y = GET_Y_LPARAM(lp) / f + d->card.y;
        for (const char* label : {"Copy system info", "OK"})
            if (const BoardItem* t = d->board.findText(label))
                if (x >= t->r.x - 10 && x < t->r.right() + 10 && y >= t->r.y - 6 && y < t->r.bottom() + 6) return label;
        if (const BoardItem* t = d->board.findText("Legal notices · Third-party licences · Release notes"))
            if (x >= t->r.x && x < t->r.right() && y >= t->r.y && y < t->r.bottom()) return "licences";
        return {};
    };
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        if (d->canvas) paintAbout(*d);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
        const std::string o = over(l);
        SetCursor(LoadCursorW(nullptr, o.empty() ? IDC_ARROW : IDC_HAND));
        if (o != d->hover) { d->hover = o; paintAbout(*d); }
        return 0;
    }
    case WM_LBUTTONUP: {
        const std::string o = over(l);
        if (o == "OK") d->done = true;
        else if (o == "licences") {
            wchar_t exe[MAX_PATH * 2];
            const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
            const auto lic = std::filesystem::path(std::wstring(exe, n)).parent_path().parent_path() / L"Common" / L"licenses";
            ShellExecuteW(nullptr, L"open", lic.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (o == "Copy system info") {
            std::string info = std::string("FilmDraft Pro 2027 ") + FILMDRAFT_VERSION + "\r\nEngine " + qd_version() +
                               "\r\n" + qd_hardware_info_json() + "\r\n";
            copyToClipboard(h, info);
        }
        return 0;
    }
    case WM_CLOSE: d->done = true; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- the window
LRESULT CALLBACK AppShell::proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_shell && g_shell->m_hwnd == h)
        return guardedProc("main window", m, [&] { return g_shell->handle(m, w, l); });
    return DefWindowProcW(h, m, w, l);
}

void AppShell::paintFailure(const std::string& what) {
    static std::string last;
    if (what == last) return;  // one line per distinct failure, not one per frame
    last = what;
    fd::appendEventLine(knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro", "Paint failed", what);
    std::fprintf(stderr, "paint failed: %s\n", what.c_str());
}

void AppShell::paintFrame() {
    if (!m_canvas || !m_editor) return;
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    try {
        m_editor->dragNow();  // first: it says what there is to paint again
    } catch (const std::exception& e) {
        paintFailure(e.what());
    }
    m_canvas->begin();
    m_painting = true;
    const bool moving = std::exchange(m_moving, false) && !m_whole;
    m_whole = false;
    try {
        m_editor->paint(*m_canvas, float(rc.right) / f(), float(rc.bottom) / f(), moving);
    } catch (const std::exception& e) {
        paintFailure(e.what());
    } catch (...) {
        paintFailure("an unknown exception");
    }
    m_painting = false;
    if (m_editor->inMotion()) m_frames.run(true);
    if (!m_canvas->end()) {  // the graphics device was reset: start the window target again
        if (auto c = Canvas::createForWindow(m_hwnd, m_scale, true)) {
            m_canvas = std::move(c.value());
            (void)m_canvas->loadFonts(m_paths.fonts);
        }
        repaintAll();  // a new target holds nothing yet
    }
}

// What the mouse does in the program's window or in a panel's. Something held in the hand that can be let go in another of
// them is over the window under the pointer, whichever took the press.
void AppShell::pointer(HWND from, UINT m, WPARAM w, LPARAM l) {
    if (!m_editor) return;
    POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    if (m == WM_MOUSELEAVE) at = {};
    HWND over = from;
    if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) ScreenToClient(from, &at);
    else if ((m == WM_MOUSEMOVE || m == WM_LBUTTONUP || m == WM_RBUTTONUP) && m_editor->dragsAcross()) {
        POINT screen = at;
        ClientToScreen(from, &screen);
        const HWND hit = WindowFromPoint(screen);
        if (hit != from && (hit == m_hwnd || panelWindow(hit))) {
            over = hit;
            at = screen;
            ScreenToClient(over, &at);
        }
    }
    PanelWindow* p = panelWindow(over);
    const float k = p ? p->scale.factor() : f();
    const std::string surface = p ? p->panel : std::string();  // a copy: what follows can close the window
    m_active = over;
    m_editor->pointerOn(surface);
    // A number has no end to its track: at the edge of the desktop the pointer goes on from the other side, and the way it
    // has come is counted on.
    if (m == WM_MOUSEMOVE && m_editor->dragsFar()) {
        POINT screen{};
        GetCursorPos(&screen);
        const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), wide = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const float now = float(at.x) + m_wayRound;
        if (wide > 400 && (screen.x <= left || screen.x >= left + wide - 1)) {
            const int to = screen.x <= left ? left + wide - 3 : left + 2;
            if (SetCursorPos(to, screen.y)) m_wayRound += float(screen.x - to);
        }
        m_editor->mouseMove(now / k, float(at.y) / k, mods(), true);
        return;
    }
    m_wayRound = 0;
    const float x = float(at.x) / k, y = float(at.y) / k;
    switch (m) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN:
        SetFocus(from);
        m_editor->mouseDown(x, y, m == WM_RBUTTONDOWN ? 1 : 0, m == WM_LBUTTONDBLCLK, mods());
        break;
    case WM_LBUTTONUP: case WM_RBUTTONUP: m_editor->mouseUp(x, y, m == WM_RBUTTONUP ? 1 : 0); break;
    case WM_MOUSEMOVE:
        if (m_tracked != from) {
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, from, 0};
            if (TrackMouseEvent(&t)) m_tracked = from;
        }
        m_editor->mouseMove(x, y, mods(), (w & MK_LBUTTON) != 0);
        break;
    case WM_MOUSELEAVE:
        if (m_tracked == from) m_tracked = nullptr;
        m_editor->mouseLeave();
        break;
    case WM_MOUSEWHEEL: m_editor->wheel(x, y, GET_WHEEL_DELTA_WPARAM(w) / 120.0f, mods()); break;
    case WM_MOUSEHWHEEL: m_editor->wheelAcross(x, y, GET_WHEEL_DELTA_WPARAM(w) / 120.0f); break;  // a touch pad, or a wheel that tilts
    }
}

bool AppShell::takeKey(UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_KEYUP: case WM_SYSKEYUP:
        if (w != VK_CONTROL && w != VK_SHIFT && w != VK_MENU) break;
        m_editor->modifiers(mods());
        if (w == VK_MENU) return true;  // Alt let go after a drag or a zoom does not move the focus to a menu
        break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if ((w == VK_CONTROL || w == VK_SHIFT || w == VK_MENU) && !(l & (1 << 30))) m_editor->modifiers(mods());
        if (m_editor->key(int(w), mods())) return true;
        break;
    case WM_CHAR: {
        // UTF-16 to code points (a pair arrives as two messages).
        static wchar_t high = 0;
        const wchar_t ch = wchar_t(w);
        if (ch >= 0xD800 && ch <= 0xDBFF) { high = ch; return true; }
        std::uint32_t cp = ch;
        if (ch >= 0xDC00 && ch <= 0xDFFF && high) { cp = 0x10000 + ((std::uint32_t(high) - 0xD800) << 10) + (ch - 0xDC00); high = 0; }
        m_editor->character(cp);
        return true;
    }
    case WM_SYSCHAR:
        return true;  // no beep for Alt combinations the interface handles
    }
    return false;
}

// ---------------------------------------------------------------- panels in windows of their own (ui/Floating.cpp)
AppShell::PanelWindow* AppShell::panelWindow(HWND h) {
    const auto at = std::ranges::find_if(m_panels, [h](const auto& p) { return p.second->hwnd == h; });
    return h && at != m_panels.end() ? at->second.get() : nullptr;
}

void AppShell::raisePanel(const std::string& panel) {
    const auto at = m_panels.find(panel);
    if (at == m_panels.end()) return;
    if (IsIconic(at->second->hwnd)) ShowWindow(at->second->hwnd, SW_RESTORE);
    SetForegroundWindow(at->second->hwnd);
}

void AppShell::panelsEnabled(bool on) {
    m_panelsOff += on ? -1 : 1;
    for (const auto& [panel, p] : m_panels) EnableWindow(p->hwnd, m_panelsOff == 0);
}

// Makes the windows that should be there and closes the ones that should not. Called by the timer, never from inside
// one of those windows' own messages.
// Where a monitor is, in the pixels of the whole desktop.
static bool screenRect(const std::string& id, RECT& at) {
    struct Look { std::wstring id; RECT at{}; bool found = false; } look{wide(id)};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM to) -> BOOL {
        auto& l = *reinterpret_cast<Look*>(to);
        MONITORINFOEXW info{};
        info.cbSize = sizeof info;
        if (!GetMonitorInfoW(monitor, &info) || l.id != info.szDevice) return TRUE;
        l.at = info.rcMonitor;
        l.found = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&look));
    if (look.found) at = look.at;
    return look.found;
}

void AppShell::matchPanels() {
    const auto wanted = m_editor->floating();
    for (auto it = m_panels.begin(); it != m_panels.end();) {
        if (std::ranges::any_of(wanted, [&](const auto& f) { return f.panel == it->first; })) { ++it; continue; }
        const std::unique_ptr<PanelWindow> gone = std::move(it->second);
        it = m_panels.erase(it);
        if (m_active == gone->hwnd) m_active = m_hwnd;
        if (m_tracked == gone->hwnd) m_tracked = nullptr;
        DestroyWindow(gone->hwnd);
    }
    for (const auto& want : wanted) {
        const std::wstring title = wide(want.title);
        if (const auto at = m_panels.find(want.panel); at != m_panels.end()) {
            if (at->second->title != title) SetWindowTextW(at->second->hwnd, (at->second->title = title).c_str());
            continue;
        }
        const bool output = want.panel.starts_with(fd::Editor::kOutput);  // the picture alone, over a whole monitor
        const DWORD kStyle = output ? DWORD(WS_POPUP) : DWORD(WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN);
        RECT r{LONG(want.x), LONG(want.y), LONG(want.x + want.w), LONG(want.y + want.h)};
        if (output) {
            if (!screenRect(want.panel.substr(fd::Editor::kOutput.size()), r)) continue;
        } else if (!want.onScreen) {  // its place in this window, with the frame around it
            POINT at{LONG(want.x * f()), LONG(want.y * f())};
            ClientToScreen(m_hwnd, &at);
            r = {at.x, at.y, at.x + LONG(want.w * f()), at.y + LONG(want.h * f())};
            AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, GetDpiForWindow(m_hwnd));
        }
        // On a screen that is there: one can have been unplugged since.
        MONITORINFO screen{sizeof screen};
        if (!output && GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &screen)) {
            const RECT& free = screen.rcWork;
            const LONG w = std::min(r.right - r.left, free.right - free.left), h = std::min(r.bottom - r.top, free.bottom - free.top);
            r.left = std::clamp(r.left, free.left, free.right - w);
            r.top = std::clamp(r.top, free.top, free.bottom - h);
            r.right = r.left + w;
            r.bottom = r.top + h;
        }
        auto p = std::make_unique<PanelWindow>();
        p->panel = want.panel;
        p->title = title;
        p->hwnd = CreateWindowExW(output ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0, L"FilmDraftPro2027Panel", title.c_str(), kStyle, r.left, r.top, r.right - r.left, r.bottom - r.top, m_hwnd, nullptr, m_inst, nullptr);
        if (!p->hwnd) {
            m_editor->dockPanel(want.panel);
            continue;
        }
        const BOOL dark = !m_editor->lightTheme();
        DwmSetWindowAttribute(p->hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
        p->scale = scaleFor(GetDpiForWindow(p->hwnd));
        auto c = Canvas::createForWindow(p->hwnd, p->scale, output);  // moving pictures come straight from the card
        if (!c) {
            DestroyWindow(p->hwnd);
            paintFailure(c.error().message);
            m_editor->dockPanel(want.panel);
            continue;
        }
        p->canvas = std::move(c.value());
        (void)p->canvas->loadFonts(m_paths.fonts);
        const HWND made = p->hwnd;
        m_panels[want.panel] = std::move(p);
        if (m_panelsOff) EnableWindow(made, FALSE);
        m_editor->floatMoved(want.panel, float(r.left), float(r.top), float(r.right - r.left), float(r.bottom - r.top));
        ShowWindow(made, SW_SHOWNOACTIVATE);
    }
}

void AppShell::paintPanelWindow(PanelWindow& p) {
    RECT rc{};
    GetClientRect(p.hwnd, &rc);
    if (!p.canvas || rc.right <= 0 || rc.bottom <= 0) return;
    const float k = p.scale.factor();
    p.canvas->begin();
    const bool inside = m_painting.exchange(true);
    try {
        m_editor->paintFloating(*p.canvas, p.panel, float(rc.right) / k, float(rc.bottom) / k);
    } catch (const std::exception& e) {
        paintFailure(e.what());
    } catch (...) {
        paintFailure("an unknown exception");
    }
    m_painting = inside;
    if (!p.canvas->end())  // the graphics device was reset: start the window target again
        if (auto c = Canvas::createForWindow(p.hwnd, p.scale)) {
            p.canvas = std::move(c.value());
            (void)p.canvas->loadFonts(m_paths.fonts);
        }
}

LRESULT CALLBACK AppShell::panelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    PanelWindow* p = g_shell && g_shell->m_editor ? g_shell->panelWindow(h) : nullptr;
    if (!p) return DefWindowProcW(h, m, w, l);
    return guardedProc("panel window", m, [&] { return g_shell->handlePanel(*p, m, w, l); });
}

LRESULT AppShell::handlePanel(PanelWindow& p, UINT m, WPARAM w, LPARAM l) {
    const HWND h = p.hwnd;
    if (p.panel.starts_with(fd::Editor::kOutput)) {  // it is looked at, not worked in
        if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_MOUSELEAVE || m == WM_GETMINMAXINFO || m == WM_CLOSE) return DefWindowProcW(h, m == WM_CLOSE ? WM_NULL : m, w, l);
        if (m == WM_SETCURSOR) { SetCursor(LoadCursorW(nullptr, IDC_ARROW)); return TRUE; }
    }
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        paintPanelWindow(p);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        p.canvas->resize(LOWORD(l), HIWORD(l));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED: {
        p.scale = scaleFor(HIWORD(w));
        p.canvas->setScale(p.scale);
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO:
        if (m_editor) {
            const Rect least = m_editor->leastWindow(p.panel);
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {LONG(least.w * p.scale.factor()), LONG(least.h * p.scale.factor())};
        }
        return 0;
    case WM_EXITSIZEMOVE: {
        RECT r{};
        if (GetWindowRect(h, &r)) m_editor->floatMoved(p.panel, float(r.left), float(r.top), float(r.right - r.left), float(r.bottom - r.top));
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(m_cursor); return TRUE; }
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MOUSEMOVE: case WM_MOUSELEAVE:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        if (m_fileModal) {
            if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN)
                if (const HWND dh = m_fileDialogHwnd.load(std::memory_order_acquire); dh && IsWindow(dh)) SetForegroundWindow(dh);
            return 0;
        }
        pointer(h, m, w, l);
        return 0;
    case WM_KEYUP: case WM_SYSKEYUP: case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_CHAR: case WM_SYSCHAR:
        if (m_fileModal) return 0;
        if (takeKey(m, w, l)) return 0;
        break;
    case WM_CLOSE:  // back where it was; the timer takes the window away
        if (m_fileModal) return 0;
        m_editor->dockPanel(std::string(p.panel));
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

LRESULT AppShell::handle(UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(m_hwnd, &ps);
        if (frameStatsOn()) {
            const auto began = std::chrono::steady_clock::now();
            paintFrame();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
            ++g_frameStats.paints;
            g_frameStats.paintTotal += ms;
            g_frameStats.paintWorst = std::max(g_frameStats.paintWorst, ms);
            frameStatsReport();
        } else {
            paintFrame();
        }
        EndPaint(m_hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (m_canvas) m_canvas->resize(LOWORD(l), HIWORD(l));
        invalidate();
        return 0;
    case WM_DPICHANGED: {
        m_scale = scaleFor(HIWORD(w));
        if (m_canvas) m_canvas->setScale(m_scale);
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(m_hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(l);
        mm->ptMinTrackSize = {LONG(Size::minWindowWidth * f()), LONG(Size::minWindowHeight * f())};
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(m_cursor); return TRUE; }
        break;
    case WM_ACTIVATEAPP:
        if (m_editor) m_editor->setForeground(w != FALSE);
        break;
    case WM_TIMER:
        if (w == kFrontTimer) {
            KillTimer(m_hwnd, kFrontTimer);
            bringToFront(m_hwnd);
            return 0;
        }
        if (!m_scriptAfterPaint.empty()) {
            const std::string steps = m_scriptAfterPaint;
            m_scriptAfterPaint.clear();
            m_scriptRuns = true;
            m_checkError = m_editor->runCheckScript(steps);
            m_scriptRuns = false;
            if (!m_shot.empty()) {
                SetTimer(m_hwnd, kShotTimer, 800, nullptr);  // the picture is after the click
            } else {
                // No picture to take: the script was the job, so the program ends here with its answer.
                if (!m_checkError.empty()) std::fprintf(stderr, "script: %s\n", m_checkError.c_str());
                m_exitCode = m_checkError.empty() ? 0 : 2;
                endScriptedRun(m_exitCode);
            }
            return 0;
        }
        if (w == kShotTimer) {
            KillTimer(m_hwnd, kShotTimer);
            // A step that waits lets this timer through: the picture is of the end of the steps, which set it again.
            if (m_scriptRuns) return 0;
            if (!m_shotMenu.empty() && m_editor && !m_menuPressed) {
                // Press the control first: its menu opens inside its own modal loop, which keeps pumping this window's
                // timers, so a second timer takes the picture and closes the menu.
                m_menuPressed = true;
                SetTimer(m_hwnd, kShotMenuTimer, 400, nullptr);
                (void)m_editor->pressControl(utf8(m_shotMenu));
                return 0;
            }
            if (!seamVar(L"FILMDRAFT_ABOUT_SHOT").empty()) about();  // saves the dialog and returns
            const bool saved = boardShot(m_shot);
            // A menu is its own window with its own message loop: close it so the program can end after the picture.
            MenuSearch popup;
            EnumWindows(&findMenuWindow, reinterpret_cast<LPARAM>(&popup));
            if (popup.found) PostMessageW(popup.found, WM_KEYDOWN, VK_ESCAPE, 0);
            if (!m_checkError.empty()) {
                std::ofstream(std::filesystem::path(m_shot + L".error.txt")) << m_checkError << "\n";
            }
            m_exitCode = !saved ? 3 : m_checkError.empty() ? 0 : 2;
            DestroyWindow(m_hwnd);
            return 0;
        }
        if (m_paintAgain.exchange(false)) repaintAll();
        if (m_editor) matchPanels();
        g_beat.fetch_add(1, std::memory_order_relaxed);  // the watchdog's sign that the interface thread is alive
        // FILMDRAFT_CLICK: click a control once it has been laid out, so a picture can show what it opens. The click is
        // posted rather than sent, so the modal menu it opens runs its own loop while this timer keeps ticking.
        if (!m_clickTarget.empty() && !m_clicked && m_editor) {
            float cx = 0, cy = 0;
            if (m_editor->controlPoint(utf8(m_clickTarget), &cx, &cy)) {
                m_clicked = true;
                const float f = m_scale.factor();
                const LPARAM at = MAKELPARAM(int(cx * f), int(cy * f));
                // Down only. The button going down is what opens a menu, and it does so inside a modal loop of its
                // own: a matching up would arrive at the open menu and pick whatever row is under the pointer, which
                // closed the dropdown before the picture could be taken (seen in run 50498408828: the picture showed
                // the window with no menu open). The menu is closed with Escape after the shot instead.
                PostMessageW(m_hwnd, WM_MOUSEMOVE, 0, at);
                PostMessageW(m_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at);
            }
        }
        if (w == kShotMenuTimer) {
            KillTimer(m_hwnd, kShotMenuTimer);
            const bool saved = boardShot(m_shot);
            MenuSearch popup;
            EnumWindows(&findMenuWindow, reinterpret_cast<LPARAM>(&popup));
            if (popup.found) PostMessageW(popup.found, WM_KEYDOWN, VK_ESCAPE, 0);
            if (!m_checkError.empty()) std::ofstream(std::filesystem::path(m_shot + L".error.txt")) << m_checkError << "\n";
            m_exitCode = !saved ? 3 : m_checkError.empty() ? 0 : 2;
            DestroyWindow(m_hwnd);
            return 0;
        }
        if (m_editor && frameStatsOn()) {
            const auto began = std::chrono::steady_clock::now();
            m_editor->tick();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
            ++g_frameStats.ticks;
            g_frameStats.tickTotal += ms;
            g_frameStats.tickWorst = std::max(g_frameStats.tickWorst, ms);
            frameStatsReport();
        } else if (m_editor && std::chrono::steady_clock::now() - m_framed > std::chrono::milliseconds(12)) {
            m_editor->tick();
        }
        if (m_editor) m_frames.run(m_editor->inMotion());
        return 0;
    case kFrameMessage: {
        m_frames.taken();
        if (!m_editor) return 0;
        if (m_paintAgain.exchange(false)) repaintAll();
        m_editor->tick();
        UpdateWindow(m_hwnd);
        std::vector<HWND> own;  // a paint can close a panel's window
        for (const auto& [panel, p] : m_panels) own.push_back(p->hwnd);
        for (const HWND h : own)
            if (IsWindow(h)) UpdateWindow(h);
        m_framed = std::chrono::steady_clock::now();
        m_frames.run(m_editor && m_editor->inMotion());
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MOUSEMOVE: case WM_MOUSELEAVE:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        if (m_fileModal) {
            if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN)
                if (const HWND dh = m_fileDialogHwnd.load(std::memory_order_acquire); dh && IsWindow(dh)) SetForegroundWindow(dh);
            return 0;
        }
        pointer(m_hwnd, m, w, l);
        return 0;
    case WM_CAPTURECHANGED:
        return 0;
    case WM_KEYUP: case WM_SYSKEYUP: case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_CHAR: case WM_SYSCHAR:
        if (m_fileModal) return 0;
        if (takeKey(m, w, l)) return 0;
        break;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(w);
        if (m_fileModal) { DragFinish(drop); return 0; }
        POINT p{};
        DragQueryPoint(drop, &p);
        std::vector<std::string> paths;
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            wchar_t buf[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, buf, UINT(std::size(buf)))) paths.push_back(utf8(buf));
        }
        DragFinish(drop);
        m_editor->dropFiles(paths, p.x / f(), p.y / f());
        return 0;
    }
    case WM_COPYDATA: {
        // The program was started again: this one comes forward, with the project that was double-clicked.
        const auto* sent = reinterpret_cast<const COPYDATASTRUCT*>(l);
        if (!sent || sent->dwData != kOpenHere || sent->cbData > 65536 || sent->cbData % sizeof(wchar_t)) return FALSE;
        const std::wstring path(static_cast<const wchar_t*>(sent->lpData), sent->cbData / sizeof(wchar_t));
        ReplyMessage(TRUE);  // the other one need not wait for a question about unsaved changes
        if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
        bringToFront(m_hwnd);
        if (!path.empty() && !m_fileModal && IsWindowEnabled(m_hwnd)) {
            m_editor->openProject(utf8(path));
            invalidate();
        }
        return TRUE;
    }
    case kMsgPost: {
        std::unique_ptr<std::function<void()>> fn(reinterpret_cast<std::function<void()>*>(l));
        if (*fn) (*fn)();
        return 0;
    }
    case WM_CLOSE:
        if (m_fileModal) return 0;
        if (!m_editor->mayStopWork()) return 0;  // it comes back here by itself once the work has stopped
        if (!m_editor->canClose()) return 0;
        DestroyWindow(m_hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(m_hwnd, kTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(m_hwnd, m, w, l);
}
}  // namespace

// One program at a time: a second start hands its project to the first and ends, so there are never two main windows or
// two start screens. True when that is done. A first one that does not answer is not waited for for ever.
static bool handedOver(const std::wstring& path) {
    for (int tries = 0; tries < 240; ++tries) {  // the first may still be starting: up to a minute
        const HWND first = FindWindowW(L"FilmDraftPro2027", nullptr);
        if (first && IsWindowVisible(first)) {
            DWORD process = 0;
            GetWindowThreadProcessId(first, &process);
            AllowSetForegroundWindow(process);
            COPYDATASTRUCT send{};
            send.dwData = kOpenHere;
            send.cbData = DWORD(path.size() * sizeof(wchar_t));
            send.lpData = const_cast<wchar_t*>(path.data());
            DWORD_PTR answer = 0;
            return SendMessageTimeoutW(first, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&send), SMTO_ABORTIFHUNG, 5000, &answer) != 0 && answer != 0;
        }
        if (!first && !FindWindowW(start::kWindowClass, nullptr) && tries > 40) return false;  // it is closing, or stuck without a window
        Sleep(250);
    }
    return false;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // Crash reports (Draft Core diagnostics): a crash leaves a minidump and a readable report in
    // %LOCALAPPDATA%\FilmDraft Pro\Crashes (kept on this computer; the newest 10).
    (void)qd_crash_reports_enable((knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro\\Crashes").c_str(), "filmdraft", 10);
    // `--self-check-exports [folder]`: prove every export row this machine offers writes a file a reader opens, one
    // line per row into the same events log as everything else, then exit. No window, so CI can run it on Windows and
    // he can run it after a build: exit 0 when every row that was offered came out right, 1 when one did not.
    {
        const std::wstring whole = cmd ? cmd : L"";
        const std::wstring flag = L"--self-check-exports";
        const auto at = whole.find(flag);
        if (at != std::wstring::npos) {
            std::string folder;
            std::wstring rest = whole.substr(at + flag.size());
            const auto next = rest.find(L" --");
            if (next != std::wstring::npos) rest = rest.substr(0, next);
            while (!rest.empty() && (rest.front() == L' ' || rest.front() == L'"')) rest.erase(rest.begin());
            while (!rest.empty() && rest.back() == L'"') rest.pop_back();
            if (!rest.empty()) folder = utf8(rest);
            const std::string settings = knownFolder(FOLDERID_LocalAppData) + "\\FilmDraft Pro";
            if (folder.empty()) folder = settings + "\\export-self-check";
            // Through the engine's C API: this program links the engine as a DLL and sees only its C surface.
            const std::string text = qd_export_self_check_text(folder.c_str());
            int failed = 0;
            std::size_t at = 0;
            while (at <= text.size()) {
                const std::size_t end = text.find('\n', at);
                const std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
                if (!line.empty()) {
                    if (line.find(" FAILED ") != std::string::npos) ++failed;
                    fd::appendEventLine(settings, "Export self-check", line);
                    std::fprintf(stderr, "%s\n", line.c_str());
                }
                if (end == std::string::npos) break;
                at = end + 1;
            }
            CoUninitialize();
            return failed == 0 ? 0 : 1;
        }
    }
    std::wstring open = cmd ? cmd : L"";
    if (open.size() >= 2 && open.front() == L'"' && open.back() == L'"') open = open.substr(1, open.size() - 2);
    const bool driven = !seamVar(L"FILMDRAFT_SHOT").empty() || !seamVar(L"FILMDRAFT_SCRIPT").empty() || !seamVar(L"FILMDRAFT_SPLASH_SHOT").empty() ||
                        !seamVar(L"FILMDRAFT_ABOUT_SHOT").empty();
    const HANDLE only = driven ? nullptr : CreateMutexW(nullptr, FALSE, L"Local\\EffectDraft.FilmDraftPro2027");
    if (only && GetLastError() == ERROR_ALREADY_EXISTS && handedOver(open)) {
        CloseHandle(only);
        CoUninitialize();
        return 0;
    }
    std::thread types;
    if (!driven) types = std::thread(fd::showFileTypesInExplorer);
    int rc = 1;
    {
        AppShell shell;
        if (shell.init(inst, open)) rc = shell.run();
    }
    if (types.joinable()) types.join();
    if (only) CloseHandle(only);
    CoUninitialize();
    return rc;
}

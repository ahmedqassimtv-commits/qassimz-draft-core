// FotoDraft 2027 - the Windows program around the interface: the window, the pointer and pen, file dialogs, clipboard.
//
//   FotoDraft2027.exe [file]
// In a build with QD_UI_TEST_SEAMS, which the one people install is not:
//   FOTODRAFT_SCRIPT=steps.json   run the steps (Editor::script), then
//   FOTODRAFT_SHOT=out.png        save the window as a picture and end; the exit code is 0 only when both worked
//   FOTODRAFT_SIZE=1440x900       the window's inside, in design pixels
#include <windows.h>
#include <windowsx.h>

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"
#include "Opening.h"
#include "draftui/Assets.h"
#include "draftui/Canvas.h"

namespace {
using draftui::Canvas;
using draftui::Scale;

constexpr UINT_PTR kTimer = 1;

std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::string utf8(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring variable(const wchar_t* name) {
    wchar_t b[2048];
    const DWORD n = GetEnvironmentVariableW(name, b, static_cast<DWORD>(std::size(b)));
    return n > 0 && n < std::size(b) ? std::wstring(b, n) : std::wstring();
}
// The one door to what tests steer the program with. Without QD_UI_TEST_SEAMS it is shut, and every name reads as unset.
std::wstring seam([[maybe_unused]] const wchar_t* name) {
#if QD_UI_TEST_SEAMS
    return variable(name);
#else
    return {};
#endif
}
// Settings > Accessibility > Visual effects > Animation effects.
bool wantsMotion() {
    BOOL on = TRUE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0) || on;
}
// The settings of this person on this computer: %LOCALAPPDATA%\FotoDraft\settings.json.
std::string settingsFile() {
    PWSTR dir = nullptr;
    std::string s;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &dir))) s = utf8(dir) + "\\FotoDraft\\settings.json";
    CoTaskMemFree(dir);
    return s;
}

// A COM pointer that lets go by itself.
template <typename T>
class Com {
public:
    Com() = default;
    ~Com() { if (m_p) m_p->Release(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    T** put() { return &m_p; }
    T* operator->() const { return m_p; }
    T* get() const { return m_p; }

private:
    T* m_p = nullptr;
};

bool savePng(const std::vector<std::uint8_t>& bgra, int w, int h, const std::wstring& path) {
    Com<IWICImagingFactory> wic;
    Com<IWICBitmap> bitmap;
    Com<IWICStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) &&
           SUCCEEDED(wic->CreateBitmapFromMemory(static_cast<UINT>(w), static_cast<UINT>(h), GUID_WICPixelFormat32bppBGR, static_cast<UINT>(w) * 4, static_cast<UINT>(bgra.size()), const_cast<BYTE*>(bgra.data()), bitmap.put())) &&
           SUCCEEDED(wic->CreateStream(stream.put())) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) && SUCCEEDED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) &&
           SUCCEEDED(encoder->CreateNewFrame(frame.put(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h))) &&
           SUCCEEDED(frame->SetPixelFormat(&format)) && SUCCEEDED(frame->WriteSource(bitmap.get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

class Program final : public foto::Host {
public:
    bool init(HINSTANCE inst, const std::wstring& file);
    int run();
    void step();  // the time that passed, told to the editor

    void invalidate() override { if (m_window) InvalidateRect(m_window, nullptr, FALSE); }
    void setCursor(foto::Cursor c) override {
        using foto::Cursor;
        const wchar_t* id = c == Cursor::Hand || c == Cursor::Grab ? IDC_HAND : c == Cursor::Cross ? IDC_CROSS : c == Cursor::Move ? IDC_SIZEALL : c == Cursor::SizeWE ? IDC_SIZEWE : c == Cursor::SizeNS ? IDC_SIZENS
                          : c == Cursor::SizeNWSE ? IDC_SIZENWSE : c == Cursor::SizeNESW ? IDC_SIZENESW : c == Cursor::Text ? IDC_IBEAM : c == Cursor::No ? IDC_NO : IDC_ARROW;
        m_cursor = c == Cursor::None ? nullptr : LoadCursorW(nullptr, id);
        SetCursor(m_cursor);
    }
    void capture(bool on) override { if (on) SetCapture(m_window); else ReleaseCapture(); }
    void setTitle(const std::string& t) override { if (m_window) SetWindowTextW(m_window, wide(t).c_str()); }
    void reveal(const std::string& path) override {
        std::filesystem::path p(wide(path));
        const std::wstring args = L"/select,\"" + p.make_preferred().wstring() + L"\"";
        ShellExecuteW(m_window, nullptr, L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }
    std::string openFile() override {
        const COMDLG_FILTERSPEC kinds[] = {{L"Pictures", L"*.ftd;*.psd;*.psb;*.jpg;*.jpeg;*.png;*.webp;*.tif;*.tiff;*.bmp;*.gif;*.exr;*.heic;*.dng;*.cr2;*.nef;*.nrw;*.arw;*.rw2;*.orf;*.pef"}, {L"Files of cameras (raw)", L"*.dng;*.cr2;*.nef;*.nrw;*.arw;*.rw2;*.orf;*.pef"}, {L"FotoDraft", L"*.ftd"}, {L"Photoshop", L"*.psd;*.psb"}, {L"Every file", L"*.*"}};
        Com<IFileOpenDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(d.put())))) return {};
        d->SetFileTypes(static_cast<UINT>(std::size(kinds)), kinds);
        return SUCCEEDED(d->Show(m_window)) ? resultOf(d.get()) : std::string();
    }
    std::string openTable() override {
        const COMDLG_FILTERSPEC kinds[] = {{L"3D tables", L"*.cube"}, {L"Every file", L"*.*"}};
        Com<IFileOpenDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(d.put())))) return {};
        d->SetFileTypes(static_cast<UINT>(std::size(kinds)), kinds);
        return SUCCEEDED(d->Show(m_window)) ? resultOf(d.get()) : std::string();
    }
    std::string openBrushes() override {
        const COMDLG_FILTERSPEC kinds[] = {{L"Brushes", L"*.abr"}, {L"Every file", L"*.*"}};
        Com<IFileOpenDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(d.put())))) return {};
        d->SetFileTypes(static_cast<UINT>(std::size(kinds)), kinds);
        return SUCCEEDED(d->Show(m_window)) ? resultOf(d.get()) : std::string();
    }
    std::string openFolder() override {
        Com<IFileOpenDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(d.put())))) return {};
        d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        return SUCCEEDED(d->Show(m_window)) ? resultOf(d.get()) : std::string();
    }
    std::array<int, 4> place() override { RECT r{}; GetWindowRect(m_window, &r); return {static_cast<int>(r.left), static_cast<int>(r.top), static_cast<int>(r.right - r.left), static_cast<int>(r.bottom - r.top)}; }
    void front() override { if (m_window) SetForegroundWindow(m_window); }
    std::string saveFile(const std::string& name, const std::string& ext) override {
        struct Kind { const char* ext; const wchar_t *name, *pattern; };
        constexpr Kind all[] = {{"ftd", L"FotoDraft (.ftd)", L"*.ftd"}, {"psd", L"Photoshop (.psd)", L"*.psd"}, {"png", L"PNG", L"*.png"}, {"jpg", L"JPEG", L"*.jpg"}, {"webp", L"WebP", L"*.webp"}, {"tif", L"TIFF", L"*.tif"}, {"abr", L"Brushes (.abr)", L"*.abr"}};
        std::vector<COMDLG_FILTERSPEC> kinds;
        for (const Kind& k : all)
            if (k.ext == ext || (ext == "ftd" && std::strcmp(k.ext, "psd") == 0)) kinds.push_back({k.name, k.pattern});
        Com<IFileSaveDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(d.put())))) return {};
        d->SetFileTypes(static_cast<UINT>(kinds.size()), kinds.data());
        d->SetDefaultExtension(wide(ext).c_str());
        d->SetFileName(wide(name).c_str());
        return SUCCEEDED(d->Show(m_window)) ? resultOf(d.get()) : std::string();
    }
    int ask(const std::string& text, const std::vector<std::string>& answers) override {
        const std::wstring words = wide(text);
        // The answers are always "yes, no, cancel" in meaning, which a plain message box says in Windows' own language.
        const int got = MessageBoxW(m_window, words.c_str(), L"FotoDraft", (answers.size() == 3 ? MB_YESNOCANCEL : MB_OKCANCEL) | MB_ICONQUESTION);
        return got == IDYES || got == IDOK ? 0 : got == IDNO ? 1 : answers.size() == 3 ? 2 : 1;
    }
    void setClipboard(const foto::Pixels& p) override {
        // CF_DIBV5 keeps transparency for programs that read it; rows run from the bottom.
        const std::size_t bytes = static_cast<std::size_t>(p.width) * p.height * 4;
        const HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPV5HEADER) + bytes);
        if (!mem) return;
        if (auto* to = static_cast<std::uint8_t*>(GlobalLock(mem))) {
            BITMAPV5HEADER h{};
            h.bV5Size = sizeof h;
            h.bV5Width = p.width;
            h.bV5Height = p.height;
            h.bV5Planes = 1;
            h.bV5BitCount = 32;
            h.bV5Compression = BI_BITFIELDS;
            h.bV5SizeImage = static_cast<DWORD>(bytes);
            h.bV5RedMask = 0x00FF0000;
            h.bV5GreenMask = 0x0000FF00;
            h.bV5BlueMask = 0x000000FF;
            h.bV5AlphaMask = 0xFF000000;
            h.bV5CSType = LCS_sRGB;
            h.bV5Intent = LCS_GM_IMAGES;
            std::memcpy(to, &h, sizeof h);
            to += sizeof h;
            for (int y = p.height - 1; y >= 0; --y)
                for (int x = 0; x < p.width; ++x, to += 4) {
                    const std::uint8_t* s = p.rgba.data() + (static_cast<std::size_t>(y) * p.width + x) * 4;
                    to[0] = s[2]; to[1] = s[1]; to[2] = s[0]; to[3] = s[3];
                }
            GlobalUnlock(mem);
        }
        if (OpenClipboard(m_window)) {
            EmptyClipboard();
            if (!SetClipboardData(CF_DIBV5, mem)) GlobalFree(mem);
            CloseClipboard();
        } else {
            GlobalFree(mem);
        }
    }
    std::optional<foto::Pixels> clipboard() override {
        if (!OpenClipboard(m_window)) return std::nullopt;
        std::optional<foto::Pixels> out;
        if (const HANDLE mem = GetClipboardData(CF_DIBV5)) {
            const SIZE_T size = GlobalSize(mem);
            if (const auto* from = static_cast<const std::uint8_t*>(GlobalLock(mem))) {
                out = fromDib(from, size);
                GlobalUnlock(mem);
            }
        }
        CloseClipboard();
        return out;
    }
    void setWords(const std::string& s) override {
        const std::wstring w = wide(s);
        const HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
        if (!mem) return;
        if (void* to = GlobalLock(mem)) { std::memcpy(to, w.c_str(), (w.size() + 1) * sizeof(wchar_t)); GlobalUnlock(mem); }
        if (!OpenClipboard(m_window)) { GlobalFree(mem); return; }
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        CloseClipboard();
    }
    std::string words() override {
        if (!OpenClipboard(m_window)) return {};
        std::wstring w;
        if (const HANDLE mem = GetClipboardData(CF_UNICODETEXT)) {
            const std::size_t most = GlobalSize(mem) / sizeof(wchar_t);
            if (const auto* from = static_cast<const wchar_t*>(GlobalLock(mem))) { w.assign(from, wcsnlen(from, most)); GlobalUnlock(mem); }
        }
        CloseClipboard();
        if (w.empty()) return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<std::size_t>(std::max(0, n)), 0);
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }
    void quit() override { PostMessageW(m_window, WM_CLOSE, 0, 0); }
    int number() override { return static_cast<int>(GetCurrentProcessId()); }
    bool running(int id) override {
        const HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
        if (!p) return false;
        // A number is given again after its program ended: only this same program counts.
        wchar_t theirs[MAX_PATH * 2] = {}, mine[MAX_PATH * 2] = {};
        DWORD a = static_cast<DWORD>(std::size(theirs)), b = static_cast<DWORD>(std::size(mine));
        const bool alive = WaitForSingleObject(p, 0) == WAIT_TIMEOUT && QueryFullProcessImageNameW(p, 0, theirs, &a) && QueryFullProcessImageNameW(GetCurrentProcess(), 0, mine, &b) && _wcsicmp(theirs, mine) == 0;
        CloseHandle(p);
        return alive;
    }
    void setFullScreen(bool on) override {
        if (!m_window || !m_shot.empty() || on == m_full) return;
        m_full = on;
        const LONG_PTR style = GetWindowLongPtrW(m_window, GWL_STYLE);
        if (on) {
            GetWindowPlacement(m_window, &m_placement);
            MONITORINFO to{};
            to.cbSize = sizeof to;
            GetMonitorInfoW(MonitorFromWindow(m_window, MONITOR_DEFAULTTONEAREST), &to);
            SetWindowLongPtrW(m_window, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
            SetWindowPos(m_window, HWND_TOP, to.rcMonitor.left, to.rcMonitor.top, to.rcMonitor.right - to.rcMonitor.left, to.rcMonitor.bottom - to.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(m_window, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
            SetWindowPlacement(m_window, &m_placement);
            SetWindowPos(m_window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    }

private:
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT handle(UINT m, WPARAM w, LPARAM l);
    void paint();
    void shoot();
    void showOpening(HINSTANCE inst);
    void load(const char* status, float to, const std::function<bool()>& until);  // a frame, or frames until it is done
    void closeOpening();
    static LRESULT CALLBACK openingProc(HWND h, UINT m, WPARAM w, LPARAM l) { return m == WM_ERASEBKGND ? 1 : DefWindowProcW(h, m, w, l); }
    float f() const { return m_scale.factor(); }
    static unsigned mods() {
        return (GetKeyState(VK_SHIFT) < 0 ? foto::ModShift : 0u) | (GetKeyState(VK_CONTROL) < 0 ? foto::ModCtrl : 0u) | (GetKeyState(VK_MENU) < 0 ? foto::ModAlt : 0u);
    }
    foto::Mouse mouse(LPARAM l, int button = 0, bool twice = false) const {
        return {static_cast<float>(GET_X_LPARAM(l)) / f(), static_cast<float>(GET_Y_LPARAM(l)) / f(), mods(), button, twice, m_pressure, m_tilt, m_leaning, m_turn};
    }
    static std::string resultOf(IFileDialog* d) {
        Com<IShellItem> item;
        PWSTR path = nullptr;
        if (FAILED(d->GetResult(item.put())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
        const std::string s = utf8(path);
        CoTaskMemFree(path);
        return s;
    }
    static std::optional<foto::Pixels> fromDib(const std::uint8_t* p, SIZE_T size) {
        BITMAPINFOHEADER h{};
        if (size < sizeof h) return std::nullopt;
        std::memcpy(&h, p, sizeof h);
        const int width = h.biWidth, height = h.biHeight < 0 ? -h.biHeight : h.biHeight;
        if (width < 1 || height < 1 || width > 65536 || height > 65536 || (h.biBitCount != 32 && h.biBitCount != 24)) return std::nullopt;
        std::size_t at = h.biSize;
        if (h.biSize == sizeof(BITMAPINFOHEADER) && h.biCompression == BI_BITFIELDS) at += 12;
        const std::size_t bpp = h.biBitCount / 8u, row = (static_cast<std::size_t>(width) * bpp + 3) / 4 * 4;
        if (at > size || row * static_cast<std::size_t>(height) > size - at) return std::nullopt;
        foto::Pixels out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        bool anyAlpha = false;
        for (int y = 0; y < height; ++y) {
            const std::uint8_t* s = p + at + row * static_cast<std::size_t>(h.biHeight < 0 ? y : height - 1 - y);
            std::uint8_t* o = out.rgba.data() + static_cast<std::size_t>(y) * width * 4;
            for (int x = 0; x < width; ++x, s += bpp, o += 4) {
                o[0] = s[2]; o[1] = s[1]; o[2] = s[0];
                o[3] = bpp == 4 ? s[3] : std::uint8_t{255};
                anyAlpha = anyAlpha || o[3] != 0;
            }
        }
        if (!anyAlpha)  // many programs leave the fourth byte empty in a solid picture
            for (std::size_t i = 3; i < out.rgba.size(); i += 4) out.rgba[i] = 255;
        return out;
    }

    HWND m_window = nullptr;
    bool m_full = false;  // over the whole monitor
    WINDOWPLACEMENT m_placement{sizeof(WINDOWPLACEMENT)};  // where it was before
    std::unique_ptr<Canvas> m_canvas;
    std::unique_ptr<foto::Editor> m_editor;
    HWND m_first = nullptr;  // the opening screen, while the program loads
    std::unique_ptr<Canvas> m_firstCanvas;
    std::optional<opening::Opening> m_opening;
    std::chrono::steady_clock::time_point m_opened;
    float m_progress = 0;
    Scale m_scale;
    foto::Paths m_paths;
    HCURSOR m_cursor = LoadCursorW(nullptr, IDC_ARROW);
    std::wstring m_shot, m_script;
    int m_exit = 0, m_frames = 0;
    float m_pressure = 1, m_tilt = 0, m_leaning = 0, m_turn = 0;  // of the pen, where there is one
    bool m_tracking = false;
    std::chrono::steady_clock::time_point m_ticked = std::chrono::steady_clock::now();
};

Program* g_program = nullptr;

void sayError(const std::wstring& what) {
    std::fprintf(stderr, "FotoDraft: %s\n", utf8(what).c_str());
    // A run that takes a picture has nobody to press OK.
    if (seam(L"FOTODRAFT_SHOT").empty()) MessageBoxW(nullptr, what.c_str(), L"FotoDraft", MB_OK | MB_ICONERROR);
}

bool Program::init(HINSTANCE inst, const std::wstring& file) {
    g_program = this;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t exe[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    const std::filesystem::path dir = std::filesystem::path(std::wstring(exe, n)).parent_path();
    // A copy that was handed out carries all it reads sealed in one file; one that does not open is refused.
    if (const auto pack = dir / L"fotodraft.edpak"; std::filesystem::exists(pack))
        if (auto r = draftui::assets::mount(pack, dir); !r) { sayError(L"The program's interface file is damaged or was changed. Get FotoDraft again. " + wide(r.error().message)); return false; }
    m_paths = {utf8((dir / L"fonts").wstring()), utf8((dir / L"fotodraft" / L"icons").wstring()), utf8((dir / L"fotodraft" / L"interface.json").wstring()), utf8((dir / L"fotodraft" / L"logo.png").wstring()),
               utf8((dir / L"fotodraft" / L"mark.svg").wstring()), utf8((dir / L"fotodraft" / L"effectdraft-wordmark.svg").wstring()), {}, utf8((dir / L"tokens" / L"md_tokens.json").wstring())};
    m_shot = seam(L"FOTODRAFT_SHOT");
    m_script = seam(L"FOTODRAFT_SCRIPT");
    if (m_shot.empty()) m_paths.settings = settingsFile();  // a picture shows the program as it comes, not as it was left here
    if (m_shot.empty()) showOpening(inst);
    load("Loading the interface\u2026", 0.25f, {});
    m_editor = std::make_unique<foto::Editor>(*this, m_paths);
    if (std::string error; !m_editor->load(error)) { sayError(L"The interface could not be loaded: " + wide(error)); return false; }

    // Goes on beside everything else; until the card answers the processor draws. A picture for a test is the processor's.
    if (m_shot.empty() && m_editor->turnedOn("performance.card")) qd_gpu_prepare();

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = &Program::proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"FotoDraft2027";
    RegisterClassExW(&wc);
    m_editor->setMotion(wantsMotion());
    // The first look through every installed font is the longest wait there is, so it is done here and not at the first
    // text. It runs beside the screen, which keeps moving.
    if (m_first) {
        const auto fonts = std::async(std::launch::async, [] { (void)qd_fonts_json(); });
        load("Reading your fonts\u2026", 0.70f, [&] { return fonts.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    }
    load("Getting the tools ready\u2026", 0.85f, {});
    int w = 1440, h = 900;
    if (const std::wstring size = seam(L"FOTODRAFT_SIZE"); !size.empty()) (void)swscanf_s(size.c_str(), L"%dx%d", &w, &h);
    m_window = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"FotoDraft", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, w, h, nullptr, nullptr, inst, nullptr);
    if (!m_window) return false;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(m_window, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
    m_scale = Scale::fromDpi(GetDpiForWindow(m_window));
    RECT want{0, 0, static_cast<LONG>(std::lround(static_cast<float>(w) * f())), static_cast<LONG>(std::lround(static_cast<float>(h) * f()))};
    AdjustWindowRectExForDpi(&want, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_ACCEPTFILES, GetDpiForWindow(m_window));
    SetWindowPos(m_window, nullptr, 0, 0, want.right - want.left, want.bottom - want.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    auto canvas = Canvas::createForWindow(m_window, m_scale);
    if (!canvas) { sayError(wide(canvas.error().message)); return false; }
    m_canvas = std::move(canvas.value());
    if (auto r = m_canvas->loadFonts(m_paths.fonts); !r) std::fprintf(stderr, "FotoDraft: %s\n", r.error().message.c_str());
    RECT rc{};
    GetClientRect(m_window, &rc);
    m_canvas->resize(rc.right, rc.bottom);
    if (m_first) paint();  // reads the icons, so the window's own first frame is there at once
    if (!file.empty()) {
        load("Opening the picture\u2026", 0.95f, {});
        (void)m_editor->open(utf8(file));
    }
    // Long enough to be seen and not a flicker; who opened a picture is waiting for the picture.
    const double least = file.empty() ? 1.6 : 0;
    load("Ready", 1.0f, [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_opened).count() >= least; });
    ShowWindow(m_window, m_shot.empty() ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE);
    UpdateWindow(m_window);
    closeOpening();
    SetTimer(m_window, kTimer, 16, nullptr);
    return true;
}

// ---------------------------------------------------------------- the opening screen
void Program::showOpening(HINSTANCE inst) {
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = &Program::openingProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
    wc.lpszClassName = L"FotoDraft2027Opening";
    RegisterClassExW(&wc);
    // In the middle of the screen the pointer is on, at that screen's scale.
    POINT at{};
    GetCursorPos(&at);
    MONITORINFO on{};
    on.cbSize = sizeof on;
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY), &on);
    m_first = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, wc.lpszClassName, L"FotoDraft is opening", WS_POPUP, on.rcWork.left, on.rcWork.top, 720, 440, nullptr, nullptr, inst, nullptr);
    if (!m_first) return;  // the program opens without it
    const Scale s = Scale::fromDpi(GetDpiForWindow(m_first));
    const int w = static_cast<int>(std::lround(opening::Opening::kWidth * s.factor())), h = static_cast<int>(std::lround(opening::Opening::kHeight * s.factor()));
    SetWindowPos(m_first, nullptr, (on.rcWork.left + on.rcWork.right - w) / 2, (on.rcWork.top + on.rcWork.bottom - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    const int round = 2;  // DWMWCP_ROUND: smooth corners and a shadow; before Windows 11 they are cut
    if (FAILED(DwmSetWindowAttribute(m_first, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof round))) {
        const int across = static_cast<int>(2 * opening::Opening::kRadius * s.factor());
        SetWindowRgn(m_first, CreateRoundRectRgn(0, 0, w + 1, h + 1, across, across), FALSE);
    }
    SetLayeredWindowAttributes(m_first, 0, 0, LWA_ALPHA);
    auto canvas = Canvas::createForWindow(m_first, s);
    if (!canvas) { DestroyWindow(std::exchange(m_first, nullptr)); return; }
    m_firstCanvas = std::move(canvas.value());
    (void)m_firstCanvas->loadFonts(m_paths.fonts);
    m_firstCanvas->resize(w, h);
    m_opening.emplace(foto::openingLook(m_paths));
    m_opened = std::chrono::steady_clock::now();
    ShowWindow(m_first, SW_SHOWNOACTIVATE);
}

void Program::load(const char* status, float to, const std::function<bool()>& until) {
    if (!m_first) return;
    const bool still = !wantsMotion();
    for (;;) {
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_opened).count();
        m_progress += (to - m_progress) * (still ? 1.0f : 0.18f);  // runs up to the step it is at, never past it
        m_firstCanvas->begin();
        m_firstCanvas->clear(draftui::rgb(0x090C0E));
        m_opening->paint(*m_firstCanvas, 0, 0, t, status, m_progress, still);
        (void)m_firstCanvas->end();
        SetLayeredWindowAttributes(m_first, 0, static_cast<BYTE>(still ? 255 : std::min(255.0, t * 255 / 0.16)), LWA_ALPHA);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!until || until()) return;
        Sleep(8);
    }
}

void Program::closeOpening() {
    if (!m_first) return;
    if (wantsMotion())
        for (int a = 255; a > 0; a -= 28) {  // off the window that is already there
            SetLayeredWindowAttributes(m_first, 0, static_cast<BYTE>(a), LWA_ALPHA);
            Sleep(14);
        }
    m_opening.reset();
    m_firstCanvas.reset();
    DestroyWindow(std::exchange(m_first, nullptr));
    SetForegroundWindow(m_window);
}

int Program::run() {
    MSG msg;
    for (;;) {
        // While something moves: one step and one picture for every refresh of the screen, 60 or 120 or 144 of them a
        // second. Else the program sleeps until it is told something.
        if (m_editor->moving() && m_shot.empty() && !IsIconic(m_window)) {
            if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                step();
                UpdateWindow(m_window);
                if (FAILED(DwmFlush())) Sleep(7);
                continue;
            }
            if (msg.message == WM_QUIT) break;
        } else if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return m_exit;
}

void Program::step() {
    const auto now = std::chrono::steady_clock::now();
    m_editor->tick(std::chrono::duration<double, std::milli>(now - std::exchange(m_ticked, now)).count());
}

void Program::paint() {
    if (!m_canvas || !m_editor) return;
    RECT rc{};
    GetClientRect(m_window, &rc);
    if (rc.right < 1 || rc.bottom < 1) return;
    m_canvas->begin();
    m_editor->paint(*m_canvas, static_cast<float>(rc.right) / f(), static_cast<float>(rc.bottom) / f());
    if (!m_canvas->end()) {  // the graphics device was reset: start the window's target again
        if (auto c = Canvas::createForWindow(m_window, m_scale)) {
            m_canvas = std::move(c.value());
            (void)m_canvas->loadFonts(m_paths.fonts);
        }
        invalidate();
    }
    ++m_frames;
}

// The picture is drawn into a bitmap of its own, so it holds the interface and nothing of the desktop around it.
void Program::shoot() {
    RECT rc{};
    GetClientRect(m_window, &rc);
    int w = rc.right, h = rc.bottom;
    // The size that was asked for, also where the desktop is too small to hold such a window.
    if (int dw = 0, dh = 0; swscanf_s(seam(L"FOTODRAFT_SIZE").c_str(), L"%dx%d", &dw, &dh) == 2 && dw >= 640 && dh >= 400 && dw <= 8192 && dh <= 8192) {
        w = static_cast<int>(std::lround(static_cast<float>(dw) * f()));
        h = static_cast<int>(std::lround(static_cast<float>(dh) * f()));
    }
    auto canvas = Canvas::create(w, h, m_scale);
    if (!canvas) { sayError(wide(canvas.error().message)); m_exit = 3; return; }
    Canvas& c = *canvas.value();
    (void)c.loadFonts(m_paths.fonts);
    const auto frame = [&] {
        c.begin();
        m_editor->paint(c, static_cast<float>(w) / f(), static_cast<float>(h) / f());
        return c.end().ok();
    };
    (void)frame();
    if (!m_script.empty()) {
        std::ifstream in(std::filesystem::path(m_script), std::ios::binary);
        auto steps = qd::Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
        m_editor->trace(true);
        c.begin();  // the steps draw between one click and the next
        const std::string wrong = steps ? m_editor->script(*steps) : "the script cannot be read: " + steps.error().message;
        (void)c.end();
        if (!wrong.empty()) { std::fprintf(stderr, "FotoDraft: %s\n", wrong.c_str()); m_exit = 2; }
    }
    if (!frame() || !frame()) m_exit = 3;
    std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const draftui::Color k = c.pixel(x, y);
            std::uint8_t* o = px.data() + (static_cast<std::size_t>(y) * w + x) * 4;
            o[0] = k.b(); o[1] = k.g(); o[2] = k.r(); o[3] = 255;
        }
    if (!savePng(px, w, h, m_shot)) m_exit = 3;
}

LRESULT CALLBACK Program::proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (!g_program || g_program->m_window != h) return DefWindowProcW(h, m, w, l);
    // An exception must not reach Windows: it would end the program without a word and with the picture unsaved.
    try {
        return g_program->handle(m, w, l);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FotoDraft: message %u: %s\n", m, e.what());
    } catch (...) {
        std::fprintf(stderr, "FotoDraft: message %u: an unknown exception\n", m);
    }
    if (m == WM_PAINT) ValidateRect(h, nullptr);
    return 0;
}

LRESULT Program::handle(UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(m_window, &ps);
        paint();
        EndPaint(m_window, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (m_canvas && LOWORD(l) && HIWORD(l)) m_canvas->resize(LOWORD(l), HIWORD(l));
        invalidate();
        return 0;
    case WM_DPICHANGED: {
        m_scale = Scale::fromDpi(HIWORD(w));
        if (m_canvas) m_canvas->setScale(m_scale);
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(m_window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        RECT r{0, 0, static_cast<LONG>(1024 * f()), static_cast<LONG>(640 * f())};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_ACCEPTFILES, GetDpiForWindow(m_window));
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(m_cursor); return TRUE; }
        break;
    case WM_TIMER:
        if (!m_shot.empty()) {
            if (m_frames < 1) return 0;
            KillTimer(m_window, kTimer);
            shoot();
            DestroyWindow(m_window);
            return 0;
        }
        step();
        return 0;
    case WM_SETTINGCHANGE:
        m_editor->setMotion(wantsMotion());
        break;
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
        // The pen's pressure; the message then goes on and becomes the ordinary mouse message the tools read.
        m_pressure = 1;
        m_tilt = m_leaning = m_turn = 0;
        if (POINTER_PEN_INFO pen{}; GetPointerPenInfo(GET_POINTERID_WPARAM(w), &pen)) {
            if (pen.penMask & PEN_MASK_PRESSURE) m_pressure = static_cast<float>(pen.pressure) / 1024;
            if (pen.penMask & (PEN_MASK_TILT_X | PEN_MASK_TILT_Y)) {
                const float across = static_cast<float>(pen.tiltX) / 90, down = static_cast<float>(pen.tiltY) / 90;
                m_tilt = std::min(1.0f, std::hypot(across, down));
                m_leaning = std::atan2(-down, across) * 57.29578f;
            }
            if (pen.penMask & PEN_MASK_ROTATION) m_turn = -static_cast<float>(pen.rotation);  // Windows counts with the clock
        }
        break;
    case WM_POINTERUP: m_pressure = 1; m_tilt = m_leaning = m_turn = 0; break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: SetFocus(m_window); m_editor->mouseDown(mouse(l, 0, m == WM_LBUTTONDBLCLK)); return 0;
    case WM_RBUTTONDOWN: SetFocus(m_window); m_editor->mouseDown(mouse(l, 1)); return 0;
    case WM_MBUTTONDOWN: SetFocus(m_window); m_editor->mouseDown(mouse(l, 2)); return 0;
    case WM_LBUTTONUP: m_editor->mouseUp(mouse(l, 0)); return 0;
    case WM_RBUTTONUP: m_editor->mouseUp(mouse(l, 1)); return 0;
    case WM_MBUTTONUP: m_editor->mouseUp(mouse(l, 2)); return 0;
    case WM_MOUSEMOVE:
        if (!m_tracking) {
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, m_window, 0};
            m_tracking = TrackMouseEvent(&t) != FALSE;
        }
        m_editor->mouseMove(mouse(l), (w & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) != 0);
        return 0;
    case WM_MOUSELEAVE:
        m_tracking = false;
        m_editor->mouseLeave();
        return 0;
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(m_window, &p);
        m_editor->wheel(static_cast<float>(p.x) / f(), static_cast<float>(p.y) / f(), static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA, mods());
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (m_editor->key(static_cast<int>(w), mods())) return 0;
        break;
    case WM_KEYUP: m_editor->keyUp(static_cast<int>(w)); return 0;
    case WM_CHAR: {
        static wchar_t high = 0;  // a character outside the first plane arrives as two messages
        const auto ch = static_cast<wchar_t>(w);
        if (ch >= 0xD800 && ch <= 0xDBFF) { high = ch; return 0; }
        std::uint32_t c = ch;
        if (ch >= 0xDC00 && ch <= 0xDFFF && high) c = 0x10000 + ((static_cast<std::uint32_t>(high) - 0xD800) << 10) + (static_cast<std::uint32_t>(ch) - 0xDC00);
        high = 0;
        m_editor->character(c);
        return 0;
    }
    case WM_SYSCHAR: return 0;  // no beep for the Alt combinations the interface uses
    case WM_DROPFILES: {
        const HDROP drop = reinterpret_cast<HDROP>(w);
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::string> paths;
        for (UINT i = 0; i < n; ++i) {
            wchar_t path[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, path, static_cast<UINT>(std::size(path)))) paths.push_back(utf8(path));
        }
        POINT at{};
        DragQueryPoint(drop, &at);
        DragFinish(drop);
        SetForegroundWindow(m_window);  // Enter and Escape then reach the picture that was put down
        m_editor->drop(paths, static_cast<float>(at.x) / f(), static_cast<float>(at.y) / f());
        return 0;
    }
    case WM_CLOSE:
        if (m_editor->canClose()) DestroyWindow(m_window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(m_window, m, w, l);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int n = 0;
    std::wstring file;
    if (LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &n)) {
        if (n > 1) file = args[1];
        LocalFree(args);
    }
    int code = 1;
    {
        Program p;
        if (p.init(inst, file)) code = p.run();
    }
    CoUninitialize();
    return code;
}

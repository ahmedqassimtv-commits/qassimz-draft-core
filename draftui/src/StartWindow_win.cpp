// DraftUI - the start-up window (StartWindow.h).
#include "draftui/StartWindow.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace start {
using draftui::Canvas;
using draftui::Scale;
using Clock = std::chrono::steady_clock;

namespace {
constexpr double kCome = 0.16, kGo = 0.20, kPatience = 5;

LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* gaveUp = reinterpret_cast<std::atomic<bool>*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_ERASEBKGND) return 1;
    if ((m == WM_CLOSE || (m == WM_KEYDOWN && w == VK_ESCAPE)) && gaveUp) {
        gaveUp->store(true);
        return 0;
    }
    if (m == WM_PAINT) {  // it is drawn by its own clock
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);  // this and not ValidateRect: it also takes back a paint that was asked for with nothing to paint
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
}  // namespace

Window::Window(Look look, const Progress& progress) : m_state(std::make_shared<State>()) {
    m_state->look = std::move(look);
    m_state->progress = &progress;
    m_thread = std::thread([state = m_state] {
        run(*state);
        state->over = true;
    });
}

Window::~Window() { (void)close(false); }

std::string Window::close(bool softly) {
    if (!m_thread.joinable()) return {};
    m_state->softly = softly;
    m_state->close = true;
    const auto asked = Clock::now();
    const HANDLE thread = reinterpret_cast<HANDLE>(m_thread.native_handle());
    for (;;) {
        const DWORD w = MsgWaitForMultipleObjects(1, &thread, FALSE, 50, QS_SENDMESSAGE);
        if (w == WAIT_OBJECT_0) break;
        MSG msg;  // looking is enough for what was sent to be answered; nothing that was posted is taken
        (void)PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | (QS_SENDMESSAGE << 16));
        if (std::chrono::duration<double>(Clock::now() - asked).count() < kGo + kPatience) continue;
        if (const HWND hwnd = static_cast<HWND>(m_state->hwnd.load())) ShowWindowAsync(hwnd, SW_HIDE);
        m_thread.detach();
        return std::string("the start screen did not close; it was ") + m_state->doing.load() + " (message " + std::to_string(m_state->message.load()) + ")";
    }
    m_thread.join();
    return {};
}

void Window::run(State& s) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = &proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
    wc.hIcon = static_cast<HICON>(s.look.icon);
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);
    POINT at{};
    GetCursorPos(&at);
    const HMONITOR screen = MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY);
    UINT dx = 96, dy = 96;
    using DpiOf = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (const HMODULE lib = LoadLibraryW(L"shcore.dll"))
        if (const auto fn = reinterpret_cast<DpiOf>(reinterpret_cast<void*>(GetProcAddress(lib, "GetDpiForMonitor")))) fn(screen, 0, &dx, &dy);
    const Scale scale = Scale::fromDpi(dx);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(screen, &mi);
    const int w = int(std::lround(s.look.width * scale.factor())), h = int(std::lround(s.look.height * scale.factor()));
    const HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_APPWINDOW, kWindowClass, s.look.title.c_str(), WS_POPUP, (mi.rcWork.left + mi.rcWork.right - w) / 2,
                                      (mi.rcWork.top + mi.rcWork.bottom - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
    std::unique_ptr<Canvas> canvas;
    if (hwnd) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&s.givenUp));
        const int round = int(std::lround(2 * s.look.radius * scale.factor()));
        SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, w + 1, h + 1, round, round), FALSE);
        SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
        if (auto c = Canvas::createForWindow(hwnd, scale)) {
            canvas = std::move(c.value());
            (void)canvas->loadFonts(s.look.fonts);
        }
    }
    if (canvas) {  // without a picture there is no window: the program starts all the same
        const auto opened = Clock::now();
        Clock::time_point closing{}, quit{};
        double shown = 0;
        bool visible = false;
        const auto since = [](Clock::time_point from) { return std::chrono::duration<double>(Clock::now() - from).count(); };
        for (;;) {
            s.doing = "answering its messages";
            // A few at a time: one that always comes back must not keep the window from its picture, or from closing.
            int left = 32;
            for (MSG msg; left-- > 0 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE);) {
                s.message = msg.message;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            BOOL moving = TRUE;
            SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moving, 0);
            const Progress::Now now = s.progress->now();
            shown = moving ? shown + (now.done - shown) * 0.22 : now.done;  // the bar goes to where the work is, it does not jump
            if (std::fabs(now.done - shown) < 0.002) shown = now.done;
            s.doing = "drawing";
            try {
                s.look.paint(*canvas, now, shown, since(opened), !moving);
            } catch (const std::exception&) {  // a picture that cannot be drawn does not stop the program from starting
            }
            s.doing = "coming up";
            if (!visible) {
                visible = true;
                ShowWindow(hwnd, SW_SHOW);
                s.hwnd = hwnd;
            }
            double alpha = moving ? std::min(1.0, since(opened) / kCome) : 1;
            if (s.close) {
                if (closing == Clock::time_point{}) closing = Clock::now();
                if (!s.softly || !moving || since(closing) >= kGo) break;
                alpha *= 1 - since(closing) / kGo;
            }
            SetLayeredWindowAttributes(hwnd, 0, BYTE(std::lround(255 * alpha)), LWA_ALPHA);
            if (s.givenUp) {
                if (quit == Clock::time_point{}) {
                    quit = Clock::now();
                    ShowWindow(hwnd, SW_HIDE);
                }
                if (since(quit) > kPatience) std::_Exit(0);  // what is loading does not come back; nothing of the person's is open yet
            }
            s.doing = "waiting for its next picture";
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
        }
    }
    s.hwnd = nullptr;
    s.doing = "letting go of its picture";
    canvas.reset();
    s.doing = "taking its window away";
    if (hwnd) DestroyWindow(hwnd);
    s.doing = "leaving";
    if (SUCCEEDED(com)) CoUninitialize();
}

}  // namespace start

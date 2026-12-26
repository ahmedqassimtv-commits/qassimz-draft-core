// DraftUI - menus as popup windows (Windows): drawn by the Canvas exactly as the boards, run in a modal loop like
// TrackPopupMenu (pointer, keyboard, submenus, sliding along the menu bar), never taking the focus from the program.
#include <windows.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include "draftui/Menu.h"
#include "draftui/Motion.h"

namespace draftui {
namespace {

constexpr wchar_t kClass[] = L"DraftUIMenu";

struct Level {
    HWND hwnd = nullptr;
    std::unique_ptr<Canvas> canvas;
    const std::vector<MenuItem>* items = nullptr;
    MenuLayout layout;
    int hover = -1;
    float scale = 1;
    RECT screen{};
    // A menu comes in as every overlay does; one that opened from another menu stays in its place meanwhile.
    std::chrono::steady_clock::time_point opened{};
    float rise = 0;
    bool moving = false;
};

// Shows the level as far as it has come; false once it is all there.
bool come(const Level& lv) {
    const float t = along(design::easeInOut, progress(lv.opened, motion::overlayMs));
    SetLayeredWindowAttributes(lv.hwnd, 0, BYTE(std::lround(255.0f * t)), LWA_ALPHA);
    SetWindowPos(lv.hwnd, nullptr, lv.screen.left, lv.screen.top - int(std::lround((1.0f - t) * lv.rise * lv.scale)), 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    return t < 1.0f;
}

struct Run {
    const PopupOptions* opt = nullptr;
    std::vector<std::unique_ptr<Level>> levels;
};

void paint(Level& lv, const PopupOptions& opt) {
    if (!lv.canvas) return;
    lv.canvas->begin();
    lv.canvas->clear(opt.colors ? opt.colors(MenuStyle::fill) : MenuStyle::fill);
    drawMenu(*lv.canvas, 0, 0, *lv.items, lv.layout, lv.hover, opt.colors, opt.iconsDir);
    (void)lv.canvas->end();
}

std::function<void(const std::string&)> g_report;

// One line per distinct failure: a menu that throws on every paint would otherwise fill the log with one sentence.
void reportOnce(UINT m, const char* what) {
    static std::vector<std::pair<UINT, std::string>> seen;
    const std::pair<UINT, std::string> key{m, what ? what : ""};
    if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
    seen.push_back(key);
    if (!g_report) return;
    char number[16];
    std::snprintf(number, sizeof number, "0x%04X", unsigned(m));
    g_report(std::string("Menu window procedure failed: message ") + number + " (" + std::to_string(unsigned(m)) +
             "): " + (what ? what : "unknown exception"));
}

LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    // A throw must not cross into Windows: it ends the process with 0xC000041D - what the picture runs were dying of -
    // and leaves nothing but an exit code. Everything is caught here, said once in the event log with the message that
    // threw and the exception's own words, and answered as "nothing happened" so the menu stays alive.
    try {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        auto* run = reinterpret_cast<Run*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (run)
            for (auto& lv : run->levels)
                if (lv->hwnd == h) paint(*lv, *run->opt);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, m, w, l);
    } catch (const std::exception& e) {
        reportOnce(m, e.what());
        return 0;
    } catch (...) {
        reportOnce(m, "an exception with no words");
        return 0;
    }
}

void registerClass() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{sizeof wc};
    // No shadow of Windows' own: it stands there whole while the menu is still coming in, and that is a flash.
    wc.lpfnWndProc = &proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    done = true;
}

// Opens a level at screen (x, y) (device px); for a submenu `flipX` is the parent's left edge, where it goes when
// there is no room on the right.
bool open(Run& run, const std::vector<MenuItem>& items, int x, int y, int flipX) {
    auto lv = std::make_unique<Level>();
    lv->items = &items;
    lv->hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, kClass, L"", WS_POPUP, x, y, 1, 1,
                               static_cast<HWND>(run.opt->owner), nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!lv->hwnd) return false;
    SetWindowLongPtrW(lv->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&run));
    const HMONITOR mon = MonitorFromPoint({x, y}, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    const Scale scale = run.opt->scale > 0 ? Scale(run.opt->scale) : Scale::fromDpi(GetDpiForWindow(lv->hwnd));
    lv->scale = scale.factor();
    auto c = Canvas::createForWindow(lv->hwnd, scale);
    if (!c) {
        DestroyWindow(lv->hwnd);
        return false;
    }
    lv->canvas = std::move(c.value());
    (void)lv->canvas->loadFonts(run.opt->fontsDir);
    lv->layout = layoutMenu(*lv->canvas, items, 0, float(mi.rcWork.bottom - mi.rcWork.top) / lv->scale);
    const int w = int(std::lround(lv->layout.width * lv->scale)), h = int(std::lround(lv->layout.height * lv->scale));
    if (run.levels.empty() && run.opt->toTheLeft) x -= w;
    if (x + w > mi.rcWork.right) x = flipX >= 0 ? flipX - w : mi.rcWork.right - w;
    if (y + h > mi.rcWork.bottom) y = std::max(mi.rcWork.top, mi.rcWork.bottom - h);
    x = std::max<int>(x, mi.rcWork.left);
    // Windows 11 rounds the window itself; elsewhere a rounded region.
    const DWORD corner = 2;  // DWMWCP_ROUND, 8 px
    if (FAILED(DwmSetWindowAttribute(lv->hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof corner))) {
        const int r = int(std::lround(2 * MenuStyle::radius * lv->scale));
        SetWindowRgn(lv->hwnd, CreateRoundRectRgn(0, 0, w + 1, h + 1, r, r), FALSE);
    }
    SetWindowPos(lv->hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    lv->canvas->resize(w, h);
    lv->screen = {x, y, x + w, y + h};
    lv->opened = std::chrono::steady_clock::now();
    lv->rise = run.levels.empty() ? motion::overlayRise : 0.0f;
    lv->moving = come(*lv);
    ShowWindow(lv->hwnd, SW_SHOWNOACTIVATE);
    paint(*lv, *run.opt);
    lv->opened = std::chrono::steady_clock::now();  // it comes in from when it has something to show
    run.levels.push_back(std::move(lv));
    return true;
}

void closeFrom(Run& run, std::size_t depth) {
    while (run.levels.size() > depth) {
        DestroyWindow(run.levels.back()->hwnd);
        run.levels.pop_back();
    }
}

int levelAt(const Run& run, POINT pt) {
    for (int i = int(run.levels.size()) - 1; i >= 0; --i)
        if (PtInRect(&run.levels[std::size_t(i)]->screen, pt)) return i;
    return -1;
}

int rowAt(const Level& lv, POINT pt) {
    return menuRowAt(lv.layout, *lv.items, float(pt.y - lv.screen.top) / lv.scale);
}

void openSub(Run& run, std::size_t depth) {
    Level& lv = *run.levels[depth];
    closeFrom(run, depth + 1);
    if (lv.hover < 0) return;
    const MenuItem& it = (*lv.items)[std::size_t(lv.hover)];
    if (!it.submenu || it.items.empty() || !it.enabled) return;
    const int y = lv.screen.top + int(std::lround((lv.layout.rowTop[std::size_t(lv.hover)] - MenuStyle::pad) * lv.scale));
    open(run, it.items, lv.screen.right - 2, y, lv.screen.left + 2);
}

int step(const std::vector<MenuItem>& items, int from, int dir) {
    const int n = int(items.size());
    for (int k = 1; k <= n; ++k) {
        const int i = ((from < 0 ? (dir > 0 ? -1 : 0) : from) + dir * k + n * 4) % n;
        if (!items[std::size_t(i)].separator && items[std::size_t(i)].enabled) return i;
    }
    return -1;
}

std::string chosen(const MenuItem& it) { return it.command.empty() ? it.label : it.command; }

}  // namespace

void setMenuErrorReporter(std::function<void(const std::string&)> reporter) { g_report = std::move(reporter); }

std::string popupMenu(const std::vector<MenuItem>& items, int screenX, int screenY, const PopupOptions& options) {
    registerClass();
    Run run;
    run.opt = &options;
    if (!open(run, items, screenX, screenY, -1)) return {};
    SetCapture(run.levels[0]->hwnd);
    std::string result;
    bool done = false;
    MSG msg;
    // The press that opened this menu is still down when the loop starts, so its release arrives here. A release over a
    // row used to be read as a choice, and the menu therefore closed the instant it appeared, on whatever row happened
    // to be under the pointer - the owner's "it closes by itself before I can pick anything". A release now chooses a
    // row only when the press being released began inside the menu.
    bool pressedInside = false;
    while (!done) {
        // The end of the program comes out of GetMessage as a 0, and only once: taken here and not handed on, the
        // program's own loop waits for it for ever (the window closed while its menu was open).
        // While a menu is coming in it takes a step with every picture the screen shows, and what is asked meanwhile is
        // answered in between.
        const bool moving = std::ranges::any_of(run.levels, [](const auto& lv) { return lv->moving; });
        if (moving && !PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE)) {
            for (auto& lv : run.levels)
                if (lv->moving) lv->moving = come(*lv);
            if (FAILED(DwmFlush())) Sleep(8);
            continue;
        }
        if (const BOOL got = GetMessageW(&msg, nullptr, 0, 0); got <= 0) {
            if (got == 0) PostQuitMessage(int(msg.wParam));
            break;
        }
        POINT pt{};
        GetCursorPos(&pt);
        switch (msg.message) {
        case WM_MOUSEMOVE: {
            const int li = levelAt(run, pt);
            if (li >= 0) {
                Level& lv = *run.levels[std::size_t(li)];
                const int r = rowAt(lv, pt);
                if (r != lv.hover) {
                    lv.hover = r;
                    paint(lv, options);
                    openSub(run, std::size_t(li));
                }
            } else if (options.barSwitch) {
                const int bar = options.barSwitch(pt.x, pt.y);
                if (bar >= 0) {
                    result = "\x01" + std::to_string(bar);
                    done = true;
                }
            }
            continue;
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
        case WM_NCLBUTTONDOWN: case WM_NCRBUTTONDOWN:
            if (levelAt(run, pt) < 0) done = true;  // outside: closes, nothing chosen (on the bar title too)
            else pressedInside = true;              // a press of the menu's own, whose release may choose a row
            continue;
        case WM_LBUTTONUP: case WM_RBUTTONUP: {
            const bool chose = pressedInside;
            pressedInside = false;
            if (!chose) continue;  // the release of the press that opened the menu: not a choice
            const int li = levelAt(run, pt);
            if (li < 0) continue;
            Level& lv = *run.levels[std::size_t(li)];
            const int r = rowAt(lv, pt);
            if (r < 0) continue;
            const MenuItem& it = (*lv.items)[std::size_t(r)];
            if (!it.enabled || it.submenu) continue;
            result = chosen(it);
            done = true;
            continue;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {
            Level& lv = *run.levels.back();
            switch (msg.wParam) {
            case VK_ESCAPE:
                if (run.levels.size() > 1) closeFrom(run, run.levels.size() - 1);
                else done = true;
                break;
            case VK_DOWN: case VK_UP:
                lv.hover = step(*lv.items, lv.hover, msg.wParam == VK_DOWN ? 1 : -1);
                paint(lv, options);
                closeFrom(run, run.levels.size());
                break;
            case VK_RIGHT:
                if (lv.hover >= 0 && (*lv.items)[std::size_t(lv.hover)].submenu && !(*lv.items)[std::size_t(lv.hover)].items.empty()) {
                    openSub(run, run.levels.size() - 1);
                    Level& sub = *run.levels.back();
                    sub.hover = step(*sub.items, -1, 1);
                    paint(sub, options);
                } else {
                    result = "\x02+1";  // the next menu of the bar
                    done = true;
                }
                break;
            case VK_LEFT:
                if (run.levels.size() > 1) closeFrom(run, run.levels.size() - 1);
                else {
                    result = "\x02-1";
                    done = true;
                }
                break;
            case VK_RETURN: case VK_SPACE:
                if (lv.hover >= 0) {
                    const MenuItem& it = (*lv.items)[std::size_t(lv.hover)];
                    if (it.submenu) {
                        openSub(run, run.levels.size() - 1);
                    } else if (it.enabled) {
                        result = chosen(it);
                        done = true;
                    }
                }
                break;
            case VK_MENU: case VK_F10: done = true; break;
            }
            continue;
        }
        case WM_KEYUP: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR: continue;
        }
        if (msg.message == WM_ACTIVATEAPP || msg.message == WM_CANCELMODE) done = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ReleaseCapture();
    closeFrom(run, 0);
    return result;
}

}  // namespace draftui

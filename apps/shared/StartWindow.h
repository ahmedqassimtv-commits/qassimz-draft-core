#pragma once
// The start-up window (Windows): it stands on a thread of its own, so it is there at once and never stops, whatever the
// program is loading. It is shown when its first picture is drawn, comes and goes softly, and closes when it is told to.
// Escape or Alt+F4 on it gives the start up: `givenUp()` is asked between two stages, and a stage that does not end
// within a few seconds of it is not waited for.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "StartProgress.h"
#include "draftui/Canvas.h"

namespace start {

inline constexpr wchar_t kWindowClass[] = L"EffectDraftStartWindow";

class Window {
public:
    using Paint = std::function<void(draftui::Canvas&, const Progress::Now&, double shown, double seconds, bool still)>;
    struct Look {
        std::wstring title;
        float width = 720, height = 440, radius = 10;
        std::string fonts;
        void* icon = nullptr;  // HICON
        Paint paint;
    };
    Window(Look look, const Progress& progress);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void* handle() const { return m_hwnd.load(); }  // HWND, null until it stands
    bool givenUp() const { return m_givenUp.load(); }
    void close(bool softly);  // returns when it is gone

private:
    struct Impl;
    void run();
    Look m_look;
    const Progress& m_progress;
    std::atomic<void*> m_hwnd{nullptr};
    std::atomic<bool> m_close{false}, m_softly{true}, m_givenUp{false};
    std::thread m_thread;
};

}  // namespace start

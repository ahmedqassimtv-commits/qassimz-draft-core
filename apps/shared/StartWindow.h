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

    void* handle() const { return m_state->hwnd.load(); }  // HWND, null until it stands
    bool givenUp() const { return m_state->givenUp.load(); }
    // Returns when it is gone, answering what other windows send this thread meanwhile: a window that goes away hands the
    // front to the next one, and that one is this thread's. A screen that will not go within a few seconds is hidden
    // and left behind - the program opens all the same - and what it was doing is returned; empty when all went well.
    std::string close(bool softly);

private:
    // What the thread works with: kept alive by the thread itself, should it have to be left behind. `progress` and what
    // `look.paint` draws from belong to the program and stay as long as it runs.
    struct State {
        Look look;
        const Progress* progress = nullptr;
        std::atomic<void*> hwnd{nullptr};
        std::atomic<const char*> doing{"starting"};
        std::atomic<unsigned> message{0};  // the last one it was given
        std::atomic<bool> close{false}, softly{true}, givenUp{false}, over{false};
    };
    static void run(State& s);
    std::shared_ptr<State> m_state;
    std::thread m_thread;
};

}  // namespace start

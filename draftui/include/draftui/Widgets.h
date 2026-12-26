#pragma once
// DraftUI - the controls every EffectDraft program is made of, drawn: a program says where one stands, what it says, how far
// the pointer and the finger have come (Feel), and has it. What a press does, and which control the pointer is on, stays the
// program's. The measures are Component.h's, the times Motion.h's, and the colours go through the program's theme (Painter).
#include <string>
#include <string_view>

#include "draftui/Component.h"
#include "draftui/Flow.h"
#include "draftui/Painter.h"

namespace draftui {

struct Feel {
    float over = 0, held = 0;  // 0..1, as a Flow gives them
    bool can = true;           // it can be used now
};
enum class Side { Start, Middle, End };

class Widgets {
public:
    Widgets(Painter& painter, std::string icons) : m_p(painter), m_icons(std::move(icons)) {}
    void icons(std::string folder) { m_icons = std::move(folder); }

    void words(std::string_view s, const Rect& r, float size, Color c, int weight = 400, Side side = Side::Start, bool mono = false);
    float measure(std::string_view s, float size, int weight = 400, bool mono = false);
    void icon(std::string_view name, const Rect& r, Color c) { m_p.drawSvg(m_icons + "/" + std::string(name) + ".svg", r, c); }

    void iconButton(const Rect& r, std::string_view icon, const Feel& f, bool on = false, float size = 16);
    void button(const Rect& r, std::string_view label, const Feel& f, bool primary = false, std::string_view icon = {});
    // `on` 0..1 on its way. The box stands in the middle of `h`; returns how wide box and label are.
    float checkbox(float x, float y, float h, std::string_view label, float on, const Feel& f);
    void field(const Rect& r, const Feel& f, bool typing);
    void picker(const Rect& r, std::string_view label, const Feel& f);
    // The knob at `at` and the filled part from `from` to it, both 0..1 of the track; `r` holds the knob at either end.
    void slider(const Rect& r, float at, float from, const Feel& f);
    void swatch(const Rect& r, Color colour, float radius);        // the colour itself, whatever the theme
    void ground(const Rect& r, float radius, const Feel& f);       // what a row or a small button lies on under the pointer
    void card(const Rect& r, std::string_view title);              // a dialog: its shadow, its head and its foot
    void scrollThumb(const Rect& r, bool lit);

    // A capsule's words follow its height, and get smaller only where there is no room for them.
    static float capsuleFont(float height) { return height >= 29 ? design::fontSize100 : height >= 25 ? 13.0f : design::fontSize75; }
    // `rest` on its way to `there` as the pointer comes; toned already, so it is drawn with Painter::Plain.
    Color ink(Color there, Color rest, const Feel& f) const { return blend(m_p.tone(rest), m_p.tone(there), f.can ? f.over : 0.0f); }

    // While it lives, what is drawn is pressed in by so much.
    class Pressed {
    public:
        Pressed(Canvas& c, const Rect& r, float held);
        ~Pressed() { if (m_c) m_c->popMoved(); }
        Pressed(const Pressed&) = delete;
        Pressed& operator=(const Pressed&) = delete;
    private:
        Canvas* m_c = nullptr;
    };

private:
    Painter& m_p;
    std::string m_icons;
};

}  // namespace draftui

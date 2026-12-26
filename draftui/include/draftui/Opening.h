#pragma once
// The opening screen every EffectDraft program shows while it loads: one arrangement (design boards "Splash", 720x440),
// and per program its name, its colour and its mark, drawn large and lit from the right. A new program gives an
// Look and has it. Drawn by calculation at the screen's own pixels, so there are no pictures to make per program
// or per scale. Portable: what puts it in a window is each program's own.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "draftui/Canvas.h"
#include "draftui/StartProgress.h"

namespace opening {

using Contour = std::vector<draftui::Canvas::Point>;

struct Look {
    std::string name, year, version, artwork;
    draftui::Color accent, light, deep;       // the mark's light: its colour, the brightest line across it, its lower part
    draftui::Color back, heart, mid;          // behind it: the window, and the glow from its heart outwards
    std::vector<Contour> mark;                // on the brand's 240 grid; where contours overlap is cut out
    float left = 300, top = -40, scale = 2.4f;  // where the large one stands
    std::string markSvg, wordmarkSvg;         // the small one, and EffectDraft's own, white
};

class Opening {
public:
    static constexpr float kWidth = 720, kHeight = 440, kRadius = 10;
    explicit Opening(Look look) : m_look(std::move(look)) {}
    // seconds since it opened; still = Windows' animations are off. progress under 0: no bar (About).
    // `busy`: how long the present step goes on already; a long one has a light passing over the bar, which says that it is at
    // work and nothing of how far it is.
    void paint(draftui::Canvas& c, float x, float y, double seconds, const std::string& status, float progress, bool still, double busy = 0);

private:
    void prepare(int w, int h, float f);

    Look m_look;
    int m_w = 0, m_h = 0;
    std::vector<std::array<float, 3>> m_under;  // behind the mark
    std::vector<float> m_lit, m_shown;          // how much of the mark a pixel holds; how much the shades over it let through
    std::vector<std::array<float, 4>> m_rows;   // the mark's colour and strength, by row
    std::vector<std::uint8_t> m_pixels;
};

// This opening as what a start window draws (StartWindow.h).
start::Paint painted(Look look);

}  // namespace opening

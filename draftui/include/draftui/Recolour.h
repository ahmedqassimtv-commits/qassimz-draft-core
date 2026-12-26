#pragma once
// DraftUI - the program's own pictures in the accent that is chosen: its mark and the light of its opening picture are
// drawn in amber, and stand beside words that take the accent. Only what is amber moves; greys and other colours stay.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "draftui/Tokens.h"

namespace draftui {

struct Hue {
    float hue = 0, sat = 0, top = 0;  // 0..360, 0..1, 0..255
};
inline Hue hueOf(int r, int g, int b) {
    const int top = std::max({r, g, b}), low = std::min({r, g, b}), wide = top - low;
    if (wide == 0) return {0, 0, float(top)};
    float h = top == r ? float(g - b) / float(wide) : top == g ? 2 + float(b - r) / float(wide) : 4 + float(r - g) / float(wide);
    if (h < 0) h += 6;
    return {h * 60, float(wide) / float(top), float(top)};
}

// `pixels` of four bytes, red first (or blue first), with or without the alpha taken in: turned, amber becomes `to`.
inline void recolourAmber(std::uint8_t* px, std::size_t pixels, Color to, bool blueFirst) {
    const Color amber = rgb(0xF0A34A);
    const Hue from = hueOf(amber.r(), amber.g(), amber.b()), goal = hueOf(to.r(), to.g(), to.b());
    const int red = blueFirst ? 2 : 0, blue = blueFirst ? 0 : 2;
    for (std::size_t i = 0; i < pixels; ++i, px += 4) {
        const Hue at = hueOf(px[red], px[1], px[blue]);
        if (at.sat < 0.02f || at.hue > 75) continue;  // a grey, or no relative of amber
        const float hue = std::fmod(at.hue - from.hue + goal.hue + 360, 360.f) / 60;
        const float sat = std::min(1.f, at.sat * goal.sat / from.sat);
        const auto part = [&](float n) {
            const float k = std::fmod(n + hue, 6.f);
            return std::uint8_t(std::lround(at.top - at.top * sat * std::max(0.f, std::min({k, 4 - k, 1.f}))));
        };
        px[red] = part(5), px[1] = part(3), px[blue] = part(1);
    }
}

}  // namespace draftui

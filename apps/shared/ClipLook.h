#pragma once
// The colours of a clip in a timeline, worked out from its label's colour: the same rule in every program.
// Names read on any label, and a sound clip is a dark ground with its wave light on it. Contrast is WCAG 2's.
#include <algorithm>
#include <cmath>

#include "draftui/Canvas.h"

namespace cliplook {
using draftui::Color;

inline double luminance(Color c) {
    const auto linear = [](std::uint8_t v) {
        const double s = v / 255.0;
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(c.r()) + 0.7152 * linear(c.g()) + 0.0722 * linear(c.b());
}

inline double contrast(Color a, Color b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

// Towards white (by > 0) or black (by < 0), 0..1.
inline Color mix(Color c, double by) {
    const double to = by > 0 ? 255 : 0, k = std::clamp(std::fabs(by), 0.0, 1.0);
    const auto one = [to, k](std::uint8_t v) { return static_cast<std::uint32_t>(std::lround(v + (to - v) * k)); };
    return draftui::rgb(one(c.r()) << 16 | one(c.g()) << 8 | one(c.b()));
}

inline constexpr double kWhiteEnough = 3.0;  // large or bold text and icons, WCAG AA
inline constexpr double kWaveEnough = 4.5;   // the wave against its ground

// White for as long as white can be read, so that a row of clips does not flicker between black names and white ones;
// black only on the labels that are really light.
inline Color nameOn(Color fill) {
    const Color white = draftui::rgb(0xFFFFFF), black = draftui::rgb(0x141414);
    return contrast(white, fill) >= kWhiteEnough || contrast(white, fill) >= contrast(black, fill) ? white : black;
}

struct Look {
    Color fill, wave, name;
};

inline Look picture(Color label) { return {label, label, nameOn(label)}; }

// The ground is the label at 45 % of itself; the wave is the label made lighter until it stands out of that ground.
// soft: the "Reduce Contrast" setting, a wave no brighter than it has to be.
inline Look sound(Color label, bool soft = false) {
    const Color fill = mix(label, -0.55);
    const double enough = soft ? 3.0 : kWaveEnough;
    double lift = soft ? 0.0 : 0.35;
    while (lift < 0.95 && contrast(mix(label, lift), fill) < enough) lift += 0.05;
    return {fill, mix(label, lift), nameOn(fill)};
}

}  // namespace cliplook

#include "draftui/Gauges.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "draftui/BoardColors.h"

namespace draftui {
namespace {
using P = BoardColors;
Color as(const Themed& theme, Color c) { return theme ? theme(c) : c; }
}  // namespace

void drawKnob(Canvas& c, const KnobLook& k, const Themed& theme) {
    constexpr double kFrom = 2.35619449, kSweep = 4.71238898;  // from the lower left round to the lower right
    const auto spot = [&](double at, float r) {
        const double a = kFrom + at * kSweep;
        return Canvas::Point{k.cx + float(std::cos(a)) * r, k.cy + float(std::sin(a)) * r};
    };
    const auto arc = [&](double a, double z, Color ink) {
        if (z - a < 1e-3) return;
        std::vector<Canvas::Point> way;
        const int n = std::max(2, int((z - a) * 40));
        way.reserve(std::size_t(n) + 1);
        for (int i = 0; i <= n; ++i) way.push_back(spot(a + (z - a) * i / n, k.radius));
        c.polyline(way, 2.5f, as(theme, ink));
    };
    const double t = std::clamp(k.t, 0.0, 1.0);
    if (k.ring) {
        c.strokeRoundRect({k.cx - k.radius, k.cy - k.radius, 2 * k.radius, 2 * k.radius}, k.radius, 1.5f, as(theme, !k.live ? P::textOff : k.hot ? P::textStrong : P::text));
        c.polyline({spot(t, 1), spot(t, k.radius - 1)}, 2, as(theme, k.live ? P::textStrong : P::textOff));
        return;
    }
    arc(0, 1, P::sliderTrack);
    arc(k.fromMiddle ? std::min(0.5, t) : 0, k.fromMiddle ? std::max(0.5, t) : t, k.live ? P::accent : P::textOff);
    c.fillRoundRect({k.cx - k.radius + 4, k.cy - k.radius + 4, 2 * k.radius - 8, 2 * k.radius - 8}, k.radius - 4, as(theme, k.hot ? P::controlRaised : P::control));
    c.polyline({spot(t, 2), spot(t, k.radius - 5)}, 2, as(theme, k.live ? P::textStrong : P::textOff));
}

Rect faderGrip(float x, float y) { return {x - 6, y - 14, 12, 28}; }

void drawFaderLine(Canvas& c, float x, float top, float height, const Themed& theme) {
    c.fillRoundRect({x - 1.5f, top - 3, 3, height + 6}, 1.5f, as(theme, P::sliderTrack));
}

void drawFaderGrip(Canvas& c, float x, float y, bool hot, const Themed& theme) {
    const Rect g = faderGrip(x, y);
    const Color ink = as(theme, hot ? P::textStrong : P::text);
    c.fillRoundRect(g, 3, as(theme, P::panel));
    c.strokeRoundRect(g, 3, 2, ink);
    c.fillRect({x - 2, y - 0.5f, 4, 1}, ink);
}

void drawLevel(Canvas& c, const LevelLook& l, const std::function<float(double)>& yOf, const Themed& theme) {
    const float foot = l.top + l.height;
    if (l.lamp) c.fillRect({l.x, l.top - 7, l.width, 4}, as(theme, l.held >= 0.9999f ? P::meterRed : P::meterBack));
    c.fillRect({l.x, l.top, l.width, l.height}, as(theme, P::meterBack));
    if (l.now > 0.001f) {
        const float at = yOf(20 * std::log10(l.now)), yellow = yOf(l.yellowFrom), red = yOf(l.redFrom);
        c.fillRect({l.x, std::max(at, yellow), l.width, std::max(0.f, foot - std::max(at, yellow))}, as(theme, P::meterGreen));
        if (at < yellow) c.fillRect({l.x, std::max(at, red), l.width, yellow - std::max(at, red)}, as(theme, P::meterYellow));
        if (at < red) c.fillRect({l.x, at, l.width, red - at}, as(theme, P::meterRed));
    }
    if (l.held > 0.001f) c.fillRect({l.x, yOf(20 * std::log10(l.held)) - 1, l.width, 2}, as(theme, P::peak));
}

}  // namespace draftui

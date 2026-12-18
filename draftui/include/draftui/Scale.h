#pragma once
// DraftUI - design pixels to device pixels. Components are laid out in design pixels (the handoff's sizes at 100 %,
// 96 DPI) and drawn on whole device pixels, so a 1 px border stays one sharp pixel at 125 % and two at 200 %, and
// panels that touch at 100 % still touch at every scale (720p, 1080p, 2K, 4K and the Windows scales between).
#include <algorithm>
#include <cmath>

namespace draftui {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    constexpr float right() const { return x + w; }
    constexpr float bottom() const { return y + h; }
    friend constexpr bool operator==(const Rect&, const Rect&) = default;
};

// A rectangle on whole device pixels.
struct PixelRect {
    int x = 0, y = 0, w = 0, h = 0;
    friend constexpr bool operator==(const PixelRect&, const PixelRect&) = default;
};

class Scale {
public:
    constexpr Scale() = default;
    constexpr explicit Scale(float factor) : m_factor(factor > 0.0f ? factor : 1.0f) {}
    static constexpr Scale fromDpi(unsigned dpi) { return Scale(dpi == 0 ? 1.0f : float(dpi) / 96.0f); }

    constexpr float factor() const { return m_factor; }

    // One design coordinate to the device pixel edge nearest to it.
    int edge(float design) const { return int(std::lround(design * m_factor)); }

    // Each edge is snapped on its own, so two rectangles that share an edge in design pixels share it on screen:
    // no gap and no overlap between neighbours at any scale.
    PixelRect snap(const Rect& r) const {
        const int x0 = edge(r.x), y0 = edge(r.y), x1 = edge(r.right()), y1 = edge(r.bottom());
        return {x0, y0, x1 - x0, y1 - y0};
    }

    // A line of `design` px (borders, selection frames): never thinner than one device pixel, always whole pixels.
    int stroke(float design) const { return std::max(1, int(std::lround(design * m_factor))); }

private:
    float m_factor = 1.0f;
};

}  // namespace draftui

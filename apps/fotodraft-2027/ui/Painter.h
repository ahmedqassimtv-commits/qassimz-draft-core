#pragma once
// FotoDraft 2027 - the canvas as the interface draws on it: the same calls, passed on with whatever fade and shift the
// part being drawn is at. A menu that is opening is drawn by the code that draws an open one; only this knows it moves.
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "draftui/Canvas.h"

namespace foto {

class Painter {
public:
    using Canvas = draftui::Canvas;
    using Rect = draftui::Rect;
    using Color = draftui::Color;
    using Point = Canvas::Point;

    void on(Canvas& c) { m_c = &c; }
    Canvas& canvas() const { return *m_c; }
    // 1 and 0: as it is. The fade goes in 16 steps, because a canvas keeps a brush and an icon for every colour it met.
    void place(float opacity, float down) {
        m_steps = static_cast<int>(std::lround(opacity * 16));
        m_down = down;
    }

    void clear(Color c) { m_c->clear(c); }
    void fillRect(const Rect& r, Color c) { m_c->fillRect(at(r), at(c)); }
    void fillRoundRect(const Rect& r, float radius, Color c) { m_c->fillRoundRect(at(r), radius, at(c)); }
    void strokeRoundRect(const Rect& r, float radius, float width, Color c) { m_c->strokeRoundRect(at(r), radius, width, at(c)); }
    void strokeRect(const Rect& r, float width, Color c) { m_c->strokeRect(at(r), width, at(c)); }
    void polyline(const std::vector<Point>& p, float width, Color c) { m_c->polyline(at(p), width, at(c)); }
    void fillPolygon(const std::vector<Point>& p, Color c) { m_c->fillPolygon(at(p), at(c)); }
    void line(Point a, Point b, float width, Color c) { m_c->line({a.x, a.y + m_down}, {b.x, b.y + m_down}, width, at(c)); }
    void text(std::string_view s, const Rect& r, draftui::TextStyle style) {
        style.color = at(style.color);
        (void)m_c->text(s, at(r), style);
    }
    void drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r) { m_c->drawImage(rgba, width, height, stride, at(r)); }
    void drawImageFile(const std::string& path, const Rect& r) { m_c->drawImageFile(path, at(r), static_cast<float>(m_steps) / 16); }
    void drawSvg(const std::string& path, const Rect& r, Color c) { (void)m_c->drawSvg(path, at(r), at(c)); }
    void pushClip(const Rect& r) { m_c->pushClip(at(r)); }
    void popClip() { m_c->popClip(); }
    float measureText(std::string_view s, const draftui::TextStyle& style) { return m_c->measureText(s, style); }
    draftui::Scale scale() const { return m_c->scale(); }

private:
    Rect at(Rect r) const { r.y += m_down; return r; }
    Color at(Color c) const { return m_steps >= 16 ? c : draftui::rgba((c.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(c.a() * m_steps / 16)); }
    std::vector<Point> at(std::vector<Point> p) const {
        for (Point& q : p) q.y += m_down;
        return p;
    }

    Canvas* m_c = nullptr;
    int m_steps = 16;
    float m_down = 0;
};

}  // namespace foto

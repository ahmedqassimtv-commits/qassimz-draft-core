#pragma once
// FotoDraft 2027 - the canvas as the interface draws on it: every colour goes through the theme on its way, so a
// colour is written once, by DraftUI's name for it, and is right in all of them. Colours that belong to the picture
// (a swatch, a hue, what lies over the photograph) are drawn plain.
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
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
    void colours(std::function<Color(Color)> map) {
        m_map = std::move(map);
        m_known.clear();
    }
    const std::function<Color(Color)>& colours() const { return m_map; }
    Color tone(Color c) const {
        if (!m_map || (c.a() < 0xFF && (c.rgba >> 8) == 0)) return c;  // a shadow is a shadow in every theme
        const auto [it, made] = m_known.try_emplace(c.rgba, c);
        if (made) it->second = m_map(c);
        return it->second;
    }
    // While it lives, colours are drawn as they are given.
    class Plain {
    public:
        explicit Plain(Painter& p) : m_p(p), m_was(std::exchange(p.m_plain, true)) {}
        ~Plain() { m_p.m_plain = m_was; }
        Plain(const Plain&) = delete;
        Plain& operator=(const Plain&) = delete;
    private:
        Painter& m_p;
        bool m_was;
    };
    // What is drawn from here on is this far seen through and this far from its place; 1 and 0: as it is.
    void place(float opacity, float down) {
        if (std::exchange(m_moved, false)) m_c->popMoved();
        if (opacity >= 1 && down == 0) return;
        m_c->pushMoved({.about = {}, .dy = down, .opacity = opacity});
        m_moved = true;
    }

    void clear(Color c) { m_c->clear(at(c)); }
    void fillRect(const Rect& r, Color c) { m_c->fillRect(r, at(c)); }
    void fillRoundRect(const Rect& r, float radius, Color c) { m_c->fillRoundRect(r, radius, at(c)); }
    void strokeRoundRect(const Rect& r, float radius, float width, Color c) { m_c->strokeRoundRect(r, radius, width, at(c)); }
    void strokeRect(const Rect& r, float width, Color c) { m_c->strokeRect(r, width, at(c)); }
    void polyline(const std::vector<Point>& p, float width, Color c) { m_c->polyline(p, width, at(c)); }
    void fillPolygon(const std::vector<Point>& p, Color c) { m_c->fillPolygon(p, at(c)); }
    void line(Point a, Point b, float width, Color c) { m_c->line(a, b, width, at(c)); }
    void text(std::string_view s, const Rect& r, draftui::TextStyle style) {
        style.color = at(style.color);
        (void)m_c->text(s, r, style);
    }
    void drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r) { m_c->drawImage(rgba, width, height, stride, r); }
    void drawImageFile(const std::string& path, const Rect& r) { m_c->drawImageFile(path, r); }
    void drawSvg(const std::string& path, const Rect& r, Color c) { (void)m_c->drawSvg(path, r, at(c)); }
    void pushClip(const Rect& r) { m_c->pushClip(r); }
    void popClip() { m_c->popClip(); }
    float measureText(std::string_view s, const draftui::TextStyle& style) { return m_c->measureText(s, style); }
    draftui::Scale scale() const { return m_c->scale(); }

private:
    Color at(Color c) const { return m_plain ? c : tone(c); }

    Canvas* m_c = nullptr;
    std::function<Color(Color)> m_map;
    mutable std::unordered_map<std::uint32_t, Color> m_known;  // a few dozen colours, asked for thousands of times
    bool m_plain = false, m_moved = false;
};

}  // namespace foto

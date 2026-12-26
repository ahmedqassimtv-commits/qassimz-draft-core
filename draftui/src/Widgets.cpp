// DraftUI - the controls of the programs, drawn (Widgets.h).
#include "draftui/Widgets.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "draftui/BoardColors.h"
#include "draftui/Controls.h"
#include "draftui/Flow.h"
#include "draftui/Motion.h"

namespace draftui {
namespace {
using C = BoardColors;
TextStyle styleOf(std::string_view s, float size, int weight, bool mono) {
    TextStyle t;
    t.family = mono ? Fonts::numbers() : Fonts::ui();
    t.size = size;
    t.weight = weight >= 650 ? Weight::Bold : weight >= 550 ? Weight::SemiBold : weight >= 450 ? Weight::Medium : Weight::Regular;
    t.evenDigits = mono && Fonts::evenDigits(s);
    return t;
}
}  // namespace

Widgets::Pressed::Pressed(Canvas& c, const Rect& r, float held) {
    if (held <= 0) return;
    m_c = &c;
    m_c->pushMoved({.about = r, .scale = 1 - (1 - motion::pressedScale(r.w, r.h)) * held});
}

void Widgets::words(std::string_view s, const Rect& r, float size, Color c, int weight, Side side, bool mono) {
    if (s.empty() || r.w <= 0) return;
    TextStyle t = styleOf(s, size, weight, mono);
    t.color = c;
    t.align = side == Side::Middle ? Align::Center : side == Side::End ? Align::Trailing : Align::Leading;
    t.ellipsis = true;
    Rect box = r;
    // Arabic starts at the right of its box; in a list that starts at the left the box is made as wide as the words.
    if (side == Side::Start && std::ranges::any_of(s, [](char ch) { return static_cast<unsigned char>(ch) >= 0xD8 && static_cast<unsigned char>(ch) <= 0xDB; }))
        box.w = std::min(r.w, std::ceil(m_p.measureText(s, t)) + 2);
    m_p.text(s, box, t);
}
float Widgets::measure(std::string_view s, float size, int weight, bool mono) { return std::ceil(m_p.measureText(s, styleOf(s, size, weight, mono))) + 1; }

void Widgets::ground(const Rect& r, float radius, const Feel& f) {
    const float g = f.can ? f.over : 0;
    if (g <= 0) return;
    Color c = C::hoverFill;
    c.rgba = (c.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(std::lround(c.a() * g));
    m_p.fillRoundRect(r, radius, c);
}

void Widgets::iconButton(const Rect& r, std::string_view name, const Feel& f, bool on, float size) {
    const Pressed press(m_p.canvas(), r, f.can ? f.held : 0);
    if (on) m_p.fillRoundRect(r, kTight.radius, ControlInk::groundOver);
    else ground(r, kTight.radius, f);
    const Color c = !f.can ? m_p.tone(C::textOff) : ink(C::textStrong, on ? C::textStrong : C::text, f);
    const Painter::Plain plain(m_p);
    icon(name, {r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, size, size}, c);
}

void Widgets::button(const Rect& r, std::string_view label, const Feel& f, bool primary, std::string_view iconName) {
    primary = primary && f.can;
    const Pressed press(m_p.canvas(), r, f.can ? f.held : 0);
    const Color fill = primary ? ink(ControlColors::accentHover, C::accent, f) : ink(ControlInk::groundOver, ControlInk::ground, f);
    const Color c = !f.can ? m_p.tone(C::textOff) : primary ? m_p.tone(C::onAccent) : ink(ControlInk::inkOver, ControlInk::ink, f);
    const Painter::Plain plain(m_p);
    m_p.fillRoundRect(r, r.h / 2, fill);
    const float mark = r.h >= 27 ? 16.0f : kSmall.icon, icons = iconName.empty() ? 0.0f : mark + kSmall.gap, room = r.w - icons - 22;
    float size = capsuleFont(r.h), w = measure(label, size, 650);
    while (w > room && size > 11) { size -= 0.5f; w = measure(label, size, 650); }
    float x = r.x + (r.w - w - icons) / 2;
    if (icons > 0) { icon(iconName, {x, r.y + (r.h - mark) / 2, mark, mark}, c); x += icons; }
    words(label, {x, r.y, w + 2, r.h}, size, c, 650);
}

float Widgets::checkbox(float x, float y, float h, std::string_view label, float on, const Feel& f) {
    const Rect b{x, y + (h - kSmall.box) / 2, kSmall.box, kSmall.box};
    const Color line = ink(ControlInk::inkOver, ControlInk::ink, f), fill = m_p.tone(ControlInk::field), mark = m_p.tone(C::bar);
    const Painter::Plain plain(m_p);
    {
        const Pressed press(m_p.canvas(), b, f.held);
        if (on < 1) {
            m_p.fillRoundRect(b, kSmall.boxRadius, fill);
            m_p.strokeRoundRect(b, kSmall.boxRadius, kFieldBorder, line);
        }
        if (on > 0) {
            Canvas& c = m_p.canvas();
            c.pushMoved({.about = b, .opacity = on});
            m_p.fillRoundRect(b, kSmall.boxRadius, line);
            icon("check", {b.x + 1.5f, b.y + 1.5f, b.w - 3, b.h - 3}, mark);
            c.popMoved();
        }
    }
    const float size = h > 30 ? 13.0f : kSmall.font, w = measure(label, size), to = kSmall.box + kSmall.boxGap;  // 13 in a bar
    words(label, {x + to, y, w + 2, h}, size, line);
    return to + w;
}

void Widgets::field(const Rect& r, const Feel& f, bool typing) {
    const float round = controlSize(r.h).radius;
    m_p.fillRoundRect(r, round, ControlInk::field);
    const Color ring = typing ? m_p.tone(C::accent) : ink(ControlInk::borderOver, ControlInk::border, f);
    const Painter::Plain plain(m_p);
    m_p.strokeRoundRect(r, round, kFieldBorder, ring);
}

void Widgets::picker(const Rect& r, std::string_view label, const Feel& f) {
    const ControlSize& z = controlSize(r.h);
    const Pressed press(m_p.canvas(), r, f.can ? f.held : 0);
    const Color fill = ink(ControlInk::groundOver, ControlInk::ground, f), c = f.can ? ink(ControlInk::inkOver, ControlInk::ink, f) : m_p.tone(C::textOff);
    const Painter::Plain plain(m_p);
    m_p.fillRoundRect(r, z.radius, fill);
    words(label, {r.x + z.edge, r.y, r.w - 2 * z.edge - z.gap - kChevron, r.h}, z.font, c);
    icon("chevron-down", {r.right() - z.edge - kChevron, r.y + (r.h - kChevron) / 2, kChevron, kChevron}, c);
}

void Widgets::slider(const Rect& r, float at, float from, const Feel& f) {
    const float y = r.y + r.h / 2, x0 = r.x + 6, w = r.w - 12, x = x0 + at * w, zero = x0 + from * w;
    m_p.fillRoundRect({x0, y - 1, w, 2}, 1, C::sliderTrack);
    m_p.fillRect({std::min(x, zero), y - 1, std::fabs(x - zero), 2}, C::text);
    const Rect knob{x - 6, y - 6, 12, 12};
    const Pressed press(m_p.canvas(), knob, f.held);
    m_p.fillRoundRect(knob, 6, C::knobFill);
    const Color ring = ink(C::textStrong, C::text, f);
    const Painter::Plain plain(m_p);
    m_p.strokeRoundRect(knob, 6, 2, ring);
}

void Widgets::swatch(const Rect& r, Color colour, float radius) {
    {
        const Painter::Plain plain(m_p);
        m_p.fillRoundRect(r, radius, colour);
    }
    m_p.strokeRoundRect(r, radius, 1, C::trackSplit);  // the theme's: white on a white panel has to be seen too
}

void Widgets::card(const Rect& r, std::string_view title) {
    m_p.fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 6}, kPopoverRadius + 1, rgba(0x00000080));
    m_p.fillRoundRect(r, kPopoverRadius, ControlInk::popover);
    m_p.strokeRoundRect(r, kPopoverRadius, 1, ControlInk::popoverBorder);
    words(title, {r.x + 16, r.y + 11, r.w - 32, 18}, design::fontSize100, C::textStrong, 700);
    m_p.fillRect({r.x, r.y + 40, r.w, 1}, C::divider);
    m_p.fillRect({r.x, r.bottom() - 49, r.w, 1}, C::divider);
}

void Widgets::scrollThumb(const Rect& r, bool lit) { m_p.fillRoundRect(r, r.w / 2, lit ? C::textFaint : C::controlRaised); }

}  // namespace draftui

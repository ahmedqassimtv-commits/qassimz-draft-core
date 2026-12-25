// FilmDraft Pro 2027 - choosing a colour: a field of saturation and brightness, a strip of hues, the figures of both ways
// of saying it, and the six signs the web writes it with. The picture follows while the colour is looked for; Cancel puts
// back what was there, and however long the search was, it is one step to undo.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
using Rgb = std::array<double, 3>;
Rgb rgbOf(double hue, double sat, double value) {
    const auto part = [&](double n) {
        const double k = std::fmod(n + hue / 60, 6.0);
        return value - value * sat * std::max(0.0, std::min({k, 4 - k, 1.0}));
    };
    return {part(5), part(3), part(1)};
}
// Hue 0..360, saturation and brightness 0..1. A grey has no hue and black no saturation: those stay what they were.
void readHsb(const Rgb& c, double& hue, double& sat, double& value) {
    const double hi = std::max({c[0], c[1], c[2]}), lo = std::min({c[0], c[1], c[2]}), d = hi - lo;
    value = hi;
    if (hi < 1e-6) return;
    sat = d / hi;
    if (d < 1e-6) return;
    const double h = hi == c[0] ? (c[1] - c[2]) / d : hi == c[1] ? 2 + (c[2] - c[0]) / d : 4 + (c[0] - c[1]) / d;
    hue = std::fmod(h * 60 + 360, 360.0);
}
std::uint32_t code(const Rgb& c) {
    std::uint32_t out = 0;
    for (const double v : c) out = out << 8 | std::uint32_t(std::lround(std::clamp(v, 0.0, 1.0) * 255));
    return out;
}
std::string hexOf(const Rgb& c) {
    char s[8];
    std::snprintf(s, sizeof s, "%06X", unsigned(code(c)));
    return s;
}
constexpr int kField = 64, kStrip = 180;
}  // namespace

void Editor::pickFrom(const std::array<double, 3>& now, std::function<void(const std::array<double, 3>&)> set) {
    Dialog d;
    d.kind = "colour";
    d.w = 452;
    d.h = 352;
    if (!m_dialogUnder) d.hold = std::make_shared<Step>(*this);  // a colour of the program itself is no step of the project
    m_colourPick = {};
    m_colourPick.first = m_colourPick.now = now;
    readHsb(now, m_colourPick.hue, m_colourPick.sat, m_colourPick.value);
    m_colourPick.set = std::move(set);
    d.text["hex"] = hexOf(now);
    m_dialog = std::move(d);
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

void Editor::colourPicking(const std::array<double, 3>& to, bool figures) {
    m_colourPick.now = to;
    if (!figures) readHsb(to, m_colourPick.hue, m_colourPick.sat, m_colourPick.value);
    if (m_dialog && m_editId != "colour:hex") m_dialog->text["hex"] = m_colourPick.hex = hexOf(to);
    if (m_colourPick.set) m_colourPick.set(to);
    m_host.invalidate();
}

void Editor::paintColourPicker(const Rect& card) {
    Dialog& d = *m_dialog;
    ColourPick& p = m_colourPick;
    dialogFrame(card, "Color Picker");
    // Six signs typed, or pasted with the # before them: taken as soon as they are a colour.
    if (std::string& hex = d.text["hex"]; hex != p.hex) {
        p.hex = hex;
        std::string digits;
        for (const char c : hex)
            if (std::isxdigit(static_cast<unsigned char>(c))) digits += c;
        if (digits.size() == 3) digits = {digits[0], digits[0], digits[1], digits[1], digits[2], digits[2]};
        if (digits.size() == 6) {
            const unsigned long v = std::stoul(digits, nullptr, 16);
            colourPicking({double(v >> 16 & 255) / 255, double(v >> 8 & 255) / 255, double(v & 255) / 255}, false);
        }
    }
    const auto turn = [this](double hue, double sat, double value) {
        m_colourPick.hue = hue, m_colourPick.sat = sat, m_colourPick.value = value;
        colourPicking(rgbOf(hue, sat, value), true);
    };
    // The field. An image is never mirrored, and its box is: in a mirrored window it is drawn the other way round itself.
    const Rect field{card.x + 16, card.y + 57, 230, 230}, strip{field.right() + 14, field.y, 18, field.h};
    std::vector<std::uint8_t> px(std::size_t(kField * kField * 4));
    for (int y = 0; y < kField; ++y)
        for (int x = 0; x < kField; ++x) {
            const double s = (x + 0.5) / kField;
            const std::uint32_t c = code(rgbOf(p.hue, m_mirrored ? 1 - s : s, 1 - (y + 0.5) / kField));
            std::uint8_t* q = &px[std::size_t(y * kField + x) * 4];
            q[0] = std::uint8_t(c >> 16), q[1] = std::uint8_t(c >> 8), q[2] = std::uint8_t(c), q[3] = 255;
        }
    m_c->drawImage(px.data(), kField, kField, kField * 4, field, "colour:field", std::uint64_t(std::lround(p.hue * 100)) * 2 + (m_mirrored ? 1 : 0));
    std::vector<std::uint8_t> hues(std::size_t(kStrip * 14 * 4));
    for (int y = 0; y < kStrip; ++y) {
        const std::uint32_t c = code(rgbOf(360 - 360 * (y + 0.5) / kStrip, 1, 1));
        for (int x = 0; x < 14; ++x) {
            std::uint8_t* q = &hues[std::size_t(y * 14 + x) * 4];
            q[0] = std::uint8_t(c >> 16), q[1] = std::uint8_t(c >> 8), q[2] = std::uint8_t(c), q[3] = 255;
        }
    }
    m_c->pushClip(strip);  // an image keeps its shape: 14 x 180 in a box of 18 x 230 fills it
    m_c->drawImage(hues.data(), 14, kStrip, 14 * 4, strip, "colour:hues", 1);
    m_c->popClip();
    m_c->strokeRect(field, 1, T(C::fieldRing));
    m_c->strokeRect(strip, 1, T(C::fieldRing));
    const float kx = field.x + float(p.sat) * field.w, ky = field.y + float(1 - p.value) * field.h, hy = strip.y + float(1 - p.hue / 360) * strip.h;
    m_c->strokeRoundRect({kx - 7, ky - 7, 14, 14}, 7, 3, rgb(0x000000));
    m_c->strokeRoundRect({kx - 6, ky - 6, 12, 12}, 6, 1.5f, rgb(0xFFFFFF));
    m_c->fillPolygon({{strip.right() + 1, hy}, {strip.right() + 8, hy - 5}, {strip.right() + 8, hy + 5}}, T(C::text));
    const auto dragOn = [this](const Rect& r, const char* id, std::function<void(double, double)> to) {
        hit(r, id, Cursor::Hand).down = [this, r, to = std::move(to)](const Mouse& m) {
            const auto go = [r, to](const Mouse& mm) { to(std::clamp((mm.x - r.x) / r.w, 0.f, 1.f), std::clamp((mm.y - r.y) / r.h, 0.f, 1.f)); };
            startDrag(go, [](const Mouse&) {}, Cursor::Hand);
            go(m);
        };
    };
    dragOn(field, "colour:field", [this, turn](double x, double y) { turn(m_colourPick.hue, x, 1 - y); });
    dragOn(strip, "colour:hues", [this, turn](double, double y) { turn(std::min(359.99, 360 * (1 - y)), m_colourPick.sat, m_colourPick.value); });
    // What it is now, over what it was; a press on the old one goes back to it.
    const float cx = strip.right() + 26, cw = card.right() - 16 - cx;
    m_c->fillRect({cx, field.y, cw, 30}, rgb(code(p.now)));
    m_c->fillRect({cx, field.y + 30, cw, 30}, rgb(code(p.first)));
    m_c->strokeRect({cx, field.y, cw, 60}, 1, T(C::fieldRing));
    auto& back = hit({cx, field.y + 30, cw, 30}, "colour:first", Cursor::Hand);
    back.tip = "The colour it was";
    back.down = [this](const Mouse&) { colourPicking(m_colourPick.first, false); };
    struct Figure { const char *id, *name, *unit; double value, most; std::function<void(double)> set; };
    const Rgb now = p.now;
    const auto part = [this, now](std::size_t i) {
        return [this, now, i](double v) { Rgb c = now; c[i] = v / 255; colourPicking(c, false); };
    };
    const double h = p.hue, s = p.sat, b = p.value;
    const Figure figures[] = {
        {"colour:h", "Hue", "°", h, 360, [=](double v) { turn(std::min(v, 359.99), s, b); }},
        {"colour:s", "Saturation", "%", s * 100, 100, [=](double v) { turn(h, v / 100, b); }},
        {"colour:b", "Brightness", "%", b * 100, 100, [=](double v) { turn(h, s, v / 100); }},
        {"colour:r", "Red", "", std::round(now[0] * 255), 255, part(0)},
        {"colour:g", "Green", "", std::round(now[1] * 255), 255, part(1)},
        {"colour:bl", "Blue", "", std::round(now[2] * 255), 255, part(2)},
    };
    float y = field.y + 78;
    for (const Figure& f : figures) {
        text(f.name, {cx, y - 7, cw - 56, 14}, 12, C::textMuted);
        (void)valueCell(f.id, cx + cw - 50, y, f.value, f.unit, 0, f.most, 1, true, f.set);
        y += f.name == std::string_view("Brightness") ? 28 : 21;
    }
    text("#", {cx, field.bottom() - 19, 12, 14}, 12, C::textMuted);
    textField("colour:hex", {cx + 14, field.bottom() - 24, cw - 14, 24}, d.text["hex"]);
    const float by = card.bottom() - 37, ow = buttonWidth("OK", 38, 600), aw = buttonWidth("Cancel", 52, 400);
    dialogButton("dlg:cancel", {card.right() - 23 - ow - aw, by, aw, 24}, "Cancel", false, [this] { closeColourPicker(false); });
    dialogButton("dlg:ok", {card.right() - 16 - ow, by, ow, 24}, "OK", true, [this] { closeColourPicker(true); });
}

void Editor::closeColourPicker(bool keep) {
    if (!m_dialog) return;
    const bool changed = m_colourPick.now != m_colourPick.first;
    if (m_dialogUnder) {
        if (!keep && m_colourPick.set) m_colourPick.set(m_colourPick.first);
        m_colourPick.set = nullptr;
        m_typing.reset();
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        m_host.invalidate();
        return;
    }
    if (!keep) qd_history_drop(m_project);
    m_colourPick.set = nullptr;
    m_typing.reset();
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (changed) edited();
    m_host.invalidate();
}

}  // namespace fd

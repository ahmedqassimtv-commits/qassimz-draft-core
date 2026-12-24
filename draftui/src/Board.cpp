// DraftUI - design boards drawn natively (see Board.h).
#include "draftui/Assets.h"
#include "draftui/Board.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>

#include "qd/core/Json.h"

namespace draftui {

Color parseColor(std::string_view hex) {
    if (hex.size() != 9 || hex[0] != '#') return {0};
    std::uint32_t v = 0;
    const auto [p, ec] = std::from_chars(hex.data() + 1, hex.data() + 9, v, 16);
    return ec == std::errc() ? Color{v} : Color{0};
}

const BoardItem* Board::findText(std::string_view s) const {
    for (const auto& it : items)
        if (it.kind == BoardItem::Kind::Text && it.text == s) return &it;
    return nullptr;
}

qd::Result<Board> loadBoard(const std::string& folder, const std::string& name) {
    const auto text = assets::readText(folder + "/" + name + ".json");
    if (!text) return qd::makeError("draftui: no board " + name + " in " + folder);
    auto parsed = qd::Json::parse(*text);
    if (!parsed) return qd::makeError("draftui: board " + name + " does not parse: " + parsed.error().message);
    const qd::Json& j = parsed.value();
    Board b;
    b.name = name;
    b.folder = folder;
    b.w = float(j.at("w").asNumber());
    b.h = float(j.at("h").asNumber());
    if (!j.at("items").isArray()) return b;
    for (const qd::Json& it : j.at("items").asArray()) {
        BoardItem i;
        const std::string& t = it.at("t").asString();
        i.kind = t == "text" ? BoardItem::Kind::Text : t == "img" ? BoardItem::Kind::Image : BoardItem::Kind::Box;
        i.r = {float(it.at("x").asNumber()), float(it.at("y").asNumber()), float(it.at("w").asNumber()),
               float(it.at("h").asNumber())};
        i.opacity = float(it.at("opacity").asNumber(1));
        if (i.kind == BoardItem::Kind::Box) {
            if (it.at("fill").isString()) i.fill = parseColor(it.at("fill").asString());
            if (it.at("radius").isArray())
                for (const qd::Json& r : it.at("radius").asArray()) i.radius = std::max(i.radius, float(r.asNumber()));
            if (it.at("ring").isArray() && it.at("ring").size() == 2) {
                i.ringWidth = float(it.at("ring").asArray()[0].asNumber());
                i.ring = parseColor(it.at("ring").asArray()[1].asString());
            }
            if (it.at("border").isArray() && it.at("border").size() == 5) {
                const auto& a = it.at("border").asArray();
                for (int k = 0; k < 4; ++k) i.border[k] = float(a[std::size_t(k)].asNumber());
                i.borderColor = parseColor(a[4].asString());
            }
        } else if (i.kind == BoardItem::Kind::Text) {
            i.text = it.at("s").asString();
            i.size = float(it.at("size").asNumber(12));
            i.weight = int(it.at("weight").asNumber(400));
            i.color = parseColor(it.at("color").isString() ? it.at("color").asString() : "");
            i.mono = it.at("mono").asBool();
            i.lines = std::max(1, int(it.at("lines").asNumber(1)));
            const std::string& a = it.at("align").isString() ? it.at("align").asString() : "";
            i.align = a == "center" ? Align::Center : (a == "right" || a == "end") ? Align::Trailing : Align::Leading;
        } else {
            i.src = it.at("src").asString();
        }
        b.items.push_back(std::move(i));
    }
    return b;
}

namespace {
Color withOpacity(Color c, float o) {
    if (o >= 0.999f) return c;
    const auto a = std::uint32_t(std::clamp(float(c.a()) * o, 0.0f, 255.0f) + 0.5f);
    return {(c.rgba & 0xFFFFFF00u) | a};
}
Weight weightOf(int w) {
    return w >= 650 ? Weight::Bold : w >= 550 ? Weight::SemiBold : w >= 450 ? Weight::Medium : Weight::Regular;
}
}  // namespace

void drawBoard(Canvas& canvas, const Board& board, float x, float y, float zoom,
               const std::function<bool(const BoardItem&)>& skip, const std::function<Color(Color)>& colors) {
    auto tone = [&](Color c, float o) { return withOpacity(colors ? colors(c) : c, o); };
    auto place = [&](const Rect& r) { return Rect{x + r.x * zoom, y + r.y * zoom, r.w * zoom, r.h * zoom}; };
    canvas.pushClip(place({0, 0, board.w, board.h}));
    for (const BoardItem& it : board.items) {
        if (skip && skip(it)) continue;
        const Rect r = place(it.r);
        switch (it.kind) {
        case BoardItem::Kind::Box: {
            if (it.fill.a() != 0) {
                if (it.radius > 0) canvas.fillRoundRect(r, it.radius * zoom, tone(it.fill, it.opacity));
                else canvas.fillRect(r, tone(it.fill, it.opacity));
            }
            // Rings (focus frames, field outlines) are drawn last, over everything inside them: a focused
            // panel's amber frame stays whole even where its tab bar or contents would cover it.
            if (it.borderColor.a() != 0) {
                const Color c = tone(it.borderColor, it.opacity);
                if (it.border[0] > 0) canvas.fillRect({r.x, r.y, r.w, it.border[0] * zoom}, c);
                if (it.border[2] > 0) canvas.fillRect({r.x, r.bottom() - it.border[2] * zoom, r.w, it.border[2] * zoom}, c);
                if (it.border[3] > 0) canvas.fillRect({r.x, r.y, it.border[3] * zoom, r.h}, c);
                if (it.border[1] > 0) canvas.fillRect({r.right() - it.border[1] * zoom, r.y, it.border[1] * zoom, r.h}, c);
            }
            break;
        }
        case BoardItem::Kind::Text: {
            TextStyle s;
            s.family = it.mono ? Fonts::numbers() : Fonts::ui();
            s.evenDigits = it.mono && Fonts::evenDigits(it.text);
            s.size = it.size * zoom;
            s.weight = weightOf(it.weight);
            s.color = tone(it.color, it.opacity);
            s.align = it.align;
            s.wrap = it.lines > 1;
            s.lineHeight = it.lines > 1 ? r.h / float(it.lines) : 0;
            // A little room on the right: ZT Nature is not the font the board was measured in. A centred or trailing
            // label must still sit on its shape, so the slack is taken off the left (or split) instead of pushing the
            // text right: a pill's label is centred on the pill, with equal padding either side.
            const float slack = (s.wrap ? 2.f : 40.f) * zoom;
            float x = r.x;
            if (s.align == Align::Center) x -= slack / 2;
            else if (s.align == Align::Trailing) x -= slack;
            (void)canvas.text(it.text, {x, r.y, r.w + slack, r.h}, s);
            break;
        }
        case BoardItem::Kind::Image:
            canvas.drawImageFile(board.folder + "/" + it.src, r, it.opacity);
            break;
        }
    }
    for (const BoardItem& it : board.items) {
        if (it.kind != BoardItem::Kind::Box || it.ringWidth <= 0 || it.ring.a() == 0 || (skip && skip(it))) continue;
        canvas.strokeRoundRect(place(it.r), it.radius * zoom, it.ringWidth * zoom, tone(it.ring, it.opacity));
    }
    canvas.popClip();
}

}  // namespace draftui

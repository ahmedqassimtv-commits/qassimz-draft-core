// FotoDraft 2027 - the panels on the right: colour, properties, adjustments, history, layers.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
// The blend modes as every photo editor lists them: the key a .psd holds, the name; an empty key is a divider.
constexpr std::array<std::array<const char*, 2>, 33> kBlend{{
    {"norm", "Normal"}, {"diss", "Dissolve"}, {"", ""}, {"dark", "Darken"}, {"mul ", "Multiply"}, {"idiv", "Color Burn"}, {"lbrn", "Linear Burn"}, {"dkCl", "Darker Color"}, {"", ""},
    {"lite", "Lighten"}, {"scrn", "Screen"}, {"div ", "Color Dodge"}, {"lddg", "Linear Dodge (Add)"}, {"lgCl", "Lighter Color"}, {"", ""},
    {"over", "Overlay"}, {"sLit", "Soft Light"}, {"hLit", "Hard Light"}, {"vLit", "Vivid Light"}, {"lLit", "Linear Light"}, {"pLit", "Pin Light"}, {"hMix", "Hard Mix"}, {"", ""},
    {"diff", "Difference"}, {"smud", "Exclusion"}, {"fsub", "Subtract"}, {"fdiv", "Divide"}, {"", ""},
    {"hue ", "Hue"}, {"sat ", "Saturation"}, {"colr", "Color"}, {"lum ", "Luminosity"}, {"pass", "Pass Through"}}};

const Json& adjustTypes() {
    static const Json all = [] { auto j = Json::parse(qd_photo_adjustments_json()); return j ? std::move(*j) : Json::array(); }();
    return all;
}
const Json* adjustType(const std::string& id) {
    for (const Json& t : adjustTypes().asArray())
        if (t.at("id").asString() == id) return &t;
    return nullptr;
}
std::string effectName(const std::string& id) {
    static const Json all = [] { auto j = Json::parse(qd_photo_effects_json()); return j ? std::move(*j) : Json::array(); }();
    for (const Json& e : all.asArray())
        if (e.at("id").asString() == id) return e.at("label").asString();
    return id;
}
std::string iconOf(const std::string& type) { return type == "mixer" ? "mixer" : type == "selective" ? "swatches" : type == "lookup" ? "obj-b" : type == "gradientMap" ? "gradient-map" : type == "filter" ? "photo-filter" : type; }
}  // namespace

std::string Editor::blendName(const std::string& key) {
    for (const auto& [k, n] : kBlend)
        if (key == k) return n;
    return "Normal";
}
std::vector<Row> Editor::blendRows(const std::string& now, bool group) {
    std::vector<Row> rows;
    for (const auto& [k, n] : kBlend) {
        if (std::string_view(k) == "pass" && !group) continue;
        Row q;
        q.separator = !*k;
        q.label = n;
        q.ui = k;
        q.check = now == k && *k ? "on" : "";
        rows.push_back(q);
    }
    return rows;
}

// ---------------------------------------------------------------- colour
void Editor::drawColour(const Rect& r) {
    // The two colours, the square, the hue; the numbers beside them for who asked for them in the panel's menu.
    const bool fields = turnedOn("color.fields");
    const Rect back{r.x + 21, r.y + 21, 20, 20}, front{r.x + 10, r.y + 10, 20, 20};
    swatch(back, m_back, 4);
    Hit& bh = hit(back, "colour.back");
    bh.tip = "Background colour: " + m_back;
    bh.down = [this](const Mouse&) { std::swap(m_front, m_back); setColour(m_front); };
    m_c->fillRoundRect({front.x - 2, front.y - 2, front.w + 4, front.h + 4}, 5, C::panel);
    swatch(front, m_front, 4);
    hit(front, "colour.front").tip = "Foreground colour: " + m_front;
    const Rect sq{r.x + 52, r.y + 10, r.w - 52 - 12 - 26 - (fields ? 104 : 0), r.h - 20};
    const int w = std::max(2, static_cast<int>(sq.w)), h = std::max(2, static_cast<int>(sq.h));
    std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * h * 4);
    // The square: white to the hue across, to black down.
    const double k = std::fmod(m_hsb[0], 360.0) / 60, f = k - std::floor(k);
    const std::array<std::array<double, 3>, 6> edge{{{1, f, 0}, {1 - f, 1, 0}, {0, 1, f}, {0, 1 - f, 1}, {f, 0, 1}, {1, 0, 1 - f}}};
    const auto& hue = edge[static_cast<std::size_t>(k) % 6];
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double s = static_cast<double>(x) / (w - 1), b = 1 - static_cast<double>(y) / (h - 1);
            std::uint8_t* p = px.data() + (static_cast<std::size_t>(y) * w + x) * 4;
            for (std::size_t c = 0; c < 3; ++c) p[c] = static_cast<std::uint8_t>((1 - s + s * hue[c]) * b * 255 + 0.5);
            p[3] = 255;
        }
    m_c->drawImage(px.data(), w, h, w * 4, sq);
    m_c->strokeRect(sq, 1, C::pillRing);
    const float cx = sq.x + static_cast<float>(m_hsb[1]) * sq.w, cy = sq.y + static_cast<float>(1 - m_hsb[2]) * sq.h;
    {
        const Painter::Plain plain(m_painter);
        m_c->pushClip({sq.x - 7, sq.y - 7, sq.w + 14, sq.h + 14});
        m_c->fillRoundRect({cx - 7, cy - 7, 14, 14}, 7, rgba(0x000000AA));
        m_c->fillRoundRect({cx - 6, cy - 6, 12, 12}, 6, C::white);
        swatch({cx - 4, cy - 4, 8, 8}, m_front, 4);
        m_c->popClip();
    }
    Hit& q = hit(sq, "colour.square", Cursor::Cross);
    q.down = q.drag = [this, sq](const Mouse& m) { setHsb(m_hsb[0], (m.x - sq.x) / sq.w, 1 - (m.y - sq.y) / sq.h); };

    const Rect bar{sq.right() + 12, sq.y, 14, sq.h};
    for (int y = 0; y < static_cast<int>(bar.h); ++y) {
        const Painter::Plain plain(m_painter);
        const auto [a, b, c] = rgbOf(hexOfHsb(360.0 * (1 - y / static_cast<double>(bar.h)), 1, 1));
        m_c->fillRect({bar.x, bar.y + static_cast<float>(y), bar.w, 1}, rgb(static_cast<std::uint32_t>(a << 16 | b << 8 | c)));
    }
    const float hy = bar.y + static_cast<float>(1 - m_hsb[0] / 360) * bar.h;
    {
        const Painter::Plain plain(m_painter);
        m_c->fillRoundRect({bar.x - 3, hy - 3, bar.w + 6, 6}, 3, C::white);
        m_c->strokeRoundRect({bar.x - 3, hy - 3, bar.w + 6, 6}, 3, 1, rgba(0x000000AA));
    }
    Hit& s = hit({bar.x - 4, bar.y, bar.w + 8, bar.h}, "colour.hue", Cursor::SizeNS);
    s.down = s.drag = [this, bar](const Mouse& m) { setHsb(360.0 * (1 - std::clamp((m.y - bar.y) / bar.h, 0.0f, 1.0f)), m_hsb[1], m_hsb[2]); };

    if (!fields) return;
    const float x = bar.right() + 12, wide = r.right() - 12 - x, rowH = 21;
    // As many boxes as stand free of each other; in a low panel the hue, seen beside them, goes first and the hex last.
    const int boxes = std::clamp(static_cast<int>((sq.h + 4) / (rowH + 4)), 1, 4);
    const float gap = boxes > 1 ? (sq.h - static_cast<float>(boxes) * rowH) / static_cast<float>(boxes - 1) : 0;
    const auto row = [&](int i) { return Rect{x, sq.y + static_cast<float>(i - 4 + boxes) * (rowH + gap), wide, rowH}; };
    if (boxes > 3) number("colour.h", "H", row(0), m_hsb[0], 0, 360, 1, "\u00B0", [this](double v, bool) { setHsb(v, m_hsb[1], m_hsb[2]); });
    if (boxes > 2) number("colour.s", "S", row(1), m_hsb[1] * 100, 0, 100, 1, "%", [this](double v, bool) { setHsb(m_hsb[0], v / 100, m_hsb[2]); });
    if (boxes > 1) number("colour.b", "B", row(2), m_hsb[2] * 100, 0, 100, 1, "%", [this](double v, bool) { setHsb(m_hsb[0], m_hsb[1], v / 100); });
    textField("colour.hex", row(3), m_front, [this](const std::string& t, bool) {
        std::string v = t;
        if (!v.empty() && v[0] != '#') v = "#" + v;
        if (v.size() == 4) v = {'#', v[1], v[1], v[2], v[2], v[3], v[3]};
        if (v.size() == 7 && v.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) setColour(v);
    }, {}, true);
}

void Editor::drawSwatches(const Rect& r) {
    constexpr std::array<const char*, 36> all{"#000000", "#3B3B3B", "#6E6E6E", "#A3A3A3", "#D6D6D6", "#FFFFFF", "#7A1F1F", "#C62828", "#EF5350", "#FFAB91", "#8A4B08", "#E06400",
                                              "#FB8C00", "#FFCC80", "#8D6E00", "#F9A825", "#FFEB3B", "#FFF59D", "#1B5E20", "#2E9E48", "#7CCB5A", "#C5E1A5", "#004D40", "#14B8A6",
                                              "#80DEEA", "#0D47A1", "#3D6BFC", "#90CAF9", "#311B92", "#6A4CE0", "#B39DDB", "#880E4F", "#D81B60", "#F48FB1", "#4E342E", "#BCAAA4"};
    const float s = 19, gap = (r.w - 24 - 12 * s) / 11;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Rect b{r.x + 12 + static_cast<float>(i % 12) * (s + gap), r.y + 12 + static_cast<float>(i / 12) * (s + gap + 3), s, s};
        if (b.bottom() > r.bottom() - 4) break;
        const std::string id = "swatch:" + std::to_string(i);
        swatch(b, all[i], 4);
        if (hot(id) || m_front == all[i]) m_c->strokeRoundRect({b.x - 2, b.y - 2, b.w + 4, b.h + 4}, 6, 1.5f, m_front == all[i] ? C::accent : C::textMuted);
        Hit& h = hit(b, id);
        h.tip = all[i];
        h.down = [this, c = all[i]](const Mouse& m) { setColour(c, m.button == 1 || (m.mods & ModCtrl)); };
    }
}

// ---------------------------------------------------------------- properties
void Editor::curveBox(const std::string& id, const Rect& r, const std::vector<std::array<float, 2>>& points, std::function<void(std::vector<std::array<float, 2>>, bool)> set) {
    m_c->fillRoundRect(r, 5, ControlInk::field);
    for (int i = 1; i < 4; ++i) {
        const float t = static_cast<float>(i) / 4;
        m_c->line({r.x + r.w * t, r.y}, {r.x + r.w * t, r.bottom()}, 1, C::fieldRing);
        m_c->line({r.x, r.y + r.h * t}, {r.right(), r.y + r.h * t}, 1, C::fieldRing);
    }
    m_c->polyline({{r.x, r.bottom()}, {r.right(), r.y}}, 1, C::trackSplit);
    // The same curve the engine runs: a natural cubic through the points, flat past the ends.
    const std::size_t n = points.size();
    std::vector<double> m(n, 0), u(n, 0);
    for (std::size_t i = 1; i + 1 < n; ++i) {
        const double w = std::max(1e-3f, points[i + 1][0] - points[i - 1][0]), a = std::max(1e-3f, points[i][0] - points[i - 1][0]), b = std::max(1e-3f, points[i + 1][0] - points[i][0]), s = a / w, q = s * m[i - 1] + 2;
        m[i] = (s - 1) / q;
        u[i] = (6 * ((points[i + 1][1] - points[i][1]) / b - (points[i][1] - points[i - 1][1]) / a) / w - s * u[i - 1]) / q;
    }
    for (std::size_t i = n > 1 ? n - 1 : 0; i-- > 0;) m[i] = m[i] * m[i + 1] + u[i];
    const auto curve = [&](double v) {
        if (n < 2) return v;
        if (v <= points[0][0]) return static_cast<double>(points[0][1]);
        if (v >= points[n - 1][0]) return static_cast<double>(points[n - 1][1]);
        std::size_t k = 1;
        while (k + 1 < n && points[k][0] < v) ++k;
        const double h = std::max(1e-3f, points[k][0] - points[k - 1][0]), a = (points[k][0] - v) / h, b = 1 - a;
        return a * points[k - 1][1] + b * points[k][1] + ((a * a * a - a) * m[k - 1] + (b * b * b - b) * m[k]) * h * h / 6;
    };
    std::vector<Canvas::Point> line;
    for (int i = 0; i <= 64; ++i) {
        const double v = i * 255 / 64.0;
        line.push_back({r.x + static_cast<float>(v / 255) * r.w, r.bottom() - static_cast<float>(std::clamp(curve(v), 0.0, 255.0) / 255) * r.h});
    }
    m_c->polyline(line, 1.6f, C::textStrong);
    for (const auto& [x, y] : points) {
        const float px = r.x + x / 255 * r.w, py = r.bottom() - y / 255 * r.h;
        m_c->fillRoundRect({px - 4, py - 4, 8, 8}, 4, C::accent);
        m_c->fillRoundRect({px - 2.5f, py - 2.5f, 5, 5}, 2.5f, C::onAccent);
    }
    const auto value = [r](const Mouse& k) { return std::array<float, 2>{std::clamp((k.x - r.x) / r.w * 255, 0.0f, 255.0f), std::clamp((r.bottom() - k.y) / r.h * 255, 0.0f, 255.0f)}; };
    Hit& h = hit({r.x - 6, r.y - 6, r.w + 12, r.h + 12}, id, Cursor::Cross);
    h.tip = "Click to add a point, drag it out to remove it";
    // Which point is held lives across frames, because every change draws the box again.
    auto held = std::make_shared<std::pair<int, std::vector<std::array<float, 2>>>>(-1, points);
    h.down = [=](const Mouse& k) {
        auto& [at, p] = *held;
        const auto v = value(k);
        at = -1;
        for (std::size_t i = 0; i < p.size(); ++i)
            if (std::fabs(p[i][0] - v[0]) / 255 * r.w < 9 && std::fabs(p[i][1] - v[1]) / 255 * r.h < 14) at = static_cast<int>(i);
        if (at < 0 && p.size() < 16) {
            const auto where = std::ranges::find_if(p, [&](const auto& q) { return q[0] > v[0]; });
            at = static_cast<int>(where - p.begin());
            p.insert(where, v);
            set(p, true);
        }
    };
    h.drag = [=](const Mouse& k) {
        auto& [at, p] = *held;
        if (at < 0) return;
        const auto i = static_cast<std::size_t>(at);
        const bool out = k.y < r.y - 26 || k.y > r.bottom() + 26;
        if (out && i > 0 && i + 1 < p.size()) { p.erase(p.begin() + at); at = -1; set(p, true); return; }
        const auto v = value(k);
        p[i] = {std::clamp(v[0], i ? p[i - 1][0] + 2 : 0.0f, i + 1 < p.size() ? p[i + 1][0] - 2 : 255.0f), v[1]};
        set(p, true);
    };
    h.up = [=](const Mouse&) { set(held->second, false); };
}

void Editor::fontMenu(float x, float y, std::function<void(const std::string&)> pick) {
    std::vector<Row> rows;
    if (auto f = Json::parse(qd_fonts_json()); f && f->isArray())
        for (const Json& n : f->asArray()) { Row k; k.label = n.asString(); k.check = k.label == typeNow().at("family").asString() ? "on" : ""; rows.push_back(std::move(k)); }
    openMenu(std::move(rows), x, y, [pick = std::move(pick)](const Row& k) { pick(k.label); });
}

// With no layer chosen: the picture itself, and what it is measured in.
void Editor::drawDocumentProperties(const Rect& r) {
    const float x = r.x + 12, w = r.w - 24, half = (w - 8) / 2, start = r.y + 8 - m_propScroll;
    float y = start;
    icon("file", {x, y + 2, 18, 18}, C::text);
    text("Document Properties", {x + 26, y, w - 26, 22}, 12.5f, C::textStrong, 500);
    y += 30;
    m_c->fillRect({r.x, y, r.w, 1}, C::divider);
    y += 8;
    const double W = m_info.at("width").asNumber(), H = m_info.at("height").asNumber(), ppi = m_info.at("ppi").asNumber(72);
    const auto section = [&](const char* id, const char* name) {  // a heading that folds what is under it
        const std::string key = std::string("doc.") + id;
        const bool open = std::ranges::find(m_folded, key) == m_folded.end();
        lit({x - 6, y, w + 12, 24}, kSmall.radius, key);
        icon(open ? "chevron-down" : "chevron-right", {x, y + 7, 10, 10}, C::textMuted);
        text(name, {x + 18, y, w - 18, 24}, 12.5f, C::text, 600);
        hit({x - 6, y, w + 12, 24}, key).down = [this, key, open](const Mouse&) { if (open) m_folded.push_back(key); else std::erase(m_folded, key); };
        y += 30;
        return open;
    };
    if (section("canvas", "Canvas")) {
        const auto to = [this](double nw, double nh) { run("image.canvas", object({{"w", Json(nw)}, {"h", Json(nh)}})); };
        const float left = x + 34, box = (w - 34 - 8) / 2;
        iconButton("doc.keep", "chain", {x, y + 17, 26, 26}, "Keep the shape", [this] { m_docKeep = !m_docKeep; }, m_docKeep, {}, 16);
        number("doc.w", "W", {left, y, box, 26}, W, 1, 30000, 1, "px", [this, to, W, H](double v, bool live) { if (!live) to(v, m_docKeep ? std::max(1.0, std::round(H * v / W)) : H); });
        number("doc.x", "X", {left + box + 8, y, box, 26}, 0, 0, 0, 1, "px", [](double, bool) {});
        y += 33;
        number("doc.h", "H", {left, y, box, 26}, H, 1, 30000, 1, "px", [this, to, W, H](double v, bool live) { if (!live) to(m_docKeep ? std::max(1.0, std::round(W * v / H)) : W, v); });
        number("doc.y", "Y", {left + box + 8, y, box, 26}, 0, 0, 0, 1, "px", [](double, bool) {});
        y += 34;
        iconButton("doc.portrait", "portrait", {left, y, 28, 26}, "Portrait", [to, W, H] { if (W > H) to(H, W); }, H > W, {}, 18);
        iconButton("doc.landscape", "landscape", {left + 32, y, 28, 26}, "Landscape", [to, W, H] { if (H > W) to(H, W); }, W > H, {}, 18);
        y += 34;
        number("doc.ppi", "Resolution", {x, y, w, 26}, ppi, 1, 2400, 1, "ppi", [this](double v, bool live) { if (!live) run("image.resolution", object({{"ppi", Json(v)}})); });
        y += 34;
        text("Mode", {x, y, 60, 26}, 12, C::textMuted);
        dropdown("doc.mode", "RGB Color", {x + 74, y, w - 74, 26}, {}, "Only RGB, 8 bits a channel, in this version");
        y += 32;
        text(trimmed(W / ppi * 2.54, 1) + " \u00D7 " + trimmed(H / ppi * 2.54, 1) + " cm printed", {x, y, w, 18}, 11.5f, C::textMuted);
        y += 28;
    }
    if (!section("rulers", "Rulers & Grids")) return;
    const std::string unit = setting("units.rulers");
    const std::array<std::pair<const char*, const char*>, 7> units{{{"px", "Pixels"}, {"in", "Inches"}, {"cm", "Centimeters"}, {"mm", "Millimeters"}, {"pt", "Points"}, {"pc", "Picas"}, {"%", "Percent"}}};
    std::string shown = unit;
    for (const auto& [k, n] : units) if (unit == k) shown = n;
    const Rect b{x, y, half, 26};
    dropdown("doc.units", shown, b, [this, b, units] {
        std::vector<Row> rows;
        for (const auto& [k, n] : units) { Row q; q.label = n; q.ui = k; q.check = setting("units.rulers") == k ? "on" : ""; rows.push_back(q); }
        openMenu(rows, b.x, b.bottom() + 4, [this](const Row& q) { set("units.rulers", q.ui); });
    });
    iconButton("doc.rulers", "rulers", {x + half + 8, y, 28, 26}, "Rulers  (Ctrl+R)", [this] { act("view.rulers"); }, m_rulers);
    iconButton("doc.grid", "swatches", {x + half + 39, y, 28, 26}, "Grid  (Ctrl+')", [this] { act("view.grid"); }, m_grid);
    y += 34;
    hit(r, "properties.wheel").wheel = [this](float t) { scroll(m_propScroll, t, 40); };
    std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());
    scrollbar("properties.scroll", {r.x, r.y + 2, r.w, r.h - 4}, y - start + 10, m_propScroll);
}

void Editor::drawProperties(const Rect& r) {
    const Json* a = activeLayer();
    if (!a && m_docs.empty()) { text("Open a picture to see its properties.", {r.x + 12, r.y + 12, r.w - 24, 20}, 12, C::textFaint); return; }
    if (!a) { drawDocumentProperties(r); return; }
    const std::string kind = a->at("kind").asString();
    const auto id = static_cast<double>(a->at("id").asNumber());
    const float x = r.x + 12, w = r.w - 24, start = r.y + 10 - m_propScroll;
    float y = start;
    const auto title = [&](std::string_view iconName, std::string_view s) {
        icon(iconName, {x, y + 3, 16, 16}, C::text);
        text(s, {x + 24, y, w - 24, 22}, 12.5f, C::textStrong, 500);
        y += 30;
    };
    const auto head = [&](std::string_view s) { text(s, {x, y, w, 20}, 12, C::text, 600); y += 25; };
    const auto pair = [&](auto&& left, auto&& right) { const float half = (w - 8) / 2; left(Rect{x, y, half, 26}); right(Rect{x + half + 8, y, half, 26}); y += 33; };

    if (kind == "adjustment") {
        const std::string type = a->at("adjust").at("type").asString();
        const Json* t = adjustType(type);
        if (!t) return;
        title(iconOf(type), t->at("label").asString());
        const auto send = [this, id](const std::string& key, Json v, bool live) { Json j = object({{"id", Json(id)}}); j[key] = std::move(v); if (live) j["live"] = Json(true); run("adjust.set", j); };
        if (t->at("curve").asBool()) {
            std::vector<std::array<float, 2>> p;
            for (const Json& q : a->at("adjust").at("points").asArray()) p.push_back({static_cast<float>(q.asArray()[0].asNumber()), static_cast<float>(q.asArray()[1].asNumber())});
            const float side = std::min(w, 176.0f);
            curveBox("curve", {x + (w - side) / 2, y, side, side}, p, [send](std::vector<std::array<float, 2>> q, bool live) {
                Json list = Json::array();
                for (const auto& [px, py] : q) list.push(Json(Json::Array{Json(px), Json(py)}));
                send("points", std::move(list), live);
            });
            y += side + 14;
        }
        if (t->at("table").asBool()) {
            const std::string name = a->at("adjust").contains("tableName") ? a->at("adjust").at("tableName").asString() : std::string();
            text(name.empty() ? "No table yet: a .cube file says what each colour becomes." : name, {x, y, w, 22}, 12, name.empty() ? C::textFaint : C::text);
            y += 28;
            button("adj:table", "Load 3D LUT\u2026", {x, y, 124, 28}, [this, send] {
                const std::string path = m_host.openTable();
                if (path.empty()) return;
                std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
                const std::string all((std::istreambuf_iterator<char>(in)), {});
                send("table", Json(all), false);
                if (const Json* l = activeLayer(); l && !l->at("adjust").contains("tableName")) say("That file is not a 3D table this program can read");
            });
            y += 38;
        }
        std::string part;
        if (t->contains("parts")) {
            const Json::Array& parts = t->at("parts").asArray();
            part = m_adjustPart.contains(type) ? m_adjustPart[type] : parts.front().asArray()[0].asString();
            // Mixed to grey there is one row, and it is the grey one.
            if (type == "mixer") { const bool mono = a->at("adjust").at("mono").asNumber() >= 0.5; if (mono) part = "grey"; else if (part == "grey") part = "red"; }
            std::string shown;
            for (const Json& p : parts) if (p.asArray()[0].asString() == part) shown = p.asArray()[1].asString();
            const Rect b{x, y, w, 28};
            dropdown("adj:part", shown, b, [this, b, type, parts, part] {
                std::vector<Row> rows;
                for (const Json& p : parts) { Row q; q.label = p.asArray()[1].asString(); q.ui = p.asArray()[0].asString(); q.check = q.ui == part ? "on" : ""; rows.push_back(q); }
                openMenu(rows, b.x, b.bottom() + 4, [this, type](const Row& q) { m_adjustPart[type] = q.ui; });
            });
            y += 36;
        }
        for (const Json& v : t->at("values").asArray()) {
            if (t->contains("parts") && v.at("unit").asString() != "on" && (v.contains("channel") ? v.at("channel").asString() : std::string()) != part) continue;
            const std::string name = v.at("name").asString(), unit = v.at("unit").asString();
            const double now = a->at("adjust").at(name).asNumber(), lo = v.at("min").asNumber(), hi = v.at("max").asNumber();
            if (unit == "on") {
                checkbox("adj:" + name, v.at("label").asString(), x, y, 22, now >= 0.5, [this, send, name, now, id, plain = a->at("adjust").contains("saturation") && a->at("adjust").at("saturation").asNumber() == 0] {
                    if (name == "colorize" && now < 0.5 && plain) run("adjust.set", object({{"id", Json(id)}, {"colorize", Json(1)}, {"saturation", Json(25)}}));  // a colour to see, as it is with others
                    else send(name, Json(now >= 0.5 ? 0 : 1), false);
                });
                y += 30;
                continue;
            }
            const bool fine = hi - lo <= 45;
            text(v.at("label").asString(), {x, y, w - 74, 22}, 12, C::textMuted);
            number("adj:" + name, "", {x + w - 66, y, 66, 22}, now, lo, hi, fine ? 0.1 : 1, unit, [send, name](double k, bool live) { send(name, Json(k), live); }, fine ? 2 : 0);
            slider("adjs:" + name, {x - 6, y + 23, w + 12, 18}, now, lo, hi, [send, name, fine](double k, bool live) { send(name, Json(fine ? std::round(k * 100) / 100 : std::round(k)), live); });
            y += 46;
        }
        const int colours = static_cast<int>(t->at("colours").asNumber());
        for (int i = 0; i < colours; ++i) {
            const char* key = colours == 2 && i == 0 ? "dark" : "light";
            const std::string c = a->at("adjust").at(key).asString();
            text(colours == 1 ? "Colour" : i ? "Highlights" : "Shadows", {x, y, 90, 26}, 12, C::textMuted);
            swatch({x + 90, y + 2, 34, 22}, c, 4);
            button(std::string("adjc:") + key, "Use foreground", {x + w - 118, y, 118, 26}, [this, send, k = std::string(key)] { send(k, Json(m_front), false); });
            y += 34;
        }
        button("adj:reset", "Reset", {x, y + 2, 76, 26}, [this, id, type] {
            const Json* k = adjustType(type);
            Json j = object({{"id", Json(id)}});
            for (const Json& v : k->at("values").asArray()) j[v.at("name").asString()] = v.at("start");
            if (k->at("curve").asBool()) { Json p = Json::array(); p.push(Json(Json::Array{Json(0), Json(0)})); p.push(Json(Json::Array{Json(255), Json(255)})); j["points"] = p; }
            run("adjust.set", j);
        });
        y += 40;
    } else if (kind == "text") {
        title("type", "Type Layer");
        const auto section = [&](const char* key, const char* name) {
            const bool open = std::ranges::find(m_folded, key) == m_folded.end();
            lit({x - 6, y, w + 12, 24}, kSmall.radius, key);
            icon(open ? "chevron-down" : "chevron-right", {x, y + 7, 10, 10}, C::textMuted);
            text(name, {x + 18, y, w - 18, 24}, 12.5f, C::text, 600);
            hit({x - 6, y, w + 12, 24}, key).down = [this, key = std::string(key), open](const Mouse&) { if (open) m_folded.push_back(key); else std::erase(m_folded, key); redraw(); };
            y += 30;
            return open;
        };
        if (section("text.letters", "Character")) y = typeLetters("text.", x, y, w) + 4;
        if (section("text.lines", "Paragraph")) y = typeParagraph("text.", x, y, w) + 4;
        if (section("text.more", "Type Options")) {
            button("text.shape", "Convert to Shape", {x, y, w, 26}, [this] { finishTool(true); run("text.shape"); });
            y += 32;
            button("text.warp", "Warp Text\u2026", {x, y, w, 26}, [this] { act("type.warp"); });
            y += 34;
        }
    } else if (kind == "shape") {
        const Json& s = a->at("shape");
        const std::string what = s.at("shape").asString();
        title(what == "ellipse" ? "ellipse" : what == "line" ? "line" : "rect", what == "ellipse" ? "Ellipse" : what == "line" ? "Line" : what == "path" ? "Shape" : "Rectangle");
        const auto send = [this, id](const std::string& key, Json v, bool live) { Json j = object({{"id", Json(id)}}); j[key] = std::move(v); if (live) j["live"] = Json(true); run("shape.set", j); };
        const auto colour = [&](const char* key, const char* name, const Rect& b) {
            text(name, {b.x, b.y, 50, b.h}, 12, C::textMuted);
            const Rect q{b.x + 52, b.y + 2, b.w - 52, 22};
            swatch(q, s.at(key).asString(), 4);
            Hit& h = hit(q, std::string("shape.") + key);
            h.tip = "Give it the foreground colour";
            h.down = [this, send, k = std::string(key)](const Mouse&) { send(k, Json(m_front), false); };
        };
        pair([&](const Rect& b) { if (what != "line") colour("fillColour", "Fill", b); else colour("stroke", "Line", b); }, [&](const Rect& b) { if (what != "line") colour("stroke", "Stroke", b); });
        pair([&](const Rect& b) { number("shape.width", "Stroke", b, s.at("strokeWidth").asNumber(), 0, 1000, 1, "px", [send](double v, bool live) { send("strokeWidth", Json(v), live); }, 1); },
             [&](const Rect& b) { if (what == "rectangle") number("shape.radius", "Radius", b, s.at("radius").asNumber(), 0, 5000, 1, "px", [send](double v, bool live) { send("radius", Json(v), live); }, 1); });
        if (what != "line") {
            checkbox("shape.filled", "Fill the shape", x, y, 24, s.at("filled").asBool(), [send, on = s.at("filled").asBool()] { send("filled", Json(!on), false); });
            y += 32;
        }
    } else {
        title(kind == "group" ? "group" : kind == "smart" ? "smart-object" : "image", kind == "group" ? "Group" : kind == "smart" ? "Embedded smart object" : "Pixel layer");
    }

    if (kind != "adjustment" && m_info.contains("bounds")) {
        const Json& b = m_info.at("bounds");
        const auto n = [&](std::size_t i) { return b.asArray()[i].asNumber(); };
        if (n(2) > 0) {
            head("Transform");
            const auto size = [&](std::size_t axis) { return [this, was = n(axis + 2)](double v, bool live) { if (!live && was > 0) run("layer.turn", object({{"scaleX", Json(v / was)}, {"scaleY", Json(v / was)}})); }; };
            const auto move = [&](const char* key, std::size_t axis) { return [this, key = std::string(key), was = n(axis)](double v, bool live) { if (!live && v != was) { Json j = Json::object(); j[key] = Json(v - was); run("layer.nudge", j); } }; };
            pair([&](const Rect& q) { number("prop.w", "W", q, n(2), 1, 300000, 1, "px", size(0)); }, [&](const Rect& q) { number("prop.h", "H", q, n(3), 1, 300000, 1, "px", size(1)); });
            pair([&](const Rect& q) { number("prop.x", "X", q, n(0), -300000, 300000, 1, "px", move("dx", 0)); }, [&](const Rect& q) { number("prop.y", "Y", q, n(1), -300000, 300000, 1, "px", move("dy", 1)); });
            pair([&](const Rect& q) { number("prop.turn", "Turn by", q, 0, -360, 360, 1, "\u00B0", [this](double v, bool live) { if (!live && v != 0) run("layer.turn", object({{"degrees", Json(v)}})); }, 1); },
                 [&](const Rect& q) {
                     iconButton("prop.flipH", "flip-h", {q.x, q.y, 28, 26}, "Flip horizontal", [this] { run("layer.turn", object({{"scaleX", Json(-1)}})); });
                     iconButton("prop.flipV", "flip-v", {q.x + 32, q.y, 28, 26}, "Flip vertical", [this] { run("layer.turn", object({{"scaleY", Json(-1)}})); });
                 });
        }
    }
    if (a->contains("mask")) {
        head("Mask");
        const double d = a->at("mask").at("density").asNumber() * 100;
        text("Density", {x, y, 70, 22}, 12, C::textMuted);
        number("mask.density", "", {x + w - 66, y, 66, 22}, d, 0, 100, 1, "%", [this](double v, bool live) { setLayer("maskDensity", Json(v / 100), live); });
        slider("mask.slider", {x - 6, y + 23, w + 12, 18}, d, 0, 100, [this](double v, bool live) { setLayer("maskDensity", Json(std::round(v) / 100), live); });
        y += 48;
        const double soft = a->at("mask").at("feather").asNumber();
        text("Feather", {x, y, 70, 22}, 12, C::textMuted);
        number("mask.feather", "", {x + w - 66, y, 66, 22}, soft, 0, 1000, 0.5, "px", [this](double v, bool live) { setLayer("maskFeather", Json(v), live); }, 1);
        slider("mask.feather.s", {x - 6, y + 23, w + 12, 18}, std::min(soft, 250.0), 0, 250, [this](double v, bool live) { setLayer("maskFeather", Json(std::round(v * 2) / 2), live); });
        y += 48;
    }
    if (kind == "smart") {
        const Json& s = a->at("smart");
        text(std::to_string(static_cast<int>(s.at("width").asNumber())) + " \u00D7 " + std::to_string(static_cast<int>(s.at("height").asNumber())) + " px" + (s.contains("file") ? "  \u2022  " + s.at("file").asString() : std::string()), {x, y, w, 20}, 12, C::textMuted);
        y += 28;
        pair([&](const Rect& q) { button("smart.edit", "Edit contents", q, [this] { act("smart.edit"); }); }, [&](const Rect& q) { button("smart.layers", "Convert to layers", q, [this] { run("smart.layers"); }); });
    }
    if (kind == "pixel") {
        head("Quick actions");
        const std::string off = "Needs Draft AI, which is not connected to this program yet";
        pair([&](const Rect& q) { button("quick.bg", "Remove background", q, {}, false, {}, off); }, [&](const Rect& q) { button("quick.subject", "Select subject", q, {}, false, {}, off); });
    }
    hit(r, "properties.wheel").wheel = [this](float t) { scroll(m_propScroll, t, 40); };
    std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());  // under everything else here
    scrollbar("properties.scroll", {r.x, r.y + 2, r.w, r.h - 4}, y - start + 14, m_propScroll);
}

void Editor::drawAdjustments(const Rect& r) {
    text("Add an adjustment layer", {r.x + 12, r.y + 8, r.w - 24, 22}, 12, C::textMuted);
    const Json::Array& all = adjustTypes().asArray();
    const float gap = 6, w = (r.w - 24 - gap) / 2;
    const auto rows = static_cast<float>((all.size() + 1) / 2);
    const float h = std::clamp((r.h - 46 - gap * rows) / rows, 24.0f, 30.0f);
    float content = 38 + rows * (h + gap);
    const Rect body{r.x, r.y + 34, r.w, r.h - 36};
    m_c->pushClip(body);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::string id = all[i].at("id").asString(), key = "new:" + id;
        const Rect b{r.x + 12 + static_cast<float>(i % 2) * (w + gap), r.y + 36 + static_cast<float>(i / 2) * (h + gap) - m_propScroll, w, h};
        if (b.bottom() < body.y || b.y > body.bottom()) continue;
        const Pressed press(*this, photo() ? key : std::string(), b);
        m_c->fillRoundRect(b, controlSize(h).radius, hot(key) && photo() ? ControlInk::groundOver : ControlInk::ground);
        icon(iconOf(id), {b.x + 9, b.y + (h - 16) / 2, 16, 16}, photo() ? C::text : C::textOff);
        text(all[i].at("label").asString(), {b.x + 32, b.y, b.w - 36, b.h}, 12, photo() ? C::text : C::textOff);
        hit(b, key).down = [this, id](const Mouse&) { if (run("adjust.new", object({{"type", Json(id)}}))) { show("properties"); } };
    }
    m_c->popClip();
    hit(r, "adjustments.wheel").wheel = [this](float t) { scroll(m_propScroll, t, 40); };
    std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());
    scrollbar("adjustments.scroll", {r.x, r.y + 34, r.w, r.h - 38}, content - 30, m_propScroll);
}

void Editor::drawHistory(const Rect& r) {
    if (!m_info.contains("history")) return;
    const Json::Array& all = m_info.at("history").asArray();
    const Json::Array& shots = m_info.at("snapshots").asArray();
    const int at = static_cast<int>(m_info.at("historyIndex").asNumber());
    const float h = 28, foot = 36, above = static_cast<float>(shots.size()) * h + 9;
    const Rect list{r.x, r.y, r.w, r.h - foot};
    m_c->pushClip(list);
    // Which of them the History Brush brings back: a mark in the box before it, put there by a press.
    std::array<int, 2> from{0, -1};
    if (m_info.contains("historySource")) for (std::size_t i = 0; i < 2; ++i) from[i] = static_cast<int>(m_info.at("historySource").asArray()[i].asNumber());
    const auto source = [&](const Rect& b, const std::string& id, const char* what, int i, bool on) {
        const Rect k{b.x + 5, b.y + 4, 18, 18};
        if (on) icon("history-brush", {k.x + 1, k.y + 1, 16, 16}, C::textStrong);
        else { m_c->strokeRoundRect({k.x + 3, k.y + 3, 12, 12}, 2, 1, hot(id) ? C::text : C::divider); }
        Hit& h = hit(k, id);
        h.tip = "What the History Brush paints from";
        h.down = [this, what, i](const Mouse&) { run("history.source", object({{what, Json(i)}})); };
    };
    // How it was, kept for as long as it is open; then every step.
    for (std::size_t i = 0; i < shots.size(); ++i) {
        const Rect b{r.x + 6, r.y + 5 + static_cast<float>(i) * h - m_historyScroll, r.w - 18, h - 2};
        if (b.bottom() < list.y || b.y > list.bottom()) continue;
        const std::string id = "snapshot:" + std::to_string(i);
        if (m_shot == static_cast<int>(i)) m_c->fillRoundRect(b, kSmall.radius, C::accentSoft); else lit(b, kSmall.radius, id);
        icon(i == 0 ? "image" : "copy", {b.x + 30, b.y + 6, 14, 14}, C::textMuted);
        const Rect words{b.x + 52, b.y, b.w - 58, b.h};
        if (m_field && m_field->id == id + ".name") {
            fieldBox(m_field->id, {words.x - 6, b.y + 1, words.w + 6, b.h - 2}, true);
            editing(words, 12, false, 0);
            hit(words, id + ".name", Cursor::Text);
            continue;
        }
        text(shots[i].asString(), words, 12, C::text, i == 0 ? 500 : 400);
        hit(b, id).down = [this, i, id, name = shots[i].asString()](const Mouse& m) {
            if (m.twice && i > 0) {
                m_field = Field{id + ".name", name, name.size(), true, false, 1, [this, i](const std::string& t, bool done) { if (done && !t.empty()) run("snapshot.name", object({{"index", Json(static_cast<int>(i))}, {"name", Json(t)}})); }};
                return;
            }
            if (m.twice) return;  // the first press went there
            finishTool(true);
            if (run("snapshot.go", object({{"index", Json(static_cast<int>(i))}, {"label", Json(name)}}))) m_shot = static_cast<int>(i);
        };
        source(b, "snapshot:" + std::to_string(i) + ".source", "snapshot", static_cast<int>(i), from[0] == static_cast<int>(i));
    }
    m_c->fillRect({r.x + 10, r.y + above - 1 - m_historyScroll, r.w - 26, 1}, C::divider);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Rect b{r.x + 6, r.y + 5 + above + static_cast<float>(i) * h - m_historyScroll, r.w - 18, h - 2};
        if (b.bottom() < list.y || b.y > list.bottom()) continue;
        const std::string id = "history:" + std::to_string(i);
        const bool now = static_cast<int>(i) == at, later = static_cast<int>(i) > at;
        if (now && m_shot < 0) m_c->fillRoundRect(b, kSmall.radius, C::accentSoft);
        else lit(b, kSmall.radius, id);
        icon("history", {b.x + 30, b.y + 6, 14, 14}, later ? C::textOff : C::textMuted);
        text(all[i].asString(), {b.x + 52, b.y, b.w - 58, b.h}, 12, later ? C::textOff : C::text);
        hit(b, id).down = [this, i](const Mouse&) { finishTool(true); m_shot = -1; run("history.go", object({{"index", Json(static_cast<int>(i))}})); };
        source(b, "history:" + std::to_string(i) + ".source", "step", static_cast<int>(i), from[1] == static_cast<int>(i));
    }
    m_c->popClip();
    // Nothing under the foot is pressed through it.
    std::erase_if(m_nextHits, [&](const Hit& k) { return (k.id.starts_with("history:") || k.id.starts_with("snapshot:")) && k.r.y >= list.bottom(); });
    for (Hit& k : m_nextHits) if ((k.id.starts_with("history:") || k.id.starts_with("snapshot:")) && k.r.bottom() > list.bottom()) k.r.h = list.bottom() - k.r.y;
    hit(list, "history.wheel").wheel = [this](float t) { scroll(m_historyScroll, t, 40); };
    std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());
    static std::size_t count = 0;
    if (count != all.size()) { count = all.size(); m_historyScroll = 1e6f; }  // a new step is brought into view
    scrollbar("history.scroll", {r.x, r.y + 2, r.w, list.h - 4}, static_cast<float>(all.size()) * h + above + 12, m_historyScroll);
    m_c->fillRect({r.x, list.bottom(), r.w, 1}, C::divider);
    const float y = list.bottom() + 5;
    iconButton("history.document", "new-layer", {r.right() - 94, y, 26, 26}, "New document from the picture as it is now", [this] { act("history.document"); });
    iconButton("history.shot", "copy", {r.right() - 64, y, 26, 26}, "New snapshot", [this] { finishTool(true); run("snapshot.new"); });
    iconButton("history.delete", "trash", {r.right() - 34, y, 26, 26}, m_shot > 0 ? "Delete the snapshot" : "Delete this step and what came after it", [this] { panelAct("history.delete"); }, false, m_shot == 0 || (m_shot < 0 && at == 0) ? "This is where the picture begins" : "");
}

void Editor::panelAct(const std::string& what) {
    finishTool(true);
    if (what == "history.delete") {
        if (m_shot > 0) { if (run("snapshot.delete", object({{"index", Json(m_shot)}}))) m_shot = -1; }
        else run("history.delete");
    } else if (what == "snapshot.form") {
        Form f;
        f.title = "New Snapshot";
        FormItem i;
        i.kind = FormKind::Words; i.key = "name"; i.label = "Name"; i.text = "Snapshot " + std::to_string(m_info.at("snapshots").size()); f.items.push_back(i);
        i = {}; i.kind = FormKind::Choice; i.key = "from"; i.label = "From"; i.text = "document"; i.choices = {{"document", "Full Document"}, {"merged", "Merged Layers"}, {"layer", "Current Layer"}}; f.items.push_back(i);
        f.done = [this](Form& k) { return run("snapshot.new", object({{"name", Json(k.find("name")->text)}, {"from", Json(k.find("from")->text)}})); };
        openForm(std::move(f));
    }
}

// What a panel can do beside what it shows.
void Editor::panelMenu(const std::string& panel, float x, float y) {
    std::vector<Row> rows;
    const auto line = [&] { Row k; k.separator = true; rows.push_back(k); };
    if (panel == "history") {
        const auto one = [&](const char* label, const char* ui, const char* command, const char* needs = "doc", const char* key = "") { Row k; k.label = label; k.ui = ui; k.command = command; k.needs = needs; k.key = key; rows.push_back(k); };
        one("Step Forward", "", "history.redo", "redo", "Ctrl+Shift+Z");
        one("Step Backward", "", "history.undo", "undo", "Ctrl+Z");
        line();
        one("New Snapshot\u2026", "snapshot.form", "");
        one("Delete", "history.delete", "", m_shot > 0 ? "doc" : "undo");
        line();
        one("Clear History", "", "history.clear");
        one("New Document", "history.document", "");
        line();
        Row k;
        k.label = "History Options\u2026"; k.ui = "app.preferences"; k.args = object({{"page", Json("Performance")}});
        rows.push_back(k);
    } else if (panel == "brushes" || panel == "brushSettings") {
        const auto one = [&](const char* label, const char* ui, bool chosen = false, const char* check = "") { Row k; k.label = label; k.ui = ui; k.check = check; if (chosen && m_brushAt < 0) k.later = "Choose a brush first"; rows.push_back(k); };
        one("New Brush Preset\u2026", "brush.new");
        one("New Brush Group\u2026", "brush.group", true);
        line();
        one("Rename Brush\u2026", "brush.rename", true);
        one("Delete Brush\u2026", "brush.delete", true);
        line();
        one("Brush Stroke", "brush.preview", false, turnedOn("brushes.stroke") ? "on" : "");
        line();
        one("Restore Default Brushes\u2026", "brush.restore");
        one("Import Brushes\u2026", "brush.import");
        one("Export Brushes\u2026", "brush.export");
        line();
        Row k;
        k.label = panel == "brushes" ? "Brush Settings" : "Brushes"; k.ui = panel == "brushes" ? "panel.brushSettings" : "panel.brushes";
        rows.push_back(k);
    } else if (panel == "character" || panel == "paragraph" || panel == "glyphs") {  // the rows of the Type menu that go with it
        for (const Menu& m : m_spec.menus)
            for (const Row& k : m.items)
                if (k.ui == "type.warp" || k.command == "text.shape" || (panel != "glyphs" && k.items.size() > 1 && std::ranges::any_of(k.items, [](const Row& q) { return q.ui == "type.set" || q.ui == "type.feature"; }))) rows.push_back(k);
    } else if (panel == "color") {
        const bool numbers = turnedOn("color.fields");
        Row cube, fields;
        cube.label = "Hue Cube"; cube.ui = "color.fields"; cube.args = object({{"on", Json(false)}}); cube.check = numbers ? "" : "on";
        fields.label = "Hue Cube and Numbers"; fields.ui = "color.fields"; fields.args = object({{"on", Json(true)}}); fields.check = numbers ? "on" : "";
        rows = {cube, fields};
    } else if (panel == "layers") {  // the rows of the Layer menu people look for here
        const std::initializer_list<const char*> want{"layer.new", "layer.duplicate", "layer.delete", "-", "layer.newGroup", "layer.group", "-", "layer.lock", "-", "layer.clip", "style.open", "-", "layer.mergeDown", "layer.mergeVisible", "layer.flatten"};
        const auto find = [&](const auto& self, const std::vector<Row>& in, std::string_view id) -> const Row* {
            for (const Row& k : in) { if (k.command == id || (k.command.empty() && k.ui == id)) return &k; if (const Row* q = self(self, k.items, id)) return q; }
            return nullptr;
        };
        for (const std::string_view id : want) {
            if (id == "-") { if (!rows.empty() && !rows.back().separator) line(); continue; }
            for (const Menu& m : m_spec.menus) if (m.title == "Layer") if (const Row* k = find(find, m.items, id)) rows.push_back(*k);
        }
        if (!rows.empty() && rows.back().separator) rows.pop_back();
    }
    if (!rows.empty()) line();
    if (const Group* g = groupOf(panel)) {
        const auto one = [&](const char* label, const char* ui, const char* later = "") { Row k; k.label = label; k.ui = ui; k.args = object({{"panel", Json(panel)}}); k.later = later; rows.push_back(k); };
        one(g->icons ? "Put in the Dock" : "Fold Into Its Sign", "group.fold");
        one("Close", "group.closeTab", g->tabs.size() < 2 ? "It is the only one of its group: close the group" : "");
        one("Close Tab Group", "group.close");
    }
    openMenu(std::move(rows), x, y);
}

// ---------------------------------------------------------------- layers
void Editor::drawLayers(const Rect& r) {
    const Json* a = activeLayer();
    const float x = r.x + 10, w = r.w - 20;
    float y = r.y + 8;
    const std::string locked = a && a->at("locked").asBool() ? "The layer is locked" : a ? "" : "Open a picture first";
    // What the list shows: every kind, or one of them.
    {
        const std::array<std::array<const char*, 3>, 6> kinds{{{"pixel", "image", "Pixel layers"}, {"adjustment", "adjust", "Adjustment layers"}, {"text", "type", "Type layers"}, {"shape", "rect", "Shape layers"}, {"smart", "smart-object", "Smart objects"}, {"group", "group", "Groups"}}};
        const Rect by{x, y, 92, 26};
        dropdown("kind:by", m_layerByName ? "Name" : "Kind", by, [this, by] {
            Row kind, name;
            kind.label = "Kind"; kind.ui = "kind"; kind.check = m_layerByName ? "" : "on";
            name.label = "Name"; name.ui = "name"; name.check = m_layerByName ? "on" : "";
            openMenu({kind, name}, by.x, by.bottom() + 4, [this](const Row& q) { m_layerByName = q.ui == "name"; m_layerKind = "all"; m_layerFind.clear(); m_layerScroll = 0; });
        });
        float kx = x + 100;
        if (m_layerByName) textField("kind:find", {kx, y, w - 100 - 32, 26}, m_layerFind, [this](const std::string& t, bool) { m_layerFind = t; m_layerScroll = 0; }, "Part of a name");
        else for (const auto& [k, name, tip] : kinds) {
            iconButton(std::string("kind:") + k, name, {kx, y + 1, 24, 24}, tip, [this, k = std::string(k)] { m_layerKind = m_layerKind == k ? "all" : k; m_layerScroll = 0; }, m_layerKind == k, {}, 15);
            kx += (w - 100 - 30) / static_cast<float>(kinds.size());
        }
        // Lit while it hides some of the layers; pressed, all of them are there again.
        const bool some = m_layerKind != "all" || !m_layerFind.empty();
        const float lit = flow("kind:lit", some ? 1.0f : 0.0f);
        const Rect sw{x + w - 13, y + 3, 9, 20};
        m_c->fillRoundRect(sw, 4.5f, C::control);
        m_c->fillRoundRect({sw.x + 1, sw.y + 1 + 11 * (1 - lit), 7, 7}, 3.5f, some ? C::accent : C::textMuted);
        Hit& off = hit({sw.x - 5, y, 19, 26}, "kind:off");
        off.tip = some ? "Show every layer" : "The filter is off";
        off.down = [this](const Mouse&) { m_layerKind = "all"; m_layerFind.clear(); };
        y += 32;
    }
    const std::string blend = a ? blendName(a->at("blend").asString()) : "Normal";
    dropdown("blend", blend, {x, y, w - 120, 26}, [this, x, y, group = a && a->at("kind").asString() == "group", now = a ? a->at("blend").asString() : std::string()] {
        openMenu(blendRows(now, group), x, y + 30, [this](const Row& q) { setLayer("blend", Json(q.ui)); });
    }, locked);
    number("opacity", "Opacity", {x + w - 112, y, 112, 26}, a ? a->at("opacity").asNumber() * 100 : 100, 0, 100, 1, "%", [this](double v, bool live) { if (photo()) setLayer("opacity", Json(v / 100), live); });
    y += 34;
    text("Lock:", {x, y, 34, 24}, 12, C::textMuted);
    float ix = x + 38;
    const bool la = a && a->at("lockAlpha").asBool(), lk = a && a->at("locked").asBool();
    const auto lock = [&](const char* id, const char* name, const char* tip, std::function<void()> go, bool on, const char* off = "") { iconButton(id, name, {ix, y, 24, 24}, tip, std::move(go), on, off, 15); ix += 26; };
    lock("lock.alpha", "lock-alpha", "Lock transparent pixels", [this, la] { if (photo()) setLayer("lockAlpha", Json(!la)); }, la);
    lock("lock.pixels", "brush", "Lock image pixels", {}, false, "Not in this version yet");
    lock("lock.place", "move", "Lock position", {}, false, "Not in this version yet");
    lock("lock.artboard", "lock-artboard", "Prevent auto-nesting into and out of artboards", {}, false, "Not in this version yet");
    lock("lock.all", "lock", "Lock the layer  (Ctrl+/)", [this, lk] { if (photo()) setLayer("locked", Json(!lk)); }, lk);
    number("fill", "Fill", {x + w - 112, y - 1, 112, 26}, a ? a->at("fill").asNumber() * 100 : 100, 0, 100, 1, "%", [this](double v, bool live) { if (photo()) setLayer("fill", Json(v / 100), live); });
    y += 33;
    m_c->fillRect({r.x, y, r.w, 1}, C::divider);
    y += 1;

    const float foot = 30, rowH = 34;
    const Rect list{r.x, y, r.w, r.bottom() - foot - y};
    m_c->pushClip(list);
    std::vector<std::uint32_t> chosen;
    if (m_info.contains("selected"))
        for (const Json& s : m_info.at("selected").asArray()) chosen.push_back(static_cast<std::uint32_t>(s.asNumber()));
    const std::uint32_t front = a ? static_cast<std::uint32_t>(a->at("id").asNumber()) : 0;
    const bool onMask = m_info.at("onMask").asBool();
    const float dragY = m_layerDrag ? m_layerDrag->second : 0;
    float dropLine = -1, next = list.y + 4 - m_layerScroll;
    constexpr float kFx = 24;
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        const LayerRow& q = m_rows[i];
        const Json& l = *q.j;
        if (m_layerKind != "all" && l.at("kind").asString() != m_layerKind) continue;
        if (!m_layerFind.empty() && lower(l.at("name").asString()).find(lower(m_layerFind)) == std::string::npos) continue;
        const Rect b{list.x + 5, next, list.w - 17, rowH - 2};
        const bool styled = l.contains("effects"), folded = std::ranges::find(m_fxFolded, q.id) != m_fxFolded.end();
        const float under = styled && !folded ? kFx * static_cast<float>(l.at("effects").at("list").size() + 1) + 2 : 0, filters = smartLines(l);
        next += rowH + under + filters;
        if (m_layerDrag && dragY >= b.y && dragY < b.y + rowH) {
            // Above the middle: over this row. Below: under it, or into an open group.
            const bool above = dragY < b.y + rowH / 2, into = !above && l.contains("children") && l.at("open").asBool();
            m_dropAt = into ? std::array<double, 2>{static_cast<double>(q.id), 1e6} : std::array<double, 2>{static_cast<double>(q.parent), static_cast<double>(q.index + (above ? 1 : 0))};
            dropLine = above ? b.y - 2 : b.y + rowH - 2;
        }
        if (b.bottom() + under + filters < list.y || b.y > list.bottom()) continue;
        const std::string id = "layer:" + std::to_string(q.id);
        const bool on = std::ranges::find(chosen, q.id) != chosen.end(), visible = l.at("visible").asBool();
        if (on) m_c->fillRoundRect(b, kSmall.radius, C::controlRaised);
        else if (m_hot == id || m_hot.starts_with(id + ".")) m_c->fillRoundRect(b, kSmall.radius, C::hoverFill);  // its eye, mask and name are the row too

        Hit& h = hit(b, id);
        h.down = [this, k = q.id, smart = l.contains("smart"), sign = l.at("kind").asString() == "text" || l.contains("smart") ? b.x + 74 + static_cast<float>(q.depth) * 14 + (l.at("clipped").asBool() ? 18 : 0) : 0](const Mouse& m) {
            if (m.twice && m.x < sign) { act(smart ? "smart.edit" : "type.select"); return; }  // the T of a text: all of it, to be written over; the picture of a smart object: what it holds
            if (m.twice) { openStyle({}); return; }  // anywhere on the row but its name
            finishTool(true);
            if (m.mods & ModShift) {  // everything between the active layer and this one
                Json ids = Json::array();
                std::size_t from = m_rows.size(), to = from;
                const auto was = static_cast<std::uint32_t>(m_info.at("active").asNumber());
                for (std::size_t n = 0; n < m_rows.size(); ++n) { if (m_rows[n].id == was) from = n; if (m_rows[n].id == k) to = n; }
                if (from == m_rows.size()) from = to;
                for (std::size_t n = std::min(from, to); n <= std::max(from, to); ++n) if (n != from) ids.push(Json(static_cast<double>(m_rows[n].id)));
                ids.push(Json(static_cast<double>(was)));
                run("layer.select", object({{"ids", ids}}));
            } else run("layer.select", object({{"id", Json(static_cast<double>(k))}, {"add", Json((m.mods & ModCtrl) != 0)}}));
            if (m.button == 1) {
                std::vector<Row> rows;
                for (const Menu& menu : m_spec.menus)
                    if (menu.title == "Layer") rows = menu.items;
                openMenu(rows, m.x, m.y);
            }
            m_drag.sy = m.y;
        };
        h.drag = [this, k = q.id](const Mouse& m) { if (m_layerDrag || std::fabs(m.y - m_drag.sy) > 5) m_layerDrag = {k, m.y}; };
        h.up = [this](const Mouse&) {
            if (!m_layerDrag) return;
            const auto k = std::exchange(m_layerDrag, std::nullopt)->first;
            if (m_dropAt[1] >= 0) run("layer.place", object({{"id", Json(static_cast<double>(k))}, {"parent", Json(m_dropAt[0])}, {"index", Json(m_dropAt[1])}}));
            m_dropAt = {0, -1};
        };

        iconButton(id + ".eye", visible ? "eye" : "eye-off", {b.x + 3, b.y + 4, 24, 24}, visible ? "Hide the layer" : "Show the layer", [this, k = q.id, visible] { run("layer.set", object({{"id", Json(static_cast<double>(k))}, {"visible", Json(!visible)}})); }, false, {}, 15);
        float cx = b.x + 32 + static_cast<float>(q.depth) * 14;
        if (l.at("clipped").asBool()) { icon("clip", {cx, b.y + 9, 14, 14}, C::textMuted); cx += 18; }
        const std::string kind = l.at("kind").asString();
        if (kind == "group") {
            const bool open = l.at("open").asBool();
            iconButton(id + ".open", open ? "chevron-down" : "chevron-right", {cx - 2, b.y + 7, 18, 18}, open ? "Close the group" : "Open the group", [this, k = q.id, open] { run("layer.set", object({{"id", Json(static_cast<double>(k))}, {"open", Json(!open)}})); }, false, {}, 12);
            icon("group", {cx + 19, b.y + 8, 16, 16}, visible ? C::text : C::textOff);
            cx += 42;
        } else if (kind == "adjustment" || kind == "text") {
            const Rect t{cx, b.y + 4, 34, 24};
            m_c->fillRoundRect(t, 4, ControlInk::field);
            m_c->strokeRoundRect(t, 4, 1, ControlInk::border);
            icon(kind == "text" ? "type" : iconOf(l.at("adjust").at("type").asString()), {t.x + 9, t.y + 4, 16, 16}, visible ? C::text : C::textOff);
            cx += 42;
        } else {
            Thumb& t = m_thumbs[{q.id, false}];
            const float f = m_c->scale().factor();
            const int tw = static_cast<int>(34 * f), th = static_cast<int>(24 * f);
            if (t.serial != m_serial || t.px.width != tw) { t = {m_serial, {tw, th, std::vector<std::uint8_t>(static_cast<std::size_t>(tw) * th * 4)}}; qd_photo_thumbnail(photo(), q.id, 0, tw, th, t.px.rgba.data()); }
            const Rect box{cx, b.y + 4, 34, 24};
            m_c->fillRect(box, ControlInk::field);
            m_c->drawImage(t.px.rgba.data(), tw, th, tw * 4, box);
            m_c->strokeRect(box, 1, on && !onMask && q.id == front ? C::onAccent : ControlInk::border);
            if (kind == "smart") {  // its sign, in the corner
                m_c->fillRoundRect({box.right() - 12, box.bottom() - 12, 13, 13}, 2, C::bar);
                icon("smart-object", {box.right() - 11, box.bottom() - 11, 11, 11}, C::textStrong);
            }
            cx += 42;
        }
        if (l.contains("mask")) {
            Thumb& t = m_thumbs[{q.id, true}];
            const float f = m_c->scale().factor();
            const int tw = static_cast<int>(24 * f);
            if (t.serial != m_serial || t.px.width != tw) { t = {m_serial, {tw, tw, std::vector<std::uint8_t>(static_cast<std::size_t>(tw) * tw * 4)}}; qd_photo_thumbnail(photo(), q.id, 1, tw, tw, t.px.rgba.data()); }
            const Rect box{cx, b.y + 4, 24, 24};
            m_c->fillRect(box, ControlInk::field);
            m_c->drawImage(t.px.rgba.data(), tw, tw, tw * 4, box);
            m_c->strokeRect(box, 1, onMask && q.id == front ? C::onAccent : ControlInk::border);
            if (!l.at("mask").at("enabled").asBool()) m_c->polyline({{box.x + 4, box.y + 4}, {box.right() - 4, box.bottom() - 4}}, 2, C::renderRed);
            Hit& mh = hit(box, id + ".mask");
            mh.tip = "The mask: click to paint on it, Shift+click to turn it off or on";
            mh.down = [this, k = q.id, en = l.at("mask").at("enabled").asBool()](const Mouse& m) {
                if (m.mods & ModShift) run("layer.set", object({{"id", Json(static_cast<double>(k))}, {"maskEnabled", Json(!en)}}));
                else run("layer.select", object({{"id", Json(static_cast<double>(k))}, {"mask", Json(true)}}));
            };
            cx += 34;
        }
        const std::string name = l.at("name").asString(), key = id + ".name";
        const Rect n{cx, b.y + 4, b.right() - cx - (l.at("locked").asBool() ? 26 : 8) - (styled ? 38 : 0), b.h - 8};
        if (m_field && m_field->id == key) textField(key, {n.x - 6, n.y + 2, n.w + 6, n.h - 4}, name, {});
        else {
            text(name, n, 12.5f, visible ? on ? C::textStrong : C::text : C::textOff);
            Hit& nh = hit({n.x, n.y, std::min(n.w, measure(name, 12.5f) + 6), n.h}, key);
            for (const Hit& back : m_nextHits)
                if (back.id == id) { nh.down = back.down; nh.drag = back.drag; nh.up = back.up; break; }
            nh.down = [this, first = nh.down, key, name, k = q.id](const Mouse& m) {
                if (!m.twice) { if (first) first(m); return; }
                m_field = Field{key, name, name.size(), true, false, 1, [this, k](const std::string& t, bool done) { if (done && !t.empty()) run("layer.set", object({{"id", Json(static_cast<double>(k))}, {"name", Json(t)}})); }};
            };
        }
        float rx = b.right() - 8;
        if (l.at("locked").asBool()) { icon("lock", {rx - 14, b.y + 9, 14, 14}, C::textMuted); rx -= 20; }
        if (filters > 0) drawSmartLines(l, q.id, b.x + 40 + static_cast<float>(q.depth) * 14, b.y + rowH, b.right());
        if (!styled) continue;
        iconButton(id + ".fold", folded ? "chevron-right" : "chevron-down", {rx - 16, b.y + 7, 18, 18}, folded ? "List the effects" : "Fold the effects", [this, k = q.id, folded] { if (folded) std::erase(m_fxFolded, k); else m_fxFolded.push_back(k); }, false, {}, 11);
        icon("fx", {rx - 34, b.y + 9, 15, 15}, l.at("effects").at("on").asBool() && visible ? C::text : C::textOff);
        if (folded) continue;
        // Its effects under it: an eye for all of them, one for each, and a double click opens the one it is on.
        const Json::Array& fx = l.at("effects").at("list").asArray();
        const bool all = l.at("effects").at("on").asBool();
        const float fxX = b.x + 40 + static_cast<float>(q.depth) * 14;
        std::map<std::string, int> seen;
        for (std::size_t n = 0; n <= fx.size(); ++n) {
            const Rect f{fxX, b.y + rowH + filters + static_cast<float>(n) * kFx, b.right() - fxX, kFx};
            const std::string kind = n ? fx[n - 1].at("effect").asString() : std::string(), key = id + ".fx" + std::to_string(n);
            const int nth = n ? seen[kind]++ : 0;
            const bool lit = n ? fx[n - 1].at("on").asBool() : all;
            if (m_hot == key || m_hot == key + ".eye") m_c->fillRoundRect(f, 5, C::hoverFill);
            Hit& row = hit(f, key);
            row.down = [this, k = q.id, kind](const Mouse& m) {
                if (static_cast<std::uint32_t>(m_info.at("active").asNumber()) != k) run("layer.select", object({{"id", Json(static_cast<double>(k))}}));
                if (m.twice) openStyle(kind);
            };
            iconButton(key + ".eye", lit ? "eye" : "eye-off", {f.x + 2 + (n ? 14.0f : 0.0f), f.y + 2, 20, 20}, lit ? "Hide" : "Show", [this, k = q.id, kind, nth, lit] {
                const Json layer(static_cast<double>(k));
                if (kind.empty()) run("effects.show", object({{"id", layer}, {"on", Json(!lit)}}));
                else run("effect.set", object({{"id", layer}, {"effect", Json(kind)}, {"n", Json(nth)}, {"on", Json(!lit)}}));
            }, false, {}, 13);
            text(n ? effectName(kind) : "Effects", {f.x + 28 + (n ? 14.0f : 0.0f), f.y, f.right() - f.x - 34, f.h}, 12, all && lit ? C::text : C::textOff);
        }
    }
    if (dropLine >= 0) m_c->fillRoundRect({list.x + 8, dropLine, list.w - 24, 3}, 1.5f, C::accent);
    m_c->popClip();
    for (Hit& h : m_nextHits)
        if (h.id.rfind("layer:", 0) == 0) { h.wheel = [this](float t) { scroll(m_layerScroll, t, 40); }; const float t = std::max(h.r.y, list.y), e = std::min(h.r.bottom(), list.bottom()); h.r.y = t; h.r.h = std::max(0.0f, e - t); }
    scrollbar("layers.scroll", {list.x, list.y + 2, list.w, list.h - 4}, next + m_layerScroll - list.y + 6, m_layerScroll);

    // What makes and removes layers.
    m_c->fillRect({r.x, r.bottom() - foot, r.w, 1}, C::divider);
    const std::string none = photo() ? "" : "Open a picture first";
    const std::array<const char*, 7> names{"chain", "fx", "mask", "adjust", "group", "new-layer", "trash"};
    const std::array<const char*, 7> tips{"Link layers", "Layer effects", "Add a mask", "New adjustment layer", "New group", "New layer", "Delete the layer"};
    const float step = 32;
    float fx = r.right() - 10 - 7 * step + (step - 28);
    for (std::size_t i = 0; i < names.size(); ++i, fx += step) {
        const Rect b{fx, r.bottom() - foot + 2, 28, 26};
        std::string off = none;
        if (i == 0) off = "Not in this version yet";
        if (i == 2 && a && a->contains("mask")) off = "The layer already has a mask";
        iconButton(std::string("foot:") + names[i], names[i], b, tips[i], [this, i, b] {
            if (i == 1) {
                std::vector<Row> rows;
                if (const auto all = Json::parse(qd_photo_effects_json()))
                    for (const Json& e : all.value().asArray()) { Row q; q.label = e.at("label").asString() + "\u2026"; q.ui = e.at("id").asString(); rows.push_back(q); }
                openMenu(rows, b.x - 60, b.y - 9 * 26 - 14, [this](const Row& q) { openStyle(q.ui); });
            } else if (i == 2) run("mask.add", object({{"from", Json("selection")}}));
            else if (i == 3) {
                std::vector<Row> rows;
                for (const Json& t : adjustTypes().asArray()) { Row q; q.label = t.at("label").asString(); q.command = "adjust.new"; q.args = object({{"type", t.at("id")}}); rows.push_back(q); }
                openMenu(rows, b.x - 90, b.y - 13 * 26 - 14, [this](const Row& q) { if (run(q.command, q.args)) { show("properties"); } });
            } else if (i == 4) run("layer.group");
            else if (i == 5) run("layer.new");
            else if (i == 6) run("layer.delete");
        }, false, off, 17);
    }
}

}  // namespace foto

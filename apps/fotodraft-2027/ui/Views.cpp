// FotoDraft 2027 - looking at the picture: guides and what things snap to, the picture beside what it was when it was
// opened, several documents side by side, and the panels that only watch (Navigator, Histogram, Info).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"
#include "qassimz/draft_photo.h"

namespace foto {
using namespace draftui;
using qd::Json;

// ---------------------------------------------------------------- guides
Color Editor::guideColour() const {
    const std::string c = setting("guides.colour");
    return c == "green" ? C::meterGreen : c == "yellow" ? C::meterYellow : c == "red" ? C::meterRed : m_painter.tone(C::accent);
}

void Editor::drawGuides() {
    const Painter::Plain plain(m_painter);
    const Color c = guideColour();
    const auto one = [&](bool vertical, double at, Color k) {
        const auto p = toScreen(vertical ? at : 0, vertical ? 0 : at);
        if (vertical) m_c->line({p[0], m_view.y}, {p[0], m_view.bottom()}, 1, k); else m_c->line({m_view.x, p[1]}, {m_view.right(), p[1]}, 1, k);
    };
    if (m_guidesOn && m_info.contains("guides")) {
        const auto& all = m_info.at("guides").asArray();
        for (std::size_t i = 0; i < all.size(); ++i)
            if (!(m_drag.on && m_drag.tool == "guide" && m_drag.handle == static_cast<int>(i))) one(all[i].at("way").asString() != "horizontal", all[i].at("at").asNumber(), c);
    }
    if (m_drag.on && m_drag.tool == "guide") {
        const bool vertical = m_drag.mode == "vertical";
        const double at = vertical ? m_drag.x1 : m_drag.y1;
        one(vertical, at, c);
        const std::string s = (vertical ? "X " : "Y ") + trimmed(at, 0) + " px";
        const float w = measure(s, 11, 400, true) + 16;
        const Rect q{std::clamp(m_mouse.x + 14, m_view.x, m_view.right() - w - 4), std::clamp(m_mouse.y + 16, m_view.y, m_view.bottom() - 28), w, 22};
        m_c->fillRoundRect(q, 5, rgba(0x111111E6));
        text(s, q, 11, C::white, 400, 1, true);
    }
    if (m_drag.on && m_drag.moved) {  // what the thing in the hand is in line with
        if (m_alongX) one(true, *m_alongX, C::meterRed);
        if (m_alongY) one(false, *m_alongY, C::meterRed);
    }
}

int Editor::guideAt(float x, float y) const {
    if (!m_extras || !m_guidesOn || turnedOn("guides.lock") || !m_info.contains("guides")) return -1;
    const auto& all = m_info.at("guides").asArray();
    for (std::size_t i = all.size(); i-- > 0;) {
        const bool vertical = all[i].at("way").asString() != "horizontal";
        const double at = all[i].at("at").asNumber();
        const auto p = toScreen(vertical ? at : 0, vertical ? 0 : at);
        if (std::fabs(vertical ? p[0] - x : p[1] - y) <= 4) return static_cast<int>(i);
    }
    return -1;
}

// Out of a ruler, or one that is there taken hold of again.
void Editor::guideDown(int index, bool vertical, const Mouse& m) {
    if (!photo()) return;
    finishTool(true);
    land();
    const auto [x, y] = toDoc(m.x, m.y);
    m_drag = {};
    m_drag.on = true;
    m_drag.tool = "guide";
    m_drag.handle = index;
    m_drag.mode = vertical ? "vertical" : "horizontal";
    m_drag.sx = m.x;
    m_drag.sy = m.y;
    m_drag.x0 = m_drag.x1 = x;
    m_drag.y0 = m_drag.y1 = y;
    m_guidesOn = m_extras = true;
    lookForLines(false);
}
void Editor::guideDrag(const Mouse& m) {
    if (!m_drag.on || m_drag.tool != "guide") return;
    const bool vertical = m_drag.mode == "vertical";
    m_drag.moved = m_drag.moved || std::hypot(m.x - m_drag.sx, m.y - m_drag.sy) >= 2;
    auto [x, y] = toDoc(m.x, m.y);
    m_alongX.reset();
    m_alongY.reset();
    double& v = vertical ? x : y;
    if (const double step = m_rulerStep[vertical ? 0 : 1]; (m.mods & ModShift) && step > 0) v = std::round(v / step) * step;  // on the ruler's own marks
    else v = snapped(std::round(v), vertical, m.mods);
    m_drag.x1 = x;
    m_drag.y1 = y;
    redraw();
}
void Editor::guideUp(const Mouse& m) {
    if (!m_drag.on || m_drag.tool != "guide") return;
    guideDrag(m);
    const auto d = std::exchange(m_drag, {});
    m_alongX.reset();
    m_alongY.reset();
    const bool vertical = d.mode == "vertical", out = vertical ? m.x < m_view.x || m.x > m_view.right() : m.y < m_view.y || m.y > m_view.bottom();
    const Json at(vertical ? d.x1 : d.y1);
    if (d.handle < 0) { if (!out && d.moved) run("guide.add", object({{"way", Json(d.mode)}, {"at", at}})); }
    else if (out) run("guide.remove", object({{"index", Json(d.handle)}}));  // back where it came from
    else if (d.moved) run("guide.move", object({{"index", Json(d.handle)}, {"at", at}}));
    redraw();
}

void Editor::guideForm() {
    Form f;
    f.title = "New Guide";
    FormItem i;
    i.kind = FormKind::Choice; i.key = "way"; i.label = "Orientation"; i.text = "vertical"; i.choices = {{"horizontal", "Horizontal"}, {"vertical", "Vertical"}}; f.items.push_back(i);
    i = {}; i.key = "at"; i.label = "Position"; i.min = -30000; i.max = 30000; i.value = 0; f.items.push_back(i);
    i = {}; i.kind = FormKind::Choice; i.key = "unit"; i.label = "In"; i.text = setting("units.rulers"); i.choices = {{"px", "Pixels"}, {"in", "Inches"}, {"cm", "Centimeters"}, {"mm", "Millimeters"}, {"pt", "Points"}, {"pc", "Picas"}, {"%", "Percent"}}; f.items.push_back(i);
    f.done = [this](Form& k) {
        m_guidesOn = m_extras = true;
        const std::string way = k.find("way")->text;
        return run("guide.add", object({{"way", Json(way)}, {"at", Json(k.number("at") * unitPixels(k.find("unit")->text, way == "vertical"))}}));
    };
    openForm(std::move(f));
}
void Editor::guideLayoutForm() {
    m_guidesOn = m_extras = true;
    Form f;
    f.title = "New Guide Layout";
    const auto add = [&](const char* key, const char* label, double value, double most, const char* unit) { FormItem i; i.key = key; i.label = label; i.value = value; i.max = most; i.unit = unit; f.items.push_back(i); };
    const auto check = [&](const char* key, const char* label, bool on) { FormItem i; i.kind = FormKind::Check; i.key = key; i.label = label; i.value = on; f.items.push_back(i); };
    add("columns", "Columns", 3, 200, "");
    add("gutterX", "Column gutter", 20, 30000, "px");
    add("rows", "Rows", 0, 200, "");
    add("gutterY", "Row gutter", 20, 30000, "px");
    check("margins", "Margins", false);
    for (const auto& [k, n] : {std::pair{"top", "Top"}, {"left", "Left"}, {"bottom", "Bottom"}, {"right", "Right"}}) add(k, n, 0, 30000, "px");
    check("clear", "Clear existing guides", true);
    previewCommand("guide.layout", [](const Form& k) {
        Json j = Json::object();
        for (const char* n : {"columns", "rows", "gutterX", "gutterY", "top", "left", "bottom", "right"}) j[n] = Json(k.number(n));
        for (const char* n : {"margins", "clear"}) j[n] = Json(k.number(n) >= 0.5);
        return j;
    }, std::move(f));
}

double Editor::unitPixels(const std::string& unit, bool across) const {
    const double ppi = m_info.at("ppi").asNumber(72);
    return unit == "in" ? ppi : unit == "cm" ? ppi / 2.54 : unit == "mm" ? ppi / 25.4 : unit == "pt" ? ppi / 72 : unit == "pc" ? ppi / 6 : unit == "%" ? m_info.at(across ? "width" : "height").asNumber(1) / 100 : 1;
}

// ---------------------------------------------------------------- snapping
// What there is to snap to, looked for once when something is taken hold of.
void Editor::lookForLines(bool selfToo) {
    m_linesX.clear();
    m_linesY.clear();
    if (!photo() || !turnedOn("snap.on")) return;
    const double w = m_info.at("width").asNumber(), h = m_info.at("height").asNumber();
    if (turnedOn("snap.bounds")) { m_linesX = {0, w / 2, w}; m_linesY = {0, h / 2, h}; }
    if (turnedOn("snap.guides") && m_guidesOn && m_info.contains("guides"))
        for (const Json& g : m_info.at("guides").asArray()) (g.at("way").asString() != "horizontal" ? m_linesX : m_linesY).push_back(g.at("at").asNumber());
    if (!turnedOn("snap.layers")) return;
    const auto chosen = [&](std::uint32_t id) { return m_info.contains("selected") && std::ranges::any_of(m_info.at("selected").asArray(), [&](const Json& s) { return static_cast<std::uint32_t>(s.asNumber()) == id; }); };
    int looked = 0;
    for (const LayerRow& r : m_rows) {
        const std::string kind = r.j->at("kind").asString();
        if (!r.j->at("visible").asBool() || kind == "adjustment" || kind == "group" || (!selfToo && (chosen(r.id) || chosen(r.parent))) || ++looked > 200) continue;
        int b[4] = {};
        if (!qd_photo_layer_bounds(photo(), r.id, b) || b[2] <= 0) continue;
        for (const double v : {0.0, 0.5, 1.0}) { m_linesX.push_back(b[0] + b[2] * v); m_linesY.push_back(b[1] + b[3] * v); }
    }
}
// `v` on the nearest line within reach, or as it was. Ctrl lets go of every line for as long as it is held.
double Editor::snapped(double v, bool across, unsigned mods, std::initializer_list<double> with) {
    if ((mods & ModCtrl) || !turnedOn("snap.on") || m_docs.empty()) return v;
    const double reach = 7 / m_docs[m_at].zoom;
    double best = reach, to = v;
    std::optional<double> line;
    const auto consider = [&](double target, double part, bool says) {
        const double off = target - (v + part);
        if (std::fabs(off) < best) { best = std::fabs(off); to = v + off; line = says ? std::optional(target) : std::nullopt; }
    };
    for (const double part : with) {
        for (const double t : across ? m_linesX : m_linesY) consider(t, part, true);
        if (m_grid && m_extras && turnedOn("snap.grid"))
            if (const double every = settingNumber("grid.every") / std::max(1.0, settingNumber("grid.parts")); every > 0) consider(std::round((v + part) / every) * every, part, false);
    }
    if (turnedOn("guides.smart")) (across ? m_alongX : m_alongY) = line;
    return to;
}

// ---------------------------------------------------------------- over a crop
void Editor::drawCropGuide(const Rect& r) {
    const std::string when = setting("crop.show"), how = setting("crop.overlay");
    if (when == "never" || (when == "auto" && !(m_drag.on && m_drag.tool == "cropBox") && how == "grid")) return;
    const Color c = rgba(0xFFFFFF55);
    const auto line = [&](float x0, float y0, float x1, float y1) { m_c->line({r.x + x0 * r.w, r.y + y0 * r.h}, {r.x + x1 * r.w, r.y + y1 * r.h}, 1, c); };
    const auto both = [&](float at) { line(at, 0, at, 1); line(0, at, 1, at); };
    if (how == "grid") { for (int i = 1; i < 10; ++i) both(static_cast<float>(i) / 10); return; }
    if (how == "golden") { both(0.381966f); both(0.618034f); return; }
    if (how == "diagonal") {  // a square's own diagonal, from each corner
        const float s = std::min(r.w, r.h), w = s / r.w, h = s / r.h;
        line(0, 0, w, h); line(1, 0, 1 - w, h); line(0, 1, w, 1 - h); line(1, 1, 1 - w, 1 - h);
        return;
    }
    if (how == "triangle") {  // one diagonal, and from the other corners straight on to it
        const float d = r.w * r.w + r.h * r.h, t = r.w * r.w / d;
        const auto f = [&](float x) { return m_cropFlip ? 1 - x : x; };
        line(f(0), 1, f(1), 0);
        line(f(0), 0, f(1 - t), t);
        line(f(1), 1, f(t), 1 - t);
        return;
    }
    if (how == "spiral") {  // quarter turns, each in a square that is 0.618 of the last
        constexpr float k = 0.618034f;
        float x = 0, y = 0, w = 1, h = 1;
        std::vector<Canvas::Point> p;
        for (int n = 0; n < 8; ++n) {
            const int side = n % 4;
            const float cw = side % 2 == 0 ? w * k : w, ch = side % 2 == 0 ? h : h * k;
            const float qx = side == 2 ? x + w - cw : x, qy = side == 3 ? y + h - ch : y;
            for (int i = 0; i <= 16; ++i) {
                const float a = static_cast<float>(i) / 16 * 1.5707963f, co = std::cos(a), si = std::sin(a);
                const float u = side == 0 ? 1 - co : side == 1 ? si : side == 2 ? co : 1 - si, v = side == 0 ? 1 - si : side == 1 ? 1 - co : side == 2 ? si : co;
                const float px = qx + u * cw, py = qy + v * ch;
                p.push_back({r.x + (m_cropFlip ? 1 - px : px) * r.w, r.y + py * r.h});
            }
            if (side == 0) { x += cw; w -= cw; } else if (side == 1) { y += ch; h -= ch; } else if (side == 2) w -= cw; else h -= ch;
        }
        m_c->polyline(p, 1, c);
        return;
    }
    both(1.0f / 3);
    both(2.0f / 3);
}
void Editor::cropMenu(float x, float y) {
    std::vector<Row> rows;
    for (const auto& [k, n] : {std::pair{"crop.outside", "Show Cropped Area  (H)"}, {"crop.shield", "Enable Crop Shield"}}) { Row q; q.label = n; q.ui = "app.toggle"; q.args = object({{"key", Json(k)}}); q.check = std::string("set:") + k; rows.push_back(q); }
    Row line, more;
    line.separator = true;
    rows.push_back(line);
    for (const char* v : {"25", "50", "75", "90"}) { Row q; q.label = std::string("Shield ") + v + "%"; q.ui = "crop.opacity"; q.args = object({{"value", Json(v)}}); q.check = setting("crop.opacity") == v ? "on" : ""; rows.push_back(q); }
    openMenu(std::move(rows), x, y);
}

// ---------------------------------------------------------------- the picture beside what it was
void Editor::compare(const std::string& how) {
    if (how.empty() && m_compare) { m_compare.reset(); redraw(); return; }
    Doc* d = doc();
    if (!d) return;
    if (!m_compare) {
        finishTool(true);
        m_compare.emplace();
        m_compare->was.reset(qd_photo_opened(d->photo.get()));
        m_compare->doc = d->key;
        if (!m_compare->was) { m_compare.reset(); fails(); return; }
    }
    if (!how.empty()) m_compare->how = how;
    redraw();
}
// Over the picture as it is, which is already drawn: the part of it that shows how it was.
void Editor::drawCompare(const qd_photo_view& now) {
    Compare& k = *m_compare;
    const std::size_t need = static_cast<std::size_t>(now.width) * now.height * 4;
    const std::array<double, 5> key{now.zoom, now.x, now.y, static_cast<double>(now.width), static_cast<double>(now.height)};
    if (k.pixels.size() != need || k.drawn != key) {
        k.pixels.resize(need);
        qd_photo_view v = now;
        v.ants = -1;
        if (!qd_photo_draw(k.was.get(), &v, k.pixels.data())) return;
        k.drawn = key;
    }
    const bool beside = k.how == "leftRight", over = k.how == "topBottom";
    const Rect& r = m_view;
    const float at = beside ? std::round(r.x + r.w * k.at) : over ? std::round(r.y + r.h * k.at) : 0;
    const Rect part = beside ? Rect{r.x, r.y, at - r.x, r.h} : over ? Rect{r.x, r.y, r.w, at - r.y} : r;
    m_c->pushClip(part);
    m_c->fillRect(part, C::pasteboard);
    m_c->drawImage(k.pixels.data(), now.width, now.height, now.width * 4, r);
    m_c->popClip();
}
void Editor::drawCompareBar() {
    Compare& k = *m_compare;
    const bool beside = k.how == "leftRight", over = k.how == "topBottom";
    const Rect& r = m_view;
    const Painter::Plain plain(m_painter);
    const auto tag = [&](const char* s, float x, float y) {
        const float w = measure(s, 11.5f, 500) + 18;
        m_c->fillRoundRect({x, y, w, 24}, 5, rgba(0x111111E6));
        text(s, {x, y, w, 24}, 11.5f, C::white, 500, 1);
        return w;
    };
    if (beside || over) {
        const float at = beside ? std::round(r.x + r.w * k.at) : std::round(r.y + r.h * k.at);
        const float cx = beside ? at : r.x + r.w / 2, cy = beside ? r.y + r.h / 2 : at;
        if (beside) m_c->fillRect({at - 1, r.y, 2, r.h}, C::white); else m_c->fillRect({r.x, at - 1, r.w, 2}, C::white);
        m_c->fillRoundRect({cx - 14, cy - 14, 28, 28}, 14, rgba(0x00000066));
        m_c->fillRoundRect({cx - 12, cy - 12, 24, 24}, 12, C::white);
        for (const float s : {-1.0f, 1.0f}) {
            if (beside) m_c->polyline({{cx + s * 3, cy - 4}, {cx + s * 7, cy}, {cx + s * 3, cy + 4}}, 1.6f, C::black);
            else m_c->polyline({{cx - 4, cy + s * 3}, {cx, cy + s * 7}, {cx + 4, cy + s * 3}}, 1.6f, C::black);
        }
        Hit& h = hit(beside ? Rect{at - 12, r.y, 24, r.h} : Rect{r.x, at - 12, r.w, 24}, "compare:line", beside ? Cursor::SizeWE : Cursor::SizeNS);
        h.down = [](const Mouse&) {};
        h.drag = [this, beside](const Mouse& m) { if (m_compare) m_compare->at = std::clamp(beside ? (m.x - m_view.x) / m_view.w : (m.y - m_view.y) / m_view.h, 0.02f, 0.98f); redraw(); };
        tag("As opened", r.x + 12, r.y + 12);
        if (beside) tag("Now", r.right() - 12 - measure("Now", 11.5f, 500) - 18, r.y + 12); else tag("Now", r.x + 12, r.bottom() - 36);
    } else tag("As opened", r.x + 12, r.y + 12);
}
void Editor::drawCompareChoice() {
    const Compare& k = *m_compare;
    const float w = 262;
    const Rect b{std::round(m_view.x + (m_view.w - w) / 2), m_view.bottom() - 58, w, 42};
    m_c->fillRoundRect({b.x - 1, b.y - 1, b.w + 2, b.h + 3}, kPopoverRadius + 1, rgba(0x00000066));
    m_c->fillRoundRect(b, kPopoverRadius, ControlInk::popover);
    m_c->strokeRoundRect(b, kPopoverRadius, 1, ControlInk::popoverBorder);
    hit(b, "compare");
    const std::array<std::pair<const char*, const char*>, 3> ways{{{"leftRight", "Left / Right"}, {"topBottom", "Top / Bottom"}, {"single", "As opened"}}};
    std::string shown;
    for (const auto& [id, n] : ways) if (k.how == id) shown = n;
    const Rect d{b.x + 8, b.y + 7, 160, 28};
    dropdown("compare:how", shown, d, [this, d, ways] {
        std::vector<Row> rows;
        for (const auto& [id, n] : ways) { Row q; q.label = n; q.ui = id; q.check = m_compare && m_compare->how == id ? "on" : ""; rows.push_back(q); }
        openMenu(rows, d.x, d.y - 8 - 3 * 32 - 12, [this](const Row& q) { compare(q.ui); });
    });
    button("compare:done", "Done", {b.right() - 82, b.y + 7, 74, 28}, [this] { compare({}); }, true);
}

// ---------------------------------------------------------------- several documents side by side
std::size_t Editor::tilesOf(const std::string& how) const {
    if (how.empty() || m_docs.size() < 2) return 0;
    if (how == "vertical" || how == "horizontal") return m_docs.size();
    return std::min(m_docs.size(), static_cast<std::size_t>(std::max(0, std::atoi(how.c_str()))));
}
void Editor::arrange(const std::string& how) {
    finishTool(true);
    land();
    m_tiling = how;
    m_tiles.clear();
    for (Doc& d : m_docs) d.fitted = d.fitted || !how.empty();
    m_view = {};
    redraw();
}
std::vector<Rect> Editor::tileRects(const Rect& r) {
    const std::size_t n = tilesOf(m_tiling);
    if (n < 2) return {};
    // Closed ones leave; the one that is worked on is always among them, in the place of the one that was.
    const auto open = [&](std::uint64_t key) { return std::ranges::find(m_docs, key, &Doc::key) != m_docs.end(); };
    const std::uint64_t now = m_docs[m_at].key;
    std::erase_if(m_tiles, [&](std::uint64_t k) { return !open(k); });
    if (m_tiles.size() > n) m_tiles.resize(n);
    if (std::ranges::find(m_tiles, now) == m_tiles.end()) {
        if (m_tiles.size() < n) m_tiles.push_back(now);
        else if (const auto was = std::ranges::find(m_tiles, m_tileWas); was != m_tiles.end()) *was = now;
        else m_tiles.back() = now;
    }
    for (const Doc& d : m_docs) if (m_tiles.size() < n && std::ranges::find(m_tiles, d.key) == m_tiles.end()) m_tiles.push_back(d.key);
    m_tileWas = now;
    const float g = S::panelGutter;
    std::vector<Rect> out;
    const auto cut = [&](const Rect& q, std::size_t parts, bool across) {
        std::vector<Rect> c;
        for (std::size_t i = 0; i < parts; ++i) {
            const float whole = across ? q.w : q.h, each = (whole - g * static_cast<float>(parts - 1)) / static_cast<float>(parts);
            const float a = std::round(static_cast<float>(i) * (each + g)), b = i + 1 == parts ? whole : std::round(static_cast<float>(i) * (each + g) + each);
            c.push_back(across ? Rect{q.x + a, q.y, b - a, q.h} : Rect{q.x, q.y + a, q.w, b - a});
        }
        return c;
    };
    const auto rows = [&](std::size_t down, std::size_t across) { for (const Rect& line : cut(r, down, false)) for (const Rect& q : cut(line, across, true)) out.push_back(q); };
    if (m_tiling == "horizontal" || m_tiling == "2h" || m_tiling == "3h") rows(n, 1);
    else if (m_tiling == "3s" && n == 3) { const auto half = cut(r, 2, true); out.push_back(half[0]); for (const Rect& q : cut(half[1], 2, false)) out.push_back(q); }
    else if (m_tiling == "4" && n == 4) rows(2, 2);
    else if (m_tiling == "6" && n == 6) rows(2, 3);
    else rows(1, n);
    return out;
}
// One that is only looked at: a press makes it the one that is worked on.
void Editor::drawQuiet(Doc& d, const Rect& r) {
    m_c->fillRoundRect(r, S::panelRadius, C::bar);
    const auto at = static_cast<std::size_t>(&d - m_docs.data());
    const auto wake = [this, key = d.key](const Mouse&) {
        const auto it = std::ranges::find(m_docs, key, &Doc::key);
        if (it == m_docs.end()) return;
        finishTool(true);
        land();
        m_at = static_cast<std::size_t>(it - m_docs.begin());
        refresh();
    };
    const float f = m_c->scale().factor(), inset = m_rulers ? S::ruler : 0, top = r.y + S::tabRow + 2;
    const Rect tab{r.x + 6, r.y + 4, std::min(r.w - 12, measure(d.name + " @ 100.0%", 12) + 42), S::tabRow - 4};
    const std::string id = "tab:" + std::to_string(at);
    lit(tab, kSmall.radius, id);
    text(d.name + " @ " + trimmed(d.zoom * f * 100, 1) + "%", {tab.x + 12, tab.y, tab.w - 38, tab.h}, 12, C::textMuted);
    hit(tab, id).down = wake;
    iconButton(id + ".close", "close", {tab.right() - 24, tab.y + 5, 18, 18}, "Close", [this, at] { closeDoc(at); }, false, {}, 11);
    const Rect all{r.x + 1, top, r.w - 2, r.bottom() - S::status - top}, v{all.x + inset, all.y + inset, all.w - inset, all.h - inset};
    m_c->fillRect(all, C::pasteboard);
    if (inset > 0) { m_c->fillRect({all.x, all.y, all.w, inset}, C::bar); m_c->fillRect({all.x, all.y, inset, all.h}, C::bar); }
    if (d.fitted) { const Spot s = fitted(v, d.width, d.height); d.zoom = s.zoom; d.x = s.x; d.y = s.y; }
    const int w = static_cast<int>(std::round(v.right() * f) - std::round(v.x * f)), h = static_cast<int>(std::round(v.bottom() * f) - std::round(v.y * f));
    if (w > 1 && h > 1) {
        const std::array<double, 5> key{d.zoom, d.x, d.y, static_cast<double>(w), static_cast<double>(h)};
        if (d.seen != key || d.pixels.empty()) {
            d.pixels.resize(static_cast<std::size_t>(w) * h * 4);
            const qd_photo_view k{d.zoom * f, std::round(d.x * f), std::round(d.y * f), w, h, -1, f};
            if (qd_photo_draw(d.photo.get(), &k, d.pixels.data())) d.seen = key; else d.pixels.clear();
        }
        if (!d.pixels.empty()) m_c->drawImage(d.pixels.data(), w, h, w * 4, v);
    }
    hit(v, "tile:" + std::to_string(at)).down = wake;
    text(trimmed(d.zoom * f * 100, 2) + "%   " + std::to_string(d.width) + " px \u00D7 " + std::to_string(d.height) + " px", {r.x + 12, r.bottom() - S::status, r.w - 24, S::status}, 11.5f, C::textMuted);
}
// The others at the same zoom, at the same place, or both. The place is what is in the middle, as a part of each picture.
void Editor::match(bool zoom, bool place) {
    const Doc* now = doc();
    if (!now || m_view.w <= 0) return;
    land();
    const double mx = (m_view.w / 2 - now->x) / now->zoom / std::max(1, now->width), my = (m_view.h / 2 - now->y) / now->zoom / std::max(1, now->height), z = now->zoom;
    for (Doc& d : m_docs) {
        if (&d == now) continue;
        const double cx = place ? mx * d.width : (m_view.w / 2 - d.x) / d.zoom, cy = place ? my * d.height : (m_view.h / 2 - d.y) / d.zoom;
        if (zoom) d.zoom = z;
        d.x = m_view.w / 2 - cx * d.zoom;
        d.y = m_view.h / 2 - cy * d.zoom;
        d.fitted = false;
    }
    redraw();
}

// ---------------------------------------------------------------- panels that watch
// The whole picture small, made again when the document has changed and nobody is in the middle of changing it.
const Editor::Preview* Editor::preview() {
    Doc* d = doc();
    if (!d) return nullptr;
    if ((m_preview.serial != m_serial || m_preview.doc != d->key) && !m_drag.on && !m_form) {
        const double w = m_info.at("width").asNumber(1), h = m_info.at("height").asNumber(1), zoom = std::min({1.0, 420 / w, 420 / h});
        Preview p;
        p.serial = m_serial;
        p.doc = d->key;
        p.w = std::max(1, static_cast<int>(std::lround(w * zoom)));
        p.h = std::max(1, static_cast<int>(std::lround(h * zoom)));
        p.pixels.resize(static_cast<std::size_t>(p.w) * p.h * 4);
        // From a copy, which shares the pixels: the document itself remembers what is on the window.
        const std::unique_ptr<qd_photo, Free> still(qd_photo_snapshot(d->photo.get()));
        const qd_photo_view v{std::max(0.001, zoom), 0, 0, p.w, p.h, -1, 1};
        if (!still || !qd_photo_draw(still.get(), &v, p.pixels.data())) return nullptr;
        for (std::size_t i = 0; i < p.pixels.size(); i += 4) {
            const std::uint8_t* c = &p.pixels[i];
            for (std::size_t k = 0; k < 3; ++k) ++p.counts[k][c[k]];
            ++p.counts[3][(c[0] * 77u + c[1] * 150u + c[2] * 29u) >> 8];
        }
        m_preview = std::move(p);
    }
    return m_preview.doc == d->key && !m_preview.pixels.empty() ? &m_preview : nullptr;
}

void Editor::drawNavigator(const Rect& r) {
    const Preview* p = preview();
    if (!p) { text("Open a picture to look round it.", {r.x + 12, r.y + 12, r.w - 24, 20}, 12, C::textFaint); return; }
    const float f = m_c->scale().factor(), foot = 34;
    const Rect room{r.x + 10, r.y + 8, r.w - 20, r.h - foot - 14};
    const float k = std::min(room.w / static_cast<float>(p->w), room.h / static_cast<float>(p->h));
    if (k <= 0) return;
    const Rect at{std::round(room.x + (room.w - static_cast<float>(p->w) * k) / 2), std::round(room.y + (room.h - static_cast<float>(p->h) * k) / 2), static_cast<float>(p->w) * k, static_cast<float>(p->h) * k};
    m_c->drawImage(p->pixels.data(), p->w, p->h, p->w * 4, at);
    const double W = m_info.at("width").asNumber(1), H = m_info.at("height").asNumber(1);
    const float sx = at.w / static_cast<float>(W), sy = at.h / static_cast<float>(H);
    if (m_view.w > 0) {  // what the window shows of it
        const auto a = toDoc(m_view.x, m_view.y), b = toDoc(m_view.right(), m_view.bottom());
        const float l = at.x + static_cast<float>(std::clamp(a[0], 0.0, W)) * sx, t = at.y + static_cast<float>(std::clamp(a[1], 0.0, H)) * sy;
        const float e = at.x + static_cast<float>(std::clamp(b[0], 0.0, W)) * sx, d = at.y + static_cast<float>(std::clamp(b[1], 0.0, H)) * sy;
        if (e > l && d > t) m_c->strokeRect({l, t, e - l, d - t}, 1.6f, C::renderRed);
    }
    const auto go = [this, at, sx, sy](const Mouse& m) {
        Doc* d = doc();
        if (!d || m_view.w <= 0) return;
        land();
        d->fitted = false;
        const double x = std::clamp((m.x - at.x) / sx, 0.0f, at.w / sx), y = std::clamp((m.y - at.y) / sy, 0.0f, at.h / sy);
        d->x = m_view.w / 2 - x * d->zoom;
        d->y = m_view.h / 2 - y * d->zoom;
        redraw();
    };
    Hit& h = hit(at, "navigator", Cursor::Hand);
    h.down = go;
    h.drag = go;
    const float y = r.bottom() - foot + 4;
    number("nav.zoom", "", {r.x + 10, y, 62, 24}, goal().zoom * f * 100, 0.2, 6400, 10, "%", [this, f](double v, bool live) { if (!live) zoomTo(v / 100 / f, m_view.w / 2, m_view.h / 2); }, 1);
    iconButton("nav.out", "minus", {r.x + 78, y, 24, 24}, "Zoom out", [this] { act("view.out"); }, false, {}, 13);
    iconButton("nav.in", "plus", {r.right() - 34, y, 24, 24}, "Zoom in", [this] { act("view.in"); }, false, {}, 13);
    // Equal steps of the hand are equal ratios: 1% to 3200%.
    const double lo = std::log(0.01), hi = std::log(32.0);
    slider("nav.slider", {r.x + 102, y, r.w - 138, 24}, (std::log(std::max(0.01, goal().zoom * f)) - lo) / (hi - lo) * 100, 0, 100, [this, f, lo, hi](double v, bool) { zoomTo(std::exp(lo + v / 100 * (hi - lo)) / f, m_view.w / 2, m_view.h / 2, false); });
}

void Editor::drawHistogram(const Rect& r) {
    const Preview* p = preview();
    if (!p) { text("Open a picture to see its tones.", {r.x + 12, r.y + 12, r.w - 24, 20}, 12, C::textFaint); return; }
    const std::array<std::pair<const char*, const char*>, 5> ways{{{"colours", "Colors"}, {"rgb", "RGB"}, {"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}}};
    std::string shown = "Colors";
    for (const auto& [id, n] : ways) if (m_histogram == id) shown = n;
    text("Channel", {r.x + 12, r.y + 8, 56, 26}, 12, C::textMuted);
    const Rect d{r.x + 72, r.y + 8, r.w - 84, 26};
    dropdown("histogram:channel", shown, d, [this, d, ways] {
        std::vector<Row> rows;
        for (const auto& [id, n] : ways) { Row q; q.label = n; q.ui = id; q.check = m_histogram == id ? "on" : ""; rows.push_back(q); }
        openMenu(rows, d.x, d.bottom() + 4, [this](const Row& q) { m_histogram = q.ui; redraw(); });
    });
    const bool wide = r.h > 190;
    const Rect box{r.x + 12, r.y + 42, r.w - 24, r.h - 42 - (wide ? 66.0f : 10.0f)};
    if (box.h < 20) return;
    m_c->fillRoundRect(box, kSmall.radius, C::field);
    std::uint32_t most = 1;
    const auto one = [&](std::size_t c) {
        // The very ends are often far higher than all the rest: they may touch the top and not press it down.
        const std::uint32_t inner = *std::max_element(p->counts[c].begin() + 1, p->counts[c].end() - 1);
        most = std::max(most, inner);
    };
    const bool all = m_histogram == "colours";
    if (all) for (std::size_t c = 0; c < 3; ++c) one(c); else one(m_histogram == "red" ? 0 : m_histogram == "green" ? 1 : m_histogram == "blue" ? 2 : 3);
    const auto draw = [&](std::size_t c, Color k) {  // 4: where all three are
        std::vector<Canvas::Point> shape{{box.x + 1, box.bottom() - 1}};
        for (std::size_t i = 0; i < 256; ++i) {
            const std::uint32_t n = c < 4 ? p->counts[c][i] : std::min({p->counts[0][i], p->counts[1][i], p->counts[2][i]});
            shape.push_back({box.x + 1 + (box.w - 2) * static_cast<float>(i) / 255, box.bottom() - 1 - (box.h - 6) * std::min(1.0f, static_cast<float>(n) / static_cast<float>(most))});
        }
        shape.push_back({box.right() - 1, box.bottom() - 1});
        m_c->fillPolygon(shape, k);
    };
    const auto thin = [](Color c) { return Color{(c.rgba & ~0xFFu) | 0xA0u}; };
    const Painter::Plain plain(m_painter);
    if (all) { draw(0, thin(C::meterRed)); draw(1, thin(C::meterGreen)); draw(2, thin(m_painter.tone(C::accent))); draw(4, m_painter.tone(C::textMuted)); }
    else if (m_histogram == "rgb") draw(3, m_painter.tone(C::textMuted));
    else draw(m_histogram == "red" ? 0 : m_histogram == "green" ? 1 : 2, m_histogram == "red" ? C::meterRed : m_histogram == "green" ? C::meterGreen : m_painter.tone(C::accent));
    if (!wide) return;
    const auto& n = p->counts[all || m_histogram == "rgb" ? 3 : m_histogram == "red" ? 0 : m_histogram == "green" ? 1 : 2];
    double sum = 0, count = 0, square = 0;
    for (std::size_t i = 0; i < 256; ++i) { count += n[i]; sum += static_cast<double>(i) * n[i]; square += static_cast<double>(i * i) * n[i]; }
    const double mean = sum / count, spread = std::sqrt(std::max(0.0, square / count - mean * mean));
    double seen = 0;
    int median = 0;
    for (std::size_t i = 0; i < 256; ++i) { seen += n[i]; if (seen * 2 >= count) { median = static_cast<int>(i); break; } }
    const float y = box.bottom() + 8, half = (r.w - 24) / 2;
    const auto say2 = [&](float x, float at, const char* name, const std::string& v) { text(name, {x, at, 60, 18}, 11.5f, C::textMuted); text(v, {x + 60, at, half - 68, 18}, 11.5f, m_painter.tone(C::text), 400, 0, true); };
    say2(r.x + 12, y, "Mean", trimmed(mean, 2));
    say2(r.x + 12 + half, y, "Std Dev", trimmed(spread, 2));
    say2(r.x + 12, y + 22, "Median", std::to_string(median));
}

void Editor::drawInfo(const Rect& r) {
    if (m_docs.empty()) { text("Open a picture to see its values.", {r.x + 12, r.y + 12, r.w - 24, 20}, 12, C::textFaint); return; }
    const float x = r.x + 12, half = (r.w - 24) / 2;
    float y = r.y + 8;
    const auto head = [&](const char* a, const char* b) { text(a, {x, y, half, 20}, 12, C::text, 600); text(b, {x + half, y, half, 20}, 12, C::text, 600); y += 22; };
    const auto line = [&](float at, const char* name, const std::string& v) { text(name, {at, y, 24, 18}, 12, C::textMuted); text(v, {at + 26, y, half - 34, 18}, 12, C::text, 400, 0, true); };
    std::array<std::uint8_t, 4> px{};
    const bool there = m_inside && m_hot == "view";
    const auto [dx, dy] = toDoc(m_mouse.x, m_mouse.y);
    const bool on = there && dx >= 0 && dy >= 0 && dx < m_info.at("width").asNumber() && dy < m_info.at("height").asNumber() && qd_photo_pixels(photo(), static_cast<int>(dx), static_cast<int>(dy), 1, 1, px.data()) && px[3];
    const auto v = [&](std::size_t i) { return on ? std::to_string(px[i]) : std::string("\u2013"); };
    // The simple conversion, without an ink profile: a guide to the eye and not to a press.
    const double most = std::max({px[0], px[1], px[2]}) / 255.0;
    const auto ink = [&](std::size_t i) { return on ? trimmed(most > 0 ? (1 - px[i] / 255.0 / most) * 100 : 0, 0) + "%" : std::string("\u2013"); };
    head("RGB", "CMYK");
    line(x, "R", v(0)); line(x + half, "C", ink(0)); y += 19;
    line(x, "G", v(1)); line(x + half, "M", ink(1)); y += 19;
    line(x, "B", v(2)); line(x + half, "Y", ink(2)); y += 19;
    line(x + half, "K", on ? trimmed((1 - most) * 100, 0) + "%" : "\u2013"); y += 26;
    m_c->fillRect({r.x, y - 4, r.w, 1}, C::divider);
    y += 4;
    const std::string unit = setting("units.rulers");
    const auto in = [&](double k, bool across) { return trimmed(k / unitPixels(unit, across), unit == "px" ? 0 : 2); };
    const Json& s = m_info.at("selection");
    line(x, "X", there ? in(std::floor(dx), true) : "\u2013"); line(x + half, "W", s.isArray() ? in(s.asArray()[2].asNumber(), true) : "\u2013"); y += 19;
    line(x, "Y", there ? in(std::floor(dy), false) : "\u2013"); line(x + half, "H", s.isArray() ? in(s.asArray()[3].asNumber(), false) : "\u2013"); y += 28;
    if (const Tool* t = m_spec.tool(m_tool); t && y + 18 < r.bottom()) text(t->label + "  \u00B7  " + unit, {x, y, r.w - 24, 18}, 11.5f, C::textFaint);
}

// ---------------------------------------------------------------- what the foot of the window says
std::string Editor::readout(const std::string& what) {
    const double w = m_info.at("width").asNumber(), h = m_info.at("height").asNumber(), ppi = m_info.at("ppi").asNumber(72);
    const auto bytes = [](double b) { return b >= 1073741824 ? trimmed(b / 1073741824, 2) + " GB" : b >= 1048576 ? trimmed(b / 1048576, 1) + " MB" : trimmed(b / 1024, 0) + " KB"; };
    if (what == "sizes") {
        if (m_layerBytesAt != m_serial) {
            m_layerBytes = 0;
            for (const LayerRow& r : m_rows) { int b[4] = {}; if (qd_photo_layer_bounds(photo(), r.id, b) && r.j->at("kind").asString() != "group") m_layerBytes += static_cast<double>(b[2]) * b[3] * 4; }
            m_layerBytesAt = m_serial;
        }
        return "Doc: " + bytes(w * h * 3) + " / " + bytes(m_layerBytes);
    }
    if (what == "profile") return "sRGB (8 bits a channel)";
    if (what == "timing") return trimmed(m_took / 1000, m_took < 100 ? 3 : 1) + " s";
    if (what == "layers") return std::to_string(m_layerCount) + (m_layerCount == 1 ? " layer" : " layers");
    if (what == "tool") { const Tool* t = m_spec.tool(m_tool); return t ? t->label : m_tool; }
    if (m_crop) return trimmed((*m_crop)[2], 0) + " px \u00D7 " + trimmed((*m_crop)[3], 0) + " px after the crop";
    return trimmed(w, 0) + " px \u00D7 " + trimmed(h, 0) + " px (" + trimmed(ppi, 1) + " ppi)";
}

}  // namespace foto

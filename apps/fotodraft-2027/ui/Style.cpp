// FotoDraft 2027 - Layer Style: every effect of a layer in one dialog, the picture changing behind it. The effects, their
// values and their limits come from the engine, so a new one there is a new row here.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
const Json& kinds() {
    static const Json all = [] { auto j = Json::parse(qd_photo_effects_json()); return j ? std::move(*j) : Json::array(); }();
    return all;
}
const Json* kind(const std::string& id) {
    for (const Json& k : kinds().asArray())
        if (k.at("id").asString() == id) return &k;
    return nullptr;
}
constexpr std::array<std::array<const char*, 2>, 5> kStyles{{{"linear", "Linear"}, {"radial", "Radial"}, {"angle", "Angle"}, {"reflected", "Reflected"}, {"diamond", "Diamond"}}};
constexpr std::array<std::array<const char*, 2>, 4> kBevels{{{"inner", "Inner Bevel"}, {"outer", "Outer Bevel"}, {"emboss", "Emboss"}, {"pillow", "Pillow Emboss"}}};
constexpr std::array<std::array<const char*, 2>, 4> kMethods{{{"classic", "Classic"}, {"perceptual", "Perceptual"}, {"linear", "Linear"}, {"smooth", "Smooth"}}};
constexpr std::array<std::array<const char*, 2>, 3> kKnockouts{{{"none", "None"}, {"shallow", "Shallow"}, {"deep", "Deep"}}};
struct Contour { const char* name; std::vector<std::array<int, 2>> points; };
const std::vector<Contour>& contours() {
    static const std::vector<Contour> all{{"Linear", {}}, {"Cone", {{0, 0}, {127, 255}, {128, 255}, {255, 0}}}, {"Cone, turned", {{0, 255}, {127, 0}, {128, 0}, {255, 255}}}, {"Gaussian", {{0, 0}, {64, 20}, {128, 128}, {192, 235}, {255, 255}}},
        {"Half Round", {{0, 0}, {32, 124}, {96, 199}, {176, 242}, {255, 255}}}, {"Ring", {{0, 0}, {96, 32}, {160, 240}, {200, 240}, {255, 32}}}, {"Ring, double", {{0, 0}, {48, 220}, {96, 30}, {160, 220}, {208, 30}, {255, 0}}}, {"Steps", {{0, 0}, {60, 8}, {68, 120}, {180, 132}, {190, 248}, {255, 255}}}};
    return all;
}
constexpr std::array<std::array<const char*, 2>, 3> kSides{{{"outside", "Outside"}, {"inside", "Inside"}, {"center", "Center"}}};
}  // namespace

namespace {
Json plainBlending() {
    Json j = Json::object(), ranges = Json::array(), on = Json::array();
    for (int i = 0; i < 4; ++i) ranges.push(Json(Json::Array{Json(0), Json(0), Json(255), Json(255)}));
    for (int i = 0; i < 3; ++i) on.push(Json(true));
    j["self"] = ranges;
    j["under"] = ranges;
    j["channels"] = on;
    return j;
}
}  // namespace

const Json* Editor::layerById(std::uint32_t id) const {
    if (!m_info.contains("layers")) return nullptr;
    const Json* found = nullptr;
    const auto look = [&](const auto& self, const Json& layers) -> void {
        for (const Json& l : layers.asArray()) {
            if (l.at("id").asNumber() == static_cast<double>(id)) found = &l;
            if (!found && l.contains("children")) self(self, l.at("children"));
        }
    };
    look(look, m_info.at("layers"));
    return found;
}
// The layer's effect of this kind as it is now, or as a new one would come.
Json Editor::effectNow(const std::string& id) const {
    if (m_style)
        if (const Json* l = layerById(m_style->id); l && l->contains("effects"))
            for (const Json& e : l->at("effects").at("list").asArray())
                if (e.at("effect").asString() == id) return e;
    Json e = Json::object();
    if (const Json* k = kind(id)) e = k->at("start");
    e["on"] = Json(false);
    return e;
}

void Editor::openStyle(std::string chosen) {
    const Json* a = activeLayer();
    if (!a) { say("Select a layer first"); return; }
    if (a->at("kind").asString() == "adjustment") { say("An adjustment layer has no shape for effects to follow"); return; }
    if (a->at("locked").asBool()) { say("The layer is locked"); return; }
    finishTool(true);
    m_popups.clear();
    Style s;
    s.id = static_cast<std::uint32_t>(a->at("id").asNumber());
    s.born = m_clock;
    s.before = a->contains("effects") ? a->at("effects").dump(0) : std::string();
    s.pending = Json::object();
    // Asked for by name, it is switched on; else the first that is on is shown.
    if (chosen.empty() && a->contains("effects"))
        for (const Json& e : a->at("effects").at("list").asArray())
            if (chosen.empty() && e.at("on").asBool()) chosen = e.at("effect").asString();
    s.chosen = chosen.empty() ? "dropShadow" : chosen;
    m_style = std::move(s);
    if (!chosen.empty() && chosen != "blending" && !effectNow(chosen).at("on").asBool()) styleSet("on", Json(true));
    if (a->contains("blending")) m_style->range = 0;
    for (const char* k : {"opacity", "fill", "blend", "knockout", "clipsTogether", "shapes", "blending"}) m_style->was[k] = a->contains(k) ? a->at(k) : Json();
    redraw();
}

void Editor::styleSet(const std::string& key, Json value) {
    // Gathered, and sent once a frame: a slider moves faster than a large picture is drawn.
    if (!m_style) return;
    Json& all = m_style->pending[m_style->chosen];
    if (!all.isObject()) all = Json::object();
    all[key] = std::move(value);
    if (key != "on" && !effectNow(m_style->chosen).at("on").asBool()) all["on"] = Json(true);  // a value given to it means it is wanted
    redraw();
}
void Editor::sendStyle() {
    if (!m_style || !m_style->pending.isObject() || m_style->pending.size() == 0) return;
    const Json all = std::exchange(m_style->pending, Json::object());
    for (const auto& [effect, values] : all.asObject()) {
        Json j = values;
        j["effect"] = Json(effect);
        j["id"] = Json(static_cast<double>(m_style->id));
        j["live"] = Json(true);
        if (!qd_photo_do(photo(), "effect.set", j.dump(0).c_str())) fails();
    }
    refresh();
}
void Editor::closeStyle(bool ok) {
    if (!m_style) return;
    finishField(ok);
    if (ok) sendStyle();
    const std::uint32_t id = m_style->id;
    const std::string before = m_style->before;
    const Json was = m_style->was;
    const Json* l = layerById(id);
    const Json now = l && l->contains("effects") ? l->at("effects") : Json();
    m_style.reset();
    qd_photo_do(photo(), "history.revert", nullptr);
    Json options = Json::object();
    if (l) for (const char* k : {"opacity", "fill", "blend", "knockout", "clipsTogether", "shapes", "blending"}) if (const Json v = l->contains(k) ? l->at(k) : Json(); v.dump(0) != was.at(k).dump(0)) options[k] = v.isNull() ? k == std::string("knockout") ? Json("none") : k == std::string("blending") ? plainBlending() : Json(true) : v;
    if (ok && options.size() > 0) { options["id"] = Json(static_cast<double>(id)); run("layer.set", options); if (now.isObject() && now.dump(0) != before) { Json j = now; j["id"] = Json(static_cast<double>(id)); run("effects.set", j); } refresh(); return; }
    if (ok && now.isObject() && now.dump(0) != before) {  // everything that was tried is one step
        Json j = now;
        j["id"] = Json(static_cast<double>(id));
        run("effects.set", j);
    } else refresh();
}

void Editor::drawStyle() {
    if (!m_style) return;
    const float in = since(m_style->born, motion::openMs);
    hit({0, 0, m_w, m_h}, "style.behind").down = [](const Mouse&) {};
    const float w = 640, side = 196, pad = 20, h = 463 + 68;
    if (m_style->x < 0) {  // in the corner where it covers least of the layer it changes; the dock may be covered
        float least = 1e9f;
        std::array<float, 4> box{};
        if (m_info.contains("bounds")) {
            const Json::Array& b = m_info.at("bounds").asArray();
            const auto a = toScreen(b[0].asNumber(), b[1].asNumber()), z = toScreen(b[0].asNumber() + b[2].asNumber(), b[1].asNumber() + b[3].asNumber());
            box = {a[0], a[1], z[0], z[1]};
        }
        for (const float px : {m_view.right() - w - 24, m_w - w - 12, m_view.x + 24})
            for (const float py : {m_view.y + 24, m_h - h - 16}) {
                const float cover = std::max(0.0f, std::min(px + w, box[2]) - std::max(px, box[0])) * std::max(0.0f, std::min(py + h, box[3]) - std::max(py, box[1]));
                if (cover < least - 1) { least = cover; m_style->x = px; m_style->y = py; }
            }
    }
    m_style->x = std::clamp(m_style->x, 6.0f, std::max(6.0f, m_w - w - 6));
    m_style->y = std::clamp(m_style->y, 6.0f, std::max(6.0f, m_h - h - 6));
    const Rect r{m_style->x, m_style->y, w, h};
    m_painter.place(in, (1 - in) * motion::openRise);
    card(r, "Layer Style");
    hit(r, "style");
    const Json* layer = layerById(m_style->id);
    if (layer) text(layer->at("name").asString(), {r.x + 104, r.y + 11, r.w - 120, 18}, 12, C::textMuted);
    Hit& t = hit({r.x, r.y, r.w, 41}, "style.title");
    t.down = [this](const Mouse& m) { m_drag.sx = m.x - m_style->x; m_drag.sy = m.y - m_style->y; };
    t.drag = [this](const Mouse& m) { m_style->x = m.x - m_drag.sx; m_style->y = std::max(6.0f, m.y - m_drag.sy); };
    m_c->fillRect({r.x + side, r.y + 41, 1, r.h - 41 - 49}, C::divider);

    // The effects: a row chooses, its box switches.
    float y = r.y + 51;
    {
        const bool on = m_style->chosen == "blending";
        const Rect b{r.x + 10, y, side - 20, 32};
        if (on) m_c->fillRoundRect(b, kSmall.radius, C::accentSoft); else lit(b, kSmall.radius, "style.blending");
        text("Blending Options", {b.x + 12, b.y, b.w - 16, b.h}, 12.5f, C::textStrong, on ? 600 : 400);
        hit(b, "style.blending").down = [this](const Mouse&) { finishField(true); m_style->chosen = "blending"; };
        y += 34;
    }
    for (const Json& k : kinds().asArray()) {
        const std::string id = k.at("id").asString(), key = "style." + id;
        const bool on = effectNow(id).at("on").asBool(), chosen = m_style->chosen == id;
        const Rect b{r.x + 10, y, side - 20, 32};
        if (chosen) m_c->fillRoundRect(b, kSmall.radius, C::accentSoft); else lit(b, kSmall.radius, key);
        text(k.at("label").asString(), {b.x + 34, b.y, b.w - 40, b.h}, 12.5f, chosen || on ? C::textStrong : C::text, chosen ? 600 : 400);
        hit(b, key).down = [this, id](const Mouse&) { finishField(true); m_style->chosen = id; };
        checkbox(key + ".on", "", b.x + 10, b.y, b.h, on, [this, id, on] { finishField(true); m_style->chosen = id; styleSet("on", Json(!on)); });
        y += 34;
    }

    if (m_style->chosen == "blending") {
        if (layer) drawBlending({r.x + side + pad, r.y + 55, r.w - side - 2 * pad, r.h - 110}, *layer);
        button("style.ok", "OK", {r.right() - pad - 84, r.bottom() - 38, 84, 28}, [this] { closeStyle(true); }, true);
        button("style.cancel", "Cancel", {r.right() - pad - 84 - 8 - 84, r.bottom() - 38, 84, 28}, [this] { closeStyle(false); });
        m_painter.place(1, 0);
        return;
    }
    // The chosen one's values.
    const Json* k = kind(m_style->chosen);
    if (!k) { m_painter.place(1, 0); return; }
    const Json e = effectNow(m_style->chosen);
    const float x = r.x + side + pad, cw = r.right() - pad - x, half = (cw - 20) / 2;
    y = r.y + 55;
    const auto blend = [&](const char* key, const Rect& b) {
        dropdown(std::string("style.v.") + key, blendName(e.at(key).asString()), b, [this, b, key = std::string(key), now = e.at(key).asString()] {
            openMenu(blendRows(now, false), b.x, b.bottom() + 4, [this, key](const Row& q) { styleSet(key, Json(q.ui)); });
        });
    };
    const auto colour = [&](const char* name, const std::string& hex, const Rect& b, const std::string& id, std::function<void(const std::string&)> set) {
        if (*name) text(name, {b.x, b.y, 62, b.h}, 12, C::textMuted);
        const float at = *name ? b.x + 64 : b.x;
        swatch({at, b.y + 2, 30, b.h - 4}, hex, 4);
        Hit& s = hit({at, b.y + 2, 30, b.h - 4}, id + ".pick");
        s.tip = "Click for the foreground colour";
        s.down = [this, set](const Mouse&) { set(m_front); };
        textField(id, {at + 38, b.y, b.right() - at - 38, b.h}, hex, [set](const std::string& v, bool) {
            std::string c = v;
            if (!c.empty() && c[0] != '#') c = "#" + c;
            if (c.size() == 7 && c.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) set(c);
        }, {}, true);
    };
    const bool bevel = m_style->chosen == "bevel", pattern = m_style->chosen == "patternOverlay", glow = m_style->chosen == "outerGlow" || m_style->chosen == "innerGlow",
               gradient = m_style->chosen == "gradientOverlay" || ((m_style->chosen == "stroke" || glow) && e.at("useGradient").asBool());
    text(bevel ? "Highlight" : "Blend", {x, y, 62, 26}, 12, C::textMuted);
    blend("blend", {x + 64, y, half - 64, 26});
    if (!gradient && !pattern) colour(bevel ? "" : "Colour", e.at("colour").asString(), {x + half + 20, y, half, 26}, "style.c.colour", [this](const std::string& c) { styleSet("colour", Json(c)); });
    y += 36;
    if (bevel) {
        text("Shadow", {x, y, 62, 26}, 12, C::textMuted);
        blend("shadeBlend", {x + 64, y, half - 64, 26});
        colour("", e.at("shade").asString(), {x + half + 20, y, half, 26}, "style.c.shade", [this](const std::string& c) { styleSet("shade", Json(c)); });
        y += 36;
    }
    const auto choice = [&](const char* label, const std::string& id, const std::string& shown, const Rect& b, std::vector<Row> rows, std::function<void(const Row&)> pick) {
        text(label, {b.x, b.y, 62, 26}, 12, C::textMuted);
        const Rect at{b.x + 64, b.y, b.w - 64, 26};
        dropdown(id, shown, at, [this, at, rows, pick] { openMenu(rows, at.x, at.bottom() + 4, pick); });
    };
    const auto rowsOf = [](const auto& list, const std::string& now, std::string& shown) {
        std::vector<Row> rows;
        for (const auto& [v, name] : list) { Row q; q.label = name; q.ui = v; q.check = now == v ? "on" : ""; if (now == v) shown = name; rows.push_back(q); }
        return rows;
    };
    if (bevel) {
        std::string shown;
        auto rows = rowsOf(kBevels, e.at("bevel").asString(), shown);
        choice("Style", "style.v.bevel", shown, {x, y, half, 26}, std::move(rows), [this](const Row& q) { styleSet("bevel", Json(q.ui)); });
        y += 36;
    }
    if (pattern) {
        auto all = Json::parse(qd_photo_patterns_json());
        std::vector<Row> rows;
        std::string shown = "Choose a pattern";
        if (all) for (const Json& p : (*all).asArray()) { Row q; q.label = p.at("name").asString(); q.ui = p.at("id").asString(); if (q.ui == e.at("pattern").asString()) { shown = q.label; q.check = "on"; } rows.push_back(q); }
        choice("Pattern", "style.v.pattern", shown, {x, y, cw, 26}, std::move(rows), [this](const Row& q) { styleSet("pattern", Json(q.ui)); });
        y += 36;
    }
    if (glow || m_style->chosen == "dropShadow" || m_style->chosen == "innerShadow" || m_style->chosen == "satin") {
        std::string shown = e.contains("contour") ? "Custom" : "Linear";
        std::vector<Row> rows;
        for (const Contour& c : contours()) {
            Json points = Json::array();
            for (const auto& [px, py] : c.points) points.push(Json(Json::Array{Json(px), Json(py)}));
            if (e.contains("contour") && points.dump(0) == e.at("contour").dump(0)) shown = c.name;
            Row q; q.label = c.name; q.ui = points.dump(0); rows.push_back(q);
        }
        for (Row& q : rows) q.check = q.label == shown ? "on" : "";
        choice("Contour", "style.v.contour", shown, {x, y, half, 26}, std::move(rows), [this](const Row& q) { if (auto j = Json::parse(q.ui)) styleSet("contour", std::move(*j)); });
        y += 36;
    }
    if (m_style->chosen == "stroke") {
        text("Position", {x, y, 62, 26}, 12, C::textMuted);
        std::string shown;
        for (const auto& [v, name] : kSides) if (e.at("side").asString() == v) shown = name;
        const Rect b{x + 64, y, half - 64, 26};
        dropdown("style.v.side", shown, b, [this, b] {
            std::vector<Row> rows;
            for (const auto& [v, name] : kSides) { Row q; q.label = name; q.ui = v; rows.push_back(q); }
            openMenu(rows, b.x, b.bottom() + 4, [this](const Row& q) { styleSet("side", Json(q.ui)); });
        });
        y += 36;
    }
    y += 4;
    int column = 0;
    const auto cell = [&] { const Rect b{x + static_cast<float>(column) * (half + 20), y, half, 46}; if (++column == 2) { column = 0; y += 50; } return b; };
    const auto value = [&](const std::string& id, const std::string& label, const std::string& unit, double now, double lo, double hi, double slideTo, const std::function<void(double)>& set) {
        const Rect b = cell();
        text(label, {b.x, b.y, b.w - 74, 22}, 12, C::textMuted);
        const auto give = [set](double v, bool) { set(std::round(v)); };
        number(id, "", {b.right() - 70, b.y, 70, 22}, now, lo, hi, 1, unit, give);
        slider(id + ".s", {b.x - 6, b.y + 23, b.w + 12, 18}, std::min(now, slideTo), lo, slideTo, give);
    };
    for (const Json& v : k->at("values").asArray()) {
        const std::string name = v.at("name").asString();
        const double scale = v.at("scale").asNumber(1), hi = v.at("max").asNumber();
        value("style.n." + name, v.at("label").asString(), v.at("unit").asString(), std::round(e.at(name).asNumber() / scale), v.at("min").asNumber(), hi, name == "distance" ? 200 : name == "depth" ? 400 : name == "size" ? 100 : hi,
              [this, name, scale](double n) { styleSet(name, Json(n * scale)); });
    }
    if (gradient) {
        const Json g = e.at("gradient");
        const auto put = [this, g](const char* key, Json v) { Json n = g; n[key] = std::move(v); styleSet("gradient", n); };
        value("style.g.angle", "Angle", "\u00B0", g.at("angle").asNumber(), -180, 180, 180, [put](double n) { put("angle", Json(n)); });
        value("style.g.scale", "Scale", "%", std::round(g.at("scale").asNumber(1) * 100), 10, 300, 300, [put](double n) { put("scale", Json(n / 100)); });
        if (std::exchange(column, 0)) y += 50;
        // The gradient as it runs, and its two ends; what stands between them stays.
        const Json::Array& stops = g.at("colours").asArray();
        const Rect bar{x, y + 2, cw, 18};
        const bool back = g.at("reverse").asBool();
        for (int i = 0; i < static_cast<int>(bar.w); ++i) {
            const double raw = i / static_cast<double>(bar.w), at = back ? 1 - raw : raw;
            std::size_t n = 0;
            while (n < stops.size() && stops[n].asArray()[0].asNumber() <= at) ++n;
            const auto one = rgbOf(stops[n ? n - 1 : 0].asArray()[1].asString()), two = rgbOf(stops[std::min(n, stops.size() - 1)].asArray()[1].asString());
            const double from = stops[n ? n - 1 : 0].asArray()[0].asNumber(), to = stops[std::min(n, stops.size() - 1)].asArray()[0].asNumber(), f = to > from ? (at - from) / (to - from) : 0;
            const auto mix = [&](std::size_t c) { return static_cast<std::uint32_t>(one[c] + (two[c] - one[c]) * f); };
            const Painter::Plain plain(m_painter);
            m_c->fillRect({bar.x + static_cast<float>(i), bar.y, 1, bar.h}, rgb(mix(0) << 16 | mix(1) << 8 | mix(2)));
        }
        m_c->strokeRect(bar, 1, ControlInk::border);
        y += 30;
        const auto end = [&](const char* id, bool last, const Rect& b) {
            const std::size_t n = last ? stops.size() - 1 : 0;
            colour(last ? "To" : "From", stops[n].asArray()[1].asString(), b, id, [put, n, list = g.at("colours")](const std::string& c) {
                Json::Array all = list.asArray();
                all[n] = Json(Json::Array{all[n].asArray()[0], Json(c)});
                put("colours", Json(all));
            });
        };
        end("style.g.from", false, {x, y, half, 26});
        end("style.g.to", true, {x + half + 20, y, half, 26});
        y += 36;
        text("Style", {x, y, 62, 26}, 12, C::textMuted);
        std::string shown;
        for (const auto& [v, name] : kStyles) if (g.at("style").asString() == v) shown = name;
        const Rect b{x + 64, y, half - 64, 26};
        dropdown("style.g.style", shown, b, [this, b, put] {
            std::vector<Row> rows;
            for (const auto& [v, name] : kStyles) { Row q; q.label = name; q.ui = v; rows.push_back(q); }
            openMenu(rows, b.x, b.bottom() + 4, [put](const Row& q) { put("style", Json(q.ui)); });
        });
        std::string how;
        auto ways = rowsOf(kMethods, g.contains("method") ? g.at("method").asString() : "classic", how);
        if (y + 34 + 40 < r.bottom() - 49) { choice("Method", "style.g.method", how, {x, y + 34, half, 26}, std::move(ways), [put](const Row& q) { put("method", Json(q.ui)); }); }
        checkbox("style.g.reverse", "Reverse", x + half + 20, y, 26, back, [put, back] { put("reverse", Json(!back)); });
        y += 68;
    }
    if (std::exchange(column, 0)) y += 50;
    float sx = x;
    for (const Json& s : k->at("switches").asArray()) {
        const std::string name = s.at("name").asString(), label = s.at("label").asString();
        const float sw = measure(label, 12) + 40;
        if (sx > x && sx + sw > r.right() - pad) { sx = x; y += 28; }
        checkbox("style.s." + name, label, sx, y, 26, e.at(name).asBool(), [this, name, on = e.at(name).asBool()] { styleSet(name, Json(!on)); });
        sx += sw;
    }

    button("style.ok", "OK", {r.right() - pad - 84, r.bottom() - 37, 84, S::control}, [this] { closeStyle(true); }, true);
    button("style.cancel", "Cancel", {r.right() - pad - 84 - 8 - 84, r.bottom() - 37, 84, S::control}, [this] { closeStyle(false); });
    button("style.reset", "Reset", {r.x + side + pad, r.bottom() - 37, 72, S::control}, [this, start = k->at("start")] {
        for (const auto& [key, v] : start.asObject()) if (key != "effect" && key != "on") styleSet(key, v);
    });
    m_painter.place(1, 0);
}

// How the layer lies on what is under it: its mode and opacities, what shows through it, the channels it changes, and
// how light it or what is under it has to be for it to be seen.
void Editor::drawBlending(const Rect& r, const Json& layer) {
    const float half = (r.w - 20) / 2;
    float y = r.y;
    const auto send = [this](const char* key, Json v) {
        Json j = object({{"id", Json(static_cast<double>(m_style->id))}, {"live", Json(true)}});
        j[key] = std::move(v);
        if (!qd_photo_do(photo(), "layer.set", j.dump(0).c_str())) fails();
        refresh();
        redraw();
    };
    text("Blend", {r.x, y, 62, 26}, 12, C::textMuted);
    const std::string mode = layer.at("blend").asString();
    const Rect b{r.x + 64, y, half - 64, 26};
    dropdown("blend.mode", blendName(mode), b, [this, b, mode, send, group = layer.at("kind").asString() == "group"] { openMenu(blendRows(mode, group), b.x, b.bottom() + 4, [send](const Row& q) { send("blend", Json(q.ui)); }); });
    std::string shown = "None";
    const std::string knock = layer.contains("knockout") ? layer.at("knockout").asString() : "none";
    for (const auto& [v, name] : kKnockouts) if (knock == v) shown = name;
    text("Knockout", {r.x + half + 20, y, 62, 26}, 12, C::textMuted);
    const Rect kb{r.x + half + 84, y, half - 64, 26};
    dropdown("blend.knockout", shown, kb, [this, kb, knock, send] {
        std::vector<Row> rows;
        for (const auto& [v, name] : kKnockouts) { Row q; q.label = name; q.ui = v; q.check = knock == v ? "on" : ""; rows.push_back(q); }
        openMenu(rows, kb.x, kb.bottom() + 4, [send](const Row& q) { send("knockout", Json(q.ui)); });
    });
    y += 38;
    float x = r.x;
    for (const auto& [key, label] : {std::pair{"opacity", "Opacity"}, std::pair{"fill", "Fill Opacity"}}) {
        const double now = layer.at(key).asNumber(1) * 100;
        text(label, {x, y, half - 74, 22}, 12, C::textMuted);
        const auto give = [send, key = std::string(key)](double v, bool) { send(key.c_str(), Json(std::round(v) / 100)); };
        number(std::string("blend.") + key, "", {x + half - 70, y, 70, 22}, now, 0, 100, 1, "%", give);
        slider(std::string("blend.s.") + key, {x - 6, y + 23, half + 12, 18}, now, 0, 100, give);
        x += half + 20;
    }
    y += 52;
    const Json now = layer.contains("blending") ? layer.at("blending") : plainBlending();
    text("Channels", {r.x, y, 62, 26}, 12, C::textMuted);
    x = r.x + 64;
    for (std::size_t i = 0; i < 3; ++i) {
        const bool on = now.at("channels").asArray()[i].asBool(true);
        checkbox("blend.channel." + std::to_string(i), std::array{"R", "G", "B"}[i], x, y, 26, on, [now, send, i, on] {
            Json n = now;
            Json::Array c = n.at("channels").asArray();
            c[i] = Json(!on);
            n["channels"] = Json(c);
            send("blending", n);
        });
        x += 52;
    }
    y += 32;
    const bool together = !layer.contains("clipsTogether") || layer.at("clipsTogether").asBool(true), shapes = !layer.contains("shapes") || layer.at("shapes").asBool(true), inner = layer.contains("effects") && layer.at("effects").contains("asGroup");
    checkbox("blend.inner", "Blend Interior Effects as Group", r.x, y, 26, inner, [this, inner] {
        const Json* l = layerById(m_style->id);
        Json j = l && l->contains("effects") ? l->at("effects") : object({{"on", Json(true)}, {"list", Json::array()}});
        j["asGroup"] = Json(!inner);
        j["id"] = Json(static_cast<double>(m_style->id));
        j["live"] = Json(true);
        if (!qd_photo_do(photo(), "effects.set", j.dump(0).c_str())) fails();
        refresh();
    });
    y += 28;
    checkbox("blend.clips", "Blend Clipped Layers as Group", r.x, y, 26, together, [send, together] { send("clipsTogether", Json(!together)); });
    y += 28;
    checkbox("blend.shapes", "Transparency Shapes Layer", r.x, y, 26, shapes, [send, shapes] { send("shapes", Json(!shapes)); });
    y += 38;
    // Blend If: two ramps with a dark and a light end each; Alt parts an end in two, and it fades between them.
    text("Blend If", {r.x, y, 62, 26}, 12, C::textMuted);
    static constexpr std::array<const char*, 4> kOf{"Gray", "Red", "Green", "Blue"};
    const auto of = static_cast<std::size_t>(std::clamp(m_style->range, 0, 3));
    const Rect ob{r.x + 64, y, half - 64, 26};
    dropdown("blend.if", kOf[of], ob, [this, ob, of] {
        std::vector<Row> rows;
        for (std::size_t i = 0; i < 4; ++i) { Row q; q.label = kOf[i]; q.ui = std::to_string(i); q.check = i == of ? "on" : ""; rows.push_back(q); }
        openMenu(rows, ob.x, ob.bottom() + 4, [this](const Row& q) { m_style->range = std::atoi(q.ui.c_str()); });
    });
    y += 34;
    for (const auto& [key, label] : {std::pair{"self", "This Layer"}, std::pair{"under", "Underlying Layer"}}) {
        const Json::Array v = now.at(key).asArray()[of].asArray();
        std::array<double, 4> at{};
        for (std::size_t i = 0; i < 4; ++i) at[i] = v[i].asNumber();
        const auto said = [&](std::size_t i) { return at[i] == at[i + 1] ? trimmed(at[i], 0) : trimmed(at[i], 0) + " / " + trimmed(at[i + 1], 0); };
        text(label, {r.x, y, half, 18}, 12, C::textMuted);
        text(said(0) + "   " + said(2), {r.x + half, y, half + 20, 18}, 12, C::text, 400, 2, true);
        const Rect bar{r.x + 6, y + 20, r.w - 12, 12};
        const std::uint32_t tone = of == 1 ? 0xFF0000 : of == 2 ? 0x00FF00 : of == 3 ? 0x0000FF : 0xFFFFFF;
        {
            const Painter::Plain plain(m_painter);
            for (int i = 0; i < static_cast<int>(bar.w); ++i) {
                const float k = static_cast<float>(i) / bar.w;
                const auto part = [&](int shift) { return static_cast<std::uint32_t>(std::lround(static_cast<float>(tone >> shift & 255) * k)) << shift; };
                m_c->fillRect({bar.x + static_cast<float>(i), bar.y, 1, bar.h}, rgb(part(16) | part(8) | part(0)));
            }
        }
        m_c->strokeRect(bar, 1, ControlInk::border);
        const auto xOf = [&](double n) { return bar.x + static_cast<float>(n / 255) * bar.w; };
        for (std::size_t i = 0; i < 4; ++i) {
            const float px = xOf(at[i]);
            const bool left = i % 2 == 0, split = at[i - i % 2] != at[i - i % 2 + 1];
            if (!split && !left) continue;
            const float l = split && !left ? 0.0f : 6.0f, q = split && left ? 0.0f : 6.0f;  // half a mark each, once parted
            m_c->fillPolygon({{px - l, bar.bottom() + 10}, {px, bar.bottom() + 1}, {px + q, bar.bottom() + 10}}, i < 2 ? C::text : C::textStrong);
            Hit& h = hit({px - 7, bar.bottom() - 2, 14, 15}, std::string("blend.") + key + "." + std::to_string(i));
            h.tip = "Alt+drag parts it, and the layer fades between the halves";
            const auto drag = [this, now, send, key = std::string(key), of, i, bar](const Mouse& m) {
                Json n = now;
                Json::Array all = n.at(key).asArray(), four = all[of].asArray();
                std::array<double, 4> k{};
                for (std::size_t c = 0; c < 4; ++c) k[c] = four[c].asNumber();
                const double to = std::clamp(std::round((m.x - bar.x) / bar.w * 255.0), 0.0, 255.0);
                const std::size_t pair = i - i % 2;
                if (k[pair] == k[pair + 1] && !(m.mods & ModAlt)) k[pair] = k[pair + 1] = to;
                else if (k[pair] == k[pair + 1]) k[to < k[pair] ? pair : pair + 1] = to;
                else k[i] = to;
                if (pair == 0) { k[1] = std::min(k[1], k[2]); k[0] = std::min(k[0], k[1]); if (i == 1) k[1] = std::max(k[1], k[0]); }
                else { k[2] = std::max(k[2], k[1]); k[3] = std::max(k[3], k[2]); }
                for (std::size_t c = 0; c < 4; ++c) four[c] = Json(k[c]);
                all[of] = Json(four);
                n[key] = Json(all);
                send("blending", n);
            };
            h.drag = drag;
        }
        y += 48;
    }
}

}  // namespace foto

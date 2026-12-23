// FotoDraft 2027 - Layer Style: every effect of a layer in one dialog, the picture changing behind it. The effects, their
// values and their limits come from the engine, so a new one there is a new row here.
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;
using L = Look;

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
constexpr std::array<std::array<const char*, 2>, 3> kSides{{{"outside", "Outside"}, {"inside", "Inside"}, {"center", "Center"}}};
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
    if (!chosen.empty() && !effectNow(chosen).at("on").asBool()) styleSet("on", Json(true));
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
    const Json* l = layerById(id);
    const Json now = l && l->contains("effects") ? l->at("effects") : Json();
    m_style.reset();
    qd_photo_do(photo(), "history.revert", nullptr);
    if (ok && now.isObject() && now.dump(0) != before) {  // everything that was tried is one step
        Json j = now;
        j["id"] = Json(static_cast<double>(id));
        run("effects.set", j);
    } else refresh();
}

void Editor::drawStyle() {
    if (!m_style) return;
    const float in = since(m_style->born, 140);
    hit({0, 0, m_w, m_h}, "style.behind").down = [](const Mouse&) {};
    const float w = 640, h = 474, side = 196, pad = 20;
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
    m_painter.place(in, (1 - in) * 8);
    m_c->fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 6}, 13, rgba(0x00000080));
    m_c->fillRoundRect(r, 12, rgb(0x262626));
    m_c->strokeRoundRect(r, 12, 1, L::line);
    hit(r, "style");
    const Json* layer = layerById(m_style->id);
    text("Layer Style", {r.x + pad, r.y + 12, 100, 26}, 15, L::strong, 600);
    if (layer) text(layer->at("name").asString(), {r.x + pad + 100, r.y + 13, r.w - 2 * pad - 100, 26}, 12.5f, L::muted);
    Hit& t = hit({r.x, r.y, r.w, 48}, "style.title");
    t.down = [this](const Mouse& m) { m_drag.sx = m.x - m_style->x; m_drag.sy = m.y - m_style->y; };
    t.drag = [this](const Mouse& m) { m_style->x = m.x - m_drag.sx; m_style->y = std::max(6.0f, m.y - m_drag.sy); };
    m_c->fillRect({r.x, r.y + 48, r.w, 1}, L::line);
    m_c->fillRect({r.x + side, r.y + 48, 1, r.h - 48 - 60}, L::line);
    m_c->fillRect({r.x, r.bottom() - 60, r.w, 1}, L::line);

    // The effects: a row chooses, its box switches.
    float y = r.y + 58;
    for (const Json& k : kinds().asArray()) {
        const std::string id = k.at("id").asString(), key = "style." + id;
        const bool on = effectNow(id).at("on").asBool(), chosen = m_style->chosen == id;
        const Rect b{r.x + 10, y, side - 20, 32};
        if (chosen) m_c->fillRoundRect(b, 6, L::row); else lit(b, 6, key);
        text(k.at("label").asString(), {b.x + 34, b.y, b.w - 40, b.h}, 12.5f, chosen || on ? L::strong : L::text, chosen ? 600 : 400);
        hit(b, key).down = [this, id](const Mouse&) { finishField(true); m_style->chosen = id; };
        checkbox(key + ".on", "", b.x + 10, b.y, b.h, on, [this, id, on] { finishField(true); m_style->chosen = id; styleSet("on", Json(!on)); });
        y += 34;
    }

    // The chosen one's values.
    const Json* k = kind(m_style->chosen);
    if (!k) { m_painter.place(1, 0); return; }
    const Json e = effectNow(m_style->chosen);
    const float x = r.x + side + pad, cw = r.right() - pad - x, half = (cw - 20) / 2;
    y = r.y + 62;
    const auto blend = [&](const char* key, const Rect& b) {
        dropdown(std::string("style.v.") + key, blendName(e.at(key).asString()), b, [this, b, key = std::string(key), now = e.at(key).asString()] {
            openMenu(blendRows(now, false), b.x, b.bottom() + 4, [this, key](const Row& q) { styleSet(key, Json(q.ui)); });
        });
    };
    const auto colour = [&](const char* name, const std::string& hex, const Rect& b, const std::string& id, std::function<void(const std::string&)> set) {
        if (*name) text(name, {b.x, b.y, 62, b.h}, 12, L::muted);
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
    const bool bevel = m_style->chosen == "bevel", gradient = m_style->chosen == "gradientOverlay" || (m_style->chosen == "stroke" && e.at("useGradient").asBool());
    text(bevel ? "Highlight" : "Blend", {x, y, 62, 26}, 12, L::muted);
    blend("blend", {x + 64, y, half - 64, 26});
    if (!gradient) colour(bevel ? "" : "Colour", e.at("colour").asString(), {x + half + 20, y, half, 26}, "style.c.colour", [this](const std::string& c) { styleSet("colour", Json(c)); });
    y += 36;
    if (bevel) {
        text("Shadow", {x, y, 62, 26}, 12, L::muted);
        blend("shadeBlend", {x + 64, y, half - 64, 26});
        colour("", e.at("shade").asString(), {x + half + 20, y, half, 26}, "style.c.shade", [this](const std::string& c) { styleSet("shade", Json(c)); });
        y += 36;
    }
    if (m_style->chosen == "stroke") {
        text("Position", {x, y, 62, 26}, 12, L::muted);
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
        text(label, {b.x, b.y, b.w - 74, 22}, 12, L::muted);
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
            m_c->fillRect({bar.x + static_cast<float>(i), bar.y, 1, bar.h}, rgb(mix(0) << 16 | mix(1) << 8 | mix(2)));
        }
        m_c->strokeRect(bar, 1, L::buttonRing);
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
        text("Style", {x, y, 62, 26}, 12, L::muted);
        std::string shown;
        for (const auto& [v, name] : kStyles) if (g.at("style").asString() == v) shown = name;
        const Rect b{x + 64, y, half - 64, 26};
        dropdown("style.g.style", shown, b, [this, b, put] {
            std::vector<Row> rows;
            for (const auto& [v, name] : kStyles) { Row q; q.label = name; q.ui = v; rows.push_back(q); }
            openMenu(rows, b.x, b.bottom() + 4, [put](const Row& q) { put("style", Json(q.ui)); });
        });
        checkbox("style.g.reverse", "Reverse", x + half + 20, y, 26, back, [put, back] { put("reverse", Json(!back)); });
        y += 34;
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

    button("style.ok", "OK", {r.right() - pad - 84, r.bottom() - 46, 84, 30}, [this] { closeStyle(true); }, true);
    button("style.cancel", "Cancel", {r.right() - pad - 84 - 8 - 84, r.bottom() - 46, 84, 30}, [this] { closeStyle(false); });
    button("style.reset", "Reset", {r.x + side + pad, r.bottom() - 46, 72, 30}, [this, start = k->at("start")] {
        for (const auto& [key, v] : start.asObject()) if (key != "effect" && key != "on") styleSet(key, v);
    });
    m_painter.place(1, 0);
}

}  // namespace foto

// FotoDraft 2027 - the tools: what the pointer does on the picture.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using qd::Json;

namespace {
bool paints(const std::string& t) {
    return t == "brush" || t == "pencil" || t == "eraser" || t == "stamp" || t == "patternStamp" || t == "historyBrush" || t == "mixer" || t == "smudge" || t == "heal" || t == "remove" || t == "healingBrush" || t == "replace" || t == "backgroundEraser" || t == "blur" || t == "sharpen" || t == "dodge" || t == "burn" || t == "sponge";
}
bool selects(const std::string& t) { return t == "marquee" || t == "ellipseMarquee" || t == "lasso" || t == "polygonLasso"; }
bool draws(const std::string& t) { return t == "rectangle" || t == "ellipse" || t == "line"; }
Json pointsOf(const std::vector<std::array<double, 2>>& p) {
    Json a = Json::array();
    for (const auto& [x, y] : p) a.push(Json(Json::Array{Json(x), Json(y)}));
    return a;
}
}  // namespace

std::array<double, 2> Editor::toDoc(float x, float y) const {
    const Doc& d = m_docs[m_at];
    return {(x - m_view.x - d.x) / d.zoom, (y - m_view.y - d.y) / d.zoom};
}
std::array<float, 2> Editor::toScreen(double x, double y) const {
    const Doc& d = m_docs[m_at];
    return {static_cast<float>(m_view.x + d.x + x * d.zoom), static_cast<float>(m_view.y + d.y + y * d.zoom)};
}

std::string Editor::toolNow(unsigned mods) const {
    if (m_space) return "hand";
    if (m_box || m_crop) return m_tool;
    if ((mods & ModAlt) && (m_tool == "brush" || m_tool == "bucket" || m_tool == "gradient")) return "eyedropper";
    if ((mods & ModCtrl) && !(mods & ModAlt) && (paints(m_tool) || selects(m_tool) || draws(m_tool)) && m_polygon.empty()) return "move";
    return m_tool;
}

void Editor::setTool(const std::string& id) {
    const Tool* t = m_spec.tool(id);
    if (!t) return;
    if (!t->later.empty()) { say(t->label + ": " + t->later); return; }
    if (id != m_tool) finishTool(true);
    m_tool = id;
    for (std::size_t g = 0; g < m_spec.tools.size(); ++g)
        for (const Tool& k : m_spec.tools[g])
            if (k.id == id) m_groupTool[static_cast<int>(g)] = id;
    if (id == "crop" && photo()) m_crop = {{0, 0, m_info.at("width").asNumber(), m_info.at("height").asNumber()}};
    redraw();
}

void Editor::finishTool(bool keep) {
    if (m_typing) {
        const Typing t = std::exchange(m_typing, std::nullopt).value();
        if (t.made && !keep) run("history.revert");
        else if (t.made && t.text.empty() && t.was.empty()) run("history.revert");
        else if (t.made && t.before.empty() && t.was == t.text) {}  // it was only looked at
        else if (t.made) run("text.set", object({{"id", Json(static_cast<double>(t.id))}, {"text", Json(t.text)}, {"label", Json(t.was.empty() ? "Type Tool" : "Edit Text")}}));
    }
    if (m_box) {
        const Box& k = *m_box;
        if (keep && !m_placing) m_turned = {{k.sx, k.sy, k.turn * 180 / 3.14159265358979323846, k.cx - k.ox - k.w / 2, k.cy - k.oy - k.h / 2}};
        m_box.reset();
        const bool placing = std::exchange(m_placing, false);
        qd_photo_transform_end(photo(), keep, placing ? "Place" : "Free Transform");
        if (placing && !keep) qd_photo_do(photo(), "history.revert", nullptr);  // the picture came with the box and goes with it
        refresh();
    }
    if (!m_polygon.empty()) {
        const auto p = std::exchange(m_polygon, {});
        if (keep && p.size() > 2)
            run("select.path", object({{"points", pointsOf(p)}, {"mode", Json(m_drag.mode.empty() ? m_opt.mode : m_drag.mode)}, {"feather", Json(m_opt.feather)}, {"antialias", Json(m_opt.antialias)}, {"label", Json("Polygonal Lasso")}}));
    }
    if (m_crop) {
        const auto [x, y, w, h] = *std::exchange(m_crop, std::nullopt);
        const double W = m_info.at("width").asNumber(), H = m_info.at("height").asNumber();
        const bool turned = std::exchange(m_cropTurned, false), size = m_opt.ratio == "size";
        m_levelling = false;
        if (!keep) { if (turned) run("history.revert"); }
        else if (photo() && (turned || size || std::fabs(x) > 0.5 || std::fabs(y) > 0.5 || std::fabs(w - W) > 0.5 || std::fabs(h - H) > 0.5)) {
            Json j = object({{"x", Json(std::round(x))}, {"y", Json(std::round(y))}, {"w", Json(std::max(1.0, std::round(w)))}, {"h", Json(std::max(1.0, std::round(h)))}, {"delete", Json(m_opt.deleteCropped)}});
            if (m_opt.cropFill == "back") j["fill"] = Json(m_back);
            if (size) j["live"] = Json(true);  // cut, then made as large as was asked for: one step
            if (run("image.crop", j) && size) run("image.size", object({{"w", Json(m_opt.cropW)}, {"h", Json(m_opt.cropH)}, {"ppi", Json(m_opt.cropPpi)}, {"label", Json("Crop")}}));
        }
        if (m_tool == "crop") m_tool = "move";
    }
    m_drag = {};
    redraw();
}

// ---------------------------------------------------------------- free transform
void Editor::beginTransform() {
    if (m_box || !photo()) return;
    const Json b = m_info.contains("bounds") ? m_info.at("bounds") : Json();
    if (!qd_photo_transform_begin(photo())) { fails(); return; }
    Box k;
    if (b.isArray()) {
        k.ox = b.asArray()[0].asNumber();
        k.oy = b.asArray()[1].asNumber();
        k.w = b.asArray()[2].asNumber();
        k.h = b.asArray()[3].asNumber();
    }
    if (k.w < 1 || k.h < 1) { qd_photo_transform_end(photo(), 0, ""); say("Select one layer to transform"); return; }
    k.cx = k.ox + k.w / 2;
    k.cy = k.oy + k.h / 2;
    m_box = k;
    redraw();
}
std::optional<Editor::Box> Editor::controlsBox() const {
    if (!m_opt.controls || m_tool != "move" || m_box || m_crop || m_typing || m_drag.on || !m_info.contains("bounds")) return std::nullopt;
    const Json* a = activeLayer();
    if (!a || a->at("kind").asString() == "adjustment" || a->at("locked").asBool() || !a->at("visible").asBool()) return std::nullopt;
    const Json& b = m_info.at("bounds");
    Box k;
    k.ox = b.asArray()[0].asNumber();
    k.oy = b.asArray()[1].asNumber();
    k.w = b.asArray()[2].asNumber();
    k.h = b.asArray()[3].asNumber();
    if (k.w < 1 || k.h < 1) return std::nullopt;
    k.cx = k.ox + k.w / 2;
    k.cy = k.oy + k.h / 2;
    return k;
}

void Editor::resetTool(bool all) {
    finishTool(true);
    const decltype(m_opt) fresh = m_optAsItComes;
    if (all) { m_opt = fresh; if (m_tool != "crop") { redraw(); return; } }
    const std::string& t = m_tool;
    if (t == "move") { m_opt.autoSelect = fresh.autoSelect; m_opt.groups = fresh.groups; m_opt.controls = fresh.controls; }
    else if (selects(t) || t == "polygonLasso" || t == "wand") { m_opt.mode = fresh.mode; m_opt.feather = fresh.feather; m_opt.antialias = fresh.antialias; m_opt.tolerance = fresh.tolerance; m_opt.contiguous = fresh.contiguous; m_opt.allLayers = fresh.allLayers; m_opt.style = fresh.style; m_opt.across = fresh.across; m_opt.down = fresh.down; }
    else if (paints(t)) { m_brush = Json(); m_brushAt = -1; m_opt.eraser = fresh.eraser; m_opt.size = fresh.size; m_opt.hardness = fresh.hardness; m_opt.opacity = fresh.opacity; m_opt.flow = fresh.flow; m_opt.strength = fresh.strength; m_opt.pressure = fresh.pressure; }
    else if (types(t)) m_type = startType();
    else if (draws(t)) { m_opt.filled = fresh.filled; m_opt.strokeWidth = fresh.strokeWidth; m_opt.radius = fresh.radius; }
    else if (t == "crop") { m_opt.ratio = fresh.ratio; m_opt.deleteCropped = fresh.deleteCropped; }
    redraw();
}

double Editor::cropRatio() const {
    if (m_opt.ratio == "original") return m_info.at("width").asNumber(1) / m_info.at("height").asNumber(1);
    if (m_opt.ratio == "size") return m_opt.cropW / std::max(1.0f, m_opt.cropH);
    const std::size_t colon = m_opt.ratio.find(':');
    if (colon == std::string::npos) return 0;
    const double w = std::atof(m_opt.ratio.c_str()), h = std::atof(m_opt.ratio.c_str() + colon + 1);
    return w > 0 && h > 0 ? w / h : 0;
}
// The picture is turned at once, as a change that is no step yet; the frame is the largest that has no empty corner.
void Editor::straighten(double degrees) {
    if (!m_crop || std::fabs(degrees) < 0.01) { redraw(); return; }
    const double W = m_info.at("width").asNumber(1), H = m_info.at("height").asNumber(1), t = std::fabs(degrees) * std::numbers::pi / 180, c = std::cos(t), s = std::sin(t);
    if (!run("image.turn", object({{"degrees", Json(degrees)}, {"live", Json(true)}}))) return;
    m_cropTurned = true;
    const double nw = m_info.at("width").asNumber(), nh = m_info.at("height").asNumber();
    const double r = cropRatio() > 0 ? cropRatio() : W / H;  // r wide for every one high
    const double high = std::min(W / (r * c + s), H / (r * s + c));
    m_crop = {{(nw - high * r) / 2, (nh - high) / 2, high * r, high}};
    fit();
    redraw();
}
void Editor::fitCrop() {
    const double k = cropRatio();
    if (!m_crop || k <= 0) return;
    auto [x, y, w, h] = *m_crop;
    const double cx = x + w / 2, cy = y + h / 2;
    if (w / h > k) w = h * k; else h = w / k;  // as large as fits in the frame there was
    m_crop = {{cx - w / 2, cy - h / 2, w, h}};
    redraw();
}

void Editor::sendTransform() {
    if (!m_box) return;
    const Box& k = *m_box;
    const double c = std::cos(k.turn), s = std::sin(k.turn), mx = k.ox + k.w / 2, my = k.oy + k.h / 2;
    const double a = c * k.sx, b = s * k.sx, cc = -s * k.sy, d = c * k.sy;
    m_stale = true;
    if (!qd_photo_transform_to(photo(), a, b, cc, d, k.cx - a * mx - cc * my, k.cy - b * mx - d * my)) fails();
    redraw();
}
std::array<std::array<float, 2>, 4> Editor::boxOnScreen() const {
    std::array<std::array<float, 2>, 4> q{};
    if (m_crop) {
        const auto [x, y, w, h] = *m_crop;
        return {toScreen(x, y), toScreen(x + w, y), toScreen(x + w, y + h), toScreen(x, y + h)};
    }
    if (!m_box) return q;
    const Box& k = *m_box;
    const double c = std::cos(k.turn), s = std::sin(k.turn);
    constexpr std::array<std::array<double, 2>, 4> at{{{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}}};
    for (std::size_t i = 0; i < 4; ++i) {
        const double x = at[i][0] * k.w * k.sx, y = at[i][1] * k.h * k.sy;
        q[i] = toScreen(k.cx + c * x - s * y, k.cy + s * x + c * y);
    }
    return q;
}
int Editor::handleAt(float x, float y) const {
    const auto q = boxOnScreen();
    for (int i = 0; i < 8; ++i) {
        const auto& a = q[static_cast<std::size_t>(i / 2)];
        const auto& b = q[static_cast<std::size_t>((i / 2 + 1) % 4)];
        const float hx = i % 2 ? (a[0] + b[0]) / 2 : a[0], hy = i % 2 ? (a[1] + b[1]) / 2 : a[1];
        if (std::fabs(x - hx) <= 8 && std::fabs(y - hy) <= 8) return i;
    }
    bool in = false;
    for (std::size_t i = 0, j = 3; i < 4; j = i++)
        if ((q[i][1] > y) != (q[j][1] > y) && x < (q[j][0] - q[i][0]) * (y - q[i][1]) / (q[j][1] - q[i][1]) + q[i][0]) in = !in;
    return in ? 8 : 9;
}

// ---------------------------------------------------------------- text
void Editor::pick(double x, double y, bool back) {
    std::uint8_t px[4] = {};
    if (x < 0 || y < 0 || x >= m_info.at("width").asNumber() || y >= m_info.at("height").asNumber()) return;
    if (qd_photo_pixels(photo(), static_cast<int>(x), static_cast<int>(y), 1, 1, px) && px[3]) setColour(hexOf(px[0], px[1], px[2]), back);
}

// ---------------------------------------------------------------- pointer on the picture
void Editor::viewDown(const Mouse& m) {
    if (!photo()) return;
    land();
    m_stale = true;
    const auto [x, y] = toDoc(m.x, m.y);
    const std::string tool = m.button == 2 ? "hand" : toolNow(m.mods);
    if (m.button == 1 && brushes(tool)) { openPicker(m.x + 6, m.y + 6); return; }  // the brushes, beside the pointer
    if (m.button == 1) {  // the layers under the pointer
        std::vector<Row> rows;
        if (const std::uint32_t id = qd_photo_layer_at(photo(), static_cast<float>(x), static_cast<float>(y)))
            for (const LayerRow& r : m_rows)
                if (r.id == id) { Row k; k.label = "Select \"" + r.j->at("name").asString() + "\""; k.command = "layer.select"; k.args = object({{"id", Json(static_cast<double>(id))}}); rows.push_back(k); rows.push_back({}); rows.back().separator = true; }
        for (const Menu& menu : m_spec.menus)
            for (const Row& r : menu.items)
                if (r.ui == "edit.transform" || r.command == "layer.via.copy" || r.command == "select.none" || r.command == "select.inverse" || r.command == "layer.duplicate" || r.command == "layer.mergeDown") rows.push_back(r);
        openMenu(std::move(rows), m.x, m.y);
        return;
    }
    const std::string mode = (m.mods & ModShift) && (m.mods & ModAlt) ? "intersect" : m.mods & ModShift ? "add" : m.mods & ModAlt ? "subtract" : m_opt.mode;
    if (const auto k = controlsBox(); k && tool == "move") {  // its handles are taken hold of at once
        m_box = k;
        const int h = handleAt(m.x, m.y);
        m_box.reset();
        if (h < 8) beginTransform();
    }
    if (tool == "move" && !m_box && !m_crop && !m_typing)
        if (const int g = guideAt(m.x, m.y); g >= 0) { guideDown(g, m_info.at("guides").asArray()[static_cast<std::size_t>(g)].at("way").asString() != "horizontal", m); return; }
    const bool polygon = tool == "polygonLasso" && !m_polygon.empty();
    m_drag = {};
    m_drag.on = true;
    m_drag.tool = tool;
    m_drag.x0 = m_drag.x1 = x;
    m_drag.y0 = m_drag.y1 = y;
    m_drag.sx = m.x;
    m_drag.sy = m.y;
    m_drag.viewX = doc()->x;
    m_drag.viewY = doc()->y;
    m_drag.mode = mode;
    m_alongX.reset();
    m_alongY.reset();
    if (tool == "hand") return;
    if (m_box || m_crop || tool == "marquee" || tool == "ellipseMarquee" || draws(tool) || tool == "gradient" || tool == "type") {
        lookForLines(true);
        if (!m_box && !m_crop) { m_drag.x0 = m_drag.x1 = snapped(x, true, m.mods); m_drag.y0 = m_drag.y1 = snapped(y, false, m.mods); }
    }
    if (tool == "zoom") { m_drag.box.sx = doc()->zoom; return; }
    if (m_crop && (m_levelling || (m.mods & ModCtrl))) { m_drag.tool = "level"; return; }  // along what should lie level or stand upright
    if (m_box || m_crop) {
        m_drag.tool = m_box ? "box" : "cropBox";
        m_drag.handle = handleAt(m.x, m.y);
        if (m_box) m_drag.box = *m_box;
        else {
            m_drag.rect = *m_crop;
            // The whole picture is where a crop starts; dragging inside it draws the crop instead of pushing the frame away.
            const auto [cx, cy, cw, ch] = *m_crop;
            if (m_drag.handle == 8 && cx == 0 && cy == 0 && cw == m_info.at("width").asNumber() && ch == m_info.at("height").asNumber()) m_drag.handle = 9;
        }
        if (m.twice && m_drag.handle == 8) finishTool(true);
        return;
    }
    if (m_typing) {
        if (typeDown(m, x, y)) return;
        const bool made = m_typing->made;
        finishTool(true);  // away from it: it is done
        if (made || !types(tool)) { m_drag.on = false; return; }
        m_drag.on = true;
        m_drag.tool = tool;
        m_drag.x0 = m_drag.x1 = x;
        m_drag.y0 = m_drag.y1 = y;
    }
    if (tool == "eyedropper") { pick(x, y, (m.mods & ModAlt) && m_tool == "eyedropper"); return; }
    if (tool == "move") {
        if (m_opt.autoSelect || m_tool != "move") {
            std::uint32_t id = qd_photo_layer_at(photo(), static_cast<float>(x), static_cast<float>(y));
            if (m_opt.groups)  // the outermost group it is in
                for (bool up = id != 0; up;) { up = false; for (const LayerRow& r : m_rows) if (r.id == id && r.parent) { id = r.parent; up = true; break; } }
            if (id && id != static_cast<std::uint32_t>(m_info.at("active").asNumber())) run("layer.select", object({{"id", Json(static_cast<double>(id))}, {"add", Json((m.mods & ModShift) != 0)}}));
        }
        if (const Json* l = typeLayer(); l && m.twice && m_tool == "move") {  // twice on a text: write in it
            const auto id = static_cast<std::uint32_t>(l->at("id").asNumber());
            m_drag.on = false;
            setTool("type");
            typeBegin(id, ~std::size_t{0}, 0);
        }
        return;  // the layer moves once the pointer does
    }
    if (tool == "patch") {
        // Inside what is selected the press takes it to where it should be mended from; outside, a new outline is drawn.
        bool in = false;
        if (m_info.at("selection").isArray() && mode == "new") {
            const Json& b = m_info.at("selection");
            in = x >= b.asArray()[0].asNumber() && y >= b.asArray()[1].asNumber() && x < b.asArray()[0].asNumber() + b.asArray()[2].asNumber() && y < b.asArray()[1].asNumber() + b.asArray()[3].asNumber();
        }
        if (in) m_drag.handle = 1; else m_drag.points.push_back({x, y});
        return;
    }
    if (tool == "redEye") {
        run("edit.redEye", object({{"x", Json(x)}, {"y", Json(y)}, {"pupil", Json(m_opt.pupil / 100)}, {"darken", Json(m_opt.darken / 100)}}));
        m_drag.on = false;
        return;
    }
    if (tool == "magicEraser") {
        run("edit.eraseLike", object({{"x", Json(x)}, {"y", Json(y)}, {"tolerance", Json(m_opt.tolerance)}, {"contiguous", Json(m_opt.contiguous)}, {"allLayers", Json(m_opt.allLayers)}, {"opacity", Json(m_opt.opacity / 100)}}));
        m_drag.on = false;
        return;
    }
    if (tool == "lasso") { m_drag.points.push_back({x, y}); return; }
    if (tool == "polygonLasso") {
        if (polygon) {
            const auto s = toScreen(m_polygon.front()[0], m_polygon.front()[1]);
            if (m.twice || (m_polygon.size() > 2 && std::hypot(s[0] - m.x, s[1] - m.y) < 8)) { finishTool(true); return; }
        }
        m_polygon.push_back({x, y});
        return;
    }
    if (tool == "wand") {
        run("select.similar", object({{"x", Json(x)}, {"y", Json(y)}, {"tolerance", Json(m_opt.tolerance)}, {"contiguous", Json(m_opt.contiguous)}, {"allLayers", Json(m_opt.allLayers)}, {"mode", Json(mode)}}));
        m_drag.on = false;
        return;
    }
    if (tool == "bucket") {
        run("edit.bucket", object({{"x", Json(x)}, {"y", Json(y)}, {"tolerance", Json(m_opt.tolerance)}, {"contiguous", Json(m_opt.contiguous)}, {"colour", Json(m_front)}}));
        m_drag.on = false;
        return;
    }
    if (paints(tool)) {
        if ((tool == "stamp" || tool == "healingBrush") && (m.mods & ModAlt)) {
            m_cloneFrom = {{x, y}};
            m_cloneOffset.reset();
            m_drag.on = false;
            say("Copying from here. Paint where it should go.");
            return;
        }
        if ((tool == "brush" || tool == "pencil" || tool == "mixer") && turnedOn("general.brushLayer") && !m_info.at("onMask").asBool())
            if (const Json* a = activeLayer(); a && a->at("kind").asString() != "pixel") run("layer.new");
        if ((tool == "stamp" || tool == "healingBrush") && !m_cloneFrom) { m_drag.on = false; say("Alt+click where to copy from first"); return; }
        if ((tool == "stamp" || tool == "healingBrush") && (!m_cloneOffset || !m_opt.aligned)) m_cloneOffset = {{(*m_cloneFrom)[0] - x, (*m_cloneFrom)[1] - y}};
        const bool local = tool == "blur" || tool == "sharpen" || tool == "dodge" || tool == "burn" || tool == "sponge";
        const int ink = tool == "brush" || tool == "pencil" ? QD_INK_PAINT : tool == "eraser" ? QD_INK_ERASE : tool == "stamp" ? QD_INK_CLONE : tool == "healingBrush" ? QD_INK_HEAL : tool == "heal" || tool == "remove" ? QD_INK_SPOT : tool == "patternStamp" ? QD_INK_PATTERN : tool == "historyBrush" ? QD_INK_HISTORY : tool == "smudge" ? QD_INK_SMUDGE : tool == "mixer" ? QD_INK_MIX : tool == "replace" ? QD_INK_REPLACE : tool == "backgroundEraser" ? QD_INK_BACKDROP : tool == "blur" ? QD_INK_BLUR : tool == "sharpen" ? QD_INK_SHARPEN
                      : tool == "dodge" ? QD_INK_DODGE : tool == "burn" ? QD_INK_BURN : m.mods & ModAlt ? QD_INK_SATURATE : QD_INK_DESATURATE;
        const Json b = local ? object({{"size", Json(m_opt.size)}, {"hardness", Json(0)}, {"opacity", Json(m_opt.strength / 100)}, {"pressureSize", Json(m_opt.pressure)}, {"smooth", Json(true)}}) : brushNow(tool);
        const qd_photo_pen pen{m.pressure, m.tilt, m.leaning, m.turn, 1};
        if (!qd_photo_stroke_start(photo(), ink, b.dump(0).c_str(), m_front.c_str(), static_cast<float>(x), static_cast<float>(y), &pen,
                                   m_cloneOffset ? static_cast<float>((*m_cloneOffset)[0]) : 0, m_cloneOffset ? static_cast<float>((*m_cloneOffset)[1]) : 0)) {
            fails();
            m_drag.on = false;
        }
        return;
    }
    if (types(tool)) {
        // On a text: go on writing it, where it was pressed.
        std::uint32_t id = qd_photo_layer_at(photo(), static_cast<float>(x), static_cast<float>(y));
        if (typeLayer() && typePart(m.x, m.y) == 8) id = static_cast<std::uint32_t>(typeLayer()->at("id").asNumber());
        if (const Json* l = id ? layerById(id) : nullptr; l && l->at("kind").asString() == "text") {
            typeBegin(id, 0, 0);
            if (m_typing) (void)typeDown(m, x, y); else m_drag.on = false;
            return;
        }
    }
}

void Editor::viewDrag(const Mouse& m) {
    if (!m_drag.on || !photo()) return;
    if (m_drag.tool == "guide") { guideDrag(m); return; }
    m_stale = true;
    auto [x, y] = toDoc(m.x, m.y);
    const std::string& tool = m_drag.tool;
    if (tool == "typing") {
        if (!m_drag.moved && std::hypot(m.x - m_drag.sx, m.y - m_drag.sy) < 3) return;
        m_drag.moved = true;
        typeDrag(m, x, y);
        redraw();
        return;
    }
    if (!m_drag.moved && std::hypot(m.x - m_drag.sx, m.y - m_drag.sy) < 3 && !paints(tool)) return;
    const bool first = !std::exchange(m_drag.moved, true);
    const bool even = (m.mods & ModShift) != 0;
    if (tool == "hand") {
        doc()->x = m_drag.viewX + m.x - m_drag.sx;
        doc()->y = m_drag.viewY + m.y - m_drag.sy;
        doc()->fitted = false;
    } else if (tool == "zoom") {
        if (m_opt.scrubby) {  // to the right is nearer, about the point that was pressed
            const double z = std::clamp(m_drag.box.sx * std::exp((m.x - m_drag.sx) / 120.0), 0.002, 64.0), k = z / m_drag.box.sx;
            const double px = m_drag.sx - m_view.x, py = m_drag.sy - m_view.y;
            doc()->zoom = z;
            doc()->x = px - (px - m_drag.viewX) * k;
            doc()->y = py - (py - m_drag.viewY) * k;
            doc()->fitted = false;
        } else { m_drag.x1 = x; m_drag.y1 = y; }
    } else if (tool == "eyedropper") {
        pick(x, y, false);
    } else if (paints(tool)) {
        const qd_photo_pen pen{m.pressure, m.tilt, m.leaning, m.turn, 1};
        qd_photo_stroke_pen(photo(), static_cast<float>(x), static_cast<float>(y), &pen);
    } else if (tool == "move") {
        if (first) {
            if ((m.mods & ModAlt) && !run("layer.duplicate", object({{"live", Json(true)}}))) { m_drag.on = false; return; }
            if (!qd_photo_transform_begin(photo())) { fails(); m_drag.on = false; return; }
            lookForLines(false);
            m_drag.rect = {};
            if (m_info.contains("bounds")) for (std::size_t i = 0; i < 4; ++i) m_drag.rect[i] = m_info.at("bounds").asArray()[i].asNumber();
        }
        double dx = std::round(x - m_drag.x0), dy = std::round(y - m_drag.y0);
        m_alongX.reset();
        m_alongY.reset();
        if (const auto& b = m_drag.rect; b[2] > 0) {  // an edge or the middle of it lands on what is near
            dx = snapped(b[0] + dx, true, m.mods, {0, b[2] / 2, b[2]}) - b[0];
            dy = snapped(b[1] + dy, false, m.mods, {0, b[3] / 2, b[3]}) - b[1];
        }
        if (even) (std::fabs(dx) > std::fabs(dy) ? dy : dx) = 0;
        qd_photo_transform_to(photo(), 1, 0, 0, 1, dx, dy);
        m_drag.x1 = m_drag.x0 + dx;
        m_drag.y1 = m_drag.y0 + dy;
    } else if (tool == "patch" && m_drag.handle == 1) {
        m_drag.x1 = x;
        m_drag.y1 = y;
    } else if (tool == "lasso" || tool == "patch") {
        m_drag.points.push_back({x, y});
    } else if (tool == "box") {
        Box k = m_drag.box;
        const double c = std::cos(k.turn), s = std::sin(k.turn), dx = x - m_drag.x0, dy = y - m_drag.y0;
        if (m_drag.handle == 8) {
            k.cx += dx;
            k.cy += dy;
        } else if (m_drag.handle == 9) {
            k.turn += std::atan2(y - k.cy, x - k.cx) - std::atan2(m_drag.y0 - k.cy, m_drag.x0 - k.cx);
            if (even) k.turn = std::round(k.turn / (std::numbers::pi / 12)) * std::numbers::pi / 12;
        } else {
            // The side across from the handle stays; Alt keeps the middle, and a corner keeps the shape unless Shift.
            const double lx = c * dx + s * dy, ly = -s * dx + c * dy;
            const int h = m_drag.handle;
            const double hx = h == 0 || h == 7 || h == 6 ? -1 : h == 1 || h == 5 ? 0 : 1, hy = h <= 2 ? -1 : h == 3 || h == 7 ? 0 : 1;
            const bool middle = (m.mods & ModAlt) != 0;
            const double w0 = k.w * k.sx, h0 = k.h * k.sy, many = middle ? 2 : 1;
            double w = w0 + hx * lx * many, hh = h0 + hy * ly * many;
            if (hx != 0 && hy != 0 && !even) {
                const double f = std::fabs(w / w0) > std::fabs(hh / h0) ? w / w0 : hh / h0;
                w = w0 * f;
                hh = h0 * f;
            }
            if (std::fabs(w) < 1) w = w < 0 ? -1 : 1;
            if (std::fabs(hh) < 1) hh = hh < 0 ? -1 : 1;
            k.sx = w / k.w;
            k.sy = hh / k.h;
            if (!middle) {
                const double mx = hx * (w - w0) / 2, my = hy * (hh - h0) / 2;
                k.cx += c * mx - s * my;
                k.cy += s * mx + c * my;
            }
        }
        m_box = k;
        sendTransform();
    } else if (tool == "cropBox") {
        auto [rx, ry, rw, rh] = m_drag.rect;
        const int h = m_drag.handle;
        if (h == 9) { x = snapped(x, true, m.mods); y = snapped(y, false, m.mods); }
        else if (h < 8) {  // the edge that is held, not the pointer beside it
            const bool l = h == 0 || h == 6 || h == 7, t = h <= 2;
            if (h != 1 && h != 5) x += snapped((l ? rx : rx + rw) + x - m_drag.x0, true, m.mods) - ((l ? rx : rx + rw) + x - m_drag.x0);
            if (h != 3 && h != 7) y += snapped((t ? ry : ry + rh) + y - m_drag.y0, false, m.mods) - ((t ? ry : ry + rh) + y - m_drag.y0);
        }
        const double dx = x - m_drag.x0, dy = y - m_drag.y0;
        if (h == 8) { rx += dx; ry += dy; }
        else if (h == 9) { rx = std::min(m_drag.x0, x); ry = std::min(m_drag.y0, y); rw = std::fabs(dx); rh = std::fabs(dy); }
        else {
            if (h == 0 || h == 7 || h == 6) { const double r = rx + rw; rx = std::min(rx + dx, r - 1); rw = r - rx; }
            if (h == 2 || h == 3 || h == 4) rw = std::max(1.0, rw + dx);
            if (h <= 2) { const double b = ry + rh; ry = std::min(ry + dy, b - 1); rh = b - ry; }
            if (h >= 4 && h <= 6) rh = std::max(1.0, rh + dy);
        }
        const auto& was = m_drag.rect;
        if ((m.mods & ModAlt) && h < 8) {  // both sides, about the middle
            rw = std::max(1.0, was[2] + 2 * (rw - was[2]));
            rh = std::max(1.0, was[3] + 2 * (rh - was[3]));
            rx = was[0] + (was[2] - rw) / 2;
            ry = was[1] + (was[3] - rh) / 2;
        }
        rw = std::max(1.0, rw);
        rh = std::max(1.0, rh);
        // The proportion that was chosen; with Shift and none, the one it has.
        if (const double k = cropRatio() > 0 ? cropRatio() : even && h < 8 ? was[2] / std::max(1.0, was[3]) : even && h == 9 ? 1.0 : 0.0; k > 0 && h != 8) {
            // The side that was pulled leads, and the one across from it stays where it was.
            const bool tall = h == 1 || h == 5, side = h == 3 || h == 7, free = h == 9;
            const double w0 = rw, h0 = rh;
            if (tall || (!side && rw / rh < k)) rw = rh * k; else rh = rw / k;
            if ((m.mods & ModAlt) && h < 8) { rx = was[0] + (was[2] - rw) / 2; ry = was[1] + (was[3] - rh) / 2; }
            else if (free) { if (x < m_drag.x0) rx = m_drag.x0 - rw; if (y < m_drag.y0) ry = m_drag.y0 - rh; }
            else if (tall) rx -= (rw - w0) / 2;
            else if (side) ry -= (rh - h0) / 2;
            else { if (h == 0 || h == 6) rx -= rw - w0; if (h <= 2) ry -= rh - h0; }
        }
        m_crop = {{rx, ry, rw, rh}};
    } else {
        m_alongX.reset();
        m_alongY.reset();
        if (tool != "lasso") { x = snapped(x, true, m.mods); y = snapped(y, false, m.mods); }
        if (even && (tool == "marquee" || tool == "ellipseMarquee" || tool == "rectangle" || tool == "ellipse")) {
            const double s = std::max(std::fabs(x - m_drag.x0), std::fabs(y - m_drag.y0));
            x = m_drag.x0 + (x < m_drag.x0 ? -s : s);
            y = m_drag.y0 + (y < m_drag.y0 ? -s : s);
        } else if ((tool == "marquee" || tool == "ellipseMarquee") && m_opt.style != "normal") {
            if (m_opt.style == "size") {  // it has its size already: the pointer carries it
                m_drag.x0 = x;
                m_drag.y0 = y;
                x += m_opt.across;
                y += m_opt.down;
            } else {
                // From a whole pixel to a whole pixel, so that one to one is a square and not one row short of it.
                m_drag.x0 = std::round(m_drag.x0);
                m_drag.y0 = std::round(m_drag.y0);
                const double k = m_opt.across / std::max(0.001f, m_opt.down), w = std::round(std::max(std::fabs(x - m_drag.x0), std::fabs(y - m_drag.y0) * k)), high = std::max(1.0, std::round(w / k));
                x = m_drag.x0 + (x < m_drag.x0 ? -w : w);
                y = m_drag.y0 + (y < m_drag.y0 ? -high : high);
            }
        } else if (even && (tool == "line" || tool == "gradient")) {
            const double t = std::round(std::atan2(y - m_drag.y0, x - m_drag.x0) / (std::numbers::pi / 4)) * std::numbers::pi / 4, r = std::hypot(x - m_drag.x0, y - m_drag.y0);
            x = m_drag.x0 + r * std::cos(t);
            y = m_drag.y0 + r * std::sin(t);
        }
        m_drag.x1 = x;
        m_drag.y1 = y;
    }
    redraw();
}

void Editor::viewUp(const Mouse& m) {
    if (!m_drag.on || !photo()) return;
    if (m_drag.tool == "guide") { guideUp(m); return; }
    const auto d = std::exchange(m_drag, {});
    m_alongX.reset();
    m_alongY.reset();
    m_drag.mode = d.mode;  // a polygon keeps the way it began
    const std::string& tool = d.tool;
    const double x = std::min(d.x0, d.x1), y = std::min(d.y0, d.y1), w = std::fabs(d.x1 - d.x0), h = std::fabs(d.y1 - d.y0);
    if (tool == "typing") {
        if (!d.moved && d.handle == 9) finishTool(true);  // a press beside it ends the writing, a pull moves it
        return;
    }
    if (tool == "level") {
        m_levelling = false;
        if (std::hypot(d.x1 - d.x0, d.y1 - d.y0) < 2) { redraw(); return; }
        double by = std::atan2(d.y1 - d.y0, d.x1 - d.x0) * 180 / std::numbers::pi;
        while (by > 45) by -= 90;  // to the nearer of level and upright
        while (by <= -45) by += 90;
        straighten(-by);
        return;
    }
    if (tool == "eyedropper" || tool == "box" || tool == "cropBox" || tool == "polygonLasso") return;
    if (tool == "hand") { if (d.moved && (m.mods & ModShift)) match(false, true); return; }
    if (tool == "zoom") {
        if (!d.moved) zoomTo(goal().zoom * (m.mods & ModAlt ? 1 / 1.5 : 1.5), m.x - m_view.x, m.y - m_view.y);
        else if (!m_opt.scrubby && w > 0 && h > 0) {  // what the frame was drawn round fills the window
            const double z = std::clamp(std::min(m_view.w / w, m_view.h / h), 0.002, 64.0);
            doc()->fitted = false;
            goTo({z, m_view.w / 2 - (x + w / 2) * z, m_view.h / 2 - (y + h / 2) * z}, 160);
        }
        if (m.mods & ModShift) match(true, true);  // the others too
    } else if (paints(tool)) {
        const Tool* t = m_spec.tool(tool);
        if (!qd_photo_stroke_end(photo(), t ? t->label.c_str() : "Brush")) fails();
        refresh();
    } else if (tool == "move") {
        if (d.moved) { qd_photo_transform_end(photo(), 1, m.mods & ModAlt ? "Duplicate" : "Move"); refresh(); }
    } else if (tool == "patch" && d.handle == 1) {
        const double dx = std::round(d.x1 - d.x0), dy = std::round(d.y1 - d.y0);
        if (d.moved && (dx != 0 || dy != 0)) run("edit.patch", object({{"dx", Json(dx)}, {"dy", Json(dy)}, {"there", Json(m_opt.patchThere)}}));
    } else if (selects(tool) || tool == "patch") {
        if (!d.moved) {  // a click with a selection tool lets go of what is selected
            if (d.mode == "new" && m_info.at("selection").isArray()) run("select.none");
            return;
        }
        const Json how = object({{"mode", Json(d.mode)}, {"feather", Json(m_opt.feather)}, {"antialias", Json(m_opt.antialias)}});
        Json a = how;
        if (tool == "lasso" || tool == "patch") a["points"] = pointsOf(d.points);
        else {
            const bool round = tool == "marquee";  // a rectangle holds whole pixels
            const double l = round ? std::round(x) : x, t = round ? std::round(y) : y;
            a["x"] = Json(l);
            a["y"] = Json(t);
            a["w"] = Json(round ? std::round(x + w) - l : w);
            a["h"] = Json(round ? std::round(y + h) - t : h);
        }
        run(tool == "lasso" || tool == "patch" ? "select.path" : tool == "marquee" ? "select.rectangle" : "select.ellipse", a);
    } else if (tool == "gradient") {
        if (d.moved) run("edit.gradient", object({{"kind", Json(m_opt.radial ? "radial" : "linear")}, {"x0", Json(d.x0)}, {"y0", Json(d.y0)}, {"x1", Json(d.x1)}, {"y1", Json(d.y1)}, {"from", Json(m_front)}, {"to", Json(m_back)}}));
    } else if (draws(tool)) {
        if (!d.moved) return;
        const bool line = tool == "line";
        run("shape.new", object({{"shape", Json(tool)}, {"x", Json(line ? d.x0 : x)}, {"y", Json(line ? d.y0 : y)}, {"w", Json(line ? d.x1 - d.x0 : w)}, {"h", Json(line ? d.y1 - d.y0 : h)}, {"radius", Json(m_opt.radius)}, {"filled", Json(m_opt.filled)}, {"fillColour", Json(m_front)},
                                 {"stroke", Json(line ? m_front : m_back)}, {"strokeWidth", Json(line ? std::max(2.0f, m_opt.strokeWidth) : m_opt.strokeWidth)}}));
    } else if (types(tool)) {
        Typing t;
        t.x = d.moved ? x : d.x0;
        t.y = d.moved ? y : d.y0;
        t.width = d.moved ? w : 0;
        t.height = d.moved ? h : 0;
        t.next = object({{"vertical", Json(tool == "verticalType")}});
        t.moved = m_ticks;
        m_typing = std::move(t);
        redraw();
    }
}

Cursor Editor::viewCursor(const Mouse& m) const {
    if (m_docs.empty()) return Cursor::Arrow;
    const std::string t = toolNow(m.mods);
    if (t == "hand") return Cursor::Hand;
    if (m_crop && (m_levelling || (m.mods & ModCtrl))) return Cursor::Cross;
    if (m_box || m_crop) {
        const int h = handleAt(m.x, m.y);
        constexpr std::array<Cursor, 10> c{Cursor::SizeNWSE, Cursor::SizeNS, Cursor::SizeNESW, Cursor::SizeWE, Cursor::SizeNWSE, Cursor::SizeNS, Cursor::SizeNESW, Cursor::SizeWE, Cursor::Move, Cursor::Cross};
        return c[static_cast<std::size_t>(h)];
    }
    if (t == "move") {
        if (const int g = guideAt(m.x, m.y); g >= 0) return m_info.at("guides").asArray()[static_cast<std::size_t>(g)].at("way").asString() != "horizontal" ? Cursor::SizeWE : Cursor::SizeNS;
        return Cursor::Move;
    }
    if (m_typing && m_typing->made) {
        const auto me = const_cast<Editor*>(this);  // it may ask where the letters lie
        const int part = me->typePart(m.x, m.y);
        constexpr std::array<Cursor, 8> c{Cursor::SizeNWSE, Cursor::SizeNS, Cursor::SizeNESW, Cursor::SizeWE, Cursor::SizeNWSE, Cursor::SizeNS, Cursor::SizeNESW, Cursor::SizeWE};
        if (part >= 0 && part < 8) return c[static_cast<std::size_t>(part)];
        if (part == 9 || (part == 8 && (m.mods & ModCtrl))) return Cursor::Move;
    }
    if (types(t)) return Cursor::Text;
    if (paints(t)) return Cursor::None;  // the brush's own outline is drawn
    return Cursor::Cross;
}

}  // namespace foto

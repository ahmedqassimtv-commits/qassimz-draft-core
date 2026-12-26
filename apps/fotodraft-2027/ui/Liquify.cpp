// FotoDraft 2027 - the Liquify window: the picture of a layer pushed about with brushes. The tools at the left, the picture
// in the middle as the engine bends it, and at the right how the brush works, what is frozen and what is shown.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kPi = 3.14159265f, kSide = 300, kTop = 40, kFoot = 48, kTools = 44;
struct LiquidTool { const char *id, *icon, *tip, *off; int key; };
constexpr std::array<LiquidTool, 12> kLiquid{{{"warp", "lq-warp", "Forward Warp (W)", "", 'W'}, {"reconstruct", "lq-reconstruct", "Reconstruct (R)", "", 'R'}, {"smooth", "lq-smooth", "Smooth (E)", "", 'E'}, {"twirl", "lq-twirl", "Twirl Clockwise (C); Alt turns it back", "", 'C'}, {"pucker", "lq-pucker", "Pucker (S)", "", 'S'}, {"bloat", "lq-bloat", "Bloat (B)", "", 'B'}, {"push", "lq-push", "Push Left (O)", "", 'O'}, {"freeze", "lq-freeze", "Freeze Mask (F)", "", 'F'}, {"thaw", "lq-thaw", "Thaw Mask (D)", "", 'D'}, {"face", "lq-face", "Face (A)", "Finding faces is not in FotoDraft yet", 'A'}, {"hand", "hand", "Hand (H)", "", 'H'}, {"zoom", "zoom", "Zoom (Z)", "", 'Z'}}};
constexpr std::array<std::pair<const char*, int>, 5> kIce{{{"Red", 0xFF2828}, {"Green", 0x28C846}, {"Blue", 0x3C78FF}, {"Yellow", 0xF0D228}, {"Gray", 0x969696}}};
std::filesystem::path pathOf(const std::string& s) { return {std::u8string(s.begin(), s.end())}; }
bool stays(std::string_view tool) { return tool.starts_with("twirl") || tool == "pucker" || tool == "bloat"; }
}  // namespace

void Editor::LiquidGone::operator()(qd_photo_liquid* p) const { qd_photo_liquid_close(p); }

void Editor::openLiquify() {
    finishTool(true);
    if (!photo()) return;
    LiquidWork w;
    if (m_liquidLast) { w = std::move(*m_liquidLast); m_liquidLast.reset(); }  // the brush is as it was the last time
    w.net.reset(qd_photo_liquid_open(photo()));
    if (!w.net) { fails(); return; }
    qd_photo_liquid_area(w.net.get(), w.area.data());
    if (m_smartAt >= 0 && m_smartArgs.at("strokes").isArray()) (void)qd_photo_liquid_load(w.net.get(), m_smartArgs.at("strokes").dump(0).c_str());
    if (w.size <= 0) w.size = std::clamp(std::round(std::max(w.area[2], w.area[3]) / 12.0), 20.0, 600.0);
    w.zoom = 0;
    w.pull.clear();
    w.key.clear();
    w.stamp = 0;
    w.knew = -1;
    w.born = m_clock;
    m_liquid.emplace(std::move(w));
    closeMenus();
    m_flyout.clear();
    redraw();
}
void Editor::closeLiquify(bool keep) {
    if (!m_liquid) return;
    const SmartDone done{*this};
    finishField(true);
    LiquidWork w = std::move(*m_liquid);
    m_liquid.reset();
    m_stale = true;
    redraw();
    auto strokes = Json::parse(qd_photo_liquid_strokes(w.net.get()));
    w.net.reset();
    w.shot = {};
    m_liquidLast = std::move(w);
    if (!keep || !strokes || !strokes->size()) return;
    const Json args = object({{"strokes", *strokes}});
    if (!run("filter.liquify", args)) return;
    m_liquidMesh = *strokes;
    m_lastFilter = "filter.liquify";
    m_lastFilterArgs = args;
}

double Editor::liquidScale() const { const LiquidWork& w = *m_liquid; return w.zoom > 0 ? w.zoom : std::max(1e-4, std::min({(w.view.w - 32.0) / w.area[2], (w.view.h - 32.0) / w.area[3], 4.0})); }
std::array<double, 2> Editor::liquidCorner() const {
    const LiquidWork& w = *m_liquid;
    const double k = liquidScale();
    const auto keep = [](double pan, double size, double room) { return size <= room ? (room - size) / 2 : std::clamp(pan, room - size - 40, 40.0); };
    if (w.zoom <= 0) return {(w.view.w - w.area[2] * k) / 2, (w.view.h - w.area[3] * k) / 2};
    return {keep(w.panX, w.area[2] * k, w.view.w), keep(w.panY, w.area[3] * k, w.view.h)};
}
void Editor::liquidZoom(double to, float x, float y) {
    LiquidWork& w = *m_liquid;
    const double was = liquidScale();
    to = std::clamp(to, 0.02, 32.0);
    const auto [ox, oy] = liquidCorner();
    const double px = (x - ox) / was, py = (y - oy) / was;
    w.zoom = to;
    w.panX = x - px * to;
    w.panY = y - py * to;
    redraw();
}
std::array<double, 2> Editor::liquidAt(float x, float y) const { const auto o = liquidCorner(); const double k = liquidScale(); return {m_liquid->area[0] + (x - m_liquid->view.x - o[0]) / k, m_liquid->area[1] + (y - m_liquid->view.y - o[1]) / k}; }

void Editor::liquidAll(const char* tool, double amount) {  // of all of it: no stroke, and a step like one
    if (!qd_photo_liquid_begin(m_liquid->net.get(), object({{"tool", Json(tool)}, {"amount", Json(amount)}, {"pin", Json(m_liquid->pin)}}).dump(0).c_str())) fails();
    ++m_liquid->stamp;
    redraw();
}
void Editor::liquidDown(const Mouse& m) {
    LiquidWork& w = *m_liquid;
    w.pressX = m.x; w.pressY = m.y;
    w.panFrom = liquidCorner();
    if (m_space || m.button == 2 || w.tool == "hand") { w.pull = "pan"; return; }
    if (w.tool == "zoom") { liquidZoom(liquidScale() * (m.mods & ModAlt ? 1 / 1.6 : 1.6), m.x - w.view.x, m.y - w.view.y); return; }
    std::string tool = w.tool;
    if (m.mods & ModAlt) tool = tool == "twirl" ? "twirlBack" : tool == "pucker" ? "bloat" : tool == "bloat" ? "pucker" : tool == "warp" ? "reconstruct" : tool;
    if (!qd_photo_liquid_begin(w.net.get(), object({{"tool", Json(tool)}, {"size", Json(w.size)}, {"density", Json(w.density)}, {"pressure", Json(w.pressure)}, {"rate", Json(w.rate)}, {"pin", Json(w.pin)}}).dump(0).c_str())) { fails(); return; }
    w.pull = "brush";
    w.stays = stays(tool);
    const auto p = liquidAt(m.x, m.y);
    (void)qd_photo_liquid_to(w.net.get(), p[0], p[1], 0);
    ++w.stamp;
    redraw();
}
void Editor::liquidDrag(const Mouse& m) {
    LiquidWork& w = *m_liquid;
    if (w.pull == "pan") { if (w.zoom <= 0) w.zoom = liquidScale(); w.panX = w.panFrom[0] + m.x - w.pressX; w.panY = w.panFrom[1] + m.y - w.pressY; redraw(); return; }
    if (w.pull != "brush") return;
    const auto p = liquidAt(m.x, m.y);
    (void)qd_photo_liquid_to(w.net.get(), p[0], p[1], 0);
    ++w.stamp;
    redraw();
}
void Editor::liquidBeat(double ms) {  // held in one place, these go on
    if (!m_liquid || m_liquid->pull != "brush" || !m_liquid->stays) return;
    const auto p = liquidAt(m_mouse.x, m_mouse.y);
    (void)qd_photo_liquid_to(m_liquid->net.get(), p[0], p[1], ms / 1000);
    ++m_liquid->stamp;
    redraw();
}
bool Editor::liquidKey(int vk, unsigned mods) {
    LiquidWork& w = *m_liquid;
    if (m_form) return false;
    if (vk == 27) { closeLiquify(false); return true; }
    if (vk == 13) { closeLiquify(true); return true; }
    if (mods & ModCtrl) {
        if (vk == 'Z') { if (qd_photo_liquid_undo(w.net.get(), mods & ModShift ? -1 : 1)) ++w.stamp; }
        else if (vk == '0') w.zoom = 0;
        else if (vk == '1') liquidZoom(1 / m_c->scale().factor(), w.view.w / 2, w.view.h / 2);
        else if (vk == 0xBB) liquidZoom(liquidScale() * 1.5, w.view.w / 2, w.view.h / 2);
        else if (vk == 0xBD) liquidZoom(liquidScale() / 1.5, w.view.w / 2, w.view.h / 2);
        redraw();
        return true;
    }
    if (vk == 0xDB || vk == 0xDD) w.size = std::clamp(std::round(w.size * (vk == 0xDB ? 1 / 1.15 : 1.15)) + (vk == 0xDB ? 0 : 1), 1.0, 15000.0);
    for (const LiquidTool& t : kLiquid) if (t.key == vk && !*t.off) w.tool = t.id;
    redraw();
    return true;
}
void Editor::liquidMesh(bool save) {
    LiquidWork& w = *m_liquid;
    if (save) {
        const std::string at = m_host.saveFile("Mesh", "json");
        if (at.empty()) return;
        auto strokes = Json::parse(qd_photo_liquid_strokes(w.net.get()));
        std::ofstream out(pathOf(at), std::ios::binary | std::ios::trunc);
        out << object({{"app", Json("FotoDraft")}, {"width", Json(w.area[2])}, {"height", Json(w.area[3])}, {"x", Json(w.area[0])}, {"y", Json(w.area[1])}, {"strokes", strokes ? *strokes : Json::array()}}).dump(0);
        if (out.flush()) say("The mesh was written"); else say("The file could not be written");
        return;
    }
    const std::string at = m_host.openFile();
    if (at.empty()) return;
    std::ifstream in(pathOf(at), std::ios::binary);
    auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    if (!j || !j->at("strokes").isArray() || j->at("width").asNumber() < 1 || j->at("height").asNumber() < 1) { say("There is no mesh in this file"); return; }
    // On a picture of another size the net is as large as that one.
    const double kx = w.area[2] / j->at("width").asNumber(), ky = w.area[3] / j->at("height").asNumber(), x0 = j->at("x").asNumber(), y0 = j->at("y").asNumber();
    for (Json& s : (*j)["strokes"].asArray()) {
        if (!s.isObject() || !s.at("points").isArray()) continue;
        s["size"] = Json(s.at("size").asNumber(100) * std::sqrt(kx * ky));
        auto& p = s["points"].asArray();
        for (std::size_t i = 0; i + 2 < p.size(); i += 3) { p[i] = Json(w.area[0] + (p[i].asNumber() - x0) * kx); p[i + 1] = Json(w.area[1] + (p[i + 1].asNumber() - y0) * ky); }
    }
    if (!qd_photo_liquid_load(w.net.get(), j->at("strokes").dump(0).c_str())) fails();
    ++w.stamp;
    redraw();
}

void Editor::liquidView(const Rect& r) {
    LiquidWork& w = *m_liquid;
    m_c->fillRect(r, C::pasteboard);
    w.view = r;
    const double k = liquidScale();
    const auto o = liquidCorner();
    const float l = std::ceil(std::max(r.x, static_cast<float>(r.x + o[0]))), t = std::ceil(std::max(r.y, static_cast<float>(r.y + o[1])));
    const Rect in{l, t, std::max(1.0f, std::floor(std::min(r.right(), static_cast<float>(r.x + o[0] + w.area[2] * k))) - l), std::max(1.0f, std::floor(std::min(r.bottom(), static_cast<float>(r.y + o[1] + w.area[3] * k))) - t)};
    m_c->pushClip(in);
    dotted(in);
    if (w.image) {
        const double f = m_c->scale().factor() * (w.pull == "brush" && w.slow && m_motion ? 0.5 : 1.0);
        const int pw = std::max(1, static_cast<int>(in.w * f)), ph = std::max(1, static_cast<int>(in.h * f));
        const double fx = w.area[0] + (in.x - r.x - o[0]) / k, fy = w.area[1] + (in.y - r.y - o[1]) / k;
        const std::string key = std::to_string(w.whole ? w.stamp : 0) + "|" + trimmed(fx, 3) + "," + trimmed(fy, 3) + "," + trimmed(k * f, 6) + "," + std::to_string(pw) + "x" + std::to_string(ph) + "," + std::to_string(w.ice ? w.iceColour + 1 : 0) + (w.whole ? "" : "-");
        if (w.key != key) {
            w.key = key;
            w.shot = {pw, ph, std::vector<std::uint8_t>(static_cast<std::size_t>(pw) * ph * 4)};
            const auto began = Flow::Clock::now();
            if (!qd_photo_liquid_draw(w.net.get(), fx, fy, k * f, pw, ph, w.whole ? (w.ice ? 1 : 0) : 2, kIce[w.iceColour].second, w.shot.rgba.data())) fails();
            if (w.pull != "brush") w.slow = std::chrono::duration<double, std::milli>(Flow::Clock::now() - began).count() > 12;
        }
        m_c->drawImage(w.shot.rgba.data(), w.shot.width, w.shot.height, w.shot.width * 4, in);
    }
    if (w.mesh) {  // where the lines of an even net have gone
        constexpr std::array<int, 3> apart{14, 28, 56};
        const double each = apart[w.meshSize] / k;
        const auto to = [&](double x, double y) { double by[3] = {}; if (w.whole) (void)qd_photo_liquid_net(w.net.get(), x, y, by); return Canvas::Point{static_cast<float>(r.x + o[0] + (x - by[0] - w.area[0]) * k), static_cast<float>(r.y + o[1] + (y - by[1] - w.area[1]) * k)}; };
        const Color c = w.image ? Color{(C::white.rgba & 0xFFFFFF00u) | 0x70u} : C::textMuted;
        for (const bool across : {true, false}) {
            const double from = across ? w.area[1] : w.area[0], end = from + (across ? w.area[3] : w.area[2]), a = across ? w.area[0] : w.area[1], b = a + (across ? w.area[2] : w.area[3]);
            for (double q = from; q <= end; q += each) { std::vector<Canvas::Point> line; for (double p = a; p <= b + each / 4; p += each / 2) line.push_back(across ? to(std::min(p, b), q) : to(q, std::min(p, b))); m_c->polyline(line, 1, c); }
        }
    }
    m_c->popClip();
    m_c->pushClip(r);
    const bool brush = w.tool != "hand" && w.tool != "zoom" && !m_space;
    if (brush && m_inside && m_hot == "liquid:view") {
        std::vector<Canvas::Point> ring;
        const auto rad = static_cast<float>(w.size / 2 * k);
        for (int i = 0; i <= 64; ++i) ring.push_back({m_mouse.x + std::cos(static_cast<float>(i) / 32 * kPi) * rad, m_mouse.y + std::sin(static_cast<float>(i) / 32 * kPi) * rad});
        m_c->polyline(ring, 2.6f, C::badge);
        m_c->polyline(ring, 1.2f, C::white);
        m_c->fillRect({m_mouse.x - 4, m_mouse.y - 0.5f, 9, 1}, C::white);
        m_c->fillRect({m_mouse.x - 0.5f, m_mouse.y - 4, 1, 9}, C::white);
    }
    m_c->popClip();
    Hit& h = hit(r, "liquid:view", brush ? Cursor::None : w.tool == "zoom" && !m_space ? Cursor::Cross : Cursor::Hand);
    h.down = [this](const Mouse& m) { liquidDown(m); };
    h.drag = [this](const Mouse& m) { liquidDrag(m); };
    h.up = [this](const Mouse&) { if (m_liquid) { m_liquid->pull.clear(); redraw(); } };
    h.wheel = [this](float n) { liquidZoom(liquidScale() * std::pow(1.2, n), m_mouse.x - m_liquid->view.x, m_mouse.y - m_liquid->view.y); };
}

void Editor::drawLiquify() {
    if (!m_liquid) return;
    LiquidWork& w = *m_liquid;
    m_painter.place(since(w.born, motion::overlayMs), 0);
    m_c->fillRect({0, 0, m_w, m_h}, C::gutter);
    hit({0, 0, m_w, m_h}, "liquid");
    const Rect top{2, 2, m_w - 4, kTop};
    m_c->fillRoundRect(top, S::panelRadius, C::bar);
    text("Liquify", {top.x + 14, top.y, 90, top.h}, 13, C::textStrong, 600);
    text((doc() ? doc()->name : std::string()) + "  \u2022  " + std::to_string(w.area[2]) + " \u00D7 " + std::to_string(w.area[3]), {top.x + 104, top.y, m_w - 220, top.h}, 12, C::textFaint);
    const float body = kTop + 4, high = m_h - body - kFoot - 4;
    const Rect tools{2, body, kTools - 2, high};
    m_c->fillRoundRect(tools, S::panelRadius, C::bar);
    float ty = tools.y + 8;
    for (const LiquidTool& t : kLiquid) {
        if (std::string_view(t.id) == "freeze" || std::string_view(t.id) == "face" || std::string_view(t.id) == "hand") { m_c->fillRect({tools.x + 10, ty + 2, tools.w - 20, 1}, C::divider); ty += 6; }
        iconButton(std::string("liquid:tool:") + t.id, t.icon, {tools.x + 5, ty, 32, 32}, t.tip, [this, id = t.id] { m_liquid->tool = id; redraw(); }, w.tool == t.id, t.off, 18);
        ty += 36;
    }
    const float side = m_w - kSide - 2;
    liquidView({kTools + 4, body, side - kTools - 8, high});

    const Rect col{side, body, kSide, high};
    m_c->fillRoundRect(col, S::panelRadius, C::panel);
    const float x = col.x + 14, pw = col.w - 28;
    float y = col.y + 12;
    const std::size_t firstHit = m_nextHits.size();
    m_c->pushClip(col);
    float& at = w.scroll;
    y -= at;
    const auto title = [&](const char* s) { text(s, {x, y, pw, 24}, 12.5f, C::textStrong, 600); y += 30; };
    const auto line = [&] { m_c->fillRect({col.x, y + 2, col.w, 1}, C::divider); y += 14; };
    const auto value = [&](const char* id, const char* n, double LiquidWork::* to, double lo, double hi, bool wide) {
        const auto set = [this, to](double v, bool) { (*m_liquid).*to = v; redraw(); };
        text(n, {x, y, pw - 70, 20}, 12, C::textMuted);
        number(std::string("liquid:") + id, "", {x + pw - 62, y, 62, 20}, std::round(w.*to), lo, hi, 1, "", set);
        // A wide range goes by its root, so that small brushes are not all at the very left.
        const double range = hi - lo;
        slider(std::string("liquid:") + id + ".s", {x - 6, y + 20, pw + 12, 18}, wide ? std::cbrt((w.*to - lo) / range) * 1000 : w.*to, wide ? 0 : lo, wide ? 1000 : hi, [set, wide, lo, range](double v, bool live) { set(std::round(wide ? lo + std::pow(v / 1000, 3) * range : v), live); });
        y += 44;
    };
    title("Brush Tool Options");
    value("size", "Size", &LiquidWork::size, 1, 15000, true);
    value("density", "Density", &LiquidWork::density, 0, 100, false);
    value("pressure", "Pressure", &LiquidWork::pressure, 1, 100, false);
    value("rate", "Rate", &LiquidWork::rate, 0, 100, false);
    checkbox("liquid:pin", "Pin Edges", x, y, 22, w.pin, [this] { m_liquid->pin = !m_liquid->pin; redraw(); });
    y += 32;
    line();
    title("Reconstruct");
    if (w.knew != w.stamp && w.pull != "brush") { w.knew = w.stamp; w.some = std::string_view(qd_photo_liquid_strokes(w.net.get())) != "[]"; }
    const char* none = w.some ? "" : "Nothing was changed yet";
    const float half = (pw - 8) / 2;
    button("liquid:fade", "Reconstruct\u2026", {x, y, half, 28}, [this] {
        Form f;
        f.title = "Revert Reconstruction";
        FormItem i;
        i.key = "amount"; i.label = "Amount"; i.value = 100; i.unit = "%";
        f.items.push_back(std::move(i));
        f.done = [this](Form& k) { if (m_liquid) liquidAll("fade", k.number("amount")); return true; };
        openForm(std::move(f));
    }, false, {}, none);
    button("liquid:restore", "Restore All", {x + half + 8, y, half, 28}, [this] { liquidAll("restore", 0); }, false, {}, none);
    y += 40;
    line();
    title("Mask Options");
    const float third = (pw - 12) / 3;
    button("liquid:none", "None", {x, y, third, 28}, [this] { liquidAll("maskNone", 0); });
    button("liquid:all", "Mask All", {x + third + 6, y, third, 28}, [this] { liquidAll("maskAll", 0); });
    button("liquid:invert", "Invert All", {x + 2 * (third + 6), y, third, 28}, [this] { liquidAll("maskInvert", 0); });
    y += 40;
    line();
    title("Mesh");
    button("liquid:load", "Load\u2026", {x, y, third, 28}, [this] { liquidMesh(false); });
    button("liquid:last", "Load Last", {x + third + 6, y, third, 28}, [this] { if (!qd_photo_liquid_load(m_liquid->net.get(), m_liquidMesh.dump(0).c_str())) fails(); ++m_liquid->stamp; redraw(); }, false, {}, m_liquidMesh.size() ? "" : "There was none yet");
    button("liquid:save", "Save\u2026", {x + 2 * (third + 6), y, third, 28}, [this] { liquidMesh(true); }, false, {}, none);
    y += 40;
    line();
    title("View Options");
    const auto check = [&](const char* id, const char* n, bool LiquidWork::* to) { checkbox(std::string("liquid:") + id, n, x, y, 22, w.*to, [this, to] { (*m_liquid).*to = !((*m_liquid).*to); redraw(); }); y += 30; };
    const auto pick = [&](const std::string& id, const char* n, std::vector<std::string> all, std::size_t LiquidWork::* to) {
        text(n, {x + 26, y, 90, 26}, 12, C::textMuted);
        const Rect b{x + 116, y, pw - 116, 26};
        dropdown(id, all[w.*to], b, [this, all, to, b] {
            std::vector<Row> rows;
            for (std::size_t i = 0; i < all.size(); ++i) { Row q; q.label = all[i]; q.ui = std::to_string(i); q.check = (*m_liquid).*to == i ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), b.x, b.bottom() + 4, [this, to](const Row& q) { (*m_liquid).*to = static_cast<std::size_t>(std::atoi(q.ui.c_str())); redraw(); });
        });
        y += 34;
    };
    check("image", "Show Image", &LiquidWork::image);
    check("mesh", "Show Mesh", &LiquidWork::mesh);
    if (w.mesh) pick("liquid:meshSize", "Mesh size", {"Small", "Medium", "Large"}, &LiquidWork::meshSize);
    check("ice", "Show Mask", &LiquidWork::ice);
    if (w.ice) { std::vector<std::string> names; for (const auto& [n, c] : kIce) names.emplace_back(n); pick("liquid:iceColour", "Mask color", names, &LiquidWork::iceColour); }
    m_c->popClip();
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i) { Rect& q = m_nextHits[i].r; const float a = std::max(q.y, col.y), b = std::min(q.bottom(), col.bottom()); q = {q.x, a, q.w, std::max(0.0f, b - a)}; }
    const float content = y + at - col.y + 12;
    if (m_motion || at > content - col.h) at = std::clamp(at, 0.0f, std::max(0.0f, content - col.h));
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i) if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float n) { scroll(m_liquid->scroll, n, 70); };
    Hit wheel;
    wheel.r = col;
    wheel.id = "liquid:list";
    wheel.wheel = [this](float n) { scroll(m_liquid->scroll, n, 70); };
    m_nextHits.insert(m_nextHits.begin() + static_cast<std::ptrdiff_t>(firstHit), std::move(wheel));
    scrollbar("liquid.scroll", col, content, at);

    const Rect foot{2, m_h - kFoot - 2, m_w - 4, kFoot};
    m_c->fillRoundRect(foot, S::panelRadius, C::bar);
    const Rect zb{foot.x + 12, foot.y + 11, 116, 26};
    dropdown("liquid:zoom", (w.zoom <= 0 ? "Fit  " : "") + std::to_string(static_cast<int>(std::lround(liquidScale() * m_c->scale().factor() * 100))) + "%", zb, [this, zb] {
        std::vector<Row> rows;
        for (const auto& [v, n] : std::initializer_list<std::pair<const char*, const char*>>{{"0", "Fit in View"}, {"0.25", "25%"}, {"0.5", "50%"}, {"1", "100%"}, {"2", "200%"}, {"4", "400%"}}) { Row q; q.label = n; q.ui = v; rows.push_back(std::move(q)); }
        openMenu(std::move(rows), zb.x, zb.y - 170, [this](const Row& q) { const double v = std::atof(q.ui.c_str()); if (v <= 0) m_liquid->zoom = 0; else liquidZoom(v / m_c->scale().factor(), m_liquid->view.w / 2, m_liquid->view.h / 2); redraw(); });
    });
    checkbox("liquid:whole", "Preview", foot.right() - 300, foot.y + 13, 22, w.whole, [this] { m_liquid->whole = !m_liquid->whole; redraw(); });
    button("liquid:cancel", "Cancel", {foot.right() - 196, foot.y + 9, 86, 30}, [this] { closeLiquify(false); });
    button("liquid:ok", "OK", {foot.right() - 100, foot.y + 9, 86, 30}, [this] { closeLiquify(true); }, true);
    m_painter.place(1, 0);
}

}  // namespace foto

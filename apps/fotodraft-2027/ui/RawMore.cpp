// FotoDraft 2027 - the pages of the Raw window beside its sliders (Raw.cpp): places that are mended, the profiles, the
// presets, the versions one goes back to, and the lines that say what should stand up.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <initializer_list>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kPi = 3.14159265f;
std::filesystem::path pathOf(const std::string& s) { return {std::u8string(s.begin(), s.end())}; }
Json list(std::initializer_list<double> v) { Json a = Json::array(); for (const double d : v) a.push(Json(d)); return a; }
}  // namespace

// Points of the result in the picture as it was ("under"), and back ("over"): the picture may be leaned or turned.
std::vector<double> Editor::rawWhere(const char* way, const std::vector<double>& points) const {
    const Json& v = m_raw->now.at("values");
    if (std::ranges::none_of(std::initializer_list<const char*>{"vertical", "horizontal", "rotate", "aspect", "scale", "offsetX", "offsetY", "distortion"}, [&](const char* k) { return v.contains(k); })) return points;
    Json p = Json::array(), only = Json::object();
    for (const double d : points) p.push(Json(d));
    only["values"] = v;
    only["fit"] = m_raw->now.at("fit");
    auto j = Json::parse(qd_photo_raw_ask(m_raw->from.get(), way, only.dump(0).c_str(), object({{"points", p}}).dump(0).c_str()));
    std::vector<double> out;
    if (j) for (const Json& d : j->asArray()) out.push_back(d.asNumber());
    return out.size() == points.size() ? out : points;
}

// ---------------------------------------------------------------- mending
Json* Editor::rawFix() { return m_raw && m_raw->fix >= 0 && static_cast<std::size_t>(m_raw->fix) < m_raw->now.at("fixes").size() ? &m_raw->now["fixes"].asArray()[static_cast<std::size_t>(m_raw->fix)] : nullptr; }
bool Editor::rawFixDown(const Mouse& m) {
    RawWork& w = *m_raw;
    const auto at = rawAt(m.x, m.y);
    const std::vector<double> p = rawWhere("under", {at[0], at[1]});
    const auto shown = [&](double x, double y) { const auto o = rawWhere("over", {x, y}); return rawTo(o[0], o[1]); };
    // The place that is chosen: where it takes from, then any place at all, and else a new one.
    if (const Json* k = rawFix(); k && k->at("by").size() == 2) {
        const auto& q = k->at("points").asArray();
        const auto s = shown(q[0].asNumber() + k->at("by").asArray()[0].asNumber(), q[1].asNumber() + k->at("by").asArray()[1].asNumber());
        if (std::hypot(s[0] - m.x, s[1] - m.y) < std::max(10.0, k->at("size").asNumber() / 2 * rawScale())) { w.pull = "fix:from"; w.start = *k; w.pullX = p[0]; w.pullY = p[1]; return true; }
    }
    const auto& all = w.now.at("fixes").asArray();
    for (std::size_t i = all.size(); i-- > 0;) {
        const auto& q = all[i].at("points").asArray();
        for (std::size_t t = 0; t + 1 < q.size(); t += 2) if (std::hypot(q[t].asNumber() - p[0], q[t + 1].asNumber() - p[1]) < all[i].at("size").asNumber() / 2) { w.fix = static_cast<int>(i); w.pull = "fix:no"; redraw(); return true; }
    }
    if (all.size() >= 500) { say("Five hundred places are the most"); return true; }
    const bool eye = w.page == "eye";
    // Away from where the picture has nothing there is nothing to mend.
    if (p[0] < w.area[0] || p[1] < w.area[1] || p[0] >= w.area[0] + w.area[2] || p[1] >= w.area[1] + w.area[3]) { w.pull = "pan"; return true; }
    w.line = {p[0], p[1]};
    w.pull = eye ? "fix:eye" : "fix:new";
    redraw();
    return true;
}
void Editor::rawFixDrag(const Mouse& m) {
    RawWork& w = *m_raw;
    const auto at = rawAt(m.x, m.y);
    const std::vector<double> p = rawWhere("under", {at[0], at[1]});
    if (w.pull == "fix:new") { if (std::hypot(p[0] - w.line[w.line.size() - 2], p[1] - w.line.back()) >= std::max(1.0, w.fixSize * 0.12)) w.line.insert(w.line.end(), {p[0], p[1]}); redraw(); }
    else if (w.pull == "fix:from") {
        const auto& by = w.start.at("by").asArray();
        rawChange([&](Json&) { if (Json* k = rawFix()) (*k)["by"] = list({std::round(by[0].asNumber() + p[0] - w.pullX), std::round(by[1].asNumber() + p[1] - w.pullY)}); }, true);
    }
}
void Editor::rawFixUp() {
    RawWork& w = *m_raw;
    if (w.pull != "fix:new" && w.pull != "fix:eye") return;
    Json line = Json::array();
    for (const double d : w.line) line.push(Json(d));
    w.line.clear();
    const std::string kind = w.pull == "fix:eye" ? "eye" : w.fixKind;
    const Json f = object({{"kind", Json(kind)}, {"points", line}, {"size", Json(kind == "eye" ? w.eyeSize : w.fixSize)}, {"feather", Json(kind == "eye" ? 0.3 : w.fixFeather)}, {"opacity", Json(w.fixOpacity)}});
    rawChange([&](Json& j) {
        if (!j.at("fixes").isArray()) j["fixes"] = Json::array();
        j["fixes"].push(f);
        w.fix = static_cast<int>(j.at("fixes").size()) - 1;
        if (kind == "heal" || kind == "clone") rawFindPlace(j);
    }, false);
}
void Editor::rawFindPlace(Json& now) {  // it is said where the place takes from, so that it can be moved
    auto by = Json::parse(qd_photo_raw_ask(m_raw->from.get(), "place", now.dump(0).c_str(), object({{"index", Json(m_raw->fix)}}).dump(0).c_str()));
    if (by && by->size() == 2 && (by->asArray()[0].asNumber() != 0 || by->asArray()[1].asNumber() != 0)) now["fixes"].asArray()[static_cast<std::size_t>(m_raw->fix)]["by"] = *by;
    else say("There is no place like it near by: hold Ctrl and pull from it to choose one");
}
void Editor::rawFixDraw() {
    RawWork& w = *m_raw;
    m_c->pushClip(w.view);
    const auto k = static_cast<float>(rawScale());
    const auto two = [&](const std::vector<Canvas::Point>& line, Color c) { m_c->polyline(line, 3, C::badge); m_c->polyline(line, 1.3f, c); };
    const auto ring = [&](const std::array<float, 2>& at, float r, Color c) { std::vector<Canvas::Point> l; for (int i = 0; i <= 40; ++i) l.push_back({at[0] + std::cos(static_cast<float>(i) / 20 * kPi) * r, at[1] + std::sin(static_cast<float>(i) / 20 * kPi) * r}); two(l, c); };
    const auto shown = [&](double x, double y) { const auto o = rawWhere("over", {x, y}); return rawTo(o[0], o[1]); };
    const auto& all = w.now.at("fixes").asArray();
    if (w.overlay && w.whole) for (std::size_t i = 0; i < all.size(); ++i) {
        if ((all[i].at("kind").asString() == "eye") != (w.page == "eye")) continue;
        const auto& q = all[i].at("points").asArray();
        const auto r = static_cast<float>(all[i].at("size").asNumber()) / 2 * k;
        const bool on = w.fix == static_cast<int>(i);
        const auto first = shown(q[0].asNumber(), q[1].asNumber());
        if (!on) { m_c->fillRoundRect({first[0] - 5, first[1] - 5, 10, 10}, 5, C::badge); m_c->fillRoundRect({first[0] - 3.5f, first[1] - 3.5f, 7, 7}, 3.5f, C::white); continue; }
        const auto along = [&](double dx, double dy, Color c) { for (std::size_t t = 0; t + 1 < q.size(); t += std::max<std::size_t>(2, q.size() / 48 * 2)) ring(shown(q[t].asNumber() + dx, q[t + 1].asNumber() + dy), r, c); };
        along(0, 0, C::white);
        if (const auto& by = all[i].at("by").asArray(); by.size() == 2) {
            const auto from = shown(q[0].asNumber() + by[0].asNumber(), q[1].asNumber() + by[1].asNumber());
            const float dx = first[0] - from[0], dy = first[1] - from[1], len = std::max(1.0f, std::hypot(dx, dy));
            if (len > 2 * r) two({{from[0] + dx / len * r, from[1] + dy / len * r}, {first[0] - dx / len * r, first[1] - dy / len * r}}, C::accent);
            ring(from, r, C::accent);
        }
    }
    const auto size = static_cast<float>(w.page == "eye" ? w.eyeSize : w.fixSize) / 2 * k;
    if (w.pull == "fix:new") {  // one line as wide as the brush, so that it is as clear where it crosses itself
        std::vector<Canvas::Point> l;
        for (std::size_t t = 0; t + 1 < w.line.size(); t += 2) { const auto at = shown(w.line[t], w.line[t + 1]); l.push_back({at[0], at[1]}); }
        if (l.size() == 1) l.push_back({l[0].x + 0.05f, l[0].y});
        m_c->polyline(l, size * 2, {(C::white.rgba & 0xFFFFFF00u) | 80u});
    }
    if (m_inside && m_hot == "raw:view") ring({m_mouse.x, m_mouse.y}, size, C::white);
    m_c->popClip();
}
float Editor::rawFixes(float x, float y, float w) {
    RawWork& k = *m_raw;
    const bool eye = k.page == "eye";
    const auto own = [&](const std::string& q, const char* n, double now, double lo, double hi, double by, std::function<void(double, bool)> set) {
        text(n, {x, y, w - 70, 20}, 12, C::textMuted);
        number("raw:fix." + q, "", {x + w - 62, y, 62, 20}, std::round(now * by), lo, hi, 1, "", [set, by](double v, bool live) { set(v / by, live); });
        slider("raw:fixs." + q, {x - 6, y + 20, w + 12, 18}, now * by, lo, hi, [set, by](double v, bool live) { set(std::round(v) / by, live); });
        y += 44;
    };
    if (!eye) { rawTabs("raw:fixkind:", {{"remove", "Remove"}, {"heal", "Heal"}, {"clone", "Clone"}}, k.fixKind, {x, y, w, 28}, [this](const std::string& t) { m_raw->fixKind = t; if (Json* f = rawFix(); f && f->at("kind").asString() != "eye") rawChange([&](Json& j) { Json& one = j["fixes"].asArray()[static_cast<std::size_t>(m_raw->fix)]; one["kind"] = Json(t); if (t == "remove") one.asObject().erase("by"); else if (!one.contains("by")) rawFindPlace(j); }, false); redraw(); }); y += 38; }
    text(eye ? "Press on an eye that shines red" : k.fixKind == "remove" ? "Paint over what should go" : k.fixKind == "heal" ? "Takes from a place like it, in the light of this one" : "Takes a place as it is", {x, y, w, 20}, 11.5f, C::textFaint);
    y += 28;
    const Json* f = rawFix();
    if (f && (f->at("kind").asString() == "eye") != eye) f = nullptr;
    // A value of the place that is chosen, or of the next one.
    const auto set = [this](const char* id, double RawWork::* next) { return [this, id, next](double v, bool live) { (*m_raw).*next = v; if (rawFix()) rawChange([&](Json&) { (*rawFix())[id] = Json(v); }, live); redraw(); }; };
    if (eye) own("size", "Size", f ? f->at("size").asNumber() : k.eyeSize, 2, 500, 1, set("size", &RawWork::eyeSize));
    else { own("size", "Size", f ? f->at("size").asNumber() : k.fixSize, 1, 1000, 1, set("size", &RawWork::fixSize)); own("feather", "Feather", f ? f->at("feather").asNumber() : k.fixFeather, 0, 100, 100, set("feather", &RawWork::fixFeather)); }
    own("opacity", "Opacity", f ? f->at("opacity").asNumber() : k.fixOpacity, 0, 100, 100, set("opacity", &RawWork::fixOpacity));
    checkbox("raw:overlay", "Show Overlay (Y)", x, y, 22, k.overlay, [this] { m_raw->overlay = !m_raw->overlay; redraw(); });
    y += 30;
    if (!eye) {
        checkbox("raw:dust", "Visualize Spots", x, y, 22, k.dust, [this] { m_raw->dust = !m_raw->dust; redraw(); });
        y += 30;
        if (k.dust) own("dust", "Sensitivity", k.dustFaint, 0, 100, 1, [this](double v, bool) { m_raw->dustFaint = v; redraw(); });
    }
    y += 4;
    if (f) {
        const float half = (w - 8) / 2;
        button("raw:fix.again", "Refresh", {x, y, half, 28}, [this] {  // another place to take from: farther round, a turn on from the last
            rawChange([&](Json& j) {
                Json& one = j["fixes"].asArray()[static_cast<std::size_t>(m_raw->fix)];
                const double far = one.at("size").asNumber() * (1.6 + 0.35 * (m_raw->tries % 5)), turn = m_raw->tries * 2.4;
                ++m_raw->tries;
                const auto& p = one.at("points").asArray();
                const double bx = std::round(std::cos(turn) * far), by = std::round(std::sin(turn) * far), px = p[0].asNumber() + bx, py = p[1].asNumber() + by;
                const bool in = px > m_raw->area[0] && py > m_raw->area[1] && px < m_raw->area[0] + m_raw->area[2] && py < m_raw->area[1] + m_raw->area[3];
                one["by"] = in ? list({bx, by}) : list({-bx, -by});
            }, false);
        }, false, {}, eye ? "An eye takes from nowhere" : "");
        button("raw:fix.delete", "Delete", {x + half + 8, y, half, 28}, [this] { rawFixGone(); });
        y += 38;
    }
    const std::size_t n = k.now.at("fixes").size();
    if (n) { button("raw:fix.none", "Delete All " + std::to_string(n), {x, y, w, 28}, [this] { rawChange([](Json& j) { j.asObject().erase("fixes"); }, false); m_raw->fix = -1; }); y += 38; }
    return y;
}
void Editor::rawFixGone() {
    if (!rawFix()) return;
    const int at = m_raw->fix;
    rawChange([&](Json& j) { auto& l = j["fixes"].asArray(); l.erase(l.begin() + at); if (l.empty()) j.asObject().erase("fixes"); }, false);
    m_raw->fix = -1;
}

// ---------------------------------------------------------------- profiles
float Editor::rawProfiles(float x, float y, float w) {
    RawWork& k = *m_raw;
    const std::string now = k.now.at("look").at("name").asString();
    const bool grey = k.now.at("grey").asBool();
    button("raw:profiles.back", "Back", {x, y, 70, 26}, [this] { m_raw->page = "edit"; redraw(); });
    text(now.empty() ? (grey ? "Monochrome" : "Color") : now, {x + 82, y, w - 82, 26}, 12.5f, C::textStrong, 600);
    y += 36;
    if (!now.empty()) {
        const double v = k.now.at("look").at("amount").asNumber(1) * 100;
        const auto set = [this](double n, bool live) { rawChange([&](Json& j) { j["look"]["amount"] = Json(n / 100); }, live); };
        text("Amount", {x, y, w - 70, 20}, 12, C::textMuted);
        number("raw:look.amount", "", {x + w - 62, y, 62, 20}, std::round(v), 0, 200, 1, "", set);
        slider("raw:looks.amount", {x - 6, y + 20, w + 12, 18}, v, 0, 200, [set](double n, bool live) { set(std::round(n), live); });
        y += 48;
    }
    // Each is seen on the picture itself, small, with everything else as it is.
    const float wide = (w - 10) / 2, tall = std::clamp(wide * static_cast<float>(k.area[3]) / static_cast<float>(k.area[2]), 40.0f, 120.0f), f = m_c->scale().factor();
    const int pw = std::max(1, static_cast<int>(wide * f)), ph = std::max(1, static_cast<int>(tall * f));
    const auto tile = [&](const std::string& id, const std::string& name, const Json& with, bool on, std::size_t col, std::function<void()> take, bool star) {
        const Rect r{x + static_cast<float>(col) * (wide + 10), y, wide, tall + 24};
        if (r.bottom() > 60 && r.y < m_h) {
            Json all = k.now;
            for (const char* q : {"look", "grey", "fixes", "masks"}) all.asObject().erase(q);
            for (const auto& [q, v] : with.asObject()) all[q] = v;
            const std::string key = all.dump(0) + std::to_string(pw);
            RawShot& s = k.tiles[id];
            if (s.key != key && (!k.held || s.key.empty())) {
                s.key = key;
                s.px = {pw, ph, std::vector<std::uint8_t>(static_cast<std::size_t>(pw) * ph * 4)};
                const double q = std::max(static_cast<double>(pw) / k.area[2], static_cast<double>(ph) / k.area[3]);
                (void)qd_photo_raw_draw(k.from.get(), all.dump(0).c_str(), k.area[0] + (k.area[2] - pw / q) / 2, k.area[1] + (k.area[3] - ph / q) / 2, q, pw, ph, 0, s.px.rgba.data(), nullptr);
            }
            m_c->drawImage(s.px.rgba.data(), s.px.width, s.px.height, s.px.width * 4, {r.x, r.y, wide, tall});
        }
        if (on) m_c->strokeRoundRect({r.x - 2, r.y - 2, wide + 4, tall + 4}, 4, 2, C::accent); else if (hot(id)) m_c->strokeRoundRect({r.x - 1, r.y - 1, wide + 2, tall + 2}, 3, 1, C::textMuted);
        text(name, {r.x + 2, r.y + tall + 2, wide - 24, 20}, 11.5f, on ? C::textStrong : C::textMuted);
        hit(r, id).down = [take](const Mouse&) { take(); };
        if (star) { const bool liked = std::ranges::any_of(m_rawLiked.asArray(), [&](const Json& l) { return l.asString() == name; }); iconButton(id + ".star", "sparkle", {r.right() - 24, r.y + tall + 1, 22, 20}, liked ? "Not a favourite any more" : "Among the favourites", [this, name, liked] { if (liked) std::erase_if(m_rawLiked.asArray(), [&](const Json& l) { return l.asString() == name; }); else m_rawLiked.push(Json(name)); keepRaw(); redraw(); }, liked, {}, 12); }
    };
    const auto lookOf = [&](const std::string& name) { return object({{"look", object({{"name", Json(name)}, {"amount", Json(1)}})}}); };
    const auto take = [this](const std::string& name) { return [this, name] { rawChange([&](Json& j) { j.asObject().erase("grey"); j["look"] = object({{"name", Json(name)}, {"amount", Json(1)}}); }, false); }; };
    const auto grid = [&](const std::string& group, const std::vector<std::string>& names) {
        const std::string id = "raw:profiles:" + group;
        const bool open = std::ranges::find(k.shut, id) == k.shut.end();
        lit({x - 6, y, w + 12, 26}, 4, id);
        icon(open ? "chevron-down" : "chevron-right", {x, y + 8, 10, 10}, C::textMuted);
        text(group, {x + 18, y, w - 18, 26}, 12.5f, C::text, 600);
        hit({x - 6, y, w + 12, 26}, id).down = [this, id, open](const Mouse&) { if (open) m_raw->shut.push_back(id); else std::erase(m_raw->shut, id); redraw(); };
        y += 32;
        if (!open) return;
        for (std::size_t i = 0; i < names.size(); ++i) { tile("raw:look:" + group + ":" + names[i], names[i], lookOf(names[i]), now == names[i], i % 2, take(names[i]), true); if (i % 2 || i + 1 == names.size()) y += tall + 32; }
    };
    std::vector<std::string> liked;
    for (const Json& l : m_rawLiked.asArray()) liked.push_back(l.asString());
    if (!liked.empty()) grid("Favorites", liked);
    text("Basic", {x + 18, y, w - 18, 26}, 12.5f, C::text, 600);
    y += 32;
    tile("raw:look:color", "Color", Json::object(), now.empty() && !grey, 0, [this] { rawChange([](Json& j) { j.asObject().erase("look"); j.asObject().erase("grey"); }, false); }, false);
    tile("raw:look:mono", "Monochrome", object({{"grey", Json(true)}}), now.empty() && grey, 1, [this] { rawChange([](Json& j) { j.asObject().erase("look"); j["grey"] = Json(true); }, false); }, false);
    y += tall + 32;
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (const Json& l : m_rawTable.at("looks").asArray()) { const std::string g = l.at("group").asString(); if (groups.empty() || groups.back().first != g) groups.emplace_back(g, std::vector<std::string>{}); groups.back().second.push_back(l.at("name").asString()); }
    for (const auto& [g, names] : groups) grid(g, names);
    return y;
}
float Editor::rawTables(float x, float y, float w) {  // under the wheels: tables of colours from files, one over the other
    const auto& all = m_raw->now.at("tables").asArray();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::string id = "raw:table:" + std::to_string(i);
        const double v = all[i].at("amount").asNumber(1) * 100;
        const auto set = [this, i](double n, bool live) { rawChange([&](Json& j) { j["tables"].asArray()[i]["amount"] = Json(n / 100); }, live); };
        text(all[i].at("name").asString(), {x, y, w - 100, 20}, 12, C::text);
        number(id, "", {x + w - 90, y, 58, 20}, std::round(v), 0, 200, 1, "", set);
        iconButton(id + ".x", "trash", {x + w - 26, y - 2, 26, 24}, "Take it off", [this, i] { rawChange([&](Json& j) { auto& l = j["tables"].asArray(); l.erase(l.begin() + static_cast<std::ptrdiff_t>(i)); if (l.empty()) j.asObject().erase("tables"); }, false); }, false, {}, 13);
        slider(id + ".s", {x - 6, y + 20, w + 12, 18}, v, 0, 200, [set](double n, bool live) { set(std::round(n), live); });
        y += 46;
    }
    button("raw:table.new", "Apply LUT\u2026", {x, y, w, 28}, [this] {
        const std::string at = m_host.openTable();
        if (at.empty()) return;
        const auto name = pathOf(at).stem().u8string();
        rawChange([&](Json& j) { if (!j.at("tables").isArray()) j["tables"] = Json::array(); j["tables"].push(object({{"name", Json(std::string(name.begin(), name.end()))}, {"file", Json(at)}, {"amount", Json(1)}})); }, false);
    }, false, {}, all.size() >= 3 ? "Three are the most" : "");
    return y + 38;
}

// ---------------------------------------------------------------- presets: how strong, out and in
// The settings between what they were before a preset and what it made of them, or past it.
void Editor::rawStrength(double amount, bool live) {
    if (m_raw->presetTo.isNull()) return;
    rawChange([&](Json& now) {
        const Json &a = m_raw->presetFrom, &b = m_raw->presetTo;
        now = amount > 0 ? b : a;
        if (amount <= 0) return;
        Json values = Json::object();
        std::map<std::string, bool> ids;
        for (const Json* s : {&a, &b}) for (const auto& [id, v] : s->at("values").asObject()) if (v.isNumber()) ids[id] = id.ends_with("hue") || id.ends_with("Hue");
        for (const auto& [id, hue] : ids) {
            const Json& e = rawEntry(id, false);
            const double start = e.at("start").asNumber(), from = a.at("values").contains(id) ? a.at("values").at(id).asNumber() : start, to = b.at("values").contains(id) ? b.at("values").at(id).asNumber() : start;
            const double v = hue && id.find('.') != std::string::npos ? to : std::clamp(from + (to - from) * amount, e.at("min").asNumber(), e.at("max").asNumber()), kept = std::round(v * 100) / 100;  // a colour stays that colour, and there is more or less of it
            if (kept != start) values[id] = Json(kept);
        }
        if (values.asObject().empty()) now.asObject().erase("values"); else now["values"] = std::move(values);
        for (const char* c : {"all", "red", "green", "blue"}) {
            const auto& p = b.at("curves").at(c).asArray();
            if (p.empty() || b.at("curves").at(c).dump(0) == a.at("curves").at(c).dump(0)) continue;
            Json l = Json::array();
            for (const Json& q : p) { const double u = q.asArray()[0].asNumber(), v = q.asArray()[1].asNumber(); l.push(list({u, std::clamp(std::round(u + (v - u) * amount), 0.0, 255.0)})); }
            now["curves"][c] = std::move(l);
        }
    }, live);
    m_raw->presetAmount = amount;
}
void Editor::rawPresetsOut() {
    const std::string at = m_host.saveFile("Presets", "json");
    if (at.empty()) return;
    std::ofstream out(pathOf(at), std::ios::binary | std::ios::trunc);
    out << object({{"app", Json("FotoDraft")}, {"presets", m_rawKept}}).dump(1);
    if (out.flush()) say("The presets were written"); else say("The file could not be written");
}
void Editor::rawPresetsIn() {
    const std::string at = m_host.openFile();
    if (at.empty()) return;
    std::ifstream in(pathOf(at), std::ios::binary);
    auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    std::size_t n = 0;
    if (j) for (const Json& p : j->at("presets").asArray()) if (p.at("name").isString() && p.at("raw").isObject()) { m_rawKept.push(object({{"name", p.at("name")}, {"raw", p.at("raw")}})); ++n; }
    if (!n) { say("There are no presets in this file"); return; }
    keepRaw();
    say(std::to_string(n) + (n == 1 ? " preset came in" : " presets came in"));
    if (std::ranges::find(m_raw->open, "raw:presets:User Presets") == m_raw->open.end()) m_raw->open.emplace_back("raw:presets:User Presets");
    redraw();
}

// ---------------------------------------------------------------- versions
float Editor::rawVersions(float x, float y, float w) {
    Json& all = m_rawVersions[rawKeyOf()];
    if (!all.isArray()) all = Json::array();
    button("raw:version.new", "Create Snapshot\u2026", {x, y, w, 28}, [this] {
        const std::uint64_t key = rawKeyOf();
        nameBrush("Create Snapshot", "Snapshot " + std::to_string(m_rawVersions[key].size() + 1), [this, key](const std::string& n) { m_rawVersions[key].push(object({{"name", Json(n)}, {"raw", m_raw->now}})); redraw(); });
    });
    y += 38;
    if (!all.size()) { text("A version of the settings to go back to", {x, y, w, 20}, 12, C::textFaint); return y + 28; }
    for (std::size_t i = 0; i < all.size(); ++i, y += 32) {
        const Json& v = all.asArray()[i];
        const std::string id = "raw:version:" + std::to_string(i);
        const bool on = v.at("raw").dump(0) == m_raw->now.dump(0);
        const Rect q{x - 4, y, w + 8, 30};
        if (on) m_c->fillRoundRect(q, 5, C::controlRaised); else lit(q, 5, id);
        icon("history", {q.x + 8, q.y + 7, 16, 16}, C::textMuted);
        text(v.at("name").asString(), {q.x + 32, q.y, q.w - 70, q.h}, 12, on ? C::textStrong : C::text);
        hit(q, id).down = [this, raw = v.at("raw")](const Mouse&) { rawTake(raw, false); };
        iconButton(id + ".more", "more", {q.right() - 32, q.y + 3, 26, 24}, "More", [this, i, q] {
            std::vector<Row> rows;
            for (const auto& [a, n] : std::initializer_list<std::pair<const char*, const char*>>{{"over", "Update with Current Settings"}, {"rename", "Rename\u2026"}, {"delete", "Delete"}}) { Row r; r.label = n; r.ui = a; rows.push_back(std::move(r)); }
            openMenu(std::move(rows), q.right() - 220, q.bottom() + 2, [this, i](const Row& r) {
                const std::uint64_t key = rawKeyOf();
                auto& l = m_rawVersions[key].asArray();
                if (i >= l.size()) return;
                if (r.ui == "over") l[i]["raw"] = m_raw->now;
                else if (r.ui == "delete") l.erase(l.begin() + static_cast<std::ptrdiff_t>(i));
                else nameBrush("Rename Snapshot", l[i].at("name").asString(), [this, key, i](const std::string& n) { if (auto& t = m_rawVersions[key].asArray(); i < t.size()) t[i]["name"] = Json(n); redraw(); });
                redraw();
            });
        });
    }
    return y + 8;
}

// ---------------------------------------------------------------- lines that should stand or lie
void Editor::rawGuided() {
    auto j = Json::parse(qd_photo_raw_ask(m_raw->from.get(), "upright", m_raw->now.dump(0).c_str(), R"({"how":"guided"})"));
    if (j && j->isObject()) m_raw->now = *j;
}
void Editor::rawGuideDraw() {
    RawWork& w = *m_raw;
    m_c->pushClip(w.view);
    const auto line = [&](const std::array<float, 2>& a, const std::array<float, 2>& b, Color c) { m_c->polyline({{a[0], a[1]}, {b[0], b[1]}}, 3, C::badge); m_c->polyline({{a[0], a[1]}, {b[0], b[1]}}, 1.5f, c); for (const auto& p : {a, b}) { m_c->fillRoundRect({p[0] - 5, p[1] - 5, 10, 10}, 5, C::white); m_c->fillRoundRect({p[0] - 3, p[1] - 3, 6, 6}, 3, c); } };
    for (const Json& g : w.now.at("guides").asArray()) { const auto& a = g.asArray(); const auto p = rawWhere("over", {a[0].asNumber(), a[1].asNumber(), a[2].asNumber(), a[3].asNumber()}); line(rawTo(p[0], p[1]), rawTo(p[2], p[3]), C::accent); }
    if (w.pull == "guide") line({w.pressX, w.pressY}, {m_mouse.x, m_mouse.y}, C::accent);
    m_c->popClip();
}

// ---------------------------------------------------------------- the file of a camera
void Editor::openCamera(const std::string& path) {
    if (m_raw) closeRaw(false);
    if (m_cameraOpens.valid()) { say("One file is being opened already"); return; }
    m_cameraPath = path;
    m_cameraOpens = std::async(std::launch::async, [path] { qd_photo_raw* p = qd_photo_raw_open_file(path.c_str()); return std::pair{p, p ? std::string() : std::string(qd_photo_last_error())}; });
    say("Opening " + fileOf(path) + "\u2026");
}
namespace {
std::string besideOf(const std::string& path) { return path + ".fdraw"; }
}  // namespace
void Editor::placeCamera(bool wait) {
    if (!m_cameraOpens.valid() || (!wait && m_cameraOpens.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return;
    auto [p, why] = m_cameraOpens.get();
    m_toastLeft = 1;  // it is open: nothing more to say
    if (!p) { say(why); return; }
    if (!m_rawTable.isObject()) if (auto j = Json::parse(qd_photo_raw_values_json())) m_rawTable = std::move(*j);
    RawWork w;
    w.from.reset(p);
    w.path = m_cameraPath;
    qd_photo_raw_area(p, w.area.data());
    if (auto j = Json::parse(qd_photo_raw_camera_json(p))) w.camera = std::move(*j);
    w.kelvinRow = object({{"id", Json("kelvin")}, {"label", Json("Temperature")}, {"min", Json(2000)}, {"max", Json(50000)}, {"start", w.camera.at("kelvin")}, {"unit", Json("")}, {"digits", Json(0)}});
    w.tintRow = object({{"id", Json("whiteTint")}, {"label", Json("Tint")}, {"min", Json(-150)}, {"max", Json(150)}, {"start", w.camera.at("tint")}, {"unit", Json("")}, {"digits", Json(0)}});
    w.now = object({{"values", object({{"sharpen", Json(40)}, {"colourNoise", Json(25)}})}});
    std::ifstream in(pathOf(besideOf(w.path)), std::ios::binary);  // what was done to it the last time
    if (in) if (auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {})); j && j->at("raw").isObject()) w.now = j->at("raw");
    w.born = m_clock;
    m_raw.emplace(std::move(w));
    closeMenus();
    m_flyout.clear();
    if (m_rawKept.isNull()) recallRaw();
    redraw();
}
void Editor::keepBeside() {  // the camera's file itself is never written to
    const auto to = pathOf(besideOf(m_raw->path));
    auto half = to;
    half += ".new";
    std::error_code e;
    { std::ofstream out(half, std::ios::binary | std::ios::trunc); out << object({{"app", Json("FotoDraft")}, {"raw", m_raw->now}}).dump(1); if (!out.flush()) e = std::make_error_code(std::errc::io_error); }
    if (!e) std::filesystem::rename(half, to, e);
    if (e) say("The settings could not be kept beside the file");
}
float Editor::rawLightOf(float x, float y, float w) {
    struct Light { const char* name; double kelvin, tint; };
    static constexpr std::array<Light, 6> kLights{{{"Daylight", 5500, 10}, {"Cloudy", 6500, 10}, {"Shade", 7500, 10}, {"Tungsten", 2850, 0}, {"Fluorescent", 3800, 21}, {"Flash", 5500, 0}}};
    const double kelvin = rawNumber("kelvin"), tint = rawNumber("whiteTint");
    std::string now = m_raw->now.contains("white") ? "custom" : "shot";
    std::vector<std::pair<std::string, std::string>> all{{"shot", "As Shot"}, {"auto", "Auto"}};
    for (const Light& l : kLights) { all.emplace_back(l.name, l.name); if (now == "custom" && l.kelvin == kelvin && l.tint == tint) now = l.name; }
    all.emplace_back("custom", "Custom");
    const auto named = std::ranges::find(all, now, &std::pair<std::string, std::string>::first);
    text("White balance", {x, y, 100, 26}, 12, C::textMuted);
    const Rect box{x + 104, y, w - 104 - 34, 26};
    dropdown("raw:balance", named->second, box, [this, all, now, box] {
        std::vector<Row> rows;
        for (const auto& [v, n] : all) { Row q; q.label = n; q.ui = v; q.check = v == now ? "on" : ""; rows.push_back(std::move(q)); }
        openMenu(std::move(rows), box.x, box.bottom() + 4, [this](const Row& r) {
            if (r.ui == "custom") return;
            if (r.ui == "auto") { auto j = Json::parse(qd_photo_raw_ask(m_raw->from.get(), "grey", m_raw->now.dump(0).c_str(), "{}")); if (j && j->isObject()) rawChange([&](Json& n) { n = *j; }, false); else fails(); return; }
            const auto l = std::ranges::find_if(kLights, [&](const Light& q) { return r.ui == q.name; });
            rawChange([&](Json& n) { if (l == kLights.end()) n.asObject().erase("white"); else n["white"] = object({{"kelvin", Json(l->kelvin)}, {"tint", Json(l->tint)}}); }, false);
        });
    });
    iconButton("raw:neutral", "eyedropper", {x + w - 28, y, 28, 26}, "Press something that should be grey (I)", [this] { m_raw->tool = m_raw->tool == "neutral" ? "" : "neutral"; redraw(); }, m_raw->tool == "neutral");
    y = rawRow(m_raw->kelvinRow, x, y + 36, w);
    return rawRow(m_raw->tintRow, x, y, w);
}

}  // namespace foto

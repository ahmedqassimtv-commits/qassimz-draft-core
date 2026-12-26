// FotoDraft 2027 - brushes: the panel that keeps them, the one that says how a brush behaves, the picker under the
// options bar, and the files they come from and go to.
#include <algorithm>
#include <array>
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
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kPi = 3.14159265f;
constexpr std::array<std::pair<const char*, const char*>, 13> kPages{{{"tip", "Brush Tip Shape"}, {"shapes", "Shape Dynamics"}, {"scatters", "Scattering"}, {"textured", "Texture"}, {"dual", "Dual Brush"}, {"colours", "Color Dynamics"}, {"transfers", "Transfer"}, {"posed", "Brush Pose"},
                                                                     {"noise", "Noise"}, {"wetEdges", "Wet Edges"}, {"buildUp", "Build-up"}, {"smooth", "Smoothing"}, {"keepsTexture", "Protect Texture"}}};
constexpr std::size_t kWithPage = 8;  // the others are only on or off
constexpr std::array<std::pair<const char*, const char*>, 9> kBy{{{"off", "Off"}, {"fade", "Fade"}, {"pressure", "Pen Pressure"}, {"tilt", "Pen Tilt"}, {"wheel", "Stylus Wheel"}, {"firstTurn", "Initial Rotation"}, {"turn", "Rotation"}, {"firstWay", "Initial Direction"}, {"way", "Direction"}}};
constexpr std::array<std::pair<const char*, const char*>, 10> kGrain{{{"multiply", "Multiply"}, {"subtract", "Subtract"}, {"darken", "Darken"}, {"overlay", "Overlay"}, {"colorDodge", "Color Dodge"}, {"colorBurn", "Color Burn"}, {"linearBurn", "Linear Burn"}, {"hardMix", "Hard Mix"}, {"linearHeight", "Linear Height"}, {"height", "Height"}}};
constexpr std::array<std::pair<const char*, const char*>, 7> kFold{{{"off", "Symmetry Off"}, {"upright", "Vertical"}, {"level", "Horizontal"}, {"both", "Dual Axis"}, {"diagonal", "Diagonal"}, {"radial", "Radial"}, {"mandala", "Mandala"}}};

template <std::size_t N>
const char* nameOf(const std::array<std::pair<const char*, const char*>, N>& list, std::string_view id) {
    const auto it = std::ranges::find_if(list, [&](const auto& p) { return id == p.first; });
    return it == list.end() ? list.front().second : it->second;
}
std::filesystem::path beside(const std::string& settings, const char* name) { return std::filesystem::path(std::u8string(settings.begin(), settings.end())).parent_path() / name; }
std::string utf8(const std::filesystem::path& p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }
Rect clippedTo(const Rect& a, const Rect& b) {
    const float l = std::max(a.x, b.x), t = std::max(a.y, b.y);
    return {l, t, std::max(0.0f, std::min(a.right(), b.right()) - l), std::max(0.0f, std::min(a.bottom(), b.bottom()) - t)};
}
}  // namespace

bool Editor::brushes(std::string_view t) { return t == "brush" || t == "pencil" || t == "eraser" || t == "stamp" || t == "patternStamp" || t == "historyBrush" || t == "mixer" || t == "smudge"; }

// ---------------------------------------------------------------- which brush paints
Json Editor::brushNow(std::string_view tool) const {
    Json b = m_brush.isObject() ? m_brush : Json::object();
    b["size"] = Json(m_opt.size);
    b["hardness"] = Json(m_opt.hardness / 100);
    b["opacity"] = Json(m_opt.opacity / 100);
    b["flow"] = Json(m_opt.flow / 100);
    if (m_opt.pressure) b["pressureSize"] = Json(true);
    b["back"] = Json(m_back);
    if (tool == "pencil" || (tool == "eraser" && m_opt.eraser == "pencil")) b["pencil"] = Json(true);
    if (tool == "eraser" && m_opt.eraser == "block") { b["pencil"] = Json(true); b["tip"] = Json("effectdraft-block"); b["size"] = Json(std::max(1.0, 16 / m_docs[m_at].zoom)); b["shapes"] = b["scatters"] = b["textured"] = b["dual"] = b["transfers"] = Json(false); b["opacity"] = b["flow"] = Json(1); }
    if (tool != "brush" && tool != "pencil") { b["mode"] = Json("norm"); b["under"] = Json("no"); }
    if (!brushes(tool)) {  // the tools that mend and replace have a round tip and no more
        const Json was = b;
        b = object({{"size", was.at("size")}, {"hardness", was.at("hardness")}, {"pressureSize", Json(m_opt.pressure)}, {"back", Json(m_back)}, {"smooth", Json(true)}});
        for (const char* k : {"angle", "roundness", "tolerance", "look", "sparesFront", "pieces"}) if (m_brush.isObject() && m_brush.contains(k)) b[k] = m_brush.at(k);
        if (tool == "remove") b["pieces"] = Json(true);
        if (tool == "backgroundEraser" && !b.contains("tolerance")) b["tolerance"] = Json(0.5);
    }
    if (tool == "patternStamp") b["pattern"] = Json(m_opt.pattern);
    if (tool == "smudge") { b["opacity"] = Json(m_opt.strength / 100); b["flow"] = Json(1); if (b.at("spacing").asNumber() <= 0) b["spacing"] = Json(0.04); }
    if (tool == "mixer" && b.at("spacing").asNumber() <= 0) b["spacing"] = Json(0.05);
    if (b.at("fold").isString() && b.at("fold").asString() != "off" && !m_docs.empty()) { b["foldX"] = Json(m_info.at("width").asNumber() / 2); b["foldY"] = Json(m_info.at("height").asNumber() / 2); }
    return b;
}
void Editor::brushSet(const std::string& key, Json value) {
    if (!m_brush.isObject()) m_brush = Json::object();
    if (const std::size_t dot = key.find('.'); dot != std::string::npos) {
        Json& in = m_brush[key.substr(0, dot)];
        const std::string rest = key.substr(dot + 1);
        if (const std::size_t again = rest.find('.'); again != std::string::npos) in[rest.substr(0, again)][rest.substr(again + 1)] = std::move(value);
        else in[rest] = std::move(value);
    } else m_brush[key] = std::move(value);
    redraw();
}
const Json& Editor::brushAt(const std::string& key) const {
    static const Json none;
    const Json* j = &m_brush;
    for (std::size_t at = 0; j->isObject();) {
        const std::size_t dot = key.find('.', at);
        const std::string k = key.substr(at, dot == std::string::npos ? dot : dot - at);
        if (!j->contains(k)) return none;
        j = &j->at(k);
        if (dot == std::string::npos) return *j;
        at = dot + 1;
    }
    return none;
}
void Editor::takeBrush(std::size_t i) {
    if (i >= m_brushes.size()) return;
    m_brushAt = static_cast<int>(i);
    const Json fold = brushAt("fold");
    m_brush = m_brushes[i].brush;
    if (fold.isString()) m_brush["fold"] = fold;  // the symmetry is the picture's, not the brush's
    m_opt.size = static_cast<float>(m_brush.at("size").asNumber(30));
    m_opt.hardness = static_cast<float>(std::round(m_brush.at("hardness").asNumber(1) * 100));
    m_opt.opacity = static_cast<float>(std::round(m_brush.at("opacity").asNumber(1) * 100));
    m_opt.flow = static_cast<float>(std::round(m_brush.at("flow").asNumber(1) * 100));
    m_opt.pressure = m_brush.at("pressureSize").asBool();
    redraw();
}

// ---------------------------------------------------------------- where they are kept
void Editor::recallBrushes() {
    m_brushes.clear();
    const auto take = [&](const Json& list) {
        if (list.isArray()) for (const Json& j : list.asArray()) if (j.isObject() && j.at("brush").isObject()) m_brushes.push_back({j.at("name").asString(), j.at("group").asString(), j.at("brush")});
    };
    bool own = false;
    if (!m_paths.settings.empty()) {
        std::ifstream in(beside(m_paths.settings, "brushes.json"), std::ios::binary);
        if (in) {
            auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
            if (j && j->isArray() && j->size() > 0) {
                // The pictures of their tips and textures come from the file beside it.
                std::error_code e;
                if (const auto pixels = beside(m_paths.settings, "brushes.abr"); std::filesystem::exists(pixels, e)) (void)qd_photo_brushes_read(utf8(pixels).c_str());
                take(*j);
                own = true;
            }
        }
    }
    if (!own) if (auto j = Json::parse(qd_photo_brushes_json())) take(*j);
}
void Editor::keepBrushes() {
    if (m_paths.settings.empty()) return;
    Json list = Json::array();
    for (const BrushRow& b : m_brushes) list.push(object({{"name", Json(b.name)}, {"group", Json(b.group)}, {"brush", b.brush}}));
    std::error_code e;
    const auto to = beside(m_paths.settings, "brushes.json");
    std::filesystem::create_directories(to.parent_path(), e);
    const std::string text = list.dump(0);
    if (!qd_photo_brushes_write(utf8(beside(m_paths.settings, "brushes.abr")).c_str(), text.c_str())) { fails(); return; }
    auto half = to;
    half += ".new";
    { std::ofstream out(half, std::ios::binary | std::ios::trunc); out << text; if (!out.flush()) return; }
    std::filesystem::rename(half, to, e);
}
bool Editor::importBrushes(const std::string& path) {
    if (path.empty()) return false;
    auto j = Json::parse(qd_photo_brushes_read(path.c_str()));
    if (!j || !j->isObject()) { fails(); return false; }
    std::string group = path.substr(path.find_last_of("/\\") + 1);
    group = group.substr(0, group.find_last_of('.'));
    const std::size_t first = m_brushes.size();
    for (const Json& b : j->at("brushes").asArray()) { const std::string inside_ = b.at("group").asString(); m_brushes.push_back({b.at("name").asString(), inside_.empty() ? group : group + "/" + inside_, b.at("brush")}); }
    keepBrushes();
    const std::size_t came = m_brushes.size() - first;
    if (came) { takeBrush(first); m_brushScroll = 1e6f; }
    std::string said = std::to_string(came) + (came == 1 ? " brush came in from \"" : " brushes came in from \"") + group + "\"";
    if (const auto& notes = j->at("notes").asArray(); !notes.empty()) said += ". " + notes.front().asString() + (notes.size() > 1 ? " (and " + std::to_string(notes.size() - 1) + " more)" : "");
    say(std::move(said));
    return true;
}
void Editor::nameBrush(const std::string& title, const std::string& now, std::function<void(const std::string&)> done) {
    Form f;
    f.title = title;
    FormItem name;
    name.kind = FormKind::Words;
    name.key = "name";
    name.label = "Name";
    name.text = now;
    f.items.push_back(name);
    f.done = [done = std::move(done)](Form& form) { const FormItem* i = form.find("name"); if (!i || i->text.empty()) return false; done(i->text); return true; };
    openForm(std::move(f));
}
void Editor::brushAct(const std::string& what) {
    const std::string group = m_brushAt >= 0 && m_brushAt < static_cast<int>(m_brushes.size()) ? m_brushes[static_cast<std::size_t>(m_brushAt)].group : std::string();
    const auto put = [this](BrushRow b) {  // after the chosen one, so that it stays in its group
        const std::size_t at = m_brushAt >= 0 ? static_cast<std::size_t>(m_brushAt) + 1 : m_brushes.size();
        m_brushes.insert(m_brushes.begin() + static_cast<std::ptrdiff_t>(std::min(at, m_brushes.size())), std::move(b));
        m_brushAt = static_cast<int>(std::min(at, m_brushes.size() - 1));
        keepBrushes();
        redraw();
    };
    if (what == "define") {
        if (!photo()) return;
        nameBrush("Brush Name", "Sampled Brush", [this, group, put](const std::string& name) {
            auto t = Json::parse(qd_photo_brush_define(photo(), name.c_str()));
            if (!t || !t->isObject()) { fails(); return; }
            BrushRow b{name, group, object({{"tip", t->at("id")}, {"size", Json(std::max(t->at("width").asNumber(), t->at("height").asNumber()))}, {"hardness", Json(1)}, {"spacing", Json(0.25)}, {"smooth", Json(true)}})};
            put(std::move(b));
            takeBrush(static_cast<std::size_t>(m_brushAt));
            setTool("brush");
        });
    } else if (what == "new") {
        nameBrush("New Brush", m_brushAt >= 0 ? m_brushes[static_cast<std::size_t>(m_brushAt)].name + " copy" : "Brush", [this, group, put](const std::string& name) { Json b = brushNow("brush"); b["back"] = Json(); b["fold"] = Json("off"); put({name, group, std::move(b)}); });
    } else if (what == "group") {
        nameBrush("New Group", "Group", [this](const std::string& name) {
            if (m_brushAt < 0) return;
            m_brushes[static_cast<std::size_t>(m_brushAt)].group = name;
            keepBrushes();
        });
    } else if (what == "rename" && m_brushAt >= 0) {
        nameBrush("Rename Brush", m_brushes[static_cast<std::size_t>(m_brushAt)].name, [this](const std::string& name) { m_brushes[static_cast<std::size_t>(m_brushAt)].name = name; keepBrushes(); });
    } else if (what == "delete" && m_brushAt >= 0) {
        if (m_host.ask("Delete the brush \"" + m_brushes[static_cast<std::size_t>(m_brushAt)].name + "\"?", {"Delete", "Cancel"}) != 0) return;
        m_brushes.erase(m_brushes.begin() + m_brushAt);
        m_brushAt = -1;
        keepBrushes();
        redraw();
    } else if (what == "import") importBrushes(m_host.openBrushes());
    else if (what == "export") {
        const std::string path = m_brushes.empty() ? std::string() : m_host.saveFile(group.empty() ? "Brushes" : group.substr(group.find_last_of('/') + 1), "abr");
        if (path.empty()) return;
        Json list = Json::array();
        for (const BrushRow& b : m_brushes) if (group.empty() || b.group == group) list.push(object({{"name", Json(b.name)}, {"group", Json(b.group)}, {"brush", b.brush}}));
        if (qd_photo_brushes_write(path.c_str(), list.dump(0).c_str())) say(std::to_string(list.size()) + " brushes were written"); else fails();
    } else if (what == "restore") {
        if (m_host.ask("Put back the brushes the program comes with? Yours stay after them.", {"Put Back", "Cancel"}) != 0) return;
        std::vector<BrushRow> mine;
        auto j = Json::parse(qd_photo_brushes_json());
        if (!j) return;
        const auto& own = j->asArray();
        for (BrushRow& b : m_brushes) if (std::ranges::none_of(own, [&](const Json& o) { return o.at("name").asString() == b.name && o.at("group").asString() == b.group; })) mine.push_back(std::move(b));
        m_brushes.clear();
        for (const Json& o : own) m_brushes.push_back({o.at("name").asString(), o.at("group").asString(), o.at("brush")});
        m_brushes.insert(m_brushes.end(), std::make_move_iterator(mine.begin()), std::make_move_iterator(mine.end()));
        m_brushAt = -1;
        keepBrushes();
        redraw();
    } else if (what == "next" || what == "previous") {
        if (m_brushes.empty()) return;
        const int n = static_cast<int>(m_brushes.size());
        takeBrush(static_cast<std::size_t>(((m_brushAt + (what == "next" ? 1 : -1)) % n + n) % n));
    } else if (what == "preview") set("brushes.stroke", turnedOn("brushes.stroke") ? "0" : "1");
}

// ---------------------------------------------------------------- what they look like
// How much of each pixel it covers, in the colour of the words here; made a few at a time, so that a long list opens at once.
void Editor::brushPicture(const Json& brush, bool mark, const Rect& r) {
    const float f = m_c->scale().factor();
    const int w = std::max(1, static_cast<int>(r.w * f)), h = std::max(1, static_cast<int>(r.h * f));
    std::string key = (mark ? "m" : "s") + std::to_string(w) + "x" + std::to_string(h) + brush.dump(0);
    auto it = m_brushPictures.find(key);
    if (it == m_brushPictures.end()) {
        if (m_motion && m_brushMade >= 4) { m_again = true; return; }
        ++m_brushMade;
        if (m_brushPictures.size() > 600) m_brushPictures.clear();
        std::vector<std::uint8_t> cover(static_cast<std::size_t>(w) * h);
        const std::string text = brush.dump(0);
        if (!(mark ? qd_photo_brush_mark(text.c_str(), w, h, cover.data()) : qd_photo_brush_preview(text.c_str(), w, h, cover.data()))) return;
        it = m_brushPictures.emplace(std::move(key), Pixels{w, h, std::move(cover)}).first;
    }
    const Color c = m_painter.tone(C::text);
    std::vector<std::uint8_t> px(it->second.rgba.size() * 4);
    for (std::size_t i = 0; i < it->second.rgba.size(); ++i) { px[i * 4] = static_cast<std::uint8_t>(c.rgba >> 24); px[i * 4 + 1] = static_cast<std::uint8_t>(c.rgba >> 16); px[i * 4 + 2] = static_cast<std::uint8_t>(c.rgba >> 8); px[i * 4 + 3] = it->second.rgba[i]; }
    m_c->drawImage(px.data(), w, h, w * 4, r);
}

// The brushes in their folders. `at` is where the list has been scrolled to.
void Editor::brushList(const Rect& r, const std::string& id, float& at) {
    m_brushMade = 0;
    const std::string find = lower(m_brushFind);
    const bool stroke = turnedOn("brushes.stroke");
    const float high = stroke ? 46.0f : 30.0f, head = 28;
    m_c->pushClip(r);
    float y = r.y - at;
    std::string group = "\n";
    bool folded = false;
    for (std::size_t i = 0; i < m_brushes.size(); ++i) {
        const BrushRow& b = m_brushes[i];
        if (!find.empty() && lower(b.name).find(find) == std::string::npos) continue;
        if (b.group != group) {
            group = b.group;
            folded = find.empty() && std::ranges::find(m_brushFolded, group) != m_brushFolded.end();
            if (!group.empty()) {
                if (y + head > r.y && y < r.bottom()) {
                    const std::string key = id + ":group:" + group;
                    const Rect g{r.x + 4, y, r.w - 12, head};
                    lit(g, kSmall.radius, key);
                    icon(folded ? "chevron-right" : "chevron-down", {g.x + 6, g.y + 9, 10, 10}, C::textMuted);
                    icon("folder", {g.x + 22, g.y + 6, 16, 16}, C::textMuted);
                    text(group, {g.x + 44, g.y, g.w - 50, g.h}, 12, C::textStrong, 600);
                    hit(clippedTo(g, r), key).down = [this, group](const Mouse&) { if (const auto it = std::ranges::find(m_brushFolded, group); it != m_brushFolded.end()) m_brushFolded.erase(it); else m_brushFolded.push_back(group); redraw(); };
                }
                y += head;
            }
        }
        if (folded) continue;
        if (y + high > r.y && y < r.bottom()) {
            const std::string key = id + ":" + std::to_string(i);
            const Rect q{r.x + 6, y + 1, r.w - 16, high - 2};
            const bool on = m_brushAt == static_cast<int>(i);
            if (on) m_c->fillRoundRect(q, kSmall.radius, C::controlRaised); else lit(q, kSmall.radius, key);
            Json shown = b.brush;
            const float side = high - 12;
            brushPicture(shown, true, {q.x + 8, q.y + (q.h - side) / 2, side, side});
            const float tx = q.x + 16 + side;
            if (stroke) {
                brushPicture(shown, false, {tx, q.y + 2, q.right() - tx - 8, 24});
                text(b.name, {tx, q.y + 26, q.right() - tx - 48, 16}, 11, on ? C::textStrong : C::textMuted);
            } else text(b.name, {tx, q.y, q.right() - tx - 48, q.h}, 12, on ? C::textStrong : C::text);
            text(std::to_string(static_cast<int>(std::lround(b.brush.at("size").asNumber()))), {q.right() - 44, stroke ? q.y + 26 : q.y, 36, stroke ? 16 : q.h}, 11, C::textFaint, 400, 2);
            Hit& h = hit(clippedTo(q, r), key);
            if (stroke) h.tip = b.name;
            h.down = [this, i](const Mouse& m) {
                takeBrush(i);
                if (!m_spec.tool(m_tool) || !brushes(m_tool)) setTool("brush");
                if (m.button == 1) panelMenu("brushes", m.x, m.y);
                else if (m.twice) brushAct("rename");
            };
        }
        y += high;
    }
    const float content = y + at - r.y + 6;
    if (m_brushes.empty() || y == r.y - at) text("No brush has that name", {r.x + 16, r.y + 10, r.w - 32, 20}, 12, C::textFaint);
    m_c->popClip();
    at = std::clamp(at, 0.0f, std::max(0.0f, content - r.h));
    hit(r, id + ".wheel").wheel = [this, &at](float t) { scroll(at, t, 60); };
    std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());
    scrollbar(id + ".scroll", r, content, at);
}

void Editor::brushSize(const Rect& r, const std::string& id) {
    text("Size", {r.x, r.y, 60, 24}, 12, C::textMuted);
    number(id + "size", "", {r.right() - 84, r.y, 84, 24}, m_opt.size, 1, 5000, 1, "px", [this](double v, bool) { m_opt.size = static_cast<float>(v); redraw(); });
    // The small sizes have as much of the way as the large ones.
    slider(id + "sizes", {r.x + 58, r.y, r.w - 152, 24}, std::sqrt(m_opt.size / 5000) * 100, std::sqrt(1.0 / 5000) * 100, 100, [this](double v, bool) { m_opt.size = std::clamp(static_cast<float>(std::round(v * v / 10000 * 5000)), 1.0f, 5000.0f); redraw(); });
}

void Editor::drawBrushes(const Rect& r) {
    const float x = r.x + 12, w = r.w - 24;
    brushSize({x, r.y + 8, w, 24}, "brushes:");
    textField("brushes.find", {x, r.y + 38, w - 34, 26}, m_brushFind, [this](const std::string& t, bool) { m_brushFind = t; redraw(); }, "Search brushes");
    iconButton("brushes:settings", "properties", {r.right() - 40, r.y + 38, 28, 26}, "Brush Settings (F5)", [this] { show("brushSettings", true); }, shown("brushSettings"));
    const Rect list{r.x, r.y + 70, r.w, r.h - 70 - 34};
    brushList(list, "brush", m_brushScroll);
    const float y = r.bottom() - 30;
    m_c->fillRect({r.x, y - 4, r.w, 1}, C::divider);
    const std::string none = m_brushAt < 0 ? "Choose a brush first" : "";
    iconButton("brushes:stroke", "eye", {x - 4, y, 28, 26}, "Show how each one paints", [this] { brushAct("preview"); }, turnedOn("brushes.stroke"));
    iconButton("brushes:import", "download", {x + 26, y, 28, 26}, "Import brushes (.abr)", [this] { brushAct("import"); });
    iconButton("brushes:group", "folder", {r.right() - 100, y, 28, 26}, "Put it in a new group", [this] { brushAct("group"); }, false, none);
    iconButton("brushes:new", "new-layer", {r.right() - 70, y, 28, 26}, "New brush from these settings", [this] { brushAct("new"); });
    iconButton("brushes:delete", "trash", {r.right() - 40, y, 28, 26}, "Delete the brush", [this] { brushAct("delete"); }, false, none);
}

// ---------------------------------------------------------------- how a brush behaves
// The tip seen from above: turn it by its arrow, squeeze it by the two dots.
void Editor::angleBox(const std::string& id, const Rect& r, double angle, double round, std::function<void(double, double, bool)> set) {
    const float cx = r.x + r.w / 2, cy = r.y + r.h / 2, big = std::min(r.w, r.h) / 2 - 7;
    const auto a = static_cast<float>(angle) * kPi / 180, k = static_cast<float>(round), c = std::cos(a), s = std::sin(a);
    m_c->fillRoundRect(r, 4, ControlInk::field);
    m_c->strokeRoundRect(r, 4, 1, ControlInk::border);
    const auto at = [&](float u, float v) { return std::array<float, 2>{cx + u * c + v * s, cy - u * s + v * c}; };
    std::vector<std::array<float, 2>> ring;
    for (int i = 0; i <= 48; ++i) { const float t = static_cast<float>(i) / 48 * 2 * kPi; ring.push_back(at(std::cos(t) * big, std::sin(t) * big * k)); }
    const auto line = [&](const std::vector<std::array<float, 2>>& p, float wide, Color col) { std::vector<Canvas::Point> q; for (const auto& v : p) q.push_back({v[0], v[1]}); m_c->polyline(q, wide, col); };
    line({at(0, -big), at(0, big)}, 1, C::textFaint);
    line({at(-big, 0), at(big + 4, 0)}, 1, C::textMuted);
    line({at(big - 3, -4), at(big + 4, 0), at(big - 3, 4)}, 1.5f, C::text);
    line(ring, 1.5f, C::text);
    for (const float side : {-1.0f, 1.0f}) { const auto p = at(0, side * big * k); m_c->fillRoundRect({p[0] - 3, p[1] - 3, 6, 6}, 3, C::textStrong); }
    Hit& h = hit(r, id);
    h.tip = "Drag the arrow to turn it, a dot to squeeze it";
    const auto move = [=, this](const Mouse& m, bool live) {
        const float dx = m.x - cx, dy = m.y - cy, u = dx * c - dy * s, v = dx * s + dy * c;
        if (m_drag.handle == 1) set(angle, std::clamp(std::fabs(v) / big, 0.01f, 1.0f), live);
        else { double d = std::round(std::atan2(-dy, dx) * 180 / kPi); if (m.mods & ModShift) d = std::round(d / 15) * 15; set(d, round, live); }
        (void)u;
    };
    h.down = [=, this](const Mouse& m) {
        const float dx = m.x - cx, dy = m.y - cy, u = dx * c - dy * s, v = dx * s + dy * c;
        m_drag.handle = std::hypot(u, std::fabs(v) - big * k) < 9 ? 1 : 0;
        if (m.twice) set(0, 1, false); else move(m, true);
    };
    h.drag = [=](const Mouse& m) { move(m, true); };
    h.up = [this](const Mouse&) { m_drag.handle = -1; };
}

void Editor::drawBrushSettings(const Rect& r) {
    if (m_brushPage.empty()) m_brushPage = "tip";
    const float left = std::clamp(r.w * 0.38f, 128.0f, 164.0f), shownH = 74;
    const Rect body{r.x + left + 1, r.y, r.w - left - 1, r.h - shownH};
    // What can be on, with a page of its own or without.
    m_c->fillRect({r.x + left, r.y, 1, body.h}, C::divider);
    button("bs:brushes", "Brushes", {r.x + 10, r.y + 8, left - 20, 24}, [this] { show("brushes", true); });
    float y = r.y + 40;
    const float row = std::clamp((body.h - 50) / static_cast<float>(kPages.size()), 20.0f, 27.0f);
    for (std::size_t i = 0; i < kPages.size(); ++i) {
        const auto& [id, name] = kPages[i];
        const std::string key = std::string("bs:page:") + id;
        const Rect q{r.x + 4, y, left - 8, row};
        const bool page = m_brushPage == id, tip = i == 0;
        if (page) m_c->fillRoundRect(q, kSmall.radius, C::controlRaised); else lit(q, kSmall.radius, key);
        text(name, {q.x + (tip ? 8 : 26), q.y, q.w - (tip ? 10 : 28), q.h}, 12, page ? C::textStrong : C::text);
        hit(q, key).down = [this, id = std::string(id), page = i < kWithPage, tip](const Mouse&) {
            if (page) { m_brushPage = id; m_brushPageScroll = 0; if (!tip && !brushAt(id).asBool()) brushSet(id, Json(true)); }
            else brushSet(id, Json(!brushAt(id).asBool()));
            redraw();
        };
        if (!tip) checkbox(std::string("bs:on:") + id, "", q.x + 6, q.y, q.h, brushAt(id).asBool(), [this, id = std::string(id)] { brushSet(id, Json(!brushAt(id).asBool())); });
        y += row;
    }

    // The page. Everything on it sits on one scrolled column.
    m_c->pushClip(body);
    const float x = body.x + 12, w = body.w - 26;
    float at = body.y + 8 - m_brushPageScroll;
    const bool on = m_brushPage == "tip" || brushAt(m_brushPage).asBool();
    const Color quiet = on ? C::textMuted : C::textOff;
    const auto num = [&](const std::string& key, const char* name, double start, double min, double max, const char* unit, double times = 100) {
        text(name, {x, at, w - 70, 22}, 12, quiet);
        const double now = brushAt(key).asNumber(start) * times;
        number("bs:" + key, "", {x + w - 68, at, 68, 22}, now, min, max, 1, unit, [this, key, times](double v, bool) { brushSet(key, Json(v / times)); });
        slider("bs:" + key + ":way", {x - 6, at + 22, w + 12, 18}, now, min, max, [this, key, times](double v, bool) { brushSet(key, Json(std::round(v) / times)); });
        at += 44;
    };
    const auto choice = [&](const std::string& key, const char* name, const auto& list, const char* start, float inset = 0) {
        text(name, {x + inset, at, 62, 24}, 12, quiet);
        const std::string now = brushAt(key).isString() ? brushAt(key).asString() : start;
        const Rect b{x + inset + 56, at, w - inset - 56, 24};
        dropdown("bs:" + key, nameOf(list, now), b, [this, key, b, now, list] {
            std::vector<Row> rows;
            for (const auto& [id, n] : list) { Row q; q.label = n; q.ui = id; q.check = now == id ? "on" : ""; rows.push_back(q); }
            openMenu(rows, b.x, b.bottom() + 4, [this, key](const Row& q) { brushSet(key, Json(q.ui)); });
        });
        at += 30;
    };
    const auto tick = [&](const std::string& key, const char* name, bool start = false) {
        checkbox("bs:" + key, name, x, at, 22, brushAt(key).isBool() ? brushAt(key).asBool() : start, [this, key, start] { brushSet(key, Json(!(brushAt(key).isBool() ? brushAt(key).asBool() : start))); });
        at += 26;
    };
    // A jitter, what drives it, and how long a fade lasts.
    const auto sway = [&](const std::string& key, const char* name, const char* least = nullptr, double most = 100, double start = 0) {
        if (name) num(key + ".jitter", name, 0, 0, most, "%");
        choice(key + ".by", "Control:", kBy, "off");
        if (brushAt(key + ".by").asString() == "fade") num(key + ".steps", "Steps", 25, 1, 9999, "", 1);
        if (least) num(key + ".least", least, start, 0, 100, "%");
    };
    const auto rule = [&] { m_c->fillRect({x, at + 2, w, 1}, C::divider); at += 10; };
    const std::string& p = m_brushPage;
    if (p == "tip") {
        // Every tip there is, the round ones first.
        auto tips = Json::parse(qd_photo_tips_json());
        std::vector<std::pair<std::string, int>> all{{"", 0}, {"", 100}};
        if (tips && tips->isArray()) for (const Json& t : tips->asArray()) all.emplace_back(t.at("id").asString(), 100);
        const int across = std::max(1, static_cast<int>((w + 4) / 42)), down = 3;
        const auto rows = static_cast<int>((all.size() + static_cast<std::size_t>(across) - 1) / static_cast<std::size_t>(across));
        const Rect grid{x, at, w, static_cast<float>(down) * 42};
        m_tipScroll = std::clamp(m_tipScroll, 0.0f, std::max(0.0f, static_cast<float>(rows) * 42 - grid.h));
        m_c->fillRoundRect(grid, 4, ControlInk::field);
        m_c->pushClip(clippedTo(grid, body));
        const std::string now = brushAt("tip").asString();
        for (std::size_t i = 0; i < all.size(); ++i) {
            const Rect q{grid.x + 2 + static_cast<float>(i % static_cast<std::size_t>(across)) * 42, grid.y + 2 + static_cast<float>(i / static_cast<std::size_t>(across)) * 42 - m_tipScroll, 38, 38};
            if (q.bottom() < grid.y || q.y > grid.bottom()) continue;
            const std::string key = "bs:tip:" + std::to_string(i);
            const bool here = now == all[i].first && (!now.empty() || (i == 0) == (m_opt.hardness < 50));
            lit(q, 4, key);
            brushPicture(object({{"tip", Json(all[i].first)}, {"size", Json(30)}, {"hardness", Json(all[i].second / 100.0)}}), true, {q.x + 3, q.y + 3, 32, 32});
            if (here) m_c->strokeRoundRect(q, 4, 1.5f, C::accent);
            hit(clippedTo(q, grid), key).down = [this, t = all[i]](const Mouse&) { brushSet("tip", Json(t.first)); if (t.first.empty()) m_opt.hardness = static_cast<float>(t.second); };
        }
        m_c->popClip();
        hit(grid, "bs:tips.wheel").wheel = [this](float t) { scroll(m_tipScroll, t, 42); };
        std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());
        scrollbar("bs:tips.scroll", grid, static_cast<float>(rows) * 42 + 4, m_tipScroll);
        at += grid.h + 10;
        brushSize({x, at, w, 24}, "bs:");
        at += 32;
        checkbox("bs:flipX", "Flip X", x, at, 22, brushAt("flipX").asBool(), [this] { brushSet("flipX", Json(!brushAt("flipX").asBool())); });
        checkbox("bs:flipY", "Flip Y", x + 74, at, 22, brushAt("flipY").asBool(), [this] { brushSet("flipY", Json(!brushAt("flipY").asBool())); });
        at += 30;
        const double angle = brushAt("angle").asNumber(), round = brushAt("roundness").asNumber(1);
        text("Angle", {x, at, 70, 24}, 12, quiet);
        number("bs:angle", "", {x + 72, at, 62, 24}, angle, -180, 180, 1, "\u00B0", [this](double v, bool) { brushSet("angle", Json(v)); });
        text("Roundness", {x, at + 30, 70, 24}, 12, quiet);
        number("bs:roundness", "", {x + 72, at + 30, 62, 24}, round * 100, 1, 100, 1, "%", [this](double v, bool) { brushSet("roundness", Json(v / 100)); });
        if (w > 206) angleBox("bs:turn", {x + w - 62, at - 4, 62, 62}, angle, round, [this](double a, double k, bool) { brushSet("angle", Json(a)); brushSet("roundness", Json(k)); });
        at += 64;
        text("Hardness", {x, at, w - 70, 22}, 12, now.empty() ? quiet : Color(C::textOff));
        number("bs:hardness", "", {x + w - 68, at, 68, 22}, m_opt.hardness, 0, 100, 1, "%", [this](double v, bool) { m_opt.hardness = static_cast<float>(v); redraw(); });
        slider("bs:hardness:way", {x - 6, at + 22, w + 12, 18}, m_opt.hardness, 0, 100, [this](double v, bool) { m_opt.hardness = static_cast<float>(std::round(v)); redraw(); });
        at += 46;
        const double space = brushAt("spacing").asNumber();
        checkbox("bs:spaced", "Spacing", x, at, 22, space > 0, [this, space] { brushSet("spacing", Json(space > 0 ? 0.0 : 0.25)); });
        number("bs:spacing", "", {x + w - 68, at, 68, 22}, space > 0 ? space * 100 : 25, 1, 1000, 1, "%", [this](double v, bool) { brushSet("spacing", Json(v / 100)); });
        slider("bs:spacing:way", {x - 6, at + 22, w + 12, 18}, std::min(200.0, space > 0 ? space * 100 : 25), 1, 200, [this](double v, bool) { brushSet("spacing", Json(std::round(v) / 100)); });
        at += 46;
    } else if (p == "shapes") {
        sway("sizes", "Size Jitter", "Minimum Diameter");
        num("tiltScale", "Tilt Scale", 2, 0, 200, "%");
        rule();
        sway("angles", "Angle Jitter");
        rule();
        sway("rounds", "Roundness Jitter", "Minimum Roundness", 100, 0.25);
        tick("flipsX", "Flip X Jitter");
        tick("flipsY", "Flip Y Jitter");
        tick("projected", "Brush Projection");
    } else if (p == "scatters") {
        num("scatter.jitter", "Scatter", 0, 0, 1000, "%");
        tick("bothWays", "Both Axes");
        sway("scatter", nullptr);
        rule();
        num("count", "Count", 1, 1, 16, "", 1);
        sway("counts", "Count Jitter");
    } else if (p == "textured") {
        auto patterns = Json::parse(qd_photo_patterns_json());
        const std::string now = brushAt("texture").asString();
        std::string name = "Choose a pattern";
        if (patterns && patterns->isArray()) for (const Json& q : patterns->asArray()) if (q.at("id").asString() == now) name = q.at("name").asString();
        const Rect b{x, at, w, 26};
        dropdown("bs:texture", name, b, [this, b, now] {
            std::vector<Row> rows;
            if (auto list = Json::parse(qd_photo_patterns_json())) for (const Json& q : list->asArray()) { Row k; k.label = q.at("name").asString(); k.ui = q.at("id").asString(); k.check = k.ui == now ? "on" : ""; rows.push_back(k); }
            openMenu(rows, b.x, b.bottom() + 4, [this](const Row& q) { brushSet("texture", Json(q.ui)); });
        });
        at += 32;
        tick("textureInvert", "Invert");
        num("textureScale", "Scale", 1, 1, 1000, "%");
        num("textureBright", "Brightness", 0, -150, 150, "", 150);
        num("textureContrast", "Contrast", 0, -50, 100, "");
        tick("textureEach", "Texture Each Tip");
        choice("grain", "Mode:", kGrain, "multiply");
        num("depth", "Depth", 1, 0, 100, "%");
        if (brushAt("textureEach").asBool()) sway("depths", "Depth Jitter", "Minimum Depth");
    } else if (p == "dual") {
        choice("second.grain", "Mode:", std::array<std::pair<const char*, const char*>, 8>{{{"multiply", "Multiply"}, {"darken", "Darken"}, {"overlay", "Overlay"}, {"colorDodge", "Color Dodge"}, {"colorBurn", "Color Burn"}, {"linearBurn", "Linear Burn"}, {"hardMix", "Hard Mix"}, {"linearHeight", "Linear Height"}}}, "multiply");
        tick("second.flips", "Flip");
        auto tips = Json::parse(qd_photo_tips_json());
        const std::string now = brushAt("second.tip").asString();
        std::string name = "Round";
        if (tips && tips->isArray()) for (const Json& t : tips->asArray()) if (t.at("id").asString() == now) name = t.at("name").asString().empty() ? "Sampled tip" : t.at("name").asString();
        text("Tip:", {x, at, 60, 24}, 12, quiet);
        const Rect b{x + 56, at, w - 56, 24};
        dropdown("bs:second.tip", name, b, [this, b, now] {
            std::vector<Row> rows;
            Row round;
            round.label = "Round";
            round.check = now.empty() ? "on" : "";
            rows.push_back(round);
            int n = 0;
            if (auto list = Json::parse(qd_photo_tips_json())) for (const Json& q : list->asArray()) { Row k; ++n; k.label = q.at("name").asString().empty() ? "Sampled tip " + std::to_string(n) : q.at("name").asString(); k.ui = q.at("id").asString(); k.check = k.ui == now ? "on" : ""; rows.push_back(k); }
            openMenu(rows, b.x, b.bottom() + 4, [this](const Row& q) { brushSet("second.tip", Json(q.ui)); });
        });
        at += 32;
        num("second.size", "Size", 30, 1, 1000, "px", 1);
        num("second.spacing", "Spacing", 0.25, 1, 1000, "%");
        num("second.scatter.jitter", "Scatter", 0, 0, 1000, "%");
        tick("second.bothWays", "Both Axes");
        num("second.count", "Count", 1, 1, 16, "", 1);
    } else if (p == "colours") {
        tick("coloursEach", "Apply Per Tip", true);
        sway("inks", "Foreground/Background Jitter");
        rule();
        num("hue", "Hue Jitter", 0, 0, 100, "%");
        num("saturation", "Saturation Jitter", 0, 0, 100, "%");
        num("brightness", "Brightness Jitter", 0, 0, 100, "%");
        num("purity", "Purity", 0, -100, 100, "%");
    } else if (p == "transfers") {
        sway("opacities", "Opacity Jitter", "Minimum");
        rule();
        sway("flows", "Flow Jitter", "Minimum");
    } else {
        num("pose.tilt", "Tilt", 0, 0, 100, "%");
        num("pose.leaning", "Leaning towards", 0, -180, 180, "\u00B0", 1);
        tick("poseTilt", "Override Tilt");
        num("pose.turn", "Rotation", 0, 0, 360, "\u00B0", 1);
        tick("poseTurn", "Override Rotation");
        num("pose.pressure", "Pressure", 1, 0, 100, "%");
        tick("posePressure", "Override Pressure");
    }
    m_c->popClip();
    const float content = at + m_brushPageScroll - body.y + 10;
    m_brushPageScroll = std::clamp(m_brushPageScroll, 0.0f, std::max(0.0f, content - body.h));
    hit(body, "bs.wheel").wheel = [this](float t) { scroll(m_brushPageScroll, t, 50); };
    std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());
    scrollbar("bs.scroll", body, content, m_brushPageScroll);

    // What it paints like now.
    m_c->fillRect({r.x, body.bottom(), r.w, 1}, C::divider);
    m_brushMade = 0;
    brushPicture(brushNow("brush"), false, {r.x + 10, body.bottom() + 6, r.w - 52, shownH - 14});
    iconButton("bs:new", "new-layer", {r.right() - 38, r.bottom() - 34, 28, 26}, "New brush from these settings", [this] { brushAct("new"); });
}

// ---------------------------------------------------------------- the picker under the options bar
void Editor::openPicker(float x, float y) {
    const float w = 336, h = std::min(470.0f, m_h - 24);
    m_picker = Rect{std::clamp(x, 8.0f, std::max(8.0f, m_w - w - 8)), std::clamp(y, 8.0f, std::max(8.0f, m_h - h - 8)), w, h};
    redraw();
}
void Editor::drawPicker() {
    if (!m_picker) return;
    const Rect r = *m_picker;
    const float in = fresh("picker", "open", motion::overlayMs);
    m_painter.place(in, 0);
    m_c->fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 5}, kPopoverRadius + 1, rgba(0x00000066));
    m_c->fillRoundRect(r, kPopoverRadius, ControlInk::popover);
    m_c->strokeRoundRect(r, kPopoverRadius, 1, ControlInk::popoverBorder);
    hit(r, "picker").wheel = [](float) {};
    const float x = r.x + 14, w = r.w - 28;
    angleBox("picker:turn", {x, r.y + 14, 64, 64}, brushAt("angle").asNumber(), brushAt("roundness").asNumber(1), [this](double a, double k, bool) { brushSet("angle", Json(a)); brushSet("roundness", Json(k)); });
    brushSize({x + 76, r.y + 14, w - 76, 24}, "picker:");
    text("Hardness", {x + 76, r.y + 50, 64, 24}, 12, C::textMuted);
    slider("picker:hard", {x + 134, r.y + 50, w - 228, 24}, m_opt.hardness, 0, 100, [this](double v, bool) { m_opt.hardness = static_cast<float>(std::round(v)); redraw(); });
    number("picker:hardness", "", {r.right() - 98, r.y + 50, 84, 24}, m_opt.hardness, 0, 100, 1, "%", [this](double v, bool) { m_opt.hardness = static_cast<float>(v); redraw(); });
    textField("picker.find", {x, r.y + 88, w - 34, 26}, m_brushFind, [this](const std::string& t, bool) { m_brushFind = t; redraw(); }, "Search brushes");
    iconButton("picker:menu", "menu", {r.right() - 42, r.y + 88, 28, 26}, "More", [this, mx = r.right() - 42, my = r.y + 118] { panelMenu("brushes", mx, my); });
    brushList({r.x + 2, r.y + 122, r.w - 4, r.h - 128}, "picker", m_pickScroll);
    m_painter.place(1, 0);
}

// The options of the tools that paint, as the options bar lays them out.
void Editor::foldMenu(float x, float y) {
    std::vector<Row> rows;
    const std::string now = brushAt("fold").isString() ? brushAt("fold").asString() : "off";
    for (const auto& [id, n] : kFold) { Row q; q.label = n; q.ui = id; q.check = now == id ? "on" : ""; rows.push_back(q); }
    if (now == "radial" || now == "mandala") {
        rows.push_back({});
        rows.back().separator = true;
        for (const int n : {3, 4, 5, 6, 8, 10, 12}) { Row q; q.label = std::to_string(n) + " segments"; q.ui = "#" + std::to_string(n); q.check = static_cast<int>(brushAt("folds").asNumber(5)) == n ? "on" : ""; rows.push_back(q); }
    }
    openMenu(rows, x, y, [this](const Row& q) { if (q.ui.starts_with("#")) brushSet("folds", Json(std::atoi(q.ui.c_str() + 1))); else brushSet("fold", Json(q.ui)); });
}
void Editor::smoothMenu(float x, float y) {
    std::vector<Row> rows;
    for (const auto& [key, name, start] : std::initializer_list<std::tuple<const char*, const char*, bool>>{{"pulled", "Pulled String Mode", false}, {"catchesUp", "Stroke Catch-up", true}, {"catchesUpAtEnd", "Catch-up on Stroke End", true}}) {
        Row q;
        q.label = name;
        q.ui = key;
        q.check = (brushAt(key).isBool() ? brushAt(key).asBool() : start) ? "on" : "";
        rows.push_back(q);
    }
    openMenu(rows, x, y, [this](const Row& q) { brushSet(q.ui, Json(q.check.empty())); });
}
// The lines the paint is mirrored about.
void Editor::drawFolds() {
    const std::string fold = brushAt("fold").asString();
    if (fold.empty() || fold == "off" || !photo() || !brushes(toolNow(0))) return;
    const double w = m_info.at("width").asNumber(), h = m_info.at("height").asNumber(), far = std::hypot(w, h);
    std::vector<double> ways;
    if (fold == "upright" || fold == "both") ways.push_back(90);
    if (fold == "level" || fold == "both") ways.push_back(0);
    if (fold == "diagonal") ways = {45, -45};
    const int n = static_cast<int>(brushAt("folds").asNumber(5));
    const bool rays = fold == "radial" || fold == "mandala";
    if (rays) for (int i = 0; i < n; ++i) ways.push_back(90 + 360.0 * i / n);
    for (const double a : ways) {
        const double c = std::cos(a * 3.14159265358979 / 180) * far, s = std::sin(a * 3.14159265358979 / 180) * far;
        const auto p = toScreen(w / 2 - (rays ? 0 : c), h / 2 + (rays ? 0 : s)), q = toScreen(w / 2 + c, h / 2 - s);
        m_c->polyline({{p[0], p[1]}, {q[0], q[1]}}, 1, C::accent);
    }
}
// The outline of the tip where it will paint: false for a plain round one, which a circle shows as well.
bool Editor::drawTip(float mx, float my) {
    const std::string tip = brushAt("tip").asString();
    const double angle = brushAt("angle").asNumber(), round = brushAt("roundness").asNumber(1), zoom = m_docs[m_at].zoom;
    const float f = m_c->scale().factor(), size = static_cast<float>(m_opt.size * zoom);
    if ((tip.empty() && round > 0.99) || size < 4 || size > 900) return false;
    const int n = static_cast<int>(std::ceil(size * 1.45f * f)) + 4;
    const std::string key = tip + "/" + std::to_string(n) + "/" + std::to_string(size) + "/" + std::to_string(angle) + "/" + std::to_string(round) + (brushAt("flipX").asBool() ? "x" : "") + (brushAt("flipY").asBool() ? "y" : "");
    if (key != m_outlineOf) {
        m_outlineOf = key;
        std::vector<std::uint8_t> cover(static_cast<std::size_t>(n) * n);
        Json b = object({{"tip", Json(tip)}, {"size", Json(size * f)}, {"angle", Json(angle)}, {"roundness", Json(round)}, {"hardness", Json(1)}, {"flipX", Json(brushAt("flipX").asBool())}, {"flipY", Json(brushAt("flipY").asBool())}});
        qd_photo_brush_mark(b.dump(0).c_str(), n, n, cover.data());
        m_outline = {n, n, std::vector<std::uint8_t>(cover.size() * 4)};
        const auto in = [&](int x, int y) { return x >= 0 && y >= 0 && x < n && y < n && cover[static_cast<std::size_t>(y) * n + x] >= 96; };
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const bool here = in(x, y), beside_ = in(x - 1, y) || in(x + 1, y) || in(x, y - 1) || in(x, y + 1), open = !in(x - 1, y) || !in(x + 1, y) || !in(x, y - 1) || !in(x, y + 1);
                std::uint8_t* o = m_outline.rgba.data() + (static_cast<std::size_t>(y) * n + x) * 4;
                if (here && open) { o[0] = o[1] = o[2] = 255; o[3] = 230; } else if (!here && beside_) { o[0] = o[1] = o[2] = 0; o[3] = 150; }
            }
    }
    const float side = static_cast<float>(n) / f;
    m_c->drawImage(m_outline.rgba.data(), n, n, n * 4, {mx - side / 2, my - side / 2, side, side});
    return true;
}

}  // namespace foto

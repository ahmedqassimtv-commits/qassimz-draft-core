// FilmDraft Pro 2027 - a graphic by its layers: words, shapes and pictures one over the other, what each looks like, the
// styles that several titles share, and the list of fonts.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"
#include "qd/text/Spans.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
const Json* paramOf(const Json& node, const std::string& key) {
    for (const auto& p : node.at("params").asArray())
        if (p.at("key").asString() == key) return &p;
    return nullptr;
}
Json resting(Json v) {  // a setting as a graph writes it
    Json o = Json::object();
    o["value"] = std::move(v);
    return o;
}
Json pairOf(double x, double y) {
    Json a = Json::array();
    a.push(x), a.push(y);
    return a;
}
std::string lower(std::string v) {
    std::ranges::transform(v, v.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return v;
}
// What a style is: how the words look, and not what they say or where they stand.
constexpr const char* kStyled[] = {"font", "weight", "size", "tracking", "tab", "tsume", "line_spacing", "italic", "faux_bold", "caps", "script", "underline", "strikethrough", "baseline",
                                   "fill_type", "fill", "fill_2", "fill_angle", "stroke_width", "stroke", "stroke_position", "stroke_2_width", "stroke_2", "shadow", "shadow_offset", "shadow_blur",
                                   "background_opacity", "background", "background_size", "background_radius"};
MenuItem rowNamed(std::string label, std::string command, bool on = false) {
    MenuItem it;
    it.label = std::move(label);
    it.command = std::move(command);
    it.checked = on;
    return it;
}
}  // namespace

// The layers of a graphic from the lowest to the highest, as its graph holds them. A graph that is no plain chain has none.
std::vector<Json> Editor::layersOf(qd_id clip) const {
    std::vector<Json> out;
    const auto g = Json::parse(qd_clip_generator_json(m_project, m_seq, clip));
    if (!g || !g.value().at("nodes").isArray()) return out;
    const auto same = [](const Json& a, const Json& b) { return a.asU64(0) == b.asU64(0); };
    Json at = g.value().at("output");
    for (std::size_t guard = 0; guard <= g.value().at("nodes").size(); ++guard) {
        const auto& nodes = g.value().at("nodes").asArray();
        const auto n = std::ranges::find_if(nodes, [&](const Json& x) { return same(x.at("id"), at); });
        if (n == nodes.end()) break;
        out.push_back(*n);
        const auto& wires = g.value().at("connections").asArray();
        const auto w = std::ranges::find_if(wires, [&](const Json& x) { return same(x.at("to"), at) && x.at("input").asInt(0) == 0; });
        if (w == wires.end()) break;
        at = w->at("from");
    }
    if (out.size() != g.value().at("nodes").size()) return {};
    std::ranges::reverse(out);
    return out;
}

bool Editor::setLayers(qd_id clip, const std::vector<Json>& layers) {
    if (layers.empty()) return false;
    Json g = Json::object(), nodes = Json::array(), wires = Json::array();
    for (std::size_t i = 0; i < layers.size(); ++i) {
        nodes.push(layers[i]);
        if (!i) continue;
        Json w = Json::object();
        w["from"] = layers[i - 1].at("id"), w["to"] = layers[i].at("id"), w["input"] = 0;
        wires.push(std::move(w));
    }
    g["nodes"] = std::move(nodes);
    g["connections"] = std::move(wires);
    g["output"] = layers.back().at("id");
    if (qd_clip_set_generator(m_project, m_seq, clip, g.dump(0).c_str()) != 1) return say(qd_last_error()), false;
    edited();
    return true;
}

Json Editor::newLayer(const std::string& kind) const {
    const auto [w, h] = sequenceSize();
    Json n = Json::object(), p = Json::object();
    static std::uint64_t made = 0;
    n["id"] = std::to_string(std::uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) + ++made);
    p["position"] = resting(pairOf(w / 2.0, h / 2.0));
    if (kind == "Text" || kind == "Vertical Text") {
        n["type"] = "fx.generate.text";
        p["text"] = "Title";
        const double size = std::atof(prefString("Graphics", "Default size", "54").c_str());
        p["size"] = resting((size > 0 ? size : 54) * h / 1080.0);
        p["font"] = "Barlow";
        p["weight"] = resting(3.0);
        p["max_width"] = resting(w * 0.8);
        if (kind == "Vertical Text") p["vertical"] = resting(1.0);
    } else {
        n["type"] = "shape.draw";
        const double side = h / 3.0;
        p["size"] = resting(kind == "Rectangle" ? pairOf(side * 16 / 9, side) : pairOf(side, side));
        p["kind"] = resting(kind == "Ellipse" ? 1.0 : kind == "Polygon" ? 2.0 : kind == "Star" ? 3.0 : 0.0);
    }
    n["name"] = kind;
    n["params"] = std::move(p);
    return n;
}

// Over the layers of the chosen graphic, or a graphic of its own at the playhead.
void Editor::addLayer(const std::string& kind) {
    if (!m_project || !m_seq) return;
    if (kind != "From File") return (void)putLayer(newLayer(kind), kind);
    const auto files = m_host.openFiles("From File", {{"Images", "*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.webp;*.bmp;*.tga;*.psd"}}, false);
    if (files.empty()) return;
    startSandbox();  // a picture from anywhere is looked at by the isolated checker before it is read here
    const std::string file = files.front();
    const auto size = std::make_shared<std::pair<int, int>>();
    runWork("From File", kind, [this, file, size](const std::function<void(double)>&) -> std::string {
        if (m_sandboxStart.joinable()) m_sandboxStart.join();
        qd_sandbox_frame f{};
        if (const int v = qd_sandbox_first_frame(file.c_str(), &f); v != QD_SANDBOX_OK && v != QD_SANDBOX_UNSUPPORTED && v != QD_SANDBOX_UNAVAILABLE) return f.reason ? f.reason : "The file was refused";
        qd_media_info info{};
        if (qd_media_probe(file.c_str(), &info) != 1 || info.width < 1 || info.height < 1) return qd_last_error();
        *size = {info.width, info.height};
        return {};
    }, [this, file, size](const std::string& why) {
        if (!why.empty()) return (void)m_host.ask("From File", why, 1);
        const auto [w, h] = sequenceSize();
        const double k = std::min({1.0, w * 0.6 / size->first, h * 0.6 / size->second});
        Json made = newLayer("Rectangle");
        const std::size_t slash = file.find_last_of("/\\");
        made["name"] = slash == std::string::npos ? file : file.substr(slash + 1);
        made["params"]["picture"] = file;
        made["params"]["size"] = resting(pairOf(size->first * k, size->second * k));
        putLayer(made, made.at("name").asString());
    });
}

// ---------------------------------------------------------------- the Type, shape and Pen tools on the program's picture
bool Editor::drawsOnPicture() const { return m_tool == "type" || m_tool == "type-vertical" || m_tool == "pen" || m_tool.starts_with("shape-"); }

void Editor::paintDrawTools(const Rect& seen) {
    if (!m_seq) m_drawPath.clear();
    if (!drawsOnPicture() || !m_seq || m_picture.w < 40 || m_exporting) return;
    const float k = m_picture.w / float(std::max(1, m_seqW));
    const auto toFrame = [this, k](float x, float y) { return std::array<double, 2>{(x - m_picture.x) / k, (y - m_picture.y) / k}; };
    const auto toScreen = [this, k](double x, double y) { return Canvas::Point{m_picture.x + float(x) * k, m_picture.y + float(y) * k}; };
    auto& h = hit(seen, "pgm:draw", m_tool.starts_with("type") ? Cursor::IBeam : Cursor::Cross);
    if (m_tool == "pen") {
        h.down = [this, toFrame, toScreen](const Mouse& m) {
            auto at = toFrame(m.x, m.y);
            if (!m_drawPath.empty()) {
                const auto f = toScreen(m_drawPath[0][0], m_drawPath[0][1]);
                if (m_drawPath.size() > 2 && std::hypot(f.x - m.x, f.y - m.y) < 9) return finishPath();
                if (m.mods & ModShift) {  // by steps of 45 degrees from the last point
                    const double dx = at[0] - m_drawPath.back()[0], dy = at[1] - m_drawPath.back()[1], r = std::hypot(dx, dy), a = std::round(std::atan2(dy, dx) / 0.785398163) * 0.785398163;
                    at = {m_drawPath.back()[0] + std::cos(a) * r, m_drawPath.back()[1] + std::sin(a) * r};
                }
            }
            m_drawPath.push_back({at[0], at[1], 0, 0, 0, 0});
            startDrag([this, toFrame, at](const Mouse& now) {  // pulled while pressed: a curve
                const auto to = toFrame(now.x, now.y);
                auto& p = m_drawPath.back();
                p[2] = at[0] - to[0], p[3] = at[1] - to[1], p[4] = to[0] - at[0], p[5] = to[1] - at[1];
            }, nullptr, Cursor::Cross);
        };
        h.dbl = [this](const Mouse&) { finishPath(); };
        std::vector<Canvas::Point> line;
        for (std::size_t i = 0; i + 1 < m_drawPath.size(); ++i) {
            const auto &a = m_drawPath[i], &z = m_drawPath[i + 1];
            for (int s = 0; s <= 24; ++s) {
                const double t = s / 24.0, u = 1 - t, b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
                line.push_back(toScreen(b0 * a[0] + b1 * (a[0] + a[4]) + b2 * (z[0] + z[2]) + b3 * z[0], b0 * a[1] + b1 * (a[1] + a[5]) + b2 * (z[1] + z[3]) + b3 * z[1]));
            }
        }
        if (!m_drawPath.empty() && m_mouseIn && m_mouse.x >= seen.x && m_mouse.x < seen.right() && m_mouse.y >= seen.y && m_mouse.y < seen.bottom()) line.push_back(line.empty() ? toScreen(m_drawPath[0][0], m_drawPath[0][1]) : line.back()), line.push_back({m_mouse.x, m_mouse.y});
        m_c->pushClip(seen);
        if (line.size() > 1) m_c->polyline(line, 3, rgba(0x000000A0)), m_c->polyline(line, 1.5f, T(C::accent));
        for (std::size_t i = 0; i < m_drawPath.size(); ++i) {
            const auto p = toScreen(m_drawPath[i][0], m_drawPath[i][1]);
            m_c->fillRoundRect({p.x - 5, p.y - 5, 10, 10}, 2, rgba(0x000000A0));
            m_c->fillRoundRect({p.x - 4, p.y - 4, 8, 8}, 1, i ? C::white : T(C::accent));
        }
        m_c->popClip();
        return;
    }
    h.down = [this, toFrame](const Mouse& m) {
        m_drawBox = {m, m};
        startDrag([this](const Mouse& now) { m_drawBox->second = now; }, [this, toFrame](const Mouse&) {
            const auto [a, z] = *m_drawBox;
            m_drawBox.reset();
            auto p = toFrame(a.x, a.y), q = toFrame(z.x, z.y);
            const bool pressed = std::hypot(z.x - a.x, z.y - a.y) < 6;
            if (!pressed && (z.mods & ModShift) && m_tool.starts_with("shape-")) {
                const double side = std::max(std::fabs(q[0] - p[0]), std::fabs(q[1] - p[1]));
                q = {p[0] + (q[0] < p[0] ? -side : side), p[1] + (q[1] < p[1] ? -side : side)};
            }
            const bool words = m_tool.starts_with("type");
            const std::string kind = m_tool == "type" ? "Text" : m_tool == "type-vertical" ? "Vertical Text" : m_tool == "shape-ellipse" ? "Ellipse" : m_tool == "shape-polygon" ? "Polygon" : "Rectangle";
            Json made = newLayer(kind);
            if (words) made["params"]["text"] = "";  // it is written there, from its first letter
            if (pressed) made["params"]["position"] = resting(pairOf(p[0], p[1]));
            else {
                made["params"]["position"] = resting(pairOf((p[0] + q[0]) / 2, (p[1] + q[1]) / 2));
                if (words) made["params"]["max_width"] = resting(std::max(20.0, std::fabs(q[0] - p[0])));
                else made["params"]["size"] = resting(pairOf(std::max(2.0, std::fabs(q[0] - p[0])), std::max(2.0, std::fabs(q[1] - p[1]))));
            }
            const qd_id clip = putLayer(made, kind);
            m_tool = "select";
            if (!words || !clip) return;
            m_layerInHand = true;
            const bool alone = layersOf(clip).size() == 1;
            beginWords(clip, m_layer, true);
            if (m_writing) m_writing->alone = alone;
        }, Cursor::Cross);
    };
    if (!m_drawBox) return;
    const Mouse &a = m_drawBox->first, &z = m_drawBox->second;
    Rect r{std::min(a.x, z.x), std::min(a.y, z.y), std::fabs(z.x - a.x), std::fabs(z.y - a.y)};
    if ((z.mods & ModShift) && m_tool.starts_with("shape-")) {
        const float side = std::max(r.w, r.h);
        r = {z.x < a.x ? a.x - side : a.x, z.y < a.y ? a.y - side : a.y, side, side};
    }
    m_c->strokeRoundRect({r.x + 1, r.y + 1, r.w, r.h}, 0, 1, rgba(0x000000A0));
    m_c->strokeRoundRect(r, m_tool == "shape-ellipse" ? std::min(r.w, r.h) / 2 : 0, 1.5f, T(C::accent));
}

// What the pen drew becomes a shape, its outline kept from its middle.
void Editor::finishPath() {
    if (m_drawPath.size() < 3) return m_drawPath.clear();
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (const auto& p : m_drawPath) x0 = std::min(x0, p[0]), y0 = std::min(y0, p[1]), x1 = std::max(x1, p[0]), y1 = std::max(y1, p[1]);
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    std::string path;
    for (const auto& p : m_drawPath) {
        char s[160];
        std::snprintf(s, sizeof s, "%s%.2f,%.2f,%.2f,%.2f,%.2f,%.2f", path.empty() ? "" : ";", p[0] - cx, p[1] - cy, p[2], p[3], p[4], p[5]);
        path += s;
    }
    m_drawPath.clear();
    Json made = newLayer("Path");
    made["params"]["kind"] = resting(4.0);
    made["params"]["position"] = resting(pairOf(cx, cy));
    made["params"]["size"] = resting(pairOf(std::max(2.0, x1 - x0), std::max(2.0, y1 - y0)));
    made["params"]["path"] = path;
    putLayer(made, "Path");
    m_tool = "select";
}

// A layer that is made goes over those of the graphic that is chosen, or into a graphic of its own at the playhead.
qd_id Editor::putLayer(const Json& made, const std::string& kind) {
    if (m_selected.size() == 1)
        if (const auto c = std::ranges::find(m_clips, *m_selected.begin(), &ClipView::id); c != m_clips.end() && c->kind == "generator")
            if (auto layers = layersOf(c->id); !layers.empty()) {
                layers.push_back(made);
                m_layer = std::strtoull(made.at("id").asString().c_str(), nullptr, 10);
    m_layerInHand = true;
                setLayers(c->id, layers);
                return c->id;
            }
    qd_id track = 0;
    const double length = std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
    for (std::size_t i = 0; i < m_tracks.size(); ++i) {  // the first free one over all that is seen there
        if (!m_tracks[i].video) continue;
        const bool taken = std::ranges::any_of(m_clips, [&](const ClipView& c) { return c.track == i && c.start < m_position + length && c.start + c.duration > m_position; });
        if (taken) track = 0;
        else if (!track && !m_tracks[i].locked) track = m_tracks[i].id;
    }
    const Step step(*this);
    if (!track) track = addTrack(m_seq, true);
    Json g = Json::object();
    g["nodes"] = Json::array();
    g["nodes"].push(made);
    g["connections"] = Json::array();
    g["output"] = made.at("id");
    const qd_id clip = track ? qd_clip_add_generator(m_project, m_seq, track, g.dump(0).c_str(), m_position, length, kind.c_str()) : 0;
    if (!clip) return m_host.ask("Graphics", std::string("The layer was not added:\n") + qd_last_error(), 1), qd_id(0);
    m_layer = std::strtoull(made.at("id").asString().c_str(), nullptr, 10);
    m_layerInHand = true;
    m_selected = {clip};
    edited();
    return clip;
}

int Editor::layerAt(const std::vector<Json>& layers) const {
    for (std::size_t i = 0; i < layers.size(); ++i)
        if (const Json& id = layers[i].at("id"); (id.isString() ? std::strtoull(id.asString().c_str(), nullptr, 10) : id.asU64(0)) == m_layer) return int(i);
    return -1;
}

void Editor::selectGraphic(const std::string& which) {
    if (which == "up" || which == "down") {
        const auto layers = layersOf(*m_selected.begin());
        if (layers.empty()) return;
        const int n = int(layers.size()), at = std::max(0, layerAt(layers));
        const Json& id = layers[std::size_t((at + (which == "up" ? 1 : n - 1)) % n)].at("id");
        m_layer = id.isString() ? std::strtoull(id.asString().c_str(), nullptr, 10) : id.asU64(0), m_layerInHand = true;
        return;
    }
    std::vector<const ClipView*> all;
    for (const ClipView& c : m_clips)
        if (c.kind == "generator") all.push_back(&c);
    if (all.empty()) return;
    std::ranges::stable_sort(all, {}, [](const ClipView* c) { return c->start; });
    const auto now = std::ranges::find_if(all, [this](const ClipView* c) { return m_selected.count(c->id) != 0; });
    const int n = int(all.size()), at = now == all.end() ? (which == "next" ? -1 : 0) : int(now - all.begin());
    const ClipView to = *all[std::size_t(((at + (which == "next" ? 1 : -1)) % n + n) % n)];
    m_selected = {to.id};
    if (m_position < to.start || m_position >= to.start + to.duration) seek(to.start);
    reloadClip();
}

// ---------------------------------------------------------------- styles that titles share
Json Editor::textStyles() const {
    if (const std::string key = prefKey("Text styles", "all"); m_prefs.contains(key))
        if (auto j = Json::parse(m_prefs.at(key).asString()); j && j.value().isObject()) return j.value();
    return Json::object();
}

Json Editor::styleOf(const Json& node) const {
    Json s = Json::object();
    for (const char* key : kStyled)
        if (const Json* p = paramOf(node, key)) s[key] = p->at("value");
    return s;
}

// Everywhere in the project a title follows `name`, it takes its look again. Returns how many did.
int Editor::followStyle(const std::string& name) {
    const Json look = textStyles().at(name);
    if (!look.isObject()) return 0;
    int n = 0;
    const Step step(*this);
    for (const SequenceView& s : m_sequences) {
        const auto r = Json::parse(qd_bridge_call(m_project, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(s.id) + "\"}}").c_str(), "project.read"));
        if (!r) continue;
        for (const Json& t : r.value().at("result").at("videoTracks").asArray())
            for (const Json& c : t.at("clips").asArray()) {
                if (c.at("kind").asString() != "generator") continue;
                const qd_id clip = std::strtoull(c.at("id").asString().c_str(), nullptr, 10);
                const auto g = Json::parse(qd_clip_generator_json(m_project, s.id, clip));
                if (!g) continue;
                Json now = g.value();
                bool changed = false;
                for (Json& node : now["nodes"].asArray()) {
                    if (node.at("params").at("style").isString() == false || node.at("params").at("style").asString() != name) continue;
                    for (const auto& [key, v] : look.asObject()) node["params"][key] = v.isString() ? v : resting(v);
                    changed = true;
                }
                if (changed && qd_clip_set_generator(m_project, s.id, clip, now.dump(0).c_str()) == 1) ++n;
            }
    }
    return n;
}

void Editor::styleMenu(qd_id clip, const Json& node, float x, float y) {
    const std::string now = paramOf(node, "style") ? paramOf(node, "style")->at("value").asString() : "";
    const qd_id nid = std::strtoull(node.at("id").asString().c_str(), nullptr, 10);
    const Json all = textStyles();
    std::vector<MenuItem> items{rowNamed("None", "none", now.empty())};
    for (const auto& [name, look] : all.asObject()) items.push_back(rowNamed(name, "use:" + name, name == now));
    MenuItem line;
    line.separator = true;
    items.push_back(line);
    items.push_back(rowNamed("Create Style…", "create"));
    if (!now.empty()) items.push_back(rowNamed("Redefine Style", "redefine")), items.push_back(rowNamed("Clear Changes", "use:" + now));
    if (all.size() > 0) {
        MenuItem gone = rowNamed("Delete Style", "");
        gone.submenu = true;
        for (const auto& [name, look] : all.asObject()) gone.items.push_back(rowNamed(name, "gone:" + name));
        items.push_back(gone);
    }
    const auto keep = [this](const Json& styles) {
        m_prefs[prefKey("Text styles", "all")] = styles.dump(0);
        savePrefs();
    };
    const std::string pick = menu(items, x, y);
    if (pick == "none") {
        qd_effect_set_string(m_project, m_seq, clip, nid, "style", "");
        edited();
    } else if (pick.starts_with("use:")) {
        const std::string name = pick.substr(4);
        auto layers = layersOf(clip);
        for (Json& l : layers)
            if (std::strtoull(l.at("id").asString().c_str(), nullptr, 10) == nid || l.at("id").asU64(0) == nid) {
                for (const auto& [key, v] : all.at(name).asObject()) l["params"][key] = v.isString() ? v : resting(v);
                l["params"]["style"] = name;
            }
        setLayers(clip, layers);
    } else if (pick == "create") {
        askText("Create Style", "Style " + std::to_string(all.size() + 1), [this, clip, nid, all, keep, look = styleOf(node)](const std::string& name) {
            if (name.empty()) return;
            Json styles = all;
            styles[name] = look;
            keep(styles);
            qd_effect_set_string(m_project, m_seq, clip, nid, "style", name.c_str());
            edited();
        });
    } else if (pick == "redefine") {
        Json styles = all;
        styles[now] = styleOf(node);
        keep(styles);
        const int n = followStyle(now);
        edited();
        say(std::to_string(n) + " " + shownText(n == 1 ? "title follows this style" : "titles follow this style"));
    } else if (pick.starts_with("gone:")) {
        Json styles = Json::object();
        for (const auto& [name, look] : all.asObject())
            if (name != pick.substr(5)) styles[name] = look;
        keep(styles);
    }
    m_host.invalidate();
}

// ---------------------------------------------------------------- the fonts, by name and by star
const std::vector<std::string>& Editor::fontNames() {
    if (m_fontNames.empty())
        if (const auto j = Json::parse(qd_fonts_json()); j && j.value().isArray())
            for (const Json& f : j.value().asArray()) m_fontNames.push_back(f.isString() ? f.asString() : f.at("family").asString());
    return m_fontNames;
}

void Editor::openFontList(const std::string& now, std::function<void(const std::string&)> done) {
    (void)fontNames();
    Dialog d;
    d.kind = "font-list";
    d.w = 420;
    d.h = 480;
    d.text["search"] = "";
    d.text["now"] = now;
    d.onText = std::move(done);
    m_dialog = d;
    m_presetScroll = std::max(0.f, float(std::ranges::find(m_fontNames, now) - m_fontNames.begin()) * 28 - 120);
    m_host.invalidate();
}

void Editor::paintFontList(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Fonts");
    textField("dlg:search", {card.x + 16, card.y + 52, card.w - 180, 24}, d.text["search"], "Search");
    checkBox("dlg:stars", card.right() - 150, card.y + 58, d.flag["stars"], "Only favorites");
    std::vector<const std::string*> shown;
    const std::string words = lower(d.text["search"]);
    for (const std::string& f : m_fontNames)
        if ((words.empty() || lower(f).find(words) != std::string::npos) && (!d.flag["stars"] || prefBool("Fonts", "star:" + f, false))) shown.push_back(&f);
    const Rect list{card.x + 16, card.y + 88, card.w - 32, card.h - 88 - 52};
    m_c->fillRoundRect(list, 4, T(C::field));
    m_presetScroll = std::clamp(m_presetScroll, 0.f, std::max(0.f, float(shown.size()) * 28 - list.h));
    hit(list, "fl:list").wheel = [this](float n, unsigned) { m_presetScroll -= n * 56; };
    m_c->pushClip(list);
    const std::size_t first = m_nextHits.size();
    const auto take = [this](const std::string& f) {
        const auto done = m_dialog->onText;
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        if (done) done(f);
    };
    for (std::size_t i = std::size_t(m_presetScroll / 28); i < shown.size(); ++i) {
        const Rect line{list.x, list.y + float(i) * 28 - m_presetScroll, list.w, 28};
        if (line.y > list.bottom()) break;
        const std::string& f = *shown[i];
        const std::string id = "fl:font:" + f;
        if (f == d.text["now"]) m_c->fillRect(line, T(C::controlRaised));
        else hoverGround(id, line, 0, C::hoverFill);
        ownText(f, {line.x + 38, line.y + 7, line.w - 48, 15}, 12.5f, C::textStrong);
        auto& h = hit(line, id, Cursor::Hand);
        h.down = [take, f](const Mouse&) { take(f); };
        h.wheel = [this](float n, unsigned) { m_presetScroll -= n * 56; };
        const bool on = prefBool("Fonts", "star:" + f, false);
        icon(on ? "star-filled" : "star", {line.x + 12, line.y + 6, 16, 16}, on ? C::accent : C::textFaint);
        hit({line.x + 6, line.y + 2, 26, 24}, "fl:star:" + f, Cursor::Hand).down = [this, f, on](const Mouse&) {
            m_prefs[prefKey("Fonts", "star:" + f)] = !on;
            savePrefs();
        };
    }
    m_c->popClip();
    clipHits(first, list);
    if (shown.empty()) text("Nothing matches", {list.x, list.y + 40, list.w, 14}, 12, C::textOff, 400, 1);
    d.primary = [this, take, only = shown.size() == 1 ? *shown.front() : std::string()] { only.empty() ? (void)m_dialog.reset() : take(only); };
    const float cw = buttonWidth("Cancel", 59, 700);
    dialogButton("dlg:cancel", {card.right() - 16 - cw, card.bottom() - 37, cw, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
}

// ---------------------------------------------------------------- the layers in the panel
// From `top` down, as wide as `b`; returns where it ends.
float Editor::paintLayers(const Rect& b, float top, qd_id clip) {
    const auto layers = layersOf(clip);
    if (layers.empty()) return top;
    const auto idOf = [](const Json& l) { return l.at("id").isString() ? std::strtoull(l.at("id").asString().c_str(), nullptr, 10) : l.at("id").asU64(0); };
    if (std::ranges::none_of(layers, [&](const Json& l) { return idOf(l) == m_layer; })) m_layer = idOf(layers.back());
    const float left = b.x + 14, right = b.right() - 14, vx = b.x + std::round(std::clamp(b.w * 0.42f, 104.f, 160.f)), v2 = vx + 78;
    float y = top;
    const auto rule = [&] {
        m_c->fillRect({left, y, right - left, 1}, T(C::barBorder));
        y += 1;
    };
    const auto head = [&](const char* title) {
        rule();
        text(title, {left, y + 13, right - left - 40, 15}, 12.5f, C::textStrong, 600);
        y += 40;
    };
    head("Layers");
    const Rect plus{right - S::control, y - 36, S::control, S::control};
    iconButton("gl:new", "plus", plus, 16, C::text, [this, plus] {
        std::vector<MenuItem> items;
        for (const char* k : {"Text", "Vertical Text", "Rectangle", "Ellipse", "Polygon", "Star"}) items.push_back(rowNamed(k, k));
        items.push_back(rowNamed("From File…", "From File"));
        if (const std::string k = menu(items, plus.x, plus.bottom() + 2); !k.empty()) addLayer(k);
    });
    m_nextHits.back().tip = shownText("New Layer");
    constexpr float kRow = 28;
    const float listTop = y;
    for (std::size_t r = 0; r < layers.size(); ++r) {
        const std::size_t i = layers.size() - 1 - r;  // the highest first
        const Json& l = layers[i];
        const qd_id lid = idOf(l);
        const std::string id = "gl:layer:" + std::to_string(lid);
        const Rect line{left, y, right - left, kRow - 2};
        if (lid == m_layer) m_c->fillRoundRect(line, 4, T(C::controlRaised));
        else hoverGround(id, line, 4, C::hoverFill);
        const bool words = l.at("type").asString() == "fx.generate.text", on = l.at("enabled").asBool(true);
        std::string name = words && l.at("params").at("text").isString() ? l.at("params").at("text").asString() : l.at("name").isString() ? l.at("name").asString() : "";
        if (name.empty()) name = words ? "Text" : "Shape";
        std::ranges::replace(name, '\n', ' ');
        icon(words ? "text" : "rect", {line.x + 34, line.y + 6, 14, 14}, on ? C::text : C::textOff);
        ownText(name, {line.x + 56, line.y + 6, line.w - 66, 14}, 12, on ? C::textStrong : C::textOff);
        auto& h = hit(line, id, Cursor::Hand);
        h.down = [this, lid, i, clip, layers, listTop, count = layers.size()](const Mouse& m) {
            m_layer = lid, m_layerInHand = true;
            const float y0 = m.y;
            startDrag([](const Mouse&) {}, [this, clip, layers, listTop, i, count, y0](const Mouse& mm) {
                if (std::fabs(mm.y - y0) < 10) return;
                const int at = std::clamp(int((mm.y - listTop) / kRow), 0, int(count) - 1);
                const std::size_t to = count - 1 - std::size_t(at);
                if (to == i) return;
                auto all = layers;
                const Json moved = all[i];
                all.erase(all.begin() + std::ptrdiff_t(i));
                all.insert(all.begin() + std::ptrdiff_t(to), moved);
                setLayers(clip, all);
            }, Cursor::Hand);
        };
        h.right = [this, clip, layers, i, lid](const Mouse& m) {
            m_layer = lid, m_layerInHand = true;
            std::vector<MenuItem> items{rowNamed("Duplicate", "copy"), rowNamed("Delete", "gone"), rowNamed("Bring Forward", "up"), rowNamed("Send Backward", "down"), rowNamed("Rename…", "name")};
            items[1].enabled = layers.size() > 1;
            items[2].enabled = i + 1 < layers.size();
            items[3].enabled = i > 0;
            const std::string pick = menu(items, m.x, m.y);
            auto all = layers;
            if (pick == "copy") {
                Json twin = all[i];
                twin["id"] = newLayer("Rectangle").at("id");
                all.insert(all.begin() + std::ptrdiff_t(i) + 1, twin);
            } else if (pick == "gone") all.erase(all.begin() + std::ptrdiff_t(i));
            else if (pick == "up") std::swap(all[i], all[i + 1]);
            else if (pick == "down") std::swap(all[i], all[i - 1]);
            else if (pick == "name") {
                return askText("Rename", all[i].at("name").asString(), [this, clip, all, i](const std::string& n) mutable {
                    all[i]["name"] = n;
                    setLayers(clip, all);
                });
            } else return;
            setLayers(clip, all);
        };
        icon(on ? "eye" : "eye-off", {line.x + 8, line.y + 5, 16, 16}, on ? C::text : C::textOff);
        hit({line.x + 3, line.y, 26, line.h}, "gl:eye:" + std::to_string(lid), Cursor::Hand).down = [this, clip, layers, i, on](const Mouse&) {
            auto all = layers;
            all[i]["enabled"] = !on;
            setLayers(clip, all);
        };
        y += kRow;
    }
    y += 10;

    // The chosen layer, with its values as they are at the playhead.
    const Json* node = nullptr;
    for (const Json& n : m_clipInfo.at("generator").asArray())
        if (idOf(n) == m_layer) node = &n;
    if (!node) return y;
    const Json& nd = *node;
    const qd_id nid = m_layer;
    // While words are written on the picture and some of them are chosen, what can be theirs alone is shown and set for them.
    const auto part = chosenLetters(nid);
    const std::string looks = paramOf(nd, "looks") ? paramOf(nd, "looks")->at("value").asString() : "";
    const auto own = [](std::string_view key) { return key == "size" || key == "weight" || key == "italic" || key == "baseline" || key == "fill" || key == "font" || key == "underline" || key == "strikethrough"; };
    const auto theirs = [&](const char* key) { return part && own(key) ? qd::text::lookAt(looks, part->first, key) : Json(); };
    // True when that was all: the chosen words have it now. Else the whole text gets it, and no word keeps another.
    const auto toWords = [this, clip, nid, part, looks, own](const char* key, const Json& value) {
        if (!own(key) || (!part && looks.empty())) return false;
        const std::string now = part ? qd::text::lookSet(looks, part->first, part->second, key, value) : qd::text::lookSet(looks, 0, std::numeric_limits<std::size_t>::max() / 2, key, Json());
        if (now != looks) qd_effect_set_string(m_project, m_seq, clip, nid, "looks", now.c_str());
        if (part) heldChanged();
        return part.has_value();
    };
    const auto num = [&](const char* key, double rest = 0) {
        if (const Json t = theirs(key); t.isNumber()) return t.asNumber();
        const Json* p = paramOf(nd, key);
        return p && p->at("value").isNumber() ? p->at("value").asNumber() : rest;
    };
    const auto put = [this, clip, nid, toWords](const char* key, std::vector<double> v) {
        Json value = Json::array();
        for (const double x : v) value.push(x);
        const Step one(*this);
        if (toWords(key, v.size() == 1 ? Json(v[0]) : value)) return;
        qd_effect_set(m_project, m_seq, clip, nid, key, v.data(), int(v.size()), -1);
        m_dirty = true;
        reloadClip();
        if (m_pb) qd_playback_refresh(m_pb);
        m_host.invalidate();
    };
    const auto name = [&](const char* what) { text(what, {left, y - 7, vx - left - 8, 14}, 12, C::textMuted); };
    const auto number = [&](const char* what, const char* key, const char* unit, double lo, double hi, double per, double times = 1) {
        name(what);
        numberCell(std::string("gl:") + key, vx, y, num(key) * times, unit, lo, hi, per, [put, key, times](double v) { put(key, {v / times}); });
        y += 28;
    };
    const auto two = [&](const char* what, const char* key, double lo, double hi) {
        const Json* p = paramOf(nd, key);
        if (!p || !p->at("value").isArray() || p->at("value").size() < 2) return;
        const double x = p->at("value").asArray()[0].asNumber(), z = p->at("value").asArray()[1].asNumber();
        name(what);
        numberCell(std::string("gl:") + key + ":x", vx, y, x, "", lo, hi, 1, [put, key, z](double v) { put(key, {v, z}); });
        numberCell(std::string("gl:") + key + ":y", v2, y, z, "", lo, hi, 1, [put, key, x](double v) { put(key, {x, v}); });
        y += 28;
    };
    const auto choose = [&](const char* what, const char* key) {
        const Json* p = paramOf(nd, key);
        if (!p) return;
        std::vector<std::string> options;
        for (const Json& c : p->at("choices").asArray()) options.push_back(c.asString());
        name(what);
        int now = int(num(key));
        choiceField(std::string("gl:") + key, {vx, y - 12, right - vx, 24}, options, now, [this, put, key](int i) {
            put(key, {double(i)});
            edited();
        });
        y += 30;
    };
    const auto swatch = [&](const char* key, float x) {
        const Json* p = paramOf(nd, key);
        if (!p || !p->at("value").isArray() || p->at("value").size() < 4) return;
        const Json other = theirs(key);
        const auto& v = (other.isArray() && other.size() > 3 ? other : p->at("value")).asArray();
        const std::array<double, 3> seen{codeOf(v[0].asNumber()), codeOf(v[1].asNumber()), codeOf(v[2].asNumber())};
        const auto part = [&](std::size_t i) { return std::uint32_t(std::lround(std::clamp(seen[i], 0.0, 1.0) * 255)); };
        const std::string id = std::string("gl:colour:") + key;
        const Rect r{x, y - 8, 36, 16};
        m_c->fillRoundRect(r, 3, rgb(part(0) << 16 | part(1) << 8 | part(2)));
        m_c->strokeRoundRect(r, 3, 1, T(lit(id, C::text, C::pillRing)));
        hit(r, id, Cursor::Hand).down = [this, seen, put, key, a = v[3].asNumber()](const Mouse&) {
            pickFrom(seen, [put, key, a](const std::array<double, 3>& c) { put(key, {lightOf(c[0]), lightOf(c[1]), lightOf(c[2]), a > 0 ? a : 1.0}); });
        };
    };
    const auto alpha = [&](const char* key) {
        const Json* p = paramOf(nd, key);
        return p && p->at("value").isArray() && p->at("value").size() == 4 ? p->at("value").asArray()[3].asNumber() : 0.0;
    };
    const auto withAlpha = [&](const char* key, double a) {
        const auto& v = paramOf(nd, key)->at("value").asArray();
        put(key, {v[0].asNumber(), v[1].asNumber(), v[2].asNumber(), a});
    };
    const auto tick = [&](const char* id, bool on, const char* what, std::function<void(bool)> done) {
        bool value = on;
        checkBox(std::string("gl:") + id, left, y - 8, value, what, true, [this, done](bool v) {
            done(v);
            edited();
        });
    };
    const bool words = nd.at("type").asString() == "fx.generate.text";
    if (!words && nd.at("type").asString() != "shape.draw") return y;  // a layer of an older kind: Effect Controls has it

    head("Align and Transform");
    {
        float x = left;
        for (const auto& [way, ic] : {std::pair{"Left", "align-left"}, std::pair{"Center Horizontally", "align-center"}, std::pair{"Right", "align-right"}, std::pair{"Top", "align-top"}, std::pair{"Center Vertically", "align-middle"},
                                      std::pair{"Bottom", "align-bottom"}}) {
            iconButton(std::string("gl:align:") + way, ic, {x, y - 14, S::control, S::control}, 16, C::text, [this, clip, nid, way = std::string(way)] { alignLayer(clip, nid, way); });
            m_nextHits.back().tip = shownText(way);
            x += S::control + 6;
        }
        y += 26;
    }
    two("Position", "position", -20000, 20000);
    if (!words) two("Size", "size", 0, 20000);
    else number("Scale", "scale", " %", 0, 1000, 0.5, 100);
    number("Rotation", "rotation", "\u00b0", -360, 360, 0.5);
    number("Opacity", "opacity", " %", 0, 100, 0.5, 100);

    if (paramOf(nd, "pin_to")) {  // Pin To: the edges that go along with another layer, or with the frame
        const auto said = [](const Json& l) {
            std::string s = l.at("params").at("text").isString() ? l.at("params").at("text").asString() : l.at("name").isString() ? l.at("name").asString() : "";
            std::ranges::replace(s, '\n', ' ');
            return s.empty() ? std::string(l.at("type").asString() == "fx.generate.text" ? "Text" : "Shape") : s;
        };
        const std::string to = paramOf(nd, "pin_to")->at("value").asString();
        const int edges = int(num("pin_edges"));
        std::vector<std::string> names{"None", "Video Frame"}, ids{"", "frame"};
        for (const Json& l : layers)
            if (idOf(l) != nid) names.push_back(said(l)), ids.push_back(std::to_string(idOf(l)));
        const auto at = std::ranges::find(ids, to);
        int picked = at == ids.end() ? 0 : int(at - ids.begin());
        name("Pin To");
        choiceField("gl:pin", {vx, y - 12, right - vx, 24}, names, picked, [this, clip, nid, ids, edges](int i) { pinLayer(clip, nid, ids[std::size_t(i)], edges ? edges : 15); });
        y += 30;
        if (!to.empty() && at != ids.end()) {
            name("Edges");
            float x = vx;
            for (const auto& [i, tip, ic] : {std::tuple{0, "Left", "align-left"}, std::tuple{1, "Top", "align-top"}, std::tuple{2, "Right", "align-right"}, std::tuple{3, "Bottom", "align-bottom"}}) {
                const bool on = edges & (1 << i);
                iconButton(std::string("gl:pin:") + tip, ic, {x, y - 14, S::control, S::control}, 16, on ? C::accent : C::textFaint, [this, clip, nid, to, now = edges ^ (1 << i)] { pinLayer(clip, nid, to, now); });
                m_nextHits.back().tip = shownText(tip);
                x += S::control + 6;
            }
            y += 30;
        }
    }

    if (words) {
        head("Text");
        name("Style");
        const std::string style = paramOf(nd, "style") ? paramOf(nd, "style")->at("value").asString() : "", font = paramOf(nd, "font") ? paramOf(nd, "font")->at("value").asString() : "";
        const auto field = [&](const std::string& id, const std::string& shown, std::function<void(const Rect&)> open) {
            const Rect r{vx, y - 12, right - vx, 24};
            m_c->fillRoundRect(r, 4, T(lit(id, C::controlRaised, C::control)));
            ownText(shown, {r.x + 9, r.y + 5, r.w - 28, 14}, 12, C::text);
            icon("chevron-down", {r.right() - 17, r.y + 8, 9, 9}, C::textMuted);
            hit(r, id, Cursor::Hand).down = [open, r](const Mouse&) { open(r); };
            y += 30;
        };
        field("gl:style", style.empty() ? shownText("None") : style, [this, clip, nd](const Rect& r) { styleMenu(clip, nd, r.x, r.bottom() + 2); });
        const std::string said = paramOf(nd, "text") ? paramOf(nd, "text")->at("value").asString() : "";
        name("Text");
        field("gl:text", said, [this, clip, nid, said](const Rect&) {
            askText("Edit Text", said, [this, clip, nid](const std::string& t) {
                qd_effect_set_string(m_project, m_seq, clip, nid, "text", t.c_str());
                edited();
            });
        });
        name("Font");
        const std::string face = theirs("font").isString() ? theirs("font").asString() : font;
        field("gl:font", face, [this, clip, nid, face, toWords](const Rect&) {
            openFontList(face, [this, clip, nid, toWords](const std::string& f) {
                const Step one(*this);
                if (toWords("font", Json(f))) return;
                qd_effect_set_string(m_project, m_seq, clip, nid, "font", f.c_str());
                edited();
            });
        });
        choose("Font Style", "weight");
        number("Font Size", "size", "", 4, 600, 0.5);
        {
            float x = left;
            const auto key = [&](const char* label, const char* tip, const char* what, double on, bool italic = false) {
                const bool is = std::fabs(num(what) - on) < 0.5;
                const Rect r{x, y - 13, 30, 26};
                const std::string id = std::string("gl:set:") + tip;
                m_c->fillRoundRect(r, 4, T(is ? Ink(C::accentSoft) : lit(id, C::controlRaised, C::control)));
                text(label, {r.x, r.y + 6, r.w, 15}, italic ? 13.f : 12.5f, is ? C::accent : C::text, 700, 1);
                auto& h = hit(r, id, Cursor::Hand);
                h.tip = shownText(tip);
                h.down = [this, put, what, on, is](const Mouse&) {
                    put(what, {is ? 0.0 : on});
                    edited();
                };
                x += 34;
                if (x + 30 > right) x = left, y += 30;
            };
            key("B", "Faux Bold", "faux_bold", 1);
            key("I", "Italic", "italic", 1, true);
            key("TT", "All Caps", "caps", 1);
            key("Tt", "Small Caps", "caps", 2);
            key("T\u00b9", "Superscript", "script", 1);
            key("T\u2081", "Subscript", "script", 2);
            key("U", "Underline", "underline", 1);
            key("S", "Strikethrough", "strikethrough", 1);
            y += x > left ? 34 : 4;
        }
        choose("Alignment", "align");
        choose("Vertical Alignment", "valign");
        choose("Direction", "direction");
        if (kernPlace() && m_writing->layer == nid) {  // between the two letters the caret stands between
            name("Kerning");
            numberCell("gl:kerning", vx, y, kernNow(), "", -1000, 10000, 2, [this](double v) { setKern(v); });
            y += 28;
        } else {
            text("Kerning", {left, y - 7, vx - left - 8, 14}, 12, C::textOff);
            text("0", {vx, y - 7, 40, 14}, 12, C::textOff);
            y += 28;
        }
        number("Tracking", "tracking", "", -20, 200, 0.2);
        number("Tab Width", "tab", "", 0, 2000, 1);
        number("Tsume", "tsume", " %", 0, 100, 0.5);
        number("Leading", "line_spacing", " %", 50, 400, 1, 100);
        number("Baseline Shift", "baseline", "", -500, 500, 0.5);
        number("Box Width", "max_width", "", 0, 8000, 2);
        tick("vertical", num("vertical") > 0.5, "Vertical Text", [put](bool on) { put("vertical", {on ? 1.0 : 0.0}); });
        y += 28;
    } else {
        head("Shape");
        choose("Shape", "kind");
        const int kind = int(num("kind"));
        if (kind == 0) number("Corner Radius", "radius", "", 0, 2000, 1);
        if (kind == 2 || kind == 3) number("Sides", "sides", "", 3, 60, 0.1);
        if (kind == 3) number("Inner Radius", "inner", " %", 1, 100, 0.5);
    }

    head("Appearance");
    tick("fill-on", alpha("fill") > 0, "Fill", [withAlpha, on = alpha("fill") > 0](bool) { withAlpha("fill", on ? 0 : 1); });
    swatch("fill", vx);
    if (num("fill_type") > 0.5) swatch("fill_2", vx + 44);
    y += 28;
    if (alpha("fill") > 0) {
        choose("Fill Type", "fill_type");
        if (num("fill_type") > 0.5 && num("fill_type") < 1.5) number("Gradient Angle", "fill_angle", "\u00b0", -360, 360, 0.5);
    }
    const double line = num("stroke_width");
    tick("stroke-on", line > 0, "Stroke", [put, line](bool) { put("stroke_width", {line > 0 ? 0.0 : 6.0}); });
    swatch("stroke", vx);
    y += 28;
    if (line > 0) {
        number("Stroke Width", "stroke_width", "", 0, 200, 0.2);
        choose("Stroke Position", "stroke_position");
    }
    if (words) {
        const double second = num("stroke_2_width");
        tick("stroke2-on", second > 0, "Second Stroke", [put, second](bool) { put("stroke_2_width", {second > 0 ? 0.0 : 6.0}); });
        swatch("stroke_2", vx);
        y += 28;
        if (second > 0) number("Stroke Width", "stroke_2_width", "", 0, 60, 0.2);
        const double plate = num("background_opacity");
        tick("background-on", plate > 0, "Background", [put, plate](bool) { put("background_opacity", {plate > 0 ? 0.0 : 75.0}); });
        swatch("background", vx);
        y += 28;
        if (plate > 0) {
            number("Opacity", "background_opacity", " %", 0, 100, 0.5);
            number("Size", "background_size", "", 0, 500, 0.5);
            number("Corner Radius", "background_radius", "", 0, 500, 0.5);
        }
    }
    const double dark = alpha("shadow");
    const Json* off = paramOf(nd, "shadow_offset");
    const double ox = off && off->at("value").size() == 2 ? off->at("value").asArray()[0].asNumber() : 0, oy = off && off->at("value").size() == 2 ? off->at("value").asArray()[1].asNumber() : 0;
    const bool cast = dark > 0 && (!words || ox != 0 || oy != 0 || num("shadow_blur") > 0);
    tick("shadow-on", cast, "Shadow", [put, withAlpha, cast, ox, oy](bool) {
        withAlpha("shadow", cast ? 0 : 0.6);
        if (!cast && ox == 0 && oy == 0) put("shadow_offset", {5, 5});
    });
    swatch("shadow", vx);
    y += 28;
    if (cast) {
        // Said as an angle and a distance, kept as the two they come to.
        const double far = std::hypot(ox, oy), angle = far > 0 ? std::atan2(oy, ox) * 180 / 3.14159265358979 : 45;
        const auto at = [put](double a, double d) { put("shadow_offset", {std::cos(a * 3.14159265358979 / 180) * d, std::sin(a * 3.14159265358979 / 180) * d}); };
        name("Opacity");
        numberCell("gl:shadow:opacity", vx, y, dark * 100, " %", 1, 100, 0.5, [withAlpha](double v) { withAlpha("shadow", v / 100); });
        y += 28;
        name("Angle");
        numberCell("gl:shadow:angle", vx, y, angle, "\u00b0", -360, 360, 0.5, [at, far](double v) { at(v, far); });
        y += 28;
        name("Distance");
        numberCell("gl:shadow:distance", vx, y, far, "", 0, 500, 0.2, [at, angle](double v) { at(angle, std::max(0.01, v)); });
        y += 28;
        number("Blur", "shadow_blur", "", 0, 200, 0.2);
    }
    tick("mask", num("mask") > 0.5, words ? "Mask with Text" : "Mask with Shape", [put](bool on) { put("mask", {on ? 1.0 : 0.0}); });
    if (!words && num("mask") > 0.5) {
        bool turned = num("invert") > 0.5;
        checkBox("gl:invert", vx + 10, y - 8, turned, "Invert", true, [this, put](bool on) {
            put("invert", {on ? 1.0 : 0.0});
            edited();
        });
    }
    y += 28;
    head("Responsive Design - Time");
    for (const bool first : {true, false}) {  // what is keyed in them keeps its time when the clip gets longer
        const double intro = m_clipInfo.at("intro").asNumber(0), outro = m_clipInfo.at("outro").asNumber(0);
        text(first ? "Intro Duration" : "Outro Duration", {left, y - 7, 130, 14}, 12, C::textMuted);
        valueCell(first ? "gl:intro" : "gl:outro", std::max(left + 134, right - 78), y, first ? intro : outro, " s", 0, 600, 0.02, true, [this, first, intro, outro](double v) {
            const qd_id clip = std::strtoull(m_clipInfo.at("id").asString().c_str(), nullptr, 10);
            if (qd_clip_set_responsive(m_project, m_seq, clip, first ? v : intro, first ? outro : v) == 1) edited();
        });
        y += 28;
    }
    if (words) {
        const bool roll = num("roll") > 0.5;
        tick("roll", roll, "Roll", [put](bool on) { put("roll", {on ? 1.0 : 0.0}); });
        y += 28;
        if (roll) {
            tick("roll-below", num("roll_from_below") > 0.5, "Start Offscreen", [put](bool on) { put("roll_from_below", {on ? 1.0 : 0.0}); });
            y += 26;
            tick("roll-past", num("roll_past_top") > 0.5, "End Offscreen", [put](bool on) { put("roll_past_top", {on ? 1.0 : 0.0}); });
            y += 28;
            for (const auto& [what, key] : {std::pair{"Preroll", "roll_wait"}, std::pair{"Postroll", "roll_rest"}, std::pair{"Ease In", "roll_ease_in"}, std::pair{"Ease Out", "roll_ease_out"}}) number(what, key, " s", 0, 60, 0.02);
        }
    }
    return y + 6;
}

// By what the layer draws, to the frame.
void Editor::pinLayer(qd_id clip, qd_id node, const std::string& to, int edges) {
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (c == m_clips.end()) return;
    const double at = std::clamp(m_position, c->start, c->start + c->duration - 0.5 / std::max(1.0, m_fps));
    double before[4]{}, after[4]{};
    const bool drawn = qd_effect_box(m_project, m_seq, clip, node, at, before) == 1;
    const auto [w, h] = sequenceSize();
    double box[4]{0, 0, double(w), double(h)};
    if (!to.empty() && to != "frame" && qd_effect_box(m_project, m_seq, clip, std::strtoull(to.c_str(), nullptr, 10), at, box) != 1) return say(shownText("Nothing is drawn in it"));
    const Step one(*this);
    const double few = edges;
    qd_effect_set_string(m_project, m_seq, clip, node, "pin_to", to.c_str());
    qd_effect_set(m_project, m_seq, clip, node, "pin_edges", &few, 1, -1);
    qd_effect_set(m_project, m_seq, clip, node, "pin_from", box, 2, -1);
    qd_effect_set(m_project, m_seq, clip, node, "pin_upto", box + 2, 2, -1);
    // It stays where it is seen now: how far it had been carried until here becomes its own place.
    if (drawn && qd_effect_box(m_project, m_seq, clip, node, at, after) == 1)
        for (const Json& n : m_clipInfo.at("generator").asArray()) {
            const Json* p = std::strtoull(n.at("id").asString().c_str(), nullptr, 10) == node ? paramOf(n, "position") : nullptr;
            if (!p || p->at("value").size() < 2) continue;
            const double place[2] = {p->at("value").asArray()[0].asNumber() + (before[0] + before[2] - after[0] - after[2]) / 2, p->at("value").asArray()[1].asNumber() + (before[1] + before[3] - after[1] - after[3]) / 2};
            qd_effect_set(m_project, m_seq, clip, node, "position", place, 2, -1);
        }
    edited();
}

void Editor::alignLayer(qd_id clip, qd_id node, const std::string& way) {
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    double box[4]{};
    if (c == m_clips.end()) return;
    if (qd_effect_box(m_project, m_seq, clip, node, std::clamp(m_position, c->start, c->start + c->duration - 0.5 / std::max(1.0, m_fps)), box) != 1) return say(shownText("Nothing is drawn in it"));
    const auto [w, h] = sequenceSize();
    const double dx = way == "Left" ? -box[0] : way == "Right" ? w - box[2] : way == "Center Horizontally" ? w / 2.0 - (box[0] + box[2]) / 2 : 0;
    const double dy = way == "Top" ? -box[1] : way == "Bottom" ? h - box[3] : way == "Center Vertically" ? h / 2.0 - (box[1] + box[3]) / 2 : 0;
    for (const Json& n : m_clipInfo.at("generator").asArray()) {
        const Json* p = std::strtoull(n.at("id").asString().c_str(), nullptr, 10) == node ? paramOf(n, "position") : nullptr;
        if (!p || p->at("value").size() < 2) continue;
        const double to[2] = {p->at("value").asArray()[0].asNumber() + dx, p->at("value").asArray()[1].asNumber() + dy};
        qd_effect_set(m_project, m_seq, clip, node, "position", to, 2, -1);
        edited();
    }
}

}  // namespace fd

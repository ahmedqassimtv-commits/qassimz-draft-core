// FotoDraft 2027 - what the interface does: documents, commands, input, typed values.
#include "Editor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace foto {
using draftui::MenuStyle;
namespace motion = draftui::motion;
using qd::Json;

// ---------------------------------------------------------------- small helpers
std::string hexOf(int r, int g, int b) {
    char s[8];
    std::snprintf(s, sizeof s, "#%02X%02X%02X", std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    return s;
}
std::string hexOfHsb(double hue, double saturation, double brightness) {
    const double c = saturation * brightness, k = std::fmod(hue, 360.0) / 60, x = c * (1 - std::fabs(std::fmod(k, 2.0) - 1)), m = brightness - c;
    const std::array<std::array<double, 3>, 6> side{{{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}}};
    const auto& q = side[static_cast<std::size_t>(k) % 6];
    const auto to8 = [m](double v) { return static_cast<int>(std::lround((v + m) * 255)); };
    return hexOf(to8(q[0]), to8(q[1]), to8(q[2]));
}
std::array<int, 3> rgbOf(const std::string& h) {
    if (h.size() < 7) return {0, 0, 0};
    const auto two = [&](std::size_t i) { return static_cast<int>(std::strtol(h.substr(i, 2).c_str(), nullptr, 16)); };
    return {two(1), two(3), two(5)};
}
std::string trimmed(double v, int digits) {
    char s[48];
    std::snprintf(s, sizeof s, "%.*f", digits, v);
    std::string t = s;
    if (digits > 0) {
        while (t.back() == '0') t.pop_back();
        if (t.back() == '.') t.pop_back();
    }
    return t == "-0" ? "0" : t;
}
Json object(std::initializer_list<std::pair<const char*, Json>> items) {
    Json j = Json::object();
    for (const auto& [k, v] : items) j[k] = v;
    return j;
}
namespace {
std::string nameOf(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }
std::string stemOf(const std::string& name) {
    const std::size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}
std::size_t before(const std::string& s, std::size_t i) {
    if (i) --i;
    while (i && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}
std::size_t after(const std::string& s, std::size_t i) {
    if (i < s.size()) ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}
std::string utf8(std::uint32_t c) {
    std::string o;
    if (c < 0x80) o += static_cast<char>(c);
    else if (c < 0x800) { o += static_cast<char>(0xC0 | c >> 6); o += static_cast<char>(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += static_cast<char>(0xE0 | c >> 12); o += static_cast<char>(0x80 | (c >> 6 & 63)); o += static_cast<char>(0x80 | (c & 63)); }
    else { o += static_cast<char>(0xF0 | c >> 18); o += static_cast<char>(0x80 | (c >> 12 & 63)); o += static_cast<char>(0x80 | (c >> 6 & 63)); o += static_cast<char>(0x80 | (c & 63)); }
    return o;
}
}  // namespace

Editor::Editor(Host& host, Paths paths) : m_host(host), m_paths(std::move(paths)) {}
Editor::~Editor() { if (m_cameraOpens.valid()) qd_photo_raw_close(m_cameraOpens.get().first); }

bool Editor::load(std::string& error) {
    auto s = Spec::load(m_paths.spec);
    if (!s) { error = s.error().message; return false; }
    m_asItComes = std::move(*s);
    customise();
    m_info = Json::object();
    draftui::Fonts::offer(draftui::fontFamiliesIn(m_paths.fonts));  // Thmanyah where the program carries it, as in every EffectDraft program
    draftui::Fonts::reset();
    if (auto t = draftui::ThemeTokens::load(m_paths.tokens)) {
        S::take(*t);
        m_tokens = std::move(*t);
    }
    workspace("Essentials");
    recall();
    recallBrushes();
    recallTypeStyles();
    customise();
    setTheme(setting("interface.theme"), setting("interface.accent"));
    qd_photo_use_card(turnedOn("performance.card"));
    lookForRecent();
    lookForLost();
    lookForPlugins();
    m_keepIn = 0;
    return true;
}

void Editor::setTheme(const std::string& theme, const std::string& accent) {
    // Without the tokens file the interface is DraftUI's own dark one, which is what the colours are written in.
    if (m_tokens && m_tokens->hasTheme(theme) && theme != "amber") m_theme = theme;
    if (accent == "blue" || accent == "amber") m_accent = accent;
    m_settings["interface.theme"] = m_theme;
    m_settings["interface.accent"] = m_accent;
    m_painter.colours(m_tokens ? m_tokens->boardColors(m_theme, m_accent) : std::function<Color(Color)>());
    remind();
    redraw();
}

// ---------------------------------------------------------------- documents
void Editor::addDoc(qd_photo* p, std::string name, std::string path) {
    Doc d;
    d.photo.reset(p);
    d.name = std::move(name);
    d.path = std::move(path);
    d.key = ++m_nextDoc;
    qd_photo_history_limit(d.photo.get(), static_cast<int>(settingNumber("performance.history")));
    m_home = false;
    land();
    m_docs.push_back(std::move(d));
    m_at = m_docs.size() - 1;
    refresh();
    fit();
}

bool Editor::newDocument(int w, int h, const std::string& background, const std::string& name) {
    qd_photo* p = qd_photo_new(w, h, background.c_str());
    if (!p) return fails();
    addDoc(p, name.empty() ? "Untitled-" + std::to_string(++m_untitled) : name, {});
    return true;
}

bool Editor::open(const std::string& path) {
    if (path.empty()) return false;
    finishTool(true);
    for (std::size_t i = 0; i < m_docs.size(); ++i)
        if (m_docs[i].path == path) { land(); m_at = i; refresh(); return true; }
    if (qd_photo_is_raw(path.c_str())) { openCamera(path); return true; }
    qd_photo* p = qd_photo_open(path.c_str());
    if (!p) return fails();
    const std::string notes = qd_photo_notes_json(p);
    addDoc(p, nameOf(path), path);
    remember(path);
    if (auto n = Json::parse(notes); n && n->isArray() && n->size()) say(n->asArray()[0].asString());
    return true;
}

// The picture in a file as a layer in the box of Free Transform: Enter keeps it, as one step, and Escape takes it away.
bool Editor::place(const std::string& path, std::uint32_t onto, std::optional<std::array<double, 2>> middle) {
    if (!photo()) return open(path);
    finishTool(true);
    const std::unique_ptr<qd_photo, Free> other(qd_photo_open(path.c_str()));
    if (!other) return fails();
    auto j = Json::parse(qd_photo_json(other.get()));
    if (!j) { say("The picture could not be read"); return false; }
    const int w = static_cast<int>(j->at("width").asNumber()), h = static_cast<int>(j->at("height").asNumber());
    std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * h * 4);
    if (!qd_photo_pixels(other.get(), 0, 0, w, h, px.data())) return fails();
    // What it should fill: the layer it is put on, or the page when it is larger than that.
    std::array<double, 4> room{0, 0, m_info.at("width").asNumber(), m_info.at("height").asNumber()};
    bool cover = false;
    if (onto) {
        run("layer.select", object({{"id", Json(static_cast<double>(onto))}}));
        const Json* a = activeLayer();
        const Json b = m_info.contains("bounds") ? m_info.at("bounds") : Json();
        cover = a && a->at("kind").asString() != "group" && a->at("kind").asString() != "adjustment" && b.isArray() && b.asArray()[2].asNumber() > 0;
        if (cover) for (std::size_t i = 0; i < 4; ++i) room[i] = b.asArray()[i].asNumber();
    }
    const double cx = middle ? (*middle)[0] : room[0] + room[2] / 2, cy = middle ? (*middle)[1] : room[1] + room[3] / 2;
    // By itself it comes in as a smart object, so that making it small now loses nothing for later.
    if (!onto) { if (!qd_photo_smart_place(photo(), path.c_str(), cx, cy)) return fails(); }
    else if (!qd_photo_place(photo(), onto, stemOf(nameOf(path)).c_str(), px.data(), static_cast<int>(std::lround(cx - w / 2.0)), static_cast<int>(std::lround(cy - h / 2.0)), w, h)) return fails();
    refresh();
    setTool("move");
    beginTransform();
    if (!m_box) { run("history.revert"); return false; }  // a picture with nothing in it
    m_placing = true;
    const double wide = room[2] / w, high = room[3] / h, size = cover ? std::max(wide, high) : std::min({1.0, wide, high});
    m_box->sx = m_box->sy = size;
    // The box is round what is seen of the picture, which may not be its middle.
    m_box->cx = cx + (m_box->cx - cx) * size;
    m_box->cy = cy + (m_box->cy - cy) * size;
    sendTransform();
    if (turnedOn("general.skipTransform")) finishTool(true);
    return true;
}

void Editor::drop(const std::vector<std::string>& paths, float x, float y) {
    if (m_about) m_about.reset();
    if (m_form) closeForm(false);
    if (m_style) closeStyle(false);
    closeMenus();
    std::uint32_t onto = 0;
    bool view = false;
    if (photo())
        for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
            if (!inside(it->r, x, y)) continue;
            if (it->id.starts_with("layer:")) onto = static_cast<std::uint32_t>(std::strtoul(it->id.c_str() + 6, nullptr, 10));
            view = it->id == "view";
            break;
        }
    const auto at = view ? toDoc(x, y) : std::array<double, 2>{};
    for (const std::string& path : paths) {
        if (onto) place(path, onto);
        else if (view) place(path, 0, at);
        else open(path);
    }
    redraw();
}

bool Editor::save(bool as, bool copy) {
    Doc* d = doc();
    if (!d) return false;
    finishTool(true);
    if (d->parent && !as && !copy && saveInside()) return true;
    d = doc();
    std::string path = d->path;
    const auto ends = [&](const char* e) { const std::string x = e; return path.size() > x.size() && path.compare(path.size() - x.size(), x.size(), x) == 0; };
    // A picture opened from a .jpg or .png has layers now, so Save asks where instead of flattening the original.
    if (as || copy || path.empty() || !(ends(".ftd") || ends(".psd"))) path = m_host.saveFile(stemOf(d->name), "ftd");
    if (path.empty()) return false;
    if (!write(path, copy)) return false;
    d = doc();
    if (!copy) {
        d->path = path;
        d->name = nameOf(path);
    }
    remember(path);
    refresh();
    return true;
}

bool Editor::closeDoc(std::size_t i) {
    if (i >= m_docs.size()) return true;
    finishTool(true);
    land();
    m_at = i;
    if (std::ranges::any_of(m_jobs, [&](const Job& j) { return j.doc == m_docs[i].key; })) finishJobs(true);  // what is being saved is not asked about
    refresh();
    if (m_info.at("dirty").asBool()) {
        const int a = m_host.ask("Save the changes to \"" + m_docs[i].name + "\" before closing?", {"Save", "Don't save", "Cancel"});
        if (a == 0) {
            if (!save(false, false)) return false;
            finishJobs(true);
            if (m_info.at("dirty").asBool()) return false;  // it could not be written, and the program said why
        }
        if (a != 0 && a != 1) return false;
    }
    forgetSafe(m_docs[i].key);
    m_docs.erase(m_docs.begin() + static_cast<std::ptrdiff_t>(i));
    m_at = m_docs.empty() ? 0 : std::min(i, m_docs.size() - 1);
    m_polygon.clear();
    m_cloneFrom.reset();
    refresh();
    return true;
}

// The picture as it was last saved. The history goes with it, so it asks.
void Editor::revertDoc() {
    Doc* d = doc();
    if (!d || d->path.empty()) return;
    if (!m_info.at("dirty").asBool()) { say("Nothing changed since it was saved"); return; }
    if (m_host.ask("Go back to the saved \"" + d->name + "\"? What changed since then is lost.", {"Revert", "Cancel"}) != 0) return;
    std::unique_ptr<qd_photo, Free> saved(qd_photo_open(d->path.c_str()));
    if (!saved) { fails(); return; }
    d->photo = std::move(saved);
    m_thumbs.clear();
    refresh();
    say("Back to the saved picture");
}

// The active layer by itself, cut to what is on it, with its transparency.
void Editor::exportLayer() {
    const Json* a = activeLayer();
    if (!a) return;
    const std::string name = a->at("name").asString();
    int at[4] = {};
    if (!qd_photo_copy(photo(), 0, at, nullptr)) { fails(); return; }
    std::vector<std::uint8_t> px(static_cast<std::size_t>(at[2]) * at[3] * 4);
    qd_photo_copy(photo(), 0, at, px.data());
    const std::string path = m_host.saveFile(name, "png");
    if (path.empty()) return;
    const std::unique_ptr<qd_photo, Free> alone(qd_photo_new(at[2], at[3], ""));
    if (alone && qd_photo_add_pixels(alone.get(), name.c_str(), px.data(), 0, 0, at[2], at[3]) && qd_photo_save(alone.get(), path.c_str(), 92)) say("Exported " + nameOf(path));
    else fails();
}

void Editor::pasteAs(Paste how) {
    const auto p = m_host.clipboard();
    if (!p || p->width < 1) { say("There is no picture on the clipboard"); return; }
    const Json s = m_info.at("selection");
    // What came from here goes back to where it was; anything else to the middle of the selection, or of the page.
    const bool ours = how == Paste::InPlace && m_copied[2] == p->width && m_copied[3] == p->height;
    const double w = s.isArray() ? s.asArray()[2].asNumber() : m_info.at("width").asNumber(), h = s.isArray() ? s.asArray()[3].asNumber() : m_info.at("height").asNumber();
    const double x = s.isArray() ? s.asArray()[0].asNumber() : 0, y = s.isArray() ? s.asArray()[1].asNumber() : 0;
    const int px = ours ? m_copied[0] : static_cast<int>(x + (w - p->width) / 2), py = ours ? m_copied[1] : static_cast<int>(y + (h - p->height) / 2);
    if (how == Paste::InPlace) {
        if (!qd_photo_add_pixels(photo(), "", p->rgba.data(), px, py, p->width, p->height)) fails();
        refresh();
        return;
    }
    // One step in the history: the picture, and the mask the selection becomes. The mask stays when the picture moves.
    if (!qd_photo_place(photo(), 0, "", p->rgba.data(), px, py, p->width, p->height)) { fails(); return; }
    const bool into = how == Paste::Into;
    if (!qd_photo_do(photo(), "mask.add", object({{"from", Json(into ? "selection" : "notSelection")}, {"live", Json(true)}}).dump(0).c_str())) { fails(); run("history.revert"); return; }
    refresh();
    if (const Json* a = activeLayer()) run("layer.select", object({{"id", a->at("id")}, {"live", Json(true)}}));  // the picture is what moves next, not its mask
    run("layer.set", object({{"maskLinked", Json(false)}, {"label", Json(into ? "Paste Into" : "Paste Outside")}}));
}

void Editor::setScreen(int mode) {
    if (mode == 2 && !photo()) mode = 0;
    if ((mode > 0) != (m_screen > 0)) m_host.setFullScreen(mode > 0);
    m_screen = mode;
    closeMenus();
    redraw();
}

bool Editor::canClose() {
    while (!m_docs.empty())
        if (!closeDoc(m_docs.size() - 1)) return false;
    finishJobs(true);
    if (m_keepIn > 0) keep();
    return true;
}

void Editor::refresh() {
    ++m_serial;
    m_stale = true;
    m_rows.clear();
    m_info = Json::object();
    if (qd_photo* p = photo())
        if (auto j = Json::parse(qd_photo_json(p))) m_info = std::move(*j);
    if (m_info.contains("layers")) {
        const auto list = [&](const auto& self, const Json& layers, std::uint32_t parent, int depth) -> void {
            for (const Json& l : layers.asArray()) {
                LayerRow r;
                r.id = static_cast<std::uint32_t>(l.at("id").asNumber());
                r.parent = parent;
                r.index = static_cast<int>(l.at("index").asNumber());
                r.depth = depth;
                r.siblings = static_cast<int>(layers.size());
                r.j = &l;
                m_rows.push_back(r);
                if (l.contains("children") && l.at("open").asBool()) self(self, l.at("children"), r.id, depth + 1);
            }
        };
        list(list, m_info.at("layers"), 0, 0);
        const auto count = [](const auto& self, const Json& layers) -> int { int n = 0; for (const Json& l : layers.asArray()) n += 1 + (l.contains("children") ? self(self, l.at("children")) : 0); return n; };
        m_layerCount = count(count, m_info.at("layers"));
    }
    if (Doc* k = doc()) {
        k->width = static_cast<int>(m_info.at("width").asNumber());
        k->height = static_cast<int>(m_info.at("height").asNumber());
        k->seen = {};  // its tile is drawn again when another one is worked on
    }
    if (m_compare && (m_docs.empty() || m_compare->doc != m_docs[m_at].key)) m_compare.reset();
    const Doc* d = doc();
    m_host.setTitle(d ? d->name + (m_info.at("dirty").asBool() ? " *" : "") + " - FotoDraft" : std::string("FotoDraft"));
    redraw();
}

const Json* Editor::activeLayer() const {
    if (!m_info.contains("active")) return nullptr;
    const double id = m_info.at("active").asNumber();
    const Json* found = nullptr;
    const auto look = [&](const auto& self, const Json& layers) -> void {
        for (const Json& l : layers.asArray()) {
            if (l.at("id").asNumber() == id) found = &l;
            if (l.contains("children")) self(self, l.at("children"));
        }
    };
    look(look, m_info.at("layers"));
    return found;
}

// ---------------------------------------------------------------- commands
void Editor::say(std::string m) {
    if (!m.empty() && m[0] >= 'a' && m[0] <= 'z') m[0] = static_cast<char>(m[0] - 'a' + 'A');
    if (m_toast.empty()) m_toastBorn = m_clock;
    m_toastLeaving.clear();
    m_toast = std::move(m);
    m_toastLeft = 60 * 5;
    redraw();
}
bool Editor::fails() {
    say(qd_photo_last_error());
    return false;
}

bool Editor::run(const std::string& command, const Json& args) {
    qd_photo* p = photo();
    if (!p) { say("Open a picture first"); return false; }
    const double w = m_info.at("width").asNumber(), h = m_info.at("height").asNumber();
    const auto from = std::chrono::steady_clock::now();
    const bool ok = qd_photo_do(p, command.c_str(), asSmart(command, args).dump(0).c_str()) != 0;
    m_took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    if (!ok) fails();
    if (!command.starts_with("snapshot.")) m_shot = -1;
    refresh();
    if (m_info.at("width").asNumber() != w || m_info.at("height").asNumber() != h) fit();
    return ok;
}
void Editor::setLayer(const char* key, Json value, bool live) {
    Json a = object({{key, std::move(value)}});
    if (live) a["live"] = Json(true);
    run("layer.set", a);
}

std::string Editor::whyNot(const Row& r) const {
    if (!r.later.empty()) return r.later;
    if (r.needs.empty()) return {};
    const auto why = [&](const char* k) { const auto it = m_spec.needs.find(k); return it == m_spec.needs.end() ? std::string("Not available") : it->second; };
    if (m_docs.empty()) return why("doc");
    const Json* a = activeLayer();
    const std::string kind = a ? a->at("kind").asString() : std::string();
    const std::string& n = r.needs;
    if (n == "doc") return {};
    if (n.starts_with("docs")) return static_cast<int>(m_docs.size()) >= std::atoi(n.c_str() + 4) ? "" : why(n.c_str());
    if (n == "guides") return m_info.contains("guides") ? "" : why("guides");
    if (n == "undo") return m_info.at("historyIndex").asNumber() > 0 ? "" : why("undo");
    if (n == "redo") return m_info.at("historyIndex").asNumber() + 1 < static_cast<double>(m_info.at("history").size()) ? "" : why("redo");
    if (n == "selection") return m_info.at("selection").isArray() ? "" : why("selection");
    if (n == "file") return m_docs[m_at].path.empty() ? why("file") : std::string();
    if (n == "turned") return !a ? why("layer") : m_turned ? std::string() : why("turned");
    if (n == "clipboard") return {};  // the clipboard may have been filled elsewhere; Paste says when it is empty
    if (n == "lastFilter") return m_lastFilter.empty() ? why("lastFilter") : std::string();
    if (!a) return why("layer");
    if (n == "layer") return {};
    if (n == "several") return layersChosen() > 1 ? "" : why("several");
    if (n == "three") return layersChosen() > 2 ? "" : why("three");
    if (n == "pointText" || n == "boxText") return kind == "text" && (a->at("text").at("boxWidth").asNumber() > 0) == (n == "boxText") ? "" : why(n.c_str());
    if (n == "effects") return a->contains("effects") ? "" : why("effects");
    if (n == "style") return m_styleCopied.isObject() ? "" : why("style");
    if (n == "smart") return kind == "smart" ? "" : why("smart");
    if (n == "smartFilters") return a->contains("smart") && a->at("smart").at("filters").size() ? "" : why("smartFilters");
    if (n == "smartMask") return a->contains("smart") && a->at("smart").contains("masked") ? "" : why("smartMask");
    if (n == "pixels" && kind == "smart" && (r.ui.starts_with("filter.") || r.ui == "dialog.filter" || r.ui == "dialog.sharpen" || r.ui == "dialog.adjust" || staysFilter(r.command))) return {};  // they stay filters there
    if (n == "pixels") return kind == "pixel" || (m_info.at("onMask").asBool() && a->contains("mask")) ? "" : why("pixels");
    if (n == "mask") return a->contains("mask") ? "" : why("mask");
    if (n == "group") return kind == "group" ? "" : why("group");
    if (n == "text") return kind == "text" ? "" : why("text");
    if (n == "vector") return kind == "text" || kind == "shape" || kind == "smart" ? "" : why("vector");
    return {};
}

void Editor::choose(const Row& r) {
    if (!r.later.empty()) { say(r.label + ": not in this version yet"); return; }
    if (const std::string why = whyNot(r); !why.empty()) { say(why); return; }
    if (m_box && r.command == "layer.turn") {  // of the box that is open
        const auto n = [&](const char* k, double d) { return r.args.contains(k) ? r.args.at(k).asNumber(d) : d; };
        turnBox(n("degrees", 0), n("scaleX", 1) < 0, n("scaleY", 1) < 0);
    } else if (!r.command.empty()) {
        finishTool(true);
        const auto n = [&](const char* k, double d) { return r.args.contains(k) ? r.args.at(k).asNumber(d) : d; };
        if (run(r.command, r.args) && r.command == "layer.turn") m_turned = {"layer.turn", object({{"scaleX", Json(n("scaleX", 1))}, {"scaleY", Json(n("scaleY", 1))}, {"degrees", Json(n("degrees", 0))}})};
    } else if (!r.ui.empty()) {
        act(r.ui, r.args);
    }
}

void Editor::act(const std::string& ui, const Json& args) {
    const auto is = [&](const char* s) { return ui == s; };
    const auto arg = [&](const char* k) { return args.isObject() && args.contains(k) ? args.at(k).asString() : std::string(); };
    if (ui.rfind("view.", 0) != 0 && ui.rfind("panel.", 0) != 0 && ui.rfind("type.", 0) != 0 && ui != "app.toggle" && ui != "crop.opacity") finishTool(true);
    if (ui.rfind("type.", 0) == 0) (void)typeAct(ui, args);
    else if (is("file.new")) newSheet();
    else if (is("file.open")) open(m_host.openFile());
    else if (is("file.openSmart")) {
        const std::string path = m_host.openFile();
        const std::size_t had = m_docs.size();
        if (!path.empty() && open(path) && m_docs.size() > had && run("layer.all") && run("smart.convert")) { m_docs[m_at].path.clear(); m_docs[m_at].name = stemOf(m_docs[m_at].name) + " as Smart Object"; refresh(); }
    } else if (is("file.recent")) open(arg("path"));
    else if (is("file.close")) closeDoc(m_at);
    else if (is("file.closeAll")) { while (!m_docs.empty() && closeDoc(m_docs.size() - 1)) {} }
    else if (is("file.closeOthers")) {
        const qd_photo* keep = photo();
        for (std::size_t i = m_docs.size(); i-- > 0;)
            if (m_docs[i].photo.get() != keep && !closeDoc(i)) break;
        for (std::size_t i = 0; i < m_docs.size(); ++i) if (m_docs[i].photo.get() == keep) m_at = i;
        refresh();
    } else if (is("file.revert")) revertDoc();
    else if (is("layer.export")) exportLayer();
    else if (is("file.save")) save(false, false);
    else if (is("file.saveAs")) save(true, false);
    else if (is("file.saveCopy")) save(true, true);
    else if (is("file.export")) {
        Doc* d = doc();
        const std::string path = d ? m_host.saveFile(stemOf(d->name), arg("ext")) : std::string();
        if (!path.empty()) write(path, true);
    } else if (is("file.place")) {
        const std::string path = m_host.openFile();
        if (!path.empty()) place(path, 0);
    } else if (is("file.placeOnto")) {
        const Json* a = activeLayer();
        const auto onto = a ? static_cast<std::uint32_t>(a->at("id").asNumber()) : 0u;
        const std::string path = a ? m_host.openFile() : std::string();
        if (!path.empty()) place(path, onto);
    } else if (is("file.duplicate")) {
        const Doc* d = doc();
        const auto w = static_cast<int>(m_info.at("width").asNumber()), h = static_cast<int>(m_info.at("height").asNumber());
        std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * h * 4);
        qd_photo_pixels(photo(), 0, 0, w, h, px.data());
        const std::string name = stemOf(d->name) + " copy";
        if (newDocument(w, h, "", name)) { qd_photo_add_pixels(photo(), "Merged", px.data(), 0, 0, w, h); refresh(); }
    } else if (is("app.quit")) m_host.quit();
    else if (is("edit.copy") || is("edit.copyMerged") || is("edit.cut")) {
        int at[4] = {};
        const int merged = is("edit.copyMerged");
        if (!photo() || !qd_photo_copy(photo(), merged, at, nullptr)) { fails(); return; }
        Pixels p{at[2], at[3], std::vector<std::uint8_t>(static_cast<std::size_t>(at[2]) * at[3] * 4)};
        qd_photo_copy(photo(), merged, at, p.rgba.data());
        m_host.setClipboard(p);
        m_copied = {at[0], at[1], at[2], at[3]};
        if (is("edit.cut")) run("edit.clear", object({{"label", Json("Cut")}}));
    } else if (is("edit.paste")) {
        const auto p = m_host.clipboard();
        if (!p || p->width < 1) { say("There is no picture on the clipboard"); return; }
        if (!photo() && !newDocument(p->width, p->height, "", "")) return;
        const Json& s = m_info.at("selection");
        const double w = s.isArray() ? s.asArray()[2].asNumber() : m_info.at("width").asNumber(), h = s.isArray() ? s.asArray()[3].asNumber() : m_info.at("height").asNumber();
        const double x = s.isArray() ? s.asArray()[0].asNumber() : 0, y = s.isArray() ? s.asArray()[1].asNumber() : 0;
        if (!qd_photo_add_pixels(photo(), "", p->rgba.data(), static_cast<int>(x + (w - p->width) / 2), static_cast<int>(y + (h - p->height) / 2), p->width, p->height)) fails();
        qd_photo_do(photo(), "select.none", R"({"live":true})");
        refresh();
    } else if (is("edit.fillFront") || is("edit.fillBack")) run("edit.fill", object({{"colour", Json(is("edit.fillFront") ? m_front : m_back)}}));
    else if (is("edit.transform")) {
        const std::string mode = args.at("mode").asString();
        if (args.at("copy").asBool() && !m_box && !m_info.at("selection").isArray() && !run("layer.duplicate")) return;
        beginTransform(mode.empty() ? "free" : mode, args.at("copy").asBool() ? 1 : 0);
    } else if (is("select.transform")) beginTransform("free", 2);
    else if (is("edit.pasteInPlace")) pasteAs(Paste::InPlace);
    else if (is("edit.pasteInto")) pasteAs(Paste::Into);
    else if (is("edit.pasteOutside")) pasteAs(Paste::Outside);
    else if (is("edit.toggleLast")) {
        // The same two states, back and forth; the first time it brings back what was just undone, or undoes.
        const double at = m_info.at("historyIndex").asNumber();
        const bool more = at + 1 < static_cast<double>(m_info.at("history").size()), back = m_toggled && (*m_toggled)[0] == at ? (*m_toggled)[1] < 0 : !more;
        if (run(back ? "history.undo" : "history.redo")) m_toggled = {{m_info.at("historyIndex").asNumber(), back ? 1.0 : -1.0}};
    }
    else if (is("edit.again")) {
        if (!m_turned) { say(m_spec.needs.at("turned")); return; }
        const auto t = *m_turned;
        Json a = t.second;
        if (args.at("copy").asBool()) {  // with something selected the copy lies on the same layer
            if (m_info.at("selection").isArray()) a["copy"] = Json(true);
            else if (!run("layer.duplicate")) return;
        }
        run(t.first, a);
    } else if (is("select.grow") || is("select.alike")) run(ui, object({{"tolerance", Json(m_opt.tolerance)}, {"allLayers", Json(m_opt.allLayers)}}));
    else if (is("layer.hide")) { if (const Json* a = activeLayer()) setLayer("visible", Json(!a->at("visible").asBool())); }
    else if (is("layer.rename")) {
        const Json* a = activeLayer();
        if (!a) return;
        show("layers");
        const std::string name = a->at("name").asString(), key = "layer:" + trimmed(a->at("id").asNumber(), 0) + ".name";
        m_field = Field{key, name, name.size(), true, false, 1, [this, id = a->at("id")](const std::string& t, bool done) { if (done && !t.empty()) run("layer.set", object({{"id", id}, {"name", Json(t)}})); }};
    } else if (is("text.box")) run("text.set", object({{"boxWidth", Json(m_info.contains("bounds") ? std::ceil(m_info.at("bounds").asArray()[2].asNumber()) + 4 : 400.0)}, {"label", Json("Convert to Paragraph Text")}}));
    else if (is("text.unbox")) run("text.set", object({{"boxWidth", Json(0)}, {"label", Json("Convert to Point Text")}}));
    else if (is("text.placeholder")) run("text.set", object({{"text", Json("Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna aliqua.")}, {"label", Json("Paste Placeholder Text")}}));
    else if (is("mode.rgb") || is("mode.8")) say(is("mode.rgb") ? "The picture is in RGB" : "The picture has 8 bits a channel");
    else if (is("dialog.fill")) fillForm();
    else if (is("dialog.stroke")) strokeForm();
    else if (is("dialog.trim")) trimForm();
    else if (is("dialog.turn")) turnForm();
    else if (is("dialog.fitImage")) fitForm();
    else if (is("dialog.defringe")) defringeForm();
    else if (is("style.open")) openStyle(arg("effect"));
    else if (is("style.copy")) { if (const Json* a = activeLayer(); a && a->contains("effects")) { m_styleCopied = a->at("effects"); say("The layer style was copied"); } }
    else if (is("style.paste")) run("effects.set", m_styleCopied);
    else if (is("dialog.adjust")) adjustForm(arg("type"));
    else if (is("dialog.filter")) filterForm(arg("type"));
    else if (is("dialog.sharpen")) sharpenForm();
    else if (is("filter.raw")) openRaw();
    else if (is("filter.liquify")) openLiquify();
    else if (is("edit.puppet") || is("edit.planes")) openWarping(is("edit.planes"));
    else if (ui.starts_with("smart.")) (void)smartAct(ui);
    else if (is("filter.gallery")) openGallery();
    else if (is("plugin.run")) runPlugin(args.at("plugin"), false);
    else if (is("dialog.imageSize")) imageForm();
    else if (is("dialog.canvasSize")) canvasForm();
    else if (is("dialog.selection")) selectionForm(arg("how"));
    else if (is("filter.last")) { if (m_lastFilter == "plugin") runPlugin(Json(m_lastFilterArgs), true); else run(m_lastFilter, m_lastFilterArgs); }
    else if (is("mask.toggle")) { if (const Json* a = activeLayer(); a && a->contains("mask")) setLayer("maskEnabled", Json(!a->at("mask").at("enabled").asBool())); }
    else if (is("layer.lock")) { if (const Json* a = activeLayer()) setLayer("locked", Json(!a->at("locked").asBool())); }
    else if (is("view.in")) { if (doc()) zoomTo(goal().zoom * 1.5, m_view.w / 2, m_view.h / 2); }
    else if (is("view.out")) { if (doc()) zoomTo(goal().zoom / 1.5, m_view.w / 2, m_view.h / 2); }
    else if (is("view.fit")) fit(true);
    else if (is("view.actual")) zoomTo(m_c ? 1 / m_c->scale().factor() : 1.0, m_view.w / 2, m_view.h / 2);
    else if (is("view.double")) zoomTo(m_c ? 2 / m_c->scale().factor() : 2.0, m_view.w / 2, m_view.h / 2);
    else if (is("view.fill")) { if (Doc* d = doc(); d && m_view.w > 0) { d->fitted = false; goTo(fitted(m_view, d->width, d->height, true), 160); } }
    else if (is("view.print")) zoomTo(96 / m_info.at("ppi").asNumber(72), m_view.w / 2, m_view.h / 2);  // a design pixel is a 96th of an inch
    else if (is("view.compare")) compare({});
    else if (is("view.guides")) m_guidesOn = !m_guidesOn;
    else if (is("view.arrange")) arrange(arg("how"));
    else if (is("view.match")) match(arg("what") != "place", arg("what") != "zoom");
    else if (is("crop.opacity")) set("crop.opacity", arg("value"));
    else if (is("app.toggle")) set(arg("key"), turnedOn(arg("key")) ? "0" : "1");
    else if (is("history.delete") || is("snapshot.form")) panelAct(ui);
    else if (is("dialog.guide")) guideForm();
    else if (is("dialog.guideLayout")) guideLayoutForm();
    else if (is("history.document")) {  // the picture as it is now, as one of its own
        Doc* d = doc();
        qd_photo* p = d ? qd_photo_snapshot(d->photo.get()) : nullptr;
        if (!p) { fails(); return; }
        addDoc(p, d->name.substr(0, d->name.find_last_of('.')) + " copy", "");
    } else if (is("file.reveal")) { if (Doc* d = doc(); d && !d->path.empty()) m_host.reveal(d->path); }
    else if (is("view.extras")) m_extras = !m_extras;
    else if (is("view.rulers")) { m_rulers = !m_rulers; remind(); }
    else if (is("view.panels")) m_panels = !m_panels;
    else if (is("view.dock")) { if (!m_panels) m_panels = m_dockOn = true; else m_dockOn = !m_dockOn; }
    else if (is("view.options")) m_optionsOn = !m_optionsOn;
    else if (is("view.tools")) m_toolsOn = !m_toolsOn;
    else if (is("view.taskbar")) m_barOn = !m_barOn;
    else if (is("view.edges")) m_edges = !m_edges;
    else if (is("view.ants")) m_antsOn = !m_antsOn;
    else if (is("view.grid")) m_grid = !m_grid;
    else if (is("view.pixelGrid")) m_pixelGrid = !m_pixelGrid;
    else if (is("view.screen")) setScreen(arg("mode") == "full" ? 1 : arg("mode") == "picture" ? 2 : 0);
    else if (is("view.fitLayer")) {
        const Json b = m_info.contains("bounds") ? m_info.at("bounds") : Json();
        if (!b.isArray() || b.asArray()[2].asNumber() < 1) { say("There is nothing on this layer yet"); return; }
        const auto n = [&](std::size_t i) { return b.asArray()[i].asNumber(); };
        const double z = std::clamp(std::min((m_view.w - 56) / n(2), (m_view.h - 104) / n(3)), 0.002, 64.0);
        doc()->fitted = false;
        goTo({z, m_view.w / 2 - (n(0) + n(2) / 2) * z, 28 + (m_view.h - 104) / 2 - (n(1) + n(3) / 2) * z}, 160);
    } else if (is("view.document")) {
        const auto i = static_cast<std::size_t>(args.at("index").asNumber());
        if (i < m_docs.size() && i != m_at) { finishTool(true); land(); m_at = i; refresh(); }
    } else if (is("workspace")) workspace(arg("name"));
    else if (is("tool.reset") || is("tool.resetAll")) resetTool(is("tool.resetAll"));
    else if (is("workspace.reset")) workspace(m_workspace);
    else if (is("app.theme")) setTheme(args.contains("theme") ? arg("theme") : m_theme, args.contains("accent") ? arg("accent") : m_accent);
    else if (is("search")) { for (const Hit& h : m_hits) if (h.id == "search") { const auto down = h.down; down(m_mouse); break; } }
    else if (is("help.keys")) { Sheet k; k.kind = Sheet::Kind::Keys; k.keys = m_keys; openSheet(std::move(k)); }
    else if (is("app.menus")) { Sheet k; k.kind = Sheet::Kind::Menus; k.keys = m_menus; openSheet(std::move(k)); }
    else if (is("app.preferences")) { Sheet k; k.kind = Sheet::Kind::Preferences; k.page = args.contains("page") ? arg("page") : "General"; openSheet(std::move(k)); }
    else if (is("app.toolbar")) {
        Sheet k;
        k.kind = Sheet::Kind::Tools;
        for (const auto& g : m_spec.tools) { std::vector<std::string> ids; for (const Tool& t : g) ids.push_back(t.id); if (ids.empty()) ids.emplace_back("-"); k.bar.push_back(std::move(ids)); }
        for (const Tool& t : m_spec.extra) k.extra.push_back(t.id);
        openSheet(std::move(k));
    } else if (is("app.home")) { finishTool(true); m_home = !m_docs.empty() && !m_home; lookForRecent(); }
    else if (is("recent.forget")) { std::erase_if(m_recent, [&](const Recent& k) { return k.path == arg("path"); }); remind(); }
    else if (is("recent.clear")) { m_recent.clear(); remind(); }
    else if (is("workspace.new")) { Sheet k; k.kind = Sheet::Kind::Workspace; openSheet(std::move(k)); }
    else if (is("workspace.delete")) {
        const std::string name = m_workspace;
        if (std::erase_if(m_spaces, [&](const Space& k) { return k.name == name; })) { workspace("Essentials"); say("The workspace \"" + name + "\" was deleted"); }
        else say("\"" + name + "\" comes with the program: only a workspace of your own can be deleted");
    } else if (is("workspace.lock")) set("workspace.lock", turnedOn("workspace.lock") ? "0" : "1");
    else if (is("help.about")) { m_about.emplace(openingLook(m_paths)); m_aboutBorn = m_clock; }
    else if (is("color.fields")) set("color.fields", args.at("on").asBool() ? "1" : "0");
    else if (ui.rfind("group.", 0) == 0) {
        const std::string panel = arg("panel");
        Group* g = groupOf(panel);
        if (!g) return;
        if (is("group.close")) g->open = false;
        else if (is("group.fold")) { g->icons = !g->icons; g->share = 0; }
        else if (is("group.closeTab") && g->tabs.size() > 1) {  // it comes back from the Window menu, on its own
            std::erase(g->tabs, panel);
            g->front = g->tabs.front();
            m_groups.push_back(Group{{panel}, panel, false, 0, true});
        }
        if (m_flyout == panel) m_flyout.clear();
        remind();
    }
    else if (ui.rfind("brush.", 0) == 0) brushAct(ui.substr(6));
    else if (ui.rfind("panel.", 0) == 0) {
        show(ui.substr(6), true);
    }
    redraw();
}

// ---------------------------------------------------------------- the view
void Editor::fit(bool smooth) {
    Doc* d = doc();
    if (!d) return;
    d->fitted = true;
    if (m_view.w <= 0) return;
    goTo(fitted(m_view, m_info.at("width").asNumber(1), m_info.at("height").asNumber(1)), smooth ? 160.0f : 0.0f);
}
Editor::Spot Editor::fitted(const Rect& view, double w, double h, bool fill) {
    const double pad = fill ? 0 : 28, bottom = fill ? 0 : 76;  // room for the task bar
    const double a = (view.w - 2 * pad) / std::max(1.0, w), b = (view.h - pad - bottom) / std::max(1.0, h), z = std::clamp(fill ? std::max(a, b) : std::min(a, b), 0.002, 64.0);
    const double k = fill ? z : std::min(z, 8.0);
    return {k, (view.w - w * k) / 2, pad + (view.h - pad - bottom - h * k) / 2};
}
void Editor::zoomTo(double z, float sx, float sy, bool smooth) {
    Doc* d = doc();
    if (!d) return;
    z = std::clamp(z, 0.002, 64.0);
    // From where the last one was going, so three quick turns of the wheel are three steps and not one and a half.
    const Spot at = goal();
    const double k = z / at.zoom;
    d->fitted = false;
    goTo({z, sx - (sx - at.x) * k, sy - (sy - at.y) * k}, smooth ? 160.0f : 0.0f);
}

// ---------------------------------------------------------------- pointer
void Editor::mouseMove(const Mouse& m, bool held) {
    m_mouse = m;
    m_inside = true;
    if (held && m_held) {
        if (m_held->drag) m_held->drag(m);
        redraw();
        return;
    }
    std::string now;
    Cursor c = Cursor::Arrow;
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (inside(it->r, m.x, m.y)) {
            now = it->id;
            c = now == "view" ? viewCursor(m) : it->cursor;
            break;
        }
    if (now != m_hot) { m_hot = now; m_tipWait = 0; m_tipFor.clear(); redraw(); }
    if (now == "view") redraw();  // the brush's outline follows
    m_host.setCursor(c);
}
void Editor::mouseLeave() {
    m_inside = false;
    m_hot.clear();
    m_tipFor.clear();
    redraw();
}
void Editor::mouseDown(const Mouse& m) {
    m_mouse = m;
    m_twice = m.twice;
    m_tipFor.clear();
    m_tipWait = 0;
    const Hit* h = nullptr;
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (inside(it->r, m.x, m.y)) { h = &*it; break; }
    if (m_field && (!h || h->id != m_field->id)) finishField(true);
    if (!m_popups.empty() && (!h || h->id.rfind("menu", 0) != 0)) {
        closeMenus();
        return;  // the click only closes the menu
    }
    if (m_picker && (!h || (!h->id.starts_with("picker") && h->id != "opt:tip"))) {  // a press beside it closes it, and on the picture does no more
        m_picker.reset();
        redraw();
        if (!h || h->id == "view") return;
    }
    if (!h) return;
    m_held = *h;
    m_host.capture(true);
    if (m_held->down) m_held->down(m);
    redraw();
}
void Editor::mouseUp(const Mouse& now) {
    Mouse m = now;
    m.twice = m_twice;  // Windows says so at the press only
    m_mouse = m;
    m_host.capture(false);
    if (!m_held) return;
    const Hit h = std::move(*m_held);
    m_held.reset();
    if (h.up) h.up(m);
    redraw();
}
void Editor::wheel(float x, float y, float turns, unsigned mods) {
    if (!m_popups.empty()) {
        Popup& p = m_popups.back();
        if (p.all.size() > p.rows.size() && inside(p.r, x, y)) {
            const auto last = static_cast<double>(p.all.size() - p.rows.size());
            p.first = static_cast<std::size_t>(std::clamp(static_cast<double>(p.first) - std::round(turns * 3), 0.0, last));
            p.hover = -1;
            redraw();
        }
        return;
    }
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        if (!inside(it->r, x, y)) continue;
        if (it->id == "form" || it->id == "style" || it->id == "sheet") return;  // a dialog's own wheel; the picture beside it can still be moved
        if (it->id == "view" && doc()) {
            // A wheel turns in whole steps and is smoothed; a touchpad sends its own small ones and is followed as it is.
            const bool steps = turns == std::round(turns) && turnedOn("tools.animatedZoom");
            if ((mods & (ModCtrl | ModAlt)) || (turnedOn("tools.wheelZoom") && !(mods & ModShift))) zoomTo(goal().zoom * std::pow(1.2, turns), x - m_view.x, y - m_view.y, steps);
            else {
                Spot to = goal();
                (mods & ModShift ? to.x : to.y) += turns * 60;
                doc()->fitted = false;
                goTo(to, steps ? 110.0f : 0.0f);
            }
            redraw();
            return;
        }
        if (it->wheel) { it->wheel(turns); redraw(); return; }
    }
}

// ---------------------------------------------------------------- typed values
void Editor::finishField(bool keep) {
    if (!m_field) return;
    const Field f = std::move(*m_field);
    m_field.reset();
    if (keep && f.apply) f.apply(f.text, true);
    redraw();
}

bool Editor::key(int vk, unsigned mods) {
    if (m_about) { if (vk == 27 || vk == 13 || vk == 32) { m_about.reset(); redraw(); } return true; }
    enum { kBack = 8, kTab = 9, kEnter = 13, kEsc = 27, kSpace = 32, kEnd = 35, kHome = 36, kLeft = 37, kUp = 38, kRight = 39, kDown = 40, kDelete = 46 };
    if (!m_popups.empty()) {
        Popup& p = m_popups.back();
        const auto step = [&](int by) {
            const int n = static_cast<int>(p.rows.size());
            for (int i = 0, k = p.hover; i < n; ++i) {
                k = k < 0 ? (by > 0 ? 0 : n - 1) : (k + by + n) % n;
                if (!p.rows[static_cast<std::size_t>(k)].separator) { p.hover = k; break; }
            }
        };
        const auto bar = [&](int by) {
            const int n = static_cast<int>(m_spec.menus.size()), i = (m_popups.front().bar + by + n) % n;
            for (const Hit& h : m_hits)
                if (h.id == "bar:" + std::to_string(i)) { openMenu(m_spec.menus[static_cast<std::size_t>(i)].items, h.r.x, h.r.bottom() + 4, {}, i); break; }
        };
        if (vk == kEsc) { if (m_popups.size() == 1) closeMenus(); else m_popups.pop_back(); }
        else if (vk == kDown) step(1);
        else if (vk == kUp) step(-1);
        else if (vk == kLeft) { if (m_popups.size() > 1) m_popups.pop_back(); else if (p.bar >= 0) bar(-1); }
        else if (vk == kRight || vk == kEnter) {
            if (p.hover >= 0) {
                const Row r = p.rows[static_cast<std::size_t>(p.hover)];
                if (!r.items.empty()) {
                    const float x = p.r.right(), y = p.r.y + p.layout.rowTop[static_cast<std::size_t>(p.hover)] - MenuStyle::pad;
                    Popup sub;
                    sub.rows = r.items;
                    sub.x = x;
                    sub.y = y;
                    sub.hover = 0;
                    sub.pick = p.pick;
                    sub.born = m_clock;
                    m_popups.push_back(std::move(sub));
                } else if (vk == kEnter) {
                    const auto pick = p.pick;
                    closeMenus();
                    pick ? pick(r) : choose(r);
                } else if (m_popups.front().bar >= 0) bar(1);
            } else if (vk == kRight && m_popups.front().bar >= 0) bar(1);
        }
        redraw();
        return true;
    }
    if (m_field) {
        Field& f = *m_field;
        const auto live = [&] { if (f.apply) { const auto apply = f.apply; const std::string t = f.text; apply(t, false); } redraw(); };
        const auto drop = [&] { if (f.all) { f.text.clear(); f.caret = 0; f.all = false; return true; } return false; };
        switch (vk) {
        case kEsc: finishField(false); return true;
        case kEnter:
        case kTab: finishField(true); if (vk == kEnter && m_sheet && m_sheet->kind != Sheet::Kind::Keys) closeSheet(true); return true;
        case kBack: if (!drop() && f.caret) { const std::size_t p = before(f.text, f.caret); f.text.erase(p, f.caret - p); f.caret = p; } live(); return true;
        case kDelete: if (!drop() && f.caret < f.text.size()) f.text.erase(f.caret, after(f.text, f.caret) - f.caret); live(); return true;
        case kLeft: f.caret = f.all ? 0 : before(f.text, f.caret); f.all = false; redraw(); return true;
        case kRight: f.caret = f.all ? f.text.size() : after(f.text, f.caret); f.all = false; redraw(); return true;
        case kHome: f.caret = 0; f.all = false; redraw(); return true;
        case kEnd: f.caret = f.text.size(); f.all = false; redraw(); return true;
        case kUp:
        case kDown:
            if (f.number) {
                const double v = std::atof(f.text.c_str()) + (vk == kUp ? 1 : -1) * f.step * (mods & ModShift ? 10 : 1);
                f.text = trimmed(v, 2);
                f.all = true;
                live();
            }
            return true;
        default: break;
        }
        if (vk == 'A' && mods == ModCtrl) { f.all = true; redraw(); }
        return true;  // letters arrive as characters; no shortcut runs while typing
    }
    if (vk == kEsc && (m_tabDrag || m_layerDrag)) { m_tabDrag.reset(); m_layerDrag.reset(); m_held.reset(); redraw(); return true; }  // put back
    if (m_style) {
        if (vk == kEsc || vk == kEnter) closeStyle(vk == kEnter);
        return true;
    }
    if (m_sheet) return sheetKey(vk, mods);
    if (m_form) {
        if (vk == kEsc) closeForm(false);
        else if (vk == kEnter) closeForm(true);
        return true;
    }
    if (m_plugin.busy) { if (vk == 27) stopPlugin(); return true; }
    if (m_gallery) return galleryKey(vk, mods);
    if (m_liquid) { if (vk == kSpace) { m_space = true; redraw(); return true; } return liquidKey(vk, mods); }
    if (m_raw) { if (vk == kSpace) { m_space = true; redraw(); } return rawKey(vk, mods); }
    if (m_typing) {
        if (typeKey(vk, mods)) return true;
    }
    if (vk == kSpace) { m_space = true; redraw(); return true; }
    if (m_crop && !(mods & (ModCtrl | ModAlt)) && !m_form && !m_sheet) {  // the crop's own letters, while there is one
        if (vk == 'O') {
            const std::array<const char*, 6> all{"thirds", "grid", "diagonal", "triangle", "golden", "spiral"};
            if (mods & ModShift) m_cropFlip = !m_cropFlip;
            else { std::size_t at = 0; for (std::size_t i = 0; i < all.size(); ++i) if (setting("crop.overlay") == all[i]) at = i; set("crop.overlay", all[(at + 1) % all.size()]); }
            redraw();
            return true;
        }
        if (vk == 'H' && !(mods & ModShift)) { act("app.toggle", object({{"key", Json("crop.outside")}})); return true; }
        if (vk == 'X') { std::swap((*m_crop)[2], (*m_crop)[3]); if (m_opt.ratio.find(':') != std::string::npos) { const auto i = m_opt.ratio.find(':'); m_opt.ratio = m_opt.ratio.substr(i + 1) + ":" + m_opt.ratio.substr(0, i); } std::swap(m_opt.cropW, m_opt.cropH); redraw(); return true; }
    }
    if (m_box && !m_form && !m_sheet && boxKey(vk)) return true;
    if (m_warping && !m_form && !m_sheet && !m_picker && warpingKey(vk, mods)) return true;
    if (vk == kEnter && (m_box || m_crop || !m_polygon.empty())) { finishTool(true); return true; }
    if (vk == kEsc) {
        if (m_picker) m_picker.reset();
        else if (m_box || m_crop || !m_polygon.empty()) finishTool(false);
        else if (m_drag.on) m_drag = {};
        else if (m_screen) setScreen(0);
        redraw();
        return true;
    }
    if (vk >= kLeft && vk <= kDown && photo()) {
        const int far = mods & ModShift ? 10 : 1, dx = vk == kLeft ? -far : vk == kRight ? far : 0, dy = vk == kUp ? -far : vk == kDown ? far : 0;
        if (m_box) { m_box->cx += dx; m_box->cy += dy; sendTransform(); }
        else if (m_tool == "move" || (mods & ModCtrl)) run("layer.nudge", object({{"dx", Json(dx)}, {"dy", Json(dy)}}));
        return true;
    }

    // The shortcuts of the menus, then the tools' letters.
    const Shortcut pressed{vk, mods};
    std::optional<Row> found;
    const auto look = [&](const auto& self, const std::vector<Row>& rows) -> void {
        for (const Row& r : rows) {
            if (!found && !r.key.empty() && shortcut(r.key) == pressed) found = r;
            self(self, r.items);
        }
    };
    for (const Menu& m : m_spec.menus) look(look, m.items);
    if (found) { choose(*found); return true; }
    if (vk == 'T' && mods == (ModCtrl | ModAlt | ModShift) && m_turned && activeLayer()) { act("edit.again", object({{"copy", Json(true)}})); return true; }  // step and repeat
    if (vk == 'T' && mods == (ModCtrl | ModAlt) && activeLayer() && !m_box) { act("edit.transform", object({{"copy", Json(true)}})); return true; }
    if (vk == kBack && photo() && mods == 0) { if (m_info.at("selection").isArray()) run("edit.clear"); else run("layer.delete"); return true; }
    if (vk == kDelete && photo()) { run("layer.delete"); return true; }
    if (mods & (ModCtrl | ModAlt)) return false;
    if (vk == 'F' && photo()) { setScreen((m_screen + 1) % 3); return true; }
    if (vk == 'X') { std::swap(m_front, m_back); setColour(m_front); return true; }
    if (vk == 'D') { m_back = "#FFFFFF"; setColour("#000000"); return true; }
    if (vk == 0xDB || vk == 0xDD) {
        if (mods & ModShift) m_opt.hardness = std::clamp(m_opt.hardness + (vk == 0xDB ? -25.0f : 25.0f), 0.0f, 100.0f);
        else m_opt.size = std::clamp(std::round(m_opt.size * (vk == 0xDB ? 0.85f : 1.18f) + (vk == 0xDB ? -0.5f : 0.5f)), 1.0f, 5000.0f);
        redraw();
        return true;
    }
    if ((vk == 0xBC || vk == 0xBE) && brushes(m_tool)) { brushAct(vk == 0xBC ? "previous" : "next"); return true; }  // , and .
    if (vk >= '0' && vk <= '9') {
        const float v = vk == '0' ? 100.0f : static_cast<float>(vk - '0') * 10;
        const Tool* t = m_spec.tool(m_tool);
        if (t && (m_tool == "brush" || m_tool == "eraser" || m_tool == "stamp")) m_opt.opacity = v;
        else if (photo()) setLayer("opacity", Json(v / 100));
        redraw();
        return true;
    }
    if (m_lent.contains(vk)) return true;  // held down: Windows sends it again and again
    const std::string before = m_tool;
    const auto lend = [&] { if (turnedOn("tools.spring") && m_tool != before) { m_lent[vk] = m_clock; m_lentFrom = before; } };
    for (const Tool& t : m_spec.extra)
        if (t.key.size() == 1 && t.key[0] == vk && t.later.empty()) { setTool(t.id); lend(); return true; }
    const bool cycles = turnedOn("tools.shift") ? (mods & ModShift) != 0 : true;
    for (std::size_t g = 0; g < m_spec.tools.size(); ++g) {
        const auto& group = m_spec.tools[g];
        std::vector<const Tool*> same;
        for (const Tool& t : group)
            if (t.key.size() == 1 && t.key[0] == vk && t.later.empty()) same.push_back(&t);
        if (same.empty()) continue;
        // The letter picks the group's tool; again (or with Shift) the next one in it.
        const std::string shownNow = m_groupTool[static_cast<int>(g)];
        std::size_t i = 0;
        for (std::size_t k = 0; k < same.size(); ++k)
            if (same[k]->id == shownNow) i = k;
        if (cycles && same[i]->id == m_tool && same.size() > 1) i = (i + 1) % same.size();
        setTool(same[i]->id);
        lend();
        return true;
    }
    return false;
}
void Editor::keyUp(int vk) {
    if (vk == 32) { m_space = false; redraw(); }
    if (const auto it = m_lent.find(vk); it != m_lent.end()) {
        const bool held = m_clock - it->second > 280;  // longer than a letter is pressed to choose
        m_lent.erase(it);
        if (held && !m_lentFrom.empty()) setTool(std::exchange(m_lentFrom, {}));
    }
}

void Editor::character(std::uint32_t c) {
    if (c < 32 || c == 127) return;
    if (m_field) {
        Field& f = *m_field;
        if (f.all) { f.text.clear(); f.caret = 0; f.all = false; }
        const std::string s = utf8(c);
        f.text.insert(f.caret, s);
        f.caret += s.size();
        const auto apply = f.apply;
        const std::string t = f.text;
        if (apply) apply(t, false);
        redraw();
    } else if (m_typing && !m_form && !m_style && !m_raw && !m_liquid && !m_gallery) {
        const auto [from, to] = chosen();
        typeIn(utf8(c), from, to);
    }
}

void Editor::tick(double ms) {
    ms = std::clamp(ms, 0.0, 50.0);  // after a long frame motion goes on from where it was seen, it does not jump
    m_clock += ms;
    glide();
    if (!m_drift.empty()) {
        // Most of the way at once and the rest ever slower, by the time that passed: the same on every screen.
        const float k = 1 - std::exp(-static_cast<float>(ms) / 42);
        for (auto it = m_drift.begin(); it != m_drift.end();) {
            *it->first += (it->second - *it->first) * k;
            if (std::fabs(it->second - *it->first) < 0.4f) { *it->first = it->second; it = m_drift.erase(it); } else ++it;
        }
        redraw();
    }
    if (!m_leaving.empty() && m_clock - m_menusLeft > motion::closeMs) { m_leaving.clear(); redraw(); }
    if (m_formLeaving && m_clock - m_formLeft > motion::closeMs) { m_formLeaving.reset(); redraw(); }
    if (!m_toastLeaving.empty() && m_clock - m_toastGone > motion::closeMs) { m_toastLeaving.clear(); redraw(); }
    if (m_sheetLeaving && m_clock - m_sheetLeft > motion::closeMs) { m_sheetLeaving.reset(); redraw(); }
    if (!m_jobs.empty()) { finishJobs(false); redraw(); }
    if (m_pluginSearch.valid()) { placePlugins(); redraw(); }
    if (m_cameraOpens.valid()) { placeCamera(false); redraw(); }
    watchPlugin();
    if (m_about && m_motion) redraw();
    if (std::exchange(m_again, false)) redraw();
    for (m_beat += ms; m_beat >= 15; m_beat = std::max(0.0, m_beat - 16)) beat();  // the clock that calls when nothing moves is not exact
    sendStyle();
    warpingBeat();
    if (m_formDirty && m_form && m_form->changed) {
        m_formDirty = false;
        m_form->changed(*m_form, "");
        redraw();
    }
}

void Editor::beat() {
    ++m_ticks;
    liquidBeat(16);
    if (m_drag.on && m_ticks % 2 == 0 && brushes(m_drag.tool) && photo() && brushAt("buildUp").asBool()) { qd_photo_stroke_hold(photo()); m_stale = true; redraw(); }
    if (m_keepIn > 0 && --m_keepIn == 0) keep();
    if (const double every = settingNumber("file.recovery") * 60000; every > 0 && m_clock - m_safeAt > every && !m_drag.on && !m_box && !m_form && !m_style) { m_safeAt = m_clock; keepSafe(); }
    if (m_toastLeft > 0 && --m_toastLeft == 0) {
        if (m_motion) { m_toastLeaving = std::move(m_toast); m_toastGone = m_clock; }
        m_toast.clear();
        redraw();
    }
    // A tool's group beside it when the pointer rests there, gone when the pointer leaves both.
    if (turnedOn("tools.hover") && m_popups.empty() && !m_held && m_hot.starts_with("tool:") && m_tipWait == 24) {
        for (const Hit& h : m_hits) if (h.id == m_hot && h.hover) { const auto show = h.hover; show(); m_hovered = h.r; break; }
    } else if (m_hovered && !m_popups.empty() && m_inside) {
        const Rect& p = m_popups.front().r;
        const float l = std::min(m_hovered->x, p.x), t = std::min(m_hovered->y, p.y);
        if (p.w > 0 && !inside({l - 4, t - 4, std::max(m_hovered->right(), p.right()) - l + 8, std::max(m_hovered->bottom(), p.bottom()) - t + 8}, m_mouse.x, m_mouse.y)) closeMenus();
    }
    if (m_popups.empty()) m_hovered.reset();
    if (!m_hot.empty() && m_tipFor != m_hot && !m_held && m_popups.empty() && ++m_tipWait >= (m_clock - m_tipSeen < 500 ? 4 : 36)) {
        // The first hint waits until the pointer rests; from one control to the next they follow at once.
        m_tipBorn = m_clock - m_tipSeen < 500 ? -1e9 : m_clock;
        m_tipFor = m_hot;
        redraw();
    }
    if (m_ticks % 7 == 0 && m_extras && m_info.contains("selection") && m_info.at("selection").isArray()) { m_ants = (m_ants + 1) % 8; redraw(); }
    if (m_ticks % 32 == 0 && (m_field || m_typing)) redraw();  // the caret
}

// ---------------------------------------------------------------- colours
void Editor::setColour(const std::string& hex, bool back) {
    if (back) { m_back = hex; redraw(); return; }
    m_front = hex;
    const auto [r8, g8, b8] = rgbOf(hex);
    const double r = r8 / 255.0, g = g8 / 255.0, b = b8 / 255.0, hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    if (d > 0) m_hsb[0] = 60 * (hi == r ? std::fmod((g - b) / d + 6, 6.0) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4);
    if (hi > 0) m_hsb[1] = d / hi;
    m_hsb[2] = hi;
    redraw();
}
void Editor::setHsb(double h, double s, double b) {
    m_hsb = {std::clamp(h, 0.0, 360.0), std::clamp(s, 0.0, 1.0), std::clamp(b, 0.0, 1.0)};
    m_front = hexOfHsb(m_hsb[0], m_hsb[1], m_hsb[2]);
    redraw();
}

// ---------------------------------------------------------------- steps for tests and pictures
std::string Editor::script(const Json& steps) {
    if (!steps.isArray()) return "the script is not a list";
    int n = 0;
    for (const Json& s : steps.asArray()) {
        ++n;
        if (!s.isArray() || s.size() == 0) return "step " + std::to_string(n) + " is not a list";
        const Json::Array& a = s.asArray();
        const std::string what = a[0].asString();
        const auto text = [&](std::size_t i) { return i < a.size() ? a[i].asString() : std::string(); };
        const auto num = [&](std::size_t i) { return i < a.size() ? static_cast<float>(a[i].asNumber()) : 0.0f; };
        const auto args = [&](std::size_t i) { return i < a.size() ? a[i] : Json::object(); };
        const std::string was = std::exchange(m_toast, {});
        if (m_trace) std::fprintf(stderr, "step %d: %s %s\n", n, what.c_str(), text(1).c_str());  // the last line names where a crash was
        bool ok = true;
        const auto frame = [&] { if (m_c) paint(m_painter.canvas(), m_w, m_h); };  // so the next click meets what is on screen now
        if (what == "new") ok = newDocument(static_cast<int>(num(1)), static_cast<int>(num(2)), text(3), "");
        else if (what == "open") { ok = open(text(1)); if (m_cameraOpens.valid()) { placeCamera(true); ok = m_raw.has_value(); } }
        else if (what == "do") ok = run(text(1), args(2));
        else if (what == "act") act(text(1), args(2));
        else if (what == "tool") { setTool(text(1)); ok = m_tool == text(1); }
        else if (what == "drop") {  // a file, on a control by its name or at a point
            float x = num(2), y = num(3);
            if (a.size() == 3) {
                const auto it = std::ranges::find(m_hits, text(2), &Hit::id);
                if (it == m_hits.end()) return "step " + std::to_string(n) + ": there is no control called " + text(2);
                x = it->r.x + it->r.w / 2;
                y = it->r.y + it->r.h / 2;
            }
            drop({text(1)}, x, y);
        }
        else if (what == "save") ok = photo() && qd_photo_save(photo(), text(1).c_str(), 92);
        else if (what == "key") { const Shortcut k = shortcut(text(1)); ok = key(k.key, k.mods); }
        else if (what == "type") { const std::string t = text(1); for (std::size_t i = 0; i < t.size();) { const std::size_t e = after(t, i); std::uint32_t c = static_cast<unsigned char>(t[i]); if (c >= 0xE0) c = (c & 15) << 12 | (static_cast<unsigned char>(t[i + 1]) & 63) << 6 | (static_cast<unsigned char>(t[i + 2]) & 63); else if (c >= 0xC0) c = (c & 31) << 6 | (static_cast<unsigned char>(t[i + 1]) & 63); character(c); i = e; } }
        else if (what == "click" || what == "drag" || what == "hover") {
            Mouse m{num(1), num(2)};
            if (what == "hover") { mouseMove(m, false); m_tipFor = m_hot; }
            else {
                mouseMove(m, false);
                mouseDown(m);
                if (what == "drag") {
                    const float x0 = m.x, y0 = m.y;
                    for (int i = 1; i <= 12; ++i) { m.x = x0 + (num(3) - x0) * static_cast<float>(i) / 12; m.y = y0 + (num(4) - y0) * static_cast<float>(i) / 12; mouseMove(m, true); }
                }
                mouseUp(m);
            }
        } else if (what == "wheel") {  // x, y, turns, and the keys held: "Ctrl+"
            const std::string held = text(4);
            const auto with = [&](const char* k) { return held.find(k) != std::string::npos; };
            wheel(num(1), num(2), num(3), (with("Ctrl") ? ModCtrl : 0u) | (with("Shift") ? ModShift : 0u) | (with("Alt") ? ModAlt : 0u));
        } else if (what == "double") {  // the second press of a double click, as Windows sends it
            Mouse m{num(1), num(2)};
            if (a.size() == 2) {  // or on a control by its name
                const auto it = std::ranges::find(m_hits, text(1), &Hit::id);
                if (it == m_hits.end()) return "step " + std::to_string(n) + ": there is no control called " + text(1);
                m.x = it->r.x + it->r.w / 4;
                m.y = it->r.y + it->r.h / 2;
            }
            mouseMove(m, false);
            mouseDown(m);
            mouseUp(m);
            frame();
            m.twice = true;
            mouseDown(m);
            m.twice = false;
            mouseUp(m);
        } else if (what == "pull") {  // a control by its name, dragged this far; "hold" leaves the button down
            const auto it = std::ranges::find(m_hits, text(1), &Hit::id);
            ok = it != m_hits.end();
            if (!ok) m_toast = "there is no control called " + text(1);
            else {
                Mouse m{it->r.x + it->r.w / 2, it->r.y + it->r.h / 2};
                const float x0 = m.x, y0 = m.y;
                mouseMove(m, false);
                mouseDown(m);
                for (int i = 1; i <= 8; ++i) { m.x = x0 + num(2) * static_cast<float>(i) / 8; m.y = y0 + num(3) * static_cast<float>(i) / 8; mouseMove(m, true); frame(); }
                if (text(4) != "hold") mouseUp(m);
            }
        } else if (what == "wait") {  // milliseconds of motion, as it happens
            for (float t = 0; t < num(1); t += 16) { tick(16); frame(); }
        } else if (what == "press") {  // a control by its name
            const auto it = std::ranges::find(m_hits, text(1), &Hit::id);
            ok = it != m_hits.end();
            if (ok) { const Mouse m{it->r.x + it->r.w / 2, it->r.y + it->r.h / 2}; mouseDown(m); mouseUp(m); }
            else m_toast = "there is no control called " + text(1);
        } else return "step " + std::to_string(n) + ": unknown step \"" + what + "\"";
        if (!ok) return "step " + std::to_string(n) + " (" + what + " " + text(1) + "): " + (m_toast.empty() ? std::string("did not work") : m_toast);
        if (m_toast.empty()) m_toast = was;
        tick();
        if (what != "wait") finishJobs(true);
        if (m_motion && what != "wait") settle();
        frame();
    }
    return {};
}

}  // namespace foto

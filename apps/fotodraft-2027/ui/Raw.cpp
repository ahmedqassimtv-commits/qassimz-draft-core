// FotoDraft 2027 - the Raw window: a layer developed as a photograph. The picture at the left as the engine makes
// it from the settings, at the right the histogram, the panels, and the strip that goes from one kind of work to the next.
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
#include <memory>
#include <optional>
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
constexpr float kSide = 330, kStrip = 44, kTop = 40, kFoot = 48;
constexpr std::array<std::pair<const char*, const char*>, 10> kPanels{{{"light", "Light"}, {"color", "Color"}, {"effects", "Effects"}, {"curve", "Curve"}, {"mixer", "Color Mixer"}, {"grading", "Color Grading"}, {"detail", "Detail"}, {"optics", "Optics"}, {"blur", "Lens Blur"}, {"calibration", "Calibration"}}};
constexpr std::array<std::pair<const char*, const char*>, 5> kGlows{{{"bloom", "Bloom"}, {"diffusion", "Diffusion"}, {"halation", "Halation"}, {"motion", "Motion"}, {"streak", "Streak"}}};
constexpr std::array<std::pair<const char*, const char*>, 3> kEdges{{{"highlights", "Highlight Priority"}, {"colour", "Color Priority"}, {"paint", "Paint Overlay"}}};
constexpr std::array<std::pair<const char*, const char*>, 8> kHues{{{"red", "Reds"}, {"orange", "Oranges"}, {"yellow", "Yellows"}, {"green", "Greens"}, {"aqua", "Aquas"}, {"blue", "Blues"}, {"purple", "Purples"}, {"magenta", "Magentas"}}};
constexpr std::array<float, 8> kHueAt{0, 30, 60, 120, 180, 240, 275, 315};
constexpr std::array<std::pair<const char*, const char*>, 4> kWheels{{{"shadow", "Shadows"}, {"mid", "Midtones"}, {"high", "Highlights"}, {"all", "Global"}}};
struct Ready { const char *group, *name, *raw; };
constexpr std::array<Ready, 30> kReady{{
    {"Color", "Natural", R"({"values":{"contrast":8,"highlights":-20,"shadows":18,"vibrance":14,"clarity":4}})"},
    {"Color", "Bright", R"({"values":{"exposure":0.35,"contrast":-6,"highlights":-28,"shadows":34,"whites":10,"vibrance":16}})"},
    {"Color", "High Contrast", R"({"values":{"contrast":34,"highlights":-16,"shadows":10,"whites":14,"blacks":-22,"clarity":10,"vibrance":10}})"},
    {"Color", "Matte", R"({"values":{"contrast":-10,"highlights":-30,"saturation":-10,"vibrance":8},"curves":{"all":[[0,30],[64,70],[190,198],[255,240]]}})"},
    {"Color", "Warm Contrast", R"({"values":{"temp":14,"contrast":22,"highlights":-24,"shadows":12,"vibrance":14}})"},
    {"Color", "Vivid", R"({"values":{"contrast":18,"highlights":-30,"shadows":22,"vibrance":42,"saturation":6,"dehaze":8}})"},
    {"Creative", "Teal and Orange", R"({"values":{"contrast":14,"shadow.hue":200,"shadow.saturation":28,"high.hue":36,"high.saturation":24,"saturation.orange":14,"hue.blue":-28,"saturation.green":-30}})"},
    {"Creative", "Golden Evening", R"({"values":{"temp":18,"tint":4,"highlights":-34,"shadows":18,"high.hue":42,"high.saturation":26,"shadow.hue":22,"shadow.saturation":12,"glow":18,"glowWarmth":40}})"},
    {"Creative", "Cold Morning", R"({"values":{"temp":-18,"contrast":-8,"dehaze":-8,"saturation":-14,"shadow.hue":214,"shadow.saturation":18,"high.hue":200,"high.saturation":8}})"},
    {"Creative", "Faded Film", R"({"values":{"contrast":-14,"saturation":-16,"grain":22,"grainSize":28,"shadow.hue":168,"shadow.saturation":12,"high.hue":48,"high.saturation":12},"curves":{"all":[[0,26],[70,66],[180,190],[255,236]]}})"},
    {"Creative", "Night Street", R"({"values":{"exposure":-0.2,"contrast":26,"highlights":-40,"shadows":22,"temp":-10,"hue.yellow":-30,"shadow.hue":226,"shadow.saturation":24,"glow":26},"glow":"halation"})"},
    {"Creative", "Dream", R"({"values":{"clarity":-26,"texture":-14,"highlights":-10,"vibrance":10,"glow":46,"glowSpread":70},"glow":"diffusion"})"},
    {"B&W", "Neutral", R"({"grey":true,"values":{"contrast":10}})"},
    {"B&W", "High Contrast", R"({"grey":true,"values":{"contrast":44,"whites":18,"blacks":-28,"clarity":18}})"},
    {"B&W", "Dark Sky", R"({"grey":true,"values":{"contrast":18,"grey.blue":-62,"grey.aqua":-48,"grey.orange":22,"grey.yellow":14}})"},
    {"B&W", "Portrait", R"({"grey":true,"values":{"contrast":6,"grey.red":18,"grey.orange":30,"clarity":-8,"shadows":14}})"},
    {"B&W", "Old Print", R"({"grey":true,"values":{"contrast":-6,"grain":30,"all.hue":38,"all.saturation":18,"vignette":-18},"curves":{"all":[[0,20],[128,130],[255,238]]}})"},
    {"Curve", "Lift Shadows", R"({"curves":{"all":[[0,0],[48,66],[128,136],[255,255]]}})"},
    {"Curve", "Medium Contrast", R"({"curves":{"all":[[0,0],[64,54],[128,130],[192,202],[255,255]]}})"},
    {"Curve", "Strong Contrast", R"({"curves":{"all":[[0,0],[64,44],[128,132],[192,212],[255,255]]}})"},
    {"Curve", "Flat", R"({"curves":{"all":[[0,16],[64,76],[192,182],[255,240]]}})"},
    {"Grain", "Light", R"({"values":{"grain":14,"grainSize":20,"grainRough":40}})"},
    {"Grain", "Medium", R"({"values":{"grain":28,"grainSize":25,"grainRough":50}})"},
    {"Grain", "Heavy", R"({"values":{"grain":52,"grainSize":36,"grainRough":60}})"},
    {"Sharpening", "Light", R"({"values":{"sharpen":35,"sharpenMask":30}})"},
    {"Sharpening", "Medium", R"({"values":{"sharpen":65,"sharpenMask":20}})"},
    {"Sharpening", "Strong", R"({"values":{"sharpen":105,"sharpenRadius":1.2,"sharpenDetail":35}})"},
    {"Vignetting", "Light", R"({"values":{"vignette":-14}})"},
    {"Vignetting", "Medium", R"({"values":{"vignette":-28}})"},
    {"Vignetting", "Strong", R"({"values":{"vignette":-46,"vignetteFeather":60}})"},
}};

template <std::size_t N>
const char* nameOf(const std::array<std::pair<const char*, const char*>, N>& list, std::string_view id) { for (const auto& [k, n] : list) if (id == k) return n; return list.front().second; }
Color hueColour(float h, float s = 1, float v = 1) {  // degrees
    h = std::fmod(std::fmod(h, 360.0f) + 360, 360.0f) / 60;
    const float c = v * s, x = c * (1 - std::fabs(std::fmod(h, 2.0f) - 1)), m = v - c;
    const std::array<std::array<float, 3>, 6> t{{{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}}};
    const auto& q = t[static_cast<std::size_t>(h) % 6];
    const auto b = [&](float k) { return static_cast<std::uint32_t>(std::lround((k + m) * 255)); };
    return {b(q[0]) << 24 | b(q[1]) << 16 | b(q[2]) << 8 | 0xFFu};
}
std::filesystem::path beside(const std::string& settings, const char* name) { return std::filesystem::path(std::u8string(settings.begin(), settings.end())).parent_path() / name; }
bool same(const Json& a, const Json& b) { return a.dump(0) == b.dump(0); }
std::string shotOf(const Json& c) {  // what the camera was, and how it was set
    if (!c.isObject() || c.asObject().empty()) return {};
    std::string s, dot = "  \u2022  ";
    const std::string maker = c.at("maker").asString(), model = c.at("model").asString();
    s = dot + (maker.empty() ? model : maker + " " + model);
    if (const double v = c.at("iso").asNumber(); v > 0) s += dot + "ISO " + trimmed(v, 0);
    if (const double v = c.at("shutter").asNumber(); v > 0) s += dot + (v < 0.4 ? "1/" + trimmed(std::round(1 / v), 0) : trimmed(v, 1)) + " s";
    if (const double v = c.at("aperture").asNumber(); v > 0) s += dot + "f/" + trimmed(v, 1);
    if (const double v = c.at("focal").asNumber(); v > 0) s += dot + trimmed(v, 0) + " mm";
    return s;
}
}  // namespace

void Editor::RawGone::operator()(qd_photo_raw* p) const { qd_photo_raw_close(p); }

// ---------------------------------------------------------------- opening and closing
void Editor::openRaw() {
    finishTool(true);
    if (!photo()) return;
    if (!m_rawTable.isObject()) if (auto j = Json::parse(qd_photo_raw_values_json())) m_rawTable = std::move(*j);
    RawWork w;
    w.from.reset(qd_photo_raw_open(photo()));
    if (!w.from) { fails(); return; }
    qd_photo_raw_area(w.from.get(), w.area.data());
    w.now = m_smartAt >= 0 && m_smartArgs.at("raw").isObject() ? m_smartArgs.at("raw") : Json::object();
    w.born = m_clock;
    m_raw.emplace(std::move(w));
    closeMenus();
    m_flyout.clear();
    if (m_rawKept.isNull()) recallRaw();
    redraw();
}
void Editor::closeRaw(bool keep) {
    if (!m_raw) return;
    const SmartDone done{*this};
    finishField(true);
    const Json now = m_raw->now;
    if (!m_raw->path.empty()) {  // a new picture, which is saved under a name of its own
        const std::string path = m_raw->path;
        if (keep) {
            keepBeside();
            qd_photo* p = qd_photo_raw_make(m_raw->from.get(), now.dump(0).c_str(), "Background");
            if (!p) { fails(); return; }
            m_raw.reset();
            addDoc(p, fileOf(path), {});
            remember(path);
        } else m_raw.reset();
        m_stale = true;
        redraw();
        return;
    }
    m_raw.reset();
    m_stale = true;
    redraw();
    if (!keep || now.asObject().empty()) return;
    const Json args = object({{"raw", now}});
    if (!run("filter.raw", args)) return;
    m_rawLast = now;
    m_lastFilter = "filter.raw";
    m_lastFilterArgs = args;
}
void Editor::recallRaw() {
    m_rawKept = Json::array();
    if (m_paths.settings.empty()) return;
    std::ifstream in(beside(m_paths.settings, "raw-presets.json"), std::ios::binary);
    if (in) if (auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}))) { if (j->isArray()) m_rawKept = std::move(*j); else { m_rawKept = j->at("presets").isArray() ? j->at("presets") : Json::array(); if (j->at("liked").isArray()) m_rawLiked = j->at("liked"); } }
}
void Editor::keepRaw() {
    if (m_paths.settings.empty()) return;
    std::error_code e;
    const auto to = beside(m_paths.settings, "raw-presets.json");
    std::filesystem::create_directories(to.parent_path(), e);
    auto half = to;
    half += ".new";
    { std::ofstream out(half, std::ios::binary | std::ios::trunc); out << object({{"presets", m_rawKept}, {"liked", m_rawLiked}}).dump(0); if (!out.flush()) return; }
    std::filesystem::rename(half, to, e);
}

// ---------------------------------------------------------------- the settings
const Json& Editor::rawEntry(std::string_view id, bool mask) const {
    static const Json none;
    if (m_raw && !mask && id == "kelvin") return m_raw->kelvinRow;
    if (m_raw && !mask && id == "whiteTint") return m_raw->tintRow;
    for (const Json& v : m_rawTable.at(mask ? "mask" : "whole").asArray()) if (v.at("id").asString() == id) return v;
    return none;
}
Json* Editor::rawMask() { return m_raw && m_raw->mask >= 0 && m_raw->now.contains("masks") && static_cast<std::size_t>(m_raw->mask) < m_raw->now.at("masks").size() ? &m_raw->now["masks"].asArray()[static_cast<std::size_t>(m_raw->mask)] : nullptr; }
double Editor::rawNumber(const std::string& id, bool mask) {
    if (!mask && (id == "kelvin" || id == "whiteTint")) return m_raw->now.at("white").at(id == "kelvin" ? "kelvin" : "tint").asNumber(rawEntry(id, false).at("start").asNumber());
    const Json* from = mask ? rawMask() : &m_raw->now;
    return from && from->at("values").contains(id) ? from->at("values").at(id).asNumber() : rawEntry(id, mask).at("start").asNumber();
}
// Every change goes through here: a step that can be taken back, and while a control is held only one.
void Editor::rawChange(const std::function<void(Json&)>& change, bool live) {
    if (!m_raw) return;
    RawWork& w = *m_raw;
    if (!w.held) { w.before.push_back(w.now); if (w.before.size() > 200) w.before.erase(w.before.begin()); w.after.clear(); }
    w.held = live;
    change(w.now);
    if (!live && !w.before.empty() && same(w.before.back(), w.now)) w.before.pop_back();
    redraw();
}
void Editor::rawSet(const std::string& id, double v, bool live, bool mask) {
    const double start = rawEntry(id, mask).at("start").asNumber();
    if (!mask && (id == "kelvin" || id == "whiteTint")) {
        const double k = id == "kelvin" ? v : rawNumber("kelvin"), t = id == "whiteTint" ? v : rawNumber("whiteTint");
        rawChange([&](Json& now) { if (k == m_raw->kelvinRow.at("start").asNumber() && t == m_raw->tintRow.at("start").asNumber()) now.asObject().erase("white"); else now["white"] = object({{"kelvin", Json(k)}, {"tint", Json(t)}}); }, live);
        return;
    }
    rawChange([&](Json& now) {
        Json* to = mask ? rawMask() : &now;
        if (!to) return;
        Json& values = (*to)["values"];
        if (!values.isObject()) values = Json::object();
        if (v == start) values.asObject().erase(id); else values[id] = Json(v);
        if (!mask && values.asObject().empty()) now.asObject().erase("values");
    }, live);
}
void Editor::rawTake(const Json& settings, bool over) {  // a preset: its values over the ones there are, or in place of all
    rawChange([&](Json& now) {
        if (!over) { now = settings; return; }
        for (const auto& [k, v] : settings.asObject()) {
            if (k != "values") { now[k] = v; continue; }
            if (!now.at("values").isObject()) now["values"] = Json::object();
            for (const auto& [id, n] : v.asObject()) now["values"][id] = n;
        }
    }, false);
}
bool Editor::rawKey(int vk, unsigned mods) {
    RawWork& w = *m_raw;
    if (m_form) return false;
    if (vk == 27) { closeRaw(false); return true; }
    if (vk == 13) { closeRaw(true); return true; }
    if ((mods & ModCtrl) && vk == 'Z') {
        auto &from = mods & ModShift ? w.after : w.before, &to = mods & ModShift ? w.before : w.after;
        if (from.empty()) return true;
        to.push_back(std::move(w.now));
        w.now = std::move(from.back());
        from.pop_back();
        if (!rawMask()) w.mask = -1;
        redraw();
        return true;
    }
    if (mods & ModCtrl) {
        if (vk == '0') w.zoom = 0;
        else if (vk == '1') { rawZoom(1 / m_c->scale().factor(), m_raw->view.w / 2, m_raw->view.h / 2); }
        else if (vk == 0xBB) rawZoom(rawScale() * 1.5, w.view.w / 2, w.view.h / 2);
        else if (vk == 0xBD) rawZoom(rawScale() / 1.5, w.view.w / 2, w.view.h / 2);
        redraw();
        return true;
    }
    switch (vk) {
    case 'Q': w.compare = (w.compare + 1) % 4; break;
    case 'P': if (mods & ModShift) w.page = "presets"; else w.whole = !w.whole; break;
    case 'U': w.darkClip = !w.darkClip; break;
    case 'O': w.lightClip = !w.lightClip; break;
    case 'E': w.page = "edit"; break;
    case 'C': w.page = "crop"; break;
    case 'M': w.page = "masks"; break;
    case 'W': if (mods & ModShift) w.page = "masks"; break;
    case 'B': w.page = "remove"; break;
    case 'K': case 'L': case 'R': w.page = "masks"; rawMaskAct(vk == 'K' ? "new:brush" : vk == 'L' ? "new:linear" : "new:radial"); break;
    case 'I': w.tool = w.tool == "neutral" ? "" : "neutral"; break;
    case 'V': w.grid = !w.grid; break;
    case 'Y': w.overlay = !w.overlay; break;
    case 46: case 8: if (w.page == "masks" && rawMask()) rawMaskAct("delete"); else if (w.page == "remove" || w.page == "eye") rawFixGone(); break;
    default: break;
    }
    redraw();
    return true;  // nothing under this window hears a key
}

// ---------------------------------------------------------------- the picture
double Editor::rawScale() const {  // design pixels to one of the document
    const RawWork& w = *m_raw;
    if (w.zoom > 0) return w.zoom;
    const double wide = w.compare == 2 ? (w.view.w - 12) / 2.0 : w.view.w;
    return std::max(1e-4, std::min({(wide - 32) / w.area[2], (w.view.h - 32) / static_cast<double>(w.area[3]), 4.0}));
}
void Editor::rawZoom(double to, float x, float y) {  // the place under x, y of the view stays there
    RawWork& w = *m_raw;
    const double was = rawScale();
    to = std::clamp(to, 0.02, 32.0);
    const auto [ox, oy] = rawCorner();
    const double px = (x - ox) / was, py = (y - oy) / was;
    w.zoom = to;
    w.panX = x - px * to;
    w.panY = y - py * to;
    redraw();
}
std::array<double, 2> Editor::rawCorner() const {  // of the picture, in the view
    const RawWork& w = *m_raw;
    const double k = rawScale(), wide = w.compare == 2 ? (w.view.w - 12) / 2.0 : w.view.w;
    const auto keep = [](double pan, double size, double room) { return size <= room ? (room - size) / 2 : std::clamp(pan, room - size - 40, 40.0); };
    if (w.zoom <= 0) return {(wide - w.area[2] * k) / 2, (w.view.h - w.area[3] * k) / 2};
    return {keep(w.panX, w.area[2] * k, wide), keep(w.panY, w.area[3] * k, w.view.h)};
}
std::array<double, 2> Editor::rawAt(float x, float y) const {  // of the document, from the window
    const auto o = rawCorner();
    const double k = rawScale(), wide = (m_raw->view.w - 12) / 2.0;
    double vx = x - m_raw->view.x;
    if (m_raw->compare == 2 && vx > wide + 6) vx -= wide + 12;
    return {m_raw->area[0] + (vx - o[0]) / k, m_raw->area[1] + (y - m_raw->view.y - o[1]) / k};
}
std::array<float, 2> Editor::rawTo(double x, double y) const {
    const auto o = rawCorner();
    const double k = rawScale(), side = m_raw->compare == 2 ? (m_raw->view.w + 12) / 2.0 : 0;
    return {static_cast<float>(m_raw->view.x + side + o[0] + (x - m_raw->area[0]) * k), static_cast<float>(m_raw->view.y + o[1] + (y - m_raw->area[1]) * k)};
}
// The picture by some settings into a part of the view, made anew only when something about it changed.
void Editor::rawPicture(RawShot& shot, const Json& settings, const Rect& r, double fromX, double fromY, bool counts, int show) {
    RawWork& w = *m_raw;
    // While a control is held the picture may be coarser, so that it follows the hand; it is sharp again when it is let go.
    const double f = m_c->scale().factor() * (w.held && w.slow && m_motion ? 0.5 : 1.0);
    const int pw = std::max(1, static_cast<int>(r.w * f)), ph = std::max(1, static_cast<int>(r.h * f));
    const std::string key = settings.dump(0) + "|" + trimmed(fromX, 3) + "," + trimmed(fromY, 3) + "," + trimmed(rawScale() * f, 6) + "," + std::to_string(pw) + "x" + std::to_string(ph) + "," + std::to_string(show);
    if (shot.key != key) {
        shot.key = key;
        shot.px.width = pw;
        shot.px.height = ph;
        shot.px.rgba.assign(static_cast<std::size_t>(pw) * ph * 4, 0);
        const auto began = Flow::Clock::now();
        if (!qd_photo_raw_draw(w.from.get(), settings.dump(0).c_str(), fromX, fromY, rawScale() * f, pw, ph, show, shot.px.rgba.data(), counts ? w.counts.data() : nullptr)) fails();
        if (!w.held) w.slow = std::chrono::duration<double, std::milli>(Flow::Clock::now() - began).count() > 14;
        ++shot.stamp;
        if (w.darkClip || w.lightClip) shot.marked.clear();
    }
    const std::string how = std::string(w.darkClip ? "d" : "") + (w.lightClip ? "l" : "") + std::to_string(w.only) + key;
    const std::vector<std::uint8_t>* px = &shot.px.rgba;
    if (w.only == 1 || w.only == 2) {  // only what is lost: each colour at its end
        if (shot.marked != how) {
            shot.marked = how;
            shot.flags = shot.px.rgba;
            for (std::size_t i = 0; i < shot.flags.size(); ++i) if (i % 4 != 3) shot.flags[i] = w.only == 1 ? (shot.flags[i] == 255 ? 255 : 0) : (shot.flags[i] == 0 ? 0 : 255);
        }
        px = &shot.flags;
    } else if (w.darkClip || w.lightClip) {
        if (shot.marked != how) {
            shot.marked = how;
            shot.flags = shot.px.rgba;
            for (std::size_t i = 0; i < shot.flags.size(); i += 4) {
                std::uint8_t* p = shot.flags.data() + i;
                if (p[3] < 128) continue;
                const bool dark = std::max({p[0], p[1], p[2]}) == 0, light = std::min({p[0], p[1], p[2]}) == 255;
                if (w.lightClip && light) { p[1] = p[2] = 0; } else if (w.darkClip && dark) p[2] = 255;
            }
        }
        px = &shot.flags;
    }
    m_c->drawImage(px->data(), pw, ph, pw * 4, r);
}
void Editor::rawView(const Rect& r) {
    RawWork& w = *m_raw;
    m_c->fillRect(r, C::pasteboard);
    w.view = r;
    const double k = rawScale();
    const auto o = rawCorner();
    const Json made = w.whole ? w.now : Json::object(), plain = Json::object();
    const int show = w.only == 3 ? -1 : (w.page == "remove" && w.dust) ? -100 - static_cast<int>(w.dustFaint) : w.page == "masks" && w.overlay && w.whole ? w.mask + 1 : 0;
    // The part of the picture that a part of the view holds.
    const auto part = [&](Rect area) {
        const float l = std::max(area.x, static_cast<float>(area.x + o[0])), t = std::max(area.y, static_cast<float>(area.y + o[1]));
        const float right = std::min(area.right(), static_cast<float>(area.x + o[0] + w.area[2] * k)), bottom = std::min(area.bottom(), static_cast<float>(area.y + o[1] + w.area[3] * k));
        return Rect{std::ceil(l), std::ceil(t), std::max(1.0f, std::floor(right) - std::ceil(l)), std::max(1.0f, std::floor(bottom) - std::ceil(t))};  // whole dots, all of them of the picture
    };
    const auto draw = [&](RawShot& shot, const Json& settings, const Rect& area, const Rect& in, bool counts, int over_) {
        m_c->pushClip(in);
        dotted(in);
        rawPicture(shot, settings, in, w.area[0] + (in.x - area.x - o[0]) / k, w.area[1] + (in.y - area.y - o[1]) / k, counts, over_);
        m_c->popClip();
    };
    const auto tag = [&](const char* s, float x, float y) { const float tw = measure(s, 11, 600) + 14; m_c->fillRoundRect({x, y, tw, 20}, 4, C::badge); text(s, {x, y, tw, 20}, 11, C::textStrong, 600, 1); };
    if (w.compare == 2) {
        const float half = (r.w - 12) / 2;
        const Rect a{r.x, r.y, half, r.h}, b{r.x + half + 12, r.y, half, r.h};
        draw(w.was, plain, a, part(a), false, 0);
        draw(w.shot, made, b, part(b), true, show);
        tag("Before", a.x + 12, a.y + 12);
        tag("After", b.x + 12, b.y + 12);
    } else {
        const Rect in = part(r);
        if (w.compare == 3) { draw(w.was, plain, r, in, false, 0); tag("Before", r.x + 12, r.y + 12); }
        else draw(w.shot, made, r, in, true, show);
        if (w.compare == 1) {  // one picture, before it at the left of the line
            const float x = in.x + in.w * w.split;
            m_c->pushClip({r.x, r.y, std::max(0.0f, x - r.x), r.h});
            draw(w.was, plain, r, in, false, 0);
            m_c->popClip();
            m_c->fillRect({x - 0.5f, in.y, 1, in.h}, C::white);
            tag("Before", in.x + 12, r.y + 12);
            tag("After", in.right() - 52, r.y + 12);
        }
        if (w.grid) for (int i = 1; i < 12; ++i) { const float t = static_cast<float>(i) / 12; m_c->fillRect({in.x + in.w * t, in.y, 1, in.h}, C::rulerMinor); m_c->fillRect({in.x, in.y + in.h * t, in.w, 1}, C::rulerMinor); }
    }
    // The histogram is of the whole picture, also where only a part of it is seen or it is seen as it was.
    if (const Rect in = part(r); w.compare == 3 || in.w + 2 < w.area[2] * k || in.h + 2 < w.area[3] * k) {
        const std::string key = made.dump(0);
        if (w.counted != key) {
            w.counted = key;
            const double q = std::min(1.0, 320.0 / std::max(w.area[2], w.area[3]));
            const int cw = std::max(1, static_cast<int>(w.area[2] * q)), ch = std::max(1, static_cast<int>(w.area[3] * q));
            std::vector<std::uint8_t> px(static_cast<std::size_t>(cw) * ch * 4);
            (void)qd_photo_raw_draw(w.from.get(), key.c_str(), w.area[0], w.area[1], q, cw, ch, 0, px.data(), w.counts.data());
        }
    } else w.counted.clear();
    Hit& h = hit(r, "raw:view", rawCursor());
    h.down = [this](const Mouse& m) { rawDown(m); };
    h.drag = [this](const Mouse& m) { rawDrag(m); };
    h.up = [this](const Mouse& m) { rawUp(m); };
    h.wheel = [this](float t) { rawZoom(rawScale() * std::pow(1.2, t), m_mouse.x - m_raw->view.x, m_mouse.y - m_raw->view.y); };
    if (w.compare == 1) {
        const Rect in = part(r);
        const float x = in.x + in.w * w.split;
        Hit& s = hit({x - 6, in.y, 12, in.h}, "raw:split", Cursor::SizeWE);
        s.drag = [this, in](const Mouse& m) { m_raw->split = std::clamp((m.x - in.x) / in.w, 0.0f, 1.0f); redraw(); };
    }
    if (w.page == "masks" && w.compare != 3) rawHandles();
    if ((w.page == "remove" || w.page == "eye") && w.compare != 3) rawFixDraw();
    if (w.page == "crop" && w.upright == "guided" && w.compare != 3) rawGuideDraw();
}
void Editor::dotted(const Rect& r) {  // the squares that say nothing is there
    m_c->fillRect(r, C::white);
    constexpr float s = 8;
    if (r.w * r.h > 4e6f) return;
    for (float y = r.y; y < r.bottom(); y += s) for (float x = r.x + (static_cast<int>((y - r.y) / s) % 2 ? s : 0); x < r.right(); x += 2 * s) m_c->fillRect({x, y, std::min(s, r.right() - x), std::min(s, r.bottom() - y)}, C::gutterLight);
}

// ---------------------------------------------------------------- the pointer on it
Cursor Editor::rawCursor() const {
    const RawWork& w = *m_raw;
    if (m_space) return Cursor::Hand;
    if (w.tool == "zoom" || w.tool == "neutral" || w.tool == "point" || w.tool == "colour" || w.tool.starts_with("pull:")) return Cursor::Cross;
    if ((w.page == "remove" || w.page == "eye") && w.tool != "hand") return Cursor::None;
    if (w.page == "crop" && w.upright == "guided" && w.tool != "hand") return Cursor::Cross;
    if (w.page == "masks" && w.mask >= 0 && w.now.contains("masks") && w.tool != "hand") {
        const Json& m = w.now.at("masks").asArray()[static_cast<std::size_t>(w.mask)];
        const std::string kind = (w.part >= 0 && static_cast<std::size_t>(w.part) < m.at("parts").size() ? m.at("parts").asArray()[static_cast<std::size_t>(w.part)] : m).at("kind").asString();
        if (kind == "brush") return Cursor::None;
        if (kind == "linear" || kind == "radial") return Cursor::Cross;
    }
    return Cursor::Hand;
}
void Editor::rawDown(const Mouse& m) {
    RawWork& w = *m_raw;
    const auto p = rawAt(m.x, m.y);
    w.pressX = m.x;
    w.pressY = m.y;
    w.pull = "";
    w.panFrom = rawCorner();
    if (m_space || m.button == 2) { w.pull = "pan"; return; }
    const auto ask = [&](const char* what) { auto j = Json::parse(qd_photo_raw_ask(w.from.get(), what, w.now.dump(0).c_str(), object({{"x", Json(p[0])}, {"y", Json(p[1])}}).dump(0).c_str())); return j ? *j : Json(); };
    if (w.tool == "neutral") {
        const Json j = ask("neutral");
        if (j.isObject()) rawChange([&](Json& now) { now = j; }, false); else fails();
        w.tool.clear();
        return;
    }
    if (w.tool == "point" || w.tool == "colour") {
        const Json j = ask("colour");
        if (!j.isObject()) { fails(); return; }
        if (w.tool == "colour") { if (Json* k = rawShape()) rawChange([&](Json&) { (*k)["colour"] = j.at("rgb"); }, false); }
        else if (w.now.at("spots").size() < 8) {
            rawChange([&](Json& now) { if (!now.at("spots").isArray()) now["spots"] = Json::array(); now["spots"].push(object({{"hsl", j.at("hsl")}, {"hue", Json(0)}, {"saturation", Json(0)}, {"luminance", Json(0)}, {"variance", Json(0)}, {"range", Json(0.5)}})); }, false);
            w.spot = static_cast<int>(w.now.at("spots").size()) - 1;
        } else say("Eight colours are the most");
        w.tool.clear();
        return;
    }
    if (w.tool.starts_with("pull:")) {  // up and down on the picture moves the slider of what is under the pointer
        const Json j = ask("colour");
        const auto& hsl = j.at("hsl").asArray();
        if (hsl.size() < 3) return;
        const std::string what = w.tool.substr(5);
        if (what == "curve") { const double l = hsl[2].asNumber() * 100; w.pull = "value:" + std::string(l < rawNumber("split1") ? "curveShadows" : l < rawNumber("split2") ? "curveDarks" : l < rawNumber("split3") ? "curveLights" : "curveHighlights"); }
        else {
            const auto hue = static_cast<float>(hsl[0].asNumber() * 360);
            std::size_t best = 0;
            float least = 1e9f;
            for (std::size_t i = 0; i < 8; ++i) { float d = std::fabs(hue - kHueAt[i]); d = std::min(d, 360 - d); if (d < least) { least = d; best = i; } }
            w.pull = "value:" + what + "." + kHues[best].first;
        }
        w.pullFrom = rawNumber(w.pull.substr(6));
        return;
    }
    if (w.tool == "zoom") { rawZoom(rawScale() * (m.mods & ModAlt ? 1 / 1.6 : 1.6), m.x - w.view.x, m.y - w.view.y); return; }
    if ((w.page == "remove" || w.page == "eye") && w.tool != "hand") { if (w.compare != 3 && rawFixDown(m)) return; }
    if (w.page == "crop" && w.upright == "guided" && w.tool != "hand") {
        if (w.now.at("guides").size() < 4) { w.pull = "guide"; w.pullX = p[0]; w.pullY = p[1]; } else say("Four lines are the most");
        return;
    }
    if (Json* k = w.page == "masks" && w.tool != "hand" ? rawShape() : nullptr) {
        const std::string kind = k->at("kind").asString();
        if (kind == "brush") {
            w.pull = "brush";
            rawChange([&](Json&) {
                if (!k->at("strokes").isArray()) (*k)["strokes"] = Json::array();
                Json line = Json::array();
                line.push(Json(p[0]));
                line.push(Json(p[1]));
                (*k)["strokes"].push(object({{"points", line}, {"size", Json(w.brush)}, {"feather", Json(w.brushFeather)}, {"flow", Json(w.brushFlow)}, {"erase", Json(w.erase != ((m.mods & ModAlt) != 0))}}));
            }, true);
            return;
        }
        if (kind == "linear" || kind == "radial") {
            const auto& a = k->at("from").asArray();
            const auto& b = k->at("to").asArray();
            w.start = *k;
            const bool made = a.size() > 1 && b.size() > 1 && (a[0].asNumber() != b[0].asNumber() || a[1].asNumber() != b[1].asNumber());
            const auto near_ = [&](double x, double y) { const auto s = rawTo(x, y); return std::hypot(s[0] - m.x, s[1] - m.y) < 10; };
            if (made && near_(b[0].asNumber(), b[1].asNumber())) w.pull = "to";
            else if (made && near_(a[0].asNumber(), a[1].asNumber())) w.pull = "from";
            else if (made && kind == "linear" && near_((a[0].asNumber() + b[0].asNumber()) / 2, (a[1].asNumber() + b[1].asNumber()) / 2)) w.pull = "from";
            else if (made && kind == "radial" && [&] { const double dx = p[0] - a[0].asNumber(), dy = p[1] - a[1].asNumber(); return std::hypot(dx / std::max(1.0, std::fabs(b[0].asNumber() - a[0].asNumber())), dy / std::max(1.0, std::fabs(b[1].asNumber() - a[1].asNumber()))) < 1; }()) w.pull = "from";
            else { w.pull = "new"; w.pullX = p[0]; w.pullY = p[1]; }
            return;
        }
    }
    w.pull = "pan";
}
void Editor::rawDrag(const Mouse& m) {
    RawWork& w = *m_raw;
    if (w.pull.empty()) return;
    if (w.pull == "pan") {
        if (w.zoom <= 0) w.zoom = rawScale();
        w.panX = w.panFrom[0] + m.x - w.pressX;
        w.panY = w.panFrom[1] + m.y - w.pressY;
        redraw();
        return;
    }
    if (w.pull.starts_with("fix:")) { rawFixDrag(m); return; }
    if (w.pull == "guide") { redraw(); return; }
    if (w.pull.starts_with("value:")) { const std::string id = w.pull.substr(6); const Json& v = rawEntry(id, false); rawSet(id, std::round(std::clamp(w.pullFrom + (w.pressY - m.y) / 2, v.at("min").asNumber(), v.at("max").asNumber())), true); return; }
    const auto p = rawAt(m.x, m.y), q = rawAt(w.pressX, w.pressY);
    Json* k = rawShape();
    if (!k) return;
    const auto pair = [](double x, double y) { return Json(Json::Array{Json(x), Json(y)}); };
    rawChange([&](Json&) {
        if (w.pull == "brush") {
            Json& line = (*k)["strokes"].asArray().back()["points"];
            const std::size_t n = line.size();
            const double lx = line.asArray()[n - 2].asNumber(), ly = line.asArray()[n - 1].asNumber();
            if (std::hypot(p[0] - lx, p[1] - ly) >= std::max(1.0, w.brush * 0.08)) { line.push(Json(p[0])); line.push(Json(p[1])); }
        } else if (w.pull == "new") {
            double x = p[0], y = p[1];
            if (m.mods & ModShift) { if (k->at("kind").asString() == "linear") (std::fabs(x - w.pullX) > std::fabs(y - w.pullY) ? y : x) = std::fabs(x - w.pullX) > std::fabs(y - w.pullY) ? w.pullY : w.pullX; else y = w.pullY + std::copysign(std::fabs(x - w.pullX), y - w.pullY); }
            (*k)["from"] = pair(w.pullX, w.pullY);
            (*k)["to"] = pair(x, y);
        } else {
            const double dx = p[0] - q[0], dy = p[1] - q[1];
            const auto& a = w.start.at("from").asArray();
            const auto& b = w.start.at("to").asArray();
            if (w.pull == "from") (*k)["from"] = pair(a[0].asNumber() + dx, a[1].asNumber() + dy);
            (*k)["to"] = pair(b[0].asNumber() + dx, b[1].asNumber() + dy);
        }
    }, true);
}
void Editor::rawUp(const Mouse& m) {
    RawWork& w = *m_raw;
    if (w.pull.starts_with("fix:")) rawFixUp();
    if (w.pull == "guide" && std::hypot(m.x - w.pressX, m.y - w.pressY) > 12) {
        const auto b = rawAt(m.x, m.y);
        const auto g = rawWhere("under", {w.pullX, w.pullY, b[0], b[1]});  // the line is in the picture, whatever is done to that
        rawChange([&](Json& j) { if (!j.at("guides").isArray()) j["guides"] = Json::array(); j["guides"].push(Json(Json::Array{Json(g[0]), Json(g[1]), Json(g[2]), Json(g[3])})); if (j.at("guides").size() > 1) rawGuided(); }, false);
    }
    if (w.held) rawChange([](Json&) {}, false);
    w.pull.clear();
}
void Editor::rawHandles() {
    RawWork& w = *m_raw;
    const Json* k = rawShape();
    if (!k) return;
    const auto P = [](const std::array<float, 2>& p) { return Canvas::Point{p[0], p[1]}; };
    const auto two = [&](const std::vector<Canvas::Point>& line) { m_c->polyline(line, 3, C::badge); m_c->polyline(line, 1.2f, C::white); };
    const auto pin = [&](const std::array<float, 2>& p) { m_c->fillRoundRect({p[0] - 6, p[1] - 6, 12, 12}, 6, C::white); m_c->fillRoundRect({p[0] - 4, p[1] - 4, 8, 8}, 4, C::accent); };
    const std::string kind = k->at("kind").asString();
    if (kind == "brush") {
        if (!m_inside || m_hot != "raw:view" || w.tool == "hand") return;
        for (const float f : {1.0f, 1 - w.brushFeather * 0.95f}) {
            std::vector<Canvas::Point> ring;
            const auto r = static_cast<float>(w.brush / 2 * rawScale()) * f;
            for (int i = 0; i <= 48; ++i) ring.push_back({m_mouse.x + std::cos(static_cast<float>(i) / 24 * kPi) * r, m_mouse.y + std::sin(static_cast<float>(i) / 24 * kPi) * r});
            two(ring);
        }
        return;
    }
    const auto& a = k->at("from").asArray();
    const auto& b = k->at("to").asArray();
    if (a.size() < 2 || b.size() < 2) return;
    const double ax = a[0].asNumber(), ay = a[1].asNumber(), bx = b[0].asNumber(), by = b[1].asNumber();
    if (ax == bx && ay == by) return;
    m_c->pushClip(w.view);
    if (kind == "linear") {
        const double dx = bx - ax, dy = by - ay, len = std::max(1e-6, std::hypot(dx, dy)), nx = -dy / len, ny = dx / len, far = (w.area[2] + w.area[3]) * 2.0;
        for (const double t : {0.0, 0.5, 1.0}) { const double x = ax + dx * t, y = ay + dy * t; two({P(rawTo(x - nx * far, y - ny * far)), P(rawTo(x + nx * far, y + ny * far))}); }
        pin(rawTo(ax, ay)); pin(rawTo((ax + bx) / 2, (ay + by) / 2)); pin(rawTo(bx, by));
    } else if (kind == "radial") {
        const double t = k->at("turn").asNumber() * kPi / 180;
        const double rx = std::fabs(bx - ax), ry = std::fabs(by - ay);
        for (const double f : {1.0, 1 - k->at("feather").asNumber()}) {
            if (f <= 0.02) continue;
            std::vector<Canvas::Point> ring;
            for (int i = 0; i <= 72; ++i) { const double u = std::cos(i * kPi / 36.0) * rx * f, v = std::sin(i * kPi / 36.0) * ry * f; ring.push_back(P(rawTo(ax + u * std::cos(t) - v * std::sin(t), ay + u * std::sin(t) + v * std::cos(t)))); }
            two(ring);
        }
        pin(rawTo(ax, ay)); pin(rawTo(bx, by));
    }
    m_c->popClip();
}

// ---------------------------------------------------------------- controls
// A name, its number, and under them the slider; a row of colours where the slider goes through colours.
float Editor::rawRow(const Json& v, float x, float y, float w, bool mask, const std::string& label) {
    const std::string id = v.at("id").asString(), key = std::string(mask ? "rawm:" : "raw:") + id;
    const double lo = v.at("min").asNumber(), hi = v.at("max").asNumber(), now = rawNumber(id, mask);
    const int digits = static_cast<int>(v.at("digits").asNumber());
    const double start = v.at("start").asNumber();
    text(label.empty() ? v.at("label").asString() : label, {x, y, w - 70, 20}, 12, now != start ? C::text : C::textMuted);
    number(key, "", {x + w - 62, y, 62, 20}, now, lo, hi, digits == 2 ? 0.05 : digits ? 0.1 : 1, v.at("unit").asString(), [this, id, mask](double k, bool live) { rawSet(id, k, live, mask); }, digits);
    const Rect track{x, y + 27, w, 4};
    const auto paint = [&](auto&& colour) { constexpr int n = 36; for (int i = 0; i < n; ++i) m_c->fillRect({track.x + track.w * static_cast<float>(i) / n, track.y, track.w / n + 0.5f, track.h}, colour(static_cast<float>(i) / (n - 1))); };
    const auto mixed = [](Color a, Color b, Color c, float t) { return t < 0.5f ? draftui::blend(a, b, t * 2) : draftui::blend(b, c, t * 2 - 1); };
    const Color grey = hueColour(0, 0, 0.55f);
    {
        const Painter::Plain plain(m_painter);
        const std::size_t dot = id.find('.');
        const std::string what = id.substr(0, dot), of = dot == std::string::npos ? "" : id.substr(dot + 1);
        const auto hue = std::ranges::find_if(kHues, [&](const auto& k) { return of == k.first; });
        if (id == "temp" || id == "kelvin") paint([&](float t) { return mixed(hueColour(215, 0.75f, 0.85f), grey, hueColour(45, 0.8f, 0.9f), t); });
        else if (id == "tint" || id == "whiteTint") paint([&](float t) { return mixed(hueColour(120, 0.6f, 0.65f), grey, hueColour(305, 0.6f, 0.75f), t); });
        else if (id == "vibrance" || id == "saturation") paint([&](float t) { return hueColour(t * 300, t * 0.75f, 0.6f + 0.2f * t); });
        else if ((mask && id == "hue") || of == "hue") paint([&](float t) { return hueColour(mask ? t * 360 + 180 : t * 360, 0.75f, 0.8f); });
        else if (hue != kHues.end()) {
            const auto i = static_cast<std::size_t>(hue - kHues.begin());
            const float at = kHueAt[i], next = i == 7 ? 360 : kHueAt[i + 1], prev = i == 0 ? kHueAt[7] - 360 : kHueAt[i - 1];
            if (what == "hue") paint([&](float t) { return hueColour(t < 0.5f ? prev + (at - prev) * t * 2 : at + (next - at) * (t * 2 - 1), 0.8f, 0.8f); });
            else if (what == "saturation") paint([&](float t) { return hueColour(at, t * 0.95f, 0.55f + 0.25f * t); });
            else paint([&](float t) { return hueColour(at, what == "grey" ? 0.35f : 0.75f, 0.15f + 0.8f * t); });
        } else m_c->fillRoundRect({track.x, track.y + 1, track.w, 2}, 1, m_painter.tone(C::sliderTrack));
    }
    const bool heat = id == "kelvin";  // twice as warm is as far everywhere on it
    const auto at = [&](double k) { return track.x + 5 + static_cast<float>(heat ? std::log(k / lo) / std::log(hi / lo) : (k - lo) / (hi - lo)) * (track.w - 10); };
    const float px = at(std::clamp(now, lo, hi)), zero = at(std::clamp(start, lo, hi));
    if (now != start) m_c->fillRect({std::min(px, zero), track.y + 1, std::fabs(px - zero), 2}, C::text);
    const Rect knob{px - 6, track.y - 4, 12, 12};
    m_c->fillRoundRect(knob, 6, C::knobFill);
    m_c->strokeRoundRect(knob, 6, 2, hot(key + ".s") ? C::textStrong : C::text);
    Hit& h = hit({x - 4, y + 20, w + 8, 18}, key + ".s");
    const auto from = [=](const Mouse& m) { const double t = std::clamp((m.x - track.x - 5) / (track.w - 10), 0.0f, 1.0f), k = heat ? std::round(lo * std::pow(hi / lo, t) / 50) * 50 : lo + t * (hi - lo), s = digits == 2 ? 100 : digits ? 10 : 1; return std::round(k * s) / s; };
    const int only = mask ? 0 : id == "whites" || id == "exposure" || id == "highlights" ? 1 : id == "blacks" || id == "shadows" ? 2 : id.starts_with("sharpen") ? 3 : 0;
    h.down = [=, this](const Mouse& m) { if (m.mods & ModAlt) m_raw->only = only; if (m.twice) rawSet(id, start, false, mask); else rawSet(id, from(m), true, mask); };
    h.drag = [=, this](const Mouse& m) { m_raw->only = m.mods & ModAlt ? only : 0; if (!m_twice) rawSet(id, from(m), true, mask); };
    h.up = [this](const Mouse&) { if (m_raw) m_raw->only = 0; redraw(); if (m_raw && m_raw->held) rawChange([](Json&) {}, false); };
    return y + 44;
}
float Editor::rawGroup(std::string_view panel, std::string_view group, float x, float y, float w) {
    for (const Json& v : m_rawTable.at("whole").asArray()) if (v.at("panel").asString() == panel && v.at("group").asString() == group) y = rawRow(v, x, y, w);
    return y;
}
// A wheel of hues: round it is the colour, out from the middle how much of it.
void Editor::rawWheel(const std::string& id, const Rect& r) {
    const float rad = std::min(r.w, r.h) / 2 - 5, cx = r.x + r.w / 2, cy = r.y + r.h / 2, f = m_c->scale().factor();
    const int side = std::max(8, static_cast<int>(rad * 2 * f));
    Pixels& px = m_rawWheels[side];
    if (px.width != side) {
        px = {side, side, std::vector<std::uint8_t>(static_cast<std::size_t>(side) * side * 4)};
        const float half = static_cast<float>(side) / 2;
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f - half) / half, dy = (static_cast<float>(y) + 0.5f - half) / half, d = std::hypot(dx, dy);
                const Color c = hueColour(std::atan2(-dy, dx) * 180 / kPi, std::min(1.0f, d) * 0.85f, 0.42f + 0.38f * std::min(1.0f, d));
                std::uint8_t* o = px.rgba.data() + (static_cast<std::size_t>(y) * side + x) * 4;
                o[0] = c.r(); o[1] = c.g(); o[2] = c.b();
                o[3] = static_cast<std::uint8_t>(std::clamp((1 - d) * half + 0.5f, 0.0f, 1.0f) * 255);
            }
    }
    m_c->drawImage(px.rgba.data(), side, side, side * 4, {cx - rad, cy - rad, rad * 2, rad * 2});
    const auto hue = static_cast<float>(rawNumber(id + ".hue")), sat = static_cast<float>(rawNumber(id + ".saturation"));
    const float t = hue * kPi / 180, kx = cx + std::cos(t) * rad * sat / 100, ky = cy - std::sin(t) * rad * sat / 100;
    if (sat > 0) m_c->polyline({{cx, cy}, {kx, ky}}, 1, C::white);
    m_c->fillRoundRect({cx - 1.5f, cy - 1.5f, 3, 3}, 1.5f, C::white);
    m_c->fillRoundRect({kx - 6, ky - 6, 12, 12}, 6, C::white);
    { const Painter::Plain plain(m_painter); m_c->fillRoundRect({kx - 4.5f, ky - 4.5f, 9, 9}, 4.5f, hueColour(hue, sat / 100 * 0.85f, 0.42f + 0.38f * sat / 100)); }
    Hit& h = hit({cx - rad - 5, cy - rad - 5, rad * 2 + 10, rad * 2 + 10}, "raww:" + id, Cursor::Cross);
    h.tip = "Shift keeps the hue, Ctrl keeps the strength; twice puts it back";
    const auto move = [=, this](const Mouse& m, bool live) {
        const float dx = m.x - cx, dy = cy - m.y;
        double a = std::atan2(dy, dx) * 180 / kPi;
        if (a < 0) a += 360;
        if (!(m.mods & ModShift)) rawSet(id + ".hue", std::round(a), true);
        if (!(m.mods & ModCtrl)) rawSet(id + ".saturation", std::round(std::clamp(std::hypot(dx, dy) / rad, 0.0f, 1.0f) * 100), true);
        if (!live) rawChange([](Json&) {}, false);
    };
    h.down = [=, this](const Mouse& m) { if (m.twice) { rawSet(id + ".hue", 0, true); rawSet(id + ".saturation", 0, false); } else move(m, true); };
    h.drag = [=, this](const Mouse& m) { if (!m_twice) move(m, true); };
    h.up = [this](const Mouse&) { if (m_raw && m_raw->held) rawChange([](Json&) {}, false); };
}
void Editor::rawTabs(const std::string& id, const std::vector<std::pair<std::string, std::string>>& tabs, const std::string& now, const Rect& r, std::function<void(const std::string&)> pick) {
    const float w = r.w / static_cast<float>(tabs.size());
    m_c->fillRoundRect(r, 5, ControlInk::field);
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const Rect b{r.x + static_cast<float>(i) * w, r.y, w, r.h};
        const bool on = tabs[i].first == now;
        if (on) m_c->fillRoundRect({b.x + 2, b.y + 2, b.w - 4, b.h - 4}, 4, C::controlRaised); else lit({b.x + 2, b.y + 2, b.w - 4, b.h - 4}, 4, id + tabs[i].first);
        text(tabs[i].second, b, 12, on ? C::textStrong : C::textMuted, on ? 600 : 400, 1);
        hit(b, id + tabs[i].first).down = [pick, k = tabs[i].first](const Mouse&) { pick(k); };
    }
}

void Editor::rawHistogram(const Rect& r) {
    RawWork& w = *m_raw;
    m_c->fillRoundRect(r, 5, ControlInk::field);
    const float f = m_c->scale().factor();
    const int pw = std::max(1, static_cast<int>(r.w * f)), ph = std::max(1, static_cast<int>(r.h * f));
    std::array<std::array<float, 256>, 3> v{};
    float most = 1;
    for (std::size_t c = 0; c < 3; ++c) for (std::size_t i = 0; i < 256; ++i) { float s = 0; for (int k = -2; k <= 2; ++k) s += static_cast<float>(w.counts[c * 256 + static_cast<std::size_t>(std::clamp(static_cast<int>(i) + k, 0, 255))]); v[c][i] = s / 5; if (i > 1 && i < 254) most = std::max(most, v[c][i]); }
    std::vector<std::uint8_t> px(static_cast<std::size_t>(pw) * ph * 4, 0);
    for (int x = 0; x < pw; ++x) {
        const auto i = static_cast<std::size_t>(std::min(255, x * 256 / pw));
        for (std::size_t c = 0; c < 3; ++c) {
            const int high = static_cast<int>(std::min(1.0f, v[c][i] / most * 0.92f) * static_cast<float>(ph));
            for (int y = ph - high; y < ph; ++y) { std::uint8_t* p = px.data() + (static_cast<std::size_t>(y) * pw + x) * 4; p[c] = 205; p[3] = 235; }
        }
    }
    for (std::size_t i = 0; i < px.size(); i += 4) if (px[i + 3]) for (std::size_t c = 0; c < 3; ++c) px[i + c] = std::max<std::uint8_t>(px[i + c], 58);
    m_c->drawImage(px.data(), pw, ph, pw * 4, r);
    const auto ends = [&](bool light) {
        const std::size_t at = light ? 255 : 0;
        const bool clip = w.counts[at] || w.counts[256 + at] || w.counts[512 + at], on = light ? w.lightClip : w.darkClip;
        const Rect b{light ? r.right() - 22 : r.x + 4, r.y + 4, 18, 16};
        if (on) m_c->fillRoundRect(b, 3, C::controlRaised);
        const float x = b.x + 9, y = b.y + 4;
        m_c->fillPolygon({{x, y}, {x + 5, y + 8}, {x - 5, y + 8}}, clip ? (light ? C::renderRed : C::accent) : C::textOff);
        Hit& h = hit(b, light ? "raw:clipLight" : "raw:clipDark");
        h.tip = light ? "Show what is pure white (O)" : "Show what is pure black (U)";
        h.down = [this, light](const Mouse&) { bool& k = light ? m_raw->lightClip : m_raw->darkClip; k = !k; redraw(); };
    };
    ends(false);
    ends(true);
}

// ---------------------------------------------------------------- the panels
float Editor::rawPanel(std::string_view id, float x, float y, float w) {
    RawWork& k = *m_raw;
    const auto pickOne = [&](const std::string& key, const std::string& label, const Rect& r, std::vector<std::pair<std::string, std::string>> all, const std::string& now, std::function<void(const std::string&)> pick) {
        dropdown(key, label, r, [this, r, all = std::move(all), now, pick = std::move(pick)] {
            std::vector<Row> rows;
            for (const auto& [v, n] : all) { Row q; q.label = n; q.ui = v; q.check = v == now ? "on" : ""; rows.push_back(std::move(q)); }
            openMenu(std::move(rows), r.x, r.bottom() + 4, [pick](const Row& q) { pick(q.ui); });
        });
    };
    const auto choices = [](const auto& list) { std::vector<std::pair<std::string, std::string>> all; for (const auto& [v, n] : list) all.emplace_back(v, n); return all; };
    const auto word = [&](const char* key, const char* start) { return k.now.contains(key) ? k.now.at(key).asString() : std::string(start); };
    const auto more = [&](const char* id_, const std::string& first, float y_) {  // a slider with others behind an arrow
        const bool open = std::ranges::find(k.open, id_) != k.open.end();
        iconButton(std::string("raw:more:") + id_, open ? "chevron-down" : "chevron-left", {x + w - 84, y_ - 1, 20, 22}, open ? "Hide the rest of it" : "The rest of it", [this, id_, open] { if (open) std::erase(m_raw->open, id_); else m_raw->open.emplace_back(id_); redraw(); }, false, {}, 11);
        (void)rawRow(rawEntry(first, false), x, y_, w);
        return open;
    };
    if (id == "light") return rawGroup("light", "", x, y, w);
    if (id == "color" && !k.path.empty()) { y = rawLightOf(x, y, w); return rawGroup("color", "", x, y, w); }
    if (id == "color") {
        const bool plain = rawNumber("temp") == 0 && rawNumber("tint") == 0;
        text("White balance", {x, y, 100, 26}, 12, C::textMuted);
        pickOne("raw:balance", plain ? "As Shot" : "Custom", {x + 104, y, w - 104 - 34, 26}, {{"shot", "As Shot"}, {"auto", "Auto"}, {"custom", "Custom"}}, plain ? "shot" : "custom", [this](const std::string& v) {
            if (v == "custom") return;
            if (v == "shot") { rawSet("temp", 0, true); rawSet("tint", 0, false); return; }
            // The picture as a whole is taken for grey, and half of the way there is gone.
            std::array<double, 3> s{};
            double n = 0;
            const int w_ = 64, h_ = 64;
            std::vector<std::uint8_t> px(static_cast<std::size_t>(w_) * h_ * 4);
            const double q = 64.0 / std::max(m_raw->area[2], m_raw->area[3]);
            if (!qd_photo_raw_draw(m_raw->from.get(), "{}", m_raw->area[0], m_raw->area[1], q, w_, h_, 0, px.data(), nullptr)) return;
            for (std::size_t i = 0; i < px.size(); i += 4) if (px[i + 3] > 128) { for (std::size_t c = 0; c < 3; ++c) s[c] += px[i + c]; ++n; }
            if (n <= 0) return;
            const double temp = std::clamp((s[2] - s[0]) / n * 0.55, -40.0, 40.0), tint = std::clamp((s[1] - (s[0] + s[2]) / 2) / n * 0.6, -30.0, 30.0);
            rawSet("temp", std::round(temp), true);
            rawSet("tint", std::round(tint), false);
        });
        iconButton("raw:neutral", "eyedropper", {x + w - 28, y, 28, 26}, "Press something that should be grey (I)", [this] { m_raw->tool = m_raw->tool == "neutral" ? "" : "neutral"; redraw(); }, k.tool == "neutral");
        y += 36;
        y = rawGroup("color", "White Balance", x, y, w);
        return rawGroup("color", "", x, y, w);
    }
    if (id == "effects") {
        y = rawGroup("effects", "", x, y, w);
        if (more("glow", "glow", y)) {
            y += 44;
            const std::string now = word("glow", "bloom");
            text("Style", {x + 12, y, 60, 26}, 12, C::textMuted);
            pickOne("raw:glowStyle", nameOf(kGlows, now), {x + 104, y, w - 104, 26}, choices(kGlows), now, [this](const std::string& v) { rawChange([&](Json& j) { j["glow"] = Json(v); }, false); });
            y += 36;
            for (const char* q : {"glowRange", "glowSpread", "glowWarmth"}) y = rawRow(rawEntry(q, false), x + 12, y, w - 12);
            if (now == "motion" || now == "streak") for (const char* q : {"glowTurn", "glowSoft"}) y = rawRow(rawEntry(q, false), x + 12, y, w - 12);
        } else y += 44;
        if (more("vignette", "vignette", y)) {
            y += 44;
            const std::string now = word("vignette", "highlights");
            text("Style", {x + 12, y, 60, 26}, 12, C::textMuted);
            pickOne("raw:edge", nameOf(kEdges, now), {x + 104, y, w - 104, 26}, choices(kEdges), now, [this](const std::string& v) { rawChange([&](Json& j) { j["vignette"] = Json(v); }, false); });
            y += 36;
            for (const char* q : {"vignetteMiddle", "vignetteRound", "vignetteFeather", "vignetteLights"}) y = rawRow(rawEntry(q, false), x + 12, y, w - 12);
        } else y += 44;
        if (more("grain", "grain", y)) { y += 44; for (const char* q : {"grainSize", "grainRough"}) y = rawRow(rawEntry(q, false), x + 12, y, w - 12); } else y += 44;
        return y;
    }
    if (id == "curve") {
        float ix = x;
        for (const auto& [m, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"parts", "levels", "Parametric curve"}, {"all", "curves", "Point curve"}}) {
            iconButton(std::string("raw:curve:") + m, name, {ix, y, 28, 26}, tip, [this, m = std::string(m)] { m_raw->curve = m; redraw(); }, k.curve == m);
            ix += 32;
        }
        for (const auto& [m, hue] : std::initializer_list<std::pair<const char*, float>>{{"red", 0.0f}, {"green", 120.0f}, {"blue", 220.0f}}) {
            const Rect b{ix + 6, y + 4, 18, 18};
            { const Painter::Plain plain(m_painter); m_c->fillRoundRect(b, 9, hueColour(hue, 0.75f, 0.85f)); }
            if (k.curve == m) m_c->strokeRoundRect({b.x - 2, b.y - 2, 22, 22}, 11, 1.5f, C::textStrong);
            Hit& h = hit({ix, y, 28, 26}, std::string("raw:curve:") + m);
            h.tip = std::string(m) == "red" ? "Red" : std::string(m) == "green" ? "Green" : "Blue";
            h.down = [this, m = std::string(m)](const Mouse&) { m_raw->curve = m; redraw(); };
            ix += 28;
        }
        iconButton("raw:pull:curve", "eyedropper", {x + w - 28, y, 28, 26}, "Drag up and down on the picture", [this] { m_raw->tool = m_raw->tool == "pull:curve" ? "" : "pull:curve"; m_raw->curve = "parts"; redraw(); }, k.tool == "pull:curve");
        y += 34;
        const Rect box{x, y, w, w * 0.8f};
        if (k.curve == "parts") {
            m_c->fillRoundRect(box, 5, ControlInk::field);
            std::vector<Canvas::Point> line;  // as the engine bends it
            const float s1 = static_cast<float>(rawNumber("split1")) / 100, s2 = std::max(s1 + 0.05f, static_cast<float>(rawNumber("split2")) / 100), s3 = std::max(s2 + 0.05f, static_cast<float>(rawNumber("split3")) / 100);
            const std::array<float, 4> lift{static_cast<float>(rawNumber("curveShadows")), static_cast<float>(rawNumber("curveDarks")), static_cast<float>(rawNumber("curveLights")), static_cast<float>(rawNumber("curveHighlights"))}, middle{s1 / 2, (s1 + s2) / 2, (s2 + s3) / 2, (s3 + 1) / 2}, reach{s1 * 1.1f, (s2 - s1) * 1.3f, (s3 - s2) * 1.3f, (1 - s3) * 1.1f};
            for (const float s : {s1, s2, s3}) m_c->fillRect({box.x + s * box.w, box.y, 1, box.h}, C::fieldRing);
            m_c->polyline({{box.x, box.bottom()}, {box.right(), box.y}}, 1, C::trackSplit);
            for (int i = 0; i <= 80; ++i) {
                float v = static_cast<float>(i) / 80, d = 0;
                const float at = v;
                for (std::size_t q = 0; q < 4; ++q) { const float u = std::clamp((v - middle[q]) / reach[q], -1.0f, 1.0f); d += lift[q] / 100 * 0.11f * (1 - u * u) * (1 - u * u); }
                v = std::clamp(v + d * std::min(1.0f, std::min(v, 1 - v) * 12), 0.0f, 1.0f);
                line.push_back({box.x + at * box.w, box.bottom() - v * box.h});
            }
            m_c->polyline(line, 1.6f, C::textStrong);
            const float by = box.bottom() + 6;
            m_c->fillRect({box.x, by + 3, box.w, 2}, C::sliderTrack);
            for (const auto& [q, s] : std::initializer_list<std::pair<const char*, float>>{{"split1", s1}, {"split2", s2}, {"split3", s3}}) {
                const float px = box.x + s * box.w;
                m_c->fillPolygon({{px, by}, {px + 5, by + 9}, {px - 5, by + 9}}, C::text);
                Hit& h = hit({px - 8, by - 3, 16, 16}, std::string("raw:") + q, Cursor::SizeWE);
                h.tip = "Where one region ends and the next begins";
                h.drag = [this, q = std::string(q), box](const Mouse& m) { rawSet(q, std::round(std::clamp((m.x - box.x) / box.w * 100, static_cast<float>(rawEntry(q, false).at("min").asNumber()), static_cast<float>(rawEntry(q, false).at("max").asNumber()))), true); };
                h.up = [this](const Mouse&) { if (m_raw && m_raw->held) rawChange([](Json&) {}, false); };
            }
            return rawGroup("curve", "Parametric", x, box.bottom() + 24, w);
        }
        std::vector<std::array<float, 2>> p;
        for (const Json& q : k.now.at("curves").at(k.curve).asArray()) p.push_back({static_cast<float>(q.asArray()[0].asNumber()), static_cast<float>(q.asArray()[1].asNumber())});
        const bool straight = p.empty();
        if (straight) p = {{0, 0}, {255, 255}};
        curveBox("raw:curve", box, p, [this, c = k.curve](std::vector<std::array<float, 2>> q, bool live) {
            rawChange([&](Json& j) { Json l = Json::array(); for (const auto& [a, b] : q) l.push(Json(Json::Array{Json(std::round(a)), Json(std::round(b))})); if (!j.at("curves").isObject()) j["curves"] = Json::object(); j["curves"][c] = std::move(l); }, live);
        });
        y = box.bottom() + 12;
        const auto bend = [](std::initializer_list<std::array<int, 2>> l) { Json a = Json::array(); for (const auto& [u, v] : l) a.push(Json(Json::Array{Json(u), Json(v)})); return a; };
        const Json medium = bend({{0, 0}, {64, 54}, {128, 130}, {192, 202}, {255, 255}}), strong = bend({{0, 0}, {64, 44}, {128, 132}, {192, 212}, {255, 255}});
        const Json& mine = k.now.at("curves").at(k.curve);
        const std::string shape = straight || same(mine, bend({{0, 0}, {255, 255}})) ? "Linear" : same(mine, medium) ? "Medium Contrast" : same(mine, strong) ? "Strong Contrast" : "Custom";
        text("Point curve", {x, y, 90, 26}, 12, C::textMuted);
        pickOne("raw:curveShape", shape, {x + 104, y, w - 104, 26}, {{"Linear", "Linear"}, {"Medium Contrast", "Medium Contrast"}, {"Strong Contrast", "Strong Contrast"}}, shape, [this, c = k.curve, medium, strong](const std::string& v) {
            rawChange([&](Json& j) { if (v == "Linear") { if (j.contains("curves")) { j["curves"].asObject().erase(c); if (j.at("curves").asObject().empty()) j.asObject().erase("curves"); } } else { if (!j.at("curves").isObject()) j["curves"] = Json::object(); j["curves"][c] = v == "Medium Contrast" ? medium : strong; } }, false);
        });
        y += 36;
        return k.curve == "all" ? rawRow(rawEntry("refine", false), x, y, w) : y;
    }
    if (id == "mixer") {
        if (k.now.at("grey").asBool()) return rawGroup("mixer", "Black & White", x, y, w);
        rawTabs("raw:mixtab:", {{"mixer", "Mixer"}, {"point", "Point Color"}}, k.mixTab, {x, y, w, 28}, [this](const std::string& t) { m_raw->mixTab = t; redraw(); });
        y += 38;
        if (k.mixTab == "mixer") {
            text("Adjust", {x, y, 60, 26}, 12, C::textMuted);
            pickOne("raw:mixBy", k.byHue ? "Color" : "HSL", {x + 104, y, w - 104 - 34, 26}, {{"hsl", "HSL"}, {"color", "Color"}}, k.byHue ? "color" : "hsl", [this](const std::string& v) { m_raw->byHue = v == "color"; });
            const std::string pull = "pull:" + (k.mix == "all" ? std::string("hue") : k.mix);
            iconButton("raw:pull:mix", "eyedropper", {x + w - 28, y, 28, 26}, "Drag up and down on a colour in the picture", [this, pull] { m_raw->tool = m_raw->tool == pull ? "" : pull; redraw(); }, k.tool == pull);
            y += 34;
            if (k.byHue) {
                const float step = w / 8;
                for (std::size_t i = 0; i < 8; ++i) {
                    const Rect b{x + static_cast<float>(i) * step + step / 2 - 9, y + 2, 18, 18};
                    { const Painter::Plain plain(m_painter); m_c->fillRoundRect(b, 9, hueColour(kHueAt[i], 0.75f, 0.85f)); }
                    if (k.hue == i) m_c->strokeRoundRect({b.x - 2.5f, b.y - 2.5f, 23, 23}, 11.5f, 1.5f, C::textStrong);
                    Hit& h = hit({b.x - 4, b.y - 4, 26, 26}, std::string("raw:hue:") + kHues[i].first);
                    h.tip = kHues[i].second;
                    h.down = [this, i](const Mouse&) { m_raw->hue = i; redraw(); };
                }
                y += 32;
                for (const auto& [q, n] : std::initializer_list<std::pair<const char*, const char*>>{{"hue.", "Hue"}, {"saturation.", "Saturation"}, {"luminance.", "Luminance"}}) y = rawRow(rawEntry(std::string(q) + kHues[k.hue].first, false), x, y, w, false, n);
                return y;
            }
            rawTabs("raw:mix:", {{"hue", "Hue"}, {"saturation", "Saturation"}, {"luminance", "Luminance"}, {"all", "All"}}, k.mix, {x, y, w, 26}, [this](const std::string& t) { m_raw->mix = t; m_raw->tool.clear(); redraw(); });
            y += 36;
            for (const auto& [q, n] : std::initializer_list<std::pair<const char*, const char*>>{{"hue", "Hue"}, {"saturation", "Saturation"}, {"luminance", "Luminance"}}) {
                if (k.mix != q && k.mix != "all") continue;
                if (k.mix == "all") { text(n, {x, y, w, 20}, 12, C::text, 600); y += 24; }
                y = rawGroup("mixer", n, x, y, w);
            }
            return y;
        }
        iconButton("raw:point", "eyedropper", {x, y, 28, 28}, "Pick a colour in the picture", [this] { m_raw->tool = m_raw->tool == "point" ? "" : "point"; redraw(); }, k.tool == "point");
        const auto& spots = k.now.at("spots").asArray();
        for (std::size_t i = 0; i < spots.size(); ++i) {
            const auto& q = spots[i].at("hsl").asArray();
            const Rect b{x + 38 + static_cast<float>(i) * 28, y + 3, 22, 22};
            const float l = static_cast<float>(q[2].asNumber()), s = static_cast<float>(q[1].asNumber()), v = l + s * std::min(l, 1 - l);
            { const Painter::Plain plain(m_painter); m_c->fillRoundRect(b, 11, hueColour(static_cast<float>(q[0].asNumber()) * 360, v > 0 ? 2 * (1 - l / v) : 0, v)); }
            if (k.spot == static_cast<int>(i)) m_c->strokeRoundRect({b.x - 2, b.y - 2, 26, 26}, 13, 1.5f, C::textStrong);
            hit(b, "raw:spot:" + std::to_string(i)).down = [this, i](const Mouse&) { m_raw->spot = static_cast<int>(i); redraw(); };
        }
        if (spots.empty()) { text("Press the eyedropper, then a colour in the picture", {x + 38, y, w - 38, 28}, 11.5f, C::textFaint); return y + 38; }
        iconButton("raw:spot.delete", "trash", {x + w - 28, y, 28, 28}, "Forget this colour", [this] { rawChange([&](Json& j) { auto& l = j["spots"].asArray(); if (m_raw->spot >= 0 && static_cast<std::size_t>(m_raw->spot) < l.size()) l.erase(l.begin() + m_raw->spot); if (l.empty()) j.asObject().erase("spots"); }, false); m_raw->spot = std::max(0, m_raw->spot - 1); });
        y += 40;
        k.spot = std::clamp(k.spot, 0, static_cast<int>(spots.size()) - 1);
        for (const auto& [q, n, lo, hi] : std::initializer_list<std::tuple<const char*, const char*, double, double>>{{"hue", "Hue Shift", -100.0, 100.0}, {"saturation", "Sat. Shift", -100.0, 100.0}, {"luminance", "Lum. Shift", -100.0, 100.0}, {"variance", "Variance", -100.0, 100.0}, {"range", "Range", 0.0, 100.0}}) {
            const double now = spots[static_cast<std::size_t>(k.spot)].at(q).asNumber() * 100;
            const auto set = [this, q = std::string(q)](double v, bool live) { rawChange([&](Json& j) { j["spots"].asArray()[static_cast<std::size_t>(m_raw->spot)][q] = Json(v / 100); }, live); };
            text(n, {x, y, w - 70, 20}, 12, C::textMuted);
            number(std::string("raw:spot.") + q, "", {x + w - 62, y, 62, 20}, std::round(now), lo, hi, 1, "", set);
            slider(std::string("raw:spots.") + q, {x - 6, y + 20, w + 12, 18}, now, lo, hi, [set](double v, bool live) { set(std::round(v), live); });
            y += 44;
        }
        return y;
    }
    if (id == "grading") {
        float ix = x;
        for (const auto& [m, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"three", "3-Way", "The three together"}, {"shadow", "S", "Shadows"}, {"mid", "M", "Midtones"}, {"high", "H", "Highlights"}, {"all", "G", "Global"}}) {
            const float bw = std::string_view(m) == "three" ? 54.0f : 32.0f;
            const Rect b{ix, y, bw, 26};
            const std::string key = std::string("raw:wheel:") + m;
            if (k.wheel == m) m_c->fillRoundRect(b, 5, C::controlRaised); else lit(b, 5, key);
            text(name, b, 12, k.wheel == m ? C::textStrong : C::textMuted, 600, 1);
            Hit& h = hit(b, key);
            h.tip = tip;
            h.down = [this, m = std::string(m)](const Mouse&) { m_raw->wheel = m; redraw(); };
            ix += bw + 4;
        }
        y += 34;
        const auto light = [&](const std::string& q, float lx, float ly, float lw) {  // only its slider: the wheel has the rest
            const std::string v = q + ".luminance";
            slider("raw:" + v + ".s", {lx, ly, lw, 18}, rawNumber(v), -100, 100, [this, v](double n, bool live) { rawSet(v, std::round(n), live); });
        };
        if (k.wheel == "three") {
            const float half = (w - 10) / 2;
            const auto small = [&](const char* q, const char* n, float wx, float wy, float ww) { text(n, {wx, wy, ww, 18}, 11.5f, C::textMuted, 400, 1); rawWheel(q, {wx, wy + 18, ww, ww}); light(q, wx + 4, wy + 18 + ww, ww - 8); };
            small("mid", "Midtones", x + (w - half) / 2, y, half);
            y += half + 42;
            small("shadow", "Shadows", x, y, half);
            small("high", "Highlights", x + half + 10, y, half);
            y += half + 46;
        } else {
            text(nameOf(kWheels, k.wheel), {x, y, w, 18}, 12, C::text, 600, 1);
            const float side = std::min(w, 210.0f);
            rawWheel(k.wheel, {x + (w - side) / 2, y + 22, side, side});
            y += side + 32;
            for (const char* q : {".hue", ".saturation", ".luminance"}) y = rawRow(rawEntry(k.wheel + q, false), x, y, w);
        }
        return rawTables(x, rawGroup("grading", "", x, y, w) + 4, w);
    }
    if (id == "detail") {
        const auto part = [&](const char* first, std::initializer_list<const char*> rest) { if (more(first, first, y)) { y += 44; for (const char* q : rest) y = rawRow(rawEntry(q, false), x + 12, y, w - 12); } else y += 44; };
        part("sharpen", {"sharpenRadius", "sharpenDetail", "sharpenMask"});
        part("noise", {"noiseDetail", "noiseContrast"});
        part("colourNoise", {"colourDetail", "colourSmooth"});
        return y;
    }
    if (id == "optics") {
        y = rawRow(rawEntry("distortion", false), x, y, w);
        if (more("lens", "lens", y)) { y += 44; y = rawRow(rawEntry("lensMiddle", false), x + 12, y, w - 12); } else y += 44;
        text("Defringe", {x, y, w, 20}, 12, C::text, 600);
        return rawGroup("optics", "Defringe", x, y + 24, w);
    }
    if (id == "calibration") {
        text("Process", {x, y, 90, 24}, 12, C::textMuted);
        text("Version 1 (Current)", {x + 104, y, w - 104, 24}, 12, C::text);
        y += 32;
        for (const char* g : {"Shadows", "Red Primary", "Green Primary", "Blue Primary"}) { if (std::string_view(g) != "Shadows") { text(g, {x, y, w, 20}, 12, C::text, 600); y += 24; } y = rawGroup("calibration", g, x, y, w); }
        return y;
    }
    text("Not yet", {x, y, w, 20}, 12, C::textFaint);
    return y + 28;
}

void Editor::rawMaskAct(const std::string& what) {
    RawWork& w = *m_raw;
    if (what.starts_with("new:")) {
        const std::string kind = what.substr(4);
        const auto n = w.now.at("masks").size();
        if (n >= 32) { say("Thirty-two masks are the most"); return; }
        rawChange([&](Json& j) {
            if (!j.at("masks").isArray()) j["masks"] = Json::array();
            Json m = object({{"name", Json("Mask " + std::to_string(n + 1))}, {"kind", Json(kind)}, {"on", Json(true)}, {"invert", Json(false)}, {"amount", Json(1)}, {"values", Json::object()}, {"feather", Json(0.5)}});
            if (kind == "light") { m["low"] = Json(0.6); m["high"] = Json(1); m["soft"] = Json(0.15); }
            if (kind == "colour") m["soft"] = Json(0.2);
            j["masks"].push(std::move(m));
        }, false);
        w.mask = static_cast<int>(n);
        w.part = -1;
        w.overlay = true;
        w.tool = kind == "colour" ? "colour" : "";
        return;
    }
    Json* k = rawMask();
    if (!k) return;
    if (what.starts_with("part:")) {  // part:how:kind
        const std::string how = what.substr(5, what.find(':', 5) - 5), kind = what.substr(what.rfind(':') + 1);
        if (k->at("parts").size() >= 16) { say("Sixteen parts are the most"); return; }
        rawChange([&](Json&) {
            if (!k->at("parts").isArray()) (*k)["parts"] = Json::array();
            Json m = object({{"how", Json(how)}, {"kind", Json(kind)}, {"feather", Json(0.5)}});
            if (kind == "light") { m["low"] = Json(0.6); m["high"] = Json(1); m["soft"] = Json(0.15); }
            if (kind == "colour") m["soft"] = Json(0.2);
            (*k)["parts"].push(std::move(m));
        }, false);
        w.part = static_cast<int>(rawMask()->at("parts").size()) - 1;
        w.overlay = true;
        w.tool = kind == "colour" ? "colour" : "";
        return;
    }
    if (what == "part.delete") { if (w.part >= 0 && static_cast<std::size_t>(w.part) < k->at("parts").size()) rawChange([&](Json&) { auto& l = (*k)["parts"].asArray(); l.erase(l.begin() + w.part); if (l.empty()) k->asObject().erase("parts"); }, false); w.part = -1; return; }
    if (what == "part.invert") { if (Json* q = rawShape(); q && w.part >= 0) rawChange([&](Json&) { (*q)["invert"] = Json(!q->at("invert").asBool()); }, false); return; }
    if (what == "delete") { const int at = w.mask; rawChange([&](Json& j) { auto& l = j["masks"].asArray(); l.erase(l.begin() + at); if (l.empty()) j.asObject().erase("masks"); }, false); w.mask = std::min(at, static_cast<int>(w.now.at("masks").size()) - 1); }
    else if (what == "invert") rawChange([&](Json&) { (*k)["invert"] = Json(!k->at("invert").asBool()); }, false);
    else if (what == "copy") { rawChange([&](Json& j) { Json m = *k; m["name"] = Json(m.at("name").asString() + " Copy"); auto& l = j["masks"].asArray(); l.insert(l.begin() + w.mask + 1, std::move(m)); }, false); ++w.mask; }
    else if (what == "rename") nameBrush("Rename Mask", k->at("name").asString(), [this](const std::string& n) { if (Json* q = rawMask()) rawChange([&](Json&) { (*q)["name"] = Json(n); }, false); });
}
Json* Editor::rawShape() {
    Json* m = rawMask();
    return m && m_raw->part >= 0 && static_cast<std::size_t>(m_raw->part) < m->at("parts").size() ? &(*m)["parts"].asArray()[static_cast<std::size_t>(m_raw->part)] : m;
}
float Editor::rawMasks(float x, float y, float w) {
    RawWork& k = *m_raw;
    const Rect b{x, y, w, 28};
    dropdown("raw:mask.new", "Create New Mask", b, [this, b] {
        std::vector<Row> rows;
        for (const auto& [id, n] : std::initializer_list<std::pair<const char*, const char*>>{{"", "Subject"}, {"", "Sky"}, {"", "Background"}, {"-", ""}, {"brush", "Brush"}, {"linear", "Linear Gradient"}, {"radial", "Radial Gradient"}, {"-", ""}, {"colour", "Color Range"}, {"light", "Luminance Range"}}) {
            Row q;
            if (std::string_view(id) == "-") q.separator = true;
            else { q.label = n; q.ui = std::string("new:") + id; if (!*id) q.later = "Not in this version yet"; }
            rows.push_back(std::move(q));
        }
        openMenu(std::move(rows), b.x, b.bottom() + 4, [this](const Row& q) { rawMaskAct(q.ui); });
    });
    y += 36;
    const auto& list = k.now.at("masks").asArray();
    if (list.empty()) { text("A mask changes one part of the picture", {x, y, w, 20}, 12, C::textFaint); return y + 28; }
    for (std::size_t i = 0; i < list.size(); ++i, y += 32) {
        const Json& m = list[i];
        const bool on = k.mask == static_cast<int>(i), seen = m.at("on").asBool(true);
        const std::string id = "raw:mask:" + std::to_string(i);
        const Rect q{x - 4, y, w + 8, 30};
        if (on) m_c->fillRoundRect(q, 5, C::controlRaised); else lit(q, 5, id);
        const std::string kind = m.at("kind").asString();
        icon(kind == "brush" ? "brush" : kind == "radial" ? "radial" : kind == "linear" ? "gradient" : kind == "colour" ? "eyedropper" : "exposure", {q.x + 8, q.y + 7, 16, 16}, seen ? C::text : C::textOff);
        text(m.at("name").asString(), {q.x + 32, q.y, q.w - 100, q.h}, 12, on ? C::textStrong : seen ? C::text : C::textOff);
        hit(q, id).down = [this, i](const Mouse& p) { const bool again = m_raw->mask == static_cast<int>(i); m_raw->mask = static_cast<int>(i); m_raw->part = -1; if (p.twice && again) rawMaskAct("rename"); redraw(); };
        iconButton(id + ".eye", seen ? "eye" : "eye-off", {q.right() - 60, q.y + 3, 26, 24}, seen ? "Leave this mask out" : "Bring it back", [this, i, seen] { rawChange([&](Json& j) { j["masks"].asArray()[i]["on"] = Json(!seen); }, false); });
        iconButton(id + ".more", "more", {q.right() - 32, q.y + 3, 26, 24}, "More", [this, i, q] {
            m_raw->mask = static_cast<int>(i);
            std::vector<Row> rows;
            for (const auto& [a, n] : std::initializer_list<std::pair<const char*, const char*>>{{"rename", "Rename\u2026"}, {"copy", "Duplicate Mask"}, {"invert", "Invert Mask"}, {"delete", "Delete Mask"}}) { Row r; r.label = n; r.ui = a; rows.push_back(std::move(r)); }
            openMenu(std::move(rows), q.right() - 150, q.bottom() + 2, [this](const Row& r) { rawMaskAct(r.ui); });
        });
    }
    y += 6;
    if (const Json* of = rawMask()) {  // what the mask is made of, and more to put to it, take from it or keep of it
        const auto shape = [](const std::string& s) { return s == "brush" ? "Brush" : s == "radial" ? "Radial Gradient" : s == "linear" ? "Linear Gradient" : s == "colour" ? "Color Range" : "Luminance Range"; };
        const auto& parts = of->at("parts").asArray();
        for (int i = -1; !parts.empty() && i < static_cast<int>(parts.size()); ++i, y += 28) {
            const Json& p = i < 0 ? *of : parts[static_cast<std::size_t>(i)];
            const std::string id = "raw:part:" + std::to_string(i + 1), how = i < 0 ? "add" : p.at("how").asString();
            const Rect q{x + 12, y, w - 8, 26};
            if (k.part == i) m_c->fillRoundRect(q, 5, C::controlRaised); else lit(q, 5, id);
            icon(how == "subtract" ? "sel-sub" : how == "intersect" ? "sel-int" : "sel-add", {q.x + 8, q.y + 5, 16, 16}, C::textMuted);
            text(shape(p.at("kind").asString()), {q.x + 32, q.y, q.w - 90, q.h}, 12, k.part == i ? C::textStrong : C::text);
            hit(q, id).down = [this, i](const Mouse&) { m_raw->part = i; redraw(); };
            if (i < 0) continue;
            iconButton(id + ".invert", "invert", {q.right() - 56, q.y + 1, 26, 24}, "Turn it inside out", [this, i] { m_raw->part = i; rawMaskAct("part.invert"); }, p.at("invert").asBool(), {}, 13);
            iconButton(id + ".x", "trash", {q.right() - 28, q.y + 1, 26, 24}, "Take this part off", [this, i] { m_raw->part = i; rawMaskAct("part.delete"); }, false, {}, 13);
        }
        const float third = (w - 12) / 3;
        std::size_t at = 0;
        for (const auto& [how, n] : std::initializer_list<std::pair<const char*, const char*>>{{"add", "Add"}, {"subtract", "Subtract"}, {"intersect", "Intersect"}}) {
            const Rect q{x + static_cast<float>(at++) * (third + 6), y + 4, third, 26};
            button(std::string("raw:part.") + how, n, q, [this, q, how = std::string(how)] {
                std::vector<Row> rows;
                for (const auto& [kind, name] : std::initializer_list<std::pair<const char*, const char*>>{{"brush", "Brush"}, {"linear", "Linear Gradient"}, {"radial", "Radial Gradient"}, {"colour", "Color Range"}, {"light", "Luminance Range"}}) { Row r; r.label = name; r.ui = "part:" + how + ":" + kind; rows.push_back(std::move(r)); }
                openMenu(std::move(rows), q.x, q.bottom() + 4, [this](const Row& r) { rawMaskAct(r.ui); });
            });
        }
        y += 40;
    }
    checkbox("raw:overlay", "Show Overlay (Y)", x, y, 22, k.overlay, [this] { m_raw->overlay = !m_raw->overlay; redraw(); });
    y += 32;
    const Json* m = rawShape();
    if (!m) return y;
    m_c->fillRect({x - 12, y - 4, w + 24, 1}, C::divider);
    y += 6;
    const std::string kind = m->at("kind").asString();
    const auto own = [&](const std::string& q, const char* n, double now, double lo, double hi, double by, std::function<void(double, bool)> set) {
        text(n, {x, y, w - 70, 20}, 12, C::textMuted);
        number("raw:own." + q, "", {x + w - 62, y, 62, 20}, std::round(now * by), lo, hi, 1, "", [set, by](double v, bool live) { set(v / by, live); });
        slider("raw:owns." + q, {x - 6, y + 20, w + 12, 18}, now * by, lo, hi, [set, by](double v, bool live) { set(std::round(v) / by, live); });
        y += 44;
    };
    const auto field = [this](const char* q) { return [this, q](double v, bool live) { if (Json* t = std::string_view(q) == "amount" ? rawMask() : rawShape()) rawChange([&](Json&) { (*t)[q] = Json(v); }, live); }; };
    if (kind == "brush") {
        own("size", "Size", k.brush, 1, 1000, 1, [this](double v, bool) { m_raw->brush = v; redraw(); });
        own("feather", "Feather", k.brushFeather, 0, 100, 100, [this](double v, bool) { m_raw->brushFeather = static_cast<float>(v); redraw(); });
        own("flow", "Flow", k.brushFlow, 1, 100, 100, [this](double v, bool) { m_raw->brushFlow = static_cast<float>(v); redraw(); });
        checkbox("raw:erase", "Erase (Alt)", x, y, 22, k.erase, [this] { m_raw->erase = !m_raw->erase; redraw(); });
        y += 32;
    } else if (kind == "radial") { own("feather", "Feather", m->at("feather").asNumber(0.5), 0, 100, 100, field("feather")); own("turn", "Turn", m->at("turn").asNumber(), -180, 180, 1, field("turn")); }
    else if (kind == "light") { own("low", "From", m->at("low").asNumber(), 0, 100, 100, field("low")); own("high", "To", m->at("high").asNumber(1), 0, 100, 100, field("high")); own("soft", "Falloff", m->at("soft").asNumber(0.1), 0, 100, 100, field("soft")); }
    else if (kind == "colour") {
        iconButton("raw:colour", "eyedropper", {x, y, 28, 26}, "Pick the colour in the picture", [this] { m_raw->tool = m_raw->tool == "colour" ? "" : "colour"; redraw(); }, k.tool == "colour");
        text("Press a colour in the picture", {x + 36, y, w - 36, 26}, 12, C::textFaint);
        y += 34;
        own("soft", "Refine", m->at("soft").asNumber(0.2), 0, 100, 100, field("soft"));
    }
    own("amount", "Amount", rawMask()->at("amount").asNumber(1), 0, 200, 100, field("amount"));
    std::string panel;
    for (const Json& v : m_rawTable.at("mask").asArray()) {
        if (const std::string p = v.at("panel").asString(); p != panel) { panel = p; y += 4; text(nameOf(kPanels, panel), {x, y, w, 20}, 12.5f, C::text, 600); y += 26; }
        y = rawRow(v, x, y, w, true);
    }
    return y;
}
float Editor::rawPresets(float x, float y, float w) {
    RawWork& k = *m_raw;
    button("raw:preset.new", "Create Preset\u2026", {x, y, w, 28}, [this] {
        nameBrush("Create Preset", "Preset " + std::to_string(m_rawKept.size() + 1), [this](const std::string& n) { Json own = m_raw->now; for (const char* k_ : {"masks", "fixes", "guides"}) own.asObject().erase(k_); m_rawKept.push(object({{"name", Json(n)}, {"raw", own}})); keepRaw(); redraw(); });
    }, false, {}, k.now.asObject().empty() ? "Change something first" : "");
    y += 36;
    button("raw:preset.in", "Import\u2026", {x, y, (w - 8) / 2, 26}, [this] { rawPresetsIn(); });
    button("raw:preset.out", "Export\u2026", {x + (w + 8) / 2, y, (w - 8) / 2, 26}, [this] { rawPresetsOut(); }, false, {}, m_rawKept.size() ? "" : "There are none of your own yet");
    y += 36;
    {
        const std::string off = k.presetTo.isNull() ? "Press a preset first" : "";
        text("Amount", {x, y, w - 70, 20}, 12, off.empty() ? C::text : C::textOff);
        if (off.empty()) {
            number("raw:preset.amount", "", {x + w - 62, y, 62, 20}, std::round(k.presetAmount * 100), 0, 200, 1, "", [this](double v, bool live) { rawStrength(v / 100, live); });
            slider("raw:presets.amount", {x - 6, y + 20, w + 12, 18}, k.presetAmount * 100, 0, 200, [this](double v, bool live) { rawStrength(std::round(v) / 100, live); });
        } else { text("100", {x + w - 62, y, 62, 20}, 12, C::textOff, 400, 2); m_c->fillRoundRect({x, y + 28, w, 2}, 1, C::sliderTrack); }
        y += 48;
    }
    const auto fold = [&](const std::string& name) {
        const std::string id = "raw:presets:" + name;
        const bool open = std::ranges::find(k.open, id) != k.open.end();
        lit({x - 6, y, w + 12, 26}, 4, id);
        icon(open ? "chevron-down" : "chevron-right", {x, y + 8, 10, 10}, C::textMuted);
        text(name, {x + 18, y, w - 18, 26}, 12.5f, C::text, 600);
        hit({x - 6, y, w + 12, 26}, id).down = [this, id, open](const Mouse&) { if (open) std::erase(m_raw->open, id); else m_raw->open.push_back(id); redraw(); };
        y += 28;
        return open;
    };
    const auto row = [&](const std::string& id, const std::string& name, const Json& raw, int own) {
        const Rect q{x + 10, y, w - 10, 26};
        lit(q, 4, id);
        text(name, {q.x + 8, q.y, q.w - 40, q.h}, 12, C::text);
        hit(q, id).down = [this, raw](const Mouse&) { m_raw->presetFrom = m_raw->now; rawTake(raw, true); m_raw->presetTo = m_raw->now; m_raw->presetAmount = 1; };
        if (own >= 0) iconButton(id + ".x", "trash", {q.right() - 28, q.y, 26, 26}, "Delete the preset", [this, own] { m_rawKept.asArray().erase(m_rawKept.asArray().begin() + own); keepRaw(); redraw(); }, false, {}, 13);
        y += 27;
    };
    if (m_rawKept.size() && fold("User Presets")) for (std::size_t i = 0; i < m_rawKept.size(); ++i) row("raw:own:" + std::to_string(i), m_rawKept.asArray()[i].at("name").asString(), m_rawKept.asArray()[i].at("raw"), static_cast<int>(i));
    std::string group;
    bool open = false;
    for (std::size_t i = 0; i < kReady.size(); ++i) {
        if (group != kReady[i].group) { group = kReady[i].group; open = fold(group); }
        if (!open) continue;
        if (auto j = Json::parse(kReady[i].raw)) row("raw:ready:" + std::to_string(i), kReady[i].name, *j, -1);
    }
    return y;
}

// ---------------------------------------------------------------- the window
void Editor::drawRaw() {
    if (!m_raw) return;
    RawWork& w = *m_raw;
    m_painter.place(since(w.born, motion::overlayMs), 0);
    m_c->fillRect({0, 0, m_w, m_h}, C::gutter);
    hit({0, 0, m_w, m_h}, "raw");  // nothing under it is reached
    const float side = m_w - kSide - kStrip - 4;
    // The name, and what the picture is.
    const Rect top{2, 2, m_w - 4, kTop};
    m_c->fillRoundRect(top, S::panelRadius, C::bar);
    text("RawDraft", {top.x + 14, top.y, 110, top.h}, 13, C::textStrong, 600);
    text((!w.path.empty() ? fileOf(w.path) : doc() ? doc()->name : std::string()) + "  \u2022  " + std::to_string(w.area[2]) + " \u00D7 " + std::to_string(w.area[3]) + "  \u2022  sRGB, 8 bit" + shotOf(w.camera), {top.x + 124, top.y, side - 140, top.h}, 12, C::textFaint);
    const float body = kTop + 4, high = m_h - body - kFoot - 4;
    rawView({2, body, side, high});

    // Histogram, and the buttons over the panels.
    const Rect col{side + 4, body, kSide, high};
    m_c->fillRoundRect(col, S::panelRadius, C::panel);
    const float x = col.x + 14, pw = col.w - 28;
    rawHistogram({x, col.y + 12, pw, 96});
    float y = col.y + 118;
    const std::string page = w.page;
    text(page == "edit" ? "Edit" : page == "crop" ? "Crop & Geometry" : page == "masks" ? "Masking" : page == "remove" ? "Remove" : page == "eye" ? "Red Eye" : page == "profiles" ? "Profiles" : page == "versions" ? "Snapshots" : "Presets", {x, y, 140, 26}, 13, C::textStrong, 600);
    if (page == "edit") {
        const bool grey = w.now.at("grey").asBool();
        button("raw:auto", "Auto", {x + pw - 182, y, 58, 26}, [this] { auto j = Json::parse(qd_photo_raw_ask(m_raw->from.get(), "auto", m_raw->now.dump(0).c_str(), "{}")); if (j && j->isObject()) rawChange([&](Json& now) { now = *j; }, false); else fails(); });
        button("raw:grey", "B&W", {x + pw - 120, y, 58, 26}, [this, grey] { rawChange([&](Json& j) { if (grey) j.asObject().erase("grey"); else j["grey"] = Json(true); }, false); }, grey);
        button("raw:hdr", "HDR", {x + pw - 58, y, 58, 26}, {}, false, {}, "Documents hold 8 bits a colour here: there is nothing over white to show yet");
    }
    y += 34;
    m_c->fillRect({col.x, y, col.w, 1}, C::divider);
    const Rect list{col.x, y + 1, col.w, col.bottom() - y - 1};
    m_c->pushClip(list);
    float& at = w.scroll[page];
    y = list.y + 8 - at;
    const std::size_t firstHit = m_nextHits.size();
    if (page == "edit") {
        const bool grey = w.now.at("grey").asBool();
        const std::string look = w.now.at("look").at("name").asString();
        const Rect pb{x + 104, y, pw - 104 - 34, 26};
        text("Profile", {x, y, 100, 26}, 12, C::textMuted);
        dropdown("raw:profile", !look.empty() ? look : grey ? "Monochrome" : "Color", pb, [this, pb, grey, look] {
            std::vector<Row> rows;
            const auto one = [&](const char* v, const std::string& n, bool on) { Row q; q.label = n; q.ui = v; q.check = on ? "on" : ""; rows.push_back(std::move(q)); };
            one("color", "Color", look.empty() && !grey);
            one("mono", "Monochrome", look.empty() && grey);
            if (!look.empty()) one("", look, true);
            rows.emplace_back();
            rows.back().separator = true;
            one("browse", "Browse\u2026", false);
            openMenu(std::move(rows), pb.x, pb.bottom() + 4, [this](const Row& q) {
                if (q.ui == "browse") { m_raw->page = "profiles"; redraw(); return; }
                if (!q.ui.empty()) rawChange([&](Json& j) { j.asObject().erase("look"); if (q.ui == "mono") j["grey"] = Json(true); else j.asObject().erase("grey"); }, false);
            });
        });
        iconButton("raw:profiles", "swatches", {x + pw - 28, y, 28, 26}, "Browse the profiles", [this] { m_raw->page = "profiles"; redraw(); });
        y += 36;
        m_c->fillRect({col.x, y - 3, col.w, 1}, C::divider);
        for (const auto& [id, name] : kPanels) {
            const std::string key = std::string("raw:panel:") + id;
            const bool open = std::ranges::find(w.open, id) != w.open.end();
            lit({col.x + 6, y, col.w - 12, 30}, kSmall.radius, key);
            icon(open ? "chevron-down" : "chevron-right", {x, y + 10, 10, 10}, C::textMuted);
            text(name, {x + 20, y, pw - 60, 30}, 13, C::text, 600);
            // An eye where something in it was changed: held down, the panel is left out.
            bool changed = false;
            for (const Json& v : m_rawTable.at("whole").asArray()) changed = changed || (v.at("panel").asString() == id && w.now.at("values").contains(v.at("id").asString()));
            changed = changed || (std::string_view(id) == "curve" && w.now.contains("curves")) || (std::string_view(id) == "mixer" && w.now.contains("spots"));
            hit({col.x + 6, y, col.w - 12, 30}, key).down = [this, id = std::string(id), open](const Mouse&) { if (open) std::erase(m_raw->open, id); else m_raw->open.push_back(id); redraw(); };
            if (changed) iconButton(key + ".reset", "undo", {x + pw - 26, y + 2, 26, 26}, "Put this panel back", [this, id = std::string(id)] {
                rawChange([&](Json& j) {
                    for (const Json& v : m_rawTable.at("whole").asArray()) if (v.at("panel").asString() == id && j.at("values").isObject()) j["values"].asObject().erase(v.at("id").asString());
                    if (j.contains("values") && j.at("values").asObject().empty()) j.asObject().erase("values");
                    if (id == "curve") j.asObject().erase("curves");
                    if (id == "mixer") j.asObject().erase("spots");
                }, false);
            }, false, {}, 13);
            y += 36;
            if (open) { y = rawPanel(id, x, y, pw) + 4; }
            m_c->fillRect({col.x, y - 3, col.w, 1}, C::divider);
        }
    } else if (page == "crop") {
        text("Upright", {x, y, pw, 22}, 12, C::text, 600);
        y += 28;
        rawTabs("raw:up:", {{"off", "Off"}, {"auto", "Auto"}, {"level", "Level"}, {"vertical", "Vertical"}, {"full", "Full"}, {"guided", "Guided"}}, w.upright, {x, y, pw, 28}, [this](const std::string& how) {
            m_raw->upright = how;
            if (how == "guided") { if (m_raw->now.at("guides").size() > 1) rawChange([this](Json&) { rawGuided(); }, false); redraw(); return; }
            auto j = Json::parse(qd_photo_raw_ask(m_raw->from.get(), "upright", m_raw->now.dump(0).c_str(), object({{"how", Json(how)}}).dump(0).c_str()));
            if (j && j->isObject()) rawChange([&](Json& now) { now = *j; }, false); else fails();
        });
        y += 38;
        if (w.upright == "guided") {
            const std::size_t n = w.now.at("guides").size();
            text(n < 2 ? "Draw along two edges that should stand or lie" : std::to_string(n) + " lines; four are the most", {x, y, pw - 100, 26}, 11.5f, C::textFaint);
            button("raw:guides.none", "Clear", {x + pw - 70, y, 70, 26}, [this] { rawChange([](Json& j) { j.asObject().erase("guides"); for (const char* k : {"vertical", "horizontal", "rotate"}) if (j.at("values").isObject()) j["values"].asObject().erase(k); }, false); }, false, {}, n ? "" : "There are no lines");
            y += 36;
        }
        checkbox("raw:fit", "Constrain Crop", x, y, 22, w.now.at("fit").asBool(), [this] { rawChange([](Json& j) { if (j.at("fit").asBool()) j.asObject().erase("fit"); else j["fit"] = Json(true); }, false); });
        y += 34;
        y = rawGroup("geometry", "", x, y, pw);
    } else if (page == "masks") y = rawMasks(x, y, pw);
    else if (page == "remove" || page == "eye") y = rawFixes(x, y, pw);
    else if (page == "profiles") y = rawProfiles(x, y, pw);
    else if (page == "versions") y = rawVersions(x, y, pw);
    else y = rawPresets(x, y, pw);
    m_c->popClip();
    // What has been scrolled out of the list is not pressed through what covers it.
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i) {
        Rect& r = m_nextHits[i].r;
        const float t = std::max(r.y, list.y), b = std::min(r.bottom(), list.bottom());
        r = {r.x, t, r.w, std::max(0.0f, b - t)};
    }
    const float content = y + at - list.y + 16;
    if (m_motion || at > content - list.h) at = std::clamp(at, 0.0f, std::max(0.0f, content - list.h));
    Hit wheel;
    wheel.r = list;
    wheel.id = "raw:list";
    wheel.wheel = [this, page](float t) { scroll(m_raw->scroll[page], t, 70); };
    m_nextHits.insert(m_nextHits.begin() + static_cast<std::ptrdiff_t>(firstHit), std::move(wheel));
    for (std::size_t i = firstHit + 1; i < m_nextHits.size(); ++i) if (!m_nextHits[i].wheel || !m_nextHits[i].id.starts_with("raw:curve")) m_nextHits[i].wheel = [this, page](float t) { scroll(m_raw->scroll[page], t, 70); };
    scrollbar("raw.scroll", list, content, at);

    // From one kind of work to the next.
    const Rect strip{m_w - kStrip + 2, body, kStrip - 4, high};
    m_c->fillRoundRect(strip, S::panelRadius, C::bar);
    float sy = strip.y + 8;
    for (const auto& [id, name, tip, later] : std::initializer_list<std::tuple<const char*, const char*, const char*, const char*>>{{"edit", "properties", "Edit (E)", ""}, {"crop", "transform", "Crop & Geometry (C)", ""}, {"remove", "remove", "Remove, Heal and Clone (B)", ""}, {"masks", "mask", "Masking (M)", ""}, {"eye", "eye", "Red Eye", ""}, {"presets", "swatches", "Presets (Shift+P)", ""}, {"versions", "history", "Snapshots", ""}}) {
        iconButton(std::string("raw:page:") + id, name, {strip.x + 4, sy, 32, 32}, *later ? "" : tip, [this, id = std::string(id)] { m_raw->page = id; m_raw->tool.clear(); m_raw->fix = -1; if (id == "masks" && m_raw->mask < 0 && m_raw->now.at("masks").size()) m_raw->mask = 0; redraw(); }, page == id, *later ? std::string_view(tip) : std::string_view(), 18);
        sy += 38;
    }
    iconButton("raw:more", "more", {strip.x + 4, sy, 32, 32}, "More image settings", [this, strip, sy] {
        std::vector<Row> rows;
        const auto one = [&](const char* id, const char* n, const std::string& off = {}) { Row q; q.label = n; q.ui = id; q.later = off; rows.push_back(std::move(q)); };
        const std::string none = m_raw->now.asObject().empty() ? "Nothing was changed" : "";
        one("reset", "Reset to Default", none);
        one("last", "Apply Previous Settings", m_rawLast.isObject() ? "" : "Nothing was applied yet");
        rows.emplace_back();
        rows.back().separator = true;
        one("copy", "Copy Settings", none);
        one("paste", "Paste Settings", m_rawCopied.isObject() ? "" : "Nothing was copied");
        rows.emplace_back();
        rows.back().separator = true;
        one("preset", "Create Preset\u2026", none);
        openMenu(std::move(rows), strip.x - 190, sy, [this](const Row& q) {
            if (q.ui == "reset") rawTake(Json::object(), false);
            else if (q.ui == "last") rawTake(m_rawLast, false);
            else if (q.ui == "copy") m_rawCopied = m_raw->now;
            else if (q.ui == "paste") rawTake(m_rawCopied, false);
            else nameBrush("Create Preset", "Preset " + std::to_string(m_rawKept.size() + 1), [this](const std::string& n) { Json own = m_raw->now; for (const char* k_ : {"masks", "fixes", "guides"}) own.asObject().erase(k_); m_rawKept.push(object({{"name", Json(n)}, {"raw", own}})); keepRaw(); });
        });
    }, false, {}, 18);
    float by = strip.bottom() - 8 - 3 * 36;
    for (const auto& [id, name, tip] : std::initializer_list<std::array<const char*, 3>>{{"zoom", "zoom", "Zoom: press to come nearer, Alt to go back"}, {"hand", "hand", "Hand (Space)"}, {"grid", "grid", "Grid (V)"}}) {
        const bool on = std::string_view(id) == "grid" ? w.grid : w.tool == id;
        iconButton(std::string("raw:tool:") + id, name, {strip.x + 4, by, 32, 32}, tip, [this, id = std::string(id)] { if (id == "grid") m_raw->grid = !m_raw->grid; else m_raw->tool = m_raw->tool == id ? "" : id; redraw(); }, on, {}, 18);
        by += 36;
    }

    // How it is looked at, and the end of it.
    const Rect foot{2, m_h - kFoot - 2, m_w - 4, kFoot};
    m_c->fillRoundRect(foot, S::panelRadius, C::bar);
    const Rect zb{foot.x + 12, foot.y + 11, 116, 26};
    dropdown("raw:zoom", (w.zoom <= 0 ? "Fit  " : "") + std::to_string(static_cast<int>(std::lround(rawScale() * m_c->scale().factor() * 100))) + "%", zb, [this, zb] {
        std::vector<Row> rows;
        for (const auto& [v, n] : std::initializer_list<std::pair<const char*, const char*>>{{"0", "Fit in View"}, {"0.25", "25%"}, {"0.5", "50%"}, {"1", "100%"}, {"2", "200%"}, {"4", "400%"}}) { Row q; q.label = n; q.ui = v; rows.push_back(std::move(q)); }
        openMenu(std::move(rows), zb.x, zb.y - 170, [this](const Row& q) { const double v = std::atof(q.ui.c_str()); if (v <= 0) m_raw->zoom = 0; else rawZoom(v / m_c->scale().factor(), m_raw->view.w / 2, m_raw->view.h / 2); redraw(); });
    });
    constexpr std::array<const char*, 4> ways{"After", "Before / After", "Side by Side", "Before"};
    const float mid = side - (w.path.empty() ? 200.0f : 260.0f);
    iconButton("raw:compare", "compare", {mid, foot.y + 9, 32, 30}, "Before and after (Q)", [this] { m_raw->compare = (m_raw->compare + 1) % 4; redraw(); }, w.compare != 0, {}, 18);
    text(ways[static_cast<std::size_t>(w.compare)], {mid + 38, foot.y + 9, 100, 30}, 12, C::textMuted);
    iconButton("raw:whole", w.whole ? "eye" : "eye-off", {mid + 150, foot.y + 9, 32, 30}, "All the settings on or off (P)", [this] { m_raw->whole = !m_raw->whole; redraw(); }, false, {}, 18);
    if (!w.path.empty()) button("raw:done", "Done", {foot.right() - 292, foot.y + 9, 86, 30}, [this] { keepBeside(); closeRaw(false); });
    button("raw:cancel", "Cancel", {foot.right() - 196, foot.y + 9, 86, 30}, [this] { closeRaw(false); });
    button("raw:ok", w.path.empty() ? "OK" : "Open", {foot.right() - 100, foot.y + 9, 86, 30}, [this] { closeRaw(true); }, true);
    m_painter.place(1, 0);
}

}  // namespace foto

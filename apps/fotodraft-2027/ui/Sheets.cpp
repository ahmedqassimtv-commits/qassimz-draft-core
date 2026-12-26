// FotoDraft 2027 - the large dialogs: a new document with its sizes, the preferences, the keyboard shortcuts, the tool
// strip, and a workspace of one's own. What they set is kept here too.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
// ---- what can be set: where it is shown, what it is called, and how it comes
struct Pref {
    const char *page, *key, *label, *start;
    double min = 0, max = 0;
    const char* unit = "";
    std::vector<std::pair<const char*, const char*>> choices = {};  // none and no range: on or off
};
const std::vector<Pref>& prefs() {
    static const std::vector<Pref> all{
        {"General", "general.home", "Show the home screen when nothing is open", "1"},
        {"General", "general.freeScale", "Use Legacy Free Transform", "0"},
        {"General", "general.skipTransform", "Place pictures without the transform box", "0"},
        {"General", "general.brushLayer", "Make a new layer when painting on one that is not pixels", "0"},
        {"Interface", "interface.theme", "Colour theme", "dark", 0, 0, "", {{"darkest", "Darkest"}, {"dark", "Dark"}, {"light", "Light"}}},
        {"Interface", "interface.accent", "Highlight colour", "blue", 0, 0, "", {{"blue", "Blue"}, {"amber", "Amber"}}},
        {"Interface", "interface.menuColours", "Show menu colours", "1"},
        {"Workspace", "workspace.lock", "Lock the workspace, so panels stay where they are", "0"},
        {"Tools", "tools.shift", "Use Shift for the next tool of a group", "1"},
        {"Tools", "tools.spring", "Holding a tool's letter lends the tool until it is let go", "1"},
        {"Tools", "tools.hover", "Show a tool's group when the pointer rests on it", "0"},
        {"Tools", "tools.columns", "The tools stand in two columns", "0"},
        {"Tools", "brushes.stroke", "The Brushes panel shows how each brush paints", "1"},
        {"Interface", "color.fields", "Show the numbers of a colour in the Color panel", "0"},
        {"Tools", "tools.wheelZoom", "Zoom with the scroll wheel", "0"},
        {"Tools", "tools.animatedZoom", "Animated zoom", "1"},
        {"Tools", "crop.overlay", "Lines over a crop", "thirds", 0, 0, "", {{"thirds", "Rule of thirds"}, {"grid", "Grid"}, {"diagonal", "Diagonal"}, {"triangle", "Triangle"}, {"golden", "Golden ratio"}, {"spiral", "Golden spiral"}}},
        {"Tools", "crop.show", "They show", "auto", 0, 0, "", {{"auto", "While the crop changes"}, {"always", "Always"}, {"never", "Never"}}},
        {"Tools", "crop.outside", "Show what a crop takes away", "1"},
        {"Tools", "crop.shield", "Darken what a crop takes away", "1"},
        {"Tools", "crop.opacity", "By how much", "75", 0, 100, "%"},
        {"File Handling", "file.background", "Save in the background", "1"},
        {"File Handling", "file.recovery", "Keep recovery copies every", "10", 0, 0, "", {{"0", "Never"}, {"5", "5 minutes"}, {"10", "10 minutes"}, {"15", "15 minutes"}, {"30", "30 minutes"}, {"60", "1 hour"}}},
        {"File Handling", "file.recent", "Recent files to show", "20", 0, 100},
        {"Plug-ins", "plugins.extra", "Look in a folder of my own too", "0"},
        {"Performance", "performance.card", "Use the graphics card", "1"},
        {"Performance", "performance.history", "History states", "50", 1, 1000},
        {"Cursors", "cursors.brush", "Painting cursor", "tip", 0, 0, "", {{"tip", "Brush tip"}, {"precise", "Precise"}, {"standard", "Standard"}}},
        {"Cursors", "cursors.cross", "Show a crosshair in the brush tip", "0"},
        {"Units & Rulers", "units.rulers", "Rulers", "px", 0, 0, "", {{"px", "Pixels"}, {"in", "Inches"}, {"cm", "Centimeters"}, {"mm", "Millimeters"}, {"pt", "Points"}, {"pc", "Picas"}, {"%", "Percent"}}},
        {"Interface", "status.shows", "The foot of the window shows", "size", 0, 0, "", {{"size", "Document dimensions"}, {"sizes", "Document sizes"}, {"profile", "Document profile"}, {"timing", "Timing"}, {"layers", "Layer count"}, {"tool", "Current tool"}}},
        {"Units & Rulers", "units.print", "New documents for print", "300", 1, 2400, "ppi"},
        {"Units & Rulers", "units.screen", "New documents for the screen", "72", 1, 2400, "ppi"},
        {"Guides & Grid", "guides.colour", "Guides are", "accent", 0, 0, "", {{"accent", "Highlight colour"}, {"green", "Green"}, {"yellow", "Yellow"}, {"red", "Red"}}},
        {"Guides & Grid", "guides.lock", "Lock guides", "0"},
        {"Guides & Grid", "guides.smart", "Smart guides: show what a moved layer is in line with", "1"},
        {"Guides & Grid", "snap.on", "Snap", "1"},
        {"Guides & Grid", "snap.guides", "Snap to guides", "1"},
        {"Guides & Grid", "snap.grid", "Snap to the grid while it is shown", "1"},
        {"Guides & Grid", "snap.layers", "Snap to layers", "1"},
        {"Guides & Grid", "snap.bounds", "Snap to the edges and the middle of the picture", "1"},
        {"Guides & Grid", "grid.every", "A grid line every", "100", 1, 10000, "px"},
        {"Guides & Grid", "grid.parts", "Divided into", "4", 1, 100},
    };
    return all;
}
const Pref* prefOf(std::string_view key) {
    const auto it = std::ranges::find_if(prefs(), [&](const Pref& p) { return key == p.key; });
    return it == prefs().end() ? nullptr : &*it;
}

// ---- the sizes a new document starts from
struct Size { const char* name; double w, h; const char* unit; };
struct Shelf { const char* name; double ppi; std::vector<Size> sizes; };
const std::vector<Shelf>& shelves() {
    static const std::vector<Shelf> all{
        {"Photo", 300, {{"Landscape 3 \u00D7 2", 3, 2, "in"}, {"Landscape 6 \u00D7 4", 6, 4, "in"}, {"Landscape 7 \u00D7 5", 7, 5, "in"}, {"Landscape 10 \u00D7 8", 10, 8, "in"}, {"Portrait 2 \u00D7 3", 2, 3, "in"}, {"Portrait 4 \u00D7 6", 4, 6, "in"}, {"Portrait 5 \u00D7 7", 5, 7, "in"}, {"Portrait 8 \u00D7 10", 8, 10, "in"}}},
        {"Print", 300, {{"A4", 210, 297, "mm"}, {"A3", 297, 420, "mm"}, {"A5", 148, 210, "mm"}, {"A6", 105, 148, "mm"}, {"B5", 176, 250, "mm"}, {"Letter", 8.5, 11, "in"}, {"Legal", 8.5, 14, "in"}, {"Tabloid", 11, 17, "in"}, {"Business card", 90, 50, "mm"}}},
        {"Art & Illustration", 300, {{"Poster", 18, 24, "in"}, {"Postcard", 6, 4, "in"}, {"Square print", 20, 20, "cm"}, {"Canvas", 3000, 4000, "px"}, {"Pixel grid", 1000, 1000, "px"}, {"Wide banner", 4096, 1024, "px"}}},
        {"Web", 72, {{"Web page", 1366, 768, "px"}, {"Large page", 1920, 1080, "px"}, {"Very large page", 2560, 1440, "px"}, {"Small page", 1280, 800, "px"}, {"Square post", 1080, 1080, "px"}, {"Portrait post", 1080, 1350, "px"}, {"Story", 1080, 1920, "px"}, {"Video cover", 1280, 720, "px"}, {"Page cover", 1640, 624, "px"}}},
        {"Mobile", 72, {{"Phone", 1170, 2532, "px"}, {"Large phone", 1290, 2796, "px"}, {"Tall phone", 1080, 2400, "px"}, {"Phone, wide screen", 1440, 3120, "px"}, {"Tablet", 1668, 2388, "px"}, {"Large tablet", 2048, 2732, "px"}, {"Watch", 410, 502, "px"}}},
        {"Film & Video", 72, {{"HD 1080p", 1920, 1080, "px"}, {"HD 720p", 1280, 720, "px"}, {"4K UHD", 3840, 2160, "px"}, {"4K DCI", 4096, 2160, "px"}, {"2K DCI", 2048, 1080, "px"}, {"8K UHD", 7680, 4320, "px"}, {"Upright 1080p", 1080, 1920, "px"}, {"Square 1080", 1080, 1080, "px"}}},
    };
    return all;
}
double perInch(std::string_view unit, double ppi) { return unit == "in" ? 1 : unit == "cm" ? 2.54 : unit == "mm" ? 25.4 : unit == "pt" ? 72 : unit == "pc" ? 6 : ppi; }
double toPixels(double v, std::string_view unit, double ppi) { return v / perInch(unit, ppi) * ppi; }
constexpr std::array<std::pair<const char*, const char*>, 6> kUnits{{{"px", "Pixels"}, {"in", "Inches"}, {"cm", "Centimeters"}, {"mm", "Millimeters"}, {"pt", "Points"}, {"pc", "Picas"}}};
std::string unitName(std::string_view u) { for (const auto& [k, n] : kUnits) if (u == k) return n; return "Pixels"; }
int digitsOf(std::string_view u) { return u == "px" ? 0 : u == "in" || u == "cm" ? 2 : 1; }

struct Line { std::string id, label, menu, key; bool head = false; };
void linesOf(const std::vector<Row>& rows, const std::string& under, const std::string& shown, const std::string& menu, std::vector<Line>& out) {
    for (const Row& r : rows) {
        if (r.separator || !r.dynamic.empty()) continue;
        const std::string id = under + " > " + r.label;
        if (!r.items.empty()) linesOf(r.items, id, shown + r.label + " > ", menu, out);
        else out.push_back({id, shown + r.label, menu, r.key});
    }
}
}  // namespace

// ---------------------------------------------------------------- settings
std::string Editor::setting(const std::string& key) const {
    if (const auto it = m_settings.find(key); it != m_settings.end()) return it->second;
    const Pref* p = prefOf(key);
    return p ? p->start : "";
}
double Editor::settingNumber(const std::string& key) const { return std::atof(setting(key).c_str()); }
void Editor::set(const std::string& key, const std::string& value) {
    const Pref* p = prefOf(key);
    if (!p) return;
    if (p->max > p->min) { const double v = std::clamp(std::atof(value.c_str()), p->min, p->max); m_settings[key] = trimmed(v, 0); }
    else if (!p->choices.empty()) { if (std::ranges::any_of(p->choices, [&](const auto& c) { return value == c.first; })) m_settings[key] = value; }
    else m_settings[key] = value == "1" ? "1" : "0";
    if (m_settings[key] == p->start) m_settings.erase(key);
    if (key == "interface.theme" || key == "interface.accent") setTheme(setting("interface.theme"), setting("interface.accent"));
    if (key == "plugins.extra") lookForPlugins();
    if (key == "performance.card") { const bool on = turnedOn(key); qd_photo_use_card(on); if (on) qd_gpu_prepare(); }
    if (key == "performance.history") for (Doc& d : m_docs) qd_photo_history_limit(d.photo.get(), static_cast<int>(settingNumber(key)));
    remind();
    redraw();
}

// A size as people say it: two numbers with a unit or none, or a name of one that is known.
std::optional<Editor::Preset> Editor::sizeIn(const std::string& said) const {
    const std::string s = lower(said);
    std::vector<double> n;
    std::string words;
    for (std::size_t i = 0; i < s.size();) {
        if ((s[i] >= '0' && s[i] <= '9') && (i == 0 || !((s[i - 1] >= 'a' && s[i - 1] <= 'z')))) {
            char* end = nullptr;
            n.push_back(std::strtod(s.c_str() + i, &end));
            i = static_cast<std::size_t>(end - s.c_str());
        } else words += s[i++];
    }
    if (n.size() >= 2) {
        const std::string unit = words.find("mm") != std::string::npos ? "mm" : words.find("cm") != std::string::npos ? "cm" : words.find("in") != std::string::npos || words.find('"') != std::string::npos ? "in" : "px";
        const double ppi = settingNumber(unit == "px" ? "units.screen" : "units.print"), w = std::round(toPixels(n[0], unit, ppi)), h = std::round(toPixels(n[1], unit, ppi));
        if (!(w >= 1 && h >= 1 && w <= 30000 && h <= 30000)) return std::nullopt;
        return Preset{trimmed(n[0], digitsOf(unit)) + " \u00D7 " + trimmed(n[1], digitsOf(unit)) + " " + unit, w, h, "px", ppi};
    }
    const auto first = s.find_first_not_of(' '), last = s.find_last_not_of(' ');
    if (first == std::string::npos) return std::nullopt;
    const std::string want = s.substr(first, last - first + 1);
    const Size* like = nullptr;
    double ppi = 72;
    for (const Shelf& k : shelves())
        for (const Size& z : k.sizes) {
            const std::string name = lower(z.name);
            if (name == want) return Preset{z.name, std::round(toPixels(z.w, z.unit, k.ppi)), std::round(toPixels(z.h, z.unit, k.ppi)), "px", k.ppi};
            if (!like && want.size() > 2 && (name.find(want) != std::string::npos || want.find(name) != std::string::npos)) { like = &z; ppi = k.ppi; }
        }
    if (!like) return std::nullopt;
    return Preset{like->name, std::round(toPixels(like->w, like->unit, ppi)), std::round(toPixels(like->h, like->unit, ppi)), "px", ppi};
}

// The menus' keys and the tool strip, from how they come and what the person changed.
void Editor::customise() {
    const auto keyed = [&](const auto& self, std::vector<Row>& rows, const std::string& under) -> void {
        for (Row& r : rows) {
            const std::string id = under + " > " + r.label;
            if (const auto it = m_keys.find(id); it != m_keys.end()) r.key = it->second;
            if (const auto it = m_menus.find(id); it != m_menus.end()) { r.hidden = it->second == "-"; if (!r.hidden) r.tint = it->second; }
            self(self, r.items, id);
        }
    };
    m_spec = m_asItComes;
    for (Menu& m : m_spec.menus) keyed(keyed, m.items, m.title);
    std::map<std::string, Tool> tools;
    for (auto& g : m_spec.tools)
        for (Tool& t : g) {
            if (const auto it = m_keys.find("tool:" + t.id); it != m_keys.end()) t.key = it->second;
            tools[t.id] = t;
        }
    if (!m_bar.empty()) {
        std::vector<std::vector<Tool>> strip;
        std::vector<std::string> seen;
        for (const auto& g : m_bar) {
            std::vector<Tool> group;
            for (const std::string& id : g)
                if (tools.contains(id) && std::ranges::find(seen, id) == seen.end()) { group.push_back(tools[id]); seen.push_back(id); }
            if (!group.empty() || (g.size() == 1 && g[0] == "-")) strip.push_back(std::move(group));
        }
        for (const auto& g : m_asItComes.tools)
            for (const Tool& t : g) if (std::ranges::find(seen, t.id) == seen.end()) m_spec.extra.push_back(tools[t.id]);
        m_spec.tools = std::move(strip);
    }
    const auto was = std::exchange(m_groupTool, {});
    for (std::size_t g = 0; g < m_spec.tools.size(); ++g) {
        if (m_spec.tools[g].empty()) continue;
        std::string shows = m_spec.tools[g][0].id;
        for (const Tool& t : m_spec.tools[g])
            if (t.id == m_tool || std::ranges::any_of(was, [&](const auto& w) { return w.second == t.id; })) shows = t.id;
        m_groupTool[static_cast<int>(g)] = shows;
    }
}

void Editor::saveSpace(const std::string& name, bool keys, bool bar) {
    Space s;
    s.name = name;
    s.groups = m_groups;
    s.dock = m_dockW;
    if (keys) s.keys = m_keys;
    if (bar) s.bar = m_bar;
    std::erase_if(m_spaces, [&](const Space& k) { return k.name == name; });
    m_spaces.push_back(std::move(s));
    m_workspace = name;
    remind();
}

// ---------------------------------------------------------------- the dialog itself
void Editor::openSheet(Sheet s) {
    finishTool(true);
    m_field.reset();
    closeMenus();
    m_popups.clear();
    m_sheetLeaving.reset();
    std::erase_if(m_drift, [this](const auto& d) { return m_sheet && d.first == &m_sheet->scroll; });
    m_sheet = std::move(s);
    m_sheet->born = m_clock;
    redraw();
}

void Editor::closeSheet(bool ok) {
    if (!m_sheet) return;
    finishField(ok);
    Sheet& s = *m_sheet;
    if (ok && s.kind == Sheet::Kind::New) {
        const std::string unit = s.values["unit"];
        const double ppi = s.numbers["ppi"], w = std::round(toPixels(s.numbers["w"], unit, ppi)), h = std::round(toPixels(s.numbers["h"], unit, ppi));
        if (w < 1 || h < 1 || w > 30000 || h > 30000) { s.message = "Each side can be 1 to 30000 pixels"; redraw(); return; }
        const std::string back = s.values["back"], name = s.values["name"];
        const Preset used{trimmed(s.numbers["w"], digitsOf(unit)) + " \u00D7 " + trimmed(s.numbers["h"], digitsOf(unit)) + " " + unit, s.numbers["w"], s.numbers["h"], unit, ppi};
        if (!newDocument(static_cast<int>(w), static_cast<int>(h), back == "front" ? m_front : back == "back" ? m_back : back == "clear" ? "" : back, name)) return;
        qd_photo_start_resolution(photo(), static_cast<float>(ppi));
        refresh();
        std::erase_if(m_lastSizes, [&](const Preset& p) { return p.name == used.name && p.ppi == used.ppi; });
        m_lastSizes.insert(m_lastSizes.begin(), used);
        if (m_lastSizes.size() > 12) m_lastSizes.resize(12);
        remind();
    } else if (ok && s.kind == Sheet::Kind::Keys) {
        m_keys = s.keys;
        customise();
        remind();
    } else if (ok && s.kind == Sheet::Kind::Menus) {
        m_menus = s.keys;
        customise();
        remind();
    } else if (ok && s.kind == Sheet::Kind::Tools) {
        std::vector<std::vector<std::string>> came;
        for (const auto& g : m_asItComes.tools) { auto& ids = came.emplace_back(); for (const Tool& t : g) ids.push_back(t.id); if (ids.empty()) ids.emplace_back("-"); }
        m_bar = s.bar == came ? decltype(came){} : s.bar.empty() ? decltype(came){{"-"}} : s.bar;  // an empty strip is a choice too, not the one it comes with
        customise();
        remind();
    } else if (ok && s.kind == Sheet::Kind::Workspace) {
        std::string name = s.values["name"];
        while (!name.empty() && name.back() == ' ') name.pop_back();
        if (name.empty()) { s.message = "It needs a name"; redraw(); return; }
        for (const char* k : {"Essentials", "Painting", "Photography"}) if (name == k) { s.message = "That name belongs to a workspace that comes with the program"; redraw(); return; }
        saveSpace(name, s.numbers["keys"] > 0, s.numbers["bar"] > 0);
        say("The workspace \"" + name + "\" was saved");
    }
    std::erase_if(m_drift, [this](const auto& d) { return d.first == &m_sheet->scroll; });
    if (m_motion) { m_sheetLeaving = std::move(m_sheet); m_sheetLeft = m_clock; }
    m_sheet.reset();
    m_field.reset();
    redraw();
}

bool Editor::sheetKey(int vk, unsigned mods) {
    Sheet& s = *m_sheet;
    if (s.kind == Sheet::Kind::Keys && !s.chosen.empty()) {
        if (vk == 27) { s.chosen.clear(); redraw(); return true; }
        if (vk == 16 || vk == 17 || vk == 18) return true;  // a modifier by itself is on its way to something
        const bool tool = s.chosen.starts_with("tool:");
        const std::string key = vk == 8 && !mods ? std::string() : written({vk, mods});
        if (key.empty() && vk != 8) { s.message = "That key cannot be used"; redraw(); return true; }
        if (tool && !key.empty() && (key.size() != 1 || key[0] < 'A' || key[0] > 'Z')) { s.message = "A tool is chosen by one letter"; redraw(); return true; }
        if (!tool && !key.empty() && !(mods & (ModCtrl | ModAlt)) && key.find('F') == std::string::npos && key != "Delete" && key != "Tab") { s.message = "A command needs Ctrl or Alt, or an F key: plain letters choose tools"; redraw(); return true; }
        // Two commands never share one: the other loses it, and says so. Tools of a kind may.
        if (!tool && !key.empty()) {
            std::vector<Line> all;
            for (const Menu& m : m_asItComes.menus) linesOf(m.items, m.title, "", m.title, all);
            for (const Line& l : all) {
                const auto it = s.keys.find(l.id);
                if (l.id != s.chosen && (it != s.keys.end() ? it->second : l.key) == key) { s.keys[l.id] = ""; s.message = key + " was " + l.label + "'s, which has none now"; }
            }
        }
        s.keys[s.chosen] = key;
        s.chosen.clear();
        redraw();
        return true;
    }
    if (vk == 27) closeSheet(false);
    else if (vk == 13) closeSheet(true);
    return true;
}

void Editor::sheetTitle(const Rect& r, const std::string& title) {
    text(title, {r.x + 20, r.y, r.w - 80, 48}, 15, C::textStrong, 650);
    iconButton("sheet.x", "close", {r.right() - 40, r.y + 10, 28, 28}, "Close  (Esc)", [this] { closeSheet(false); }, false, {}, 13);
    m_c->fillRect({r.x, r.y + 48, r.w, 1}, C::divider);
}

void Editor::drawSheet() {
    if (!m_sheet) {
        if (!m_sheetLeaving) return;
        std::swap(m_sheet, m_sheetLeaving);
        ghost(m_sheetLeft, motion::closeMs, [this] { drawSheet(); });
        std::swap(m_sheet, m_sheetLeaving);
        return;
    }
    const float in = m_ghost ? 1.0f : since(m_sheet->born, motion::openMs);
    if (!m_ghost) m_painter.place(in, 0);
    hit({0, 0, m_w, m_h}, "sheet.behind").down = [](const Mouse&) {};
    m_c->fillRect({0, 0, m_w, m_h}, rgba(0x00000099));
    using Kind = Sheet::Kind;
    const Kind kind = m_sheet->kind;
    const float w = std::min(m_w - 32, kind == Kind::New ? 1000.0f : kind == Kind::Workspace ? 400.0f : 780.0f), h = std::min(m_h - 32, kind == Kind::New ? 640.0f : kind == Kind::Workspace ? 260.0f : 580.0f);
    const Rect r{std::round((m_w - w) / 2), std::round((m_h - h) / 2), w, h};
    if (!m_ghost) m_painter.place(in, (1 - in) * motion::openRise);
    m_c->fillRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 6}, kPopoverRadius + 1, rgba(0x00000080));
    m_c->fillRoundRect(r, kPopoverRadius, ControlInk::popover);
    m_c->strokeRoundRect(r, kPopoverRadius, 1, ControlInk::popoverBorder);
    hit(r, "sheet");
    if (kind == Kind::New) drawNewSheet(r);
    else if (kind == Kind::Preferences) drawPreferences(r);
    else if (kind == Kind::Keys) drawKeysSheet(r);
    else if (kind == Kind::Menus) drawMenusSheet(r);
    else if (kind == Kind::Tools) drawToolsSheet(r);
    else drawSpaceSheet(r);
    if (!m_ghost) m_painter.place(1, 0);
}

// ---------------------------------------------------------------- a new document
void Editor::newSheet() {
    Sheet s;
    s.kind = Sheet::Kind::New;
    s.page = m_lastSizes.empty() ? "Web" : "Recent";
    s.values = {{"name", "Untitled-" + std::to_string(m_untitled + 1)}, {"unit", "px"}, {"back", "#FFFFFF"}};
    s.numbers = {{"w", 1920}, {"h", 1080}, {"ppi", settingNumber("units.screen")}};
    openSheet(std::move(s));
    if (!m_lastSizes.empty()) takePreset(m_lastSizes.front());
}
void Editor::takePreset(const Preset& p) {
    if (!m_sheet) return;
    m_sheet->numbers["w"] = p.width;
    m_sheet->numbers["h"] = p.height;
    m_sheet->numbers["ppi"] = p.ppi;
    m_sheet->values["unit"] = p.unit;
    m_sheet->chosen = p.name;
    m_sheet->message.clear();
    redraw();
}

void Editor::drawNewSheet(const Rect& r) {
    Sheet& s = *m_sheet;
    sheetTitle(r, "New Document");
    const float side = 288, ry = r.y + 49;
    // The shelves across the top, and what is on the one that is chosen.
    float x = r.x + 20;
    std::vector<std::string> pages{"Recent", "Saved"};
    for (const Shelf& k : shelves()) pages.emplace_back(k.name);
    for (const std::string& p : pages) {
        const float w = measure(p, 13) + 4;
        const bool on = s.page == p;
        const std::string id = "shelf:" + p;
        text(p, {x, ry, w, 44}, 13, on ? C::textStrong : ink(id, C::textStrong, C::textMuted), on ? 600 : 400);
        if (on) { const Rect u = flow("tabline:shelves", Rect{x - r.x, 0, w - 4, 2}); m_c->fillRoundRect({r.x + u.x, ry + 40, u.w, 2}, 1, C::accent); }
        hit({x - 6, ry, w + 12, 44}, id).down = [this, p](const Mouse&) { m_sheet->page = p; m_sheet->scroll = 0; };
        x += w + 20;
    }
    std::vector<Preset> list;
    if (s.page == "Recent") list = m_lastSizes;
    else if (s.page == "Saved") list = m_presets;
    else for (const Shelf& k : shelves()) if (s.page == k.name) for (const Size& z : k.sizes) list.push_back({z.name, z.w, z.h, z.unit, setting(k.ppi > 100 ? "units.print" : "units.screen").empty() ? k.ppi : settingNumber(k.ppi > 100 ? "units.print" : "units.screen")});
    const Rect grid{r.x + 20, ry + 56, r.w - side - 40, r.bottom() - ry - 56 - 16};
    const int n = std::max(1, static_cast<int>((grid.w + 12) / 150));
    const float cw = (grid.w - 12 * static_cast<float>(n - 1)) / static_cast<float>(n), ch = 138;
    if (list.empty()) text(s.page == "Saved" ? "Sizes you save with the button beside the name stay here" : "The sizes you use show up here", {grid.x, grid.y + 60, grid.w, 22}, 13, C::textMuted, 400, 1);
    m_c->pushClip(grid);
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Preset& p = list[i];
        const Rect b{grid.x + static_cast<float>(i % static_cast<std::size_t>(n)) * (cw + 12), grid.y + static_cast<float>(i / static_cast<std::size_t>(n)) * (ch + 12) - s.scroll, cw, ch};
        if (b.bottom() < grid.y || b.y > grid.bottom()) continue;
        const std::string id = "preset:" + std::to_string(i);
        const bool on = s.chosen == p.name && s.numbers["w"] == p.width && s.numbers["h"] == p.height;
        m_c->fillRoundRect(b, kMedium.radius, on ? C::accentSoft : C::bar);
        if (on) m_c->strokeRoundRect(b, kMedium.radius, 1.5f, C::accent); else lit(b, kMedium.radius, id);
        const float big = 58, k = big / static_cast<float>(std::max(p.width, p.height)), pw = std::max(6.0f, static_cast<float>(p.width) * k), ph = std::max(6.0f, static_cast<float>(p.height) * k);
        m_c->strokeRoundRect({std::round(b.x + (b.w - pw) / 2), std::round(b.y + 14 + (big - ph) / 2), std::round(pw), std::round(ph)}, 2, 1.5f, on ? C::textStrong : C::textFaint);
        text(p.name, {b.x + 6, b.y + 86, b.w - 12, 18}, 12.5f, C::textStrong, 500, 1);
        text(trimmed(p.width, digitsOf(p.unit)) + " \u00D7 " + trimmed(p.height, digitsOf(p.unit)) + " " + p.unit + "  \u00B7  " + trimmed(p.ppi, 0) + " ppi", {b.x + 6, b.y + 105, b.w - 12, 16}, 11, C::textMuted, 400, 1);
        hit(b, id).down = [this, p](const Mouse& m) { takePreset(p); if (m.twice) closeSheet(true); };
        if (s.page == "Saved") iconButton(id + ".drop", "trash", {b.right() - 28, b.y + 4, 24, 24}, "Delete this size", [this, i] { m_presets.erase(m_presets.begin() + static_cast<std::ptrdiff_t>(i)); remind(); }, false, {}, 13);
    }
    m_c->popClip();
    scrollbar("sheet.scroll", {grid.x, grid.y, grid.w + 12, grid.h}, static_cast<float>((list.size() + static_cast<std::size_t>(n) - 1) / static_cast<std::size_t>(n)) * (ch + 12), s.scroll);

    // What it will be made with.
    const Rect d{r.right() - side, ry, side, r.bottom() - ry};
    m_c->fillRect({d.x, d.y, 1, d.h}, C::divider);
    const float dx = d.x + 20, dw = d.w - 40;
    float y = d.y + 14;
    const auto name = [&](std::string_view t) { text(t, {dx, y, dw, 18}, 12, C::textMuted); y += 20; };
    text("Preset details", {dx, y, dw, 20}, 13, C::textStrong, 600);
    y += 28;
    textField("new.name", {dx, y, dw - 34, 28}, s.values["name"], [this](const std::string& t, bool) { if (m_sheet) m_sheet->values["name"] = t; }, "Name");
    iconButton("new.keep", "download", {d.right() - 48, y, 28, 28}, "Keep this size under Saved", [this] {
        Sheet& k = *m_sheet;
        const Preset p{k.values["name"], k.numbers["w"], k.numbers["h"], k.values["unit"], k.numbers["ppi"]};
        std::erase_if(m_presets, [&](const Preset& q) { return q.name == p.name; });
        m_presets.push_back(p);
        k.page = "Saved";
        k.chosen = p.name;
        remind();
    });
    y += 40;
    const std::string unit = s.values["unit"];
    const double most = 30000 / s.numbers["ppi"] * perInch(unit, s.numbers["ppi"]);
    name("Width");
    const auto number1 = [&](const char* key, const Rect& q, double min, double max, const char* u, int digits) {
        number(std::string("new.") + key, "", q, s.numbers[key], min, max, digits ? 0.1 : 1, u, [this, k = std::string(key)](double v, bool) { if (m_sheet) { m_sheet->numbers[k] = v; m_sheet->chosen.clear(); } }, digits);
    };
    number1("w", {dx, y, 104, 28}, unit == "px" ? 1 : 0.01, most, "", digitsOf(unit));
    const Rect ub{dx + 112, y, dw - 112, 28};
    dropdown("new.unit", unitName(unit), ub, [this, ub] {
        std::vector<Row> rows;
        for (const auto& [k, label] : kUnits) { Row q; q.label = label; q.ui = k; q.check = m_sheet->values["unit"] == k ? "on" : ""; rows.push_back(q); }
        openMenu(rows, ub.x, ub.bottom() + 4, [this](const Row& k) {  // the size stays, only its numbers change
            Sheet& z = *m_sheet;
            const double ppi = z.numbers["ppi"], by = perInch(k.ui, ppi) / perInch(z.values["unit"], ppi);
            const double round = std::pow(10, digitsOf(k.ui));
            for (const char* e : {"w", "h"}) z.numbers[e] = std::round(z.numbers[e] * by * round) / round;
            z.values["unit"] = k.ui;
        });
    });
    y += 38;
    name("Height");
    number1("h", {dx, y, 104, 28}, unit == "px" ? 1 : 0.01, most, "", digitsOf(unit));
    const bool wide = s.numbers["w"] > s.numbers["h"];
    for (const bool lies : {false, true}) {  // upright, then lying
        const Rect b{dx + 112 + (lies ? 34.0f : 0.0f), y, 28, 28};
        const std::string id = lies ? "new.lies" : "new.stands";
        const bool on = s.numbers["w"] != s.numbers["h"] && lies == wide;
        if (on) m_c->fillRoundRect(b, kSmall.radius, C::controlRaised); else lit(b, kSmall.radius, id);
        m_c->strokeRoundRect(lies ? Rect{b.x + 6, b.y + 9, 16, 10} : Rect{b.x + 9, b.y + 6, 10, 16}, 1.5f, 1.5f, on ? C::textStrong : C::textMuted);
        Hit& h = hit(b, id);
        h.tip = lies ? "Landscape" : "Portrait";
        h.down = [this, on](const Mouse&) { if (!on) std::swap(m_sheet->numbers["w"], m_sheet->numbers["h"]); };
    }
    y += 38;
    name("Resolution");
    number1("ppi", {dx, y, 104, 28}, 1, 2400, "", 0);
    text("pixels an inch", {dx + 114, y, dw - 114, 28}, 12, C::textMuted);
    y += 38;
    name("Color mode");
    dropdown("new.mode", "RGB Color", {dx, y, dw - 90, 28}, {}, "Only RGB in this version");
    dropdown("new.depth", "8 bit", {d.right() - 20 - 82, y, 82, 28}, {}, "Only 8 bits a channel in this version");
    y += 38;
    name("Background contents");
    const auto backName = [](const std::string& b) { return b == "#FFFFFF" ? "White" : b == "#000000" ? "Black" : b == "back" ? "Background color" : b == "front" ? "Foreground color" : "Transparent"; };
    const Rect bb{dx, y, dw - 36, 28};
    dropdown("new.back", backName(s.values["back"]), bb, [this, bb, backName] {
        std::vector<Row> rows;
        for (const char* k : {"#FFFFFF", "#000000", "back", "front", "clear"}) { Row q; q.label = backName(k); q.ui = k; q.check = m_sheet->values["back"] == k ? "on" : ""; rows.push_back(q); }
        openMenu(rows, bb.x, bb.bottom() + 4, [this](const Row& k) { m_sheet->values["back"] = k.ui; });
    });
    const std::string back = s.values["back"];
    if (back != "clear") swatch({d.right() - 48, y, 28, 28}, back == "front" ? m_front : back == "back" ? m_back : back, 4);
    else m_c->strokeRoundRect({d.right() - 48, y, 28, 28}, 4, 1, C::trackSplit);
    y += 40;
    const double pw = std::round(toPixels(s.numbers["w"], unit, s.numbers["ppi"])), ph = std::round(toPixels(s.numbers["h"], unit, s.numbers["ppi"]));
    text(s.message.empty() ? trimmed(pw, 0) + " \u00D7 " + trimmed(ph, 0) + " px, " + trimmed(pw * ph / 1e6, 1) + " megapixels" : s.message, {dx, y, dw, 18}, 11.5f, s.message.empty() ? C::textFaint : C::renderYellow);
    button("sheet.ok", "Create", {d.right() - 20 - 96, r.bottom() - 46, 96, 30}, [this] { closeSheet(true); }, true);
    button("sheet.cancel", "Close", {d.right() - 20 - 96 - 92, r.bottom() - 46, 84, 30}, [this] { closeSheet(false); });
}

// ---------------------------------------------------------------- preferences
void Editor::drawPreferences(const Rect& r) {
    Sheet& s = *m_sheet;
    sheetTitle(r, "Preferences");
    const float side = 184;
    std::vector<std::string> pages;
    for (const Pref& p : prefs()) if (std::ranges::find(pages, p.page) == pages.end()) pages.emplace_back(p.page);
    if (std::ranges::find(pages, s.page) == pages.end()) s.page = pages.front();
    float y = r.y + 60;
    for (const std::string& p : pages) {
        nav("pref.page:" + p, p, {}, {r.x + 12, y, side - 24, 30}, s.page == p, [this, p] { m_sheet->page = p; m_sheet->message.clear(); });
        y += 32;
    }
    m_c->fillRect({r.x + side, r.y + 49, 1, r.h - 49}, C::divider);
    const float x = r.x + side + 24, w = r.right() - 24 - x;
    y = r.y + 64;
    text(s.page, {x, y, w, 22}, 15, C::textStrong, 600);
    y += 36;
    for (const Pref& p : prefs()) {
        if (s.page != p.page) continue;
        const std::string id = std::string("pref:") + p.key, key = p.key, now = setting(key);
        if (!p.choices.empty()) {
            text(p.label, {x, y, w - 200, 30}, 13, C::text);
            const Rect b{r.right() - 24 - 180, y + 1, 180, 28};
            std::string shown = now;
            for (const auto& [k, name] : p.choices) if (now == k) shown = name;
            dropdown(id, shown, b, [this, b, key, choices = p.choices] {
                std::vector<Row> rows;
                for (const auto& [k, name] : choices) { Row q; q.label = name; q.ui = k; q.check = setting(key) == k ? "on" : ""; rows.push_back(q); }
                openMenu(rows, b.x, b.bottom() + 4, [this, key](const Row& k) { set(key, k.ui); });
            });
        } else if (p.max > p.min) {
            text(p.label, {x, y, w - 200, 30}, 13, C::text);
            number(id, "", {r.right() - 24 - 100, y + 1, 100, 28}, settingNumber(key), p.min, p.max, 1, p.unit, [this, key](double v, bool live) { if (!live) set(key, trimmed(v, 0)); });
        } else {
            checkbox(id, p.label, x, y, 30, now == "1", [this, key, on = now == "1"] { set(key, on ? "0" : "1"); });
        }
        y += 38;
    }
    if (s.page == "Workspace") {
        button("pref.spaces", "Restore the workspaces that come with it", {x, y + 6, 270, 28}, [this] { workspace("Essentials"); m_sheet->message = "Every panel is back in its place"; });
        y += 44;
    }
    if (s.page == "Plug-ins") y = drawPluginPage(x, y, w);
    if (s.page == "Performance") {
        // What the card is and whether it helps, in words: whoever wonders why a picture is slow looks here first.
        auto j = Json::parse(qd_photo_card_json());
        const Json card = j ? std::move(*j) : Json::object();
        const std::string name = card.at("name").asString();
        const char* how = !turnedOn("performance.card") ? "Off: the processor does all of it."
                        : name.empty() ? "Not ready: the processor does all of it until a graphics card answers."
                        : card.at("software").asBool() ? "This computer has no graphics card of its own, so the processor does all of it."
                        : card.at("working").asBool() ? "In use: it puts the layers together and runs the filters that take long."
                        : "Not in use: the card stopped answering. Open the program again to try once more.";
        y += 6;
        m_c->fillRoundRect({x, y, w, 62}, 6, C::field);
        const double memory = card.at("memoryMB").asNumber() / 1024;
        text(name.empty() ? "Graphics card" : memory >= 1 ? name + "  \u2022  " + trimmed(memory, 0) + " GB" : name, {x + 14, y + 9, w - 28, 20}, 13, C::text, 600);
        text(how, {x + 14, y + 32, w - 28, 18}, 11.5f, C::textMuted);
        y += 74;
        text("Saving and exporting are always the processor's work.", {x, y, w, 18}, 11.5f, C::textFaint);
    }
    if (s.page == "General") {
        button("pref.reset", "Reset all preferences", {x, y + 6, 170, 28}, [this] {
            m_settings.clear();
            setTheme(setting("interface.theme"), setting("interface.accent"));
            m_sheet->message = "All preferences are as they come. Shortcuts and tools have a reset of their own.";
            remind();
        });
        y += 44;
    }
    text(s.message, {x, r.bottom() - 46, w - 110, 30}, 12, C::textMuted);
    button("sheet.ok", "Done", {r.right() - 24 - 84, r.bottom() - 46, 84, 30}, [this] { closeSheet(true); }, true);
}

// ---------------------------------------------------------------- keyboard shortcuts
void Editor::drawKeysSheet(const Rect& r) {
    Sheet& s = *m_sheet;
    sheetTitle(r, "Keyboard Shortcuts");
    if (s.page.empty()) s.page = "All";
    float x = r.x + 20;
    for (const char* p : {"All", "Menus", "Tools", "Changed"}) {
        const float w = measure(p, 13) + 22;
        nav(std::string("keys.page:") + p, p, {}, {x, r.y + 60, w, 28}, s.page == p, [this, k = std::string(p)] { m_sheet->page = k; m_sheet->scroll = 0; });
        x += w + 6;
    }
    textField("keys.find", {r.right() - 20 - 220, r.y + 60, 220, 28}, s.values["find"], [this](const std::string& t, bool) { if (m_sheet) { m_sheet->values["find"] = t; m_sheet->scroll = 0; } }, "Find a command or its keys");
    std::vector<Line> all;
    if (s.page != "Menus") for (const auto& g : m_asItComes.tools) for (const Tool& t : g) all.push_back({"tool:" + t.id, t.label, "Tools", t.key});
    if (s.page != "Tools") for (const Menu& m : m_asItComes.menus) linesOf(m.items, m.title, "", m.title, all);
    const auto low = [](std::string t) { for (char& c : t) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return t; };
    const std::string find = low(s.values["find"]);
    std::vector<Line> list;
    std::string menu;
    for (Line& l : all) {
        const auto it = s.keys.find(l.id);
        const std::string was = l.key;
        if (it != s.keys.end()) l.key = it->second;
        if (s.page == "Changed" && l.key == was) continue;
        if (!find.empty() && low(l.label).find(find) == std::string::npos && low(l.key).find(find) == std::string::npos) continue;
        if (l.menu != menu) { menu = l.menu; list.push_back({"", menu, menu, "", true}); }
        list.push_back(l);
    }
    const Rect area{r.x + 20, r.y + 100, r.w - 40, r.h - 100 - 64};
    m_c->fillRoundRect(area, kMedium.radius, C::bar);
    m_c->pushClip(area);
    const float row = 28;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Rect b{area.x + 6, area.y + 6 + static_cast<float>(i) * row - s.scroll, area.w - 20, row};
        if (b.bottom() < area.y || b.y > area.bottom()) continue;
        const Line& l = list[i];
        if (l.head) { text(l.label, {b.x + 8, b.y, b.w, b.h}, 12, C::textStrong, 650); continue; }
        const std::string id = "keys:" + l.id;
        const bool on = s.chosen == l.id;
        if (on) m_c->fillRoundRect(b, kSmall.radius, C::accentSoft); else lit(b, kSmall.radius, id);
        text(l.label, {b.x + 20, b.y, b.w - 220, b.h}, 12.5f, C::text);
        const std::string shown = on ? "Press the keys" : l.key;
        const float w = std::max(34.0f, measure(shown, 11.5f, 400, true) + 16);
        if (!shown.empty()) {
            const Rect k{b.right() - 8 - w, b.y + 4, w, 20};
            m_c->fillRoundRect(k, 4, on ? C::accent : C::control);
            text(shown, k, 11.5f, on ? C::onAccent : C::textStrong, 400, 1, true);
        }
        if (inside(area, area.x + 1, std::clamp(b.y + 1, area.y, area.bottom() - 1))) hit({b.x, std::max(b.y, area.y), b.w, std::min(b.bottom(), area.bottom()) - std::max(b.y, area.y)}, id).down = [this, k = l.id](const Mouse&) { m_sheet->chosen = k; m_sheet->message.clear(); };
    }
    m_c->popClip();
    for (Hit& h : m_nextHits) if (h.id.starts_with("keys:")) h.wheel = [this](float turns) { scroll(m_sheet->scroll, turns, 84); };
    scrollbar("sheet.scroll", area, static_cast<float>(list.size()) * row + 12, s.scroll);
    text(s.message.empty() ? "Click a command, then press its keys. Backspace takes them away." : s.message, {r.x + 20, r.bottom() - 47, r.w - 420, 30}, 12, s.message.empty() ? C::textMuted : C::renderYellow);
    button("sheet.ok", "Done", {r.right() - 20 - 84, r.bottom() - 46, 84, 30}, [this] { closeSheet(true); }, true);
    button("sheet.cancel", "Cancel", {r.right() - 20 - 84 - 92, r.bottom() - 46, 84, 30}, [this] { closeSheet(false); });
    button("keys.reset", "Reset all", {r.right() - 20 - 84 - 92 - 100, r.bottom() - 46, 92, 30}, [this] { m_sheet->keys.clear(); m_sheet->message = "Every shortcut is as it comes"; });
}

// ---------------------------------------------------------------- the menus
namespace {
constexpr std::array<std::pair<const char*, const char*>, 11> kTints{{{"red", "Red"}, {"orange", "Orange"}, {"yellow", "Yellow"}, {"green", "Green"}, {"seafoam", "Seafoam"}, {"blue", "Blue"}, {"indigo", "Indigo"}, {"magenta", "Magenta"}, {"fuchsia", "Fuchsia"}, {"purple", "Violet"}, {"gray", "Gray"}}};
}  // namespace
std::optional<Color> Editor::tintOf(const std::string& name) const {
    if (!m_tokens || name.empty() || name == "-") return std::nullopt;
    const Color c = m_tokens->color(m_theme, name + "-visual-color");
    return c.rgba ? std::optional(c) : std::nullopt;
}
void Editor::drawMenusSheet(const Rect& r) {
    Sheet& s = *m_sheet;
    sheetTitle(r, "Menus");
    if (s.page.empty()) s.page = m_asItComes.menus.empty() ? "" : m_asItComes.menus[0].title;
    const Rect side{r.x, r.y + 47, 150, r.h - 47};
    float y = side.y + 12;
    for (const Menu& m : m_asItComes.menus) {
        nav("menus.page:" + m.title, m.title, {}, {side.x + 12, y, side.w - 24, 28}, s.page == m.title && s.values["find"].empty(), [this, k = m.title] { m_sheet->page = k; m_sheet->scroll = 0; m_sheet->values["find"].clear(); });
        y += 31;
    }
    m_c->fillRect({side.right(), side.y, 1, side.h}, C::divider);
    const float x = side.right() + 20, w = r.right() - 20 - x;
    textField("menus.find", {x, r.y + 60, w, 28}, s.values["find"], [this](const std::string& t, bool) { if (m_sheet) { m_sheet->values["find"] = t; m_sheet->scroll = 0; } }, "Find a command");
    const auto low = [](std::string t) { for (char& c : t) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return t; };
    const std::string find = low(s.values["find"]);
    std::vector<Line> list;
    for (const Menu& m : m_asItComes.menus) if (!find.empty() || m.title == s.page) linesOf(m.items, m.title, "", m.title, list);
    if (!find.empty()) std::erase_if(list, [&](const Line& l) { return low(l.label).find(find) == std::string::npos; });
    const Rect area{x, r.y + 122, w, r.h - 122 - 64};
    text("Shown", {area.x + 10, area.y - 24, 60, 20}, 12, C::textMuted);
    text("Command", {area.x + 62, area.y - 24, 200, 20}, 12, C::textMuted);
    text("Colour", {area.right() - 150, area.y - 24, 100, 20}, 12, C::textMuted);
    m_c->fillRoundRect(area, kMedium.radius, C::bar);
    m_c->pushClip(area);
    const float row = 30;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Rect b{area.x + 6, area.y + 6 + static_cast<float>(i) * row - s.scroll, area.w - 22, row};
        if (b.bottom() < area.y || b.y > area.bottom()) continue;
        const Line& l = list[i];
        const auto it = s.keys.find(l.id);
        const std::string now = it == s.keys.end() ? "" : it->second;
        const bool gone = now == "-", whole = b.y >= area.y && b.bottom() <= area.bottom();  // only what is all there takes a press
        if (const auto tint = tintOf(now)) { const Painter::Plain plain(m_painter); m_c->fillRoundRect({b.x + 50, b.y + 2, b.w - 200, b.h - 4}, 4, Color{(tint->rgba & ~0xFFu) | 0x48u}); }
        text(l.label, {b.x + 56, b.y, b.w - 212, b.h}, 12.5f, gone ? C::textOff : C::text);
        const std::size_t from = m_nextHits.size();
        iconButton("menus.eye:" + l.id, gone ? "eye-off" : "eye", {b.x + 10, b.y + 2, 26, 26}, gone ? "Show it in the menu" : "Hide it; its keys still work", [this, id = l.id, gone] { if (gone) m_sheet->keys.erase(id); else m_sheet->keys[id] = "-"; }, false, {}, 15);
        std::string shown = "None";
        for (const auto& [k, n] : kTints) if (now == k) shown = n;
        const Rect d{b.right() - 134, b.y + 2, 128, 26};
        dropdown("menus.colour:" + l.id, shown, d, [this, d, id = l.id, now] {
            std::vector<Row> rows;
            Row none;
            none.label = "None"; none.check = now.empty() ? "on" : "";
            rows.push_back(none);
            for (const auto& [k, n] : kTints) { Row q; q.label = n; q.ui = k; q.tint = k; q.check = now == k ? "on" : ""; rows.push_back(q); }
            openMenu(rows, d.x, d.bottom() + 4, [this, id](const Row& q) { if (!m_sheet) return; if (q.ui.empty()) m_sheet->keys.erase(id); else m_sheet->keys[id] = q.ui; });
        }, gone ? "It is hidden" : "");
        if (!whole) m_nextHits.resize(from);
    }
    m_c->popClip();
    hit(area, "menus.wheel").wheel = [this](float turns) { scroll(m_sheet->scroll, turns, 90); };
    std::rotate(std::ranges::find(m_nextHits, "sheet", &Hit::id) + 1, m_nextHits.end() - 1, m_nextHits.end());
    for (Hit& h : m_nextHits) if (h.id.starts_with("menus.eye:") || h.id.starts_with("menus.colour:")) h.wheel = [this](float turns) { scroll(m_sheet->scroll, turns, 90); };
    scrollbar("sheet.scroll", area, static_cast<float>(list.size()) * row + 12, s.scroll);
    text(s.message, {x, r.bottom() - 47, w - 290, 30}, 12, C::textMuted);
    button("sheet.ok", "Done", {r.right() - 20 - 84, r.bottom() - 46, 84, 30}, [this] { closeSheet(true); }, true);
    button("sheet.cancel", "Cancel", {r.right() - 20 - 84 - 92, r.bottom() - 46, 84, 30}, [this] { closeSheet(false); });
    button("menus.reset", "Reset all", {r.right() - 20 - 84 - 92 - 100, r.bottom() - 46, 92, 30}, [this] { m_sheet->keys.clear(); m_sheet->message = "Every menu is as it comes"; });
}

// ---------------------------------------------------------------- the tool strip
void Editor::drawToolsSheet(const Rect& r) {
    Sheet& s = *m_sheet;
    sheetTitle(r, "Customize Toolbar");
    text("Drag tools onto each other to group them, between groups to part them, and to the right to take them off the strip.", {r.x + 20, r.y + 56, r.w - 40, 22}, 12, C::textMuted);
    const float cw = (r.w - 40 - 20 - 150) / 2, top = r.y + 112, high = r.bottom() - 64 - top;
    const Rect strip{r.x + 20, top, cw, high}, extras{strip.right() + 20, top, cw, high};
    text("Toolbar", {strip.x, top - 24, cw, 20}, 13, C::textStrong, 600);
    text("Extra Tools", {extras.x, top - 24, cw, 20}, 13, C::textStrong, 600);
    m_c->fillRoundRect(strip, kMedium.radius, C::bar);
    m_c->fillRoundRect(extras, kMedium.radius, C::bar);
    const auto toolOf = [&](const std::string& id) -> const Tool* { for (const auto& g : m_asItComes.tools) for (const Tool& t : g) if (t.id == id) return &t; return nullptr; };
    const bool held = !s.dragged.empty();
    s.to = {-1, -1};
    const float row = 26;
    const auto line = [&](const std::string& id, const Rect& b, const Rect& in) {
        const Tool* t = toolOf(id);
        if (!t || b.bottom() < in.y || b.y > in.bottom()) return;
        const std::string hid = "bar.tool:" + id;
        lit(b, kSmall.radius, hid);
        const Color c = s.dragged == id ? C::textOff : C::text;
        icon(t->icon, {b.x + 8, b.y + 5, 16, 16}, c);
        text(t->label, {b.x + 32, b.y, b.w - 62, b.h}, 12.5f, c);
        text(t->key, {b.right() - 26, b.y, 18, b.h}, 11, C::textFaint, 400, 2, true);
        Hit& h = hit(b, hid, Cursor::Grab);
        h.down = [](const Mouse&) {};
        h.drag = [this, id](const Mouse&) { m_sheet->dragged = id; };
        h.up = [this, id](const Mouse&) {
            Sheet& k = *m_sheet;
            const auto to = std::exchange(k.to, {-1, -1});
            if (std::exchange(k.dragged, {}).empty() || (to[0] < 0 && to[0] != -2)) return;
            // Out of where it was, then in: the places were counted with it still there, so its group is left empty until the end.
            for (auto& g : k.bar) std::erase(g, id);
            std::erase(k.extra, id);
            if (to[0] == -2) k.extra.push_back(id);
            else if (to[1] < 0) k.bar.insert(k.bar.begin() + std::min<std::ptrdiff_t>(to[0], static_cast<std::ptrdiff_t>(k.bar.size())), std::vector<std::string>{id});
            else { auto& g = k.bar[static_cast<std::size_t>(to[0])]; g.insert(g.begin() + std::min<std::ptrdiff_t>(to[1], static_cast<std::ptrdiff_t>(g.size())), id); }
            // A group that lost its last tool goes; the dividers, which were empty before, are marked by "-" in here.
            std::erase_if(k.bar, [](const std::vector<std::string>& g) { return g.empty(); });
        };
        h.wheel = [this](float turns) { scroll(m_sheet->scroll, turns, 60); };
    };
    m_c->pushClip(strip);
    float y = strip.y + 8 - s.scroll;
    for (std::size_t g = 0; g < s.bar.size(); ++g) {
        const auto& group = s.bar[g];
        const Rect gap{strip.x + 8, y - 4, strip.w - 24, 8};
        if (held && inside(gap, m_mouse.x, m_mouse.y)) { s.to = {static_cast<int>(g), -1}; m_c->fillRoundRect({gap.x, y - 1, gap.w, 2}, 1, C::accent); }
        if (group.size() == 1 && group[0] == "-") { m_c->fillRect({strip.x + 16, y + 5, strip.w - 40, 1}, C::divider); y += 11; continue; }
        const Rect box{strip.x + 8, y + 4, strip.w - 24, static_cast<float>(group.size()) * row + 4};
        m_c->strokeRoundRect(box, kSmall.radius, 1, C::trackSplit);
        for (std::size_t i = 0; i < group.size(); ++i) {
            const Rect b{box.x + 2, box.y + 2 + static_cast<float>(i) * row, box.w - 4, row};
            line(group[i], b, strip);
            if (held && inside(b, m_mouse.x, m_mouse.y)) {
                const bool under = m_mouse.y > b.y + row / 2;
                s.to = {static_cast<int>(g), static_cast<int>(i + under)};
                m_c->fillRoundRect({b.x + 4, b.y + (under ? row - 1 : -1), b.w - 8, 2}, 1, C::accent);
            }
        }
        y = box.bottom() + 4;
    }
    if (held && inside({strip.x, y - 4, strip.w, strip.bottom() - y + 4}, m_mouse.x, m_mouse.y)) { s.to = {static_cast<int>(s.bar.size()), -1}; m_c->fillRoundRect({strip.x + 8, y - 1, strip.w - 24, 2}, 1, C::accent); }
    m_c->popClip();
    scrollbar("sheet.scroll", strip, y + s.scroll - strip.y + 8, s.scroll);
    m_c->pushClip(extras);
    if (held && inside(extras, m_mouse.x, m_mouse.y)) { s.to = {-2, 0}; m_c->strokeRoundRect(extras, kMedium.radius, 1.5f, C::accent); }
    if (s.extra.empty()) text("Nothing was taken off", {extras.x, extras.y + 30, extras.w, 20}, 12, C::textFaint, 400, 1);
    for (std::size_t i = 0; i < s.extra.size(); ++i) line(s.extra[i], {extras.x + 8, extras.y + 8 + static_cast<float>(i) * row, extras.w - 16, row}, extras);
    m_c->popClip();
    if (held)
        if (const Tool* t = toolOf(s.dragged)) {
            const Rect b{m_mouse.x + 10, m_mouse.y + 6, measure(t->label, 12.5f) + 44, 28};
            m_c->fillRoundRect(b, kSmall.radius, C::controlRaised);
            icon(t->icon, {b.x + 8, b.y + 6, 16, 16}, C::textStrong);
            text(t->label, {b.x + 32, b.y, b.w - 36, b.h}, 12.5f, C::textStrong);
        }
    const float bx = extras.right() + 20, bw = r.right() - 20 - bx;
    button("sheet.ok", "Done", {bx, top, bw, 30}, [this] { closeSheet(true); }, true);
    button("sheet.cancel", "Cancel", {bx, top + 38, bw, 30}, [this] { closeSheet(false); });
    button("bar.reset", "Restore Defaults", {bx, top + 92, bw, 30}, [this] {
        m_sheet->bar.clear();
        m_sheet->extra.clear();
        for (const auto& g : m_asItComes.tools) { std::vector<std::string> ids; for (const Tool& t : g) ids.push_back(t.id); if (ids.empty()) ids.emplace_back("-"); m_sheet->bar.push_back(std::move(ids)); }
    });
    button("bar.clear", "Clear Tools", {bx, top + 130, bw, 30}, [this] {
        for (const auto& g : m_sheet->bar) for (const std::string& id : g) if (id != "-") m_sheet->extra.push_back(id);
        m_sheet->bar.clear();
    });
    text("Tools that are taken off stay under the three dots at the foot of the strip.", {r.x + 20, r.bottom() - 46, r.w - 40, 30}, 12, C::textMuted);
}

// ---------------------------------------------------------------- a workspace of one's own
void Editor::drawSpaceSheet(const Rect& r) {
    Sheet& s = *m_sheet;
    sheetTitle(r, "New Workspace");
    float y = r.y + 64;
    text("Name", {r.x + 20, y, 60, 28}, 13, C::text);
    textField("space.name", {r.x + 84, y, r.w - 104, 28}, s.values["name"], [this](const std::string& t, bool) { if (m_sheet) { m_sheet->values["name"] = t; m_sheet->message.clear(); } }, "My workspace");
    y += 40;
    text("Where the panels are is always kept. Also keep:", {r.x + 20, y, r.w - 40, 20}, 12, C::textMuted);
    y += 24;
    for (const auto& [key, label] : {std::pair{"keys", "Keyboard shortcuts"}, {"bar", "Toolbar"}}) {
        checkbox(std::string("space.") + key, label, r.x + 20, y, 26, s.numbers[key] > 0, [this, k = std::string(key)] { m_sheet->numbers[k] = m_sheet->numbers[k] > 0 ? 0 : 1; });
        y += 28;
    }
    text(s.message, {r.x + 20, r.bottom() - 74, r.w - 40, 20}, 12, C::renderYellow);
    button("sheet.ok", "Save", {r.right() - 20 - 84, r.bottom() - 46, 84, 30}, [this] { closeSheet(true); }, true);
    button("sheet.cancel", "Cancel", {r.right() - 20 - 84 - 92, r.bottom() - 46, 84, 30}, [this] { closeSheet(false); });
}

}  // namespace foto

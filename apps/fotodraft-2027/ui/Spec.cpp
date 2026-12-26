#include "Spec.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "draftui/Assets.h"

namespace foto {
namespace {
Row rowFrom(const qd::Json& j, bool ar) {
    Row r;
    if (!j.isObject()) { r.separator = true; return r; }
    const auto text = [&](const char* k) { return j.contains(k) ? j.at(k).asString() : std::string(); };
    r.label = text(ar ? "ar" : "en");
    r.key = text("key");
    r.command = text("do");
    r.ui = text("ui");
    r.needs = text("needs");
    r.later = text(ar ? "laterAr" : "later");
    r.check = text("check");
    r.dynamic = text("dynamic");
    r.args = j.contains("args") ? j.at("args") : qd::Json::object();
    if (j.contains("items")) {
        const qd::Json& items = j.at("items");
        for (const qd::Json& i : items.asArray()) r.items.push_back(rowFrom(i, ar));
    }
    return r;
}
}  // namespace

qd::Result<Spec> Spec::load(const std::string& path, bool ar) {
    const auto text = draftui::assets::readText(path);
    if (!text) return qd::makeError("interface.json is missing: " + path);
    auto j = qd::Json::parse(*text);
    if (!j) return qd::makeError("interface.json cannot be read: " + j.error().message);
    Spec s;
    const qd::Json &menus = j->at("menus"), &tools = j->at("tools"), &needs = j->at("needs");
    if (!menus.isArray() || !tools.isArray() || !needs.isObject()) return qd::makeError("interface.json has no menus or tools");
    for (const qd::Json& m : menus.asArray()) {
        Row r = rowFrom(m, ar);
        s.menus.push_back({std::move(r.label), std::move(r.items)});
    }
    for (const qd::Json& g : tools.asArray()) {
        std::vector<Tool> group;
        if (g.isArray())
            for (const qd::Json& t : g.asArray()) {
                const auto get = [&](const char* k) { return t.contains(k) ? t.at(k).asString() : std::string(); };
                group.push_back({get("id"), get(ar ? "ar" : "en"), get("key"), get("icon"), get(ar ? "laterAr" : "later")});
            }
        s.tools.push_back(std::move(group));
    }
    for (const auto& [k, v] : needs.asObject()) s.needs[k] = v.at(ar ? "ar" : "en").asString();
    return s;
}

const Tool* Spec::tool(const std::string& id) const {
    for (const auto& g : tools)
        for (const Tool& t : g)
            if (t.id == id) return &t;
    for (const Tool& t : extra)
        if (t.id == id) return &t;
    return nullptr;
}

Shortcut shortcut(const std::string& written) {
    Shortcut s;
    std::string_view rest = written;
    const auto take = [&](std::string_view word, unsigned mod) {
        if (rest.size() > word.size() && rest.substr(0, word.size()) == word) { rest.remove_prefix(word.size()); s.mods |= mod; return true; }
        return false;
    };
    while (take("Ctrl+", ModCtrl) || take("Alt+", ModAlt) || take("Shift+", ModShift)) {}
    if (rest.size() == 1) {
        const char c = rest[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) s.key = c;
        else if (const size_t i = std::string_view(";+,-./[\\]'").find(c); i != std::string_view::npos)
            s.key = std::array{0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xDB, 0xDC, 0xDD, 0xDE}[i];
    } else if (rest == "Delete") s.key = 0x2E;
    else if (rest == "Backspace") s.key = 0x08;
    else if (rest == "Tab") s.key = 0x09;
    else if (rest == "Enter") s.key = 0x0D;
    else if (rest == "Esc") s.key = 0x1B;
    else if (rest.size() >= 2 && rest[0] == 'F' && rest[1] >= '1' && rest[1] <= '9') s.key = 0x6F + (rest.size() == 3 ? 10 + rest[2] - '0' : rest[1] - '0');
    if (!s.key) s.mods = 0;
    return s;
}
std::string written(const Shortcut& s) {
    std::string name;
    constexpr std::string_view marks = ";+,-./[\\]'";
    constexpr std::array codes{0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xDB, 0xDC, 0xDD, 0xDE};
    if ((s.key >= 'A' && s.key <= 'Z') || (s.key >= '0' && s.key <= '9')) name = static_cast<char>(s.key);
    else if (s.key >= 0x70 && s.key <= 0x7B) name = "F" + std::to_string(s.key - 0x6F);
    else if (s.key == 0x2E) name = "Delete";
    else if (s.key == 0x08) name = "Backspace";
    else if (s.key == 0x09) name = "Tab";
    else for (std::size_t i = 0; i < codes.size(); ++i) if (codes[i] == s.key) name = marks[i];
    if (name.empty()) return {};
    return std::string(s.mods & ModCtrl ? "Ctrl+" : "") + (s.mods & ModAlt ? "Alt+" : "") + (s.mods & ModShift ? "Shift+" : "") + name;
}

}  // namespace foto

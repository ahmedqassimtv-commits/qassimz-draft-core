// FilmDraft Pro 2027 - the command palette (board CommandPalette): type to find any menu command (with where it
// lives and its keys) or any effect (applied to the selected clips); arrows move, Enter runs, Esc closes.
#include <algorithm>
#include <cctype>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string titleCase(const std::string& s) {  // the menu bar's "GRAPHICS AND TITLES" as a path: "Graphics and Titles"
    std::string out = lower(s);
    bool start = true;
    for (char& c : out) {
        if (start && std::isalpha(static_cast<unsigned char>(c)) && !(out.compare(&c - out.data(), 4, "and ") == 0)) c = char(std::toupper(c));
        start = c == ' ';
    }
    return out;
}
}  // namespace

std::vector<Editor::PaletteItem> Editor::paletteItems(const std::string& query) {
    std::vector<PaletteItem> out;
    const std::string q = lower(query);
    // Found by the word it is shown with, and by its English one.
    auto found = [&](const std::string& s) { return lower(s).find(q) != std::string::npos || (m_arabic && lower(arabicShown(s)).find(q) != std::string::npos); };
    // commands: every enabled row of the menu bar, with its path
    std::function<void(const std::vector<MenuItem>&, const std::string&)> walk = [&](const std::vector<MenuItem>& items, const std::string& path) {
        for (const auto& it : items) {
            if (it.separator) continue;
            if (it.submenu) {
                walk(it.items, path + " › " + it.label);
                continue;
            }
            if (!it.enabled || !found(it.label)) continue;
            if (q.empty() && it.shortcut.empty()) continue;  // before a word is typed: the commands worth a key
            PaletteItem p;
            p.section = "COMMANDS";
            p.label = it.label;
            p.where = path;
            p.shortcut = it.shortcut;
            p.command = it.command.empty() ? it.label : it.command;
            if (std::none_of(out.begin(), out.end(), [&](const PaletteItem& o) { return o.label == p.label && o.where == p.where; })) out.push_back(p);
        }
    };
    for (std::size_t i = 0; i < m_menus.menuBar.size(); ++i) walk(barItems(int(i)), titleCase(m_menus.menuBar[i].title));
    if (q.empty()) return out;
    // the tools and other keyboard commands that are not in a menu
    for (const auto& [c, k] : m_keys)
        if (found(c) &&
            std::none_of(out.begin(), out.end(), [&](const PaletteItem& o) { return o.label == c; })) {
            PaletteItem p;
            p.section = "COMMANDS";
            p.label = c;
            p.where = c.find("Tool") != std::string::npos ? "Tools" : "Keyboard";
            p.shortcut = k;
            p.command = "key:" + c;
            out.push_back(p);
        }
    // effects
    static const Json catalog = [] {
        auto r = Json::parse(qd_bridge_call(nullptr, "{\"id\":1,\"method\":\"effects.list\",\"params\":{}}", "project.read"));
        return r && r.value().at("result").isObject() ? r.value().at("result") : Json::object();
    }();
    for (const char* group : {"video", "audio"}) {
        if (!catalog.at(group).isArray()) continue;
        for (const auto& e : catalog.at(group).asArray()) {
            const std::string kind = e.at("kind").isString() ? e.at("kind").asString() : (std::string(group) == "audio" ? "audio" : "");
            if (kind == "generator" || !found(e.at("name").asString())) continue;
            PaletteItem p;
            p.section = "EFFECTS";
            p.label = e.at("name").asString();
            const bool transition = kind == "transition";
            p.where = std::string(group) == "audio" ? "Audio Effects › " + e.at("category").asString()
                      : transition                  ? "Video Transitions"
                                                    : "Video Effects › " + e.at("category").asString();
            p.command = "fx:" + std::string(std::string(group) == "audio" ? "audio" : transition ? "transition" : "video") + ":" + e.at("type").asString();
            out.push_back(p);
        }
    }
    return out;
}

void Editor::openPalette() {
    Dialog d;
    d.kind = "palette";
    d.w = 620;
    d.h = 396;
    m_dialog = d;
    m_paletteIndex = 0;
    m_editId = "pal:q";
    m_editText = nullptr;
    m_caret = 0;
    m_host.invalidate();
}

void Editor::runPaletteItem(const PaletteItem& p) {
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (p.command.rfind("key:", 0) == 0) runShortcut(p.command.substr(4));
    else if (p.command.rfind("fx:", 0) == 0) {
        const auto a = p.command.find(':', 3);
        const std::string kind = p.command.substr(3, a - 3), type = p.command.substr(a + 1);
        if (m_selected.empty()) {
            m_host.ask("Effects", "Select a clip in the timeline first.", 1);
            return;
        }
        for (qd_id c : std::set<qd_id>(m_selected)) {
            qd_id track = 0;
            for (const auto& cv : m_clips)
                if (cv.id == c) track = m_tracks[cv.track].id;
            applyEffect(type, kind, c, track);
        }
    } else {
        command(p.command);
    }
    m_host.invalidate();
}

bool Editor::paletteKey(int vk, unsigned) {
    if (!m_dialog || m_dialog->kind != "palette") return false;
    const auto items = paletteItems(m_dialog->text["q"]);
    switch (vk) {
    case KeyUp: m_paletteIndex = std::max(0, m_paletteIndex - 1); break;
    case KeyDown: m_paletteIndex = std::min(int(items.size()) - 1, m_paletteIndex + 1); break;
    case KeyEnter:
        if (m_paletteIndex >= 0 && m_paletteIndex < int(items.size())) runPaletteItem(items[std::size_t(m_paletteIndex)]);
        break;
    case KeyEscape:
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        break;
    case KeyTab: m_paletteShortcuts = !m_paletteShortcuts; break;
    default: return false;  // typing goes to the field
    }
    m_host.invalidate();
    return true;
}

void Editor::paintPalette(float w, float h) {
    Dialog& d = *m_dialog;
    // the board dims everything under the header (#00000099) and centres a 620 x 396 card 70 px below it
    m_c->fillRect({0, 70, w, h - 70}, rgba(0x00000099));
    const Rect card{std::round((w - 620) / 2), 140, 620, 396};
    m_c->fillRoundRect(card, 8, T(C::panel));
    // clicking outside the card closes it (these come first: the rows drawn later take the clicks inside)
    hit({0, 0, w, h}, "pal:outside").down = [this](const Mouse&) {
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
    };
    hit(card, "pal:card").down = [](const Mouse&) {};
    std::string& q = d.text["q"];
    if (m_editId != "pal:q") m_editId = "pal:q";
    if (m_editText != &q) m_editText = &q;
    icon("search", {card.x + 16, card.y + 17, 16, 16}, C::textFaint);
    fieldLine("pal:q", q, {card.x + 40, card.y + 15, card.w - 260, 19}, {card.x + 34, card.y + 8, card.w - 248, 33}, 15, C::textStrong);
    if (q.empty()) text("Type a command or an effect", {card.x + 44, card.y + 16, 300, 18}, 15, C::textOff);
    text("Commands, effects, panels, help", {card.right() - 178, card.y + 17, 170, 13}, 11, C::textOff);
    m_c->fillRect({card.x, card.y + 49, card.w, 1}, T(C::barBorder));
    const auto items = paletteItems(q);
    m_paletteIndex = std::clamp(m_paletteIndex, 0, std::max(0, int(items.size()) - 1));
    const std::string lq = lower(q);
    float y = card.y + 58;
    std::string section;
    m_c->pushClip({card.x, card.y + 50, card.w, card.h - 84});
    for (std::size_t i = 0; i < items.size() && y < card.bottom() - 40; ++i) {
        const auto& p = items[i];
        if (p.section != section) {
            section = p.section;
            text(section, {card.x + 14, y, 200, 12}, 10.5f, C::textOff, 600);
            y += 19;
        }
        const Rect row{card.x + 6, y, card.w - 12, 32};
        if (int(i) == m_paletteIndex) m_c->fillRoundRect(row, 4, T(C::control));
        // the label with the typed part in amber
        const std::string ll = lower(p.label);
        const auto at = ll.find(lq);
        float x = card.x + 39;
        const std::string a = p.label.substr(0, at), m = p.label.substr(at, lq.size()), b = p.label.substr(at + lq.size());
        text(a, {x, y + 9, 400, 14}, 12, C::textStrong);
        x += measure(a, 12);
        text(m, {x, y + 9, 400, 14}, 12, C::accent);
        x += measure(m, 12);
        text(b, {x, y + 9, 400, 14}, 12, C::textStrong);
        x += measure(b, 12) + 10;
        text(p.where, {x, y + 9, card.right() - x - 90, 13}, 11, C::textOff);
        // the keys as chips
        if (!p.shortcut.empty()) {
            std::vector<std::string> parts;
            std::string cur;
            for (char c : p.shortcut) {
                if (c == '+' && !cur.empty()) { parts.push_back(cur); cur.clear(); }
                else cur += c;
            }
            if (!cur.empty()) parts.push_back(cur);
            float cx = card.right() - 14;
            for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
                const float cw = measure(*it, 10.5f) + 10;
                cx -= cw;
                m_c->fillRoundRect({cx, y + 7, cw, 18}, 3, T(C::control));
                text(*it, {cx, y + 7, cw, 18}, 10.5f, C::text, 400, 1);
                cx -= 2;
            }
        }
        const PaletteItem item = p;
        auto& hh = hit(row, "pal:" + std::to_string(i), Cursor::Hand);
        hh.down = [this, item](const Mouse&) { runPaletteItem(item); };
        y += 32;
    }
    m_c->popClip();
    if (!q.empty() && items.empty()) text("Nothing matches", {card.x, card.y + 120, card.w, 14}, 12, C::textOff, 400, 1);
    // footer: the keys
    m_c->fillRect({card.x, card.bottom() - 33, card.w, 1}, T(C::barBorder));
    float fx = card.x + 14;
    auto chip = [&](const char* k) {
        const float cw = measure(k, 10.5f) + 10;
        m_c->fillRoundRect({fx, card.bottom() - 25, cw, 18}, 3, T(C::control));
        text(k, {fx, card.bottom() - 25, cw, 18}, 10.5f, C::text, 400, 1);
        fx += cw + 4;
    };
    auto label = [&](const char* s) {
        text(s, {fx, card.bottom() - 23, 120, 13}, 11, C::textFaint);
        fx += measure(s, 11) + 14;
    };
    chip("↑");
    chip("↓");
    label("move");
    chip("Enter");
    label("run");
    chip("Esc");
    label("close");
}

}  // namespace fd

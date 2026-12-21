// FilmDraft Pro 2027 - keyboard shortcuts (board Shortcuts): every key goes through one table of command -> key,
// FilmDraft Pro Default (Premiere's keys, as on the board) changed by the user's Custom.fdkeys in the settings
// folder; the Keyboard Shortcuts dialog draws the board's keyboard coloured by what each key does, lists the
// commands and their keys, and assigns a key by clicking a command's shortcut and pressing the keys.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "Editor.h"
#include "Style.h"
#include "draftui/Board.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
// FilmDraft Pro Default: command, key (as Premiere names them).
const std::vector<std::pair<std::string, std::string>>& defaultKeys() {
    static const std::vector<std::pair<std::string, std::string>> k = {
        {"New Project…", "Ctrl+Alt+N"}, {"New Sequence…", "Ctrl+N"}, {"Open Project…", "Ctrl+O"}, {"Save", "Ctrl+S"},
        {"Save As…", "Ctrl+Shift+S"}, {"Save a Copy…", "Ctrl+Alt+S"}, {"Import…", "Ctrl+I"}, {"Media…", "Ctrl+M"},
        {"Undo", "Ctrl+Z"}, {"Redo", "Ctrl+Shift+Z"}, {"Redo", "Ctrl+Y"}, {"Add Edit", "Ctrl+K"}, {"Add Edit to All Tracks", "Ctrl+Shift+K"},
        {"Exit", "Ctrl+Q"}, {"New Text Layer", "Ctrl+T"}, {"Select All", "Ctrl+A"}, {"Deselect All", "Ctrl+Shift+A"}, {"Unlink", "Ctrl+L"},
        {"Close Panel", "Ctrl+W"}, {"Close Project", "Ctrl+Shift+W"}, {"Clear In", "Ctrl+Shift+I"}, {"Clear Out", "Ctrl+Shift+O"},
        {"Clear In and Out", "Ctrl+Shift+X"}, {"Go to Previous Marker", "Ctrl+Shift+M"}, {"Keyboard Shortcuts…", "Ctrl+Alt+K"},
        {"Play-Stop Toggle", "Space"}, {"Shuttle Stop", "K"}, {"Shuttle Right", "L"}, {"Shuttle Left", "J"},
        {"Step Back 1 Frame", "Left"}, {"Step Forward 1 Frame", "Right"}, {"Step Back Five Frames", "Shift+Left"},
        {"Step Forward Five Frames", "Shift+Right"}, {"Go to Sequence Start", "Home"}, {"Go to Sequence End", "End"},
        {"Go to Previous Edit", "Up"}, {"Go to Next Edit", "Down"}, {"Ripple Delete", "Shift+Delete"}, {"Clear", "Delete"},
        {"Clear", "Backspace"}, {"Razor Tool", "C"}, {"Selection Tool", "V"}, {"Track Select Forward Tool", "A"},
        {"Track Select Backward Tool", "Shift+A"}, {"Ripple Edit Tool", "B"}, {"Rolling Edit Tool", "N"}, {"Rate Stretch Tool", "R"},
        {"Slip Tool", "Y"}, {"Slide Tool", "U"}, {"Pen Tool", "P"}, {"Hand Tool", "H"}, {"Zoom Tool", "Z"}, {"Type Tool", "T"},
        {"Mark In", "I"}, {"Go to In", "Shift+I"}, {"Mark Out", "O"}, {"Go to Out", "Shift+O"}, {"Mark Clip", "X"},
        {"Mark Selection", "/"}, {"Add Marker", "M"}, {"Go to Next Marker", "Shift+M"}, {"Snap in Timeline", "S"},
        {"Select Clip at Playhead", "D"}, {"Match Frame", "F"}, {"Audio Gain…", "G"}, {"Ripple Trim Previous Edit", "Q"},
        {"Ripple Trim Next Edit", "W"}, {"Extend Selected Edit", "E"}, {"Insert", ","}, {"Overwrite", "."}, {"Lift", ";"},
        {"Extract", "'"}, {"Zoom In", "="}, {"Zoom Out", "-"}, {"Zoom to Sequence", "\\"}, {"Maximize or Restore Frame", "`"},
        {"Decrease Clip Volume", "["}, {"Increase Clip Volume", "]"}, {"Render Effects In to Out", "Enter"},
        {"FilmDraft Pro Help…", "F1"}, {"Trim Edit", "Shift+T"}, {"Multi-Camera View", "0"},
        {"Select Camera 1", "1"}, {"Select Camera 2", "2"}, {"Select Camera 3", "3"}, {"Select Camera 4", "4"},
        {"Select Camera 5", "5"}, {"Select Camera 6", "6"}, {"Select Camera 7", "7"}, {"Select Camera 8", "8"},
        {"Select Camera 9", "9"},
    };
    return k;
}

std::string keyName(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
    if (vk >= KeyF1 && vk < KeyF1 + 12) return "F" + std::to_string(vk - KeyF1 + 1);
    switch (vk) {
    case KeySpace: return "Space";
    case KeyEnter: return "Enter";
    case KeyTab: return "Tab";
    case KeyBack: return "Backspace";
    case KeyDelete: return "Delete";
    case KeyHome: return "Home";
    case KeyEnd: return "End";
    case 0x21: return "Page Up";
    case 0x22: return "Page Down";
    case KeyLeft: return "Left";
    case KeyRight: return "Right";
    case KeyUp: return "Up";
    case KeyDown: return "Down";
    case KeyPlus: return "=";
    case KeyMinus: return "-";
    case KeyComma: return ",";
    case KeyPeriod: return ".";
    case KeySlash: return "/";
    case KeyBacktick: return "`";
    case KeySemicolon: return ";";
    case KeyQuote: return "'";
    case KeyBackslash: return "\\";
    case KeyBracketL: return "[";
    case KeyBracketR: return "]";
    default: return {};
    }
}

std::string combo(const std::string& key, unsigned mods) {
    std::string s;
    if (mods & ModCtrl) s += "Ctrl+";
    if (mods & ModAlt) s += "Alt+";
    if (mods & ModShift) s += "Shift+";
    return s + key;
}

std::string modsPrefix(unsigned mods) { return combo("", mods); }
}  // namespace

// Two different commands on one key is the mistake the board's own keys are checked for: the default set is the
// keys a person already knows from Premiere, and a duplicate would make one of the two unreachable with no sign of
// which. Two rows naming the SAME command are aliases of that command (Redo on Ctrl+Shift+Z and Ctrl+Y, Clear on
// Delete and Backspace), not a conflict. The key is compared with its modifiers in one order, so "Ctrl+Shift+Z" and
// "Shift+Ctrl+Z" are the same key here, and case is ignored.
namespace {
std::string normalizedKey(const std::string& key) {
    std::vector<std::string> parts;
    std::string part;
    for (const char c : key) {
        if (c == '+') {
            parts.push_back(part);
            part.clear();
        } else {
            part += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    parts.push_back(part);
    for (auto& p : parts) {
        const std::string::size_type a = p.find_first_not_of(' ');
        const std::string::size_type b = p.find_last_not_of(' ');
        p = a == std::string::npos ? std::string() : p.substr(a, b - a + 1);
    }
    if (parts.size() > 1) std::sort(parts.begin(), parts.end() - 1);  // modifiers, then the key itself
    std::string out;
    for (const auto& p : parts) {
        if (p.empty()) continue;
        if (!out.empty()) out += '+';
        out += p;
    }
    return out;
}
}  // namespace

std::vector<std::string> shortcutConflicts(const std::vector<std::pair<std::string, std::string>>& keys) {
    std::vector<std::string> conflicts;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].second.empty()) continue;
        for (std::size_t j = i + 1; j < keys.size(); ++j) {
            if (keys[j].second.empty() || keys[j].first == keys[i].first) continue;
            if (normalizedKey(keys[i].second) == normalizedKey(keys[j].second)) {
                conflicts.push_back(keys[i].second + ": " + keys[i].first + " / " + keys[j].first);
            }
        }
    }
    return conflicts;
}

std::vector<std::string> defaultShortcutConflicts() { return shortcutConflicts(defaultKeys()); }

std::vector<std::pair<std::string, std::string>> premiereDefaultKeys() { return defaultKeys(); }

// A shortcut set as one file a person keeps or hands to someone else: `.edkeys` (docs/DRAFTUI_CUSTOMIZATION.md,
// item 6 - save, import, export, and conflict detection). The file holds the WHOLE set, not the difference from this
// build's defaults: a set is the thing being shared, and the defaults it was made against are not the receiver's.
// It is the same JSON shape Custom.fdkeys uses, with its own `format` so the two cannot be confused, and a set that
// puts two different commands on one key is refused when it is read - the receiver would get one of the two
// unreachable and nothing would say which.
bool writeShortcutSet(const std::string& path, const ShortcutSet& set, std::string* error) {
    if (path.empty()) {
        if (error) *error = "no file to write";
        return false;
    }
    if (set.keys.empty()) {
        if (error) *error = "the set has no keys";
        return false;
    }
    Json keys = Json::object();
    for (const auto& [command, key] : set.keys) {
        if (command.empty() || key.empty()) continue;
        if (!keys.contains(command)) keys[command] = Json::array();
        Json& list = keys[command];
        bool already = false;
        for (const auto& k : list.asArray())
            if (k.asString() == key) already = true;
        if (!already) list.push(key);
    }
    Json root = Json::object();
    root["format"] = "edkeys";
    root["version"] = 1;
    root["name"] = set.name.empty() ? "Shortcut Set" : set.name;
    root["keys"] = std::move(keys);
    // Written in one step: a shortcut set is the person's own work, and half of one is worse than none.
    const std::string text = root.dump(2) + "\n";
    if (qd_file_write_atomic(path.c_str(), text.data(), int(text.size())) != 1) {
        if (error) *error = "cannot write " + path;
        return false;
    }
    return true;
}

std::optional<ShortcutSet> readShortcutSet(const std::string& path, std::string* error) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        if (error) *error = "cannot open " + path;
        return std::nullopt;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    auto parsed = Json::parse(ss.str());
    if (!parsed || !parsed.value().isObject()) {
        if (error) *error = path + " is not a shortcut set";
        return std::nullopt;
    }
    const Json& root = parsed.value();
    const std::string format = root.at("format").asString();
    if (format != "edkeys") {
        if (error) *error = path + " is not a shortcut set (its format is '" + format + "')";
        return std::nullopt;
    }
    const int64_t version = root.at("version").asInt(1);
    if (version > 1) {
        if (error) *error = path + " comes from a newer build (shortcut set version " + std::to_string(version) + ")";
        return std::nullopt;
    }
    if (!root.at("keys").isObject()) {
        if (error) *error = path + " has no keys";
        return std::nullopt;
    }
    ShortcutSet set;
    set.path = path;
    set.name = root.at("name").asString();
    for (const auto& [command, list] : root.at("keys").asObject()) {
        if (!list.isArray()) continue;
        for (const auto& key : list.asArray())
            if (key.isString() && !key.asString().empty()) set.keys.emplace_back(command, key.asString());
    }
    const std::vector<std::string> conflicts = shortcutConflicts(set.keys);
    if (!conflicts.empty()) {
        if (error) *error = path + " puts two commands on one key: " + conflicts.front();
        return std::nullopt;
    }
    return set;
}

std::string Editor::shortcutFile() const {
    return (std::filesystem::path(m_host.settingsDir()) / "Keyboard Shortcuts" / "Custom.fdkeys").string();
}

// The active keys: the defaults, then the user's changes (a command with "" has no key).
void Editor::loadShortcuts() {
    m_keys.clear();
    for (const auto& [cmd, key] : defaultKeys()) m_keys.emplace_back(cmd, key);
    std::ifstream in(std::filesystem::path(shortcutFile()), std::ios::binary);
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    auto j = Json::parse(ss.str());
    if (!j || !j.value().isObject() || !j.value().at("keys").isObject()) return;
    for (const auto& [cmd, keys] : j.value().at("keys").asObject()) {
        m_keys.erase(std::remove_if(m_keys.begin(), m_keys.end(), [&](const auto& p) { return p.first == cmd; }), m_keys.end());
        if (keys.isArray())
            for (const auto& k : keys.asArray())
                if (k.isString() && !k.asString().empty()) m_keys.emplace_back(cmd, k.asString());
    }
}

void Editor::saveShortcuts() {
    // Only what differs from the defaults is written: each changed command with all its keys.
    std::map<std::string, std::vector<std::string>> now, def;
    for (const auto& [c, k] : m_keys) now[c].push_back(k);
    for (const auto& [c, k] : defaultKeys()) def[c].push_back(k);
    Json keys = Json::object();
    auto put = [&](const std::string& c) {
        Json arr = Json::array();
        for (const auto& k : now[c]) arr.push(k);
        keys[c] = std::move(arr);
    };
    for (auto& [c, list] : now) {
        std::sort(list.begin(), list.end());
        auto d = def[c];
        std::sort(d.begin(), d.end());
        if (list != d) put(c);
    }
    for (const auto& [c, list] : def)
        if (!now.count(c)) keys[c] = Json::array();
    Json root = Json::object();
    root["format"] = "fdkeys";
    root["version"] = 1;
    root["preset"] = "Custom";
    root["keys"] = std::move(keys);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(shortcutFile()).parent_path(), ec);
    writeOwned(std::filesystem::path(shortcutFile()), root.dump(), "the shortcuts you have set");
}

std::string Editor::shortcutOf(const std::string& command) const {
    for (const auto& [c, k] : m_keys)
        if (c == command) return k;
    return {};
}

std::string Editor::commandOfKey(const std::string& keyCombo) const {
    for (const auto& [c, k] : m_keys)
        if (k == keyCombo) return c;
    return {};
}

// What a shortcut's command does.
bool Editor::runShortcut(const std::string& cmd) {
    auto tool = [this](const char* t) {
        m_tool = t;
        m_host.invalidate();
        return true;
    };
    if (cmd == "Play-Stop Toggle") { togglePlay(); return true; }
    if (cmd == "Shuttle Stop") { shuttle(0); return true; }
    if (cmd == "Shuttle Right") { shuttle(1.0); return true; }
    if (cmd == "Shuttle Left") { shuttle(-1.0); return true; }
    if (cmd == "Step Back 1 Frame") { step(-1); return true; }
    if (cmd == "Step Forward 1 Frame") { step(1); return true; }
    if (cmd == "Step Back Five Frames") { step(-5); return true; }
    if (cmd == "Step Forward Five Frames") { step(5); return true; }
    if (cmd == "Go to Sequence Start") { if (m_sourceActive) sourceSeek(0); else seek(0); return true; }
    if (cmd == "Go to Sequence End") { if (m_sourceActive) sourceSeek(m_src.duration); else seek(m_duration); return true; }
    if (cmd == "Go to Previous Edit" || cmd == "Go to Next Edit") {
        // the nearest clip start or end before / after the playhead
        const bool next = cmd == "Go to Next Edit";
        double best = next ? m_duration : 0;
        bool found = false;
        for (const auto& c : m_clips)
            for (double t : {c.start, c.start + c.duration})
                if (next ? (t > m_position + 1e-6 && t <= best) : (t < m_position - 1e-6 && t >= best)) {
                    best = t;
                    found = true;
                }
        if (found || next) seek(best);
        return true;
    }
    if (cmd == "Ripple Delete") { removeSelected(true); return true; }
    if (cmd == "Clear") { removeSelected(false); return true; }
    if (cmd == "Razor Tool") return tool("blade");
    if (cmd == "Selection Tool") return tool("select");
    if (cmd == "Track Select Forward Tool") return tool("track");
    if (cmd == "Ripple Edit Tool") return tool("ripple");
    if (cmd == "Slip Tool") return tool("slip");
    if (cmd == "Slide Tool") return tool("slide");
    if (cmd == "Pen Tool") return tool("pen");
    if (cmd == "Hand Tool") return tool("hand");
    if (cmd == "Type Tool") return tool("type");
    if (cmd == "Zoom to Sequence") { zoomToSequence(); return true; }
    if (cmd == "Maximize or Restore Frame") { command("Maximize Frame"); return true; }
    if (cmd == "FilmDraft Pro Help…") { m_host.about(); return true; }
    if (cmd == "New Project…") { openDialog("new-project"); return true; }
    if (cmd == "New Sequence…") { openDialog("new-sequence"); return true; }
    if (cmd == "New Text Layer") { if (enabled("layer:text")) command("layer:text"); return true; }
    if (cmd == "Exit") { m_host.quit(); return true; }
    if (cmd == "Undo") { undo(false); return true; }
    if (cmd == "Redo") { undo(true); return true; }
    if (cmd == "Add Edit") { split(); return true; }
    if (cmd == "Keyboard Shortcuts…") { openShortcuts(); return true; }
    if (cmd == "Command Palette…") { openPalette(); return true; }
    if (cmd == "Trim Edit") { toggleTrimMode(); return true; }
    if (cmd == "Multi-Camera View") { command(cmd); return true; }
    if (cmd.rfind("Select Camera ", 0) == 0) { if (m_multicam.on) switchCamera(std::atoi(cmd.c_str() + 14) - 1); return m_multicam.on; }
    if (cmd == "Select Clip at Playhead") {
        m_selected.clear();
        for (const auto& c : m_clips)
            if (m_position >= c.start && m_position < c.start + c.duration && !m_tracks[c.track].locked) m_selected.insert(c.id);
        refresh();
        return true;
    }
    if (cmd == "Decrease Clip Volume" || cmd == "Increase Clip Volume") {
        const double d = cmd == "Increase Clip Volume" ? 1 : -1;
        for (qd_id c : m_selected) {
            const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                                  std::to_string(c) + "\",\"time\":0}}";
            auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
            if (r && r.value().at("result").isObject())
                qd_clip_set_volume(m_project, m_seq, c, std::clamp(r.value().at("result").at("volumeDb").asNumber() + d, -96.0, 15.0), -1);
        }
        if (!m_selected.empty()) edited();
        return true;
    }
    // the rest are the menus' commands (Save, Mark In, Insert...)
    if (enabled(cmd)) command(cmd);
    return true;
}

bool Editor::shortcutKey(int vk, unsigned mods) {
    const std::string k = keyName(vk);
    if (k.empty()) return false;
    const std::string cmd = commandOfKey(combo(k, mods));
    if (cmd.empty()) return false;
    if (m_home && !(mods & ModCtrl)) return false;  // Home takes only the application's Ctrl keys
    return runShortcut(cmd);
}

// ---------------------------------------------------------------- the Keyboard Shortcuts dialog
void Editor::openShortcuts() {
    Dialog d;
    d.kind = "shortcuts";
    d.w = 1520;
    d.h = 860;
    m_keysBefore = m_keys;
    m_kbKey.clear();
    m_kbMods = 0;
    m_kbAssign.clear();
    m_dialog = d;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

// While a command's shortcut cell waits for keys, the next key (with its modifiers) is its new shortcut.
bool Editor::shortcutsDialogKey(int vk, unsigned mods) {
    if (m_kbAssign.empty()) {
        if (vk != KeyEscape || !m_editId.empty()) return false;
        m_keys = m_keysBefore;  // Esc is Cancel
        m_dialog.reset();
        m_host.invalidate();
        return true;
    }
    if (vk == KeyEscape) { m_kbAssign.clear(); return true; }
    const std::string k = keyName(vk);
    if (k.empty()) return true;  // a modifier alone: keep waiting
    const std::string c = combo(k, mods);
    // the key leaves the command that had it (Premiere asks; here the new choice wins and Undo puts it back)
    m_keys.erase(std::remove_if(m_keys.begin(), m_keys.end(), [&](const auto& p) { return p.second == c; }), m_keys.end());
    m_keys.emplace_back(m_kbAssign, c);
    m_kbKey = k;
    m_kbAssign.clear();
    m_host.invalidate();
    return true;
}

void Editor::paintShortcuts(const Rect& card) {
    Dialog& d = *m_dialog;
    m_c->fillRect(card, T(C::panel));
    m_c->strokeRect(card, 1, T(C::fieldRing));
    const float k = card.w / 1520.f;  // the board is 1520 wide; a smaller window draws it smaller
    auto R = [&](float x, float y, float w, float h) { return Rect{card.x + x * k, card.y + y * k, w * k, h * k}; };
    auto pill = [&](const std::string& id, Rect r, const std::string& label, bool on, std::function<void()> act) {
        m_c->fillRoundRect(r, 4, T(C::control));
        m_c->strokeRoundRect(r, 4, 1, T(C::pillRing));
        text(label, r, 12 * k, on ? C::textStrong : C::textOff, 400, 1);
        if (on && act) hit(r, id).down = [act](const Mouse&) { act(); };
    };
    // top row: preset, Save As…, Delete, Copy To Clipboard; keyboard layout
    text("Preset:", R(38, 22, 48, 14), 12 * k, C::text);
    const bool custom = m_keys != std::vector<std::pair<std::string, std::string>>(defaultKeys().begin(), defaultKeys().end());
    int preset = 0;
    choiceField("kb:preset", R(86, 16, 260, 26), {custom ? "Custom" : "FilmDraft Pro Default"}, preset, [](int) {});
    pill("kb:saveas", R(376, 16, 81, 26), "Save As…", false, nullptr);
    pill("kb:delete", R(467, 16, 63, 26), "Delete", false, nullptr);
    pill("kb:copy", R(540, 16, 131, 26), "Copy To Clipboard", false, nullptr);
    text("Keyboard Layout:", R(1325, 22, 105, 14), 12 * k, C::text);
    int layout = 0;
    choiceField("kb:layout", R(1432, 16, 70, 26), {"en"}, layout, [](int) {});
    text("Commands:", R(18, 58, 66, 14), 12 * k, C::text);
    int scope = 0;
    choiceField("kb:scope", R(86, 52, 260, 26), {"Application"}, scope, [](int) {});
    // the keyboard: every key of the board, amber when it has a command (with the modifiers held), grey otherwise
    if (!m_kbBoard) {
        if (auto b = loadBoard(m_paths.boards, "Shortcuts")) m_kbBoard = std::make_shared<Board>(std::move(b.value()));
    }
    if (m_kbBoard) {
        for (const auto& it : m_kbBoard->items) {
            if (it.kind != BoardItem::Kind::Text || it.size != 11 || it.r.y < 90 || it.r.y > 480) continue;
            std::string name = it.text;
            const float kx = it.r.x - 6, ky = it.r.y - (it.text == "Enter (Num)" ? 96 : it.text == "+ (Num)" ? 109 : 44);
            float kw = 60, kh = 60;
            for (const auto& bx : m_kbBoard->items)
                if (bx.kind == BoardItem::Kind::Box && std::abs(bx.r.x - kx) < 1 && std::abs(bx.r.y - ky) < 1) { kw = bx.r.w; kh = bx.r.h; }
            if (name == "Backspace" || name == "Tab" || name == "Enter") kw = name == "Tab" ? 115 : 115;
            if (name == "Space") kw = 450;
            if (name == "Page Up" || name == "Page Down") { kw = 60; }
            const bool modifier = name == "Ctrl" || name == "Alt" || name == "Shift" || name == "Caps Lock" || name == "Start";
            const bool numpad = name.find("(Num)") != std::string::npos;
            unsigned bit = name == "Ctrl" ? ModCtrl : name == "Alt" ? ModAlt : name == "Shift" ? ModShift : 0u;
            const std::string cmd = modifier || numpad ? std::string() : commandOfKey(combo(name, m_kbMods));
            const Rect r = R(kx, ky, kw, kh);
            Color fill = rgb(0x3D3D3D), fg = rgb(0xC9C9C9);
            if (bit && (m_kbMods & bit)) { fill = rgb(0x8067FF); fg = C::white; }
            else if (!cmd.empty()) { fill = C::accent; fg = C::onAccent; }
            if (m_kbKey == name && !modifier) {
                m_c->strokeRoundRect({r.x - 2, r.y - 2, r.w + 4, r.h + 4}, 4, 2, T(C::textStrong));
            }
            m_c->fillRoundRect(r, 3, T(fill));
            if (!cmd.empty()) {
                TextStyle st;
                st.size = 11.5f * k;
                st.weight = Weight::Medium;
                st.color = T(fg);
                st.wrap = true;
                (void)m_c->text(cmd, {r.x + 6 * k, r.y + 4 * k, r.w - 12 * k, 30 * k}, st);
            }
            text(name, {r.x + 6 * k, r.bottom() - 17 * k, r.w - 12 * k, 13 * k}, 11 * k, fg);
            if (bit) hit(r, "kb:mod:" + name, Cursor::Hand).down = [this, bit](const Mouse&) { m_kbMods ^= bit; };
            else if (!numpad && !modifier) hit(r, "kb:key:" + name, Cursor::Hand).down = [this, name](const Mouse&) { m_kbKey = name; };
        }
    }
    // legend
    m_c->fillRect(R(18, 491, 14, 14), T(C::accent));
    text("Application shortcuts are active regardless of panel focus", R(40, 491, 340, 14), 12 * k, C::text);
    m_c->fillRect(R(375, 491, 14, 14), rgb(0x2EC4B0));
    text("Panel shortcuts override application shortcuts when the panel has focus", R(397, 491, 410, 14), 12 * k, C::text);
    m_c->fillRect(R(812, 491, 14, 14), rgb(0x8067FF));
    text("Modifier key pressed", R(834, 491, 200, 14), 12 * k, C::text);
    // the command list, searched
    searchField("kb:search", R(18, 520, 220, 26), d.text["search"], "Search commands");
    const Rect list = R(18, 556, 780, 248);
    m_c->fillRoundRect(list, 3, rgb(0x191919));
    m_c->strokeRoundRect(list, 3, 1, T(C::barBorder));
    text("Command", R(34, 563, 200, 14), 12 * k, C::textStrong, 600);
    text("Shortcut", R(538, 563, 200, 14), 12 * k, C::textStrong, 600);
    std::vector<std::string> commands;
    for (const auto& [c, key] : defaultKeys())
        if (std::find(commands.begin(), commands.end(), c) == commands.end()) commands.push_back(c);
    for (const auto& [c, key] : m_keys)
        if (std::find(commands.begin(), commands.end(), c) == commands.end()) commands.push_back(c);
    std::sort(commands.begin(), commands.end());
    const std::string& search = d.text["search"];
    auto low = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
        return s;
    };
    m_c->pushClip({list.x, list.y + 28 * k, list.w, list.h - 29 * k});
    float y = list.y + 28 * k - m_kbScroll;
    m_c->fillRect({list.x, y, list.w, 31 * k}, rgb(0x222222));
    text("Application", {list.x + 29 * k, y + 10 * k, 200, 14 * k}, 12 * k, C::textStrong);
    y += 32 * k;
    int shown = 0;
    for (const auto& c : commands) {
        if (!search.empty() && low(c).find(low(search)) == std::string::npos) continue;
        ++shown;
        std::string keys;
        for (const auto& [cc, kk] : m_keys)
            if (cc == c) keys += (keys.empty() ? "" : ", ") + kk;
        const bool waiting = m_kbAssign == c;
        const bool sel = m_kbCommand == c;
        if (sel) m_c->fillRect({list.x, y, list.w, 31 * k}, T(C::accentSoft));
        text(c, {list.x + 75 * k, y + 9 * k, 420 * k, 14 * k}, 12 * k, C::text);
        const Rect cell{list.x + 514 * k, y + 4 * k, 250 * k, 23 * k};
        if (waiting) {
            m_c->fillRoundRect(cell, 3, T(C::field));
            m_c->strokeRoundRect(cell, 3, 1.5f, T(C::accent));
            text("Press the keys…", {cell.x + 6 * k, cell.y + 5 * k, cell.w - 12 * k, 14 * k}, 11.5f * k, C::textFaint);
        } else {
            text(keys, {cell.x + 6 * k, cell.y + 5 * k, cell.w - 12 * k, 14 * k}, 11.5f * k, C::text);
        }
        hit({list.x, y, list.w, 31 * k}, "kb:cmd:" + c, Cursor::Hand).down = [this, c](const Mouse&) { m_kbCommand = c; };
        hit(cell, "kb:cell:" + c, Cursor::IBeam).down = [this, c](const Mouse&) {
            m_kbCommand = c;
            m_kbAssign = c;
        };
        y += 31 * k;
    }
    m_c->popClip();
    const float content = 32 * k + float(shown) * 31 * k;
    hit({list.x, list.y + 28 * k, list.w, list.h - 29 * k}, "kb:scroll").wheel = [this, content, list, k](float notches, unsigned) {
        m_kbScroll = std::clamp(m_kbScroll - notches * 62 * k, 0.f, std::max(0.f, content - (list.h - 29 * k)));
    };
    // Key: what the chosen key does with each modifier
    text(m_kbKey.empty() ? "Key:" : "Key: " + m_kbKey, R(810, 526, 400, 14), 12 * k, C::textStrong, 600);
    const Rect keyList = R(810, 556, 580, 248);
    m_c->fillRoundRect(keyList, 3, rgb(0x191919));
    m_c->strokeRoundRect(keyList, 3, 1, T(C::barBorder));
    text("Modifiers", R(826, 564, 120, 14), 12 * k, C::textStrong, 600);
    text("Command", R(966, 564, 300, 14), 12 * k, C::textStrong, 600);
    const unsigned modsList[] = {0u, unsigned(ModCtrl), unsigned(ModAlt), unsigned(ModShift), unsigned(ModCtrl | ModAlt), unsigned(ModCtrl | ModShift)};
    const char* modNames[] = {"None", "Ctrl", "Alt", "Shift", "Ctrl+Alt", "Ctrl+Shift"};
    float ky = 586;
    for (int i = 0; i < 6; ++i) {
        const std::string c = m_kbKey.empty() ? std::string() : commandOfKey(combo(m_kbKey, modsList[i]));
        text(modNames[i], R(826, ky + 10, 120, 14), 12 * k, C::text);
        text(c.empty() ? "—" : c, R(966, ky + 10, 400, 14), 12 * k, c.empty() ? C::textMuted : C::text);
        ky += 33;
        if (ky > 780) break;
    }
    (void)modsPrefix;
    // Undo (back to how the keys were when the dialog opened) and Clear (the chosen command loses its keys)
    pill("kb:undo", R(1402, 696, 100, 26), "Undo", m_keys != m_keysBefore, [this] { m_keys = m_keysBefore; });
    pill("kb:clear", R(1402, 732, 100, 26), "Clear", !m_kbCommand.empty() && !shortcutOf(m_kbCommand).empty(), [this] {
        m_keys.erase(std::remove_if(m_keys.begin(), m_keys.end(), [&](const auto& p) { return p.first == m_kbCommand; }), m_keys.end());
    });
    m_c->strokeRoundRect(R(18, 817, 24, 24), 12 * k, 1.5f, T(C::textMuted));
    text("?", R(18, 817, 24, 24), 12 * k, C::textMuted, 600, 1);
    text("Create new or edit existing shortcut by clicking the Shortcut column of a command, then pressing the keys.", R(52, 822, 900, 14),
         12 * k, C::text);
    const Rect ok = R(1368, 816, 58, 26), cancel = R(1435, 816, 67, 26);
    m_c->fillRoundRect(ok, 13 * k, T(C::accent));
    text("OK", ok, 12 * k, C::onAccent, 600, 1);
    hit(ok, "kb:ok").down = [this](const Mouse&) { acceptDialog(); };
    m_c->strokeRoundRect(cancel, 13 * k, 1.5f, T(C::textMuted));
    text("Cancel", cancel, 12 * k, C::textStrong, 400, 1);
    hit(cancel, "kb:cancel").down = [this](const Mouse&) {
        m_keys = m_keysBefore;
        m_dialog.reset();
    };
    d.primary = [this] { acceptDialog(); };
}

}  // namespace fd

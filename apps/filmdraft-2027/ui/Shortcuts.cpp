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
// FilmDraft Pro Default: command, key. The set an editor already has in their hands, so nobody has to learn a new one.
const std::vector<std::pair<std::string, std::string>>& defaultKeys() {
    static const std::vector<std::pair<std::string, std::string>> k = {
        // File
        {"New Project…", "Ctrl+Alt+N"}, {"New Sequence…", "Ctrl+N"}, {"Open Project…", "Ctrl+O"}, {"Close Panel", "Ctrl+W"},
        {"Close Project", "Ctrl+Shift+W"}, {"Save", "Ctrl+S"}, {"Save As…", "Ctrl+Shift+S"}, {"Save a Copy…", "Ctrl+Alt+S"},
        {"Capture…", "F5"}, {"Batch Capture…", "F6"}, {"Import from Media Browser", "Ctrl+Alt+I"}, {"Import…", "Ctrl+I"},
        {"Media…", "Ctrl+M"}, {"Exit", "Ctrl+Q"}, {"New Bin", "Ctrl+B"},
        // Edit
        {"Undo", "Ctrl+Z"}, {"Redo", "Ctrl+Shift+Z"}, {"Redo", "Ctrl+Y"}, {"Cut", "Ctrl+X"}, {"Copy", "Ctrl+C"}, {"Paste", "Ctrl+V"},
        {"Paste Insert", "Ctrl+Shift+V"}, {"Paste Attributes…", "Ctrl+Alt+V"}, {"Clear", "Delete"}, {"Clear", "Backspace"},
        {"Ripple Delete", "Shift+Delete"}, {"Ripple Delete", "Alt+Backspace"}, {"Duplicate", "Ctrl+Shift+/"},
        {"Select All", "Ctrl+A"}, {"Deselect All", "Ctrl+Shift+A"}, {"Find…", "Ctrl+F"}, {"Edit Original", "Ctrl+E"},
        {"Keyboard Shortcuts…", "Ctrl+Alt+K"},
        // Clip
        {"Make Subclip…", "Ctrl+U"}, {"Speed/Duration…", "Ctrl+R"}, {"Audio Gain…", "G"}, {"Audio Channels…", "Shift+G"},
        {"Insert", ","}, {"Overwrite", "."}, {"Enable", "Shift+E"}, {"Unlink", "Ctrl+L"}, {"Group", "Ctrl+G"},
        {"Ungroup", "Ctrl+Shift+G"}, {"Decrease Clip Volume", "["}, {"Increase Clip Volume", "]"},
        {"Decrease Clip Volume Many", "Shift+["}, {"Increase Clip Volume Many", "Shift+]"},
        // Sequence
        {"Render Effects In to Out", "Enter"}, {"Match Frame", "F"}, {"Reverse Match Frame", "Shift+R"}, {"Add Edit", "Ctrl+K"},
        {"Add Edit to All Tracks", "Ctrl+Shift+K"}, {"Trim Edit", "Shift+T"}, {"Extend Selected Edit to Playhead", "E"},
        {"Apply Video Transition", "Ctrl+D"}, {"Apply Audio Transition", "Ctrl+Shift+D"},
        {"Apply Default Transitions to Selection", "Shift+D"}, {"Lift", ";"}, {"Extract", "'"}, {"Zoom In", "="}, {"Zoom Out", "-"},
        {"Zoom to Sequence", "\\"}, {"Snap in Timeline", "S"}, {"Make Subsequence", "Shift+U"}, {"New Text Layer", "Ctrl+T"},
        {"Rectangle", "Ctrl+Alt+R"}, {"Ellipse", "Ctrl+Alt+E"}, {"Bring to Front", "Ctrl+Shift+]"}, {"Bring Forward", "Ctrl+]"},
        {"Send Backward", "Ctrl+["}, {"Send to Back", "Ctrl+Shift+["}, {"Select Next Layer", "Ctrl+Alt+]"}, {"Select Previous Layer", "Ctrl+Alt+["},
        {"Add New Caption Track", "Ctrl+Alt+A"}, {"Add Caption", "Ctrl+Alt+C"}, {"Go to Next Caption", "Ctrl+Alt+Down"},
        {"Go to Previous Caption", "Ctrl+Alt+Up"}, {"Get Properties for Selection…", "Ctrl+Shift+H"}, {"Hover Scrub", "Shift+H"},
        {"Next Gap in Sequence", "Shift+;"}, {"Previous Gap in Sequence", "Ctrl+Shift+;"},
        // Markers
        {"Mark In", "I"}, {"Mark Out", "O"}, {"Mark Clip", "X"}, {"Mark Selection", "/"}, {"Go to In", "Shift+I"}, {"Go to Out", "Shift+O"},
        {"Clear In", "Ctrl+Shift+I"}, {"Clear Out", "Ctrl+Shift+O"}, {"Clear In and Out", "Ctrl+Shift+X"}, {"Add Marker", "M"},
        {"Go to Next Marker", "Shift+M"}, {"Go to Previous Marker", "Ctrl+Shift+M"}, {"Clear Selected Marker", "Ctrl+Alt+M"},
        {"Clear Markers", "Ctrl+Alt+Shift+M"},
        // Tools
        {"Selection Tool", "V"}, {"Track Select Forward Tool", "A"}, {"Track Select Backward Tool", "Shift+A"},
        {"Ripple Edit Tool", "B"}, {"Rolling Edit Tool", "N"}, {"Rate Stretch Tool", "R"}, {"Razor Tool", "C"}, {"Slip Tool", "Y"},
        {"Slide Tool", "U"}, {"Pen Tool", "P"}, {"Hand Tool", "H"}, {"Zoom Tool", "Z"}, {"Type Tool", "T"},
        // Playback and moving about
        {"Play-Stop Toggle", "Space"}, {"Play In to Out", "Ctrl+Shift+Space"}, {"Play from Playhead to Out Point", "Ctrl+Space"},
        {"Play Around", "Shift+K"}, {"Shuttle Stop", "K"}, {"Shuttle Right", "L"}, {"Shuttle Left", "J"},
        {"Shuttle Slow Right", "Shift+L"}, {"Shuttle Slow Left", "Shift+J"},
        {"Step Back 1 Frame", "Left"}, {"Step Forward 1 Frame", "Right"}, {"Step Back Five Frames", "Shift+Left"},
        {"Step Forward Five Frames", "Shift+Right"}, {"Go to Sequence Start", "Home"}, {"Go to Sequence End", "End"},
        {"Go to Selected Clip Start", "Shift+Home"}, {"Go to Selected Clip End", "Shift+End"},
        {"Go to Previous Edit", "Up"}, {"Go to Next Edit", "Down"}, {"Go to Previous Edit on Any Track", "Shift+Up"},
        {"Go to Next Edit on Any Track", "Shift+Down"}, {"Show Previous Screen", "Page Up"}, {"Show Next Screen", "Page Down"},
        {"Toggle Audio During Scrubbing", "Shift+S"},
        // Editing at the playhead and by the frame
        {"Select Clip at Playhead", "D"}, {"Select Next Clip", "Ctrl+Down"}, {"Select Previous Clip", "Ctrl+Up"},
        {"Ripple Trim Previous Edit", "Q"}, {"Ripple Trim Next Edit", "W"}, {"Trim Previous Edit to Playhead", "Ctrl+Alt+Q"},
        {"Trim Next Edit to Playhead", "Ctrl+Alt+W"}, {"Trim Backward", "Ctrl+Left"}, {"Trim Forward", "Ctrl+Right"},
        {"Trim Backward Many", "Ctrl+Shift+Left"}, {"Trim Forward Many", "Ctrl+Shift+Right"},
        {"Nudge Left 1 Frame", "Alt+Left"}, {"Nudge Right 1 Frame", "Alt+Right"}, {"Nudge Left Five Frames", "Alt+Shift+Left"},
        {"Nudge Right Five Frames", "Alt+Shift+Right"}, {"Slip Left 1 Frame", "Ctrl+Alt+Left"}, {"Slip Right 1 Frame", "Ctrl+Alt+Right"},
        {"Slip Left Five Frames", "Ctrl+Alt+Shift+Left"}, {"Slip Right Five Frames", "Ctrl+Alt+Shift+Right"},
        {"Slide Left 1 Frame", "Alt+,"}, {"Slide Right 1 Frame", "Alt+."}, {"Slide Left Five Frames", "Alt+Shift+,"},
        {"Slide Right Five Frames", "Alt+Shift+."},
        // Tracks
        {"Toggle All Video Targets", "Ctrl+0"}, {"Toggle All Audio Targets", "Ctrl+9"}, {"Toggle All Source Video", "Ctrl+Alt+0"},
        {"Toggle All Source Audio", "Ctrl+Alt+9"}, {"Increase Video Tracks Height", "Ctrl+="}, {"Decrease Video Tracks Height", "Ctrl+-"},
        {"Increase Audio Tracks Height", "Alt+="}, {"Decrease Audio Tracks Height", "Alt+-"}, {"Expand All Tracks", "Shift+="},
        {"Minimize All Tracks", "Shift+-"},
        // View
        {"Show Rulers", "Ctrl+Shift+R"}, {"Show Guides", "Ctrl+;"}, {"Lock Guides", "Ctrl+Alt+;"},
        {"Snap in Program Monitor", "Ctrl+Alt+Shift+;"}, {"Toggle Full Screen", "Ctrl+`"}, {"List", "Ctrl+Page Up"}, {"Thumbnails", "Ctrl+Page Down"},
        {"Toggle View", "Shift+\\"},
        // Panels and workspaces
        {"Maximize Panel", "`"}, {"Maximize Frame", "Shift+`"}, {"Project", "Shift+1"},
        {"Source Monitor", "Shift+2"}, {"Timelines", "Shift+3"}, {"Program Monitor", "Shift+4"},
        {"Effect Controls", "Shift+5"}, {"Audio Track Mixer", "Shift+6"}, {"Effects", "Shift+7"},
        {"Media Browser", "Shift+8"}, {"Audio Clip Mixer", "Shift+9"}, {"Select Next Panel", "Ctrl+Shift+."},
        {"Select Previous Panel", "Ctrl+Shift+,"}, {"Workspace 1", "Alt+Shift+1"}, {"Workspace 2", "Alt+Shift+2"},
        {"Workspace 3", "Alt+Shift+3"}, {"Workspace 4", "Alt+Shift+4"}, {"Workspace 5", "Alt+Shift+5"}, {"Workspace 6", "Alt+Shift+6"},
        {"Workspace 7", "Alt+Shift+7"}, {"Workspace 8", "Alt+Shift+8"}, {"Workspace 9", "Alt+Shift+9"},
        {"Reset to Saved Layout", "Alt+Shift+0"},
        {"FilmDraft Pro Help…", "F1"},
        // Multi-camera
        {"Multi-Camera View", "Shift+0"}, {"Multi-Camera View", "0"}, {"Select Camera 1", "1"}, {"Select Camera 2", "2"}, {"Select Camera 3", "3"},
        {"Select Camera 4", "4"}, {"Select Camera 5", "5"}, {"Select Camera 6", "6"}, {"Select Camera 7", "7"}, {"Select Camera 8", "8"},
        {"Select Camera 9", "9"}, {"Cut to Camera 1", "Ctrl+1"}, {"Cut to Camera 2", "Ctrl+2"}, {"Cut to Camera 3", "Ctrl+3"},
        {"Cut to Camera 4", "Ctrl+4"}, {"Cut to Camera 5", "Ctrl+5"}, {"Cut to Camera 6", "Ctrl+6"}, {"Cut to Camera 7", "Ctrl+7"},
        {"Cut to Camera 8", "Ctrl+8"},
    };
    return k;
}

// Names a set saved by an earlier version may use for a command that has since taken the menus' own name.
std::string currentName(const std::string& command) {
    if (command == "Extend Selected Edit") return "Extend Selected Edit to Playhead";
    return command == "Maximize or Restore Frame" ? "Maximize Panel" : command;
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
    for (const auto& [saved, keys] : j.value().at("keys").asObject()) {
        const std::string cmd = currentName(saved);
        // A key the person chose is theirs: a default command added since then does not take it from them.
        if (keys.isArray())
            for (const auto& k : keys.asArray())
                m_keys.erase(std::remove_if(m_keys.begin(), m_keys.end(), [&](const auto& p) { return k.isString() && p.second == k.asString(); }), m_keys.end());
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

std::string Editor::shortcutSetsFile() const {
    return (std::filesystem::path(m_host.settingsDir()) / "Keyboard Shortcuts" / "Sets.json").string();
}

void Editor::loadShortcutSets() {
    m_keySets.clear();
    std::ifstream in(std::filesystem::path(shortcutSetsFile()), std::ios::binary);
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    const auto j = Json::parse(ss.str());
    if (!j || !j.value().isObject() || !j.value().at("sets").isObject()) return;
    for (const auto& [name, commands] : j.value().at("sets").asObject()) {
        if (name.empty() || !commands.isObject()) continue;
        auto& set = m_keySets[name];
        for (const auto& [command, keys] : commands.asObject())
            if (keys.isArray())
                for (const Json& k : keys.asArray())
                    if (k.isString() && !k.asString().empty()) set.emplace_back(currentName(command), k.asString());
    }
}

bool Editor::saveShortcutSets() {
    Json sets = Json::object();
    for (const auto& [name, keys] : m_keySets) {
        Json commands = Json::object();
        for (const auto& [command, key] : keys) {
            if (!commands.contains(command)) commands[command] = Json::array();
            commands[command].push(key);
        }
        sets[name] = std::move(commands);
    }
    Json root = Json::object();
    root["version"] = 1;
    root["sets"] = std::move(sets);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(shortcutSetsFile()).parent_path(), ec);
    return writeOwned(std::filesystem::path(shortcutSetsFile()), root.dump(), "your sets of shortcuts");
}

std::string Editor::shortcutSetNow() const {
    const auto sorted = [](std::vector<std::pair<std::string, std::string>> keys) {
        std::ranges::sort(keys);
        return keys;
    };
    const auto now = sorted(m_keys);
    if (now == sorted({defaultKeys().begin(), defaultKeys().end()})) return {};
    for (const auto& [name, keys] : m_keySets)
        if (now == sorted(keys)) return name;
    return "?";
}

// The name typed after Save As…: the keys as they are now go under it, over a set that had it.
void Editor::nameShortcutSet() {
    std::string name = m_dialog ? m_dialog->text["name"] : std::string();
    name.erase(0, std::min(name.find_first_not_of(' '), name.size()));
    name.erase(name.find_last_not_of(' ') + 1);
    if (name.empty() || name == "?" || name == "FilmDraft Pro Default") return;
    if (m_keySets.count(name) && m_host.ask("Save As", "A set named \"" + name + "\" is there already. Replace it?", 2) != 0) return;
    m_keySets[name] = m_keys;
    if (!saveShortcutSets()) return;
    m_kbNaming = false;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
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
    const Step oneStep(*this);
    if (const auto can = toolEnabled(cmd)) {
        if (*can) command(cmd);
        else logEvent(cmd, toolDisabledReason(cmd));
        m_host.invalidate();
        return true;
    }
    const double frame = 1.0 / std::max(1.0, m_fps);
    const bool idle = m_project && !m_exporting;
    auto clipNow = [this](qd_id id) -> const ClipView* {
        const auto it = std::find_if(m_clips.begin(), m_clips.end(), [id](const ClipView& c) { return c.id == id; });
        return it == m_clips.end() ? nullptr : &*it;
    };
    // Runs `act` on each clip of `ids` once. An edit to a clip also edits the clips linked to it (picture and sound of
    // one file), so a clip that is no longer where it was has already been done and is left alone.
    auto eachOnce = [&](const std::vector<ClipView>& before, const std::function<bool(const ClipView&)>& act) {
        bool any = false;
        for (const ClipView& was : before) {
            const ClipView* now = clipNow(was.id);
            if (!now || std::fabs(now->start - was.start) > 1e-9 || std::fabs(now->duration - was.duration) > 1e-9 ||
                std::fabs(now->sourceIn - was.sourceIn) > 1e-9)
                continue;
            if (act(was)) {
                any = true;
                refresh();
            }
        }
        if (any) edited();
        return any;
    };
    auto free = [this](const ClipView& c) { return c.track < m_tracks.size() && !m_tracks[c.track].locked; };
    auto chosen = [&] {
        std::vector<ClipView> v;
        for (const auto& c : m_clips)
            if (m_selected.count(c.id) && free(c)) v.push_back(c);
        std::sort(v.begin(), v.end(), [](const ClipView& a, const ClipView& b) { return a.start < b.start; });
        return v;
    };
    auto refused = [&](const char* what) { logEvent(what, m_selected.empty() ? "select a clip first" : qd_last_error()); };
    // Nudge, Slip, Slide: "<what> Left|Right 1 Frame|Five Frames"
    for (const char* what : {"Nudge", "Slip", "Slide"}) {
        const std::string head = std::string(what) + " ";
        if (cmd.rfind(head, 0) != 0 || cmd.find("Frame") == std::string::npos) continue;
        if (!idle) return true;
        const bool right = cmd.compare(head.size(), 5, "Right") == 0;
        const double d = (right ? 1 : -1) * (cmd.find("Five") != std::string::npos ? 5 : 1) * frame;
        std::vector<ClipView> v = chosen();
        // the clip in front moves first, so a run of selected clips does not cover itself
        if (right) std::reverse(v.begin(), v.end());
        const bool nudge = head == "Nudge ", slip = head == "Slip ";
        if (nudge && !v.empty()) {
            if (v.front().start + d < -1e-9 || v.back().start + d < -1e-9) return true;  // nothing goes before the start
            std::vector<qd_id> ids;
            std::vector<double> starts;
            for (const auto& c : v) {
                ids.push_back(c.id);
                starts.push_back(std::max(0.0, c.start + d));
            }
            if (qd_clips_place(m_project, m_seq, ids.data(), starts.data(), nullptr, int(ids.size()), 0, nullptr, 0) > 0) edited();
            else refused(what);
            return true;
        }
        if (!eachOnce(v, [&](const ClipView& c) {
                return (slip ? qd_clip_slip(m_project, m_seq, c.id, -d)
                               : qd_clip_slide(m_project, m_seq, c.id, d)) == 1;
            }))
            refused(what);
        return true;
    }
    // Q and W close the gap; with Ctrl+Alt the gap stays. They act on the clip under the playhead on each target track.
    if (cmd == "Ripple Trim Previous Edit" || cmd == "Ripple Trim Next Edit" || cmd == "Trim Previous Edit to Playhead" ||
        cmd == "Trim Next Edit to Playhead") {
        if (!idle) return true;
        const bool ripple = cmd[0] == 'R', previous = cmd.find("Previous") != std::string::npos;
        const bool anyTarget = std::any_of(m_tracks.begin(), m_tracks.end(), [](const TrackView& t) { return t.target; });
        std::vector<ClipView> v;
        for (const auto& c : m_clips)
            if (free(c) && (!anyTarget || m_tracks[c.track].target) && m_position > c.start + 1e-6 &&
                m_position < c.start + c.duration - 1e-6)
                v.push_back(c);
        if (v.empty()) {
            logEvent(cmd, "put the playhead inside a clip on a target track first");
            return true;
        }
        const double at = m_position, start = v.front().start;
        const bool done = eachOnce(v, [&](const ClipView& c) {
            const double end = c.start + c.duration;
            if (ripple) return rippleClip(c.id, previous ? 0 : 1, previous ? at - c.start : at - end) == 1;
            return (previous ? qd_clip_trim(m_project, m_seq, c.id, at, end - at) : qd_clip_trim(m_project, m_seq, c.id, c.start, at - c.start)) == 1;
        });
        if (!done) refused(cmd.c_str());
        else if (ripple && previous) seek(start);  // the cut is now where the clip began
        return true;
    }
    if (cmd.rfind("Trim Backward", 0) == 0 || cmd.rfind("Trim Forward", 0) == 0) {
        if (!m_trim.active) logEvent(cmd, "open Trim Edit first");
        else trimBy((cmd.rfind("Trim Forward", 0) == 0 ? 1 : -1) * (cmd.find("Many") != std::string::npos ? manyFrames("Trim", "Large trim offset") : 1), m_trim.side);
        return true;
    }
    if (cmd == "Select Next Clip" || cmd == "Select Previous Clip") {
        const bool next = cmd == "Select Next Clip";
        const auto v = chosen();
        const ClipView* from = v.empty() ? nullptr : next ? &v.back() : &v.front();
        const double at = from ? from->start : m_position;
        const ClipView* best = nullptr;
        for (const auto& c : m_clips) {
            if (from && c.track != from->track) continue;
            if (!from && c.track < m_tracks.size() && !m_tracks[c.track].target) continue;
            if (next ? c.start <= at + 1e-9 : c.start >= at - 1e-9) continue;
            if (!best || (next ? c.start < best->start : c.start > best->start)) best = &c;
        }
        if (best) {
            m_selected = {best->id};
            m_gap = {};
            refresh();
        }
        return true;
    }
    if (cmd == "Go to Selected Clip Start" || cmd == "Go to Selected Clip End") {
        const auto v = chosen();
        if (v.empty()) return true;
        double t = v.front().start;
        if (cmd == "Go to Selected Clip End")
            for (const auto& c : v) t = std::max(t, c.start + c.duration);
        seek(t);
        return true;
    }
    if (cmd == "Next Gap in Sequence" || cmd == "Previous Gap in Sequence") {
        // a gap: a stretch no clip on any track covers, with something after it
        std::vector<std::pair<double, double>> spans;
        for (const auto& c : m_clips) spans.emplace_back(c.start, c.start + c.duration);
        std::sort(spans.begin(), spans.end());
        double end = 0, best = -1;
        for (const auto& [a, b] : spans) {
            if (a > end + 1e-6) {
                if (cmd[0] == 'N' ? (end > m_position + 1e-6 && best < 0) : end < m_position - 1e-6) best = end;
            }
            end = std::max(end, b);
        }
        if (best >= 0) seek(best);
        else logEvent(cmd, "there is no gap that way");
        return true;
    }
    if (cmd == "Play In to Out") {
        qd_playback* pb = m_sourceActive && m_src.pb ? m_src.pb : m_pb;
        if (!pb || m_exporting) return true;
        if (pb == m_pb) seek(std::max(0.0, m_in)); else sourceSeek(std::max(0.0, m_src.in));
        qd_playback_play(pb, 1.0);
        return true;
    }
    if (cmd == "Play from Playhead to Out Point") { shuttle(1.0); return true; }
    if (cmd == "Shuttle Slow Right") { shuttle(0.25); return true; }
    if (cmd == "Shuttle Slow Left") { shuttle(-0.25); return true; }
    if (cmd == "Show Next Screen" || cmd == "Show Previous Screen") {
        const double screen = zoomGoal() > 0 ? double(m_tlArea.w) / zoomGoal() : 0;
        viewTo(zoomGoal(), std::clamp(scrollGoal() + (cmd == "Show Next Screen" ? screen : -screen), 0.0, std::max(m_duration, 0.0)));
        m_host.invalidate();
        return true;
    }
    if (cmd == "Toggle All Video Targets" || cmd == "Toggle All Audio Targets") {
        const bool video = cmd == "Toggle All Video Targets";
        const bool all = std::all_of(m_tracks.begin(), m_tracks.end(), [video](const TrackView& t) { return t.video != video || t.target; });
        for (auto& t : m_tracks)
            if (t.video == video) t.target = !all;
        m_host.invalidate();
        return true;
    }
    if (cmd == "Expand All Tracks" || cmd == "Minimize All Tracks") {
        m_videoHeight = m_audioHeight = cmd == "Expand All Tracks" ? 2.f : 0.6f;
        m_trackHeights.clear();
        keepTrackHeights();
        m_host.invalidate();
        return true;
    }
    if (cmd.find(" Tracks Height") != std::string::npos) {
        float& h = cmd.find("Video") != std::string::npos ? m_videoHeight : m_audioHeight;
        const float by = cmd.rfind("Increase", 0) == 0 ? 1.25f : 0.8f;
        h = std::clamp(h * by, 0.6f, 6.f);
        for (const TrackView& t : m_tracks)
            if (const auto own = m_trackHeights.find(t.id); own != m_trackHeights.end() && t.video == (cmd.find("Video") != std::string::npos)) own->second = std::clamp(own->second * by, 0.6f, 6.f);
        keepTrackHeights();
        m_host.invalidate();
        return true;
    }
    if (cmd == "Toggle View") { command(m_listView ? "Thumbnails" : "List"); return true; }
    if (cmd == "Thumbnails" || cmd == "List" || cmd == "Close Panel") { command(cmd); return true; }
    // Shift+1..9: the panel in front, with the keys going to it. Pressing it again never closes the panel.
    {
        static const std::map<std::string, std::string, std::less<>> kId{
            {"Project", "project"}, {"Source Monitor", "source"}, {"Timelines", "timeline"}, {"Program Monitor", "program"},
            {"Effect Controls", "effect_controls"}, {"Audio Track Mixer", "audio_mixer"}, {"Effects", "effects"},
            {"Media Browser", "media_browser"}, {"Audio Clip Mixer", "audio_clip_mixer"}};
        if (const auto id = kId.find(cmd); id != kId.end()) {
            if (!checked(id->first)) command(id->first);
            if (floats(id->second)) m_host.raisePanel(id->second);
            else workspaceCall("workspace.activate", "\"panel\":\"" + id->second + "\"");
            m_focus = id->second;
            m_sourceActive = id->second == "source" && m_src.pb;
            m_host.invalidate();
            return true;
        }
    }
    if (cmd == "Select Next Panel" || cmd == "Select Previous Panel") {
        if (m_groups.empty()) return true;
        std::size_t at = 0;
        for (std::size_t i = 0; i < m_groups.size(); ++i)
            if (std::find(m_groups[i].panels.begin(), m_groups[i].panels.end(), m_focus) != m_groups[i].panels.end()) at = i;
        at = (at + (cmd == "Select Next Panel" ? 1 : m_groups.size() - 1)) % m_groups.size();
        const Group& g = m_groups[at];
        if (!g.panels.empty()) m_focus = g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))];
        m_sourceActive = m_focus == "source" && m_src.pb;
        m_host.invalidate();
        return true;
    }
    if (cmd == "Maximize Panel") {  // the panel under the pointer, whichever has the keys
        for (const auto& g : m_groups)
            if (!g.panels.empty() && mouseIn(m_rtl).x >= g.r.x && mouseIn(m_rtl).x < g.r.right() && m_mouse.y >= g.r.y && m_mouse.y < g.r.bottom())
                m_focus = g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))];
        command("Maximize Frame");
        return true;
    }
    if (cmd.rfind("Workspace ", 0) == 0 && cmd.size() == 11) {
        int n = cmd[10] - '0';
        for (const auto& it : barItems(7))
            if (it.label == "Workspaces")
                for (const auto& w : it.items)
                    if (w.command.rfind("workspace:", 0) == 0 && --n == 0) {
                        const std::string go = w.command;
                        command(go);
                        return true;
                    }
        return true;
    }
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
    if (cmd == "Step Back Five Frames") { step(-manyFrames("Playback", "Step forward / back many frames")); return true; }
    if (cmd == "Step Forward Five Frames") { step(manyFrames("Playback", "Step forward / back many frames")); return true; }
    if (cmd == "Go to Sequence Start") { if (m_sourceActive) sourceSeek(0); else seek(0); return true; }
    if (cmd == "Go to Sequence End") { if (m_sourceActive) sourceSeek(m_src.duration); else seek(m_duration); return true; }
    if (cmd.rfind("Go to Previous Edit", 0) == 0 || cmd.rfind("Go to Next Edit", 0) == 0) {
        // the nearest clip start or end before / after the playhead: on the target tracks, or on any track with Shift
        const bool next = cmd.rfind("Go to Next Edit", 0) == 0;
        const bool anyTrack = cmd.find("Any Track") != std::string::npos ||
                              std::none_of(m_tracks.begin(), m_tracks.end(), [](const TrackView& t) { return t.target; });
        double best = next ? m_duration : 0;
        bool found = false;
        auto counts = [&](const ClipView& c) { return anyTrack || (c.track < m_tracks.size() && m_tracks[c.track].target); };
        for (const auto& c : m_clips)
            for (double t : {c.start, c.start + c.duration})
                if (!counts(c)) continue;
                else if (next ? (t > m_position + 1e-6 && t <= best) : (t < m_position - 1e-6 && t >= best)) {
                    best = t;
                    found = true;
                }
        if (found || next) seek(best);
        return true;
    }
    if (cmd == "Ripple Delete") { removeSelected(true); return true; }
    if (cmd == "Clear" && m_focus == "effect_controls" && (deleteKeyframe() || removeChosenEffect())) return true;
    if (cmd == "Clear" && (m_focus == "timeline" || m_focus == "effect_controls") && !m_chosenKeys.empty() && deleteKeyframe()) return true;
    if (cmd == "Clear") { if (!deleteSpeedKey() && !deletePoints()) removeSelected(false); return true; }
    if (cmd == "Razor Tool") return tool("blade");
    if (cmd == "Selection Tool") return tool("select");
    if (cmd == "Track Select Forward Tool") return tool("track");
    if (cmd == "Track Select Backward Tool") return tool("track-back");
    if (cmd == "Rolling Edit Tool") return tool("roll");
    if (cmd == "Rate Stretch Tool") return tool("stretch");
    if (cmd == "Remix Tool") return tool("remix");
    if (cmd == "Zoom Tool") return tool("zoom");
    if (cmd == "Ripple Edit Tool") return tool("ripple");
    if (cmd == "Slip Tool") return tool("slip");
    if (cmd == "Slide Tool") return tool("slide");
    if (cmd == "Pen Tool") return tool("pen");
    if (cmd == "Hand Tool") return tool("hand");
    if (cmd == "Type Tool") return tool("type");
    if (cmd == "Vertical Type Tool") return tool("type-vertical");
    if (cmd == "Rectangle Tool") return tool("shape-rect");
    if (cmd == "Ellipse Tool") return tool("shape-ellipse");
    if (cmd == "Polygon Tool") return tool("shape-polygon");
    if (cmd == "Zoom to Sequence") { zoomToSequence(); return true; }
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
    if (cmd.rfind("Decrease Clip Volume", 0) == 0 || cmd.rfind("Increase Clip Volume", 0) == 0) {
        const double d = (cmd[0] == 'I' ? 1 : -1) * (cmd.find("Many") != std::string::npos ? std::clamp(std::atof(prefString("Audio", "Large volume adjustment", "6").c_str()), 0.1, 60.0) : 1);
        for (qd_id c : m_selected) addVolume(c, d);
        if (!m_selected.empty()) edited();
        return true;
    }
    if (cmd == "Go to Next Caption" || cmd == "Go to Previous Caption") {
        const bool next = cmd == "Go to Next Caption";
        std::optional<double> best;
        for (const auto& c : m_clips)
            if (c.track < m_tracks.size() && captionTrack(m_tracks[c.track]) && !m_tracks[c.track].muted)
                if ((next ? c.start > m_position + 1e-6 : c.start < m_position - 1e-6) && (!best || (next ? c.start < *best : c.start > *best))) best = c.start;
        if (best) seek(*best);
        else logEvent(cmd, "there is no caption that way");
        return true;
    }
    // Rows of a submenu run under a name of their own.
    static const std::map<std::string, std::string, std::less<>> kRows{
        {"Rectangle", "newlayer:Rectangle"}, {"Ellipse", "newlayer:Ellipse"}, {"Add Caption", "layer:caption"},
        {"Bring to Front", "more:arrange:Bring to Front"}, {"Bring Forward", "more:arrange:Bring Forward"}, {"Send Backward", "more:arrange:Send Backward"},
        {"Send to Back", "more:arrange:Send to Back"}, {"Select Next Layer", "more:select:up"}, {"Select Previous Layer", "more:select:down"},
        {"Get Properties for Selection…", "more:properties:selection"}, {"Add New Caption Track", "trk+caption"}, {"Hover Scrub", "opt:Hover Scrub"}};
    if (const auto row = kRows.find(cmd); row != kRows.end()) {
        const std::string& run = row->second;
        const bool can = run == "trk+caption" ? m_seq != 0 && !m_exporting : run.starts_with("opt:") || enabled(run);
        if (can) command(run);
        else logEvent(cmd, disabledReason(run));
        return true;
    }
    // the rest are the menus' commands (Save, Mark In, Insert...); one that cannot run now says why in Events
    if (enabled(cmd)) command(cmd);
    else if (const std::string why = disabledReason(cmd); !why.empty()) logEvent(cmd, why);
    else return false;  // nobody handles it: the test on the whole set fails here
    return true;
}

bool Editor::shortcutKey(int vk, unsigned mods) {
    const std::string k = keyName(vk);
    if (k.empty()) return false;
    if (panelKey(combo(k, mods))) return true;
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
    m_kbNaming = false;
    loadShortcutSets();
    m_dialog = d;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

// While a command's shortcut cell waits for keys, the next key (with its modifiers) is its new shortcut.
bool Editor::shortcutsDialogKey(int vk, unsigned mods) {
    if (m_kbNaming) {
        if (vk == KeyEnter) nameShortcutSet();
        else if (vk == KeyEscape) {
            m_kbNaming = false;
            m_editId.clear();
            m_editText = nullptr;
            m_host.invalidate();
        } else return false;  // the field takes it
        return true;
    }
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
    text("Preset:", R(18, 22, 72, 14), 12 * k, C::text);
    const std::string now = shortcutSetNow();
    if (m_kbNaming) {
        textField("kb:name", R(94, 16, 252, 26), d.text["name"], "Name of the set");
        const bool named = d.text["name"].find_first_not_of(' ') != std::string::npos;
        pill("kb:saveas", R(376, 16, 81, 26), "Save", named, [this] { nameShortcutSet(); });
        pill("kb:delete", R(467, 16, 63, 26), "Cancel", true, [this] {
            m_kbNaming = false;
            m_editId.clear();
            m_editText = nullptr;
        });
    } else {
        std::vector<std::string> names{"FilmDraft Pro Default"};
        for (const auto& [name, keys] : m_keySets) names.push_back(name);
        int preset = now.empty() ? 0 : int(std::ranges::find(names, now) - names.begin());
        if (now == "?") names.emplace_back("Custom");
        choiceField("kb:preset", R(94, 16, 252, 26), names, preset, [this, names](int i) {
            if (i == 0) m_keys.assign(defaultKeys().begin(), defaultKeys().end());
            else if (i > 0 && i < int(names.size()))
                if (const auto set = m_keySets.find(names[std::size_t(i)]); set != m_keySets.end()) m_keys = set->second;
        });
        pill("kb:saveas", R(376, 16, 81, 26), "Save As…", true, [this] {
            m_kbNaming = true;
            m_kbAssign.clear();
            const std::string from = shortcutSetNow();
            std::string& name = m_dialog->text["name"];
            name = from == "?" ? std::string() : from;
            typeInto("kb:name", name);
        });
        pill("kb:delete", R(467, 16, 63, 26), "Delete", m_keySets.count(now) != 0, [this, now] {
            if (m_host.ask("Delete", "Delete the set \"" + now + "\"? The keys stay as they are now.", 2) != 0) return;
            m_keySets.erase(now);
            saveShortcutSets();
        });
    }
    pill("kb:copy", R(540, 16, 131, 26), "Copy To Clipboard", true, [this] {
        std::map<std::string, std::string> rows;
        for (const auto& [command, key] : m_keys) rows[command] += (rows[command].empty() ? "" : ", ") + key;
        std::string all;
        for (const auto& [command, keys] : rows) all += command + "\t" + keys + "\r\n";
        m_host.copyText(all);
        say(shownText("The list of shortcuts is on the clipboard"));
    });
    text("Keyboard Layout:", R(1325, 22, 105, 14), 12 * k, C::text);
    int layout = 0;
    choiceField("kb:layout", R(1432, 16, 70, 26), {"en"}, layout, [](int) {});
    text("Commands:", R(18, 58, 72, 14), 12 * k, C::text);
    int scope = 0;
    choiceField("kb:scope", R(94, 52, 252, 26), {"Application"}, scope, [](int) {});
    // A command's name on its key: as many whole lines as fit above the key's own name, broken between words, the last
    // one ending in "…" when the name is longer. Nothing is drawn over the key's name.
    auto keyLabel = [&](const std::string& label, const Rect& room, Color colour) {
        TextStyle st;
        const bool ar = m_arabic && hasArabic(label);
        if (ar && m_arabicFont) st.family = Fonts::arabic;
        st.size = 10 * k;
        st.weight = Weight::Medium;
        st.color = colour;
        st.ellipsis = true;
        const float step = (ar ? 13.5f : 12.5f) * k;
        const int most = std::max(1, int((room.h + 1) / step));
        std::vector<std::string> lines;
        std::istringstream words(label);
        for (std::string w; words >> w;) {
            const bool last = int(lines.size()) == most;
            const std::string joined = lines.empty() ? w : lines.back() + " " + w;
            if (lines.empty() || (!last && m_c->measureText(joined, st) > room.w)) lines.push_back(w);
            else lines.back() = joined;
        }
        for (std::size_t i = 0; i < lines.size(); ++i) (void)m_c->text(lines[i], {room.x, room.y + float(i) * step, room.w, step}, st);
    };
    // the keyboard: every key of the board, amber when it has a command (with the modifiers held), grey otherwise
    if (!m_kbBoard) {
        if (auto b = loadBoard(m_paths.boards, "Shortcuts")) m_kbBoard = std::make_shared<Board>(std::move(b.value()));
    }
    if (m_kbBoard) {
        for (const auto& it : m_kbBoard->items) {
            if (it.kind != BoardItem::Kind::Text || it.size != 11 || it.r.y < 90 || it.r.y > 480) continue;
            std::string name = it.text;
            // the key's own box on the board: the smallest one its name stands in
            const BoardItem* key = nullptr;
            const float tx = it.r.x + 2, ty = it.r.y + it.r.h / 2;
            for (const auto& bx : m_kbBoard->items)
                if (bx.kind == BoardItem::Kind::Box && bx.r.w < 500 && bx.r.h < 200 && tx >= bx.r.x && tx < bx.r.right() && ty >= bx.r.y &&
                    ty < bx.r.bottom() && (!key || bx.r.w * bx.r.h < key->r.w * key->r.h))
                    key = &bx;
            // Some keys have a name on the board and no box: theirs is 6 left of the name and 44 above it (31 when the
            // name takes two lines), one key wide unless it is one of the long ones.
            Rect place{it.r.x - 6, it.r.y - (it.r.h > 20 ? 31.f : 44.f), 60, 60};
            if (name == "Backspace" || name == "Tab" || name == "Enter") place.w = 115;
            if (name == "Space") place.w = 450;
            if (key) place = key->r;
            // A keyboard is an object on the desk: it is drawn as it is, not turned round, when the interface reads
            // from right to left. The layout mirrors what is drawn, so its places are mirrored here first.
            const float kw = place.w, kh = place.h, kx = m_rtl ? 1520 - place.x - kw : place.x, ky = place.y;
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
            if (!cmd.empty()) keyLabel(shownText(cmd), {r.x + 5 * k, r.y + 4 * k, r.w - 8 * k, r.h - 22 * k}, T(fg));
            // what is printed on a key is the key's name in every language
            TextStyle st;
            st.size = 10.5f * k;
            st.color = T(fg);
            st.ellipsis = true;
            (void)m_c->text(name, {r.x + 5 * k, r.bottom() - 17 * k, r.w - 10 * k, 13 * k}, st);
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
    text(shownText("Key:") + (m_kbKey.empty() ? "" : " " + m_kbKey), R(810, 526, 400, 14), 12 * k, C::textStrong, 600);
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

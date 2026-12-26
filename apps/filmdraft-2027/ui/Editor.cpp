// FilmDraft Pro 2027 - the engine side of the interface (C API only), the commands of the menus and the input.
#include "Editor.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string_view>

#include "Style.h"
#include "draftui/Theme.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
Json parse(const char* text) {
    if (!text) return Json::object();
    auto r = Json::parse(text);
    return r ? r.value() : Json::object();
}
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }
std::string lastError() {
    const char* e = qd_last_error();
    return e && *e ? e : "unknown error";
}
std::filesystem::path u8path(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string u8str(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
std::string readFile(const std::string& path) {
    std::ifstream in(u8path(path), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
}  // namespace

const std::vector<FileType> kProjectTypes{{"FilmDraft Pro project", "*.fdproj"}, {"Earlier FilmDraft Pro project", "*.qdmovie"}};
const std::vector<FileType> kOpenTypes{{"Projects", "*.fdproj;*.qdmovie;*.prproj;*.xml;*.fcpxml;*.edl;*.otio"},
                                       {"FilmDraft Pro project", "*.fdproj"}, {"Premiere Pro project", "*.prproj"},
                                       {"Edit lists (XML, FCPXML, EDL, OTIO)", "*.xml;*.fcpxml;*.edl;*.otio"}};

Editor::Editor(Host& host, Paths paths) : m_host(host), m_paths(std::move(paths)) {}

Editor::~Editor() {
    if (!m_dirty) endRecovery();  // nothing unsaved: no snapshot to offer next time (CrashRecovery.cpp)
    if (m_recoveryOn) qd_recovery_close();
    // The project is about to be freed: an export or a render that still reads it is stopped, not waited out.
    if (m_project && m_exporting) qd_export_cancel(m_project);
    if (m_project && m_rendering) qd_render_previews_cancel(m_project);
    if (m_exportThread.joinable()) m_exportThread.join();
    if (m_renderThread.joinable()) m_renderThread.join();
    if (m_sandboxThread.joinable()) m_sandboxThread.join();
    if (m_sandboxStart.joinable()) m_sandboxStart.join();
    m_background.stop();
    closeSource();
    stopPlayback();
    if (m_project) qd_project_free(m_project);
}

bool Editor::load(std::string& error) {
    // The menus are popup windows of their own, and a throw inside their window procedure would end the process with
    // 0xC000041D and nothing written down. draftui catches it and hands it here, so it lands in the same event log as
    // every other failure - one writer, one file.
    draftui::setMenuErrorReporter([this](const std::string& what) { logEvent("Menu", what); });
    loadPrefs();
    applyMemory();
    applyLanguage();  // Arabic strings and the mirrored layout, from Preferences > Appearance
    loadShortcuts();
    // First run: until the board FirstRun's Workspace step has been finished on this computer.
    m_firstRun = prefString("General", "First run", "") != "done";
    loadFloating();
    m_firstRunTips = prefBool("General", "Show tool tips", true);
    auto menus = MenuSet::load(m_paths.menus);
    if (!menus) {
        error = menus.error().message;
        return false;
    }
    m_menus = std::move(menus.value());
    // Colours: the tokens file (md_tokens.json) in the theme chosen last time (View is the board's amber).
    if (auto t = ThemeTokens::load(m_paths.tokens)) {
        std::string saved;
        std::ifstream in(u8path(m_host.settingsDir()) / "theme.txt");
        if (std::getline(in, saved) && t.value().hasTheme(saved) && saved != "amber") m_theme = saved;
        S::take(t.value());
        m_tokens = std::move(t.value());
        rebuildColors();
    }
    // Home's "New in 2027" cards that were put away, beside the theme and the recent list.
    {
        std::ifstream in(u8path(m_host.settingsDir()) / "home-news.txt");
        for (std::string line; std::getline(in, line);)
            if (!line.empty()) m_dismissedNews.insert(line);
    }
    // The workspace: the last one used (saved on every change), else the Editing preset of the board "Main".
    const std::string saved = readFile(u8str(u8path(m_host.settingsDir()) / "Workspaces" / (m_workspaceName + ".json")));
    if (auto j = Json::parse(saved); j && j.value().contains("layout")) m_workspace = j.value();
    if (m_workspace.isNull() || !workspaceCall("workspace.layout", "")) {
        m_workspace = Json();
        const Json r = parse(qd_bridge_call(nullptr, ("{\"id\":1,\"method\":\"workspace.layout\",\"params\":{\"app\":\"effect\",\"name\":\"" +
                                                       m_workspaceName + "\",\"width\":1432,\"height\":822,\"gutter\":" + std::to_string(int(S::panelGutter)) + "}}").c_str(), ""));
        if (!r.contains("result")) {
            error = "the Editing workspace could not be made: " + r.at("error").asString();
            return false;
        }
        m_workspace = Json::object();
        m_workspace["name"] = r.at("result").at("name");
        m_workspace["layout"] = r.at("result").at("layout");
    }
    m_layoutDirty = true;
    openRecovery();
    return true;
}

namespace {
// The four cards the board draws in Home's "New in 2027" column, in its order. An id is what is written down when a
// card is put away, so it must not change when a card's wording does.
const char* const kNewsIds[] = {"object-mask", "enhance-speech", "text-based-editing", "auto-reframe"};
}  // namespace

bool Editor::homeNewsColumnShown() const {
    for (const char* id : kNewsIds)
        if (!newsDismissed(id)) return true;
    return false;
}

void Editor::dismissNews(const std::string& id) {
    if (!m_dismissedNews.insert(id).second) return;
    std::string text;
    for (const auto& d : m_dismissedNews) text += d + "\n";
    writeOwned(u8str(u8path(m_host.settingsDir()) / "home-news.txt"), text, "the news cards this computer has put away");
    m_host.invalidate();
}

const std::vector<Editor::AccentChoice>& Editor::accentChoices() {
    // The first entry is the default, and it is the amber the design boards are drawn in.
    static const std::vector<AccentChoice> list = {{"Amber", "amber"}, {"Blue", "blue"}};
    return list;
}

std::string Editor::accentId() const {
    const std::string label = prefString("Appearance", "Accent colour", accentChoices().front().label);
    for (const auto& c : accentChoices())
        if (label == c.label) return c.id;
    return accentChoices().front().id;
}

void Editor::applyAccent() { rebuildColors(); }

void Editor::rebuildColors() {
    if (!m_tokens)
        if (auto t = ThemeTokens::load(m_paths.tokens)) m_tokens = std::move(t.value());
    if (!m_tokens) return;
    draftui::Adjust how;
    how.contrast = prefBool("Appearance", "Accessible colour contrast", false);
    m_colors = draftui::adjusted(m_tokens->boardColors(m_theme, accentId()), how, lightTheme());
    m_tonedKnown.fill(false);
    const Color accent = T(C::accent);
    m_pictureAccent = accent == C::accent ? Color{0} : accent;
    // Amber cannot be read on white, nor the deep blue on the dark greys: a word takes the step that can.
    m_words = accentId() == "amber" ? (lightTheme() ? rgb(0xA8620D) : Color{0}) : lightTheme() ? Color{0} : m_tokens->color("dark", "accent-visual-color", accent);
    m_host.themeChanged();
    m_host.invalidate();
}

void Editor::setTheme(const std::string& name) {
    if (!m_tokens) rebuildColors();
    if (!m_tokens || !m_tokens->hasTheme(name)) return;
    m_theme = name;
    rebuildColors();
    // The file is written the way main writes it now: one step, and a write that cannot happen is said out loud.
    writeOwned(u8str(u8path(m_host.settingsDir()) / "theme.txt"), name + "\n", "the theme");
}

Color Editor::focusColour() const {
    return T(C::accent);
}

// ---------------------------------------------------------------- workspace through the engine
bool Editor::workspaceCall(const std::string& method, const std::string& extra) {
    char size[96];
    std::snprintf(size, sizeof size, "\"width\":%d,\"height\":%d,\"gutter\":%d",
                  int(std::lround(std::max(1.f, m_area.w))), int(std::lround(std::max(1.f, m_area.h))),
                  int(S::panelGutter));
    const std::string req = "{\"id\":1,\"method\":\"" + method + "\",\"params\":{\"workspace\":" + m_workspace.dump(0) + "," +
                            size + (extra.empty() ? "" : "," + extra) + "}}";
    const Json r = parse(qd_bridge_call(nullptr, req.c_str(), ""));
    if (!r.contains("result")) return false;
    const Json& res = r.at("result");
    if (method == "workspace.dropTarget") return true;
    m_workspace = Json::object();
    m_workspace["name"] = res.at("name");
    m_workspace["layout"] = res.at("layout");
    m_groups.clear();
    std::map<std::string, std::size_t> byStack;
    for (const auto& pr : res.at("rects").asArray()) {
        const std::string stack = pr.at("stack").asString();
        auto it = byStack.find(stack);
        if (it == byStack.end()) {
            Group g;
            g.stack = stack;
            g.r = {m_area.x + float(pr.at("x").asNumber()), m_area.y + float(pr.at("y").asNumber()), float(pr.at("w").asNumber()),
                   float(pr.at("h").asNumber())};
            it = byStack.emplace(stack, m_groups.size()).first;
            m_groups.push_back(std::move(g));
        }
        Group& g = m_groups[it->second];
        if (pr.at("visible").asBool()) g.active = int(g.panels.size());
        g.panels.push_back(pr.at("panel").asString());
        g.titles.push_back(pr.at("title").asString());
    }
    for (const auto& g : m_groups)  // a layout that holds a floating panel takes it back
        for (const auto& p : g.panels)
            if (floats(p)) dropFloating(p);
    m_gaps.clear();
    for (const auto& gj : res.at("gaps").asArray())
        m_gaps.push_back({gj.at("split").asString(), int(gj.at("index").asInt()), gj.at("horizontal").asBool(),
                          {m_area.x + float(gj.at("x").asNumber()), m_area.y + float(gj.at("y").asNumber()),
                           float(gj.at("w").asNumber()), float(gj.at("h").asNumber())}});
    return true;
}

void Editor::relayout() {
    if (!m_layoutDirty && m_layoutW == m_area.w && m_layoutH == m_area.h) return;
    m_layoutW = m_area.w;
    m_layoutH = m_area.h;
    m_layoutDirty = false;
    m_layoutFollow = true;
    workspaceCall("workspace.layout", "");
}

void Editor::saveWorkspace() {
    std::error_code ec;
    const auto dir = u8path(m_host.settingsDir()) / "Workspaces";
    std::filesystem::create_directories(dir, ec);
    writeOwned(dir / (m_workspaceName + ".json"), m_workspace.dump(1), "the workspace");
}

Json Editor::readClipInfo() {
    if (m_selected.empty() || !m_project) return {};
    const auto get = [this](qd_id clip, double at) {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":" + std::to_string(at) + "}}";
        return parse(qd_bridge_call(m_project, q.c_str(), "project.read")).at("result");
    };
    Json own = get(*m_selected.begin(), m_position);
    if (m_fileOf != *m_selected.begin()) m_fileOf = 0;
    if (!m_fileOf || !own.isObject() || own.at("kind").asString() != "media") return own;
    const qd_id holder = qd_media_source_effects(m_project, own.at("media").asString().c_str());
    if (!holder) return own;
    const double speed = std::max(1e-6, std::fabs(own.at("speed").asNumber(1))), from = own.at("start").asNumber() - own.at("sourceIn").asNumber() / speed;
    Json file = get(holder, std::max(0.0, m_position - from));
    if (!file.isObject()) return own;
    file["start"] = from;  // so that the playhead stands where the file is
    file["motion"] = own.at("motion");
    file["sourceKind"] = own.at("kind");
    file["ofFile"] = true;
    return file;
}

void Editor::switchWorkspace(const std::string& name) {
    saveWorkspace();
    m_glide.forget();
    const std::string saved = readFile(u8str(u8path(m_host.settingsDir()) / "Workspaces" / (name + ".json")));
    Json ws;
    if (auto j = Json::parse(saved); j && j.value().contains("layout")) ws = j.value();
    // A Color workspace kept from before Color Mode is the one that is now called Color with Timeline.
    // Asked of the arrangement itself, once: the older one was also kept under this name after Color Mode was there, and
    // hid it (the owner's own computer).
    if (name == "Color" && !prefBool("Workspace", "Color Mode is seen", false)) {
        if (!ws.isNull() && ws.at("layout").dump(0).find("\"color_controls\"") == std::string::npos) ws = Json();
        m_prefs[prefKey("Workspace", "Color Mode is seen")] = true;
        savePrefs();
    }
    if (ws.isNull()) {
        const Json r = parse(qd_bridge_call(nullptr, ("{\"id\":1,\"method\":\"workspace.layout\",\"params\":{\"app\":\"effect\",\"name\":\"" +
                                                       name + "\"}}").c_str(), ""));
        if (!r.contains("result")) {
            m_host.ask("Workspaces", "The workspace \"" + name + "\" is not available yet.", 1);
            return;
        }
        ws = Json::object();
        ws["name"] = r.at("result").at("name");
        ws["layout"] = r.at("result").at("layout");
    }
    m_workspaceName = name;
    m_workspace = ws;
    m_maximized.clear();
    m_layoutDirty = true;
    m_host.invalidate();
}

// ---------------------------------------------------------------- projects
std::string Editor::projectFileName() const {
    return m_projectPath.empty() ? m_projectName + ".fdproj" : u8str(u8path(m_projectPath).filename());
}

bool Editor::newProject() {
    if (!canClose()) return false;
    endRecovery();
    closeSource();
    stopPlayback();
    if (m_project) qd_project_free(m_project);
    m_project = qd_project_new("Untitled");
    m_openSeqs.clear();
    m_seq = qd_sequence_add(m_project, "Sequence 01", 1920, 1080, 25, 1);
    (void)qd_sequence_sound_habit(m_project, m_seq, 0, 1, 1);
    // Premiere's new sequence: three video tracks over three audio tracks.
    if (parse(qd_sequence_tracks_json(m_project, m_seq)).size() == 0) {
        for (int i = 0; i < 3; ++i) addTrack(m_seq, true);
        for (int i = 0; i < 3; ++i) addTrack(m_seq, false);
    }
    qd_history_clear(m_project);
    m_projectPath.clear();
    m_projectName = "Untitled";
    m_dirty = false;
    startRecovery({});
    m_selected.clear();
    m_selectedMedia = -1;
    m_scrollSec = 0;
    m_in = m_out = -1;
    m_home = false;
    applyRenderBackend();  // Preferences > Graphics: the renderer chosen there applies to the project that just opened
    m_firstRun = false;  // a project means first run is behind us (board FirstRun)
    refresh();
    startPlayback();
    return true;
}

bool Editor::openProject(const std::string& path) {
    if (!canClose()) return false;
    // A FilmDraft Pro project opens; a Premiere project or an edit list (XML, FCPXML, EDL, OTIO) is imported into a new,
    // untitled one.
    std::string ext = u8str(u8path(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    const bool native = ext == ".fdproj" || ext == ".qdmovie" || ext == ".qdraft" || ext == ".json";
    qd_project* p = native ? qd_project_open(path.c_str()) : qd_project_import(path.c_str());
    if (!p) {
        m_host.ask("Open Project", "The project could not be opened:\n" + lastError(), 1);
        return false;
    }
    if (native) rememberRecent(path);
    return adoptProject(p, native ? path : std::string(), u8str(u8path(path).stem()), !native, {});
}

// The project `p` becomes the open one (opened, imported or restored after a crash).
bool Editor::adoptProject(qd_project* p, const std::string& path, const std::string& name, bool dirty, const std::string& recoveryKey) {
    endRecovery();
    closeSource();
    stopPlayback();
    if (m_project) qd_project_free(m_project);
    m_project = p;
    m_openSeqs.clear();
    m_seq = qd_project_active_sequence(m_project);
    if (!m_seq) {
        m_seq = qd_sequence_add(m_project, "Sequence 01", 1920, 1080, 25, 1);
    (void)qd_sequence_sound_habit(m_project, m_seq, 0, 1, 1);
        for (int i = 0; i < 3; ++i) addTrack(m_seq, true);
        for (int i = 0; i < 3; ++i) addTrack(m_seq, false);
    }
    m_projectPath = path;
    m_projectName = name;
    m_dirty = dirty;
    startRecovery(recoveryKey);
    m_selected.clear();
    m_selectedMedia = -1;
    m_in = m_out = -1;
    m_home = false;
    m_firstRun = false;  // a project means first run is behind us (board FirstRun)
    refresh();
    restoreOpenSequences();
    startPlayback();
    zoomToSequence();
    if (std::any_of(m_media.begin(), m_media.end(), [](const MediaView& m) { return !m.online; })) openLinkMedia();  // board Relink
    return true;
}

// Replace With Clip (board ReplaceEdit-ColorMatte): the selected clip keeps its place, length and effects and
// takes another source - the Source monitor's clip from its In point (or, with Match Frame, the frame at the
// Source playhead lined up with the Program playhead), or the item selected in the Project panel.
void Editor::replaceSelected(const std::string& how) {
    if (m_selected.size() != 1) return;
    const qd_id clip = *m_selected.begin();
    std::string path;
    double in = 0;
    if (how == "From Bin") {
        if (m_selectedMedia < 0 || std::size_t(m_selectedMedia) >= m_media.size()) return;
        path = m_media[std::size_t(m_selectedMedia)].path;
        in = m_media[std::size_t(m_selectedMedia)].in;
    } else {
        path = m_src.path;
        in = m_src.base + std::max(0.0, m_src.in);
        if (how == "From Source Monitor, Match Frame")
            for (const auto& c : m_clips)
                if (c.id == clip) in = std::max(0.0, m_src.base + m_src.position - (m_position - c.start));
    }
    if (path.empty()) return;
    if (qd_clip_replace_source(m_project, m_seq, clip, path.c_str(), in) != 1) m_host.ask("Replace With Clip", lastError(), 1);
    edited();
}

bool Editor::canClose() {
    if (m_rendering || m_exporting) {  // the card over a render does not hold the window
        say(shownText(m_exporting ? "Wait for the export to finish" : "Wait for the render to finish"));
        return false;
    }
    if (queueBusy() && m_host.ask("FilmDraft Pro", "The export queue has not finished. Stop it?", 2, {"Stop It", "Keep Going"}) != 0) return false;
    if (!m_dirty || !m_project) return true;
    const int r = m_host.ask("Save changes?", "Save changes to \"" + m_projectName + "\" before closing?\nUnsaved changes will be lost.", 3,
                             {"Save", "Don't Save", "Cancel"});
    if (r == 2) return false;
    if (r == 0) {
        save(false);
        return !m_dirty;
    }
    endRecovery();  // Don't Save: the changes are given up, so no snapshot of them is kept
    return true;
}

void Editor::openDialog() {
    const auto files = m_host.openFiles("Open Project", kOpenTypes, false);
    if (!files.empty()) openProject(files.front());
}

void Editor::save(bool as) {
    if (!m_project || m_exporting) return;
    std::string path = m_projectPath;
    // An earlier .qdmovie is saved as .fdproj from now on, next to it.
    if (!as && !path.empty() && u8path(path).extension() != ".fdproj") path = u8str(u8path(path).replace_extension(".fdproj"));
    if (as || path.empty()) {
        path = m_host.saveFile(as ? "Save Project As" : "Save Project", {kProjectTypes.front()}, "fdproj", m_projectName);
        if (path.empty()) return;
    }
    if (m_seq) qd_project_set_active_sequence(m_project, m_seq);
    if (qd_project_save(m_project, path.c_str(), QD_DOC_MOVIE, 0) != 1) {
        m_host.ask("Save", "The project was not saved:\n" + lastError(), 1);
        return;
    }
    m_projectPath = path;
    m_projectName = u8str(u8path(path).stem());
    keepOpenSequences();
    qd_project_set_name(m_project, m_projectName.c_str());
    rememberRecent(path);
    m_dirty = false;
    savedForRecovery();  // the file now holds everything (CrashRecovery.cpp)
    m_host.invalidate();
}

// Every document the interface owns goes through here: the engine writes it in one step (a temp file beside the
// target, flushed, then replaced), so a crash or a full disk leaves the old file or the new one and never half of
// either, and a failure is reported once per path instead of being dropped.
bool Editor::writeOwned(const std::string& path, const std::string& text, const char* what) {
    if (qd_file_write_atomic(path.c_str(), text.data(), int(text.size())) == 1) return true;
    reportWriteFailure(path, what);
    return false;
}

bool Editor::writeOwned(const std::filesystem::path& path, const std::string& text, const char* what) {
    return writeOwned(u8str(path), text, what);
}

void Editor::reportWriteFailure(const std::string& path, const char* what) {
    if (!m_writeWarned.insert(path).second) return;  // once per path: a full disk is not a dialog per repaint
    m_host.ask("Save", std::string("Could not save ") + what + ":\n" + lastError() + "\n\n" + path, 1);
}

std::vector<std::string> Editor::recent() const {
    std::vector<std::string> out;
    std::ifstream in(u8path(m_host.settingsDir()) / "recent.txt");
    for (std::string line; std::getline(in, line) && out.size() < 12;)
        if (!line.empty()) out.push_back(line);
    return out;
}

void Editor::rememberRecent(const std::string& path) {
    auto list = recent();
    list.erase(std::remove(list.begin(), list.end(), path), list.end());
    list.insert(list.begin(), path);
    std::string text;
    for (std::size_t i = 0; i < list.size() && i < 12; ++i) text += list[i] + "\n";
    writeOwned(u8str(u8path(m_host.settingsDir()) / "recent.txt"), text, "the recent projects list");
}

// ---------------------------------------------------------------- the sequence
void Editor::refresh() {
    if (!m_project) return;
    m_findStale = true;
    qd_set_ripple_markers(m_project, shows("Ripple Sequence Markers", false));
    qd_set_native_size(m_project, prefString("Media", "Default media scaling", "Set to frame size") == "None");
    const Json info = parse(qd_project_info_json(m_project));
    m_sequences.clear();
    for (const Json& s : info.at("sequences").isArray() ? info.at("sequences").asArray() : Json::Array{}) {
        m_sequences.push_back({idOf(s.at("id")), s.at("name").asString(), int(s.at("width").asNumber()), int(s.at("height").asNumber()), s.at("fps").asNumber(25), s.at("duration").asNumber(0),
                               s.at("hasVideo").asBool(), s.at("hasAudio").asBool()});
        if (idOf(s.at("id")) != m_seq) continue;
        m_fps = std::max(1.0, s.at("fps").asNumber(25));
        m_seqW = int(s.at("width").asNumber(1920));
        m_seqH = int(s.at("height").asNumber(1080));
        m_seqName = s.at("name").isString() ? s.at("name").asString() : m_seqName;
    }
    // The open one can go by a redo of its removal: another takes its place.
    if (m_seq && !m_sequences.empty() && std::ranges::find(m_sequences, m_seq, &SequenceView::id) == m_sequences.end()) return openSequence(m_sequences.front().id);
    std::erase_if(m_openSeqs, [this](const OpenSequence& o) { return std::ranges::find(m_sequences, o.id, &SequenceView::id) == m_sequences.end(); });
    if (m_seq && std::ranges::find(m_openSeqs, m_seq, &OpenSequence::id) == m_openSeqs.end()) m_openSeqs.push_back({.id = m_seq});
    m_duration = qd_sequence_duration(m_project, m_seq);
    {
        int w = 0, h = 0, num = 0, den = 0;
        if (!qd_sequence_format(m_project, m_seq, &w, &h, &num, &den, &m_seqRate)) m_seqRate = 48000;
        const Json proxies = parse(qd_proxies_settings_json(m_project));
        m_proxiesOn = proxies.at("enabled").isBool() && proxies.at("enabled").asBool();
    }
    std::vector<TrackView> before = m_tracks;
    m_tracks.clear();
    m_clips.clear();
    m_index.fontless.clear();
    const std::string req = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\"}}";
    const Json tl = parse(qd_bridge_call(m_project, req.c_str(), "project.read")).at("result");
    auto take = [&](const Json& arr, bool video) {
        if (!arr.isArray()) return;
        const auto& a = arr.asArray();
        for (std::size_t i = 0; i < a.size(); ++i) {
            TrackView t;
            t.id = idOf(a[i].at("id"));
            t.video = video;
            t.label = (video ? "V" : "A") + std::to_string(i + 1);
            t.muted = a[i].at("muted").asBool();
            t.locked = a[i].at("locked").asBool();
            t.colour = int(a[i].at("label").asNumber(0));
            t.name = a[i].at("name").isString() ? a[i].at("name").asString() : std::string();
            if (t.name.size() > 1 && (t.name[0] == 'V' || t.name[0] == 'A') && t.name.find_first_not_of("0123456789", 1) == std::string::npos) t.name.clear();  // the engine's own number
            t.synced = !a[i].at("syncLocked").isBool() || a[i].at("syncLocked").asBool();
            if (a[i].at("solo").isBool()) t.solo = a[i].at("solo").asBool();
            if (a[i].at("volumeDb").isNumber()) t.volumeDb = a[i].at("volumeDb").asNumber();
            if (a[i].at("pan").isNumber()) t.pan = a[i].at("pan").asNumber();
            t.target = i == 0 || !video;  // V1 and every sound track are the targets of a new sequence (Premiere)
            for (const auto& b : before)
                if (b.id == t.id) {  // its target and its place on screen, until the next paint sets them
                    t.target = b.target;
                    t.y = b.y;
                    t.h = b.h;
                }
            m_tracks.push_back(t);
            for (const Json& c : a[i].at("clips").isArray() ? a[i].at("clips").asArray() : Json::Array{}) {
                ClipView v;
                v.id = idOf(c.at("id"));
                v.name = c.at("name").asString();
                v.kind = c.at("kind").asString();
                v.start = c.at("start").asNumber();
                v.duration = c.at("duration").asNumber();
                v.sourceIn = c.at("sourceIn").asNumber();
                v.keepIn = c.at("keepIn").asNumber(0), v.keepOut = c.at("keepOut").asNumber(0);
                v.media = c.at("media").isString() ? c.at("media").asString() : std::string();
                if (const Json& r = c.at("remix"); r.isObject())
                    for (const Json& p : r.at("pieces").asArray()) v.pieces.emplace_back(p.asArray()[0].asNumber(), p.asArray()[1].asNumber());
                if (const Json& r = c.at("repairs"); r.isArray())
                    for (const Json& p : r.asArray())
                        for (auto& to = v.repairs.emplace_back(); std::size_t i : {0u, 1u, 2u, 3u, 4u}) to[i] = p.asArray()[i].asNumber();
                v.nested = c.at("nested").isNull() ? 0 : idOf(c.at("nested"));
                v.track = m_tracks.size() - 1;
                const Json& effects = c.at(m_tracks.back().video ? "effects" : "audioEffects");
                v.fx = effects.isArray() && effects.size() > 0;
                v.changed = c.at("adjusted").isBool();
                v.channels = int(c.at("channels").asNumber(0));
                v.adjusts = c.at("adjustsAs").asBool();
                v.enabled = !c.at("enabled").isBool() || c.at("enabled").asBool();
                v.speed = c.at("speed").asNumber(1.0);
                v.reverse = c.at("reverse").isBool() && c.at("reverse").asBool();
                v.remapped = c.at("timeRemapped").isBool() && c.at("timeRemapped").asBool();
                if (c.at("speedKeys").isArray())
                    for (const Json& k : c.at("speedKeys").asArray()) v.speedKeys.push_back({k.at("at").asNumber(), k.at("speed").asNumber(), k.at("ramp").asBool(false), k.at("bend").asNumber(0)});
                v.group = c.at("group").isNull() ? 0 : idOf(c.at("group"));
                v.link = c.at("link").isNull() ? 0 : idOf(c.at("link"));
                v.label = int(c.at("label").asNumber(0));
                v.soundKind = int(c.at("soundKind").asNumber(-1));
                v.volumeDb = c.at("volumeDb").asNumber(0);
                v.opacity = c.at("opacity").asNumber(1);
                v.fadeIn = c.at("fadeIn").asNumber(0);
                v.fadeOut = c.at("fadeOut").asNumber(0);
                for (const bool out : {false, true})
                    if (const Json& mix = c.at(out ? "transitionOut" : "transitionIn"); mix.isObject())
                        (out ? v.transOut : v.transIn) = ClipView::Mix{mix.at("type").asString(), mix.at("duration").asNumber(0), mix.at("before").asNumber(0)};
                for (const bool picture : {false, true}) {
                    const Json& from = c.at(picture ? "opacityCurve" : "volumeCurve");
                    if (!from.isArray()) continue;
                    for (const Json& k : from.asArray()) {
                        const auto& n = k.asArray();
                        (picture ? v.opacityCurve : v.volumeCurve).push_back({n[0].asNumber(), n[1].asNumber(), int(n[2].asNumber()), float(n[3].asNumber()), float(n[4].asNumber()),
                                                                              float(n[5].asNumber()), float(n[6].asNumber())});
                    }
                }
                m_clips.push_back(v);
            }
        }
    };
    take(tl.at("videoTracks"), true);
    take(tl.at("audioTracks"), false);
    collectTransitions();
    m_media.clear();
    m_bins.clear();
    const Json panel = parse(qd_panel_json(m_project));
    // The bins first (board ProjectList shows them as rows with their items under them).
    for (const Json& it : panel.at("bins").isArray() ? panel.at("bins").asArray() : Json::Array{}) {
        BinView b;
        b.id = idOf(it.at("id"));
        b.name = it.at("name").asString();
        b.parent = idOf(it.at("parent"));
        if (it.at("search").isString()) b.search = it.at("search").asString();
        m_bins.push_back(std::move(b));
    }
    for (const Json& it : panel.at("items").isArray() ? panel.at("items").asArray() : Json::Array{}) {
        if (it.at("kind").isString() && it.at("kind").asString() == "bin") continue;
        MediaView m;
        m.id = idOf(it.at("id"));
        m.name = it.at("name").asString();
        m.path = it.at("path").asString();
        m.duration = it.at("duration").asNumber();
        m.still = it.at("still").asBool();
        m.hasVideo = it.at("hasVideo").asBool() || m.still;
        m.hasAudio = it.at("hasAudio").asBool();
        m.label = int(it.at("label").asInt());
        m.bin = idOf(it.at("bin"));
        m.sub = it.at("subclip").asBool();
        m.held = it.at("held").asBool(false);
        m.in = it.at("in").asNumber(0);
        m.x = float(it.at("x").asNumber(-1));
        m.y = float(it.at("y").asNumber(-1));
        m.fps = it.at("fps").asNumber();
        m.width = int(it.at("width").asInt());
        m.height = int(it.at("height").asInt());
        m.sampleRate = int(it.at("sampleRate").asInt());
        m.videoCodec = it.at("videoCodec").isString() ? it.at("videoCodec").asString() : std::string();
        if (const Json& how = it.at("interpret"); how.isObject()) {  // Interpret Footage
            m.assumedFps = how.at("fps").asNumber(0);
            m.fileFps = how.at("fileFps").asNumber(0);
            m.ignoreAlpha = how.at("ignoreAlpha").asBool();
            m.invertAlpha = how.at("invertAlpha").asBool();
        }
        m.audioCodec = it.at("audioCodec").isString() ? it.at("audioCodec").asString() : std::string();
        const Json& on = it.at("online");
        m.online = on.isNumber() ? on.asNumber() != 0 : on.asBool(true);
        m_media.push_back(m);
    }
    if (m_selectedMedia >= int(m_media.size())) m_selectedMedia = -1;
    for (auto it = m_selected.begin(); it != m_selected.end();)
        it = std::none_of(m_clips.begin(), m_clips.end(), [&](const ClipView& c) { return c.id == *it; }) ? m_selected.erase(it) : std::next(it);
    m_markers.clear();
    const Json mk = parse(qd_markers_json(m_project, m_seq, 0));
    if (mk.isArray())
        for (const auto& m : mk.asArray()) m_markers.push_back(m);
    m_clipInfo = Json();
    if (m_selected.size() >= 1) m_clipInfo = readClipInfo();
    ++m_uiRevision;
    m_renderBar.clear();
    m_renderBarRev = ~0ULL;
    markSync();
    m_throughEdits.clear();
    if (m_clips.size() > 1 && !m_tracks.empty()) {
        std::vector<std::vector<const ClipView*>> perTrack(m_tracks.size());
        for (const auto& c : m_clips)
            if (c.track < m_tracks.size()) perTrack[c.track].push_back(&c);
        for (std::size_t ti = 0; ti < perTrack.size(); ++ti) {
            auto& row = perTrack[ti];
            if (row.size() < 2) continue;
            std::sort(row.begin(), row.end(), [](const ClipView* a, const ClipView* b) { return a->start < b->start; });
            for (std::size_t k = 0; k + 1 < row.size(); ++k)
                if (throughEdit(*row[k], *row[k + 1])) m_throughEdits.emplace_back(ti, row[k + 1]->start);
        }
    }
    m_host.invalidate();
}

// Preferences > Auto Save: every N minutes a dated copy of a changed project in the Auto Save folder, keeping the
// newest "Keep versions"; with "also saves the current project", the project file is saved too.
void Editor::autoSave() {
    const auto now = std::chrono::steady_clock::now();
    if (m_lastAutoSave.time_since_epoch().count() == 0) m_lastAutoSave = now;
    if (!m_project || !m_dirty || m_exporting || !prefBool("Auto Save", "Automatically save projects", true)) return;
    const double minutes = std::max(1.0, std::atof(prefString("Auto Save", "Save every", "10").c_str()));
    if (now - m_lastAutoSave < std::chrono::duration<double>(minutes * 60)) return;
    m_lastAutoSave = now;
    const std::string folder = prefString("Auto Save", "Location",
                                          u8str(u8path(m_host.documentsDir()) / "FilmDraft Pro" / "Auto Save"));
    std::error_code ec;
    std::filesystem::create_directories(u8path(folder), ec);
    const std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", std::localtime(&t));
    const std::string base = m_projectName.empty() ? "Untitled" : m_projectName;
    const std::string path = u8str(u8path(folder) / (base + "-auto-" + stamp + ".fdproj"));
    if (m_seq) qd_project_set_active_sequence(m_project, m_seq);
    if (qd_project_save(m_project, path.c_str(), QD_DOC_MOVIE, 0) != 1) {
        reportWriteFailure(path, "the automatic save copy");
        return;
    }
    // keep the newest versions of this project
    const int keep = std::max(1, std::atoi(prefString("Auto Save", "Keep versions", "20").c_str()));
    std::vector<std::filesystem::path> mine;
    for (const auto& e : std::filesystem::directory_iterator(u8path(folder), ec))
        if (u8str(e.path().filename()).rfind(base + "-auto-", 0) == 0 && e.path().extension() == ".fdproj") mine.push_back(e.path());
    std::sort(mine.begin(), mine.end());
    for (std::size_t i = 0; i + std::size_t(keep) < mine.size(); ++i) std::filesystem::remove(mine[i], ec);
    if (prefBool("Auto Save", "Auto Save also saves the current project", false) && !m_projectPath.empty()) save(false);
}

void Editor::edited() {
    ++m_changes;
    ++m_editStamp;
    m_dirty = true;
    ++m_changesSinceSave;
    m_snapshotDue = std::chrono::steady_clock::now();
    refresh();
    if (m_pb) qd_playback_refresh(m_pb);  // the picture under the playhead may have changed
}

namespace {
// What the opener does with the device when it answers, with the slot's lock held: hand it over, or close it itself
// because the editor has already let go. Returns true when the caller must close the handle it was given.
bool audioDeliverLocked(Editor::AudioSlot& slot, qd_audio_output* out) {
    slot.opening = false;
    if (slot.closed) return true;  // the editor let go while the device was answering: both are the opener's to dispose of
    if (slot.gaveUp) return true;  // too late to be useful; the picture is already playing silently
    slot.out = out;
    return false;
}
}  // namespace

bool audioSlotDeliversAfterTheEditorLetGo(Editor::AudioSlot& slot, qd_audio_output* out) {
    return audioDeliverLocked(slot, out);
}

void Editor::startPlayback() {
    if (m_pb || !m_seq) return;
    m_pb = qd_playback_create(m_project, m_seq, m_quality);
    qd_playback_set_paused_quality(m_pb, m_pausedQuality);
    qd_playback_set_loop(m_pb, shows("Loop", false) ? 1 : 0);
    if (!m_pb) return;
    if (m_effectsMuted) qd_playback_mute_effects(m_pb, 1);
    if (const int floor = floorShown()) qd_playback_transparency_grid(m_pb, floor);
    m_pbFormat = {m_seqW, m_seqH, m_fps};
    openSound();
    qd_playback_seek(m_pb, 0);
    m_position = 0;
}

void Editor::openSound() {
    // The device is opened on its own thread. Opening one can block on hardware - a busy or exclusive-mode device holds
    // it until it answers - and a user's machine with real hardware hung here on every project open, while a runner
    // with no audio device never does. The picture never waits for the sound: playback runs silently until the device
    // answers, and the interface thread is never inside the call.
    auto slot = std::make_shared<AudioSlot>();
    slot->pb = m_pb;
    m_audio = slot;
    m_audioAsked = std::chrono::steady_clock::now();
    m_audioWarned = false;
    qd_playback* pb = m_pb;
    // The chosen default output, by the device id the engine knows it by (the page lists device names).
    // Finding it lists the devices, which can take a second, so the opener does that too.
    const std::string want = m_soundName = prefString("Audio Hardware", "Default output", kWindowsSound);
    std::thread([slot, pb, want] {
        std::string device;
        if (want != kWindowsSound)
            if (const auto j = Json::parse(qd_audio_devices_json()); j && j.value().isArray())
                for (const auto& d : j.value().asArray())
                    if (d.at("name").isString() && d.at("name").asString() == want) {
                        device = d.at("id").isString() ? d.at("id").asString() : std::string();
                        break;
                    }
        qd_audio_output* out = qd_audio_output_open(pb, device.empty() ? nullptr : device.c_str());
        std::lock_guard lk(slot->m);
        if (!audioDeliverLocked(*slot, out)) return;
        // The device first: it is already pulling sound out of the playback, and must have stopped before that goes.
        if (out) qd_audio_output_close(out);
        if (slot->closed && slot->pb) {
            qd_playback_free(slot->pb);
            slot->pb = nullptr;
        }
    }).detach();
}

void Editor::stopPlayback() {
    stopColourWork();
    finishVoice(false);  // the project is going away or changing: the recording stays on disk
    bool openerOwnsPlayback = false;
    if (m_audio) {
        const std::shared_ptr<AudioSlot> slot = m_audio;
        m_audio.reset();
        std::lock_guard lk(slot->m);
        slot->closed = true;
        if (slot->out) {
            qd_audio_output_close(slot->out);
            slot->out = nullptr;
        }
        // Still opening: the opener frees the playback when it answers, so this side must not.
        openerOwnsPlayback = slot->opening;
        if (!openerOwnsPlayback) slot->pb = nullptr;
    }
    closeComparison();
    if (m_pb && !openerOwnsPlayback) qd_playback_free(m_pb);
    m_pb = nullptr;
    m_frameIndex = -2;
    m_framePicture = 0;
    m_onCard = {};
}

void Editor::seek(double t) {
    const double was = m_position;
    m_position = std::clamp(t, 0.0, std::max(m_duration, 0.0));
    if (m_pb) qd_playback_seek(m_pb, m_position);
    gang(true, m_position - was);
    m_host.invalidate();
}

// A drag along a ruler: the playhead goes there, and the sound there is heard for a moment (Play audio while scrubbing).
void Editor::scrubTo(double t, bool program) {
    program ? seek(t) : sourceSeek(t);
    if (qd_playback* pb = program ? m_pb : m_src.pb; pb && prefBool("Audio", "Play audio while scrubbing", true)) qd_playback_scrub(pb, program ? m_position : m_src.position);
}

void Editor::togglePlay() {
    if (m_voice) return finishVoice(true);
    if (m_sourceActive && m_src.pb) {
        if (qd_playback_is_playing(m_src.pb)) qd_playback_pause(m_src.pb);
        else {
            if (m_pb) qd_playback_pause(m_pb);
            qd_playback_play(m_src.pb, 1.0);
        }
        return;
    }
    if (!m_pb || m_exporting) return;
    if (qd_playback_is_playing(m_pb)) qd_playback_pause(m_pb);
    else {
        if (m_src.pb) qd_playback_pause(m_src.pb);
        if (m_position >= m_duration - 1e-3 && prefBool("Timeline", kFromStart, true)) seek(0);
        qd_playback_play(m_pb, 1.0);
    }
}

void Editor::shuttle(double rate) {
    qd_playback* pb = m_sourceActive && m_src.pb ? m_src.pb : m_pb;
    if (!pb || m_exporting) return;
    if (rate == 0) qd_playback_pause(pb);
    else qd_playback_play(pb, rate);
}

void Editor::step(int frames) {
    qd_playback* pb = m_sourceActive && m_src.pb ? m_src.pb : m_pb;
    if (!pb) return;
    qd_playback_step(pb, frames);
    if (prefBool("Audio", "Play audio while scrubbing", true)) qd_playback_scrub(pb, qd_playback_position(pb));
}

void Editor::split() {
    if (!m_project || m_exporting) return;
    bool any = false;
    for (const auto& c : m_clips) {
        if (m_position <= c.start + 1e-6 || m_position >= c.start + c.duration - 1e-6) continue;
        if (!m_selected.empty() && !m_selected.count(c.id)) continue;
        if (m_tracks[c.track].locked) continue;
        if (qd_clip_split(m_project, m_seq, c.id, m_position)) any = true;
    }
    if (any) edited();
}

void Editor::removeSelected(bool ripple) {
    if (m_exporting) return;
    // Ripple Delete with a gap selected closes it, as in Premiere: everything after it on that track moves left.
    if (ripple && m_selected.empty() && m_gap.track) {
        const qd_id track = m_gap.track;
        const double at = m_gap.at;
        m_gap = {};
        if (qd_track_close_gap(m_project, m_seq, track, at) != 1)
            m_host.ask("FilmDraft Pro", "The gap was not closed:\n" + lastError(), 1);
        edited();
        return;
    }
    if (m_selected.empty()) return;
    std::vector<qd_id> ids(m_selected.begin(), m_selected.end());
    const bool ok = ripple ? qd_clips_ripple_delete(m_project, m_seq, ids.data(), int(ids.size())) >= 0
                           : qd_clips_remove(m_project, m_seq, ids.data(), int(ids.size())) == 1;
    if (!ok) m_host.ask("FilmDraft Pro", "The clips were not removed:\n" + lastError(), 1);
    m_selected.clear();
    edited();
}

void Editor::undo(bool redo) {
    if (!m_project || m_exporting) return;
    if ((redo ? qd_redo(m_project) : qd_undo(m_project)) == 1) {
        edited();
        keepFormat();
    }
}

void Editor::importDialog() {
    if (!m_project && !newProject()) return;
    const auto files = m_host.openFiles(
        "Import", {{"All supported media", "*.mp4;*.mov;*.mkv;*.avi;*.mxf;*.webm;*.m4v;*.mts;*.wav;*.mp3;*.aac;*.m4a;*.flac;*.aif;*.aiff;*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.psd;*.exr;*.webp"},
                   {"All files", "*.*"}},
        true);
    checkThenImport(files);
}

void Editor::importFiles(const std::vector<std::string>& paths) {
    if (paths.empty() || m_exporting || !m_project) return;
    std::vector<const char*> ptrs;
    for (const auto& p : paths) ptrs.push_back(p.c_str());
    const Json r = parse(qd_media_import(m_project, ptrs.data(), int(ptrs.size()), 0));
    rememberMedia(paths);
    std::string failed;
    for (const Json& f : r.at("failed").isArray() ? r.at("failed").asArray() : Json::Array{})
    {
        failed += "\n" + f.at("path").asString() + ": " + f.at("reason").asString();
        logEvent("Media not imported", u8str(u8path(f.at("path").asString()).filename()) + " · " + f.at("reason").asString());
    }
    if (!failed.empty()) m_host.ask("Import", "Some files were not imported:" + failed, 1);
    // A picture whose rate is not the sequence's (Events: "Frame rate mismatch").
    if (m_seq)
        for (const auto& p : paths) {
            qd_media_info info{};
            if (qd_media_probe(p.c_str(), &info) == 1 && info.has_video && info.fps > 0 && std::abs(info.fps - m_fps) > 0.01) {
                char msg[160];
                std::snprintf(msg, sizeof msg, " is %.2f fps in a %.2f fps sequence", info.fps, m_fps);
                logEvent("Frame rate mismatch", u8str(u8path(p).filename()) + msg);
            }
        }
    edited();
}

// ---- the isolated media checker (issue #75). The program must never read a file in-process before the worker has
// answered for it, and it must never wait for that answer on the thread that draws the window. So: the worker is
// started once, on a thread; each import is checked file by file on a thread; and the verdicts are collected on the
// interface thread, which imports only what the worker answered for. Until this existed, importFiles below - which is
// now the "already checked" path - ran straight from the interface thread, so a slow or hostile file froze the window
// for as long as the engine's 20 s ceiling.
void Editor::startSandbox() {
    if (m_sandboxState != 0) return;
    m_sandboxState = 3;  // starting
    std::error_code ec;
    const std::string dir = m_host.settingsDir() + "/Sandbox";
    std::filesystem::create_directories(u8path(dir), ec);
    m_sandboxStart = std::thread([this, dir] {
        const int ok = qd_sandbox_start(dir.c_str());
        if (ok != 1) {
            const char* why = qd_last_error();
            std::lock_guard lock(m_sandboxLock);
            m_sandboxWhy = why ? why : "";
        }
        m_sandboxState = ok == 1 ? 1 : 2;
        m_host.post([this] { m_host.invalidate(); });
    });
}

// The checker thread's answer to its own failure: the file it was on is refused with the reason, so the import ends
// with a sentence the interface can show instead of the process ending with nothing.
void Editor::refuseOnCheckerFailure(const std::string& why) {
    std::lock_guard lock(m_sandboxLock);
    SandboxVerdict sv;
    sv.path = m_sandboxCurrent;
    sv.verdict = QD_SANDBOX_CRASHED;
    sv.reason = "the media checker failed: " + why;
    m_sandboxDone.push_back(std::move(sv));
    m_sandboxPending.clear();
}

void Editor::checkThenImport(const std::vector<std::string>& paths) {
    if (paths.empty() || m_exporting || !m_project) return;
    startSandbox();
    // One import at a time, and the interface never waits for it. The join that used to be here ran on the thread that
    // draws the window, so a checker that took a moment froze the program - which is the freeze the owner reported on
    // the Import button and on a double-click in the project panel, both of which come through here before a single
    // file has been imported. A second import while the checker is working is added to what the running thread checks
    // next. Only a scripted run waits, in checkThenImportAndWait below, and a script has no window to keep alive.
    bool start = false;
    {
        std::lock_guard lock(m_sandboxLock);
        m_ingest = ingestWay();
        m_ingestTo = u8str((m_projectPath.empty() ? u8path(m_host.documentsDir()) / "FilmDraft Pro" : u8path(m_projectPath).parent_path()) / "Media");
        m_sandboxPending.insert(m_sandboxPending.end(), paths.begin(), paths.end());
        m_sandboxTotal += paths.size();
        m_sandboxBusy = true;
        if (!m_sandboxRunning.exchange(true)) start = true;
    }
    if (!start) return;
    // The previous thread has finished (m_sandboxRunning was false), so this join returns at once.
    if (m_sandboxThread.joinable()) m_sandboxThread.join();
    m_sandboxThread = std::thread([this] {
        // An exception that leaves this thread ends the whole program: std::terminate, no message, no dump the user
        // can find. Pressing Import would sometimes close the program outright, and this is the only thread the import
        // starts. Whatever goes wrong in the checker becomes a refused file with its own words, which the interface
        // already shows and logs, and the drain is still posted so the window settles instead of staying busy.
        try {
        if (m_sandboxStart.joinable()) m_sandboxStart.join();
        for (;;) {
            std::string p;
            {
                std::lock_guard lock(m_sandboxLock);
                if (m_sandboxPending.empty()) break;
                p = m_sandboxPending.front();
                m_sandboxPending.erase(m_sandboxPending.begin());
                m_sandboxCurrent = p;
            }
            qd_sandbox_frame f{};
            const int v = qd_sandbox_first_frame(p.c_str(), &f);
            SandboxVerdict sv;
            sv.path = p;
            sv.verdict = v;
            sv.reason = f.reason ? f.reason : "";
            int way = 0;
            std::string to;
            {
                std::lock_guard lock(m_sandboxLock);
                way = m_onlyLookAt.contains(p) ? 0 : m_ingest, to = m_ingestTo;
            }
            if (way && (v == QD_SANDBOX_OK || v == QD_SANDBOX_UNSUPPORTED || v == QD_SANDBOX_UNAVAILABLE)) {
                std::string why;
                sv.path = ingested(p, way, to, why);
                if (!why.empty()) sv.path = p, sv.verdict = QD_SANDBOX_REJECTED, sv.reason = why;
            }
            {
                std::lock_guard lock(m_sandboxLock);
                m_sandboxDone.push_back(std::move(sv));
            }
            ++m_sandboxFinished;
            m_host.post([this] { drainSandbox(); });
        }
        } catch (const std::exception& e) {
            refuseOnCheckerFailure(e.what());
        } catch (...) {
            refuseOnCheckerFailure("an exception with no message");
        }
        m_sandboxBusy = false;
        m_sandboxRunning = false;
        m_host.post([this] { drainSandbox(); });
    });
}

void Editor::checkThenImportAndWait(const std::vector<std::string>& paths) {
    checkThenImport(paths);
    // checkThenImport's worker joins the start thread before it asks the worker about any file, so joining the worker
    // is the whole wait: every verdict is in m_sandboxDone by the time it returns. Draining here applies them on this
    // thread instead of waiting for a window to paint.
    if (m_sandboxThread.joinable()) m_sandboxThread.join();
    drainSandbox();
}

void Editor::drainSandbox() {
    std::vector<SandboxVerdict> done;
    {
        std::lock_guard lock(m_sandboxLock);
        done.swap(m_sandboxDone);
    }
    if (done.empty()) {
        m_host.invalidate();
        return;
    }
    std::vector<std::string> accepted;
    std::vector<std::string> looked;  // shown in the Source monitor, not brought in
    std::string refused, stopped;  // turned away with a reason; and those that stopped the checker, which is a warning
    for (const auto& d : done) {
        // Unsupported means the worker read the file safely and cannot decode it yet; the import decides what to do
        // with a kind it does not know, as it always has. Unavailable means there is no worker on this platform or it
        // failed verification: the file is imported in-process as before, and the log says so once.
        if (d.verdict == QD_SANDBOX_OK || d.verdict == QD_SANDBOX_UNSUPPORTED) {
            accepted.push_back(d.path);
        } else if (d.verdict == QD_SANDBOX_UNAVAILABLE) {
            {
                std::lock_guard lock(m_sandboxLock);
                if (m_sandboxState == 2 && m_sandboxWhy.empty()) m_sandboxWhy = d.reason;
            }
            accepted.push_back(d.path);
        } else {
            (d.verdict == QD_SANDBOX_CRASHED ? stopped : refused) += "\n" + u8str(u8path(d.path).filename()) + ": " + d.reason;
            logEvent("Media not imported", u8str(u8path(d.path).filename()) + " · " + d.reason);
        }
    }
    {
        std::lock_guard lock(m_sandboxLock);
        if (m_sandboxState == 2 && !m_sandboxWhy.empty() && !m_sandboxLogged) {
            m_sandboxLogged = true;
            logEvent("Isolated media checker",
                     "not available on this computer, so files are read in-process: " + m_sandboxWhy);
        }
    }
    {
        const std::lock_guard lock(m_sandboxLock);
        std::erase_if(accepted, [&](const std::string& p) { return m_onlyLookAt.contains(p) && (looked.push_back(p), true); });
        for (const auto& d : done) m_onlyLookAt.erase(d.path);
    }
    if (!looked.empty()) {
        MediaView m;
        m.path = looked.back(), m.name = u8str(u8path(m.path).filename());
        openInSource(m);
    }
    if (!accepted.empty()) {
        const std::size_t before = m_media.size();
        importFiles(accepted);
        std::vector<int> droppedItems;
        for (const std::string& p : accepted) {
            int found = -1;
            for (std::size_t k = before; k < m_media.size(); ++k)
                if (m_media[k].path == p) { found = int(k); break; }
            if (found < 0)
                for (std::size_t k = 0; k < m_media.size(); ++k)
                    if (m_media[k].path == p) { found = int(k); break; }
            if (found >= 0 && std::find(droppedItems.begin(), droppedItems.end(), found) == droppedItems.end())
                droppedItems.push_back(found);
        }
        if (m_sandboxSelectFirst) {
            m_sandboxSelectFirst = false;
            if (!droppedItems.empty()) m_selectedMedia = droppedItems.front();
            else if (m_media.size() > before) m_selectedMedia = int(before);
        }
        if (m_pendingDrop && !droppedItems.empty()) {
            PendingDrop pd = *m_pendingDrop;
            if (pd.where == PendingDrop::Where::Source) {
                openInSource(droppedItems.front());
                m_pendingDrop.reset();  // open the first file only
            } else if (pd.where == PendingDrop::Where::Timeline) {
                const double stillLen = std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
                double span = 0;
                for (int idx : droppedItems)
                    if (idx >= 0 && idx < int(m_media.size()))
                        span += m_media[std::size_t(idx)].duration > 0 ? m_media[std::size_t(idx)].duration : stillLen;
                if (!m_seq) {
                    createSequenceForMedia(droppedItems);
                    pd.at = span;
                    pd.video = pd.audio = 0;
                    pd.newTrack = 0;
                } else {
                    Drop d;
                    d.at = pd.at;
                    d.video = pd.video;
                    d.audio = pd.audio;
                    d.newTrack = pd.newTrack;
                    placeMediaOnTimeline(droppedItems, d, pd.insert);
                    pd.at += span;
                    pd.newTrack = 0;
                }
                if (m_sandboxBusy) m_pendingDrop = pd;
                else m_pendingDrop.reset();
            } else if (pd.bin != 0) {
                std::vector<qd_id> ids;
                for (int idx : droppedItems)
                    if (idx >= 0 && idx < int(m_media.size())) ids.push_back(m_media[std::size_t(idx)].id);
                if (!ids.empty() && qd_panel_move(m_project, ids.data(), int(ids.size()), pd.bin) == 1) edited();
                if (!m_sandboxBusy) m_pendingDrop.reset();
            } else if (!m_sandboxBusy) {
                m_pendingDrop.reset();
            }
        }
    } else if (!m_sandboxBusy) {
        m_pendingDrop.reset();
    }
    if (!refused.empty()) m_host.ask("Import", "Some files were not imported:" + refused, 1);
    if (!stopped.empty())
        m_host.ask("Import", "Some files were not imported: they made the isolated media checker stop. They may be "
                             "damaged or crafted to attack the program." + stopped, 1);
    m_host.invalidate();
}

void Editor::dropFiles(const std::vector<std::string>& paths, float x, float y) {
    if (paths.empty()) return;
    if (!m_project && !newProject()) return;
    const auto hitRect = [](const Rect& r, float px, float py) {
        return r.w > 0 && r.h > 0 && px >= r.x && py >= r.y && px < r.right() && py < r.bottom();
    };
    const std::size_t before = m_media.size();
    PendingDrop pd;
    pd.paths = paths;
    if (hitRect(m_tlDropArea, x, y)) {
        pd.where = PendingDrop::Where::Timeline;
        m_focus = "timeline";
        if (m_seq && hitRect(m_tlArea, x, y)) {
            if (const auto d = timelineDropFor(true, true, 1.0, Mouse{x, y, 0})) {
                pd.at = d->at;
                pd.video = d->video;
                pd.audio = d->audio;
                pd.newTrack = d->newTrack;
            }
        }
    } else if (hitRect(m_srcDropArea, x, y)) {
        pd.where = PendingDrop::Where::Source;
        m_focus = "source";
    } else {
        pd.where = PendingDrop::Where::Project;
        m_focus = "project";
        const float px = m_rtl ? m_w - x : x;
        for (const auto& place : m_binPlaces)
            if (hitRect(place.second, px, y)) { pd.bin = place.first; break; }
    }
    m_pendingDrop = std::move(pd);
    // The files are checked first, so the selection and drop action run when they arrive rather than here.
    m_sandboxSelectFirst = true;
    m_sandboxSelectFrom = before;
    checkThenImport(paths);
}

void Editor::askThumb(const MediaView& m) {
    {
        std::lock_guard lock(m_thumbMutex);
        Thumb& t = m_thumbs[m.path];
        if (t.asked || !m.hasVideo) return;
        t.asked = true;
    }
    const std::string path = m.path;
    const double at = std::min(1.0, m.duration / 2);
    m_background.run([this, path, at] {  // decoding never runs on the interface thread
        int w = 0, h = 0;
        std::vector<std::uint8_t> px;
        qd_media_info info{};
        const double seconds = qd_media_probe(path.c_str(), &info) ? info.duration : 0;
        if (qd_media_thumbnail(path.c_str(), at, 320, 180, nullptr, 0, &w, &h) == 1) {
            const int allocW = w, allocH = h;
            px.resize(std::size_t(allocW) * std::size_t(allocH) * 4);
            // The second call reports the size it actually wrote. If that is not the size the buffer was made for, the
            // buffer no longer matches the picture and a paint would read past its end - so it is dropped instead.
            if (qd_media_thumbnail(path.c_str(), at, 320, 180, px.data(), allocW * 4, &w, &h) != 1 || w != allocW || h != allocH)
                px.clear();
        }
        {
            std::lock_guard lock(m_thumbMutex);
            Thumb& t = m_thumbs[path];
            t.px = std::move(px);
            t.w = w;
            t.h = h;
            t.seconds = seconds;
            t.stamp = ++m_thumbStamp;
        }
        m_host.post([this] { m_host.invalidate(); });
    });
}

// ---------------------------------------------------------------- Source monitor: the clip in a project of its own
void Editor::takeDown(SourceMonitor&& s) {
    if (!s.pb && !s.project) return;
    std::erase_if(m_takenDown, [](const auto& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    m_takenDown.push_back(std::async(std::launch::async, [pb = s.pb, project = s.project] {
        if (pb) qd_playback_free(pb);  // waits for the frame it is in the middle of
        if (project) qd_project_free(project);
    }));
}

void Editor::closeSource() {
    if (const auto opening = std::move(m_opening)) {  // one on its way is not wanted any more
        m_takenDown.push_back(std::async(std::launch::async, [opening] {
            opening->thread.join();
            if (opening->made.pb) qd_playback_free(opening->made.pb);
            if (opening->made.project) qd_project_free(opening->made.project);
        }));
    }
    takeDown(std::move(m_src));
    m_src = SourceMonitor{};
}

void Editor::openInSource(int index) {
    if (index < 0 || index >= int(m_media.size())) return;
    openInSource(m_media[std::size_t(index)]);
}

void Editor::openInSource(const MediaView& of) {
    const MediaView m = of;  // closing may move what it stands in
    closeSource();
    m_src.path = m.path;
    m_src.name = m.name;
    m_sourceActive = true;
    if (!m.online) {
        // Board States: the Source monitor shows Media Offline, the file's name and where it was, and Link Media…
        m_src.offline = true;
        m_host.invalidate();
        return;
    }
    m_opening = std::make_shared<SourceOpening>();
    m_opening->made = m_src;
    m_opening->thread = std::thread([o = m_opening.get(), m, quality = m_sourceQuality, loop = shows("Loop", false)] {
        SourceMonitor& s = o->made;
        qd_media_info info{};
        if (!qd_media_probe(m.path.c_str(), &info)) {
            o->error = qd_last_error();
            o->done = true;
            return;
        }
        s.duration = m.sub ? m.duration : info.duration > 0 ? info.duration : 5.0;
        s.base = m.sub ? m.in : 0;
        s.held = m.sub && m.held;
        if (m.assumedFps > 0) s.duration = m.duration;  // Interpret Footage: as the project reads it
        s.fps = m.assumedFps > 0 ? m.assumedFps : info.fps > 0 ? info.fps : 25;
        s.hasVideo = info.has_video != 0;
        s.hasAudio = info.has_audio != 0;
        if (info.width > 0 && info.height > 0) s.wide = info.width, s.high = info.height;
        // Its own little project: the file alone on V1 / A1, played by its own playback (with its sound).
        s.project = qd_project_new("Source");
        s.seq = qd_sequence_add(s.project, "Source", s.wide, s.high, int(std::lround(s.fps * 1000)), 1000);
        if (m.assumedFps > 0 || m.ignoreAlpha || m.invertAlpha) {
            const auto [num, den] = rateOf(m.assumedFps);
            qd_media_interpret(s.project, m.path.c_str(), m.assumedFps > 0 ? num : 0, den, m.ignoreAlpha, m.invertAlpha);
        }
        const qd_id v = qd_track_add(s.project, s.seq, QD_TRACK_VIDEO), a = qd_track_add(s.project, s.seq, QD_TRACK_AUDIO);
        qd_id ids[4];
        qd_clip_add_media_linked(s.project, s.seq, s.hasVideo ? v : 0, s.hasAudio ? a : 0, m.path.c_str(), 0, s.base, s.duration, ids, 4);
        s.pb = qd_playback_create(s.project, s.seq, quality);
        if (s.pb) {
            qd_playback_set_loop(s.pb, loop ? 1 : 0);
            qd_playback_seek(s.pb, 0);
        }
        o->done = true;
    });
    // Opening a clip belongs in the Source monitor, so that is where the program shows it: the panel becomes the visible
    // tab of whatever stack holds it, and if the workspace has no Source panel at all it is docked beside the Program
    // monitor - never left to dock into whichever stack is largest, which is the timeline's, where a clip has no place.
    workspaceCall("workspace.open", "\"panel\":\"source\",\"near\":\"program\"");
    workspaceCall("workspace.activate", "\"panel\":\"source\"");
    m_focus = "source";
    m_host.invalidate();
}

void Editor::sourceOpened(bool wait) {
    if (!m_opening || (!wait && !m_opening->done)) return;
    const auto o = std::move(m_opening);
    o->thread.join();
    if (!o->error.empty()) {
        m_src = SourceMonitor{};
        m_host.invalidate();
        m_host.ask("Source", "The file cannot be read:\n" + o->error, 1);
        return;
    }
    // In and out points put on it while it opened are kept.
    o->made.in = m_src.in, o->made.out = m_src.out;
    m_src = std::move(o->made);
    m_host.invalidate();
}

void Editor::sourceSeek(double t) {
    const double was = m_src.position;
    m_src.position = std::clamp(t, 0.0, std::max(0.0, m_src.duration));
    if (m_src.pb) qd_playback_seek(m_src.pb, m_src.position);
    gang(false, m_src.position - was);
    m_host.invalidate();
}

// Where the Source clip's picture, or its sound, goes: to the track it was dragged beside, or the first targeted one.
std::size_t Editor::patchTrack(bool video) const {
    std::size_t first = m_tracks.size();
    for (std::size_t i = 0; i < m_tracks.size(); ++i) {
        const TrackView& t = m_tracks[i];
        if (t.video != video) continue;
        if (t.id == m_patchTo[video ? 0 : 1]) return i;
        if (t.target && first == m_tracks.size()) first = i;
    }
    return first;
}

// A file that was only looked at is a part of the project from the moment it is used.
void Editor::sourceIntoProject() {
    if (!m_src.path.empty() && !m_src.offline && std::ranges::none_of(m_media, [this](const MediaView& m) { return m.path == m_src.path; })) importFiles({m_src.path});
}

void Editor::edit(bool insert) {
    if (!m_project || m_src.path.empty() || m_opening || m_exporting) return;
    sourceIntoProject();
    qd_id v = 0, a = 0;
    if (const std::size_t t = patchTrack(true); t < m_tracks.size()) v = m_tracks[t].id;
    if (const std::size_t t = patchTrack(false); t < m_tracks.size()) a = m_tracks[t].id;
    if (!m_patch[0]) v = 0;
    if (!m_patch[1]) a = 0;
    const double in = m_src.in >= 0 ? m_src.in : 0, out = m_src.out > in ? m_src.out : m_src.duration;
    if (v && a && m_src.hasVideo && m_src.hasAudio && std::ranges::any_of(m_src.split, [](double t) { return t >= 0; })) return editSplit(insert, v, a, in, out);
    qd_id ids[8];
    const int n = insert ? qd_edit_insert(m_project, m_seq, m_src.path.c_str(), m_src.base + in, m_src.base + out, m_position, m_src.hasVideo ? v : 0,
                                          m_src.hasAudio ? a : 0, ids, 8)
                         : qd_edit_overwrite(m_project, m_seq, m_src.path.c_str(), m_src.base + in, m_src.base + out, m_position, m_src.hasVideo ? v : 0,
                                             m_src.hasAudio ? a : 0, ids, 8);
    if (n < 0) m_host.ask(insert ? "Insert" : "Overwrite", "The clip was not placed:\n" + lastError(), 1);
    else {
        if (m_src.held) qd_clips_keep_within(m_project, m_seq, ids, n, m_src.base, m_src.base + m_src.duration);
        m_position += out - in;  // the playhead goes to the end of the edit (Premiere)
        if (prefBool("Timeline", kFocusEdits, false)) m_focus = "timeline", m_sourceActive = false;
    }
    edited();
}

void Editor::liftExtract(bool extract) {
    if (!m_project || m_in < 0 || m_out <= m_in) return;
    std::vector<qd_id> tracks;
    for (const auto& t : m_tracks)
        if (t.target) tracks.push_back(t.id);
    if (tracks.empty())
        for (const auto& t : m_tracks) tracks.push_back(t.id);
    const int r = extract ? qd_edit_extract(m_project, m_seq, m_in, m_out, tracks.data(), int(tracks.size()))
                          : qd_edit_lift(m_project, m_seq, m_in, m_out, tracks.data(), int(tracks.size()));
    if (r < 0) m_host.ask(extract ? "Extract" : "Lift", lastError(), 1);
    edited();
}

void Editor::markIn(bool program, bool out) {
    if (program) {
        // The frame that is shown is the last one inside; m_out is where it ends.
        (out ? m_out : m_in) = out ? std::min((std::floor(m_position * m_fps + 1e-3) + 1) / std::max(1.0, m_fps), std::max(m_position, m_duration)) : m_position;
        if (m_in >= 0 && m_out >= 0 && m_out <= m_in) (out ? m_in : m_out) = -1;  // the other one is of an older range
        if (m_pb) qd_playback_set_range(m_pb, m_in, m_out);
    } else {
        const double rate = m_src.fps > 0 ? m_src.fps : m_fps;
        (out ? m_src.out : m_src.in) = out ? std::min((std::floor(m_src.position * rate + 1e-3) + 1) / std::max(1.0, rate), std::max(m_src.position, m_src.duration)) : m_src.position;
        if (m_src.in >= 0 && m_src.out >= 0 && m_src.out <= m_src.in) (out ? m_src.in : m_src.out) = -1;
        m_src.split[out ? 1 : 0] = m_src.split[out ? 3 : 2] = -1;  // one point for both again
    }
    m_host.invalidate();
}

void Editor::addMarker() {
    if (!m_project) return;
    const std::string j = "{\"time\":" + std::to_string(m_position) + ",\"color\":\"green\",\"type\":\"comment\"}";
    const qd_id id = qd_marker_add(m_project, m_seq, 0, j.c_str());
    if (!id) return;
    m_selectedMarker = std::to_string(id);
    edited();
}

// Sequence > Render In to Out and Render Selection: qd_render_previews blocks until every frame is stored, so it
// runs on a worker with the same progress report the export uses; the interface stays live and the render bar fills
// in as it goes.
void Editor::renderPreviews(double from, double to, bool redOnly) {
    if (m_rendering || !m_project || to <= from) return;
    if (m_pb) qd_playback_pause(m_pb);
    m_rendering = true;
    m_renderProgress = 0.f;
    beginWork("Rendering", timelineName(), true);
    m_work.frames = std::llround((to - from) * m_fps);
    if (m_renderThread.joinable()) m_renderThread.join();
    m_renderThread = std::thread([this, from, to, redOnly] {
        struct Ctx { Editor* e; };
        Ctx ctx{this};
        (void)qd_render_previews(m_project, m_seq, from, to, redOnly ? 1 : 0,
                                 [](double p, void* user) {
                                     auto* e = static_cast<Ctx*>(user)->e;
                                     e->m_host.post([e, p] {
                                         e->m_renderProgress = float(p);
                                         e->sendCancel();
                                         e->m_host.invalidate();
                                     });
                                 },
                                 &ctx);
        m_host.post([this, from] {
            // A host that runs the post inline would be joining this very thread: only join from another one.
            if (m_renderThread.joinable() && m_renderThread.get_id() != std::this_thread::get_id())
                m_renderThread.join();
            m_rendering = false;
            m_renderProgress = 1.f;
            const bool whole = endWork() == WorkEnd::Finished;  // what was rendered before a cancel stays and plays, as green on the ruler
            m_host.invalidate();
            if (whole && prefBool("General", "Render audio when rendering video", false)) renderAudio();
            else if (whole && m_pb && prefBool("Timeline", kPlayRendered, false)) {
                seek(from);
                qd_playback_play(m_pb, 1.0);
            }
        });
    });
}

// Sequence > Delete Render Files In to Out: the stored frames over In to Out, gone. The render bar on the ruler is
// what shows them, so it is repainted.
void Editor::deleteRenderFilesInToOut() {
    if (!m_project || m_in < 0 || m_out <= m_in) return;
    const int removed = qd_render_cache_delete(m_project, m_seq, m_in, m_out);
    if (removed > 0) m_host.invalidate();
}

// Edit > Duplicate: a copy of each selected clip, directly after it on its own track, with the same source range.
void Editor::duplicateSelected() {
    if (!m_project) return;
    std::set<qd_id> made;
    const std::vector<ClipView> clips = m_clips;  // adding changes m_clips
    for (const auto& c : clips) {
        if (!m_selected.count(c.id) || c.track >= m_tracks.size() || c.kind != "media" || c.media.empty()) continue;
        const qd_id id = qd_clip_add_media(m_project, m_seq, m_tracks[c.track].id, c.media.c_str(),
                                           c.start + c.duration, c.sourceIn, c.duration);
        if (id) made.insert(id);
    }
    if (made.empty()) return;
    m_selected = made;  // the copies are what a second Duplicate would copy
    edited();
}

// Clip > Extend Selected Edit to Playhead: the out edge of each selected clip, out to the playhead. A clip that
// already reaches past it is left alone, so the command never shortens anything.
void Editor::extendEditToPlayhead() {
    if (!m_project) return;
    bool any = false;
    for (const auto& c : m_clips) {
        if (!m_selected.count(c.id)) continue;
        if (m_position <= c.start + c.duration + 1e-9) continue;
        if (qd_clip_trim(m_project, m_seq, c.id, c.start, m_position - c.start) == 1) any = true;
    }
    if (any) edited();
}

bool Editor::anySelectedOnTrack(bool video) const {
    for (const auto& c : m_clips)
        if (m_selected.count(c.id) && c.track < m_tracks.size() && m_tracks[c.track].video == video) return true;
    return false;
}

// A marker over the selection, In to Out on the sequence (Premiere's Mark Selection): it keeps its range through
// an edit before it, where a point marker at the same place would not.
void Editor::markSelection() {
    if (!m_project || m_in < 0 || m_out <= m_in) return;
    const std::string j = "{\"time\":" + std::to_string(m_in) + ",\"duration\":" + std::to_string(m_out - m_in) +
                          ",\"color\":\"green\",\"type\":\"comment\"}";
    const qd_id id = qd_marker_add(m_project, m_seq, 0, j.c_str());
    if (!id) return;
    m_selectedMarker = std::to_string(id);
    edited();
}

int Editor::selectedMarkerRow() const {
    if (m_selectedMarker.empty()) return -1;
    for (std::size_t i = 0; i < m_markers.size(); ++i)
        if (m_markers[i].at("id").asString() == m_selectedMarker) return int(i);
    return -1;
}

void Editor::clearSelectedMarker() {
    const int row = selectedMarkerRow();
    if (!m_project || row < 0) return;
    qd_marker_remove(m_project, m_seq, 0, idOf(m_markers[std::size_t(row)].at("id")));
    m_selectedMarker.clear();
    edited();
}

// The comment, in the text dialog the graphics layers already use. Everything else about the marker is carried over
// unchanged, so editing the words cannot move the marker or change its colour.
void Editor::editSelectedMarker() {
    const int row = selectedMarkerRow();
    if (!m_project || row < 0) return;
    const Json mk = m_markers[std::size_t(row)];
    const std::string comment = mk.at("comment").isString() ? mk.at("comment").asString() : "";
    askText("Edit Marker", comment, [this, mk](const std::string& t) {
        const std::string j = "{\"id\":\"" + mk.at("id").asString() + "\",\"time\":" +
                              std::to_string(mk.at("time").asNumber()) +
                              ",\"duration\":" + std::to_string(mk.at("duration").asNumber()) +
                              ",\"color\":\"" + mk.at("color").asString() + "\",\"type\":\"" +
                              (mk.at("type").isString() ? mk.at("type").asString() : "comment") +
                              "\",\"comment\":" + Json(t).dump() + "}";
        if (qd_marker_update(m_project, m_seq, 0, j.c_str()) == 1) edited();
    });
}

double Editor::fitPxPerSec() const {
    if (m_tlArea.w <= 0 || m_duration <= 0) return 16;
    return std::max(0.5, double(m_tlArea.w - 40) / m_duration);
}

void Editor::zoomToSequence() {
    if (m_tlArea.w <= 0) return;
    viewTo(fitPxPerSec(), 0);
}

void Editor::setZoomPercent(double percent) {
    if (percent <= 0) {  // Fit
        zoomToSequence();
        return;
    }
    // The playhead stays where it is on screen: zooming about the left edge would throw away the place the owner was
    // working at, which is the same defect as a control that answers only where you are not looking.
    zoomAbout(fitPxPerSec() * percent / 100.0, zoomAnchor());
}

void Editor::exportMedia() {
    if (m_exporting || !m_project) return;
    if (m_duration <= 0) {
        m_host.ask("Export", "The sequence is empty: place a clip on the timeline first.", 1);
        return;
    }
    const std::string path = m_host.saveFile("Export Media", {{"H.264 (MP4)", "*.mp4"}}, "mp4", m_projectName);
    if (path.empty()) return;
    if (m_pb) qd_playback_pause(m_pb);
    m_exporting = true;
    m_exportProgress = 0;
    beginWork("Exporting", u8str(u8path(path).filename()));
    if (m_exportThread.joinable()) m_exportThread.join();
    m_exportThread = std::thread([this, path] {
        struct Ctx { Editor* e; };
        Ctx ctx{this};
        const int ok = qd_export(m_project, m_seq, path.c_str(), 18,
                                 [](double p, void* user) {
                                     auto* e = static_cast<Ctx*>(user)->e;
                                     e->m_host.post([e, p] { e->m_exportProgress = p; e->sendCancel(); e->m_host.invalidate(); });
                                 },
                                 &ctx);
        const std::string err = ok == 1 ? std::string() : lastError();
        m_host.post([this, path, err] {
            if (m_exportThread.joinable()) m_exportThread.join();
            m_exporting = false;
            m_host.invalidate();
            const WorkEnd end = endWork();
            if (end == WorkEnd::Quitting || (end == WorkEnd::Cancelled && !err.empty())) return;
            logEvent(err.empty() ? "Export finished" : "Export failed", err.empty() ? u8str(u8path(path).filename()) : err);
            if (!err.empty()) m_host.ask("Export", "The export failed:\n" + err, 1);
            else if (m_host.ask("Export", "Exported:\n" + path + "\n\nShow it in its folder?", 2) == 0) m_host.reveal(path);
        });
    });
}

// ---------------------------------------------------------------- commands (menu rows by label)
namespace {
// Window menu rows -> panel ids of the engine's workspace.
const std::map<std::string, std::string, std::less<>> kPanelOf{
    {"Audio Clip Effect Editor", "audio_clip_effect_editor"}, {"Audio Track Effect Editor", "audio_track_effect_editor"},
    {"Audio Clip Mixer", "audio_clip_mixer"}, {"Audio Track Mixer", "audio_mixer"},
    {"Effect Controls", "effect_controls"}, {"Effects", "effects"}, {"Essential Graphics", "essential_graphics"},
    {"Essential Sound", "essential_sound"}, {"Events", "events"}, {"History", "history"}, {"Info", "info"},
    {"Draft Color", "lumetri_color"}, {"Color Controls", "color_controls"}, {"Clip Grid", "clip_grid"}, {"Draft Scopes", "scopes"}, {"Markers", "markers"}, {"Media Browser", "media_browser"},
    {"Sequence Index", "sequence_index"}, {"Metadata", "metadata"}, {"Program Monitor", "program"}, {"Properties", "properties"}, {"Audio Meters", "audio_meters"}, {"Export Queue", "export_queue"}, {"Progress", "progress"}, {"Search", "search"}, {"Project", "project"},
    {"Reference Monitor", "reference_monitor"}, {"Source Monitor", "source"}, {"Text", "text"}, {"Timecode", "timecode"},
    {"Spectral Repair", "spectral"}, {"Timelines", "timeline"}, {"Tools", "tools"}};
}  // namespace

namespace {
// Why a command the menus show cannot run. Two tables, because the two answers are different work:
//   notPossible - the engine has no way to do it at all (no C API call exists for it)
//   notWired    - the engine can do it and the program does not call it yet (the call is named)
// A command in neither table is disabled by the state of the project (nothing selected, nothing to undo); the state
// is answered below. Every disabled row carries one of the three, which the test
// filmdraft2027_every_disabled_command_says_why enforces.
const std::map<std::string, std::string, std::less<>>& notPossible() {
    static const std::map<std::string, std::string, std::less<>> t{
        {"Capture", "capturing from a device is not in the engine yet"},
        {"Capture…", "capturing from a device is not in the engine yet"},
        {"Batch Capture…", "capturing from a device is not in the engine yet"},
        {"Find Faces", "face detection is not in the engine yet"},
    };
    return t;
}

const std::string* lookUp(const std::map<std::string, std::string, std::less<>>& m, const std::string& k) {
    const auto it = m.find(k);
    return it == m.end() ? nullptr : &it->second;
}
}  // namespace

std::string Editor::disabledReason(const std::string& cmd) const {
    if (enabled(cmd)) return {};
    if (std::string r = viewDisabledReason(cmd); !r.empty()) return r;
    if (const std::string* r = lookUp(notPossible(), cmd)) return *r;
    if (cmd == "Delete this Workspace") return "this one comes with the program; only workspaces you saved can be deleted";
    // Disabled by the state of the project: say which state.
    if (!m_project) return "open or make a project first";
    if (m_exporting) return "wait for the export to finish";
    if (cmd == "Revert") return m_projectPath.empty() ? "this project has not been saved yet" : "there are no unsaved changes";
    if (cmd == "Undo") return "nothing to undo";
    if (cmd == "Redo") return "nothing to redo";
    if (cmd == "Trim Edit" || cmd == "Multi-Camera View") return "open a sequence first";
    if (cmd.rfind("Select Camera ", 0) == 0) return "turn on Multi-Camera View first";
    if (cmd == "Media…") return m_duration > 0 ? "wait for the export to finish" : "open a sequence with something in it first";
    if (cmd == "Select All") return "there is nothing in the timeline";
    if (cmd == "Link Media…") return "every clip's media is online";
    if (cmd == "Speed/Duration…")
        return m_selected.empty() ? "select a clip first" : "a generator has no media speed to change";
    if (cmd == "Create Proxies…") return "there is no video media to make proxies for";
    if (cmd == "export-frame" || cmd == "Export Frame") return "open a sequence first";
    if (cmd == "Insert" || cmd == "Overwrite") return "open something in the Source Monitor first";
    if (cmd == "Add Edit" || cmd == "Add Edit to All Tracks") return "there is nothing in the timeline";
    if (cmd == "Lift" || cmd == "Extract") return "set In and Out points first";
    if (cmd == "Go to Next Marker" || cmd == "Go to Previous Marker" || cmd == "Clear Markers") return "there are no markers";
    if (cmd == "Mark Selection") return "set In and Out points first";
    if (cmd == "Clear Selected Marker" || cmd == "Edit Marker…")
        return m_markers.empty() ? "there are no markers" : "select a marker in the Markers panel first";
    if (cmd == "Match Frame") return "there is nothing in the timeline";
    if (cmd == "From Source Monitor" || cmd == "From Source Monitor, Match Frame")
        return "select one clip and open its media in the Source Monitor first";
    if (cmd == "From Bin") return "select one Project item first";
    if (cmd == "layer:text" || cmd == "layer:caption" || cmd.starts_with("newlayer:")) return "open a sequence first";
    if (cmd == "Ripple Delete") return "select a clip, or click an empty stretch of a track to select the gap";
    if (cmd == "Clear" || cmd == "Deselect All" || cmd == "Nest…" || cmd == "Cut" || cmd == "Rename…")
        return "select a clip first";
    if (cmd == "Audio Gain…") return "select a clip first";
    if (cmd == "Enable" || cmd == "Duplicate") return "select a clip first";
    if (cmd == "Add Tracks…") return "open a sequence first";
    if (cmd == "Make Subsequence") return m_seq == 0 ? "open a sequence first" : "mark an in and an out first";
    if (cmd == "Copy") return "select a clip first";
    if (cmd == "Paste" || cmd == "Paste Insert") return m_seq == 0 ? "open a sequence first" : "copy or cut a clip first";
    if (cmd == "Unlink") return m_selected.empty() ? "select a clip first" : "it is linked to nothing: select what to link it with too";
    if (cmd == "Group") return "select two or more clips first";
    if (cmd == "Ungroup") return "select a clip that is in a group first";
    if (cmd == "Delete Tracks…") return "open a sequence first";
    if (cmd == "Create Multi-Camera Source Sequence…") return "select two or more clips first";
    if (cmd == "Normalize Mix Track…") return "select a clip on an audio track first";
    if (cmd == "Measure Loudness…") return "open a sequence with clips first";
    if (cmd == "Fill Gaps with Room Tone") return "select a clip on an audio track that has gaps between its clips first";
    if (cmd == "Auto Ducking…" || cmd == "Remix Properties…") return "select a clip on an audio track first";
    if (cmd == "Revert Remix") return "select a remixed clip first";
    if (cmd == "Remix Tool" || cmd == "Soft Audio Cuts" || cmd == "Automation Follows Clips") return "open a sequence first";
    if (cmd == "Paste Attributes…")
        return !m_attrClip.filled ? "copy a clip first"
             : m_attrClip.sequence != m_seq ? "copy a clip in this sequence first"
             : m_selected.empty() ? "select a clip first" : "";
    if (cmd == "Remove Attributes…") return "select a clip first";
    if (cmd == "Delete Render Files In to Out" || cmd == "Render In to Out") return "set In and Out points first";
    if (cmd == "Render Selection") return "select a clip first";
    if (cmd == "Extend Selected Edit to Playhead") return "select a clip that ends before the playhead";
    if (cmd == "Apply Video Transition") return "select a video clip first";
    if (cmd == "Apply Audio Transition") return "select an audio clip first";
    if (cmd == "Apply Default Transitions to Selection") return "select a clip first";
    if (cmd == "Reverse Match Frame") return "open a clip in the Source Monitor first";
    return {};  // nothing known: the test fails on this rather than the row staying silent
}

bool Editor::enabled(const std::string& cmd) const {
    if (const auto known = viewEnabled(cmd)) return *known;
    const bool p = m_project != nullptr, idle = !m_exporting;
    static const std::set<std::string, std::less<>> always{"Open Project…", "Project…", "Exit", "About FilmDraft Pro…",
                                                           "Maximize Frame", "Copy System Info"};
    if (always.count(cmd) || cmd == "Sequence…" || cmd.rfind("prefs:", 0) == 0 || cmd.rfind("open:", 0) == 0 || cmd.rfind("theme:", 0) == 0 || cmd.rfind("workspace:", 0) == 0 ||
        cmd.rfind("quality:", 0) == 0 || cmd.rfind("paused:", 0) == 0 || cmd.rfind("label:", 0) == 0)
        return true;
    if (kPanelOf.count(cmd)) return true;
    if (cmd == "Reset to Saved Layout" || cmd == "Save Changes to this Workspace" || cmd == "Save as New Workspace…" || cmd == "Lock Workspace") return true;
    if (cmd == "Delete this Workspace") {
        const auto own = ownWorkspaces();
        return std::find(own.begin(), own.end(), m_workspaceName) != own.end();
    }
    if (!p) return false;
    if (cmd == "Save" || cmd == "Save As…" || cmd == "Save a Copy…" || cmd == "Import…" || cmd == "Close Project") return idle;
    if (cmd == "Revert") return idle && !m_projectPath.empty() && m_dirty;
    if (cmd == "layer:text" || cmd == "layer:caption" || cmd.starts_with("newlayer:")) return m_seq != 0;
    if (cmd == "Keyboard Shortcuts…" || cmd == "Keyboard Shortcuts" || cmd == "Command Palette…") return true;
    if (cmd == "account:sign-in" || cmd == "account:sign-out") return true;
    if (cmd == "Trim Edit" || cmd == "Multi-Camera View" || cmd == "Safe Margins") return m_seq != 0;
    if (cmd.rfind("Select Camera ", 0) == 0) return m_multicam.on;
    if (cmd == "Media…") return idle && m_duration > 0;
    if (cmd == "Undo" || cmd == "Redo") return idle;
    if (cmd == "Ripple Delete") return idle && (!m_selected.empty() || m_gap.track != 0);
    if (cmd == "Select Label Group") return !m_selected.empty();
    if (cmd == "Clear" && pickedTransition()) return idle;
    if (cmd == "Unlink") return idle && (anyLinked() || m_selected.size() >= 2);
    if (cmd == "Clear" || cmd == "Deselect All" || cmd == "Nest…" || cmd == "Cut" || cmd == "Rename…")
        return idle && !m_selected.empty();
    if (cmd == "Select All") return !m_clips.empty();
    if (cmd == "Audio Gain…") return idle && !m_selected.empty();
    if (cmd == "Enable" || cmd == "Duplicate") return idle && (!m_selected.empty() || (cmd == "Duplicate" && m_pickedSequence && projectChosen()));
    if (cmd == "Add Tracks…") return idle && m_seq != 0;
    if (cmd == "Make Subsequence") return idle && m_seq != 0 && m_in >= 0 && m_out > m_in;
    if (cmd == "Copy") return idle && (!m_selected.empty() || pickedTransition());
    if (cmd == "Paste" && m_focus == "effect_controls" && !m_keyCopies.empty()) return idle && m_effectClip != 0;
    if (cmd == "Paste" && !m_mixKept.type.empty() && m_clipboard.empty()) return idle && m_seq != 0;
    if (cmd == "Paste" || cmd == "Paste Insert") return idle && m_seq != 0 && !m_clipboard.empty();
    if (cmd == "Group") return idle && m_selected.size() >= 2;
    if (cmd == "Ungroup")
        return idle && std::any_of(m_clips.begin(), m_clips.end(), [this](const ClipView& c) { return c.group && m_selected.count(c.id); });
    if (cmd == "Delete Tracks…") return idle && m_seq != 0;
    if (cmd == "Selection Follows Playhead" || cmd == "Show Through Edits") return true;
    if (cmd == "Create Multi-Camera Source Sequence…") return idle && m_selected.size() >= 2;
    if (cmd == "Measure Loudness…") return idle && m_seq != 0 && !m_clips.empty();
    if (cmd == "Fill Gaps with Room Tone")
        return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && c.kind == "media" && !m_tracks[c.track].video && !m_tracks[c.track].locked && !soundGaps(c.track).empty(); });
    if (cmd == "Normalize Mix Track…") return idle && !m_selected.empty() && trackOfClip(*m_selected.begin()) != 0;
    if (cmd == "Remix Tool" || cmd == "Soft Audio Cuts" || cmd == "Automation Follows Clips") return idle && m_seq != 0;
    if (cmd == "Remix Properties…" || cmd == "Revert Remix")
        return idle && std::ranges::any_of(m_clips, [&](const ClipView& c) { return m_selected.count(c.id) && canRemix(c) && (cmd != "Revert Remix" || !c.pieces.empty()); });
    if (cmd == "Auto Ducking…") return idle && !m_selected.empty() && trackOfClip(*m_selected.begin()) != 0;
    if (cmd == "Paste Attributes…")
        return idle && !m_selected.empty() && m_attrClip.filled && m_attrClip.sequence == m_seq;
    if (cmd == "Remove Attributes…") return idle && !m_selected.empty();
    if (cmd == "Delete Render Files In to Out" || cmd == "Render In to Out")
        return idle && !m_rendering && m_in >= 0 && m_out > m_in;
    if (cmd == "Render Selection") return idle && !m_rendering && !m_selected.empty();
    if (cmd == "Extend Selected Edit to Playhead") {
        return idle && std::any_of(m_clips.begin(), m_clips.end(), [this](const ClipView& c) {
                   return m_selected.count(c.id) && m_position > c.start + c.duration + 1e-9;
               });
    }
    if (cmd == "Apply Video Transition") return idle && anySelectedOnTrack(true);
    if (cmd == "Apply Audio Transition") return idle && anySelectedOnTrack(false);
    if (cmd == "Apply Default Transitions to Selection") return idle && !m_selected.empty();
    if (cmd == "Reverse Match Frame") return idle && !m_src.path.empty();
    if (cmd == "From Source Monitor" || cmd == "From Source Monitor, Match Frame") return idle && oneTake() && !m_src.path.empty();
    if (cmd == "From Bin") return idle && oneTake() && m_selectedMedia >= 0 && std::size_t(m_selectedMedia) < m_media.size();
    if (cmd == "Link Media…") return std::any_of(m_media.begin(), m_media.end(), [](const MediaView& m) { return !m.online; });
    if (cmd == "Speed/Duration…")  // the engine times media, linked and nested clips (not generators)
        return idle && std::any_of(m_clips.begin(), m_clips.end(), [this](const ClipView& c) { return m_selected.count(c.id) && c.kind != "generator"; });
    if (cmd == "Create Proxies…") return std::any_of(m_media.begin(), m_media.end(), [](const MediaView& m) { return m.hasVideo && !m.still; });
    if (cmd == "export-frame" || cmd == "Export Frame") return m_seq != 0;
    if (cmd == "Insert" || cmd == "Overwrite") return idle && !m_src.path.empty();
    if (cmd == "Add Edit" || cmd == "Add Edit to All Tracks") return idle && !m_clips.empty();
    if (cmd == "Lift" || cmd == "Extract") return idle && m_in >= 0 && m_out > m_in;
    if (cmd == "Zoom In" || cmd == "Zoom Out" || cmd == "Snap in Timeline" || cmd == "Linked Selection" ||
        cmd == "High Quality Playback")
        return true;
    if (cmd == "Mark In" || cmd == "Mark Out" || cmd == "Add Marker" || cmd == "Go to In" || cmd == "Go to Out" ||
        cmd == "Clear In" || cmd == "Clear Out" || cmd == "Clear In and Out" || cmd == "Mark Clip")
        return true;
    if (cmd == "Go to Next Marker" || cmd == "Go to Previous Marker" || cmd == "Clear Markers") return !m_markers.empty();
    if (cmd == "Mark Selection") return idle && m_in >= 0 && m_out > m_in;
    if (cmd == "Clear Selected Marker" || cmd == "Edit Marker…") return idle && selectedMarkerRow() >= 0;
    if (cmd == "Match Frame") return !m_clips.empty();
    if (cmd == "Delete Render Files") return true;
    return false;
}

bool Editor::checked(const std::string& cmd) const {
    if (cmd == "Snap in Timeline") return m_snap;
    if (cmd == "Adjustment Layer") return itemChecked(cmd);
    if (cmd == "Global FX Mute") return m_effectsMuted;
    if (cmd == "Mute Monitors") return m_quiet;
    if (cmd == "Comparison View" || cmd == "compare") return m_compare.on;
    if (cmd.starts_with("more:")) return moreChecked(cmd);
    if (cmd.starts_with("opt:")) return option(cmd.substr(4));
    if (cmd == "Loop") return shows("Loop", false);
    if (cmd == "Multi-Camera Record On/Off") return m_multicam.record;
    if (cmd == "Toggle Audio During Scrubbing") return prefBool("Audio", "Play audio while scrubbing", true);
    if (cmd == "Transparency Grid" || cmd == "Show Audio Time Units") return shows(cmd.c_str(), false);
    if (cmd == "Toggle Proxies") return m_proxiesOn;
    if (cmd == "Safe Margins") return safeMargins();
    if (cmd == "Ripple Sequence Markers") return shows("Ripple Sequence Markers", false);
    if (cmd == "Toggle Full Screen") return m_fullScreen;
    if (cmd == "Show Rulers") return rulersShown();
    if (cmd == "Show Guides") return guidesShown();
    if (cmd == "Lock Guides") return guidesLocked();
    if (cmd == "Snap in Program Monitor" || cmd == "Workspaces Bar") return shows(cmd.c_str());
    if (cmd == "Selection Follows Playhead") return shows("Selection Follows Playhead", false);
    if (cmd == "Show Through Edits") return shows("Show Through Edits");
    if (cmd == "Lock Workspace") return workspaceLocked();
    if (cmd == "High Quality Playback") return m_quality > 0.75f;
    if (cmd == "Multi-Camera View") return m_multicam.on;
    if (cmd.rfind("Select Camera ", 0) == 0) return activeAngle() + 1 == std::atoi(cmd.c_str() + 14);
    if (cmd == "Linked Selection") return m_linked;
    if (cmd == "Soft Audio Cuts" || cmd == "Automation Follows Clips") return m_project && m_seq && qd_sequence_sound_habit(m_project, m_seq, cmd[0] == 'A', -1, 0) == 1;
    if (cmd.rfind("theme:", 0) == 0) return cmd.substr(6) == m_theme;
    if (cmd.rfind("workspace:", 0) == 0) return cmd.substr(10) == m_workspaceName;
    if (cmd.rfind("quality:", 0) == 0) return std::fabs(std::stof(cmd.substr(8)) - m_quality) < 1e-3;
    if (cmd.rfind("paused:", 0) == 0) return std::fabs(std::stof(cmd.substr(7)) - m_pausedQuality) < 1e-3;
    if (auto it = kPanelOf.find(cmd); it != kPanelOf.end() && floats(it->second)) return true;
    if (auto it = kPanelOf.find(cmd); it != kPanelOf.end()) {
        // In the workspace: in one of the layout's stacks.
        std::function<bool(const Json&)> has = [&](const Json& n) {
            if (n.at("stack").isArray())
                for (const auto& p : n.at("stack").asArray())
                    if (p.asString() == it->second) return true;
            if (n.at("children").isArray())
                for (const auto& c : n.at("children").asArray())
                    if (has(c)) return true;
            return false;
        };
        return has(m_workspace.at("layout"));
    }
    return false;
}

bool Editor::openPanelById(const std::string& id) {
    for (const auto& [label, panel] : kPanelOf)
        if (panel == id) {
            command(label);
            return true;
        }
    return false;
}

void Editor::command(const std::string& cmd) {
    if (cmd.empty()) return;
    endWords();
    const Step oneStep(*this);
    if (viewCommand(cmd)) return;
    if (cmd.rfind("open:", 0) == 0) { openProject(cmd.substr(5)); return; }
    if (cmd.rfind("theme:", 0) == 0) { setTheme(cmd.substr(6)); return; }
    if (cmd.rfind("workspace:", 0) == 0) { switchWorkspace(cmd.substr(10)); return; }
    if (cmd == "Reset to Saved Layout") { resetWorkspace(); return; }
    if (cmd == "Save Changes to this Workspace") { keepWorkspace(); return; }
    if (cmd == "Save as New Workspace…") {
        askText("New Workspace", m_workspaceName + " 2", [this](const std::string& t) { keepWorkspaceAs(t); });
        return;
    }
    if (cmd == "Delete this Workspace") {
        if (m_host.ask("Delete Workspace", "Delete the workspace \"" + m_workspaceName + "\"?", 2) == 0) deleteWorkspace(m_workspaceName);
        return;
    }
    if (cmd == "Lock Workspace") {
        m_prefs[prefKey("Workspace", "Locked")] = !workspaceLocked();
        savePrefs();
        m_host.invalidate();
        return;
    }
    if (cmd == "Keyboard Shortcuts…" || cmd == "Keyboard Shortcuts") { openShortcuts(); return; }
    if (cmd == "Command Palette…") { openPalette(); return; }
    if (cmd == "Trim Edit") { toggleTrimMode(); return; }
    if (cmd == "Multi-Camera View") { m_multicam.on = !m_multicam.on; m_multicam.renderedAt = -1; m_host.invalidate(); return; }
    if (cmd.rfind("Select Camera ", 0) == 0) { switchCamera(std::atoi(cmd.c_str() + 14) - 1); return; }
    if (cmd == "account:sign-out") { signOut(); return; }
    if (cmd == "account:sign-in") {  // a development build shows the release build's screen on demand
        m_requireSignIn = true;
        updateGate();
        return;
    }
    if (cmd.starts_with("newlayer:")) return addLayer(cmd.substr(9));
    if (cmd == "layer:text" || cmd == "layer:caption") {
        // A new text layer opens in the Title tool straight away (board TitleEdit): the tool is where its words,
        // its box and its handles are. A caption has no such board, so it asks for its words in place.
        if (cmd == "layer:text") {
            // A title is the board's lower third (plate, amber bar, role and name), so the door makes that graphic
            // and opens it in the Title tool, where its words, its box and its handles are.
            if (const qd_id clip = addTitleGraphic("Title", "")) openTitleTool(clip);
            return;
        }
        askText("New Caption", "", [this](const std::string& t) {
            if (!t.empty()) addTextLayer(t, true);
        });
        return;
    }
    if (cmd.rfind("paused:", 0) == 0) {
        m_pausedQuality = std::stof(cmd.substr(7));
        if (m_pb) qd_playback_set_paused_quality(m_pb, m_pausedQuality);
        m_host.invalidate();
        return;
    }
    if (cmd.rfind("quality:", 0) == 0) {
        // The still picture takes it as well: a choice made while nothing plays has to be seen. Paused Resolution, in the
        // monitor's menu, sets the still one apart from it afterwards.
        m_quality = m_pausedQuality = std::stof(cmd.substr(8));
        if (m_pb) {
            qd_playback_set_quality(m_pb, m_quality);
            qd_playback_set_paused_quality(m_pb, m_pausedQuality);
        }
        m_host.invalidate();
        return;
    }
    if (cmd.rfind("label:", 0) == 0) {
        const int label = std::stoi(cmd.substr(6));
        if (m_focus == "timeline" && !m_selected.empty()) {
            const std::vector<qd_id> ids(m_selected.begin(), m_selected.end());
            if (qd_clips_set_label(m_project, m_seq, ids.data(), int(ids.size()), label) == 1) edited();
        } else if (m_selectedMedia >= 0) {
            const qd_id id = m_media[std::size_t(m_selectedMedia)].id;
            qd_panel_set_label(m_project, &id, 1, label);
            edited();
        }
        return;
    }
    if (auto it = kPanelOf.find(cmd); it != kPanelOf.end() && floats(it->second)) {
        m_focus = it->second;
        m_host.raisePanel(it->second);
        return;
    }
    if (auto it = kPanelOf.find(cmd); it != kPanelOf.end()) {
        // A panel that is open behind another tab comes to the front; only one that is in front already closes.
        const auto group = std::find_if(m_groups.begin(), m_groups.end(), [&](const Group& g) {
            return std::find(g.panels.begin(), g.panels.end(), it->second) != g.panels.end();
        });
        // In the layout and in no group yet: nothing was painted since the layout changed, so nobody has seen it either.
        const bool behind = group == m_groups.end() ? !floats(it->second) : group->panels[std::size_t(std::clamp(group->active, 0, int(group->panels.size()) - 1))] != it->second;
        if (checked(cmd) && behind) workspaceCall("workspace.activate", "\"panel\":\"" + it->second + "\"");
        else if (checked(cmd)) workspaceCall("workspace.close", "\"panel\":\"" + it->second + "\"");
        else {
            // Where a panel goes when the board does not draw it: the monitors open beside the Program monitor, the
            // panels of the right column beside Properties. The board's own placement still wins when it has one.
            static const std::map<std::string, std::string, std::less<>> kPanelNear{
                {"source", "program"},        {"reference_monitor", "program"}, {"effect_controls", "source"},
                {"audio_clip_mixer", "source"}, {"metadata", "source"},         {"timeline", "program"},
                {"essential_graphics", "properties"}, {"lumetri_color", "properties"}, {"scopes", "properties"},
                {"spectral", "source"}, {"essential_sound", "properties"}, {"audio_mixer", "source"}, {"events", "project"},
                {"export_queue", "properties"}, {"search", "properties"}, {"progress", "project"}, {"audio_clip_effect_editor", "source"}, {"audio_track_effect_editor", "source"}};
            const auto near = kPanelNear.find(it->second);
            workspaceCall("workspace.open", "\"panel\":\"" + it->second +
                                                 (near == kPanelNear.end() ? "" : "\",\"near\":\"" + near->second) + "\"");
        }
        saveWorkspace();
        m_host.invalidate();
        return;
    }
    if (cmd == "Project…") { openDialog("new-project"); return; }
    if (cmd == "Sequence…") { openDialog("new-sequence"); return; }
    if (cmd.rfind("prefs:", 0) == 0) { openDialog("preferences"); m_dialog->page = cmd.substr(6); return; }
    if (cmd == "Open Project…") {
        if (prefString("General", "When opening a project", "") == "Show Home") m_home = true, m_host.invalidate();
        else openDialog();
        return;
    }
    if (cmd == "Close Project") {
        if (canClose()) {
            closeSource();
            stopPlayback();
            if (m_project) qd_project_free(m_project);
            m_project = nullptr;
            m_attrClip = AttrClipboard{};  // attributes of a closed project are not pasted into the next one
            m_dirty = false;
            m_home = true;
            m_host.invalidate();
        }
        return;
    }
    if (cmd == "Save") { save(false); return; }
    if (cmd == "Save As…") { save(true); return; }
    if (cmd == "Save a Copy…") {
        const std::string path = m_host.saveFile("Save a Copy", {kProjectTypes.front()}, "fdproj", m_projectName + " copy");
        if (!path.empty() && m_seq) qd_project_set_active_sequence(m_project, m_seq);
        if (!path.empty() && qd_project_save(m_project, path.c_str(), QD_DOC_MOVIE, 0) != 1)
            m_host.ask("Save a Copy", "The copy was not saved:\n" + lastError(), 1);
        return;
    }
    if (cmd == "Revert") {
        if (m_host.ask("Revert", "Discard the changes since the last save?", 2) == 0) {
            m_dirty = false;
            openProject(m_projectPath);
        }
        return;
    }
    if (cmd == "Import…") { importDialog(); return; }
    if (cmd == "Media…") { m_mode = "export"; m_host.invalidate(); return; }
    if (cmd == "Exit") { m_host.quit(); return; }
    if (cmd == "Undo") { undo(false); return; }
    if (cmd == "Redo") { undo(true); return; }
    if (cmd == "Clear" && (removeRepair() || removeTransition())) return;
    if (cmd == "Clear" && (m_focus == "timeline" || m_focus == "effect_controls") && !m_chosenKeys.empty() && deleteKeyframe()) return;
    if (cmd == "Clear") { if (!deleteSpeedKey() && !deletePoints()) removeSelected(false); return; }
    if (cmd == "Ripple Delete") { removeSelected(true); return; }
    if (m_focus == "effect_controls" && m_effectClip) {  // the keyframes that are chosen there
        if (cmd == "Select All" && !m_keySpots.empty()) return chooseAllKeys();
        if ((cmd == "Copy" || cmd == "Cut") && !m_chosenKeys.empty()) {
            copyKeys();
            if (cmd == "Cut") (void)deleteKeyframe();
            return;
        }
        if (cmd == "Paste" && !m_keyCopies.empty())
            if (const auto c = std::ranges::find(m_clips, m_effectClip, &ClipView::id); c != m_clips.end()) return pasteKeys(c->id, std::clamp(m_position - c->start, 0.0, c->duration));
    }
    if (cmd == "Select All") { for (const auto& c : m_clips) m_selected.insert(c.id); refresh(); return; }
    if (cmd == "Deselect All") { m_selected.clear(); refresh(); return; }
    if (cmd == "Unlink") {  // one command both ways: what is linked comes apart, what is not is joined
        const std::vector<qd_id> ids(m_selected.begin(), m_selected.end());
        const bool apart = anyLinked();
        if ((apart ? qd_clips_unlink : qd_clips_link)(m_project, m_seq, ids.data(), int(ids.size())) == 1) edited();
        else m_host.ask(apart ? "Unlink" : "Link", lastError(), 1);
        return;
    }
    if (cmd == "Copy" && m_selected.empty() && copyTransition()) return;
    if (cmd == "Copy") { m_mixKept = {}; m_keyCopies.clear(); copyAttributes(); copyClips(); return; }
    if (cmd == "Cut") { copyAttributes(); cutClips(); return; }
    if (cmd == "Paste") { if (!pasteTransition()) pasteClips(false); return; }
    if (cmd == "Paste Insert") { pasteClips(true); return; }
    if (cmd == "Group") { groupSelected(true); return; }
    if (cmd == "Ungroup") { groupSelected(false); return; }
    if (cmd == "Delete Tracks…") { askDeleteTracks(); return; }
    if (cmd == "Selection Follows Playhead" || cmd == "Show Through Edits") {
        const bool follow = cmd == "Selection Follows Playhead";
        m_prefs[prefKey("Timeline view", cmd)] = !shows(follow ? "Selection Follows Playhead" : "Show Through Edits", !follow);
        savePrefs();
        if (follow) followPlayhead();
        m_host.invalidate();
        return;
    }
    if (cmd == "Rename…") {
        const qd_id id = m_selected.empty() ? 0 : *m_selected.begin();
        for (const auto& c : m_clips)
            if (c.id == id)
                askText("Rename Clip", c.name, [this, id](const std::string& t) {
                    if (qd_clip_rename(m_project, m_seq, id, t.c_str()) == 1) edited();
                });
        return;
    }
    if (cmd == "Create Multi-Camera Source Sequence…") { openClipDialog("multicam"); return; }
    if (cmd == "Normalize Mix Track…") { openClipDialog("normalize-track"); return; }
    if (cmd == "Fill Gaps with Room Tone") { fillRoomTone(); return; }
    if (cmd == "Measure Loudness…") { measureSound(std::ranges::any_of(m_selected, [this](qd_id c) { return trackOfClip(c) != 0; }) ? 0 : 2); return; }
    if (cmd == "Remix Tool") { m_tool = "remix"; m_host.invalidate(); return; }
    if (cmd == "Remix Properties…" || cmd == "Revert Remix") {
        {
            const Step one(*this);
            for (const ClipView& c : m_clips) {
                if (!m_selected.count(c.id) || !canRemix(c)) continue;
                if (cmd == "Revert Remix") {
                    if (!c.pieces.empty()) qd_clip_remix_revert(m_project, m_seq, c.id);
                } else if (c.soundKind != 1 && c.soundKind != 3) qd_clip_set_sound_kind(m_project, m_seq, c.id, 1);  // music, which has a Duration to set
            }
        }
        edited();
        if (cmd == "Revert Remix") return;
        m_soundFolded.erase("Duration");
        m_soundSeek = "Duration";
        return command("Essential Sound");
    }
    if (cmd == "Auto Ducking…") { openClipDialog("auto-duck"); return; }
    if (cmd == "Paste Attributes…") { openClipDialog("paste-attrs"); return; }
    if (cmd == "Nest…") { openClipDialog("nest"); return; }
    if (cmd == "Remove Attributes…") { openClipDialog("remove-attrs"); return; }
    if (cmd == "Link Media…") { openLinkMedia(); return; }
    if (cmd == "From Source Monitor" || cmd == "From Source Monitor, Match Frame" || cmd == "From Bin") { replaceSelected(cmd); return; }
    if (cmd == "Speed/Duration…") { openClipDialog("speed"); return; }
    if (cmd == "Audio Gain…") { openClipDialog("gain"); return; }
    if (cmd == "Create Proxies…") { openClipDialog("proxies"); return; }
    if (cmd == "export-frame" || cmd == "Export Frame") { openClipDialog("export-frame"); return; }
    if (cmd == "Insert") { edit(true); return; }
    if (cmd == "Overwrite") { edit(false); return; }
    if (cmd == "Add Edit") { split(); return; }
    if (cmd == "Add Edit to All Tracks") {
        const auto keep = m_selected;
        m_selected.clear();
        split();
        m_selected = keep;
        return;
    }
    if (cmd == "Lift") { liftExtract(false); return; }
    if (cmd == "Extract") { liftExtract(true); return; }
    // The zoom ladder: "zoom:set:<percent>", 0 for Fit. One command so the menu, a shortcut and a test all take the
    // same path, and so the ladder cannot drift from what the chip says it is showing.
    if (cmd.rfind("zoom:set:", 0) == 0) {
        setZoomPercent(std::atof(cmd.c_str() + 9));
        return;
    }
    if (cmd == "Zoom In") { zoomAbout(zoomGoal() * 1.5, zoomAnchor()); return; }
    if (cmd == "Zoom Out") { zoomAbout(zoomGoal() / 1.5, zoomAnchor()); return; }
    if (cmd == "Select Label Group") {  // everything drawn in the chosen clips' colours
        std::set<std::uint32_t> of;
        for (const auto& c : m_clips)
            if (m_selected.count(c.id)) of.insert(clipLabel(c).rgba);
        for (const auto& c : m_clips)
            if (c.track < m_tracks.size() && !m_tracks[c.track].locked && of.count(clipLabel(c).rgba)) m_selected.insert(c.id);
        refresh();
        return;
    }
    if (cmd == "Safe Margins") {
        m_prefs[prefKey("Monitor", "Safe Margins")] = !safeMargins();
        savePrefs();
        m_host.invalidate();
        return;
    }
    if (cmd == "Snap in Timeline") { m_snap = !m_snap; m_host.invalidate(); return; }
    if (cmd == "Soft Audio Cuts" || cmd == "Automation Follows Clips") {
        (void)qd_sequence_sound_habit(m_project, m_seq, cmd[0] == 'A', checked(cmd) ? 0 : 1, 0);
        return edited();
    }
    if (cmd == "Linked Selection") { m_linked = !m_linked; if (m_project) qd_set_linked_selection(m_project, m_linked); m_host.invalidate(); return; }
    if (cmd == "Mark In") { markIn(!m_sourceActive, false); return; }
    if (cmd == "Mark Out") { markIn(!m_sourceActive, true); return; }
    if (cmd == "Mark Clip") {
        for (const auto& c : m_clips)
            if (m_position >= c.start && m_position < c.start + c.duration) { m_in = c.start; m_out = c.start + c.duration; }
        if (m_pb) qd_playback_set_range(m_pb, m_in, m_out);
        m_host.invalidate();
        return;
    }
    if (cmd == "Go to In") { if (m_sourceActive) sourceSeek(std::max(0.0, m_src.in)); else seek(std::max(0.0, m_in)); return; }
    if (cmd == "Go to Out") { if (m_sourceActive) sourceSeek(m_src.out > 0 ? m_src.out - 1 / std::max(1.0, m_src.fps > 0 ? m_src.fps : m_fps) : m_src.duration); else seek(m_out > 0 ? m_out - 1 / std::max(1.0, m_fps) : m_duration); return; }
    if (cmd == "Clear In") { if (m_sourceActive) m_src.in = -1; else m_in = -1; if (m_pb) qd_playback_set_range(m_pb, m_in, m_out); m_host.invalidate(); return; }
    if (cmd == "Clear Out") { if (m_sourceActive) m_src.out = -1; else m_out = -1; if (m_pb) qd_playback_set_range(m_pb, m_in, m_out); m_host.invalidate(); return; }
    if (cmd == "Clear In and Out") {
        if (m_sourceActive) { m_src.in = m_src.out = -1; std::ranges::fill(m_src.split, -1.0); }
        else m_in = m_out = -1;
        if (m_pb) qd_playback_set_range(m_pb, -1, -1);
        m_host.invalidate();
        return;
    }
    if (cmd == "Add Marker") { addMarker(); return; }
    if (cmd == "Mark Selection") { markSelection(); return; }
    if (cmd == "Clear Selected Marker") { clearSelectedMarker(); return; }
    if (cmd == "Edit Marker…") { editSelectedMarker(); return; }
    if (cmd == "Go to Next Marker" || cmd == "Go to Previous Marker") {
        const bool next = cmd == "Go to Next Marker";
        double best = next ? 1e18 : -1;
        for (const auto& m : m_markers) {
            const double t = m.at("time").asNumber();
            if (next && t > m_position + 1e-6 && t < best) best = t;
            if (!next && t < m_position - 1e-6 && t > best) best = t;
        }
        if (best >= 0 && best < 1e17) seek(best);
        return;
    }
    if (cmd == "Clear Markers") {
        for (const auto& m : m_markers) qd_marker_remove(m_project, m_seq, 0, idOf(m.at("id")));
        edited();
        return;
    }
    if (cmd == "High Quality Playback") {  // Premiere's: the frame as it will be exported, or half of it while scrubbing
        m_quality = m_quality > 0.75f ? 0.5f : 1.0f;
        if (m_pb) qd_playback_set_quality(m_pb, m_quality);
        m_host.invalidate();
        return;
    }
    if (cmd == "Make Subsequence") { makeSubsequence(); return; }
    if (cmd == "Add Tracks…") { askAddTracks(); return; }
    if (cmd == "Duplicate" && !(m_pickedSequence && projectChosen())) { duplicateSelected(); return; }
    if (cmd == "Delete Render Files In to Out") { deleteRenderFilesInToOut(); return; }
    if (cmd == "Render In to Out") { renderPreviews(m_in, m_out); return; }
    if (cmd == "Render Selection") {
        double from = -1, to = -1;
        for (const auto& c : m_clips)
            if (m_selected.count(c.id)) {
                if (from < 0 || c.start < from) from = c.start;
                if (to < 0 || c.start + c.duration > to) to = c.start + c.duration;
            }
        renderPreviews(from, to);
        return;
    }
    if (cmd == "Extend Selected Edit to Playhead") { extendEditToPlayhead(); return; }
    if (cmd == "Apply Video Transition") { applyTransition(true); return; }
    if (cmd == "Apply Audio Transition") { applyTransition(false); return; }
    if (cmd == "Apply Default Transitions to Selection") { applyTransition(true); applyTransition(false); return; }
    if (cmd == "Enable") {  // Clip > Enable: off when every selected clip is on, on when any of them is off
        if (m_selected.empty()) return;
        bool all = true;
        for (const auto& c : m_clips)
            if (m_selected.count(c.id) && !c.enabled) all = false;
        for (const auto& c : m_clips)
            if (m_selected.count(c.id)) qd_clip_set_enabled(m_project, m_seq, c.id, all ? 0 : 1);
        edited();
        return;
    }
    if (cmd == "Reverse Match Frame") {  // the Source monitor's frame, back where the sequence uses it
        if (m_src.path.empty()) return;
        const Json found = parse(qd_reverse_match_frame_json(m_project, m_seq, m_src.path.c_str(), m_src.base + m_src.position));
        double best = -1;
        for (const auto& m : found.isArray() ? found.asArray() : Json::Array{}) {
            const double t = m.at("time").asNumber();
            if (best < 0 || std::fabs(t - m_position) < std::fabs(best - m_position)) best = t;
        }
        if (best < 0) { m_host.ask("Reverse Match Frame", "That frame is not used in this sequence.", 1); return; }
        seek(best);
        return;
    }
    if (cmd == "Match Frame") {
        const Json mf = parse(qd_match_frame_json(m_project, m_seq, m_position));
        if (mf.isObject() && mf.contains("path")) {
            for (std::size_t i = 0; i < m_media.size(); ++i)
                if (m_media[i].path == mf.at("path").asString()) {
                    openInSource(int(i));
                    sourceSeek(mf.at("sourceTime").asNumber());
                }
        }
        return;
    }
    if (cmd == "Delete Render Files") { qd_render_cache_clear(); m_host.invalidate(); return; }
    if (cmd == "Maximize Frame") {
        for (const auto& g : m_groups)
            if (std::find(g.panels.begin(), g.panels.end(), m_focus) != g.panels.end())
                m_maximized = m_maximized == g.stack ? std::string() : g.stack;
        m_host.invalidate();
        return;
    }
    if (cmd == "About FilmDraft Pro…") { m_host.about(); return; }
    // Panel ≡ menu and tab rows
    if (cmd == "Undock Panel") {
        if (!undock(m_focus)) say(shownText("The last panel stays in the window"));
        return;
    }
    if (cmd == "Dock Panel") { dockPanel(m_focus); return; }
    if (cmd == "Close Panel" && floats(m_focus)) {
        dropFloating(std::string(m_focus));
        m_host.invalidate();
        return;
    }
    if (cmd == "Close Panel") {
        workspaceCall("workspace.close", "\"panel\":\"" + m_focus + "\"");
        saveWorkspace();
        m_host.invalidate();
        return;
    }
    if (cmd == "Close Other Panels in Group") {
        for (const auto& g : m_groups)
            if (std::find(g.panels.begin(), g.panels.end(), m_focus) != g.panels.end())
                for (const auto& p : std::vector<std::string>(g.panels))
                    if (p != m_focus) workspaceCall("workspace.close", "\"panel\":\"" + p + "\"");
        saveWorkspace();
        m_host.invalidate();
        return;
    }
    if (cmd == "Maximize Panel") { command("Maximize Frame"); return; }
    if (cmd == "Thumbnails") { m_listView = m_freeView = false; m_host.invalidate(); return; }
    if (cmd == "List") { m_listView = true; m_freeView = false; m_host.invalidate(); return; }
}

// ---------------------------------------------------------------- input
void Editor::mouseDown(float x, float y, int button, bool dbl, unsigned mods) {
    m_mouse = {x, y, mods};
    m_keyed.clear();
    quietTip();
    if (!m_surface.empty() && m_dialog) return;  // a dialog of the program's window is waiting
    if (m_drag && m_drag->inHand) {  // this press puts down the control that is in hand, and does nothing else
        m_drag->stays = false;
        mouseUp(x, y, button);
        return;
    }
    // The handler is copied before it runs: a menu or dialog it opens repaints, which rebuilds the hit list.
    std::function<void(const Mouse&)> fn;
    bool mirrored = false;
    for (auto it = m_hits.rbegin(); it != m_hits.rend() && !fn; ++it) {
        if (!under(*it, x, y)) continue;
        mirrored = it->mirrored;
        if (button == 1) {
            if (it->right) fn = it->right;
            continue;  // a right click goes to whatever under it has a menu
        }
        if (dbl && it->dbl) fn = it->dbl;
        else if (it->down) fn = it->down;
        if (fn && m_writing && it->id != "pgm:words" && !it->id.starts_with("gl:") && !m_dialog) endWords();
        // Only what answers is pressed, and only when it is a control: a container is a place to work in.
        if (fn) m_pressed = it->container ? std::string() : it->id;
    }
    const std::string editing = m_editId;
    // The press is drawn before the handler runs, so the control goes down while the button is held even when the
    // handler does nothing visible until release.
    if (!m_pressed.empty()) m_host.invalidate();
    if (fn) {
        const bool was = std::exchange(m_handlesMirrored, mirrored);
        fn(mouseIn(mirrored));
        m_handlesMirrored = was;
    }
    // A click anywhere but the field being typed in ends the typing.
    if (!editing.empty() && m_editId == editing && m_pressed != editing && !(m_writing && editing == "pgm:words")) {
        if (m_typing && m_typing->id == editing) commitTyping();
        m_editId.clear();
        m_editText = nullptr;
    }
    m_host.invalidate();
}

void Editor::mouseMove(float x, float y, unsigned mods, bool) {
    m_mouse = {x, y, mods};
    m_mouseIn = true;
    if (m_drag) {
        if (m_drag->paced) m_drag->due = true;
        else if (m_drag->move) m_drag->move(mouseIn(m_drag->mirrored));
        if (!holdPointer() && (!m_gesture.on || !m_host.setEditPointer(m_gesture.copy ? pointer::Edit::Copy : m_gesture.edit))) m_host.setCursor(m_drag->cursor);
        m_host.invalidateMoving();
        return;
    }
    std::string over;
    Cursor cursor = Cursor::Arrow;
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (under(*it, x, y)) {
            over = it->id;
            cursor = it->cursor;
            break;
        }
    if (const auto mix = over == "tl:clips" ? transitionUnder(m_mouse) : std::nullopt) {
        m_host.setCursor(mix->part ? Cursor::SizeWE : Cursor::Arrow);
    } else if (over == "tl:clips" && fadeAt(m_mouse)) {
        m_host.setCursor(Cursor::SizeWE);
    } else if (const auto key = over == "tl:clips" ? keyLineAt(m_mouse) : std::nullopt; key && (key->point >= 0 || (key->onLine && m_tool != "pen"))) {
        m_host.setCursor(key->point >= 0 ? Cursor::Move : Cursor::SizeNS);
    } else if (const auto fast = over == "tl:clips" ? speedAt(m_mouse) : std::nullopt; fast && (fast->joint >= 0 || m_tool != "pen")) {
        m_host.setCursor(fast->joint >= 0 ? Cursor::SizeWE : Cursor::SizeNS);
    } else if (const auto line = over == "tl:clips" ? lineAt(m_mouse) : std::nullopt; line && (line->point >= 0 || (line->onLine && m_tool != "pen"))) {
        m_host.setCursor(line->point >= 0 ? Cursor::Move : Cursor::SizeNS);
    } else if (over == "tl:clips") {
        const pointer::Edit e = editAt(m_mouse);
        if (!m_host.setEditPointer(e)) {
            using E = pointer::Edit;
            const bool edge = e == E::TrimIn || e == E::TrimOut || e == E::RippleIn || e == E::RippleOut || e == E::Roll || e == E::StretchIn ||
                              e == E::StretchOut || e == E::RemixIn || e == E::RemixOut || e == E::Slip || e == E::Slide;
            m_host.setCursor(edge ? Cursor::SizeWE : e == E::Cut || e == E::CutAll ? Cursor::Blade : e == E::NoCut ? Cursor::No : e == E::Pan ? Cursor::Move : Cursor::Arrow);
        }
    } else {
        m_host.setCursor(cursor);
    }
    if (over != m_hover) {
        // moving between neighbouring controls keeps a shown tooltip at once (board Tooltips: 0 ms)
        const bool keep = m_tipShown && !over.empty();
        if (m_tipQuiet && std::hypot(x - m_tipQuiet->first, y - m_tipQuiet->second) > 3) m_tipQuiet.reset();
        const std::string before = std::exchange(m_hover, over);
        m_hoverSince = keep ? std::chrono::steady_clock::now() - std::chrono::milliseconds(600) : std::chrono::steady_clock::now();
        const bool tipLeaves = std::exchange(m_tipShown, keep);
        if (tipLeaves || keep) m_restStale = true;
        hovered(before, over);
    } else if (over == "tl:clips" || over == "tl:ruler") {
        if (over == "tl:clips") {  // one large place full of clips: what is under the pointer is told when the pointer rests, not on its way
            m_tipShown = false;
            m_hoverSince = std::chrono::steady_clock::now();
            if (m_tipQuiet && std::hypot(x - m_tipQuiet->first, y - m_tipQuiet->second) > 24) m_tipQuiet.reset();
        }
        m_host.invalidateMoving();  // the clip under the pointer changes inside one area
    }
}

void Editor::mouseUp(float x, float y, int) {
    dragNow();
    m_mouse.x = x;
    m_mouse.y = y;
    if (!m_pressed.empty()) m_host.invalidate();  // back up on release
    m_pressed.clear();
    if (m_drag && m_drag->stays) {
        m_drag->inHand = std::hypot(x - m_drag->x0, y - m_drag->y0) < 4;
        if (m_drag->inHand) return;
    }
    if (m_drag) {
        auto d = std::move(*m_drag);
        m_drag.reset();
        m_host.capture(false);
        if (d.up) {
            const bool was = std::exchange(m_handlesMirrored, d.mirrored);
            d.up(mouseIn(d.mirrored));
            m_handlesMirrored = was;
        }
        endStep();
        mouseMove(x, y, m_mouse.mods, false);
    }
    m_host.invalidate();
}

void Editor::mouseLeave() {
    m_mouseIn = false;
    m_tipShown = false;
    if (!m_hover.empty()) {
        m_hover.clear();
        m_host.invalidate();
    }
}

void Editor::modifiers(unsigned mods) {
    if (m_mouseIn || m_drag) mouseMove(m_mouse.x, m_mouse.y, mods, m_drag.has_value());
    if (m_drag) m_host.invalidate();
}

void Editor::wheel(float x, float y, float notches, unsigned mods) {
    if (!m_surface.empty() && m_dialog) return;
    std::function<void(float, unsigned)> fn;
    std::string id;
    for (auto it = m_hits.rbegin(); it != m_hits.rend() && !fn; ++it)
        if (under(*it, x, y) && it->wheel) fn = it->wheel, id = it->id;
    if (!fn) return;
    // A list glides to where the wheel sends it: the notch is handed out over the next frames. What zooms has a way of its
    // own, and tabs go one at a time.
    const auto one = [&](std::string_view start) { return id.starts_with(start); };
    const bool list = !one("tl:") && !one("tabrow") && !one("lm:") && id.find(":pic") == std::string::npos && !(mods & ModCtrl) && !m_view.on() && !reducedMotion();
    if (!list) {
        fn(notches, mods);
        m_host.invalidate();
        return;
    }
    // What is under the pointer changes while the list goes by; it is the same list as long as the pointer stands still.
    const bool same = m_roll.id == id || std::hypot(m_roll.x - x, m_roll.y - y) < 12;
    if (!same || m_roll.mods != mods || m_roll.surface != m_surface || m_roll.left * notches < 0) m_roll.left = 0;
    if (m_roll.left == 0) m_lastTick = std::chrono::steady_clock::now();  // it sets out now, not when the program last looked at the clock
    m_roll = {id, m_surface, m_roll.left + notches, mods, x, y};
    rollOn(1.0 / 120);
}

// The next stretch of what the wheel still has to give.
void Editor::rollOn(double seconds) {
    if (m_roll.left == 0) return;
    float now = m_roll.left * float(1 - std::exp(-seconds / 0.06));
    if (std::fabs(m_roll.left - now) < 0.01f) now = m_roll.left;
    m_roll.left -= now;
    const OnSurface on(*this, m_roll.surface);
    std::function<void(float, unsigned)> fn;
    for (auto it = m_hits.rbegin(); it != m_hits.rend() && !fn; ++it)  // the row it began on may have gone out of the list by now
        if (under(*it, m_roll.x, m_roll.y) && it->wheel) fn = it->wheel, m_roll.id = it->id;
    if (!fn) {
        m_roll.left = 0;  // the list went away
        return;
    }
    fn(now, m_roll.mods);
    hovered(m_roll.id, {});  // the panel it is in is painted again
}

bool Editor::inMotion() const {
    const auto none = Flow::Clock::time_point{};
    return m_roll.left != 0 || m_view.on() || std::chrono::steady_clock::now() < m_motionUntil || m_restMoves != none || m_floatMoves != none ||
           std::ranges::any_of(m_groupMoves, [none](const auto& t) { return t != none; });
}

void Editor::wheelAcross(float x, float y, float notches) {
    if (here("timeline") && x >= m_tlArea.x && x < m_tlArea.right() && y >= m_tlArea.y && y < m_tlArea.bottom() && !m_dialog && m_openBar < 0) {
        viewTo(zoomGoal(), std::max(0.0, scrollGoal() + notches * 90 / zoomGoal()));
        m_host.invalidate();
    } else {
        wheel(x, y, -notches, ModShift);  // a list that goes sideways does so with Shift
    }
}

bool Editor::key(int vk, unsigned mods) {
    if (signInShown()) {  // the sign-in screen takes the keys
        if (vk == KeyEnter) { if (m_gate == 1) signIn(); else checkIn(); return true; }
        if (vk == KeyTab) {
            m_editId = m_editId == "acct:email" ? "acct:password" : "acct:email";
            m_editText = m_editId == "acct:email" ? &m_signInEmail : &m_signInPassword;
            m_caret = m_editText->size();
            m_host.invalidate();
            return true;
        }
        return dialogKey(vk, mods);
    }
    if (m_firstRun && !m_dialog) return firstRunKey(vk);
    if (m_dialog && m_dialog->kind == "shortcuts" && shortcutsDialogKey(vk, mods)) return true;
    if (paletteKey(vk, mods)) return true;
    if (vk == KeyEscape && m_work.beside && !m_dialog && !m_drag && m_editId.empty() && !prefBool("Timeline", kWorkBelow, false)) {
        cancelWork();  // as long as its card is up
        return true;
    }
    if (m_drag && m_drag->cancel && vk == KeyEscape) {
        const auto back = m_drag->cancel;
        back();
        m_drag->stays = false;
        mouseUp(m_mouse.x, m_mouse.y, 0);
        return true;
    }
    if (!m_pick.empty() && vk == KeyEscape) { m_pick.clear(); m_host.invalidate(); return true; }
    if (wordsKey(vk, mods)) return true;
    if (m_dialog || (!m_editId.empty() && m_editText)) return dialogKey(vk, mods);
    if (m_fullScreen && vk == KeyEscape) { command("Toggle Full Screen"); return true; }
    if (m_trim.active && vk == KeyEscape) { toggleTrimMode(); return true; }
    if (!m_drawPath.empty() && (vk == KeyEscape || vk == KeyEnter)) {
        finishPath();
        m_host.invalidate();
        return true;
    }
    if (colourKey(vk)) return true;
    // every other key is the keyboard shortcuts table (Shortcuts.cpp)
    return shortcutKey(vk, mods);
}

// Ask for frames for as long as a change is settling: the timer paints, tick() invalidates while the clock says a
// change is still running, and the invalidating stops by itself when the last one is done.
void Editor::animatingFor(float ms) {
    if (ms <= 0.0f || reducedMotion()) return;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(ms));
    if (until > m_motionUntil) m_motionUntil = until;
    m_host.invalidate();
}

void Editor::tick() {
    if (!m_drawPath.empty() && !m_drag && !drawsOnPicture()) finishPath();  // another tool was taken: what the pen drew is done
    colourTick();
    {
        std::lock_guard lk(m_devices->m);
        if (std::exchange(m_devices->fresh, false)) m_host.invalidate();
    }
    sourceOpened();
    scopesMeasured();
    spectralMade();
    sequencePictureMade();
    lookMade();
    if (m_scopeAgain != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() > m_scopeAgain) {
        m_scopeAgain = {};
        m_scopeKey = -1;
        m_host.invalidate();
    }
    autoSave();
    keepRecoveryCopy();
    watchExportQueue();
    if (!m_hover.empty() && !m_tipShown && !m_tipQuiet && m_mouseIn && std::chrono::steady_clock::now() - m_hoverSince >= std::chrono::milliseconds(600)) {
        m_tipShown = true;
        m_host.invalidate();
    }
    const auto now = std::chrono::steady_clock::now();
    const double since = std::clamp(std::chrono::duration<double>(now - m_lastTick).count(), 0.0, 0.1);
    m_lastTick = now;
    rollOn(since);
    bool repaint = edgeScroll(since) || m_view.on();
    // While it plays, the playhead and the meters move with every tick and the picture only with every frame. Painting the
    // window for each of them took the processor the next frames needed, so they wait for the picture, or for a thirtieth
    // of a second when none comes.
    for (qd_playback* pb : {m_pb, m_src.pb})
        if (pb) qd_playback_hear(pb, m_quiet ? 3 : m_hear);
    bool moved = false;
    const bool playing = m_pb && qd_playback_is_playing(m_pb);
    if (m_pb) {
        const double p = qd_playback_position(m_pb);
        int fw = 0, fh = 0;
        const long long idx = qd_playback_frame(m_pb, nullptr, 0, &fw, &fh);
        if (m_compare.on && m_compare.pb && qd_playback_picture(m_compare.pb) != m_compare.picture) repaint = true;
        const unsigned long long picture = qd_playback_picture(m_pb);  // the same frame after an edit counts too
        if (p != m_position || idx != m_frameIndex || picture != m_seenPicture) {
            (picture != m_seenPicture || !playing ? repaint : moved) = true;
            m_seenPicture = picture;
            m_position = p;
            followPlayhead();
            if (m_around && (!playing || p >= m_around->first)) {
                const double back = m_around->second;
                m_around.reset();
                qd_playback_pause(m_pb);
                seek(back);
            }
            // Preferences › Timeline › Playback auto-scrolling: Page Scroll (default), Smooth Scroll, No Scroll
            const std::string scroll = prefString("Timeline", "Playback auto-scrolling", "Page Scroll");
            if (qd_playback_is_playing(m_pb) && scroll == "Smooth Scroll" && !m_view.on()) m_scrollSec = std::max(0.0, m_position - m_tlArea.w / 2 / m_pxPerSec);
            else if (qd_playback_is_playing(m_pb) && scroll == "Page Scroll" && timeToX(m_position) > m_tlArea.right() - 20)
                viewTo(zoomGoal(), std::max(0.0, m_position - 20 / zoomGoal()));
        }
    }
    if (m_src.pb) {
        const double p = qd_playback_position(m_src.pb);
        int fw = 0, fh = 0;
        const long long idx = qd_playback_frame(m_src.pb, nullptr, 0, &fw, &fh);
        const unsigned long long picture = qd_playback_picture(m_src.pb);
        if (p != m_src.position || idx != m_src.index || picture != m_src.seen) {
            m_src.seen = picture;
            m_src.position = p;
            repaint = true;
        }
    }
    if (m_hearUntil >= 0 && (!playing || m_position >= m_hearUntil)) {
        if (playing) qd_playback_pause(m_pb);
        m_hearUntil = -1;
    }
    if (mixerTick(playing)) moved = true;
    closeLostSoundWindows();
    if (m_soundChanged && m_pb && m_audio) {
        qd_audio_output* before = nullptr;
        bool free = false;
        {
            std::lock_guard lk(m_audio->m);
            free = !m_audio->opening;
            if (free) before = std::exchange(m_audio->out, nullptr);
        }
        if (free) {
            m_soundChanged = false;
            if (before) qd_audio_output_close(before);
            openSound();
        }
    }
    // Audio meters: the device's peaks, held and falling as Premiere's do.
    qd_audio_output* device = nullptr;
    if (m_audio) {
        std::lock_guard lk(m_audio->m);
        device = m_audio->out;
    }
    // Read only while something moves them: at rest this was a page of text written and read sixty times a second.
    if (device && (playing || m_peaks[0] > 1e-4f || m_peaks[1] > 1e-4f || m_peakHold[0] > 0 || m_peakHold[1] > 0)) {
        const Json st = playing ? parse(qd_audio_output_stats_json(device)) : Json::object();
        for (std::size_t ch = 0; ch < 2; ++ch) {
            float v = 0;
            if (playing && st.at("peak").isArray() && st.at("peak").size() > ch) v = float(st.at("peak").asArray()[ch].asNumber());
            const float before = m_peaks[ch], held = m_peakHold[ch];
            m_peaks[ch] = std::max(v, m_peaks[ch] * 0.86f);
            m_peakHold[ch] = std::max(v, m_peakHold[ch] - 0.004f);
            if (std::fabs(before - m_peaks[ch]) > 1e-4f || held != m_peakHold[ch]) moved = true;
        }
    }
    // A device that never answers must not leave the program silent without saying so: after a few seconds the sound
    // is given up for this playback, once, and the picture carries on.
    if (m_audio && !m_audioWarned) {
        bool opening = false;
        {
            std::lock_guard lk(m_audio->m);
            opening = m_audio->opening;
        }
        if (opening && std::chrono::steady_clock::now() - m_audioAsked > std::chrono::seconds(4)) {
            m_audioWarned = true;
            {
                std::lock_guard lk(m_audio->m);
                m_audio->gaveUp = true;
            }
            logEvent("No sound: the audio device did not answer",
                     "Playback continues without audio, and the device is not tried again for this sequence.");
        }
    }

    const bool settling = std::chrono::steady_clock::now() < m_motionUntil;  // a change is still settling
    if (settling || flowing()) repaint = true;
    if (m_lookAgain != std::chrono::steady_clock::time_point{} && now >= m_lookAgain) {
        m_lookAgain = {};
        repaint = true;
    }
    if (moved) {
        // Looked at closely the playhead crosses many pixels in a thirtieth of a second, and goes in leaps. There it is drawn
        // as often as the screen shows it, as long as the painting stays under a third of this thread's time.
        const bool crossed = std::fabs(m_position - m_paintedPosition) * m_pxPerSec >= 1;
        const double wait = !playing ? 0 : crossed ? std::clamp(m_paintMs * 3, 12.0, 33.0) : 33.0;
        if (std::chrono::duration<double, std::milli>(now - m_lastRepaint).count() >= wait) repaint = true;
    }
    if (repaint) {
        m_lastRepaint = now;
        settling ? m_host.invalidate() : m_host.invalidateMoving();
    }
}

}  // namespace fd

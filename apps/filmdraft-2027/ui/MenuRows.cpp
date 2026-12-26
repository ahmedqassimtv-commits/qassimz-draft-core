// FilmDraft Pro 2027 - the rows of the menus' submenus that follow the project and this computer: the files imported
// lately, the size and the kind of picture on the Program monitor, guides kept as templates, the way to an empty stretch.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Editor.h"
#include "TimeCode.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
std::filesystem::path u8path(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string u8str(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
MenuItem rowOf(std::string label, std::string command = {}) {
    MenuItem m;
    m.label = std::move(label);
    m.command = std::move(command);
    return m;
}
MenuItem lineOf() {
    MenuItem m;
    m.separator = true;
    return m;
}
constexpr std::size_t kRecentMedia = 10;
constexpr int kSizes[] = {10, 25, 50, 75, 100, 150, 200, 400, 800, 1600};
std::string sized(double bytes) {
    char s[48];
    if (bytes >= 1024.0 * 1024 * 1024) std::snprintf(s, sizeof s, "%.2f GB", bytes / (1024.0 * 1024 * 1024));
    else if (bytes >= 1024.0 * 1024) std::snprintf(s, sizeof s, "%.1f MB", bytes / (1024.0 * 1024));
    else std::snprintf(s, sizeof s, "%.0f KB", bytes / 1024);
    return s;
}
}  // namespace

std::vector<std::string> Editor::recentMedia() const {
    std::vector<std::string> out;
    std::ifstream in(u8path(m_host.settingsDir()) / "recent-media.txt");
    for (std::string line; std::getline(in, line) && out.size() < kRecentMedia;)
        if (!line.empty()) out.push_back(line);
    return out;
}

void Editor::rememberMedia(const std::vector<std::string>& paths) {
    auto list = recentMedia();
    for (auto it = paths.rbegin(); it != paths.rend(); ++it) {
        std::erase(list, *it);
        list.insert(list.begin(), *it);
    }
    if (list.size() > kRecentMedia) list.resize(kRecentMedia);
    std::string text;
    for (const auto& p : list) text += p + "\n";
    writeOwned(u8str(u8path(m_host.settingsDir()) / "recent-media.txt"), text, "the list of files imported lately");
}

Json Editor::guideTemplates() const {
    std::ifstream in(u8path(m_host.settingsDir()) / "guide-templates.json");
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    auto j = Json::parse(text);
    return j && j.value().isObject() ? j.value() : Json::object();
}

std::vector<MenuItem> Editor::submenuRows(const std::string& label) {
    std::vector<MenuItem> out;
    if (label == "Import Recent File") {
        for (const auto& p : recentMedia()) out.push_back(rowOf(p, "more:import:" + p));
    } else if (label == "Get Properties for") {
        out = {rowOf("File…", "more:properties:file"), rowOf("Selection…", "more:properties:selection")};
    } else if (label == "Video Options") {
        out = {rowOf("Frame Hold Options…"), rowOf("Add Frame Hold"), rowOf("Insert Frame Hold Segment"), lineOf(), rowOf("Scale to Frame Size"), rowOf("Set to Frame Size"),
               rowOf("Fit to Frame"), rowOf("Fill Frame")};
    } else if (label == "Remix") {
        out = {rowOf("Remix Tool"), rowOf("Remix Properties…"), lineOf(), rowOf("Revert Remix")};
    } else if (label == "Modify") {
        out = {rowOf("Interpret Footage…"), rowOf("Audio Channels…")};
    } else if (label == "Audio Options") {
        out = {rowOf("Audio Gain…"), rowOf("Breakout to Mono"), rowOf("Extract Audio"), lineOf(), rowOf("Auto Ducking…")};
    } else if (label == "Project Settings") {
        out = {rowOf("General…", "more:project-settings"), rowOf("Color…", "more:project-colour"), rowOf("Scratch Disks…", "prefs:Media Cache"),
               rowOf("Ingest Settings…", "more:project-settings")};
    } else if (label == "Mark Split" || label == "Go to Split") {
        const std::string what = label == "Mark Split" ? "more:split:" : "more:to-split:";
        out = {rowOf("Video In", what + "0"), rowOf("Video Out", what + "1"), rowOf("Audio In", what + "2"), rowOf("Audio Out", what + "3")};
    } else if (label == "Align To") {
        for (const char* way : {"Left", "Center Horizontally", "Right", "-", "Top", "Center Vertically", "Bottom"})
            out.push_back(*way == '-' ? lineOf() : rowOf(way, std::string("more:align:") + way));
    } else if (label == "Arrange") {
        for (const char* way : {"Bring to Front", "Bring Forward", "Send Backward", "Send to Back"}) out.push_back(rowOf(way, std::string("more:arrange:") + way));
    } else if (label == "Select") {
        out = {rowOf("Select Next Graphic", "more:select:next"), rowOf("Select Previous Graphic", "more:select:prev"), lineOf(), rowOf("Select Next Layer", "more:select:up"), rowOf("Select Previous Layer", "more:select:down")};
    } else if (label == "Go to Gap") {
        out = {rowOf("Next in Sequence", "more:gap:next"), rowOf("Previous in Sequence", "more:gap:prev"), rowOf("Next in Track", "more:gap:next-track"),
               rowOf("Previous in Track", "more:gap:prev-track")};
    } else if (label == "Display Mode") {
        out = {rowOf("Composite Video", "more:composite"), rowOf("Multi-Camera", "Multi-Camera View"), rowOf("Comparison View")};
    } else if (label == "Magnification") {
        out = {rowOf("Fit", "more:size:0")};
        for (const int p : kSizes) out.push_back(rowOf(std::to_string(p) + "%", "more:size:" + std::to_string(p)));
    } else if (label == "Guide Templates") {
        out = {rowOf("Safe Margins", "more:guides:safe"), rowOf("Halves", "more:guides:halves"), rowOf("Thirds", "more:guides:thirds")};
        const Json own = guideTemplates();
        if (own.size() > 0) out.push_back(lineOf());
        for (const auto& [name, g] : own.asObject()) out.push_back(rowOf(name, "more:guides:own:" + name));
        out.push_back(lineOf());
        out.push_back(rowOf("Save Guides as Template…", "more:guides:save"));
        if (own.size() > 0) {
            MenuItem gone = rowOf("Delete Template");
            gone.submenu = true;
            for (const auto& [name, g] : own.asObject()) gone.items.push_back(rowOf(name, "more:guides:delete:" + name));
            out.push_back(gone);
        }
    } else if (label == "Panel Group Settings") {
        out = {rowOf("Close Other Panels in Group"), rowOf("Maximize Panel")};
    }
    return out;
}

// The empty stretch after the playhead, or before it: on one track, or where every track is empty.
std::optional<double> Editor::gapFrom(bool next, bool oneTrack) const {
    std::vector<std::pair<double, double>> full;
    std::size_t only = m_tracks.size();
    if (oneTrack) {
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) { only = c.track; break; }
        for (std::size_t i = 0; only == m_tracks.size() && i < m_tracks.size(); ++i)
            if (m_tracks[i].target) only = i;
    }
    for (const ClipView& c : m_clips)
        if (c.track < m_tracks.size() && (!oneTrack || c.track == only)) full.emplace_back(c.start, c.start + c.duration);
    std::ranges::sort(full);
    std::optional<double> best;
    double end = 0;
    const double close = 0.5 / std::max(1.0, m_fps);
    for (const auto& [from, to] : full) {
        if (from > end + close) {  // it is empty from `end` to `from`
            if (next && end > m_position + close) return end;
            if (!next && end < m_position - close) best = end;
        }
        end = std::max(end, to);
    }
    return next ? std::nullopt : best;
}

void Editor::showProperties(const std::vector<std::string>& paths) {
    std::string all;
    for (const auto& path : paths) {
        if (!all.empty()) all += "\n\n";
        std::error_code ec;
        const auto bytes = std::filesystem::file_size(u8path(path), ec);
        all += u8str(u8path(path).filename()) + "\n" + path;
        if (!ec) all += "\n" + sized(double(bytes));
        const auto it = std::ranges::find(m_media, path, &MediaView::path);
        if (it == m_media.end()) continue;
        char s[160];
        if (it->hasVideo) {
            std::snprintf(s, sizeof s, "\n%d x %d", it->width, it->height);
            all += s;
            if (!it->still) std::snprintf(s, sizeof s, " · %.5g fps", it->fps), all += s;
            if (!it->videoCodec.empty()) all += " · " + it->videoCodec;
        }
        if (it->hasAudio) {
            std::snprintf(s, sizeof s, "\n%d Hz", it->sampleRate);
            all += s;
            if (!it->audioCodec.empty()) all += " · " + it->audioCodec;
        }
        if (!it->still) all += "\n" + timecode(it->duration, it->fps > 0 ? it->fps : m_fps);
    }
    if (!all.empty()) m_host.ask("Properties", all, 1);
}

bool Editor::moreCommand(const std::string& cmd) {
    if (!cmd.starts_with("more:")) return false;
    const std::string c = cmd.substr(5);
    const auto after = [&](std::string_view head) { return c.starts_with(head) ? std::optional(c.substr(head.size())) : std::nullopt; };
    if (const auto path = after("import:")) {
        checkThenImport({*path});
    } else if (c == "properties:file") {
        showProperties(m_host.openFiles("Get Properties", {{"All files", "*.*"}}, true));
    } else if (c == "properties:selection") {
        showProperties(pickedFiles());
    } else if (const auto gap = after("gap:")) {
        const auto at = gapFrom(gap->starts_with("next"), gap->ends_with("track"));
        if (at) seek(*at);
        else say(shownText("There is no gap there"));
    } else if (c == "project-settings") {
        openToolDialog("project-settings");
    } else if (c == "project-colour") {
        openToolDialog("seq-settings");
    } else if (const auto mark = after("split:")) {
        m_src.split[std::size_t(mark->front() - '0')] = m_src.position;
    } else if (const auto go = after("to-split:")) {
        sourceSeek(m_src.split[std::size_t(go->front() - '0')]);
    } else if (const auto way = after("align:")) {
        const qd_id clip = m_selected.size() == 1 ? *m_selected.begin() : 0;
        if (clip && layerAt(layersOf(clip)) >= 0) alignLayer(clip, m_layer, *way);
        else alignText(*way);
    } else if (const auto to = after("select:")) {
        selectGraphic(*to);
    } else if (const auto way = after("arrange:")) {
        const qd_id clip = m_selected.size() == 1 ? *m_selected.begin() : 0;
        auto layers = clip ? layersOf(clip) : std::vector<Json>{};
        if (const int at = layerAt(layers); at >= 0 && layers.size() > 1) {  // among the layers of the graphic
            const Json one = layers[std::size_t(at)];
            const int last = int(layers.size()) - 1, to = *way == "Bring to Front" ? last : *way == "Send to Back" ? 0 : std::clamp(at + (*way == "Bring Forward" ? 1 : -1), 0, last);
            layers.erase(layers.begin() + at);
            layers.insert(layers.begin() + to, one);
            if (to != at) setLayers(clip, layers);
        } else {
            arrangeGraphic(*way);
        }
    } else if (c == "composite") {
        if (m_compare.on) command("Comparison View");
        if (m_multicam.on) command("Multi-Camera View");
    } else if (const auto size = after("size:")) {
        m_look[LookProgram] = {std::stod(*size), 0, 0};
    } else if (c == "guides:save") {
        askText("Save Guides as Template", "", [this](const std::string& name) {
            if (name.empty()) return;
            Json all = guideTemplates(), rows = Json::array();
            for (const Guide& g : guides()) {
                Json one = Json::object();
                one["vertical"] = g.vertical;
                one["at"] = g.at;
                rows.push(one);
            }
            all[name] = rows;
            writeOwned(u8str(u8path(m_host.settingsDir()) / "guide-templates.json"), all.dump(2), "the guide templates");
        });
    } else if (const auto gone = after("guides:delete:")) {
        Json all = guideTemplates();
        all.asObject().erase(*gone);
        writeOwned(u8str(u8path(m_host.settingsDir()) / "guide-templates.json"), all.dump(2), "the guide templates");
    } else if (const auto which = after("guides:")) {
        std::vector<Guide> to;
        const auto both = [&](std::initializer_list<double> at) {
            for (const double a : at) to.push_back({true, a}), to.push_back({false, a});
        };
        if (*which == "safe") both({0.05, 0.1, 0.9, 0.95});
        else if (*which == "halves") both({0.5});
        else if (*which == "thirds") both({1.0 / 3, 2.0 / 3});
        else if (which->starts_with("own:")) {
            const Json all = guideTemplates();
            const std::string name = which->substr(4);
            if (all.contains(name) && all.at(name).isArray())
                for (const Json& g : all.at(name).asArray()) to.push_back({g.at("vertical").isBool() && g.at("vertical").asBool(), std::clamp(g.at("at").asNumber(0), 0.0, 1.0)});
        }
        if (!guidesShown()) command("Show Guides");
        keepGuides(to);
    }
    m_host.invalidate();
    return true;
}

std::optional<bool> Editor::moreEnabled(const std::string& command) const {
    if (!command.starts_with("more:")) return std::nullopt;
    const std::string_view c = std::string_view(command).substr(5);
    const bool idle = m_project && !m_exporting;
    if (c.starts_with("import:")) return idle;
    if (c == "properties:file") return true;
    if (c == "properties:selection") return !pickedFiles().empty();
    if (c.starts_with("project-")) return idle && (c == "project-settings" || m_seq != 0);
    const bool source = m_sourceActive && !m_src.path.empty() && !m_src.offline && m_src.hasVideo && m_src.hasAudio;
    if (c.starts_with("split:")) return source;
    if (c.starts_with("to-split:")) return source && m_src.split[std::size_t(c.back() - '0')] >= 0;
    if (c.starts_with("align:")) return idle && oneGraphic();
    if (c.starts_with("arrange:")) return idle && m_selected.size() == 1 && oneGraphic();
    if (c == "select:up" || c == "select:down") return idle && m_selected.size() == 1 && layersOf(*m_selected.begin()).size() > 1;
    if (c.starts_with("select:")) return idle && std::ranges::any_of(m_clips, [](const ClipView& v) { return v.kind == "generator"; });
    if (c == "guides:save") return m_seq != 0 && !guides().empty();
    if (c.starts_with("guides:delete:")) return true;
    return m_seq != 0;
}

std::string Editor::moreDisabledReason(const std::string& command) const {
    if (!moreEnabled(command)) return {};
    if (command == "more:properties:selection") return "select a clip first";
    if (command.starts_with("more:import:")) return m_exporting ? "wait for the export to finish" : "open or make a project first";
    if (command == "more:guides:save" && m_seq) return "there are no guides";
    if (command.starts_with("more:align:") || command.starts_with("more:arrange:")) return "select one title first";
    if (command == "more:select:up" || command == "more:select:down") return "select a graphic with more than one layer";
    if (command.starts_with("more:select:")) return "there is no graphic in the timeline";
    if (command.starts_with("more:split:")) return "click the Source Monitor with a clip that has picture and sound";
    if (command.starts_with("more:to-split:")) return "mark that split point first";
    return "open a sequence first";
}

bool Editor::moreChecked(const std::string& command) const {
    if (command == "more:composite") return !m_compare.on && !m_multicam.on;
    if (command.starts_with("more:size:")) return std::fabs(m_look[LookProgram].percent - std::atof(command.c_str() + 10)) < 0.5;
    return false;
}

// ---------------------------------------------------------------- the picture and the sound placed apart
// Mark Split gives them points of their own: they keep their places against each other, so one leads and the other follows.
void Editor::editSplit(bool insert, qd_id video, qd_id audio, double in, double out) {
    const auto point = [&](int i, double both) { return m_src.split[i] >= 0 ? m_src.split[i] : both; };
    const double vIn = point(0, in), vOut = std::max(point(1, out), vIn), aIn = point(2, in), aOut = std::max(point(3, out), aIn);
    const double from = std::min(vIn, aIn), to = std::max(vOut, aOut);
    if (vOut <= vIn || aOut <= aIn) return say(shownText("The Out point is before the In point"));
    const char* path = m_src.path.c_str();
    qd_id ids[8]{};
    std::vector<qd_id> made;
    if (insert) {  // the room is made for all of it at once, and each part is brought to its own points
        const int n = qd_edit_insert(m_project, m_seq, path, m_src.base + from, m_src.base + to, m_position, video, audio, ids, 8);
        if (n < 0) return (void)m_host.ask("Insert", std::string("The clip was not placed:\n") + qd_last_error(), 1);
        tellClips(ids, n, m_src.held, m_src.base, m_src.base + m_src.duration, m_src.side);
        refresh();
        qd_set_linked_selection(m_project, 0);  // each part goes to its own points
        for (int i = 0; i < n; ++i)
            for (const ClipView& c : m_clips)
                if (c.id == ids[i] && c.track < m_tracks.size()) {
                    const bool picture = m_tracks[c.track].video;
                    qd_clip_trim(m_project, m_seq, c.id, m_position + (picture ? vIn : aIn) - from, picture ? vOut - vIn : aOut - aIn);
                    break;
                }
        qd_set_linked_selection(m_project, m_linked);
    } else {
        for (const auto& [track, a, z, picture] : {std::tuple{video, vIn, vOut, true}, std::tuple{audio, aIn, aOut, false}}) {
            const int n = qd_edit_overwrite(m_project, m_seq, path, m_src.base + a, m_src.base + z, m_position + a - from, picture ? track : 0, picture ? 0 : track, ids, 8);
            if (n < 0) return (void)m_host.ask("Overwrite", std::string("The clip was not placed:\n") + qd_last_error(), 1);
            made.insert(made.end(), ids, ids + n);
        }
        tellClips(made.data(), int(made.size()), m_src.held, m_src.base, m_src.base + m_src.duration, m_src.side);
        if (made.size() > 1) qd_clips_link(m_project, m_seq, made.data(), int(made.size()));
    }
    m_position += to - from;
    edited();
}

// ---------------------------------------------------------------- titles over one another
bool Editor::oneGraphic() const {
    int titles = 0;
    for (const ClipView& c : m_clips) titles += m_selected.count(c.id) && c.kind == "generator" && c.track < m_tracks.size() && m_tracks[c.track].video;
    return titles == 1;
}

void Editor::arrangeGraphic(const std::string& way) {
    const auto it = std::ranges::find_if(m_clips, [&](const ClipView& c) { return m_selected.count(c.id) != 0; });
    if (it == m_clips.end()) return;
    const ClipView c = *it;
    std::vector<std::size_t> video;  // from the back to the front
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (m_tracks[i].video) video.push_back(i);
    const auto busy = [&](std::size_t track) {
        return std::ranges::any_of(m_clips, [&](const ClipView& o) { return o.id != c.id && o.track == track && o.start < c.start + c.duration - 1e-6 && o.start + o.duration > c.start + 1e-6; });
    };
    const auto free = [&](std::size_t track) { return !busy(track) && !m_tracks[track].locked; };
    const std::size_t here = std::size_t(std::ranges::find(video, c.track) - video.begin());
    const bool up = way.starts_with("Bring"), all = way == "Bring to Front" || way == "Send to Back";
    qd_id to = 0;
    if (up) {
        std::size_t over = here;  // the last clip it has to get over
        for (std::size_t k = here + 1; k < video.size(); ++k)
            if (busy(video[k]) && (all || over == here)) over = k;
        if (over == here) return say(shownText("Nothing is in front of it"));
        for (std::size_t k = over + 1; k < video.size() && !to; ++k)
            if (free(video[k])) to = m_tracks[video[k]].id;
        if (!to) to = addTrack(m_seq, true);
    } else {
        std::size_t under = here;
        for (std::size_t k = here; k-- > 0;)
            if (busy(video[k]) && (all || under == here)) under = k;
        if (under == here) return say(shownText("Nothing is behind it"));
        for (std::size_t k = under; k-- > 0 && !to;)
            if (free(video[k])) to = m_tracks[video[k]].id;
        if (!to) return say(shownText("There is no free track behind it"));
    }
    if (to && qd_clip_move(m_project, m_seq, c.id, c.start, to) != 1) say(qd_last_error());
    edited();
}

// ---------------------------------------------------------------- how times are written
Editor::TimeShown Editor::timeShown() const {
    const auto how = TimeShown(std::clamp(std::atoi(prefString("Project", "Display format", "0").c_str()), 0, 4));
    dropsFrames() = how != TimeShown::NonDrop;
    return how == TimeShown::NonDrop ? TimeShown::Timecode : how;
}

std::vector<std::string> Editor::timeFormats(double fps) const {
    std::vector<std::string> all{dropRate(fps) ? "Drop-Frame Timecode" : "Timecode", "Feet + Frames 16mm", "Feet + Frames 35mm", "Frames"};
    if (dropRate(fps)) all.push_back("Non-Drop-Frame Timecode");
    return all;
}

void Editor::nextTimeShown() {
    m_prefs[prefKey("Project", "Display format")] = std::to_string((std::atoi(prefString("Project", "Display format", "0").c_str()) + 1) % int(timeFormats(m_fps).size()));
    savePrefs();
    m_host.invalidate();
}

// What was typed, read the way times are written now: a plain number is frames when frames are shown, "12+08" is feet.
std::optional<double> Editor::readTime(const std::string& typed, double rate, double from) const {
    const TimeShown how = timeShown();
    if (how == TimeShown::Timecode || shows("Show Audio Time Units", false) || rate <= 0 || typed.find_first_of(":;.,") != std::string::npos) return typedTime(typed, rate, from);
    if (typed.empty() || typed.size() > 12 || typed.find_first_not_of("0123456789+- ") != std::string::npos) return std::nullopt;
    if (const auto plus = typed.find('+'); how != TimeShown::Frames && plus != std::string::npos && plus > 0)
        return double(std::atoll(typed.c_str()) * (how == TimeShown::Feet16 ? 40 : 16) + std::atoll(typed.c_str() + plus + 1)) / rate;
    const double frames = double(std::atoll(typed.c_str()));
    return typed[0] == '+' || typed[0] == '-' ? from + frames / rate : frames / rate;
}

bool Editor::headerShows(const char* what) const { return prefBool("Track header", what, true); }

}  // namespace fd

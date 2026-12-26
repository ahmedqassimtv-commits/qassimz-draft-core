// FilmDraft Pro 2027 - what a panel's own menu turns on and off: what lies over the monitors and under them, which columns
// and lines the Project panel shows, its named views, and bins that open in a panel of their own.
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
const std::map<std::string, bool, std::less<>> kOptions{  // and how each of them is at first
    {"Gang Source and Program", false}, {"Timecode Overlay During Edit", true}, {"Show Transport Controls", true}, {"Show Scroll Bars", true},
    {"Show Markers", true}, {"Show Dropped Frame Indicator", false}, {"Time Ruler Numbers", false}, {"Overlays", false},
    {"Direct Manipulation During Playback", false}, {"Hover Scrub", true}, {"Preview Area", false}, {"Label Colours", false}, {"Badges", true},
    {"Pin to Clip", true}, {"Show Workspace Label", true}, {"Workspace Tabs", false}};

const std::vector<std::string>& overlayWords() {
    static const std::vector<std::string> w{"None", "Sequence Timecode", "Source Timecode", "Clip Name", "Track", "Marker", "Sequence Name", "Frame"};
    return w;
}
constexpr const char* kCorners[] = {"Top Left", "Top Right", "Bottom Left", "Bottom Right"};

MenuItem lineOf() {
    MenuItem m;
    m.separator = true;
    return m;
}
MenuItem rowOf(std::string label, std::string command, bool checked = false) {
    MenuItem m;
    m.label = std::move(label);
    m.command = std::move(command);
    m.checked = checked;
    return m;
}
}  // namespace

// ---------------------------------------------------------------- one option
bool Editor::option(std::string_view label) const {
    const auto it = kOptions.find(label);
    return prefBool("Panels", std::string(label), it != kOptions.end() && it->second);
}

MenuItem Editor::optionRow(const char* label) const { return rowOf(label, std::string("opt:") + label, option(label)); }

bool Editor::optionCommand(const std::string& cmd) {
    if (cmd.starts_with("trk+") || cmd.starts_with("trk*")) return trackCommand(cmd, 0);
    if (!cmd.starts_with("opt:")) return false;
    const std::string what = cmd.substr(4);
    if (kOptions.contains(what)) {
        m_prefs[prefKey("Panels", what)] = !option(what);
        savePrefs();
    } else if (what.starts_with("channel:")) {
        m_channel = std::atoi(what.c_str() + 8);
        if (m_pb) qd_playback_transparency_grid(m_pb, floorShown());
    } else if (what == "free-grid") {  // every card to the square nearest to it
        std::vector<qd_id> ids;
        std::vector<float> xs, ys;
        const float across = (S::tileW * m_tileZoom + 21) / (S::tileW * m_tileZoom), down = (S::tileH * m_tileZoom + 43) / (S::tileH * m_tileZoom);
        std::set<std::pair<int, int>> taken;
        for (const MediaView& m : m_media)
            if (m.x >= 0 && m.y >= 0) {
                std::pair<int, int> at{int(std::lround(m.x / across)), int(std::lround(m.y / down))};
                while (!taken.insert(at).second) ++at.first;
                ids.push_back(m.id), xs.push_back(float(at.first) * across), ys.push_back(float(at.second) * down);
            }
        if (!ids.empty() && qd_panel_place(m_project, ids.data(), xs.data(), ys.data(), int(ids.size())) == 1) edited();
    } else if (what == "preset-import") {
        presetFile("import", "");
    } else if (what == "preset-all") {
        if (m_selected.size() == 1) askEffectPreset(*m_selected.begin(), 0, "");
    } else if (what == "fx-enabled" || what == "fx-remove") {
        const auto row = std::ranges::find(m_effectRows, m_effectChosen, [](const auto& r) { return r.id; });
        if (row != m_effectRows.end() && row->fx) editEffect(row->fx, what == "fx-remove" ? "remove" : "enable", what == "fx-remove" ? 0 : !effectPlays(row->fx));
    } else if (what == "ec-timeline") {
        m_prefs[prefKey("Effect Controls", "Show Timeline View")] = !prefBool("Effect Controls", "Show Timeline View", true);
        savePrefs();
    } else if (what == "overlays") {
        Dialog d;
        d.kind = "overlay-settings";
        d.w = 400, d.h = 300;
        for (int i = 0; i < 4; ++i) d.choice["corner" + std::to_string(i)] = overlayAt(i);
        d.text["opacity"] = prefString("Panels", "Overlay opacity", "75");
        m_dialog = d;
    } else if (what == "metadata") {
        Dialog d;
        d.kind = "metadata-display";
        d.w = 360, d.h = 108 + 26 * float(kProjectColumns.size());
        const auto now = projectColumns();
        for (const ProjectColumn& c : kProjectColumns) d.flag[c.label] = std::ranges::find(now, c.index) != now.end();
        m_dialog = d;
    } else if (what.starts_with("line")) {  // line1:Media duration
        m_prefs[prefKey("Panels", "Tile " + what.substr(0, 5))] = what.substr(6);
        savePrefs();
    } else if (what == "view+") {
        askText("Save View Preset", "View " + std::to_string(viewPresets().size() + 1), [this](const std::string& name) {
            if (name.empty()) return;
            Json all = viewPresets(), v = Json::object(), columns = Json::array();
            for (const int c : projectColumns()) columns.push(c);
            v["view"] = m_listView ? "list" : m_freeView ? "free" : "icons";
            v["columns"] = std::move(columns);
            v["sort"] = m_sortColumn, v["up"] = m_sortUp;
            v["zoom"] = double(m_tileZoom), v["name"] = double(m_projectNameW);
            v["preview"] = option("Preview Area");
            all[name] = std::move(v);
            m_prefs[prefKey("Panels", "View presets")] = all.dump(0);
            savePrefs();
        });
    } else if (what.starts_with("view:")) {
        const Json v = viewPresets().at(what.substr(5));
        if (!v.isObject()) return true;
        m_listView = v.at("view").asString() == "list", m_freeView = v.at("view").asString() == "free";
        std::vector<int> columns;
        for (const Json& c : v.at("columns").asArray()) columns.push_back(int(c.asInt()));
        keepColumns(columns);
        m_sortColumn = int(v.at("sort").asInt()), m_sortUp = v.at("up").asBool();
        m_tileZoom = float(v.at("zoom").asNumber()), m_projectNameW = float(v.at("name").asNumber());
        m_prefs[prefKey("Panels", "Preview Area")] = v.at("preview").asBool();
        savePrefs();
    } else if (what.starts_with("view-:")) {
        Json all = Json::object();
        const Json was = viewPresets();
        for (const auto& [name, v] : was.asObject())
            if (name != what.substr(6)) all[name] = v;
        m_prefs[prefKey("Panels", "View presets")] = all.dump(0);
        savePrefs();
    }
    m_host.invalidate();
    return true;
}

// ---------------------------------------------------------------- a track's own menu
std::vector<MenuItem> Editor::trackRows(std::size_t track) {
    std::vector<MenuItem> out{lineOf(), rowOf("Add Audio Submix Track", "trk+submix"), rowOf("Add New Caption Track", "trk+caption"), lineOf()};
    const auto targeted = std::ranges::count_if(m_tracks, &TrackView::target);
    for (const auto& [label, what] : {std::pair{"Toggle Output for All Targeted", "muted"}, std::pair{"Toggle Solo for All Targeted", "solo"}, std::pair{"Toggle Lock for All Targeted", "locked"},
                                      std::pair{"Toggle Sync Lock for All Targeted", "syncLocked"}}) {
        MenuItem m = rowOf(label, std::string("trk*") + what);
        m.enabled = targeted > 0;
        if (!m.enabled) m.reason = "target a track first";
        out.push_back(m);
    }
    if (!m_tracks[track].video) {
        MenuItem outs = rowOf("Track Output Channel Assignments…", "trk:outs");
        outs.enabled = canAssignOuts(m_tracks[track].id);
        if (!outs.enabled) outs.reason = "the track plays into a submix, which has the output channels";
        out.push_back(lineOf());
        out.push_back(std::move(outs));
        out.push_back(rowOf("Voice-Over Record Settings…", "trk:voice"));
    }
    return out;
}

void Editor::flipTrack(std::size_t track, const char* what) {
    const std::string_view which = what;
    const TrackView one = m_tracks[track];
    const bool on = which == "locked" ? one.locked : which == "syncLocked" ? one.synced : one.muted;
    const Step step(*this);
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (i == track || ((m_mouse.mods & ModShift) && m_tracks[i].video == one.video)) qd_track_set(m_project, m_seq, m_tracks[i].id, what, on ? 0 : 1);
    edited();
}

bool Editor::trackCommand(const std::string& cmd, std::size_t track) {
    if (cmd == "trk+submix") {
        if (!qd_submix_add(m_project, m_seq, nullptr)) m_host.ask("Add Audio Submix Track", qd_last_error(), 1);
        else edited(), checked("Audio Track Mixer") ? (void)0 : command("Audio Track Mixer");
    } else if (cmd == "trk+caption") {
        const Step step(*this);
        if (const qd_id t = addTrack(m_seq, true)) qd_track_rename(m_project, m_seq, t, "Captions");
        edited();
    } else if (cmd.starts_with("trk*")) {
        const std::string what = cmd.substr(4);
        const auto on = [&](const TrackView& t) { return what == "muted" ? t.muted : what == "solo" ? t.solo : what == "locked" ? t.locked : t.synced; };
        bool all = true;  // when every one has it already, it is taken from them
        for (const TrackView& t : m_tracks)
            if (t.target && !(what == "solo" && t.video)) all = all && on(t);
        const Step step(*this);
        for (const TrackView& t : m_tracks)
            if (t.target && !(what == "solo" && t.video)) qd_track_set(m_project, m_seq, t.id, what.c_str(), all ? 0 : 1);
        edited();
    } else if (cmd == "trk:outs") {
        if (track < m_tracks.size()) askTrackOuts(m_tracks[track].id);
    } else if (cmd == "trk:voice") {
        Dialog d;
        d.kind = "voice-settings";
        d.w = 400, d.h = 204;
        d.text["name"] = prefString("Voice-over", "Name", "Voice-over");
        d.text["count"] = prefString("Voice-over", "Count-in", "0");
        d.text["device"] = prefString("Audio Hardware", "Default input", "Default microphone");
        m_dialog = d;
        m_host.invalidate();
    } else return false;
    return true;
}

// ---------------------------------------------------------------- the monitors
std::vector<MenuItem> Editor::monitorRows(bool program) {
    std::vector<MenuItem> out;
    if (!program) out.push_back(rowOf("Loop", "Loop", checked("Loop")));
    out.push_back(optionRow("Gang Source and Program"));
    if (program) {
        MenuItem channels = rowOf("Channels", "opt:channels");
        channels.submenu = true;
        int i = 0;
        for (const char* c : {"RGB", "Red", "Green", "Blue", "Luma", "Alpha"}) channels.items.push_back(rowOf(c, "opt:channel:" + std::to_string(i), m_channel == i)), ++i;
        out.push_back(channels);
        out.push_back(optionRow("Timecode Overlay During Edit"));
        out.push_back(optionRow("Direct Manipulation During Playback"));
    }
    out.push_back(lineOf());
    for (const char* what : {"Show Transport Controls", "Show Scroll Bars", "Show Markers", "Time Ruler Numbers", "Show Dropped Frame Indicator"}) out.push_back(optionRow(what));
    if (program) {
        out.push_back(lineOf());
        out.push_back(optionRow("Overlays"));
        out.push_back(rowOf("Overlay Settings…", "opt:overlays"));
    }
    return out;
}

int Editor::overlayAt(int corner) const {
    static constexpr int kFirst[] = {3, 1, 5, 2};
    const std::string had = prefString("Panels", std::string("Overlay ") + kCorners[corner], overlayWords()[std::size_t(kFirst[corner])]);
    const auto it = std::ranges::find(overlayWords(), had);
    return it == overlayWords().end() ? 0 : int(it - overlayWords().begin());
}

// The words over the program's picture: what is under the playhead, in the corners chosen for it.
void Editor::paintOverlays(const Rect& r) {
    if (r.w < 120 || r.h < 60) return;
    const ClipView* top = nullptr;
    for (const ClipView& c : m_clips)
        if (c.track < m_tracks.size() && m_tracks[c.track].video && plays(c) && m_position >= c.start - 1e-6 && m_position < c.start + c.duration - 1e-6 && (!top || c.track > top->track)) top = &c;
    const auto said = [&](int what) -> std::string {
        switch (what) {
            case 1: return shownTime(m_position, m_fps);
            case 2: return top && !top->media.empty() ? shownTime(top->sourceIn + (m_position - top->start) * std::fabs(top->speed), m_fps) : "";
            case 3: return top ? top->name : "";
            case 4: return top ? m_tracks[top->track].label : "";
            case 5:
                for (const Json& m : m_markers)
                    if (const double t = m.at("time").asNumber(), n = m.at("duration").isNull() ? 0 : m.at("duration").asNumber(); m_position >= t - 0.5 / m_fps && m_position <= t + std::max(n, 0.5 / m_fps))
                        return m.at("comment").isString() && !m.at("comment").asString().empty() ? m.at("comment").asString() : m.at("name").isString() ? m.at("name").asString() : "";
                return "";
            case 6: return m_seqName;
            case 7: return std::to_string(std::llround(m_position * m_fps));
            default: return "";
        }
    };
    const double part = std::clamp(std::atof(prefString("Panels", "Overlay opacity", "75").c_str()), 0.0, 100.0) / 100;
    for (int i = 0; i < 4; ++i) {
        const std::string s = said(overlayAt(i));
        if (s.empty()) continue;
        const float w = std::min(r.w / 2 - 16, measure(s, 12, 400, true) + 16), h = 22;
        const Rect box{i % 2 ? r.right() - 10 - w : r.x + 10, i / 2 ? r.bottom() - 10 - h : r.y + 10, w, h};
        m_c->fillRoundRect(box, 3, rgba(std::uint32_t(std::lround(part * 200))));
        ownText(s, {box.x + 8, box.y + 4, box.w - 14, 14}, 12, rgba(0xFFFFFF00u | std::uint32_t(std::lround(part * 255))));
    }
}

bool Editor::effectPlays(qd_id fx) const {
    for (const char* kind : {"effects", "audioEffects"})
        if (m_clipInfo.isObject() && m_clipInfo.at(kind).isArray())
            for (const Json& e : m_clipInfo.at(kind).asArray())
                if (std::strtoull(e.at("id").asString().c_str(), nullptr, 10) == fx) return e.at("enabled").asBool(true);
    return true;
}

// What the player puts where nothing covers the frame: the background, the chequered floor, or nothing for its alpha.
int Editor::floorShown() { return m_channel == 5 ? 2 : shows("Transparency Grid", false) ? 1 : 0; }

// One channel of the picture, or its brightness, as greys.
const std::vector<std::uint8_t>& Editor::channelPicture() {
    const auto& px = pictureBytes(true);
    if (m_channelOf == m_framePicture && m_channelIs == m_channel && m_channelPx.size() == px.size()) return m_channelPx;
    m_channelOf = m_framePicture, m_channelIs = m_channel;
    m_channelPx.resize(px.size());
    for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
        const std::uint8_t v = m_channel == 5 ? px[i + 3] : m_channel == 4 ? std::uint8_t((54 * px[i] + 183 * px[i + 1] + 19 * px[i + 2]) >> 8) : px[i + std::size_t(m_channel) - 1];
        m_channelPx[i] = m_channelPx[i + 1] = m_channelPx[i + 2] = v;
        m_channelPx[i + 3] = 255;
    }
    return m_channelPx;
}

// Source and Program go together: as far as one goes, the other.
void Editor::gang(bool programMoved, double by) {
    if (m_ganging || std::fabs(by) < 1e-9 || !option("Gang Source and Program") || !m_seq || !m_src.pb) return;
    m_ganging = true;
    programMoved ? sourceSeek(m_src.position + by) : seek(m_position + by);
    m_ganging = false;
}

// ---------------------------------------------------------------- the Project panel
std::vector<int> Editor::projectColumns() const {
    const std::string had = prefString("Panels", "Columns", "");
    std::vector<int> out;
    if (had.empty()) return {1, 2, 6, 3, 4, 5};
    for (std::size_t at = 0; at < had.size();) {
        const std::size_t end = std::min(had.find(',', at), had.size());
        const int i = std::atoi(had.substr(at, end - at).c_str());
        if (std::ranges::any_of(kProjectColumns, [i](const ProjectColumn& c) { return c.index == i; }) && std::ranges::find(out, i) == out.end()) out.push_back(i);
        at = end + 1;
    }
    return out;
}

void Editor::keepColumns(const std::vector<int>& columns) {
    std::string s;
    for (const int c : columns) s += (s.empty() ? "" : ",") + std::to_string(c);
    m_prefs[prefKey("Panels", "Columns")] = s.empty() ? "0" : s;
    savePrefs();
}

Json Editor::viewPresets() const {
    const auto j = Json::parse(prefString("Panels", "View presets", "{}"));
    return j && j.value().isObject() ? j.value() : Json::object();
}

std::string Editor::projectCell(const ProjectRow& r, int column) const {
    const MediaView* m = r.bin || r.sequence || r.item < 0 ? nullptr : &m_media[std::size_t(r.item)];
    switch (column) {
        case 1: return r.rate;
        case 2: return r.start;
        case 6: return r.end;
        case 3: return r.duration;
        case 4: return r.video;
        case 5: return r.codec;
        case 7: return m && m->hasAudio ? std::to_string(m->sampleRate) + " Hz" + (m->audioCodec.empty() ? "" : ", " + m->audioCodec) : "";
        case 8: return shownText(r.sequence ? "Sequence" : !m ? "Bin" : m->still ? "Still Image" : m->hasVideo ? m->hasAudio ? "Movie" : "Video" : "Audio");
        case 9: return m ? shownText(kLabels[std::size_t(labelOf(*m) - 1)].name) : "";
        case 10: return m ? m->path : "";
        case 11: return m ? shownText(m->online ? "Online" : "Offline") : "";
        case 12: {
            const auto uses = std::ranges::count_if(m_clips, [&](const ClipView& c) { return m && c.media == m->path; });
            return uses ? std::to_string(uses) : "";
        }
        default: return "";
    }
}

std::string Editor::tileLine(int which) const {
    const std::string first = which == 1 ? "Name" : "None";
    return prefString("Panels", "Tile line" + std::to_string(which), first);
}

std::vector<MenuItem> Editor::projectPanelRows() {
    std::vector<MenuItem> out{lineOf(), optionRow("Preview Area"), optionRow("Hover Scrub"), rowOf("New Search Bin…", "New Search Bin…"), rowOf("Metadata Display…", "opt:metadata")};
    MenuItem views = rowOf("View Presets", "opt:views"), free = rowOf("Freeform View Options", "opt:free");
    views.submenu = free.submenu = true;
    const Json own = viewPresets();
    for (const auto& [name, v] : own.asObject()) views.items.push_back(rowOf(name, "opt:view:" + name));
    if (own.size() > 0) views.items.push_back(lineOf());
    views.items.push_back(rowOf("Save as New View Preset…", "opt:view+"));
    if (own.size() > 0) {
        MenuItem gone = rowOf("Delete View Preset", "opt:gone");
        gone.submenu = true;
        for (const auto& [name, v] : own.asObject()) gone.items.push_back(rowOf(name, "opt:view-:" + name));
        views.items.push_back(gone);
    }
    for (int i = 1; i <= 2; ++i) {
        MenuItem line = rowOf(i == 1 ? "Metadata Line 1" : "Metadata Line 2", "opt:line");
        line.submenu = true;
        for (const char* first : {"None", "Name"}) line.items.push_back(rowOf(first, "opt:line" + std::to_string(i) + ":" + first, tileLine(i) == first));
        for (const ProjectColumn& c : kProjectColumns) line.items.push_back(rowOf(c.label, "opt:line" + std::to_string(i) + ":" + c.label, tileLine(i) == c.label));
        free.items.push_back(line);
    }
    free.items.push_back(optionRow("Label Colours"));
    free.items.push_back(optionRow("Badges"));
    free.items.push_back(lineOf());
    free.items.push_back(rowOf("Align to Grid", "opt:free-grid"));
    out.push_back(views);
    out.push_back(free);
    return out;
}

// The picture of a file under the pointer as it goes along its tile, and a line of where it is in the file.
bool Editor::hoverScrub(const MediaView& m, const std::string& id, const Rect& tile) {
    if (!hot(id) || m_roll.glide.moving() || !m_mouseIn || !option("Hover Scrub") || !m.hasVideo || m.still || !m.online || m.duration <= 0) return false;
    if (!m_stills) m_stills.reset(qd_stills_new(256));
    const float mx = m_mirrored ? m_w - m_mouse.x : m_mouse.x;
    if (mx < tile.x || mx > tile.right()) return false;
    const double k = double(mx - tile.x) / tile.w, at = (m.sub ? m.in : 0) + k * std::max(0.0, m.duration - 0.05);
    const std::uint8_t* px = nullptr;
    int w = 0, h = 0;
    const double grid = std::max(1 / std::max(1.0, m.fps), m.duration / double(std::max(1.f, tile.w))), t = std::floor(at / grid) * grid;
    const int got = qd_stills_get(m_stills.get(), m.path.c_str(), t, m.duration, int(std::ceil(tile.h * m_c->scale().factor() / 32)) * 32, &px, &w, &h);
    if (got == 0 || got == 2) lookAgain();
    if (got > 0 && px && w > 0) {
        const float fit = std::min(tile.w / float(w), tile.h / float(h));
        const Rect at2{tile.x + (tile.w - float(w) * fit) / 2, tile.y + (tile.h - float(h) * fit) / 2, float(w) * fit, float(h) * fit};
        m_c->fillRoundRect(tile, 3, T(C::black));
        m_c->drawImage(px, w, h, w * 4, at2, "scrub", std::uint64_t(std::llround(t * 1e4)) * 31 + std::uint64_t(got) + std::hash<std::string>{}(m.path));
    }
    const float x = tile.x + float(k) * tile.w;
    m_c->fillRect({tile.x, tile.bottom() - 3, tile.w, 3}, rgba(0x00000099));
    m_c->fillRect({tile.x, tile.bottom() - 3, x - tile.x, 3}, T(C::accent));
    return true;
}

// What is chosen, at the top of the panel: its picture, its name and what it is.
void Editor::paintPreviewArea(const Rect& r) {
    m_c->fillRoundRect(r, 4, T(C::field));
    const Rect pic{r.x + 8, r.y + 8, (r.h - 16) * 16 / 9, r.h - 16};
    m_c->fillRoundRect(pic, 3, T(C::black));
    const MediaView* m = m_selectedMedia >= 0 && m_selectedMedia < int(m_media.size()) ? &m_media[std::size_t(m_selectedMedia)] : nullptr;
    const float x = pic.right() + 12, w = std::max(20.f, r.right() - x - 8);
    if (!m) return text("Select an item to see it here", {x, r.y + r.h / 2 - 7, w, 14}, 12, C::textMuted);
    if (m->hasVideo) {
        askThumb(*m);
        std::lock_guard lock(m_thumbMutex);
        if (const Thumb& t = m_thumbs[m->path]; !t.px.empty()) m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, pic, "thumb:" + m->path, t.stamp);
    } else {
        icon("wave-audio", {pic.x + pic.w / 2 - 10, pic.y + pic.h / 2 - 10, 20, 20}, C::textFaint);
    }
    hit(pic, "prj:preview", Cursor::Hand);
    (void)hoverScrub(*m, "prj:preview", pic);
    const auto rows = projectRows();
    const auto row = std::ranges::find_if(rows, [this](const ProjectRow& p) { return !p.bin && !p.sequence && p.item == m_selectedMedia; });
    ownText(m->name, {x, r.y + 9, w, 15}, 12, C::textStrong, 600);
    if (row == rows.end()) return;
    float y = r.y + 27;
    for (const int c : {8, 4, 3, 7}) {
        std::string s = projectCell(*row, c);
        if (c == 4 && !s.empty() && !row->rate.empty()) s += ", " + row->rate;
        if (s.empty() || y + 13 > r.bottom() - 4) continue;
        text(s, {x, y, w, 13}, 11, C::textMuted);
        y += 14;
    }
}

// ---------------------------------------------------------------- bins in panels of their own
qd_id Editor::binPanel(std::string_view panel) { return panel.starts_with("bin:") ? std::strtoull(panel.data() + 4, nullptr, 10) : 0; }

// How a double-click opens a bin: in its place, in a tab, or in a window. Preferences > General decides, for the keys too.
void Editor::openBinAs(qd_id bin, unsigned mods) {
    const std::string how = mods & ModCtrl ? prefString("General", "+ Ctrl", "Open in new window") : mods & ModAlt ? prefString("General", "+ Alt", "Open in new tab") : prefString("General", "Double-click", "Open in place");
    m_collapsedBins.erase(bin);
    if (how == "Open in place") return openBin(bin);
    const std::string panel = "bin:" + std::to_string(bin);
    if (floats(panel)) return;
    if (!groupOf(panel)) workspaceCall("workspace.open", "\"panel\":\"" + panel + "\",\"near\":\"project\"");
    workspaceCall("workspace.activate", "\"panel\":\"" + panel + "\"");
    m_focus = panel;
    if (how == "Open in new window") (void)undock(panel);
    m_host.invalidate();
}

void Editor::closeBinPanels() {
    std::vector<std::string> gone;
    for (const auto& g : m_groups)
        for (const auto& p : g.panels)
            if (const qd_id b = binPanel(p); b && (!m_project || !binOf(b))) gone.push_back(p);
    for (const auto& p : gone) workspaceCall("workspace.close", "\"panel\":\"" + p + "\"");
}

void Editor::swapBin(const std::string& panel) {
    if (panel.empty()) return;
    BinPanelView& v = m_binViews[panel];
    std::swap(v.open, m_openBin);
    std::swap(v.scroll, m_projectScroll);
    std::swap(v.search, m_search);
    std::swap(v.length, m_projectLength);
    std::swap(v.area, m_projectArea);
    std::swap(v.places, m_binPlaces);
}

void Editor::doIn(const std::string& panel, const std::function<void()>& what) {
    if (m_inBin == panel) return what();
    swapBin(panel);
    m_inBin = panel;
    what();
    m_inBin.clear();
    swapBin(panel);
}

// The Project panel again, inside one bin. What is done in it is done with that panel's own place and scroll.
void Editor::paintBinPanel(const std::string& panel, const Rect& b) {
    const qd_id bin = binPanel(panel);
    if (!m_project || !binOf(bin)) {
        text("This bin is not in the project any more", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
        m_host.post([this] { closeBinPanels(); });
        return;
    }
    auto& own = m_binViews[panel];
    if (!own.open) own.open = bin;
    const std::size_t first = m_nextHits.size();
    const std::string over = m_hover;  // the same control in the other panel is not under the pointer
    const std::string tag = "@" + panel;
    if (m_hover.ends_with(tag)) m_hover.resize(m_hover.size() - tag.size());
    else m_hover.clear();
    // A menu opened from one of these panels paints the window while that panel's place is in: it is put back meanwhile.
    const std::string in = m_inBin;
    if (in != panel) swapBin(in), swapBin(panel);
    paintProject(b);
    if (in != panel) swapBin(panel), swapBin(in);
    m_hover = over;
    for (std::size_t i = first; i < m_nextHits.size(); ++i) {
        Hit& h = m_nextHits[i];
        h.id += tag;
        for (auto* act : {&h.down, &h.dbl, &h.right})
            if (*act) *act = [this, panel, run = std::move(*act)](const Mouse& m) { doIn(panel, [&] { run(m); }); };
        if (h.wheel) h.wheel = [this, panel, run = std::move(h.wheel)](float n, unsigned mods) { doIn(panel, [&] { run(n, mods); }); };
    }
}

// ---------------------------------------------------------------- a track's output channels
namespace {
constexpr int kOutLeft = 1, kOutRight = 2;  // qd_track_set_outs
std::string outKey(int side, int channel) { return std::to_string(side) + ":" + std::to_string(channel); }

Json mixerStrip(qd_project* p, qd_id seq, qd_id strip) {
    const auto all = Json::parse(qd_mixer_json(p, seq, 0));
    if (!all) return {};
    const auto& strips = all.value().asArray();
    const auto it = std::ranges::find_if(strips, [strip](const Json& s) { return s.at("id").asU64(0) == strip; });
    return it == strips.end() ? Json{} : *it;
}
}  // namespace

bool Editor::canAssignOuts(qd_id strip) const {
    const Json s = mixerStrip(m_project, m_seq, strip);
    return s.isObject() && s.at("kind").asString() != "mix" && s.at("output").asU64(0) == 0;
}

void Editor::askTrackOuts(qd_id strip) {
    if (!canAssignOuts(strip)) return;
    const Json s = mixerStrip(m_project, m_seq, strip);
    Dialog d;
    d.kind = "track-outs";
    d.w = 340, d.h = 196;
    d.page = std::to_string(strip);
    for (int side = 0; side < 2; ++side) {
        const int given = int(s.at("outs").asArray().at(std::size_t(side)).asInt());
        d.flag[outKey(side, 0)] = (given & kOutLeft) != 0;
        d.flag[outKey(side, 1)] = (given & kOutRight) != 0;
    }
    m_dialog = d;
    m_host.invalidate();
}

// A row for each side of the track, a column for each channel of the mix: a box that is ticked sends the one to the other.
void Editor::paintTrackOuts(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Track Output Channel Assignments");
    static constexpr const char* kSides[] = {"Left", "Right"};
    const float x = card.x + 16, first = card.x + 140, step = 90;
    float y = card.y + 55;
    text("Track", {x, y, 110, 14}, 12, C::textMuted);
    for (int c = 0; c < 2; ++c) text(kSides[c], {first + step * float(c), y, step - 8, 14}, 12, C::textMuted);
    for (int side = 0; side < 2; ++side) {
        y += 30;
        text(kSides[side], {x, y, 110, 14}, 12, C::text);
        for (int c = 0; c < 2; ++c) checkBox("dlg:out:" + outKey(side, c), first + step * float(c), y, d.flag[outKey(side, c)], "");
    }
}

// ---------------------------------------------------------------- the cards
bool Editor::isOptionDialog(std::string_view kind) { return kind == "overlay-settings" || kind == "metadata-display" || kind == "voice-settings" || kind == "track-outs"; }

void Editor::paintOptionDialog(const Rect& card) {
    Dialog& d = *m_dialog;
    const bool overlays = d.kind == "overlay-settings";
    const bool voice = d.kind == "voice-settings";
    const bool outs = d.kind == "track-outs";
    if (outs) paintTrackOuts(card);
    else dialogFrame(card, overlays ? "Overlay Settings" : voice ? "Voice-Over Record Settings" : "Metadata Display");
    const float x = card.x + 16, fx = card.x + 140;
    float y = card.y + 55;
    if (overlays) {
        for (int i = 0; i < 4; ++i, y += 34) {
            text(kCorners[i], {x, y + 5, 118, 14}, 12, C::textMuted);
            choiceField("dlg:corner" + std::to_string(i), {fx, y, card.right() - 16 - fx, 24}, overlayWords(), d.choice["corner" + std::to_string(i)]);
        }
        text("Opacity", {x, y + 5, 118, 14}, 12, C::textMuted);
        numericField("dlg:opacity", {fx, y, 64, 24}, d.text["opacity"], 1, 0, 100, nullptr);
        text("%", {fx + 70, y + 5, 20, 14}, 12, C::textMuted);
    } else if (voice) {
        text("Name", {x, y + 5, 118, 14}, 12, C::textMuted);
        textField("dlg:name", {fx, y, card.right() - 16 - fx, 24}, d.text["name"]);
        y += 34;
        text("Source", {x, y + 5, 118, 14}, 12, C::textMuted);
        const auto inputs = prefChoices("Audio Hardware", "Default input", "");
        const auto at = std::ranges::find(inputs, d.text["device"]);
        d.choice["device"] = at == inputs.end() ? 0 : int(at - inputs.begin());
        choiceField("dlg:device", {fx, y, card.right() - 16 - fx, 24}, inputs, d.choice["device"], [this, inputs](int i) { m_dialog->text["device"] = inputs[std::size_t(i)]; });
        y += 34;
        text("Countdown", {x, y + 5, 118, 14}, 12, C::textMuted);
        numericField("dlg:count", {fx, y, 64, 24}, d.text["count"], 1, 0, 10, nullptr);
        text("seconds", {fx + 72, y + 5, 80, 14}, 12, C::textMuted);
    } else if (!outs) {
        for (const ProjectColumn& c : kProjectColumns) {
            checkBox(std::string("md:") + c.label, x, y, d.flag[c.label], c.label);
            y += 26;
        }
    }
    const auto accept = [this] {
        const Dialog got = *m_dialog;
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        if (got.kind == "metadata-display") {
            std::vector<int> columns = projectColumns();
            std::erase_if(columns, [&](int c) { return std::ranges::any_of(kProjectColumns, [&](const ProjectColumn& p) { return p.index == c && !got.flag.at(p.label); }); });
            for (const ProjectColumn& p : kProjectColumns)
                if (got.flag.at(p.label) && std::ranges::find(columns, p.index) == columns.end()) columns.push_back(p.index);
            return keepColumns(columns);
        }
        if (got.kind == "track-outs") {
            const auto given = [&](int side) { return (got.flag.at(outKey(side, 0)) ? kOutLeft : 0) | (got.flag.at(outKey(side, 1)) ? kOutRight : 0); };
            if (qd_track_set_outs(m_project, m_seq, std::strtoull(got.page.c_str(), nullptr, 10), given(0), given(1)) != 1) m_host.ask("Track Output Channel Assignments", qd_last_error(), 1);
            else edited();
            return;
        }
        if (got.kind == "voice-settings") {
            if (!got.text.at("name").empty()) m_prefs[prefKey("Voice-over", "Name")] = got.text.at("name");
            m_prefs[prefKey("Voice-over", "Count-in")] = got.text.at("count");
            m_prefs[prefKey("Audio Hardware", "Default input")] = got.text.at("device");
            return savePrefs();
        }
        for (int i = 0; i < 4; ++i) m_prefs[prefKey("Panels", std::string("Overlay ") + kCorners[i])] = overlayWords()[std::size_t(got.choice.at("corner" + std::to_string(i)))];
        m_prefs[prefKey("Panels", "Overlay opacity")] = got.text.at("opacity");
        m_prefs[prefKey("Panels", "Overlays")] = true;
        savePrefs();
    };
    d.primary = accept;
    const float by = card.bottom() - 37, ow = buttonWidth("OK", 53, 700), cw = buttonWidth("Cancel", 59, 700);
    dialogButton("dlg:cancel", {card.right() - 16 - cw, by, cw, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
    dialogButton("dlg:ok", {card.right() - 24 - cw - ow, by, ow, 24}, "OK", true, accept);
}

}  // namespace fd

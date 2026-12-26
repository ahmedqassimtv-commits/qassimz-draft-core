// FilmDraft Pro 2027 - what is done to clips and tracks as things: cut, copied, pasted, grouped, deleted, their volume
// pulled on the clip itself; what the timeline shows of them; and the strip under the panels that says what the pointer
// can do and what is being worked on.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "Editor.h"
#include "Style.h"

namespace fd {
std::string timecode(double seconds, double fps);
using namespace draftui;
using qd::Json;
using E = pointer::Edit;

// ---------------------------------------------------------------- clipboard
void Editor::copyClips() {
    if (!m_project || m_selected.empty()) return;
    const std::vector<qd_id> ids(m_selected.begin(), m_selected.end());
    if (std::string s = qd_clips_copy_json(m_project, m_seq, ids.data(), int(ids.size())); !s.empty()) m_clipboard = std::move(s);
}

void Editor::cutClips() {
    copyClips();
    removeSelected(false);
}

// At the playhead, on the tracks that are targeted; the playhead then stands at the end of what was pasted, so pasting
// again puts the next copy after it.
void Editor::pasteClips(bool insert) {
    if (!m_project || m_clipboard.empty() || m_exporting) return;
    qd_id video = 0, audio = 0;
    for (const auto& t : m_tracks) {
        if (!t.target || t.locked) continue;
        if (t.video && !video) video = t.id;
        if (!t.video && !audio) audio = t.id;
    }
    std::vector<qd_id> now(4096);
    const std::vector<ClipView> before = m_clips;
    const std::vector<TrackView> tracks = m_tracks;
    const int n = qd_clips_paste(m_project, m_seq, m_clipboard.c_str(), m_position, video, audio, insert ? 1 : 0, now.data(), int(now.size()));
    if (n < 1) {
        m_host.ask(insert ? "Paste Insert" : "Paste", "The clips were not pasted:\n" + std::string(qd_last_error()), 1);
        return;
    }
    now.resize(std::size_t(std::min<int>(n, int(now.size()))));
    m_selected = {now.begin(), now.end()};
    m_gap = {};
    edited();
    double end = m_position;
    std::vector<Covered::Part> places;
    for (const auto& c : m_clips)
        if (m_selected.count(c.id)) {
            end = std::max(end, c.start + c.duration);
            places.push_back({c.track, c.start, c.start + c.duration});
        }
    if (!insert) {  // what the paste ran over, told apart when it was out of sight
        std::vector<ClipView> after = std::move(m_clips);
        std::vector<TrackView> rows = std::move(m_tracks);
        m_clips = before;
        m_tracks = tracks;
        const Covered c = coveredBy(places, {});
        m_clips = std::move(after);
        m_tracks = std::move(rows);
        if (c.clips) say(coveredText(c));
    }
    seek(end);
}

// ---------------------------------------------------------------- groups
void Editor::withGroups(std::set<qd_id>& ids) const {
    std::set<qd_id> groups;
    for (const auto& c : m_clips)
        if (c.group && ids.count(c.id)) groups.insert(c.group);
    for (const auto& c : m_clips)
        if (c.group && groups.count(c.group)) ids.insert(c.id);
}

bool Editor::anyLinked() const {
    return std::ranges::any_of(m_clips, [this](const ClipView& c) {
        return c.link && m_selected.count(c.id) && std::ranges::any_of(m_clips, [&](const ClipView& o) { return o.id != c.id && o.link == c.link; });
    });
}

// Whether a clip is seen or heard: it is on, its track is not hidden or muted, and no other sound track plays alone.
bool Editor::plays(const ClipView& c) const {
    if (!c.enabled || c.track >= m_tracks.size()) return c.enabled;
    const TrackView& t = m_tracks[c.track];
    return !t.muted && (t.video || t.solo || std::ranges::none_of(m_tracks, [](const TrackView& o) { return !o.video && o.solo; }));
}

void Editor::groupSelected(bool on) {
    const std::vector<qd_id> ids(m_selected.begin(), m_selected.end());
    if (!m_project || ids.empty()) return;
    if (qd_clips_group(m_project, m_seq, ids.data(), int(ids.size()), on ? 1 : 0) != 1) {
        m_host.ask(on ? "Group" : "Ungroup", qd_last_error(), 1);
        return;
    }
    edited();
}

// ---------------------------------------------------------------- tracks
void Editor::deleteTracks(std::vector<qd_id> ids) {
    if (!m_project || ids.empty() || m_exporting) return;
    if (qd_tracks_remove(m_project, m_seq, ids.data(), int(ids.size())) != 1) {
        m_host.ask("Delete Tracks", "The tracks were not deleted:\n" + std::string(qd_last_error()), 1);
        return;
    }
    m_selected.clear();
    m_gap = {};
    edited();
}

void Editor::askDeleteTracks() {
    Dialog d;
    d.kind = "delete-tracks";
    d.w = 300;
    d.h = 158;
    d.title = "Delete Tracks";
    d.flag["video"] = d.flag["audio"] = true;
    m_dialog = d;
    m_host.invalidate();
}

void Editor::acceptDeleteTracks() {
    const bool video = m_dialog->flag["video"], audio = m_dialog->flag["audio"];
    m_dialog.reset();
    std::vector<qd_id> ids;
    for (const bool kind : {true, false}) {
        if (!(kind ? video : audio)) continue;
        std::size_t of = 0;
        std::vector<qd_id> empty;
        for (std::size_t i = 0; i < m_tracks.size(); ++i) {
            if (m_tracks[i].video != kind) continue;
            ++of;
            if (!m_tracks[i].locked && std::none_of(m_clips.begin(), m_clips.end(), [i](const ClipView& c) { return c.track == i; })) empty.push_back(m_tracks[i].id);
        }
        if (empty.size() == of && !empty.empty()) empty.erase(empty.begin());  // one of each kind stays
        ids.insert(ids.end(), empty.begin(), empty.end());
    }
    if (ids.empty()) say(shownText("There are no empty tracks to delete"));
    else deleteTracks(std::move(ids));
    m_host.invalidate();
}

// ---------------------------------------------------------------- what the timeline shows
void Editor::timelineView(float x, float y) {
    std::vector<MenuItem> items;
    const auto row = [&](const char* label, bool fallback = true) {
        MenuItem m;
        m.label = label;
        m.command = std::string("view:") + label;
        m.checked = shows(label, fallback);
        items.push_back(m);
    };
    const auto line = [&] {
        MenuItem m;
        m.separator = true;
        items.push_back(m);
    };
    row("Show Video Thumbnails");
    row("Thumbnails at Both Ends", false);
    row("Thumbnails Along the Clip", false);
    for (std::size_t i = items.size() - 2; i < items.size(); ++i) {
        items[i].enabled = shows("Show Video Thumbnails");
        if (!items[i].enabled) items[i].reason = "Turn on Show Video Thumbnails first.";
    }
    row("Show Opacity Line", false);
    row("Show Video Names");
    row("Show Video Fade Handles");
    line();
    row("Show Audio Waveforms");
    row("Rectified Audio Waveforms");
    row("Logarithmic Waveform Scaling", false);
    row("Dynamic Audio Waveforms");
    row("Show Volume Line");
    row("Show Audio Names", false);
    row("Show Audio Fade Handles");
    row("Show Audio Type Badges");
    row("Show Audio Channel Labels");
    line();
    row("Show Through Edits");
    row("Show FX Badges");
    row("Show Proxy Badges");
    row("Show Clip Durations", false);
    line();
    row("Clips Take the Track's Colour");
    row("Fill Tracks", false);
    line();
    for (const char* label : {"Minimize All Tracks", "Expand All Tracks"}) {
        MenuItem m;
        m.label = m.command = label;
        items.push_back(m);
    }
    for (MenuItem& m : timelineHeightRows()) items.push_back(std::move(m));
    {
        MenuItem m;
        m.label = "Customize Headers";
        m.submenu = true;
        for (const char* what : {"Source Patch", "Toggle Track Lock", "Toggle Sync Lock", "Toggle Track Output", "Solo Track", "Voice-Over Record", "Keyframe Navigator"}) {
            MenuItem b;
            b.label = what;
            b.command = std::string("header:") + what;
            b.checked = headerShows(what);
            m.items.push_back(b);
        }
        items.push_back(m);
    }
    const std::string c = menu(items, x, y);
    if (c.starts_with("heights:")) {
        timelineHeights(c.substr(8));
    } else if (c.starts_with("header:")) {
        m_prefs[prefKey("Track header", c.substr(7))] = !headerShows(c.c_str() + 7);
        savePrefs();
    } else if (c.rfind("view:", 0) == 0) {
        const std::string what = c.substr(5);
        static const std::set<std::string> off{"Logarithmic Waveform Scaling", "Show Audio Names", "Show Clip Durations", "Show Opacity Line", "Fill Tracks", "Thumbnails at Both Ends", "Thumbnails Along the Clip"};
        const bool on = !shows(what.c_str(), !off.count(what));
        m_prefs[prefKey("Timeline view", what)] = on;
        if (on && what == "Thumbnails at Both Ends") m_prefs[prefKey("Timeline view", "Thumbnails Along the Clip")] = false;
        if (on && what == "Thumbnails Along the Clip") m_prefs[prefKey("Timeline view", "Thumbnails at Both Ends")] = false;
        savePrefs();
    } else if (!c.empty()) {
        runShortcut(c);
    }
    m_host.invalidate();
}

// Expand and minimize, and the heights and what the timeline shows, kept under a name.
float& Editor::trackHeight(const TrackView& t) { return m_trackHeights.try_emplace(t.id, t.video ? m_videoHeight : m_audioHeight).first->second; }

std::vector<MenuItem> Editor::timelineHeightRows() const {
    std::vector<MenuItem> rows;
    const auto row = [](std::string label, std::string command) {
        MenuItem m;
        m.label = std::move(label);
        m.command = std::move(command);
        return m;
    };
    const Json& kept = m_prefs.at(prefKey("Timeline view", "Presets"));
    MenuItem gone = row("Delete Preset", "");
    gone.submenu = true;
    if (kept.isObject())
        for (const auto& [name, how] : kept.asObject()) rows.push_back(row(name, "heights:use:" + name)), gone.items.push_back(row(name, "heights:gone:" + name));
    if (!rows.empty()) rows.insert(rows.begin(), MenuItem{}), rows.front().separator = true;
    MenuItem line;
    line.separator = true;
    const bool any = !gone.items.empty();
    rows.push_back(line);
    rows.push_back(row("Save Preset…", "heights:save"));
    if (any) rows.push_back(gone);
    return rows;
}

void Editor::timelineHeights(const std::string& how) {
    const std::string key = prefKey("Timeline view", "Presets");
    Json kept = m_prefs.at(key).isObject() ? m_prefs.at(key) : Json::object();
    const std::string group = prefKey("Timeline view", "");
    if (how == "save") {
        askText("Save Preset", "Timeline " + std::to_string(kept.size() + 1), [this, key, kept, group](const std::string& name) {
            if (name.empty()) return;
            Json one = Json::object(), heights = Json::array(), shown = Json::object();
            for (const TrackView& t : m_tracks) heights.push(double(t.h / S::trackHeight));
            for (const auto& [k, v] : m_prefs.asObject())
                if (k.starts_with(group) && v.isBool()) shown[k] = v;
            one["video"] = double(m_videoHeight), one["audio"] = double(m_audioHeight);
            one["tracks"] = std::move(heights), one["shown"] = std::move(shown);
            Json all = kept;
            all[name] = std::move(one);
            m_prefs[key] = std::move(all);
            savePrefs();
        });
        return;
    }
    if (how.starts_with("gone:")) {
        Json all = Json::object();
        for (const auto& [name, one] : kept.asObject())
            if (name != how.substr(5)) all[name] = one;
        m_prefs[key] = std::move(all);
    } else if (const Json one = kept.at(how.substr(4)); one.isObject()) {
        m_videoHeight = std::clamp(float(one.at("video").asNumber(kOpenTrack)), 0.6f, 6.f);
        m_audioHeight = std::clamp(float(one.at("audio").asNumber(kOpenTrack)), 0.6f, 6.f);
        for (std::size_t i = 0; i < m_tracks.size(); ++i) {
            m_trackHeights.erase(m_tracks[i].id);
            if (i < one.at("tracks").size()) trackHeight(m_tracks[i]) = std::clamp(float(one.at("tracks").asArray()[i].asNumber(1)), 0.6f, 6.f);
        }
        for (const auto& [k, v] : one.at("shown").asObject()) m_prefs[k] = v;
        keepTrackHeights();
    }
    savePrefs();
    m_host.invalidate();
}

// Two clips of one track that meet, from one file, with not a frame missing between them.
bool Editor::throughEdit(const ClipView& a, const ClipView& z) const {
    if (a.track != z.track || a.media.empty() || a.media != z.media || a.reverse || z.reverse || a.remapped || z.remapped) return false;
    if (std::fabs(a.start + a.duration - z.start) > 1e-6 || std::fabs(a.speed - z.speed) > 1e-9) return false;
    return std::fabs(a.sourceIn + a.duration * a.speed - z.sourceIn) < 0.25 / std::max(1.0, m_fps);
}

void Editor::followPlayhead() {
    if (!shows("Selection Follows Playhead", false) || m_drag) return;
    std::set<qd_id> under;
    for (const auto& c : m_clips)
        if (c.track < m_tracks.size() && m_tracks[c.track].target && !m_tracks[c.track].locked && m_position >= c.start && m_position < c.start + c.duration)
            under.insert(c.id);
    if (under == m_selected) return;
    m_selected = std::move(under);
    refresh();
}

// ---------------------------------------------------------------- the strip under the panels
void Editor::say(std::string what) {
    m_said = std::move(what);
    m_saidAt = std::chrono::steady_clock::now();
    m_host.invalidate();
}

std::string Editor::hintText() const {
    if (m_gesture.on && m_gesture.moved && m_gesture.edit == E::Move)
        return m_gesture.swap     ? "Let go to put the clip here and close the place it left; only these tracks move."
               : m_gesture.insert ? "Let go to insert: what is here makes room."
                                  : "Let go to overwrite. Ctrl inserts, Alt copies, Ctrl+Alt swaps.";
    if (m_carried == Carried::Sequence) return m_nestDrops ? "Let go on a track to put the sequence in as one clip. Ctrl inserts." : "Let go on a track to put in the clips of the sequence. Ctrl inserts.";
    if (m_carried == Carried::Media) return "Let go on a track to overwrite, on Source to open, or on an empty timeline to create a sequence. Ctrl inserts, Alt replaces.";
    if (m_carried == Carried::SourceBoth) return "Let go on a track to place Source In..Out (Video + Audio). Ctrl inserts.";
    if (m_carried == Carried::SourceVideo) return "Let go on a video track to place Source video only. Ctrl inserts.";
    if (m_carried == Carried::SourceAudio) return "Let go on an audio track to place Source audio only. Ctrl inserts.";
    if (m_hover == "tl:ruler") return "Drag to move the playhead; Shift goes from edit to edit.";
    if (m_hover != "tl:clips")
        return m_tool == "select" ? "Click to choose, or drag over empty space to choose several. Shift, Alt and Ctrl do more."
             : m_tool == "blade"  ? "Click a clip to cut it. Shift cuts every track."
             : m_tool == "pen"    ? "The pen draws on the picture in Program, and points on the lines of clips."
             : m_tool == "hand"   ? "Drag the timeline to move along it."
             : m_tool == "zoom"   ? "Click to look closer; Alt to step back."
                                  : "Point at a clip in the timeline to see what this tool does there.";
    if (const auto mix = transitionUnder(m_mouse)) return mix->part ? "Drag to change how long the transition is; Shift moves this end alone." : "Drag to move the transition over the cut; Delete takes it off; double-click for its settings.";
    if (const auto end = fadeAt(m_mouse))
        return m_tracks[end->clip->track].video && (end->out ? end->clip->fadeOut : end->clip->fadeIn) <= 0
                   ? "Drag into the clip for the default transition, as long as you pull it; double-click puts it in."
                   : "Drag into the clip to fade it; double-click takes the fade away.";
    if (const auto fast = speedAt(m_mouse))
        return fast->joint >= 0 ? "Drag half of the keyframe for a ramp; Shift moves both halves, Alt holds the frame, Delete removes it."
                                : "Drag the line for the speed of this part. Ctrl-click adds a speed keyframe.";
    if (const auto line = lineAt(m_mouse)) {
        if (line->point >= 0) return "Drag the point; Shift keeps one direction, Ctrl-click bends it, Delete removes it.";
        if (m_tool == "pen") return "Click to add a point, then drag it. Straight or bent: right-click the point.";
        return line->opacity ? "Drag the line for the clip's opacity. Ctrl-click adds a point." : "Drag the line for the clip's volume. Ctrl-click adds a point.";
    }
    switch (editAt(m_mouse)) {
    case E::Move: return "Drag to move. Shift adds to the selection, Alt drags a copy, Ctrl closes the place it leaves.";
    case E::TrimIn: case E::TrimOut: return "Drag to trim. Ctrl moves everything after it too.";
    case E::RippleIn: case E::RippleOut: return "Drag to trim; everything after it follows.";
    case E::Roll: return "Drag to move the cut; nothing else moves.";
    case E::RemixIn: case E::RemixOut: return "Drag to the length the music should have.";
    case E::StretchIn: case E::StretchOut: return "Drag to change the clip's speed to fit.";
    case E::Slip: return "Drag to show another part of the file in the same place.";
    case E::Slide: return "Drag to move the clip; its neighbours take up the difference.";
    case E::NoCut: return "There is no clip here to cut.";
    case E::Cut: return "Click to cut. Shift cuts every track.";
    case E::CutAll: return "Click to cut every track here.";
    case E::Zoom: return "Click to zoom in; Alt zooms out.";
    case E::Pan: return "Drag to move the view.";
    case E::None: return m_tool == "select" ? "Drag to choose clips; click a gap to select it." : "";
    default: return {};
    }
}

void Editor::paintHints(const Rect& r) {
    const auto now = std::chrono::steady_clock::now();
    if (!m_said.empty() && now - m_saidAt > std::chrono::seconds(6)) m_said.clear();
    // On the right, what is being worked on: only things that are really running, with how far they have come.
    std::string work;
    float done = -1;
    for (const auto& [path, w] : m_waves) {
        double seconds = 0, ready = 0;
        if (!w || qd_waveform_status(w.get(), &seconds, &ready, nullptr, nullptr) != 0 || seconds <= 0) continue;
        const auto name = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())).filename().u8string();
        work = shownText("Measuring the sound of") + " " + std::string(reinterpret_cast<const char*>(name.data()), name.size());
        done = float(ready / seconds);
        break;
    }
    if (m_rendering) {
        work = shownText("Rendering previews");
        done = m_renderProgress;
    }
    if (m_voice) {  // how long it has been, and how loud it is coming in
        const double level = qd_audio_capture_level(m_voice->capture.get());
        work = shownText("Recording") + "  " + timecode(std::max(0.0, m_position - m_voice->from), m_fps);
        done = float(std::clamp(1 + 20 * std::log10(std::max(level, 1e-6)) / 60, 0.0, 1.0));
    }
    m_c->fillRect(r, T(C::panel));
    float right = r.right() - 14;
    if (!work.empty()) {
        const Rect bar{right - 90, r.y + r.h / 2 - 1.5f, 90, 3};
        m_c->fillRoundRect(bar, 1.5f, T(C::control));
        m_c->fillRoundRect({bar.x, bar.y, bar.w * std::clamp(done, 0.f, 1.f), bar.h}, 1.5f, T(C::accent));
        const float w = std::min(measure(work, 11) + 2, r.w / 2);
        text(work, {bar.x - 10 - w, r.y, w, r.h}, 11, C::textMuted);
        right = bar.x - 20 - w;
        if (m_work.beside && prefBool("Timeline", kWorkBelow, false)) {
            auto& back = hit({right, r.y, r.right() - right, r.h}, "work:back", Cursor::Hand);
            back.tip = shownText("Show the progress window");
            back.down = [this](const Mouse&) {
                m_prefs[prefKey("Timeline", kWorkBelow)] = false;
                savePrefs();
                m_host.invalidate();
            };
        }
        lookAgain();
    }
    const std::string s = m_said.empty() ? shownText(hintText()) : m_said;
    if (!s.empty()) text(s, {r.x + 14, r.y, std::max(0.f, right - r.x - 14), r.h}, 11.5f, m_said.empty() ? C::textMuted : C::text);
}

}  // namespace fd

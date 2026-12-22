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
using namespace draftui;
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
    row("Show Video Names");
    line();
    row("Show Audio Waveforms");
    row("Rectified Audio Waveforms");
    row("Logarithmic Waveform Scaling", false);
    row("Show Volume Line");
    row("Show Audio Names");
    line();
    row("Clips Take the Track's Colour");
    row("Fill Tracks", false);
    line();
    row("Show Clip Durations", false);
    row("Show Through Edits");
    row("Show FX Badges");
    line();
    for (const char* label : {"Expand All Tracks", "Minimize All Tracks"}) {
        MenuItem m;
        m.label = m.command = label;
        items.push_back(m);
    }
    const std::string c = menu(items, x, y);
    if (c.rfind("view:", 0) == 0) {
        const std::string what = c.substr(5);
        m_prefs[prefKey("Timeline view", what)] = !shows(what.c_str(), what != "Show Clip Durations" && what != "Fill Tracks" && what != "Logarithmic Waveform Scaling");
        savePrefs();
    } else if (!c.empty()) {
        runShortcut(c);
    }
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

// ---------------------------------------------------------------- the volume line
// The line's height is the ear's: the cube root of the gain, with +15 dB at the top and silence at the bottom. 0 dB lies
// a little above the middle, and a pixel is worth about the same loudness anywhere near it.
namespace {
constexpr double kTopDb = 15, kFloorDb = -60;
double heightOf(double db) { return std::pow(10.0, (db - kTopDb) / 60.0); }
}  // namespace

float Editor::volumeLineY(double db, const Rect& clip) const {
    const double h = db <= kFloorDb ? 0 : std::clamp(heightOf(db), 0.0, 1.0);
    return clip.y + 2 + float((1 - h) * double(clip.h - 4));
}

double Editor::volumeAtY(float y, const Rect& clip) const {
    const double h = 1 - std::clamp(double(y - clip.y - 2) / std::max(1.0, double(clip.h - 4)), 0.0, 1.0);
    if (h < heightOf(kFloorDb)) return -96;
    const double db = std::round((kTopDb + 60 * std::log10(h)) * 10) / 10;
    return std::fabs(db) < 0.35 ? 0 : db;  // it holds at 0
}

std::optional<Rect> Editor::volumeLineAt(const Mouse& m, const ClipView** clip) const {
    if (m_tool != "select" || !shows("Show Volume Line")) return std::nullopt;
    const ClipView* c = clipAt(m.x, m.y, m_tlTracks);
    if (!c || c->volumeAnimated || m_tracks[c->track].video || m_tracks[c->track].locked || m_exporting) return std::nullopt;
    const TrackView& t = m_tracks[c->track];
    if (t.h < S::trackHeight) return std::nullopt;
    const float x0 = float(timeToX(c->start)), x1 = float(timeToX(c->start + c->duration)), reach = pointer::edgeReach(x1 - x0);
    if (m.x < x0 + reach || m.x > x1 - reach) return std::nullopt;  // the ends are for trimming
    const Rect wave{x0, m_tlTracks.y + t.y + 14, x1 - x0, t.h - 15};
    if (std::fabs(m.y - volumeLineY(c->volumeDb, wave)) > 3.5f) return std::nullopt;
    if (clip) *clip = c;
    return wave;
}

void Editor::dragVolume(const Mouse& m, const ClipView& c, const Rect& r) {
    const qd_id id = c.id;
    const float off = volumeLineY(c.volumeDb, r) - m.y;
    m_selected = {id};
    m_volumeNow = c.volumeDb;
    refresh();
    startDrag(
        [this, id, r, off, y0 = m.y, last = m.y, at = m.y](const Mouse& mm) mutable {
            at += (mm.y - last) * (mm.mods & ModCtrl ? 0.2f : 1.f);  // Ctrl: five times finer
            last = mm.y;
            const double db = volumeAtY(at + off, r);
            if (std::fabs(at - y0) < 1 || (m_volumeNow && *m_volumeNow == db)) return;
            if (qd_clip_set_volume(m_project, m_seq, id, db, -1) != 1) return;
            m_volumeNow = db;
            edited();
        },
        [this](const Mouse&) { m_volumeNow.reset(); }, Cursor::SizeNS);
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
    if (m_carried == Carried::Media) return "Let go on a track to overwrite. Ctrl inserts, Alt on a clip replaces it.";
    if (m_hover == "tl:ruler") return "Drag to move the playhead; Shift goes from edit to edit.";
    if (m_hover != "tl:clips")
        return m_tool == "select" ? "Click to choose, or drag over empty space to choose several. Shift, Alt and Ctrl do more."
             : m_tool == "blade"  ? "Click a clip to cut it. Shift cuts every track."
             : m_tool == "pen"    ? "The pen is for the lines on clips."
             : m_tool == "hand"   ? "Drag the timeline to move along it."
             : m_tool == "zoom"   ? "Click to look closer; Alt to step back."
                                  : "Point at a clip in the timeline to see what this tool does there.";
    if (volumeLineAt(m_mouse, nullptr)) return "Drag the line for the clip's volume; Ctrl is finer.";
    switch (editAt(m_mouse)) {
    case E::Move: return "Drag to move. Shift adds to the selection, Alt drags a copy, Ctrl closes the place it leaves.";
    case E::TrimIn: case E::TrimOut: return "Drag to trim. Ctrl moves everything after it too.";
    case E::RippleIn: case E::RippleOut: return "Drag to trim; everything after it follows.";
    case E::Roll: return "Drag to move the cut; nothing else moves.";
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
    m_c->fillRect(r, T(C::panel));
    float right = r.right() - 14;
    if (!work.empty()) {
        const Rect bar{right - 90, r.y + r.h / 2 - 1.5f, 90, 3};
        m_c->fillRoundRect(bar, 1.5f, T(C::control));
        m_c->fillRoundRect({bar.x, bar.y, bar.w * std::clamp(done, 0.f, 1.f), bar.h}, 1.5f, T(C::accent));
        const float w = std::min(measure(work, 11) + 2, r.w / 2);
        text(work, {bar.x - 10 - w, r.y, w, r.h}, 11, C::textMuted);
        right = bar.x - 20 - w;
        animatingFor(250);
    }
    const std::string s = m_said.empty() ? shownText(hintText()) : m_said;
    if (!s.empty()) text(s, {r.x + 14, r.y, std::max(0.f, right - r.x - 14), r.h}, 11.5f, m_said.empty() ? C::textMuted : C::text);
}

}  // namespace fd

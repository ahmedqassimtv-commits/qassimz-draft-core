// What an open track's header carries: the keyframes of the line on its clips - step to the one before or after, put one
// under the playhead or take it away - and the microphone, which records onto the track while the sequence plays.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <system_error>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
namespace fs = std::filesystem;

namespace {
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string textOf(const fs::path& p) { const auto u = p.u8string(); return {u.begin(), u.end()}; }
}  // namespace

const Editor::ClipView* Editor::clipUnderPlayhead(std::size_t track) const {
    for (const auto& c : m_clips)
        if (c.track == track && m_position >= c.start - 1e-6 && m_position < c.start + c.duration - 1e-6) return &c;
    return nullptr;
}

std::vector<double> Editor::trackKeys(std::size_t track) const {
    std::vector<double> out;
    for (const auto& c : m_clips) {
        if (c.track != track) continue;
        for (const auto& p : m_tracks[track].video ? c.opacityCurve : c.volumeCurve)
            if (p.time >= -1e-6 && p.time <= c.duration + 1e-6) out.push_back(c.start + p.time);
    }
    std::sort(out.begin(), out.end());
    return out;
}

void Editor::jumpToKey(std::size_t track, int direction) {
    const auto keys = trackKeys(track);
    const double near = 0.25 / std::max(1.0, m_fps);
    if (direction > 0) {
        if (const auto it = std::upper_bound(keys.begin(), keys.end(), m_position + near); it != keys.end()) seek(*it);
    } else if (const auto it = std::lower_bound(keys.begin(), keys.end(), m_position - near); it != keys.begin()) {
        seek(*std::prev(it));
    }
}

void Editor::toggleKey(std::size_t track) {
    const ClipView* c = clipUnderPlayhead(track);
    if (!c || m_tracks[track].locked || m_exporting) return;
    const bool picture = m_tracks[track].video;
    auto points = picture ? c->opacityCurve : c->volumeCurve;
    const double at = std::clamp(onFrame(m_position) - c->start, 0.0, c->duration), near = 0.25 / std::max(1.0, m_fps);
    const std::size_t before = points.size();
    std::erase_if(points, [&](const curve::Point& p) { return std::fabs(p.time - at) < near; });
    if (points.size() == before) curve::put(points, at, curve::valueAt(points, at, picture ? c->opacity : c->volumeDb), near);
    if (setCurve(c->id, picture, points)) edited();
}

void Editor::keysMenu(std::size_t, float x, float y) {
    MenuItem clip, track, line, show;
    clip.label = clip.command = "Clip Volume";
    clip.checked = true;
    track.label = "Track Volume";
    track.enabled = false;
    track.reason = "A track's level does not change over time yet.";
    line.separator = true;
    show.label = show.command = "Show Volume Line";
    show.checked = shows("Show Volume Line");
    if (menu({clip, track, line, show}, x, y) != "Show Volume Line") return;
    m_prefs[prefKey("Timeline view", "Show Volume Line")] = !shows("Show Volume Line");
    savePrefs();
}

void Editor::paintTrackKeys(std::size_t ti, float left, float cy) {
    const TrackView& t = m_tracks[ti];
    int at = 3;
    const auto place = [&](int i) { return Rect{left + S::headerStep(i), cy - 10, S::control, 20}; };
    if (!t.video) {  // what the keyframes are of
        const Rect r = place(at++);
        const std::string id = "trk:keys:" + t.label;
        if (hot(id)) m_c->fillRoundRect(r, 4, T(C::control));
        const float x = r.x + r.w / 2 - 1;
        m_c->strokeRoundRect({x - 3.5f, cy - 5.5f, 7, 11}, 3.5f, 1.3f, T(C::textMuted));
        m_c->fillPolygon({{x + 6, cy + 3}, {x + 10, cy + 3}, {x + 8, cy + 6}}, T(C::textMuted));
        auto& h = hit(r, id, Cursor::Hand);
        h.tip = "Keyframes on the track";
        h.down = [this, ti, r](const Mouse&) { keysMenu(ti, r.x, r.bottom() + 2); };
    }
    const auto keys = trackKeys(ti);
    const double near = 0.25 / std::max(1.0, m_fps);
    const bool before = !keys.empty() && keys.front() < m_position - near, after = !keys.empty() && keys.back() > m_position + near;
    const bool on = std::any_of(keys.begin(), keys.end(), [&](double k) { return std::fabs(k - m_position) < near; });
    const bool can = clipUnderPlayhead(ti) && !t.locked;
    const auto button = [&](const char* what, bool live, const char* tip, const char* why, std::function<void()> act) {
        const Rect r = place(at++);
        const std::string id = std::string("trk:") + what + ":" + t.label;
        if (live && hot(id)) m_c->fillRoundRect(r, 4, T(C::control));
        const float x = r.x + r.w / 2;
        const Color ink = T(live ? C::textMuted : C::textOff);
        if (std::string_view(what) == "key") {
            const std::vector<Canvas::Point> d{{x, cy - 5.5f}, {x + 5.5f, cy}, {x, cy + 5.5f}, {x - 5.5f, cy}, {x, cy - 5.5f}};
            if (on) m_c->fillPolygon({d[0], d[1], d[2], d[3]}, T(C::accent));
            else m_c->polyline(d, 1.3f, ink);
        } else {
            const float s = std::string_view(what) == "prev-key" ? 1.f : -1.f;
            m_c->fillPolygon({{x + 3 * s, cy - 5}, {x + 3 * s, cy + 5}, {x - 3.5f * s, cy}}, ink);
        }
        auto& h = hit(r, id, live ? Cursor::Hand : Cursor::Arrow);
        h.tip = tip;
        if (live) h.down = [act = std::move(act)](const Mouse&) { act(); };
        else h.tipWhy = shownText(why);
    };
    button("prev-key", before, "Previous keyframe", "There is no keyframe that way.", [this, ti] { jumpToKey(ti, -1); });
    button("key", can, "Add or remove a keyframe", "Put the playhead on a clip of this track first.", [this, ti] { toggleKey(ti); });
    button("next-key", after, "Next keyframe", "There is no keyframe that way.", [this, ti] { jumpToKey(ti, 1); });
}

// ---------------------------------------------------------------- voice-over
void Editor::startVoice(std::size_t track) {
    if (m_voice || track >= m_tracks.size() || m_tracks[track].locked || m_exporting || !m_project) return;
    // Beside the project once it is saved; until then with the program's own documents.
    fs::path dir = m_projectPath.empty() ? pathOf(m_host.documentsDir()) / "FilmDraft Pro" : pathOf(m_projectPath).parent_path();
    dir /= "Voice-overs";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path file;
    for (int n = 1; n < 10000; ++n) {
        char name[32];
        std::snprintf(name, sizeof name, "Voice-over %02d.wav", n);
        file = dir / name;
        if (!fs::exists(file, ec)) break;
    }
    Voice v;
    v.capture.reset(qd_audio_capture_create());
    v.track = m_tracks[track].id;
    v.from = m_position;
    v.path = textOf(file);
    // The microphone chosen in Preferences, by the id the engine knows it by. One that is not plugged in any more leaves
    // the computer's own default, and the person is told: a voice recorded by the wrong microphone is found out too late.
    if (const std::string want = prefString("Audio Hardware", "Default input", ""); v.capture && !want.empty() && want != "Default microphone") {
        const auto known = qd::Json::parse(qd_audio_capture_devices_json());
        bool found = false;
        if (known && known.value().isArray())
            for (const auto& d : known.value().asArray())
                if (!found && d.at("name").asString() == want) found = qd_audio_capture_set_device(v.capture.get(), d.at("id").asString().c_str()) == 1;
        if (!found) say(shownText("The chosen microphone is not connected: recording from the default one"));
    }
    if (!v.capture || qd_audio_capture_start(v.capture.get(), v.path.c_str(), 48000, 1) != 1) {
        m_host.ask("Voice-over", shownText("The microphone could not be opened: ") + std::string(qd_last_error()), 1);
        return;
    }
    if (m_src.pb) qd_playback_pause(m_src.pb);
    if (m_pb) qd_playback_play(m_pb, 1.0);
    m_voice = std::move(v);
    animatingFor(500);
}

void Editor::finishVoice(bool keep) {
    if (!m_voice) return;
    Voice v = std::move(*m_voice);
    m_voice.reset();
    qd_audio_capture_stop(v.capture.get());
    if (!keep || !m_project) return;
    if (m_pb) qd_playback_pause(m_pb);
    qd_media_info info{};
    if (!qd_media_probe(v.path.c_str(), &info) || info.duration <= 0) {
        say(shownText("Nothing was recorded"));
        return;
    }
    qd_history_group(m_project, 1, "Voice-over");
    importFiles({v.path});
    qd_id ids[4]{};
    if (qd_edit_overwrite(m_project, m_seq, v.path.c_str(), 0, info.duration, v.from, 0, v.track, ids, 4) < 1) m_host.ask("Voice-over", std::string(qd_last_error()), 1);
    qd_history_group(m_project, 0, nullptr);
    edited();
}

}  // namespace fd

// What an open track's header carries: the keyframes of the line on its clips - step to the one before or after, put one
// under the playhead or take it away - and the microphone, which records onto the track while the sequence plays.
#include <algorithm>
#include <cstdlib>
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
        hoverGround(id, r, 4, C::control);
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
        hoverGround(id, r, 4, C::control, live);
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

// ---------------------------------------------------------------- the mix
// Under the sound tracks, what they end in: its level, which is the mixer's Mix, and the line of it along the time.
void Editor::paintMixRow(const Rect& row) {
    const float hx = row.x + S::trackHeaders(), cy = row.y + row.h / 2;
    m_c->fillRect({row.x, row.y, S::trackHeaders(), row.h}, T(C::panel));
    m_c->fillRect({row.x, row.bottom(), row.w, 1}, T(C::trackLine));
    if (row.bottom() < m_audioLanes.y || row.y > m_audioLanes.bottom()) return;
    if (m_mixStripRev != m_uiRevision || m_mixStripSeq != m_seq || !m_riding.empty()) {
        const auto all = qd::Json::parse(qd_mixer_json(m_project, m_seq, m_position));
        m_mixStrip = all && all.value().isArray() && all.value().size() ? all.value().asArray().back() : qd::Json();
        m_mixStripRev = m_uiRevision;
        m_mixStripSeq = m_seq;
    }
    if (!m_mixStrip.isObject()) return;
    const double db = m_mixStrip.at("volumeDb").asNumber();
    text(shownText("Mix"), {row.x + S::headerStep(2), cy - 7, S::headerStep(3) - S::headerStep(2) + 12, 14}, 11.5f, C::text);
    valueCell("trk:mix", row.x + S::headerStep(3) + 16, cy, std::round(db * 10) / 10, "dB", -60, 15, 0.1, true, [this, strip = m_mixStrip](double v) {
        moveLevel(strip, "volume", v);
        releaseLevel(strip.at("id").asU64(0), {"volume"});
    });
    // Its level along the time: in the middle at 0 dB, on the scale of a clip's own line.
    const float level = std::clamp(cy - float(db) * (row.h / 2 - 4) / (db > 0 ? 15.f : 60.f), row.y + 3, row.bottom() - 3);
    m_c->fillRect({hx, std::round(level), row.right() - hx, 1}, T(C::textOff));
}

// ---------------------------------------------------------------- voice-over
void Editor::startVoice(std::size_t track) {
    if (m_voice || track >= m_tracks.size() || m_tracks[track].locked || m_exporting || !m_project) return;
    if (m_countIn) return m_countIn.reset(), m_host.invalidate();  // pressed again while it counts: not now
    const int wait = std::atoi(prefString("Voice-over", "Count-in", "0").c_str());
    if (wait <= 0) return beginVoice(track);
    m_countIn = CountIn{m_tracks[track].id, std::chrono::steady_clock::now() + std::chrono::seconds(wait)};
    lookAgain();
}

// The seconds before a recording starts, large over the picture.
void Editor::paintCountIn(const Rect& over) {
    if (!m_countIn) return;
    const double left = std::chrono::duration<double>(m_countIn->begins - std::chrono::steady_clock::now()).count();
    if (left <= 0) {
        const qd_id id = m_countIn->track;
        m_countIn.reset();
        m_host.post([this, id] {
            for (std::size_t i = 0; i < m_tracks.size(); ++i)
                if (m_tracks[i].id == id) return beginVoice(i);
        });
        return;
    }
    const float r = 44;
    const Rect disc{over.x + over.w / 2 - r, over.y + over.h / 2 - r, 2 * r, 2 * r};
    m_c->fillRoundRect(disc, r, rgba(0x000000B0));
    m_c->strokeRoundRect(disc, r, 3, T(C::renderRed));
    text(std::to_string(int(std::ceil(left))), {disc.x, disc.y + 22, disc.w, 44}, 38, C::white, 700, 1);
    lookAgain();
}

void Editor::beginVoice(std::size_t track) {
    if (m_voice || track >= m_tracks.size() || m_tracks[track].locked || m_exporting || !m_project) return;
    // Beside the project once it is saved; until then with the program's own documents.
    fs::path dir = m_projectPath.empty() ? pathOf(m_host.documentsDir()) / "FilmDraft Pro" : pathOf(m_projectPath).parent_path();
    dir /= "Voice-overs";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path file;
    for (int n = 1; n < 10000; ++n) {
        char number[16];
        std::snprintf(number, sizeof number, " %02d.wav", n);
        file = dir / pathOf(prefString("Voice-over", "Name", "Voice-over") + number);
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
    lookAgain();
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

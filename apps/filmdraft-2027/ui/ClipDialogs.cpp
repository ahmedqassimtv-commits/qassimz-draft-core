// FilmDraft Pro 2027 - the clip dialogs of the boards ClipDialogs and ClipDialogs2: Clip Speed / Duration,
// Audio Gain, Nested Sequence Name, Create Proxies and Export Frame. Each opens from its menu command, works on
// the selected clips (or the selected media, or the playhead) and makes its change through the SDK.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
std::string lastError() {
    const char* e = qd_last_error();
    return e && *e ? e : "unknown error";
}
std::string fixed1(double v, bool sign = false) {
    char s[32];
    std::snprintf(s, sizeof s, sign ? "%+.1f" : "%.1f", v);
    return s;
}
std::string tcText(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps)));
    const long long fr = std::llround(std::max(0.0, seconds) * fps);
    char s[64];
    std::snprintf(s, sizeof s, "%02lld:%02lld:%02lld:%02lld", fr / (3600LL * f), fr / (60LL * f) % 60, fr / f % 60, fr % f);
    return s;
}
}  // namespace

// The open sequence's name, as the engine reports it.
std::string Editor::timelineName() const {
    if (!m_project || m_seq == 0) return {};
    const std::string req = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\"}}";
    const auto r = Json::parse(qd_bridge_call(m_project, req.c_str(), "project.read"));
    if (!r || !r.value().at("result").isObject()) return {};
    const Json& n = r.value().at("result").at("name");
    return n.isString() ? n.asString() : std::string();
}

Json Editor::clipState(qd_id clip) const {
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                          std::to_string(clip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    return r && r.value().at("result").isObject() ? r.value().at("result") : Json::object();
}

// The loudest sample of a clip's part of its media, in dBFS (before the clip's own gain), or -inf.
double Editor::clipPeakDb(qd_id clip) const {
    for (const auto& c : m_clips) {
        if (c.id != clip || c.media.empty()) continue;
        constexpr int kFine = 100;
        const double kPerSecond = kFine * fileSeconds(c.media);  // points in a second as the project reads the file
        const int points = std::max(1, int(std::ceil((c.sourceIn + c.duration) * kPerSecond)) + 1);
        std::vector<float> peaks(std::size_t(points), 0.f);
        const int n = qd_media_waveform(c.media.c_str(), kFine, peaks.data(), points);
        if (n <= 0) return -INFINITY;
        const int from = std::clamp(int(c.sourceIn * kPerSecond), 0, n), to = std::clamp(int((c.sourceIn + c.duration) * kPerSecond) + 1, from, n);
        float peak = 0;
        for (int i = from; i < to; ++i) peak = std::max(peak, std::fabs(peaks[std::size_t(i)]));
        return peak > 0 ? 20.0 * std::log10(double(peak)) : -INFINITY;
    }
    return -INFINITY;
}

void Editor::radio(const std::string& id, float x, float y, bool on, std::string_view label, std::function<void()> pick) {
    const Rect r{x, y, 14, 14};
    const float t = m_flow.to(id + "/on", on ? 1.f : 0.f);
    {
        const Pressed press(*this, id, r);
        if (t < 1) m_c->strokeRoundRect(r, 7, kFieldBorder, T(lit(id, ControlInk::inkOver, ControlInk::ink)));
        if (t > 0) {
            m_c->pushMoved({.about = r, .opacity = t});
            m_c->strokeRoundRect(r, 7, 5, T(C::accent));
            m_c->popMoved();
        }
    }
    const float labelX = kSmall.box + kSmall.boxGap;
    text(label, {x + labelX, y, 400, 14}, kSmall.font, lit(id, ControlInk::inkOver, ControlInk::ink));
    auto& h = hit({x, y - 5, labelX + measure(label, 12), kSmall.height}, id);
    h.gives = true;
    h.down = [pick = std::move(pick)](const Mouse&) { if (pick) pick(); };
}

// Edit > Copy: Premiere's Copy is what Paste Attributes pastes from, so this keeps the selected clip's attributes as
// the engine reports them. It is deliberately not a clip on the clipboard: nothing here pastes a clip, and the
// whole-clip clipboard (Cut/Paste) is a separate piece of work.
void Editor::copyAttributes() {
    if (!m_project || m_seq == 0 || m_selected.empty()) return;
    const qd_id clip = *m_selected.begin();  // with several selected, the first, as Premiere copies the topmost
    const Json st = clipState(clip);
    if (!st.isObject()) return;
    m_attrClip.filled = true;
    m_attrClip.sequence = m_seq;
    m_attrClip.clip = clip;
    m_attrClip.name = st.at("name").isString() ? st.at("name").asString() : std::string();
    m_attrClip.attrs = st;
    m_host.invalidate();
}

// Sequence > Create Multi-Camera Source Sequence: one video track per selected clip, every angle at 0 and the same
// length, so the multicam view's keys can switch between them. The engine gains qd_track_remove for exactly this:
// a sequence must end up with one video track per angle, not three with two of them empty.
void Editor::createMulticam(const std::string& sequenceName) {
    if (!m_project || m_seq == 0 || m_selected.size() < 2) return;
    const qd_id source = m_seq;
    const std::string req = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(source) + "\"}}";
    const auto r = Json::parse(qd_bridge_call(m_project, req.c_str(), "project.read"));
    if (!r || !r.value().at("result").isObject()) return;
    const Json& tl = r.value().at("result");
    const int w = int(tl.at("width").asNumber(1920)), h = int(tl.at("height").asNumber(1080));
    const double fps = tl.at("fps").asNumber(25.0);
    const std::string name = sequenceName.empty()
                                 ? (tl.at("name").isString() ? tl.at("name").asString() : std::string("Sequence")) + " Multicam"
                                 : sequenceName;
    // An angle is the clip the user cut: it is copied into the new sequence, so its own source, effects and speed
    // come with it. Nothing here reads the clip's kind, which is why a generated angle works as well as footage.
    std::vector<std::pair<qd_id, double>> angles;  // the clip, and its length
    std::vector<std::string> cameras;
    for (const qd_id id : m_selected)
        for (const ClipView& c : m_clips)
            if (c.id == id) cameras.push_back(m_cameraNames == 1 ? c.name : m_cameraNames == 2 ? (m_tracks[c.track].name.empty() ? m_tracks[c.track].label : m_tracks[c.track].name) : "Camera " + std::to_string(cameras.size() + 1));
    for (qd_id c : m_selected) {
        const Json st = clipState(c);
        if (!st.isObject()) return;
        const double length = st.at("duration").asNumber(0.0);
        if (length <= 0) return;
        angles.push_back({c, length});
    }
    double shortest = angles.front().second;
    for (const auto& a : angles) shortest = std::min(shortest, a.second);
    createSequence(name, w, h, int(std::llround(fps * 1000)), 1000);
    if (m_seq == source) return;  // the new sequence did not open
    const qd_id made = m_seq;
    // Exactly one video track per angle: add what is missing, take away what is spare.
    std::vector<qd_id> videoTracks;
    const auto tracksJson = Json::parse(qd_sequence_tracks_json(m_project, made));
    if (tracksJson && tracksJson.value().isArray())
        for (const Json& t : tracksJson.value().asArray())
            if (t.at("kind").asString() == "video") {
                const Json& id = t.at("id");
                videoTracks.push_back(id.isString() ? std::strtoull(id.asString().c_str(), nullptr, 10) : qd_id(id.asNumber()));
            }
    while (videoTracks.size() < angles.size()) videoTracks.push_back(qd_track_add(m_project, made, QD_TRACK_VIDEO));
    for (std::size_t i = angles.size(); i < videoTracks.size(); ++i) qd_track_remove(m_project, made, videoTracks[i]);
    videoTracks.resize(angles.size());
    for (std::size_t i = 0; i < angles.size(); ++i) {
        qd_clip_add_copy(m_project, source, angles[i].first, made, videoTracks[i], 0.0, shortest);
        if (i < cameras.size()) qd_track_rename(m_project, made, videoTracks[i], cameras[i].c_str());
    }
    m_multicam.renderedAt = -1;
    edited();
}

// The audio track a clip sits on, or 0 when the clip is not on an audio track (or is not in the view yet).
qd_id Editor::trackOfClip(qd_id clip) const {
    for (const auto& c : m_clips)
        if (c.id == clip && c.track < m_tracks.size() && !m_tracks[c.track].video) return m_tracks[c.track].id;
    return 0;
}

// One audio track, or one clip, whatever else plays with it.
double Editor::measureTrackLufs(qd_id track, bool& ok, qd_id clip) {
    ok = false;
    if (!m_project || m_seq == 0) return 0;
    const char* found = qd_sound_measure_json(m_project, m_seq, track, clip, !clip && m_in >= 0 ? m_in : 0.0, !clip && m_out > m_in ? m_out : 0.0, nullptr, nullptr);
    const auto read = found ? Json::parse(found) : qd::Result<Json>(qd::makeError("silence"));
    ok = read && read.value().at("integrated").isNumber();
    return ok ? read.value().at("integrated").asNumber() : 0;
}

// Clip > Audio Options > Auto Ducking: while the other audio tracks are talking, this clip goes down to the level
// the dialog asks for and comes back to its own level when they stop. The key is measured as momentary loudness
// (400 ms window) across the clip, with this track muted for the moment it takes and unmuted straight after, the
// same way Normalize Mix Track measures one track. The result is volume keyframes on the clip, so the ducking can
// be seen and adjusted in Effect Controls instead of being a hidden switch.
bool Editor::autoDuck(double level, double under, double fade, std::string& why) {
    if (!m_project || m_seq == 0 || m_selected.empty()) { why = "select a clip on an audio track first"; return false; }
    const qd_id clip = *m_selected.begin();
    const qd_id track = trackOfClip(clip);
    if (!track) { why = "select a clip on an audio track first"; return false; }
    if (!std::isfinite(level) || level < -96.0 || level > 15.0) { why = "The ducking level must be between -96 and 15 dB."; return false; }
    if (!std::isfinite(under) || under < -70.0 || under > 0.0) { why = "The threshold must be between -70 and 0 LUFS."; return false; }
    if (!std::isfinite(fade) || fade < 0.0 || fade > 2.0) { why = "The fade must be between 0 and 2 seconds."; return false; }
    const Json st = clipState(clip);
    const double start = st.at("start").asNumber(0), duration = st.at("duration").asNumber(0);
    const double base = st.at("volumeDb").asNumber(0);
    if (duration <= 0) { why = "The clip has no length."; return false; }
    const Json& existing = st.at("keyframes").at("volume");
    if (existing.isArray() && !existing.asArray().empty()) {
        why = "This clip's volume is already keyframed: clear its volume keyframes first, so this does not write over them.";
        return false;
    }
    // The key is what the *other* audio tracks play, so this track is the one muted for the measurement: the
    // opposite of Normalize Mix Track, which measures this track and mutes the rest.
    bool wasMuted = false;
    for (const auto& t : m_tracks)
        if (!t.video && t.id == track) wasMuted = t.muted;
    if (!wasMuted && qd_track_hold_level(m_project, m_seq, track, "volume", -96, 1) != 1) { why = lastError(); return false; }
    const std::string envJson = qd_sequence_loudness_envelope_json(m_project, m_seq, start, start + duration, 0.05);
    if (!wasMuted) qd_track_hold_level(m_project, m_seq, track, "volume", 0, 0);
    const auto env = Json::parse(envJson);
    if (!env || !env.value().at("lufs").isArray()) { why = lastError().empty() ? "The other tracks could not be measured." : lastError(); return false; }
    const Json& lufs = env.value().at("lufs");
    const double hop = env.value().at("hop").asNumber(0.05);
    const double from = env.value().at("from").asNumber(start);
    const std::size_t n = lufs.asArray().size();
    std::vector<char> ducked(n, 0);
    std::size_t ducks = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const Json& v = lufs.asArray().at(i);
        if (v.isNumber() && v.asNumber() >= under) { ducked[i] = 1; ++ducks; }
    }
    if (ducks == 0) {
        why = "Nothing on the other audio tracks went above " + fixed1(under) + " LUFS: there is nothing to duck under.";
        return false;
    }
    // The keyframes. A volume property interpolates between neighbouring keyframes, so a level that has to hold needs
    // a keyframe at both ends of the hold: one at the start of the run, one where the fade to the next level begins.
    // Consecutive readings of the same state are one run; a run shorter than the fade is not a duck, so it is dropped.
    struct Run {
        double from = 0, to = 0, level = 0;
    };
    std::vector<Run> runs;
    for (std::size_t i = 0; i < n; ++i) {
        const double at = from + hop * double(i + 1) - start;  // clip-local time of this reading
        if (at <= 0 || at >= duration) continue;
        const double lv = ducked[i] ? level : base;
        if (!runs.empty() && std::fabs(runs.back().level - lv) < 0.05) {
            runs.back().to = at;
            continue;
        }
        runs.push_back({at, at, lv});
    }
    const double minRun = std::max(fade, hop * 2);
    std::vector<Run> kept;
    for (const Run& r : runs) {
        if (r.to - r.from < minRun && !kept.empty() && std::fabs(kept.back().level - r.level) > 0.05) continue;
        if (!kept.empty() && std::fabs(kept.back().level - r.level) < 0.05) {
            kept.back().to = r.to;
            continue;
        }
        kept.push_back(r);
    }
    if (kept.empty()) { why = "Nothing on the other audio tracks was above " + fixed1(under) + " LUFS for long enough to duck under."; return false; }
    if (kept.front().from > 0) kept.insert(kept.begin(), {0.0, kept.front().from, base});
    if (kept.back().to < duration) kept.push_back({kept.back().to, duration, base});
    std::vector<std::pair<double, double>> keys;  // (clip-local time, level), ascending
    auto addKey = [&](double at, double db) {
        at = std::clamp(at, 0.0, duration);
        if (!keys.empty() && at < keys.back().first) at = keys.back().first;
        if (!keys.empty() && std::fabs(keys.back().first - at) < 1e-6) { keys.back().second = db; return; }
        keys.push_back({at, db});
    };
    for (std::size_t k = 0; k < kept.size(); ++k) {
        const Run& r = kept[k];
        const double before = k == 0 ? r.level : kept[k - 1].level;
        if (std::fabs(r.level - before) > 0.05) {
            addKey(r.from - fade, before);
            addKey(r.from, r.level);
        } else if (k == 0) {
            addKey(0.0, r.level);
        }
        addKey(r.to - (k + 1 < kept.size() ? fade : 0.0), r.level);
    }
    for (const auto& [at, db] : keys)
        if (qd_clip_set_volume(m_project, m_seq, clip, std::clamp(db, -96.0, 15.0), at) != 1) { why = lastError(); return false; }
    edited();
    return true;
}

void Editor::measureSound(int what) {
    if (m_rendering || m_exporting || !m_project || !m_seq) return;
    qd_id clip = 0, track = 0;
    for (const auto& c : m_clips)
        if (!clip && m_selected.count(c.id) && trackOfClip(c.id)) clip = c.id, track = trackOfClip(c.id);
    if (!clip) what = 2;
    const auto found = std::make_shared<std::string>();
    const double from = what && m_in >= 0 ? m_in : 0, to = what && m_out > std::max(0.0, m_in) ? m_out : 0;
    runWork("Measure Loudness", m_seqName, [this, p = m_project, seq = m_seq, clip = what == 0 ? clip : 0, track = what == 1 ? track : 0, from, to, end = m_duration, found](const std::function<void(double)>& tell) {
        struct Told { Editor* ed; const std::function<void(double)>* tell; } told{this, &tell};
        const auto pass = [](double v, void* user) {
            const auto* t = static_cast<const Told*>(user);
            (*t->tell)(v);
            return t->ed->m_workCancel ? 0 : 1;
        };
        const char* got = qd_sound_measure_json(p, seq, track, clip, from, from > 0 && to <= from ? end : to, pass, &told);
        if (got) *found = got;
        return got ? std::string() : std::string(qd_last_error());
    }, [this, what, found](const std::string& why) {
        if (m_workCancel) return;
        if (!why.empty()) return void(m_host.ask("Measure Loudness", why, 1));
        const auto read = Json::parse(*found);
        if (!read) return;
        Dialog d;
        d.kind = "measured", d.w = 340, d.h = 320;
        d.choice["what"] = what;
        for (const char* k : {"integrated", "range", "momentary", "shortTerm", "truePeak", "samplePeak", "rms"}) {
            const Json& v = read.value().at(k);
            d.text[k] = v.isNumber() ? fixed1(v.asNumber()) : "-∞";
        }
        m_dialog = std::move(d);
        m_host.invalidate();
    });
}

void Editor::openClipDialog(const std::string& kind) {
    if (isToolDialog(kind)) return void(openToolDialog(kind));
    Dialog d;
    d.kind = kind;
    std::vector<qd_id> sel(m_selected.begin(), m_selected.end());
    if (kind == "speed") {
        if (sel.empty()) return;
        const Json c = clipState(sel.front());
        d.w = 380;
        d.h = 296;
        d.text["speed"] = fixed1(c.at("speed").asNumber(1.0) * 100.0);
        if (d.text["speed"].size() > 2 && d.text["speed"].substr(d.text["speed"].size() - 2) == ".0") d.text["speed"].resize(d.text["speed"].size() - 2);
        d.flag["reverse"] = c.at("reverse").isBool() && c.at("reverse").asBool();
        d.flag["pitch"] = true;
        d.flag["ripple"] = true;
        d.choice["interp"] = int(c.at("frameInterpolation").asNumber(0));
    } else if (kind == "gain") {
        if (sel.empty()) return;
        d.w = 340;
        d.h = 338;
        d.choice["mode"] = 1;  // the board's choice: Adjust gain by
        d.text["set"] = fixed1(clipState(sel.front()).at("volumeDb").asNumber(0));
        d.text["adjust"] = "+3.0";
        d.text["max"] = "-3.0";
        double peak = -INFINITY;
        for (qd_id c : sel) peak = std::max(peak, clipPeakDb(c) + clipState(c).at("volumeDb").asNumber(0));
        d.text["peak"] = std::isfinite(peak) ? fixed1(peak) + " dB" : "—";
    } else if (kind == "nest") {
        if (sel.empty()) return;
        d.w = 360;
        d.h = 182;
        d.text["name"] = "Nested Sequence " + std::to_string(int(std::count_if(m_media.begin(), m_media.end(), [](const MediaView&) { return true; })) + 1);
        typeWhenOpen("dlg:name", d.text["name"]);
    } else if (kind == "multicam") {
        if (m_selected.size() < 2) return;
        m_multicamSource = m_seq;
        d.w = 420;
        d.h = 228;
        d.choice["names"] = 0;
        const std::string seqName = timelineName();
        d.text["name"] = (seqName.empty() ? std::string("Sequence") : seqName) + " Multicam";
        typeWhenOpen("mc:name", d.text["name"]);
    } else if (kind == "normalize-track") {
        if (sel.empty()) return;
        bool ok = false;
        const double measured = measureTrackLufs(trackOfClip(sel.front()), ok);
        if (!ok || !std::isfinite(measured)) {
            m_host.ask("Normalize Mix Track", "This track has no sound to measure.", 1);
            return;
        }
        d.w = 420;
        d.h = 168;
        d.text["target"] = "-23.0";
        d.text["measured"] = fixed1(measured);
        d.text["track"] = std::to_string(trackOfClip(sel.front()));  // ids are 64-bit: d.choice holds ints
    } else if (kind == "auto-duck") {
        if (sel.empty() || !trackOfClip(sel.front())) return;
        d.w = 460;
        d.h = 212;
        d.text["level"] = "-15.0";   // where the clip goes while the other tracks are talking
        d.text["under"] = "-40.0";   // what counts as talking: momentary loudness at or above this
        d.text["fade"] = "0.15";
    } else if (kind == "paste-attrs") {
        if (sel.empty() || !m_attrClip.filled) return;
        d.w = 380;
        d.h = std::min(m_h - 60, 46 + 8 + float(attrRows(true).size()) * kAttrRow + 82);
        m_attrScroll = 0;
        // Everything the clipboard carries is pasted unless it is unticked: that is what Paste Attributes is for.
        for (const char* k : {"motion", "opacity", "effects", "timeremap", "volume", "audioeffects", "times"}) d.flag[k] = true;
    } else if (kind == "remove-attrs") {
        if (sel.empty()) return;
        d.w = 380;
        d.h = std::min(m_h - 60, 46 + 8 + float(attrRows(false).size()) * kAttrRow + 46);
        m_attrScroll = 0;
        for (const char* k : {"motion", "opacity", "effects", "timeremap", "volume", "audioeffects"}) d.flag[k] = false;
    } else if (kind == "proxies") {
        std::vector<std::string> paths;
        for (const auto& m : m_media)
            if (m.hasVideo && !m.still) paths.push_back(m.path);
        if (m_selectedMedia >= 0 && std::size_t(m_selectedMedia) < m_media.size()) paths = {m_media[std::size_t(m_selectedMedia)].path};
        if (paths.empty()) return;
        d.w = 380;
        d.h = 366;
        d.choice["format"] = 0;
        d.choice["preset"] = 0;
        d.choice["dest"] = 0;
        d.text["count"] = std::to_string(paths.size());
        d.text["dir"] = "";
    } else if (kind == "export-frame") {
        if (!m_project || !m_seq) return;
        d.w = 420;
        d.h = 236;
        std::string tc = tcText(m_position, m_fps);
        std::replace(tc.begin(), tc.end(), ':', '_');
        d.text["name"] = m_seqName + "_" + tc;
        d.choice["format"] = 0;
        const std::filesystem::path base = m_projectPath.empty() ? std::filesystem::path(m_host.settingsDir()) : std::filesystem::path(m_projectPath).parent_path();
        d.text["path"] = base.string();
        d.flag["import"] = true;
    } else if (kind == "sync") {
        if (sel.size() < 2) return;
        d.w = 380;
        d.h = 226;
        d.flag["drift"] = true;
        d.h = 254;
        d.choice["by"] = 3;  // the sound: what two cameras of one scene have in common
    } else if (kind == "frame-hold") {
        qd_id clip = 0;
        for (const ClipView& c : m_clips)
            if (!clip && m_selected.count(c.id) && m_tracks[c.track].video) clip = c.id;
        if (!clip) return;
        const Json c = clipState(clip);
        const bool held = c.contains("frameHold");
        d.w = 380;
        d.h = 226;
        d.flag["on"] = true;
        d.flag["filters"] = held && c.at("frameHold").at("filters").asBool();
        d.choice["at"] = 4;
        for (const ClipView& v : m_clips)
            if (v.id == clip) {
                const double here = std::clamp(m_position, v.start, v.start + v.duration);
                d.text["seqTime"] = tcText(here, m_fps);
                d.text["srcTime"] = tcText(v.sourceIn + (here - v.start) * std::fabs(v.speed), m_fps);
            }
        d.text["clip"] = std::to_string(clip);
    } else if (kind == "guide") {
        if (!m_seq) return;
        d.w = 340;
        d.h = 172;
        d.choice["way"] = 0;
        d.text["at"] = "50";
    } else {
        return;
    }
    m_dialog = d;
    m_host.invalidate();
}

// What Paste Attributes and Remove Attributes list: what every clip has, and each effect by its name - of the clip that was
// copied, or of all that are chosen.
std::vector<Editor::AttrRow> Editor::attrRows(bool pastes) const {
    std::vector<Json> from;
    if (pastes) from.push_back(m_attrClip.attrs);
    else
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) from.push_back(clipState(c.id));
    bool picture = false, sound = false;
    std::vector<AttrRow> seen, heard;
    for (const Json& one : from)
        for (const bool ofSound : {false, true}) {
            const Json& list = one.at(ofSound ? "audioEffects" : "effects");
            if (list.isArray())
                for (const Json& e : list.asArray()) {
                    const std::string type = e.at("type").asString();
                    const std::string key = pastes ? "fx:" + e.at("id").asString() : "rx:" + type;
                    auto& rows = ofSound ? heard : seen;
                    if (std::ranges::none_of(rows, [&](const AttrRow& r) { return r.key == key; }))
                        rows.push_back({key, e.at("name").asString().empty() ? type : e.at("name").asString(), ofSound ? "audioeffects" : "effects", true});
                }
        }
    const auto isPicture = [this](qd_id id) {
        const auto c = std::ranges::find(m_clips, id, &ClipView::id);
        return c != m_clips.end() && c->track < m_tracks.size() && m_tracks[c->track].video;
    };
    for (const qd_id id : pastes ? std::set<qd_id>{m_attrClip.clip} : m_selected) (isPicture(id) ? picture : sound) = true;
    if (!picture && !sound) picture = sound = true;
    std::vector<AttrRow> rows{{"", "Video Attributes", "", true}, {"motion", "Motion", "", picture}, {"opacity", "Opacity", "", picture}, {"timeremap", "Time Remapping", "", true}, {"effects", "Video Effects", "", !seen.empty()}};
    rows.insert(rows.end(), seen.begin(), seen.end());
    rows.push_back({"", "Audio Attributes", "", true});
    rows.push_back({"volume", "Volume", "", true});
    rows.push_back({"audioeffects", "Audio Effects", "", !heard.empty()});
    rows.insert(rows.end(), heard.begin(), heard.end());
    return rows;
}

// An effect goes with the row of all of them until it is told apart.
bool Editor::attrOn(const AttrRow& r) const {
    const auto on = [&](const std::string& key) { const auto f = m_dialog->flag.find(key); return f != m_dialog->flag.end() && f->second; };
    return r.of.empty() ? on(r.key) : on(r.of) || on(r.key);
}

void Editor::setAttr(const AttrRow& r, bool now) {
    auto& flag = m_dialog->flag;
    std::vector<AttrRow> kin;
    for (const AttrRow& o : attrRows(m_dialog->kind == "paste-attrs"))
        if (!o.of.empty() && o.of == (r.of.empty() ? r.key : r.of)) kin.push_back(o);
    if (r.of.empty()) {
        flag[r.key] = now;
        for (const AttrRow& o : kin) flag[o.key] = false;
        return;
    }
    if (std::exchange(flag[r.of], false))
        for (const AttrRow& o : kin) flag[o.key] = true;
    flag[r.key] = now;
    if (std::ranges::all_of(kin, [&](const AttrRow& o) { return flag[o.key]; })) {
        flag[r.of] = true;
        for (const AttrRow& o : kin) flag[o.key] = false;
    }
}

void Editor::paintClipDialog(const Rect& card) {
    Dialog& d = *m_dialog;
    if (isToolDialog(d.kind)) return paintToolDialog(card);
    const float by = card.bottom() - 37;
    auto cancel = [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; };
    auto unit = [this](const std::string& s, float x, float y) { text(s, {x, y, 30, 14}, 12, C::textFaint); };
    if (d.kind == "speed") {
        dialogFrame(card, "Clip Speed / Duration");
        text("Speed", {card.x + 16, card.y + 60, 70, 14}, 12, C::textMuted);
        numericField("dlg:speed", {card.x + 94, card.y + 55, 70, 24}, d.text["speed"], 1, 1, 10000, nullptr);
        unit("%", card.x + 170, card.y + 60);
        // Duration follows the speed (the clip keeps its source range)
        double dur = 0;
        for (const auto& c : m_clips)
            if (!m_selected.empty() && c.id == *m_selected.begin()) {
                const double now = clipState(c.id).at("speed").asNumber(1.0);
                const double pct = std::atof(d.text["speed"].c_str());
                dur = pct > 0 ? c.duration * now * 100.0 / pct : 0;
            }
        text("Duration", {card.x + 16, card.y + 92, 70, 14}, 12, C::textMuted);
        text(tcText(dur, m_fps), {card.x + 94, card.y + 92, 120, 14}, 12, C::accent, 400, 0, true);
        checkBox("dlg:reverse", card.x + 16, card.y + 123, d.flag["reverse"], "Reverse speed");
        checkBox("dlg:pitch", card.x + 16, card.y + 153, d.flag["pitch"], "Maintain audio pitch");
        checkBox("dlg:ripple", card.x + 16, card.y + 183, d.flag["ripple"], "Ripple edit, shifting trailing clips");
        text("Time interpolation", {card.x + 16, card.y + 214, 120, 14}, 12, C::textMuted);
        choiceField("dlg:interp", {card.x + 134, card.y + 209, 230, 24}, {"Frame sampling", "Frame blending", "Optical flow"}, d.choice["interp"]);
        dialogButton("dlg:reset", {card.x + 16, by, std::max(51.0f, std::ceil(measure("Reset", 12)) + 20), 24}, "Reset", false, [this] {
            m_dialog->text["speed"] = "100";
            m_dialog->flag["reverse"] = false;
            m_dialog->choice["interp"] = 0;
        });
    } else if (d.kind == "gain") {
        dialogFrame(card, "Audio Gain");
        const char* keys[] = {"set", "adjust", "max"};
        const char* labels[] = {"Set gain to", "Adjust gain by", "Normalize max peak to", "Normalize all peaks to"};
        for (int i = 0; i < 4; ++i) {
            const float y = card.y + 56 + float(i) * 56;
            radio("dlg:gain" + std::to_string(i), card.x + 16, y, d.choice["mode"] == i, labels[i], [this, i] { m_dialog->choice["mode"] = i; });
            if (i == 3) continue;  // the board has no field under the last choice: both normalizes use the level above
            numericField(std::string("dlg:") + keys[i], {card.x + 38, y + 23, 70, 24}, d.text[keys[i]], 0.1, -96, 96, nullptr);
            unit("dB", card.x + 114, y + 28);
        }
        m_c->fillRect({card.x + 16, card.y + 251, card.w - 32, 1}, T(C::fieldRing));
        text("Peak amplitude", {card.x + 16, card.y + 265, 150, 14}, 12, C::textMuted);
        text(d.text["peak"], {card.right() - 116, card.y + 265, 100, 14}, 12, C::textStrong, 400, 2);
    } else if (d.kind == "sync") {
        dialogFrame(card, "Synchronize Clips");
        const char* ways[] = {"Clip Start", "Clip End", "Clip Marker", "Audio"};
        for (int i = 0; i < 4; ++i)
            radio("dlg:sync" + std::to_string(i), card.x + 16, card.y + 56 + float(i) * 28, d.choice["by"] == i, ways[i], [this, i] { m_dialog->choice["by"] = i; });
        checkBox("dlg:drift", card.x + 38, card.y + 56 + 4 * 28, d.flag["drift"], "Correct Drift", d.choice["by"] == 3);
    } else if (d.kind == "frame-hold") {
        dialogFrame(card, "Frame Hold Options");
        checkBox("dlg:on", card.x + 16, card.y + 56, d.flag["on"], "Hold On");
        const int at = d.choice["at"];
        choiceField("dlg:at", {card.x + 134, card.y + 51, at < 2 ? 130.f : 230.f, 24}, {"Source Timecode", "Sequence Timecode", "In Point", "Out Point", "Playhead"}, d.choice["at"]);
        if (at < 2) textField("dlg:time", {card.x + 272, card.y + 51, 92, 24}, d.text[at ? "seqTime" : "srcTime"]);
        checkBox("dlg:filters", card.x + 16, card.y + 92, d.flag["filters"], "Hold Filters");
        text("The sound plays on.", {card.x + 16, card.y + 126, card.w - 32, 14}, 11, C::textFaint);
    } else if (d.kind == "guide") {
        dialogFrame(card, "Add Guide");
        text("Orientation", {card.x + 16, card.y + 60, 100, 14}, 12, C::textMuted);
        choiceField("dlg:way", {card.x + 120, card.y + 55, 204, 24}, {"Vertical", "Horizontal"}, d.choice["way"]);
        text("Position", {card.x + 16, card.y + 94, 100, 14}, 12, C::textMuted);
        numericField("dlg:at", {card.x + 120, card.y + 89, 70, 24}, d.text["at"], 1, 0, 100, nullptr);
        unit("%", card.x + 196, card.y + 94);
    } else if (d.kind == "nest") {
        dialogFrame(card, "Nested Sequence Name");
        text("Name", {card.x + 16, card.y + 60, 50, 14}, 12, C::textMuted);
        textField("dlg:name", {card.x + 74, card.y + 55, 240, 24}, d.text["name"]);
        const std::size_t n = m_selected.size();
        text(n == 1 ? std::string("The selected clip becomes a sequence of its own.") : "Selected clips that become one sequence: " + std::to_string(n),
             {card.x + 16, card.y + 88, card.w - 32, 14}, 11, C::textFaint);
    } else if (d.kind == "multicam") {
        dialogFrame(card, "Create Multi-Camera Source Sequence");
        text("Name", {card.x + 16, card.y + 60, 50, 14}, 12, C::textMuted);
        textField("mc:name", {card.x + 74, card.y + 55, card.w - 90, 24}, d.text["name"]);
        text("Camera Names", {card.x + 16, card.y + 95, 100, 14}, 12, C::textMuted);
        choiceField("mc:names", {card.x + 124, card.y + 90, card.w - 140, 24}, {"Enumerate Cameras", "Use Clip Names", "Use Track Names"}, d.choice["names"]);
        text("Angles, one for each selected clip: " + std::to_string(m_selected.size()),
             {card.x + 16, card.y + 128, card.w - 32, 14}, 11.5f, C::textFaint);
        text("They start together and end with the shortest, so none is ever black.",
             {card.x + 16, card.y + 144, card.w - 32, 14}, 11.5f, C::textFaint);
    } else if (d.kind == "normalize-track") {
        dialogFrame(card, "Normalize Mix Track");
        text("Target loudness", {card.x + 16, card.y + 60, 120, 14}, 12, C::textMuted);
        textField("nt:target", {card.x + 140, card.y + 55, 80, 24}, d.text["target"]);
        text("LUFS", {card.x + 228, card.y + 60, 40, 14}, 12, C::textMuted);
        ownText(shownText("Measured now") + ": " + d.text["measured"] + " LUFS", {card.x + 16, card.y + 92, card.w - 32, 14}, 11.5f, C::textFaint);
    } else if (d.kind == "measured") {
        dialogFrame(card, "Measure Loudness");
        choiceField("ml:what", {card.x + 16, card.y + 52, card.w - 32, 24}, {"Clip", "Track", "Sequence"}, d.choice["what"], [this](int i) {
            m_dialog.reset();
            measureSound(i);
        });
        float y = card.y + 92;
        struct Row { const char *name, *key, *unit; };
        for (const auto& [name, key, unit] : {Row{"Integrated Loudness", "integrated", "LUFS"}, Row{"Loudness Range", "range", "LU"}, Row{"Momentary Maximum", "momentary", "LUFS"}, Row{"Short-term Maximum", "shortTerm", "LUFS"},
                                              Row{"True Peak", "truePeak", "dBTP"}, Row{"Sample Peak", "samplePeak", "dBFS"}, Row{"RMS", "rms", "dBFS"}}) {
            text(name, {card.x + 16, y, 180, 14}, 12, C::textMuted);
            ownText(d.text[key] + " " + unit, {card.right() - 136, y, 120, 14}, 12, C::textStrong, 400, 2);
            y += 24;
        }
    } else if (d.kind == "auto-duck") {
        dialogFrame(card, "Auto Ducking");
        text("Duck to", {card.x + 16, card.y + 60, 90, 14}, 12, C::textMuted);
        textField("ad:level", {card.x + 110, card.y + 55, 70, 24}, d.text["level"]);
        text("dB while the other audio tracks are above", {card.x + 190, card.y + 60, 220, 14}, 11.5f, C::textFaint);
        text("Under", {card.x + 16, card.y + 96, 90, 14}, 12, C::textMuted);
        textField("ad:under", {card.x + 110, card.y + 91, 70, 24}, d.text["under"]);
        text("LUFS, momentary", {card.x + 190, card.y + 96, 120, 14}, 11.5f, C::textFaint);
        text("Fade", {card.x + 16, card.y + 132, 90, 14}, 12, C::textMuted);
        textField("ad:fade", {card.x + 110, card.y + 127, 70, 24}, d.text["fade"]);
        text("seconds on each step", {card.x + 190, card.y + 132, 160, 14}, 11.5f, C::textFaint);
    } else if (d.kind == "paste-attrs" || d.kind == "remove-attrs") {
        const bool pastes = d.kind == "paste-attrs";
        const std::string way = pastes ? "pa:" : "ra:";
        dialogFrame(card, pastes ? "Paste Attributes" : "Remove Attributes");
        const float foot = pastes ? card.bottom() - 82 : card.bottom() - 46;
        const Rect list{card.x, card.y + 46, card.w, foot - card.y - 46};
        const std::vector<AttrRow> rows = attrRows(pastes);
        m_attrScroll = std::clamp(m_attrScroll, 0.f, std::max(0.f, float(rows.size()) * kAttrRow + 8 - list.h));
        m_c->pushClip(list);
        float y = list.y + 8 - m_attrScroll;
        for (const AttrRow& r : rows) {
            if (y > list.y - kAttrRow && y < list.bottom()) {
                if (r.key.empty()) text(r.label, {card.x + 16, y + 2, 240, 14}, 11.5f, C::textMuted, 600);
                else {
                    bool on = attrOn(r);
                    checkBox(way + r.key, card.x + (r.of.empty() ? 16.f : 40.f), y, on, r.label, r.here, [this, r](bool now) { setAttr(r, now); });
                }
            }
            y += kAttrRow;
        }
        m_c->popClip();
        if (float(rows.size()) * kAttrRow + 8 > list.h) {
            const float whole = float(rows.size()) * kAttrRow + 8, tall = std::max(24.f, list.h * list.h / whole);
            m_c->fillRoundRect({card.right() - 8, list.y + (list.h - tall) * m_attrScroll / std::max(1.f, whole - list.h), 4, tall}, 2, T(C::controlRaised));
            hit(list, "dlg:attrs").wheel = [this](float notches, unsigned) { m_attrScroll -= notches * 40; };
            std::rotate(m_nextHits.begin(), m_nextHits.end() - 1, m_nextHits.end());  // under its boxes
        }
        if (pastes) {
            m_c->fillRect({card.x + 16, foot, card.w - 32, 1}, T(C::barBorder));
            checkBox("pa:times", card.x + 16, foot + 12, d.flag["times"], "Scale Attribute Times");
        }
    } else if (d.kind == "proxies") {
        dialogFrame(card, "Create Proxies");
        // the engine's proxy presets, grouped by codec (FORMAT) - qd_proxy_presets_json
        const Json presets = Json::parse(qd_proxy_presets_json()).value();
        const std::vector<std::pair<std::string, std::string>> formats{{"h264", "H.264"}, {"hevc", "H.265"}, {"prores", "ProRes"}, {"dnxhr", "DNxHR"}};
        text("FORMAT", {card.x + 16, card.y + 62, 100, 13}, 11, C::textFaint, 600);
        for (int i = 0; i < int(formats.size()); ++i)
            radio("dlg:fmt" + std::to_string(i), card.x + 16, card.y + 86 + float(i) * 24, d.choice["format"] == i, formats[std::size_t(i)].second,
                  [this, i] { m_dialog->choice["format"] = i; m_dialog->choice["preset"] = 0; });
        std::vector<std::string> names, ids;
        std::string unavailable;  // why this coding cannot be written here, when it cannot
        for (const Json& p : presets.isArray() ? presets.asArray() : Json::Array{})
            if (p.at("codec").asString() == formats[std::size_t(d.choice["format"])].first) {
                // A coding this machine cannot encode here is not offered: the row would write nothing. The reason
                // is the export page's own sentence, because both ask one function in the engine.
                if (!p.at("available").asBool()) {
                    if (unavailable.empty()) unavailable = p.at("reason").asString();
                    continue;
                }
                names.push_back(p.at("name").asString());
                ids.push_back(p.at("id").asString());
            }
        d.text["presetId"] = ids.empty() ? std::string() : ids[std::size_t(std::clamp(d.choice["preset"], 0, int(ids.size()) - 1))];
        text("Preset", {card.x + 16, card.y + 190, 70, 14}, 12, C::textMuted);
        if (names.empty())
            text(unavailable.empty() ? "No proxy preset for this format" : unavailable, {card.x + 94, card.y + 185, 270, 40}, 11,
                 C::textFaint);
        else
            choiceField("dlg:preset", {card.x + 94, card.y + 185, 270, 24}, names, d.choice["preset"]);
        text("DESTINATION", {card.x + 16, card.y + 224, 150, 13}, 11, C::textFaint, 600);
        radio("dlg:dest0", card.x + 16, card.y + 248, d.choice["dest"] == 0, "Next to original media, in Proxies folder",
              [this] { m_dialog->choice["dest"] = 0; });
        radio("dlg:dest1", card.x + 16, card.y + 272, d.choice["dest"] == 1, d.text["dir"].empty() ? "Browse…" : d.text["dir"], [this] {
            const std::string dir = m_host.chooseFolder("Proxies folder", m_dialog->text["dir"]);
            if (!dir.empty()) m_dialog->text["dir"] = dir;
            if (!m_dialog->text["dir"].empty()) m_dialog->choice["dest"] = 1;
        });
        const std::string n = d.text["count"];
        text(n + (n == "1" ? " clip" : " clips") + " · runs in DraftEncoder · editing continues", {card.x + 16, card.y + 296, card.w - 32, 14}, 11.5f,
             C::textFaint);
    } else if (d.kind == "export-frame") {
        dialogFrame(card, "Export Frame");
        static const std::vector<std::string> kFormats{"PNG", "JPEG", "TIFF", "WebP", "OpenEXR", "Photoshop"};
        text("Name", {card.x + 16, card.y + 60, 60, 14}, 12, C::textMuted);
        textField("dlg:name", {card.x + 84, card.y + 55, 320, 24}, d.text["name"]);
        text("Format", {card.x + 16, card.y + 92, 60, 14}, 12, C::textMuted);
        choiceField("dlg:format", {card.x + 84, card.y + 87, 320, 24}, kFormats, d.choice["format"]);
        text("Path", {card.x + 16, card.y + 124, 60, 14}, 12, C::textMuted);
        textField("dlg:path", {card.x + 84, card.y + 119, 245, 24}, d.text["path"]);
        dialogButton("dlg:browse", {card.x + 335, card.y + 119, 69, 24}, "Browse…", false, [this] {
            const std::string dir = m_host.chooseFolder("Export Frame", m_dialog->text["path"]);
            if (!dir.empty()) m_dialog->text["path"] = dir;
        });
        checkBox("dlg:import", card.x + 16, card.y + 155, d.flag["import"], "Import into project");
    }
    d.primary = [this] { acceptClipDialog(); };
    dialogButton("dlg:cancel", cancelRect(card, by), "Cancel", false, cancel);
    dialogButton("dlg:ok", okRect(card, by), "OK", true, [this] { acceptClipDialog(); });
}

bool Editor::acceptClipDialog() {
    if (!m_dialog) return false;
    if (isToolDialog(m_dialog->kind)) return acceptToolDialog();
    const Dialog d = *m_dialog;
    std::vector<qd_id> sel(m_selected.begin(), m_selected.end());
    bool ok = true;
    std::string why;
    if (d.kind == "speed") {
        const double pct = std::atof(d.text.at("speed").c_str());
        if (pct <= 0) return false;
        for (qd_id c : sel) {
            ok = qd_clip_set_speed(m_project, m_seq, c, pct, d.flag.at("reverse"), d.flag.at("pitch"), d.flag.at("ripple")) == 1 &&
                 qd_clip_set_frame_interpolation(m_project, m_seq, c, d.choice.at("interp")) == 1 && ok;
            if (!ok && why.empty()) why = lastError();
        }
    } else if (d.kind == "gain") {
        const int mode = d.choice.at("mode");
        double loudest = -INFINITY;
        if (mode == 2)
            for (qd_id c : sel) loudest = std::max(loudest, clipPeakDb(c) + clipState(c).at("volumeDb").asNumber(0));
        for (qd_id c : sel) {
            const double now = clipState(c).at("volumeDb").asNumber(0);
            double to = now;
            if (mode == 0) to = std::atof(d.text.at("set").c_str());
            else if (mode == 1) to = now + std::atof(d.text.at("adjust").c_str());
            else if (mode == 2) to = std::isfinite(loudest) ? now + std::atof(d.text.at("max").c_str()) - loudest : now;  // one change for all
            else {  // each clip's own peak to the level
                const double peak = clipPeakDb(c);
                to = std::isfinite(peak) ? std::atof(d.text.at("max").c_str()) - peak : now;
            }
            addVolume(c, to - now);  // points and all
        }
    } else if (d.kind == "multicam") {
        const std::string name = d.text.at("name");
        m_cameraNames = d.choice.at("names");
        m_dialog.reset();  // the new sequence opens under it, so the dialog goes first
        m_editId.clear();
        m_editText = nullptr;
        createMulticam(name);
        ok = m_seq != 0 && m_seq != m_multicamSource;
        if (!ok) why = lastError().empty() ? "The multicam sequence was not made." : lastError();
        m_host.invalidate();
        return ok;
    } else if (d.kind == "normalize-track") {
        const qd_id track = std::strtoull(d.text.at("track").c_str(), nullptr, 10);
        const double target = std::atof(d.text.at("target").c_str());
        // The measurement was taken when the dialog opened and is shown in it: measuring again here would mute the
        // other tracks a second time for no reason, and the number the user is looking at is the one to move from.
        const double now = std::atof(d.text.at("measured").c_str());
        if (!std::isfinite(target) || target < -60.0 || target > 0.0) {
            ok = false;
            why = "The target must be between -60 and 0 LUFS.";
        } else {
            double current = 0;
            for (const auto& t : m_tracks)
                if (!t.video && t.id == track) current = t.volumeDb;
            const double delta = target - now;
            ok = std::fabs(delta) < 0.05 ? true
                                         : qd_track_set_level(m_project, m_seq, track, "volume", std::clamp(current + delta, -96.0, 15.0)) == 1;
            if (!ok) why = lastError();
        }
    } else if (d.kind == "auto-duck") {
        std::string reason;
        if (!autoDuck(std::atof(d.text.at("level").c_str()), std::atof(d.text.at("under").c_str()),
                      std::atof(d.text.at("fade").c_str()), reason)) {
            ok = false;
            why = reason.empty() ? "The ducking was not made." : reason;
        }
    } else if (d.kind == "paste-attrs") {
        unsigned what = 0;
        for (auto [key, bit] : {std::pair<const char*, unsigned>{"motion", 1}, {"opacity", 2}, {"effects", 4},
                                {"timeremap", 8}, {"volume", 16}, {"audioeffects", 32}})
            if (d.flag.count(key) && d.flag.at(key)) what |= bit;
        std::vector<qd_id> single;  // effects taken without the others
        for (const AttrRow& r : attrRows(true))
            if (!r.of.empty() && !(d.flag.count(r.of) && d.flag.at(r.of)) && d.flag.count(r.key) && d.flag.at(r.key)) single.push_back(std::strtoull(r.key.c_str() + 3, nullptr, 10));
        if (what == 0 && single.empty()) {
            ok = false;
            why = "Choose at least one attribute to paste.";
        } else if (!m_attrClip.filled || m_attrClip.sequence != m_seq) {
            ok = false;
            why = "Copy a clip in this sequence first.";
        } else {
            const unsigned times = d.flag.at("times") ? 64 : 0;
            const Step step(*this);
            if (what) ok = qd_clips_paste_attributes(m_project, m_seq, m_attrClip.clip, sel.data(), int(sel.size()), what | times) == 1;
            for (const qd_id fx : single) {
                if (!ok) break;
                const std::string look = qd_clip_look_json(m_project, m_seq, m_attrClip.clip, fx, 4 | 32);
                ok = !look.empty() && qd_clips_apply_look(m_project, m_seq, look.c_str(), sel.data(), int(sel.size()), 4 | 32 | times) == 1;
            }
            if (!ok) why = lastError();
        }
    } else if (d.kind == "remove-attrs") {
        unsigned what = 0;
        for (auto [key, bit] : {std::pair<const char*, unsigned>{"motion", 1}, {"opacity", 2}, {"effects", 4},
                                {"timeremap", 8}, {"volume", 16}, {"audioeffects", 32}})
            if (d.flag.count(key) && d.flag.at(key)) what |= bit;
        std::set<std::string> kinds;  // effects taken off without the others
        for (const AttrRow& r : attrRows(false))
            if (!r.of.empty() && !(d.flag.count(r.of) && d.flag.at(r.of)) && d.flag.count(r.key) && d.flag.at(r.key)) kinds.insert(r.key.substr(3));
        if (what == 0 && kinds.empty()) {
            ok = false;
            why = "Choose at least one attribute to remove.";
        } else {
            const Step step(*this);
            if (what) ok = qd_clips_remove_attributes(m_project, m_seq, sel.data(), int(sel.size()), what) == 1;
            for (const qd_id clip : sel) {
                const Json now = clipState(clip);
                for (const char* list : {"effects", "audioEffects"})
                    if (ok && !kinds.empty() && now.at(list).isArray())
                        for (const Json& e : now.at(list).asArray())
                            if (kinds.count(e.at("type").asString())) ok = ok && qd_clip_effect_edit(m_project, m_seq, clip, std::strtoull(e.at("id").asString().c_str(), nullptr, 10), "remove", 0) == 1;
            }
            if (!ok) why = lastError();
        }
    } else if (d.kind == "sync") {
        // The first clip on the timeline stays where it is and the others come to it.
        std::vector<qd_id> order;
        std::vector<const ClipView*> on;
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) on.push_back(&c);
        std::ranges::stable_sort(on, {}, [](const ClipView* c) { return c->start; });
        std::set<qd_id> links;  // the picture and the sound of one take move as one: the engine takes the rest along
        for (const ClipView* c : on)
            if (!m_linked || !c->link || links.insert(c->link).second) order.push_back(c->id);
        if (d.choice.at("by") == 3) {
            const bool drift = d.flag.at("drift");
            m_dialog.reset();
            syncBySound(std::move(order), drift);
            return true;
        }
        ok = qd_clips_synchronize(m_project, m_seq, order.data(), int(order.size()), d.choice.at("by")) == 1;
        if (!ok) why = lastError();
    } else if (d.kind == "frame-hold") {
        const qd_id clip = std::strtoull(d.text.at("clip").c_str(), nullptr, 10);
        const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
        if (c != m_clips.end()) {
            const double frame = 1.0 / std::max(1.0, m_fps), end = c->start + c->duration - frame;
            const int at = d.choice.at("at");
            double when = at == 2 ? c->start : at == 3 ? end : std::clamp(m_position, c->start, std::max(c->start, end));
            if (at < 2) {
                const double typed = typedTime(d.text.at(at ? "seqTime" : "srcTime"), m_fps), speed = std::fabs(c->speed) < 1e-9 ? 1 : std::fabs(c->speed);
                when = typed < 0 ? -1 : at ? typed : c->start + (c->reverse ? c->duration - (typed - c->sourceIn) / speed : (typed - c->sourceIn) / speed);
            }
            if (when < c->start - 1e-6 || when > c->start + c->duration + 1e-6) {
                ok = false;
                why = "The clip has no frame at that time.";
            } else            ok = qd_clip_set_frame_hold(m_project, m_seq, clip, d.flag.at("on"), when, d.flag.at("filters")) == 1;
            if (!ok && why.empty()) why = lastError();
        }
    } else if (d.kind == "guide") {
        auto all = guides();
        all.push_back({d.choice.at("way") == 0, std::clamp(std::atof(d.text.at("at").c_str()) / 100.0, 0.0, 1.0)});
        if (!guidesShown()) command("Show Guides");
        keepGuides(all);
    } else if (d.kind == "nest") {
        const std::string name = d.text.at("name");
        ok = qd_clips_nest(m_project, m_seq, sel.data(), int(sel.size()), name.empty() ? nullptr : name.c_str()) != 0;
        if (!ok) why = lastError();
    } else if (d.kind == "proxies") {
        std::vector<std::string> paths;
        if (m_selectedMedia >= 0 && std::size_t(m_selectedMedia) < m_media.size()) paths = {m_media[std::size_t(m_selectedMedia)].path};
        else
            for (const auto& m : m_media)
                if (m.hasVideo && !m.still) paths.push_back(m.path);
        const Json settings = Json::parse(qd_proxies_settings_json(m_project)).value();
        const std::string dir = d.choice.at("dest") == 1 && !d.text.at("dir").empty() ? d.text.at("dir") : settings.at("directory").asString();
        ok = qd_proxies_configure(m_project, dir.c_str(), d.text.at("presetId").empty() ? "auto" : d.text.at("presetId").c_str(),
                                  settings.at("automatic").isBool() && settings.at("automatic").asBool()) == 1;
        std::vector<const char*> ptrs;
        for (const auto& p : paths) ptrs.push_back(p.c_str());
        if (ok) ok = qd_proxies_create(m_project, ptrs.data(), int(ptrs.size())) >= 0;
        if (!ok) why = lastError();
    } else if (d.kind == "export-frame") {
        static const char* kExt[] = {".png", ".jpg", ".tif", ".webp", ".exr", ".psd"};
        const std::filesystem::path file = std::filesystem::path(d.text.at("path")) / (d.text.at("name") + kExt[std::clamp(d.choice.at("format"), 0, 5)]);
        ok = qd_export_frame(m_project, m_seq, m_position, file.string().c_str()) == 1;
        if (!ok) why = lastError();
        else if (d.flag.at("import")) checkThenImport({file.string()});
    }
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (d.kind != "proxies" && d.kind != "export-frame" && d.kind != "guide" && !sel.empty()) edited();
    if (!ok) m_host.ask(d.kind == "export-frame" ? "Export Frame" : "FilmDraft Pro 2027", why.empty() ? "That did not work." : why, 1);
    m_host.invalidate();
    return ok;
}

}  // namespace fd

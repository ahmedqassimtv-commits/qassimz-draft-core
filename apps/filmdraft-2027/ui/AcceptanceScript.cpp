// FilmDraft Pro 2027 - the acceptance run's own steps (FILMDRAFT_SCRIPT).
//
// The owner's measure of "the program is done" is a whole editing job that comes out the other end as files: a
// project, three clips arranged and cut, a transition, two effects with a keyframe, an Arabic title, a normalized
// audio track, saved, closed, opened again, and every row of the export matrix written. These steps drive that
// scenario through the same handlers the window drives, so the run proves the handlers and not a second path that
// only a test takes.
//
// They live here rather than in runCheckScript's own switch, which belongs to the device run: runCheckScript hands
// every step it does not know to runAcceptanceStep, and a name this file does not know is still an unknown step.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "Editor.h"

namespace fd {
namespace fs = std::filesystem;

namespace {

std::string strp(const qd::Json& prm, const char* k) {
    return prm.isObject() && prm.at(k).isString() ? prm.at(k).asString() : std::string();
}

double nump(const qd::Json& prm, const char* k, double dflt) {
    return prm.isObject() && prm.at(k).isNumber() ? prm.at(k).asNumber() : dflt;
}

// A path written with forward slashes in the manifest: the verifier reads it on Windows, where a backslash in a
// tab-separated field is a character and in JSON an escape, and neither should have to think about it.
std::string slashed(const fs::path& p) {
    std::string s = p.string();
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

}  // namespace

std::optional<std::string> Editor::runAcceptanceStep(const std::string& name, const qd::Json& prm) {
    auto selectedClip = [this]() -> qd_id { return m_selected.empty() ? qd_id(0) : *m_selected.begin(); };

    // The effects sweep lives in its own file: it is a survey of the whole catalog rather than a step of the job.
    if (name == "effects.sweep") return runEffectsSweep(prm);
    // One effect, added and read back, with every id and answer printed: the sweep's single case, so a disagreement
    // between the add and the clip's report can be seen without a 129-effect run.
    if (name == "effects.probe") return runEffectsProbe(prm);

    if (name == "sequence.create") {
        // A new sequence at the size and rate the job is delivered at: 1080p 25 here.
        const std::string seqName = strp(prm, "name").empty() ? "Acceptance" : strp(prm, "name");
        const int w = int(nump(prm, "width", 1920)), h = int(nump(prm, "height", 1080));
        const int fps = int(nump(prm, "fps", 25));
        if (w <= 0 || h <= 0 || fps <= 0) return "sequence.create: width, height and fps must be positive";
        const std::string mix = strp(prm, "mix").empty() ? "stereo" : strp(prm, "mix"), sound = strp(prm, "sound").empty() ? "standard" : strp(prm, "sound");
        createSequence(seqName, w, h, fps, 1, mix.c_str(), int(nump(prm, "channels", 2)), sound.c_str());
        if (!m_seq) return "sequence.create: the sequence was not made: " + std::string(qd_last_error());
    } else if (name == "ui.press") {
        // The controls are those of the last paint, and the steps before this one changed the screen without one: a press
        // after project.create looked for a panel on the Home screen and found none.
        (void)m_host.paintNow();
        // A press with no release, so the picture taken afterwards is the interface while the button is held - the only
        // way to see a pressed state, and the only way to prove where the down wash was drawn. x and y are window
        // coordinates, the same numbers a mouse reports, so a step can press empty space in a panel as well as a
        // control. Pair it with ui.release to photograph the same spot afterwards.
        double px = nump(prm, "x", -1), py = nump(prm, "y", -1);
        // { "container": 1 } presses empty panel space: the largest panel container with nothing on top of it, found
        // in the drawn interface. A guessed coordinate stops being a press on a panel the moment the layout moves.
        if (nump(prm, "container", 0) != 0) {
            float cx = 0, cy = 0;
            if (!emptyPanelPointForTests(&cx, &cy)) return "ui.press: no empty panel space on this screen";
            px = cx;
            py = cy;
        }
        if (px < 0 || py < 0) return "ui.press: x and y are needed";
        // { "down": 0 } puts the pointer there and presses nothing: the picture a held one is compared with. The line that
        // follows the pointer in the ruler is then in both, and what is left between them is the press.
        // The pointer comes first either way, as a hand brings it: the strip of hints speaks about what is under it.
        mouseMove(float(px), float(py), 0, false);
        if (nump(prm, "down", 1) == 0) {
            return std::string();  // done: an empty optional reads as an unknown step
        }
        mouseDown(float(px), float(py), 0, false, 0);
        // What the press landed on, and what it would be drawn on. A picture of a press on empty space changes nothing
        // at all, which is the point - so the step has to say the press happened and where, or the two pictures being
        // identical would prove nothing.
        std::string under;
        bool container = false;
        if (!hitAtForTests(float(px), float(py), &under, &container)) return "ui.press: nothing is under the pointer";
        // The control's own rectangle goes on the line too: the picture check needs somewhere to say the wash stayed
        // inside it, and a pair of pictures that differ anywhere else is two screens, not one screen and a press.
        float rx = 0, ry = 0, rw = 0, rh = 0;
        hitRectAtForTests(float(px), float(py), &rx, &ry, &rw, &rh);
        std::fprintf(stderr, "ui.press: under=%s container=%d pressed=%s rect=%.0f,%.0f,%.0f,%.0f\n", under.c_str(),
                     container ? 1 : 0, m_pressed.empty() ? "-" : m_pressed.c_str(), rx, ry, rw, rh);
    } else if (name == "ui.move") {  // the pointer on its way with the button held: what is carried, and where it would land
        const float px = float(nump(prm, "x", 0)), py = float(nump(prm, "y", 0));
        mouseMove((px + m_mouse.x) / 2, (py + m_mouse.y) / 2, 0, true);
        mouseMove(px, py, 0, true);
    } else if (name == "ui.release") {
        mouseUp(float(nump(prm, "x", 0)), float(nump(prm, "y", 0)), 0);
    } else if (name == "sound.window") {  // the window of the last sound effect of a clip (the selected one) or of a strip
        qd_id owner = m_selected.empty() ? 0 : *m_selected.begin();
        std::string list = "[]";
        if (!strp(prm, "strip").empty()) {
            const qd::Json all = qd::Json::parse(qd_mixer_json(m_project, m_seq, 0)).value();
            for (const qd::Json& s : all.asArray())
                if (s.at("name").asString() == strp(prm, "strip")) owner = s.at("id").asU64(0), list = s.at("effects").dump(0);
        } else if (m_clipInfo.at("audioEffects").isArray()) {
            list = m_clipInfo.at("audioEffects").dump(0);
        }
        const qd::Json effects = qd::Json::parse(list).value();
        if (!owner || effects.size() == 0) return "sound.window: no sound effect there";
        openSoundWindow(owner, effects.asArray().back().at("id").asU64(0));
        if (m_floating.empty()) return "sound.window: it did not open";
    } else if (name == "mixer.set") {  // strip: "A1" or a submix's name; add, output, send: a submix's name; effect: a type
        const auto strips = qd::Json::parse(qd_mixer_json(m_project, m_seq, 0)).value();
        const auto named = [&](const std::string& what) {
            int n = 0;
            for (const qd::Json& s : strips.asArray()) {
                if (s.at("kind").asString() == "track" && "A" + std::to_string(++n) == what) return s.at("id").asU64(0);
                if (s.at("name").asString() == what) return s.at("id").asU64(0);
            }
            return std::uint64_t(0);
        };
        const qd_id strip = named(strp(prm, "strip"));
        int ok = 1;
        if (const std::string add = strp(prm, "add"); !add.empty()) ok = qd_submix_add(m_project, m_seq, add.c_str()) != 0;
        if (const std::string to = strp(prm, "output"); ok && !to.empty()) ok = qd_track_set_output(m_project, m_seq, strip, named(to));
        if (const std::string to = strp(prm, "send"); ok && !to.empty()) ok = qd_track_set_send(m_project, m_seq, strip, 0, named(to), nump(prm, "db", 0), 0, 0, 0);
        if (const std::string fx = strp(prm, "effect"); ok && !fx.empty()) ok = qd_audio_effect_add(m_project, m_seq, strip, 0, fx.c_str()) != 0;
        if (prm.contains("volume")) ok = ok && qd_track_set_level(m_project, m_seq, strip, "volume", nump(prm, "volume", 0));
        if (prm.contains("pan")) ok = ok && qd_track_set_level(m_project, m_seq, strip, "pan", nump(prm, "pan", 0));
        for (const char* level : {"depth", "center", "lfe"})
            if (prm.contains(level)) ok = ok && qd_track_set_level(m_project, m_seq, strip, level, nump(prm, level, 0));
        if (prm.contains("routes")) ok = ok && openRoutes(strip);
        if (prm.contains("automation")) ok = ok && qd_track_set(m_project, m_seq, strip, "automation", int(nump(prm, "automation", 1)));
        if (!ok) return std::string("mixer.set: ") + qd_last_error();
        edited();
    } else if (name == "ui.shot") {
        const std::string path = strp(prm, "path");
        m_host.settle(int(nump(prm, "after", 400)));
        if (!m_host.shot(path)) return "ui.shot: no picture at " + path;
    } else if (name == "ui.wait") {
        m_host.settle(int(nump(prm, "ms", 500)));
    } else if (name == "ui.perf") {
        // { "label": ..., "ms": ... }: what the interface and the playback cost while whatever is going on goes on.
        const auto playback = [this] { auto j = qd::Json::parse(m_pb ? qd_playback_stats_json(m_pb) : "{}"); return j ? j.value() : qd::Json::object(); };
        const auto num = [](const qd::Json& j, const char* k) { return j.at(k).isNumber() ? j.at(k).asNumber() : 0.0; };
        const qd::Json before = playback();
        m_paintCost.clear();
        m_measure = true;
        const std::string cost = m_host.measured(int(nump(prm, "ms", 3000)));
        m_measure = false;
        const qd::Json after = playback();
        std::string line = "ui.perf " + strp(prm, "label") + ": " + cost;
        for (const char* k : {"frames_shown", "frames_dropped", "frames_rendered"}) line += std::string("  ") + k + "=" + std::to_string(int(num(after, k) - num(before, k)));
        if (after.at("stage_ms").isObject() && before.at("stage_ms").isObject())
            for (const char* k : {"decode", "convert", "upload", "gpu", "download"})
                line += std::string("  ") + k + "=" + std::to_string(int(num(after.at("stage_ms"), k) - num(before.at("stage_ms"), k)));
        std::fprintf(stderr, "%s\n    playback %s\n   ", line.c_str(), after.dump(0).c_str());
        for (const auto& [panel, c] : m_paintCost) std::fprintf(stderr, " %s=%.2fms", panel.c_str(), c.second / std::max(1, c.first));
        std::fprintf(stderr, "\n");
    } else if (name == "ui.play") {
        if (m_pb) nump(prm, "on", 1) != 0 ? (void)qd_playback_play(m_pb, 1.0) : (void)qd_playback_pause(m_pb);
    } else if (name == "ui.command") {
        command(strp(prm, "name"));
    } else if (name == "ui.key") {
        (void)key(int(nump(prm, "vk", 0)), unsigned(nump(prm, "mods", 0)));
    } else if (name == "ui.type") {
        if (!m_editId.empty()) insertText(strp(prm, "text"));
    } else if (name == "ui.pref") {
        // One preference as the page writes it: { "key": "Appearance/Interface language", "value": ... }.
        const std::string prefName = strp(prm, "key");
        if (prefName.empty()) return "ui.pref: no key";
        m_prefs[prefName] = prm.at("value");
        applyLanguage();
        rebuildColors();
        savePrefs();  // opening Preferences reads them again
    } else if (name == "ui.theme") {
        setTheme(strp(prm, "name"));
    } else if (name == "ui.hover" || name == "ui.drag") {
        // The pointer on a control of the last paint, by the start of its id, at a fraction of its box (the middle by
        // default); a drag then carries it dx, dy in steps, and "hold" leaves the button down for a picture.
        (void)m_host.paintNow();
        const std::string prefix = strp(prm, "hit");
        const Hit* found = nullptr;
        for (const auto& h : m_hits)
            if (hitNamed(h.id, prefix)) { found = &h; break; }
        if (!found) return name + ": nothing was drawn with the id " + prefix;
        const float x = float(found->r.x + found->r.w * nump(prm, "fx", 0.5)), y = float(found->r.y + found->r.h * nump(prm, "fy", 0.5));
        const unsigned mods = unsigned(nump(prm, "mods", 0));
        mouseMove(x, y, mods, false);
        if (name == "ui.drag") {
            const float dx = float(nump(prm, "dx", 0)), dy = float(nump(prm, "dy", 0));
            mouseDown(x, y, 0, false, mods);
            for (int i = 1; i <= 8; ++i) {
                mouseMove(x + dx * float(i) / 8, y + dy * float(i) / 8, mods, true);
                m_host.settle(16);
            }
            if (nump(prm, "hold", 0) == 0) mouseUp(x + dx, y + dy, 0);
        }
    } else if (name == "ui.hits") {
        (void)m_host.paintNow();
        // What the last paint put on screen, as data: id, rectangle and whether it is a container. A picture check that
        // has to press something asks this instead of carrying a coordinate that stops being right when a layout moves.
        for (const auto& h : hitsForTests())
            std::fprintf(stderr, "ui.hit: %s %g,%g %gx%g container=%d\n", h.id.c_str(), double(h.r.x), double(h.r.y),
                         double(h.r.w), double(h.r.h), h.container ? 1 : 0);
    } else if (name == "zoom.set") {
        // The timeline's zoom, by the same percentage the ladder offers: 0 is Fit, 100 is the fit zoom, 400 is four
        // times it. A step names a percentage so a picture can show the timeline at a zoom the owner can ask for.
        setZoomPercent(nump(prm, "percent", 0));
    } else if (name == "ui.look") {  // how near the Program monitor looks, and where to
        m_look[LookProgram] = {nump(prm, "percent", 0), float(nump(prm, "dx", 0)), float(nump(prm, "dy", 0))};
    } else if (name == "playhead.set") {
        if (!m_project) return "playhead.set: no project";
        seek(nump(prm, "seconds", 0));
    } else if (name == "clip.select") {
        // By index into the timeline's own clip list, so a step names the clip the window shows.
        const int idx = int(nump(prm, "index", -1));
        if (idx < 0 || std::size_t(idx) >= m_clips.size()) return "clip.select: no clip at index " + std::to_string(idx);
        const double start = m_clips[std::size_t(idx)].start;
        m_selected = {m_clips[std::size_t(idx)].id};
        seek(start);
        refresh();  // the panels show the clip, as after a click on it
    } else if (name == "clip.split") {
        // Split at the playhead, on every unlocked track (Premiere's Ctrl+K with nothing selected).
        if (!m_project) return "clip.split: no project";
        seek(nump(prm, "at", m_position));
        const std::size_t before = m_clips.size();
        m_selected.clear();
        split();
        if (m_clips.size() == before) return "clip.split: nothing was cut at " + std::to_string(m_position);
    } else if (name == "clip.trim") {
        // A ripple trim on the selected clip's edge: side 1 the out point, 0 the in point.
        const qd_id clip = selectedClip();
        if (!clip) return "clip.trim: select a clip first";
        const double frames = nump(prm, "frames", 0);
        if (frames == 0) return "clip.trim: frames is 0";
        const int edge = int(nump(prm, "side", 1));
        if (qd_clip_ripple_trim(m_project, m_seq, clip, edge, frames / std::max(1.0, m_fps)) != 1)
            return "clip.trim: " + std::string(qd_last_error());
        edited();
    } else if (name == "transition.add") {
        // A transition on the selected clip's head, as the Effects panel's Video Transitions do.
        const qd_id clip = selectedClip();
        if (!clip) return "transition.add: select a clip first";
        std::string type = strp(prm, "type");
        if (type.empty()) type = "transition.dissolve";
        double seconds = nump(prm, "seconds", 1.0);
        for (const auto& c : m_clips) {
            if (c.id != clip) continue;
            seconds = std::min(seconds, c.duration * 0.5);  // a transition longer than the clip cannot play
        }
        if (seconds <= 0) return "transition.add: the clip is too short for a transition";
        if (qd_clip_set_transition(m_project, m_seq, clip, type.c_str(), seconds) != 1)
            return "transition.add: " + std::string(qd_last_error());
        edited();
    } else if (name == "effect.add") {
        // An effect on the selected clip. With "param" and "at", the parameter gets a keyframe there: the run has to
        // prove an animated effect and not only an effect.
        const qd_id clip = selectedClip();
        if (!clip) return "effect.add: select a clip first";
        const std::string type = strp(prm, "type");
        if (type.empty()) return "effect.add: no type";
        const bool sound = type.rfind("afx.", 0) == 0;
        const qd_id fx = sound ? qd_audio_effect_add(m_project, m_seq, 0, clip, type.c_str()) : qd_effect_add(m_project, m_seq, clip, type.c_str());
        if (!fx) return "effect.add: " + type + ": " + std::string(qd_last_error());
        m_effectChosen = "fx" + std::to_string(fx);
        const std::string param = strp(prm, "param");
        if (!param.empty()) {
            const double value[1] = {nump(prm, "value", 0)};
            const int set = sound ? qd_audio_effect_set(m_project, m_seq, 0, clip, fx, param.c_str(), value[0], -1)
                                  : qd_effect_set(m_project, m_seq, clip, fx, param.c_str(), value, 1, nump(prm, "at", 0));
            if (set != 1)
                return "effect.add: " + type + " " + param + ": " + std::string(qd_last_error());
        }
        m_selected = {clip};
        edited();
    } else if (name == "media.importChecked") {
        // The import the acceptance run uses. The device run's media.import reports a failure by opening a dialog, and
        // a dialog nobody can click is a run that hangs until its timeout: this one writes each file's outcome to the
        // log the verifier keeps and returns the failure to the script, which stops at the step that failed.
        if (!m_project) return "media.importChecked: no project";
        std::vector<std::string> files;
        if (prm.isObject() && prm.at("files").isArray())
            for (const auto& f : prm.at("files").asArray()) files.push_back(f.asString());
        if (files.empty()) return "media.importChecked: no files";
        std::vector<const char*> ptrs;
        for (const auto& f : files) ptrs.push_back(f.c_str());
        const qd::Json imported = qd::Json::parse(qd_media_import(m_project, ptrs.data(), int(ptrs.size()), 0)).value();
        std::string failed;
        const qd::Json& failures = imported.at("failed");
        if (failures.isArray())
            for (const auto& f : failures.asArray()) {
                std::fprintf(stderr, "media.importChecked: %s: %s\n", f.at("path").asString().c_str(),
                             f.at("reason").asString().c_str());
                failed += (failed.empty() ? "" : "; ") + f.at("path").asString() + ": " + f.at("reason").asString();
            }
        std::fprintf(stderr, "media.importChecked: %d of %d imported\n", int(files.size()) - (failures.isArray() ? int(failures.asArray().size()) : 0),
                     int(files.size()));
        if (!failed.empty()) return "media.importChecked: " + failed;
        refresh();
    } else if (name == "timeline.place") {
        // The imported items on the timeline, end to end: picture on the first video track, its sound on the first
        // audio track, the same overwrite edit a drop makes. The sequence keeps its own size and rate, which is what
        // lets the job be delivered at 1080p 25 while the clips are whatever came in.
        if (!m_project || !m_seq) return "timeline.place: no sequence";
        qd_id video = 0, audio = 0;
        for (const auto& t : m_tracks) {
            if (t.video && !video) video = t.id;
            if (!t.video && !audio) audio = t.id;
        }
        std::vector<std::string> paths;
        if (prm.isObject() && prm.at("media").isArray())
            for (const auto& i : prm.at("media").asArray()) {
                const std::size_t idx = std::size_t(i.asNumber());
                if (idx >= m_media.size()) return "timeline.place: no imported item at index " + std::to_string(idx);
                paths.push_back(m_media[idx].path);
            }
        else
            for (const auto& m : m_media) paths.push_back(m.path);
        if (paths.empty()) return "timeline.place: nothing was imported: " + (m_events.empty() ? std::string("no reason was logged") : m_events.back().title + " " + m_events.back().detail);
        double at = 0;
        for (const auto& path : paths) {
            qd_media_info info{};
            if (qd_media_probe(path.c_str(), &info) != 1) return "timeline.place: " + path + ": " + std::string(qd_last_error());
            const double len = info.duration > 0 ? info.duration : 5.0;
            qd_id ids[8] = {};
            const int made = qd_edit_overwrite(m_project, m_seq, path.c_str(), 0, len, at, info.has_video ? video : 0,
                                               info.has_audio ? audio : 0, ids, 8);
            if (made <= 0) return "timeline.place: " + path + ": " + std::string(qd_last_error());
            at += len;
        }
        refresh();
    } else if (name == "title.add") {
        // A text layer with the job's Arabic title (lam-alef and digits): the same handler the Graphics and Titles
        // menu calls.
        const std::string text = strp(prm, "text");
        if (text.empty()) return "title.add: no text";
        addTextLayer(text, false);
    } else if (name == "audio.normalize") {
        // Normalize Mix Track: the track's own mix measured, then the level that puts it at the target.
        const double target = nump(prm, "target", -23.0);
        qd_id track = 0;
        const qd_id clip = selectedClip();
        for (const auto& c : m_clips)
            if (c.id == clip) track = m_tracks[c.track].id;
        if (!track)  // nothing selected: the first audio track, which is the one an import lands on
            for (const auto& t : m_tracks)
                if (!t.video && !track) track = t.id;
        if (!track) return "audio.normalize: no audio track";
        bool ok = false;
        const double measured = measureTrackLufs(track, ok);
        if (!ok) return "audio.normalize: the track's loudness could not be measured";
        const double gain = target - measured;
        if (qd_track_set_level(m_project, m_seq, track, "volume", gain) != 1)
            return "audio.normalize: " + std::string(qd_last_error());
        std::fprintf(stderr, "audio.normalize: %.1f LUFS measured, %.1f dB to reach %.1f\n", measured, gain, target);
        edited();
    } else if (name == "project.close") {
        // Save, then let the project go: the next step opens it from the file, which is what proves the document
        // kept the job rather than the session's memory of it.
        if (m_projectPath.empty()) return "project.close: no location to save to";
        save(false);
        if (m_dirty) return "project.close: " + std::string(qd_last_error());
        newProject();
        if (!m_projectPath.empty()) return "project.close: the project was not released";
    } else if (name == "project.open") {
        const std::string path = strp(prm, "path");
        if (path.empty()) return "project.open: no path";
        if (!openProject(path)) return "project.open: " + std::string(qd_last_error());
    } else if (name == "export.frame") {
        // A frame of the sequence as the engine renders it: the picture the exports are compared against.
        const std::string path = strp(prm, "path");
        if (path.empty()) return "export.frame: no path";
        if (qd_frame_export_image(m_project, m_seq, nump(prm, "seconds", 0), path.c_str(), 8) != 1)
            return "export.frame: " + std::string(qd_last_error());
    } else if (name == "export.matrix") {
        // Every row this machine can write, one file each, and a manifest the verifier reads: what was written, in
        // which container, with which sound, and how long the sequence was.
        const std::string dirText = strp(prm, "dir");
        if (dirText.empty()) return "export.matrix: no dir";
        const fs::path dir(dirText);
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (!fs::is_directory(dir, ec)) return "export.matrix: " + dirText + " is not a folder";
        const std::string base = strp(prm, "name").empty() ? "acceptance" : strp(prm, "name");
        std::string manifest = "format\tpath\tgroup\tsound\tduration\n";
        int written = 0;
        for (const auto& r : exportRows()) {
            if (!r.available) {
                std::fprintf(stderr, "export.matrix: %s skipped: %s\n", r.id.c_str(), r.reason.c_str());
                continue;
            }
            const bool sequence = r.group == "sequence";
            const fs::path target = sequence ? dir / (base + "_" + r.id) : dir / (base + "_" + r.id + "." + r.extension);
            if (sequence) fs::create_directories(target, ec);
            const std::string path = slashed(target);
            const std::string sound = r.audioOptions.empty() ? std::string() : r.audioOptions.front().codec;
            qd_export_options o{};
            o.path = path.c_str();
            o.name = base.c_str();
            o.format = r.id.c_str();
            o.profile = "";
            o.crf = 20;
            o.hardware = 1;
            o.allow_gpl = 0;
            o.from = 0;
            o.to = 0;
            o.start_number = 1;
            o.digits = 4;
            o.bit_depth = 0;
            o.audio_codec = sound.c_str();
            o.audio_bitrate = 192000;
            char encoder[64] = {};
            std::fprintf(stderr, "export.matrix: %s -> %s\n", r.id.c_str(), path.c_str());
            if (qd_export_run(m_project, m_seq, &o, encoder, int(sizeof encoder), nullptr, nullptr) != 1)
                return "export.matrix: " + r.id + ": " + std::string(qd_last_error());
            manifest += r.id + "\t" + path + "\t" + r.group + "\t" + sound + "\t" + std::to_string(m_duration) + "\n";
            ++written;
        }
        if (written == 0) return "export.matrix: this machine offers no export format it can write";
        std::ofstream out(dir / (base + "_manifest.tsv"), std::ios::binary);
        out << manifest;
        if (!out) return "export.matrix: the manifest was not written";
        std::fprintf(stderr, "export.matrix: %d rows written\n", written);
    } else {
        return std::nullopt;  // not one of these steps
    }
    return std::string();
}

}  // namespace fd

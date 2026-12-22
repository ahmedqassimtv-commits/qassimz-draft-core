// FilmDraft Pro 2027 - the effects sweep (FILMDRAFT_SCRIPT step "effects.sweep").
//
// The board names every effect and every one of its parameters. The engine has its own name for each. Before the
// engine can be made to match the board, the two have to be laid side by side, effect by effect and parameter by
// parameter, and the only honest way to get that list is to ask the program: add the effect to a real clip and read
// back what the clip reports.
//
// So this step adds every effect in the catalog to a clip, reads the clip back through clip.get - the same bridge
// method the Effect Controls and Properties panels read, so the sweep cannot drift from what a user sees - writes one
// line per parameter, takes the effect off again, and carries on. It writes the file before it judges it, and then
// fails only when it could not read an effect back: a source, a composite or a transition is not a single-input clip
// effect and is listed as such, and an effect that reports no parameters at all is a fact about that effect - black and
// white, invert, mono and the channel fills have nothing to adjust - so it is listed and counted, never a failure.
//
// The picture effects go on the first picture clip and the sound effects on the first sound clip, both of which the
// steps before this one put on the timeline (project.create, sequence.create, media.importChecked, timeline.place).
#include <cstdio>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "Editor.h"

namespace fd {
namespace {

std::string strp(const qd::Json& prm, const char* k) {
    return prm.isObject() && prm.at(k).isString() ? prm.at(k).asString() : std::string();
}

// A path written with forward slashes: the file is read on Windows, and a backslash in a path there is a character
// nothing else in the pipeline should have to think about.
std::string slashed(std::string s) {
    for (char& c : s)
        if (c == '\\') c = '/';
    return s;
}

// One field of a tab-separated line: a tab or a line break inside a label would move every later field one column
// over, and a table that has to be read by eye is worth nothing if a name can break it.
std::string cell(const std::string& s) {
    std::string out = s;
    for (char& c : out)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return out;
}

std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

// One bridge request, the same call the panels make: {"id":1,"method":...,"params":{...}}.
// The result is the method's "result" object, or a null value with why set to what went wrong.
qd::Json bridge(qd_project* p, const char* method, const std::string& params, std::string& why) {
    const std::string req = std::string("{\"id\":1,\"method\":\"") + method + "\",\"params\":" + params + "}";
    const auto parsed = qd::Json::parse(qd_bridge_call(p, req.c_str(), "project.read,project.write"));
    if (!parsed) {
        why = std::string(method) + ": the bridge returned nothing: " + qd_last_error();
        return qd::Json();
    }
    const qd::Json& j = parsed.value();
    if (j.at("error").isString()) {
        why = std::string(method) + ": " + j.at("error").asString();
        return qd::Json();
    }
    return j.at("result");
}

}  // namespace

std::optional<std::string> Editor::runEffectsProbe(const qd::Json& prm) {
    if (!m_project || !m_seq) return "effects.probe: no sequence: create one and place a clip on it first";
    const std::string type = strp(prm, "type").empty() ? std::string("filter.blur") : strp(prm, "type");
    qd_id pictureClip = 0;
    int pictureTrack = -1;
    for (const auto& c : m_clips)
        if (c.track < m_tracks.size() && m_tracks[c.track].video && !pictureClip) {
            pictureClip = c.id;
            pictureTrack = int(c.track);
        }
    if (!pictureClip) return "effects.probe: no picture clip on the timeline";
    std::fprintf(stderr, "probe: sequence %llu, picture clip %llu on track %d; the editor knows %zu clip(s) over %zu track(s), %zu selected\n",
                 (unsigned long long)m_seq, (unsigned long long)pictureClip, pictureTrack, m_clips.size(), m_tracks.size(),
                 m_selected.size());
    // Ids travel as strings, the way the panels and the tests send them: the engine hands out ids above 2^53, and a
    // JSON number is read as a double, so the low bits go and the method answers "sequence not found" - a lost id
    // wearing the words of a missing object.
    const std::string params = "{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(pictureClip) + "\"}";
    std::string why;
    auto report = [&](const char* when) -> std::optional<std::string> {
        std::string why2;
        const qd::Json clip = bridge(m_project, "clip.get", params, why2);
        if (clip.isNull()) {
            std::fprintf(stderr, "probe: %s clip.get failed: %s\n", when, why2.c_str());
            return std::string("effects.probe: ") + when + " clip.get failed: " + why2;
        }
        std::string ids;
        for (const auto& ej : clip.at("effects").asArray()) ids += (ids.empty() ? "" : ", ") + cell(ej.at("id").asString());
        std::fprintf(stderr, "probe: %s clip.get answered for clip %s with %zu effect(s), ids [%s]\n", when,
                     clip.at("id").asString().c_str(), clip.at("effects").asArray().size(), ids.c_str());
        return std::nullopt;
    };
    if (auto bad = report("before:")) return bad;
    const qd_id fx = qd_effect_add(m_project, m_seq, pictureClip, type.c_str());
    std::fprintf(stderr, "probe: qd_effect_add(%s) answered %llu, last error \"%s\"\n", type.c_str(),
                 (unsigned long long)fx, qd_last_error());
    if (!fx) return "effects.probe: " + type + " could not be added: " + std::string(qd_last_error());
    const qd::Json clip = bridge(m_project, "clip.get", params, why);
    if (clip.isNull()) return "effects.probe: after the add, clip.get failed: " + why;
    const std::string clipId = clip.at("id").asString();
    const auto& effects = clip.at("effects").asArray();
    std::string ids;
    bool found = false;
    for (const auto& ej : effects) {
        const std::string id = ej.at("id").asString();
        ids += (ids.empty() ? "" : ", ") + cell(id);
        if (id == std::to_string(fx)) found = true;
    }
    std::fprintf(stderr, "probe: after the add, clip.get answered for clip %s with %zu effect(s), ids [%s]; the add returned %llu\n",
                 clipId.c_str(), effects.size(), ids.c_str(), (unsigned long long)fx);
    if (!found)
        return "effects.probe: " + type + " was added as " + std::to_string(fx) + " and clip.get answered for clip " + clipId +
               " with " + std::to_string(effects.size()) + " effect(s), not including it";
    // Taken off again, so the probe leaves the timeline as it found it and can be run beside the sweep.
    if (qd_effect_remove(m_project, m_seq, pictureClip, fx) != 1)
        return "effects.probe: " + type + " was added and read back, but could not be taken off again: " + qd_last_error();
    std::fprintf(stderr, "probe: %s was added, reported back and taken off again\n", type.c_str());
    // An empty string, not std::nullopt: runAcceptanceStep's contract is that a step it does not know answers
    // std::nullopt, and runCheckScript turns that into "unknown step". A step that succeeded answers nothing.
    return std::string();
}

std::optional<std::string> Editor::runEffectsSweep(const qd::Json& prm) {
    if (!m_project || !m_seq) return "effects.sweep: no sequence: create one and place a clip on it first";
    const std::string out = strp(prm, "out");
    if (out.empty()) return "effects.sweep: no out path";

    // The clip each family goes on. A picture effect on a picture clip, a sound effect on a sound clip: a sound effect
    // offered a picture clip's track is refused by the engine, and a picture effect on a sound clip has nothing to do.
    qd_id pictureClip = 0, soundClip = 0, soundTrack = 0;
    for (const auto& c : m_clips) {
        const bool picture = c.track < m_tracks.size() && m_tracks[c.track].video;
        if (picture && !pictureClip) pictureClip = c.id;
        if (!picture && !soundClip) { soundClip = c.id; soundTrack = m_tracks[c.track].id; }
    }
    if (!pictureClip) return "effects.sweep: no picture clip on the timeline";
    if (!soundClip) return "effects.sweep: no sound clip on the timeline: the sound effects cannot be swept";

    std::string why;
    const qd::Json catalog = bridge(nullptr, "effects.list", "{}", why);
    if (catalog.isNull()) return "effects.sweep: " + why;

    std::ofstream f(slashed(out), std::ios::binary);
    if (!f) return "effects.sweep: cannot write " + out;
    f << "kind\ttype\tname\tcategory\treplaces\tgpu\tparam\tlabel\tptype\tvalue\tmin\tmax\tchoices\tkeyframes\tnote\n";

    std::vector<std::string> failed;
    std::vector<std::string> notClipEffects;  // sources, composites, transitions: not single-input clip effects
    std::vector<std::string> noParams;        // switches with nothing to adjust: listed, not a failure
    int effects = 0, rows = 0;
    const std::string clipGet =
        "{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(pictureClip) + "\"}";
    const std::string soundGet =
        "{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(soundClip) + "\"}";

    // The catalog's own words for the effect, which the engine keeps beside the type.
    auto head = [&](const qd::Json& e, const char* kind, std::string& line) {
        line = std::string(kind) + "\t" + cell(e.at("type").asString()) + "\t" + cell(e.at("name").asString()) + "\t" +
               cell(e.at("category").asString()) + "\t" + cell(e.at("replaces").asString()) + "\t" +
               (e.at("gpu").isBool() && e.at("gpu").asBool() ? "gpu" : "cpu");
    };

    // The picture effects: one node effect on the picture clip, then the clip read back.
    for (const auto& e : catalog.at("video").asArray()) {
        const std::string type = e.at("type").asString();
        ++effects;
        std::string line;
        head(e, "video", line);
        const qd_id fx = qd_effect_add(m_project, m_seq, pictureClip, type.c_str());
        if (!fx) {
            const std::string reason = "the effect could not be added: " + std::string(qd_last_error());
            f << line << "\t(not swept)\t\t\t\t\t\t\t\t" << cell(reason) << '\n';
            // An effect that is not a single-input clip effect - a source, a composite, a transition - cannot go on a
            // clip at all, and that is the engine saying what the effect is, not a defect in it. It is listed with its
            // reason and it is not counted as a failure; everything else that cannot be added is.
            if (std::string(qd_last_error()).find("exactly one input") != std::string::npos) notClipEffects.push_back(type);
            else failed.push_back(type + ": " + reason);
            continue;
        }
        const qd::Json clip = bridge(m_project, "clip.get", clipGet, why);
        const qd::Json* found = nullptr;
        for (const auto& ej : clip.at("effects").asArray())
            if (ej.at("id").asString() == std::to_string(fx)) found = &ej;
        if (!found) {
            // What came back, not only that the effect was not in it: a clip.get that failed and a clip.get that
            // answered without the effect are different faults and each has its own fix.
            std::string seen = clip.isNull() ? std::string("clip.get answered nothing: ") + why : std::string();
            if (seen.empty()) {
                for (const auto& ej : clip.at("effects").asArray())
                    seen += (seen.empty() ? "clip.get reported: " : ", ") + cell(ej.at("id").asString());
                if (seen.empty()) seen = "clip.get reported no effects";
            }
            const std::string reason = "the effect that was just added is not in the clip's report (" + seen + ")";
            f << line << "\t(not read)\t\t\t\t\t\t\t\t" << cell(reason) << '\n';
            failed.push_back(type + ": " + reason);
        } else {
            const auto& params = found->at("params").asArray();
            if (params.empty()) {
                // A fact about the effect, not a fault: black and white, invert and the channel fills are switches.
                f << line << "\t(no parameters)\t\t\t\t\t\t\t\t" << cell("the effect has no parameters") << '\n';
                noParams.push_back(type);
            }
            for (const auto& p : params) {
                std::string choices;
                for (const auto& c : p.at("choices").asArray())
                    choices += (choices.empty() ? "" : ",") + cell(c.asString());
                std::string keys;
                for (const auto& k : p.at("keyframes").asArray()) keys += (keys.empty() ? "" : ",") + num(k.asNumber());
                f << line << '\t' << cell(p.at("key").asString()) << '\t' << cell(p.at("label").asString()) << '\t'
                  << cell(p.at("type").asString()) << '\t' << num(p.at("value").asNumber()) << '\t'
                  << num(p.at("min").asNumber()) << '\t' << num(p.at("max").asNumber()) << '\t' << choices << '\t'
                  << keys << "\t\n";
                ++rows;
            }
        }
        if (qd_effect_remove(m_project, m_seq, pictureClip, fx) != 1)
            failed.push_back(type + ": the effect could not be taken off again: " + qd_last_error());
    }

    // The sound effects: clip audio effects on the sound clip. clip.get reports their values keyed by name, with no
    // label, range or type, which is why those columns are empty here; the sweep records what the program knows rather
    // than inventing the rest.
    for (const auto& e : catalog.at("audio").asArray()) {
        const std::string type = e.at("type").asString();
        ++effects;
        std::string line;
        head(e, "audio", line);
        const qd_id fx = qd_audio_effect_add(m_project, m_seq, soundTrack, soundClip, type.c_str());
        if (!fx) {
            const std::string reason = "the effect could not be added: " + std::string(qd_last_error());
            f << line << "\t(not swept)\t\t\t\t\t\t\t\t" << cell(reason) << '\n';
            if (std::string(qd_last_error()).find("exactly one input") != std::string::npos) notClipEffects.push_back(type);
            else failed.push_back(type + ": " + reason);
            continue;
        }
        const qd::Json clip = bridge(m_project, "clip.get", soundGet, why);
        const qd::Json* found = nullptr;
        for (const auto& ej : clip.at("audioEffects").asArray())
            if (ej.at("id").asString() == std::to_string(fx)) found = &ej;
        if (!found) {
            std::string seen = clip.isNull() ? std::string("clip.get answered nothing: ") + why : std::string();
            if (seen.empty()) {
                for (const auto& ej : clip.at("audioEffects").asArray())
                    seen += (seen.empty() ? "clip.get reported: " : ", ") + cell(ej.at("id").asString());
                if (seen.empty()) seen = "clip.get reported no sound effects";
            }
            const std::string reason = "the sound effect that was just added is not in the clip's report (" + seen + ")";
            f << line << "\t(not read)\t\t\t\t\t\t\t\t" << cell(reason) << '\n';
            failed.push_back(type + ": " + reason);
        } else {
            const auto& params = found->at("params").asObject();
            if (params.empty()) {
                f << line << "\t(no parameters)\t\t\t\t\t\t\t\t" << cell("the effect has no parameters") << '\n';
                noParams.push_back(type);
            }
            for (const auto& [key, value] : params) {
                f << line << '\t' << cell(key) << "\t\t\t" << num(value.asNumber()) << "\t\t\t\t\n";
                ++rows;
            }
        }
    }
    f.close();
    if (!f) return "effects.sweep: the write to " + out + " failed";

    std::fprintf(stderr,
                 "effects.sweep: %d effects, %d parameter rows, %d failures, %d not single-input clip effects, "
                 "%d with no parameters, written to %s\n",
                 effects, rows, int(failed.size()), int(notClipEffects.size()), int(noParams.size()), out.c_str());
    if (!noParams.empty()) {
        std::string names;
        for (const auto& n : noParams) names += (names.empty() ? "" : ", ") + n;
        std::fprintf(stderr, "effects.sweep: with no parameters: %s\n", names.c_str());
    }
    if (failed.empty()) return std::string();  // done: std::nullopt would be read as an unknown step
    std::string message = "effects.sweep: " + std::to_string(failed.size()) + " of " + std::to_string(effects) +
                          " effects failed: ";
    for (std::size_t i = 0; i < failed.size(); ++i) message += (i ? "; " : "") + failed[i];
    return message;
}

}  // namespace fd

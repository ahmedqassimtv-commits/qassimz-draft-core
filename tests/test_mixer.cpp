// The Audio Track Mixer: outputs and submixes, sends, automation, the mix strip, and how loud each strip is.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "qassimz/draft.h"
#include "qd/audio/MixMeters.h"
#include "qd/core/Json.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MXTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MXCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

// Four seconds of a steady 0.2: its level can be read off any sample.
std::string steady() {
    const fs::path d = fs::temp_directory_path() / "qd_mixer";
    std::error_code ec;
    fs::create_directories(d, ec);
    const std::string path = (d / "steady.wav").string();
    if (fs::exists(path)) return path;
    EncodeSettings es;
    es.audioOnly = true;
    es.audioCodec = "pcm_s16le";
    es.audioFormat = AudioFormat{48000, 2};
    auto w = createMediaWriter(path, es);
    if (!w) return {};
    for (int i = 0; i < 40; ++i) {
        AudioBuffer a(4800, 2);
        for (float& s : a.samples()) s = 0.2f;
        MUST(w.value()->writeAudio(a));
    }
    MUST(w.value()->finish());
    return path;
}

struct Desk {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    TrackPtr a, b;
    explicit Desk(const std::string& file) {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        a = ed.addTrack(*seq, TrackType::Audio).value();
        b = ed.addTrack(*seq, TrackType::Audio).value();
        MUST(ed.addMediaClip(*seq, a->id, file, Rational(0)).ok());
        MUST(ed.addMediaClip(*seq, b->id, file, Rational(0)).ok());
    }
    float left(double at) {
        Renderer r(*project);
        auto s = r.renderAudio(*seq, Rational(int64_t(at * 1000), 1000), 64);
        MXCHECK(s.ok());
        return s ? s.value().data()[0] : -1;
    }
};
bool near(float a, float b) { return std::fabs(a - b) < 0.004f; }

}  // namespace

MXTEST(mixer_submixes_carry_what_plays_into_them) {
    const std::string file = steady();
    MXCHECK(!file.empty());
    if (file.empty()) return;
    Desk d(file);
    MXCHECK(near(d.left(1), 0.4f));
    auto sub = d.ed.addSubmix(*d.seq);
    MXCHECK(sub.ok() && sub.value()->name == "Submix 1");
    const ObjectId s1 = sub.value()->id;
    MXCHECK(d.ed.routeStrip(*d.seq, d.a->id, s1).ok());
    MXCHECK(near(d.left(1), 0.4f));  // through it at 0 dB: the same sound
    MXCHECK(d.ed.editMixer(*d.seq, "Track Volume", [&]() -> Result<void> { sub.value()->volumeDb = -6.0206f; return {}; }).ok());
    MXCHECK(near(d.left(1), 0.3f));
    // Alone: the submix lets what plays into it be heard, and nothing else.
    sub.value()->solo = true;
    MXCHECK(near(d.left(1), 0.1f));
    sub.value()->solo = false;
    // Into another submix, which comes after it whatever the order they were made in; a ring is refused.
    const ObjectId s2 = d.ed.addSubmix(*d.seq).value()->id;
    MXCHECK(d.ed.routeStrip(*d.seq, s1, s2).ok() && near(d.left(1), 0.3f));
    MXCHECK(!d.ed.routeStrip(*d.seq, s2, s1).ok() && !d.ed.routeStrip(*d.seq, s1, s1).ok());
    MXCHECK(!d.ed.setSend(*d.seq, s2, 0, {s1}).ok());
    d.seq->findSubmix(s2)->muted = true;
    MXCHECK(near(d.left(1), 0.2f));
    d.seq->findSubmix(s2)->muted = false;
    // A copy to a submix, from after the track's volume and from before it.
    MXCHECK(d.ed.setSend(*d.seq, d.b->id, 0, {s2, -6.0206f}).ok());
    MXCHECK(near(d.left(1), 0.4f));
    d.b->volumeDb = -96.0f;
    MXCHECK(near(d.left(1), 0.1f));
    MXCHECK(d.ed.setSend(*d.seq, d.b->id, 0, {s2, -6.0206f, 0, false, true}).ok() && d.b->sends.size() == 1);
    MXCHECK(near(d.left(1), 0.2f));
    d.b->volumeDb = 0.0f;
    // The file keeps all of it.
    auto again = Sequence::fromJson(d.seq->toJson());
    MXCHECK(again.ok() && again.value()->submixes.size() == 2 && again.value()->mix->id == d.seq->mix->id);
    MXCHECK(again.ok() && again.value()->toJson().dump(0) == d.seq->toJson().dump(0));
    // Without it, the tracks play into the mix; and each step can be taken back.
    MXCHECK(d.ed.removeSubmix(*d.seq, s2).ok() && d.seq->submixes.size() == 1 && d.b->sends.empty() && d.seq->findSubmix(s1)->output == 0);
    MXCHECK(near(d.left(1), 0.3f));
    MXCHECK(d.ed.history().undo() && d.seq->submixes.size() == 2 && d.b->sends.size() == 1 && d.seq->findSubmix(s1)->output == s2);
}

// Track Output Channel Assignments: which sides of the mix the two sides of a track are heard on.
MXTEST(mixer_a_track_is_heard_on_the_channels_it_is_given) {
    const std::string file = steady();
    MXCHECK(!file.empty());
    if (file.empty()) return;
    Desk d(file);
    d.b->muted = true;
    d.a->pan = 0.0f;
    const auto sides = [&]() -> std::pair<float, float> {
        Renderer r(*d.project);
        auto s = r.renderAudio(*d.seq, Rational(1), 64);
        MXCHECK(s.ok());
        return s ? std::pair{s.value().data()[0], s.value().data()[1]} : std::pair{-1.f, -1.f};
    };
    const auto heard = [&](float left, float right) {
        const auto [l, r] = sides();
        return near(l, left) && near(r, right);
    };
    using O = Track::Outs;
    MXCHECK(heard(0.2f, 0.2f));
    d.a->outs = {O::kLeft, O::kLeft};  // both sides on the left: added up there
    MXCHECK(heard(0.4f, 0));
    d.a->outs = {0, O::kRight};
    MXCHECK(heard(0, 0.2f));
    d.a->outs = {O::kBoth, 0};
    MXCHECK(heard(0.2f, 0.2f));
    d.a->outs = {0, 0};
    MXCHECK(heard(0, 0));
    // The two sides change places, seen where they are not the same.
    d.a->pan = -1.0f;
    d.a->outs = {};
    const auto [l, r] = sides();
    MXCHECK(l > 0.1f && near(r, 0));
    d.a->outs = {O::kRight, O::kLeft};
    MXCHECK(heard(0, l));
    d.a->pan = 0.0f;

    // Into a submix it goes as it is; the submix has its own.
    d.a->outs = {O::kRight, O::kRight};
    const TrackPtr sub = d.ed.addSubmix(*d.seq).value();
    MXCHECK(d.ed.routeStrip(*d.seq, d.a->id, sub->id).ok() && heard(0.2f, 0.2f));
    sub->outs = {O::kLeft, 0};
    MXCHECK(heard(0.2f, 0));

    // The file keeps them, and says nothing of a track that has none of its own.
    const Json kept = d.seq->toJson();
    auto again = Sequence::fromJson(kept);
    MXCHECK(again.ok() && again.value()->audioTracks[0]->outs == d.a->outs && again.value()->submixes[0]->outs == sub->outs);
    MXCHECK(again.ok() && again.value()->audioTracks[1]->outs == O{} && d.b->toJson().dump(0).find("\"outs\"") == std::string::npos);
    Track odd;
    odd.mixerFromJson(Json::parse(R"({"outs":[9,-4]})").value());  // a file that was tampered with: no other bits come in
    MXCHECK((odd.outs.left & ~O::kBoth) == 0 && (odd.outs.right & ~O::kBoth) == 0);
}

MXTEST(mixer_output_channels_are_set_and_taken_back) {
    qd_project* p = qd_project_new("outs");
    MXCHECK(p != nullptr);
    if (!p) return;
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), track = qd_track_add(p, seq, 1);
    const auto outs = [&](qd_id id) -> std::pair<int, int> {
        const Json all = Json::parse(qd_mixer_json(p, seq, 0)).value();
        for (const Json& s : all.asArray())
            if (s.at("id").asU64(0) == id) return {int(s.at("outs").asArray().at(0).asInt()), int(s.at("outs").asArray().at(1).asInt())};
        return {-1, -1};
    };
    MXCHECK((outs(track) == std::pair{1, 2}));
    MXCHECK(qd_track_set_outs(p, seq, track, 2, 1) == 1 && (outs(track) == std::pair{2, 1}));
    MXCHECK(qd_undo(p) && (outs(track) == std::pair{1, 2}));
    MXCHECK(qd_redo(p) && (outs(track) == std::pair{2, 1}));
    MXCHECK(qd_track_set_outs(p, seq, track, 4, 1) == 0 && qd_track_set_outs(p, seq, track, 1, -1) == 0 && (outs(track) == std::pair{2, 1}));
    const Json all = Json::parse(qd_mixer_json(p, seq, 0)).value();
    MXCHECK(qd_track_set_outs(p, seq, all.asArray().back().at("id").asU64(0), 1, 1) == 0);  // the mix
    qd_project_free(p);
}

MXTEST(mixer_mix_strip_is_the_last_word) {
    const std::string file = steady();
    if (file.empty()) return;
    Desk d(file);
    d.seq->mix->volumeDb = -6.0206f;
    MXCHECK(near(d.left(1), 0.2f));
    auto fx = AudioEffectRegistry::instance().create("afx.invert");
    MXCHECK(fx != nullptr);
    if (fx) d.seq->mix->audioEffects.push_back(fx);
    MXCHECK(near(d.left(1), -0.2f));
    d.seq->mix->muted = true;
    MXCHECK(near(d.left(1), 0.0f));
}

MXTEST(mixer_automation_is_written_read_and_put_aside) {
    const std::string file = steady();
    if (file.empty()) return;
    Desk d(file);
    d.b->muted = true;
    d.a->volumeDb.setKeyframe(Rational(1), 0.0f);
    d.a->volumeDb.setKeyframe(Rational(2), -40.0f);
    MXCHECK(near(d.left(0.5), 0.2f) && near(d.left(3), 0.002f));
    d.a->automation = Automation::Off;
    MXCHECK(near(d.left(3), 0.2f));
    d.a->automation = Automation::Read;
    d.a->heldVolumeDb = -6.0206f;  // a hand on it
    MXCHECK(near(d.left(3), 0.1f));
    d.a->heldVolumeDb.reset();

    // Through the program's own door: a stretch written over what was there leaves the rest as it was.
    qd_project* p = qd_project_new("mixer");
    MXCHECK(p != nullptr);
    if (!p) return;
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), track = qd_track_add(p, seq, 1);
    MXCHECK(qd_clip_add_media(p, seq, track, file.c_str(), 0, 0, 0) != 0);
    const auto strip = [&](std::size_t i, double t) { return Json::parse(qd_mixer_json(p, seq, t)).value().asArray().at(i); };
    std::size_t at = 0;
    for (const auto all = Json::parse(qd_mixer_json(p, seq, 0)).value(); at < all.size() && all.asArray()[at].at("id").asU64(0) != track; ++at) {}
    const double ramp[] = {1.0, 0.0, 1.25, -5.0, 1.5, -10.0, 1.75, -15.0, 2.0, -20.0};
    MXCHECK(qd_track_write_levels(p, seq, track, "volume", 1.0, 2.0, ramp, 5) == 1);
    MXCHECK(std::fabs(strip(at, 1.5).at("volumeDb").asNumber() + 10) < 0.01 && strip(at, 0).at("volumeAnimated").asBool());
    MXCHECK(std::fabs(strip(at, 0.5).at("volumeDb").asNumber()) < 0.01 && std::fabs(strip(at, 3).at("volumeDb").asNumber()) < 0.01);
    const double flat[] = {1.4, -3.0, 1.6, -3.0};
    MXCHECK(qd_track_write_levels(p, seq, track, "volume", 1.4, 1.6, flat, 2) == 1);
    MXCHECK(std::fabs(strip(at, 1.5).at("volumeDb").asNumber() + 3) < 0.01 && std::fabs(strip(at, 1.2).at("volumeDb").asNumber() + 4) < 0.05 &&
            std::fabs(strip(at, 1.8).at("volumeDb").asNumber() + 16) < 0.05);
    MXCHECK(qd_track_write_levels(p, seq, track, "volume", 0, 100, nullptr, 0) == 1 && !strip(at, 0).at("volumeAnimated").asBool());
    MXCHECK(qd_undo(p) && strip(at, 0).at("volumeAnimated").asBool());

    // Effects of a strip, submixes and sends, by the same door.
    const qd_id fx = qd_audio_effect_add(p, seq, track, 0, "afx.delay");
    MXCHECK(fx != 0 && qd_audio_effect_set(p, seq, track, 0, fx, "time", 120, -1) == 1);
    MXCHECK(strip(at, 0).at("effects").size() == 1 && strip(at, 0).at("effects").asArray()[0].at("params").at("time").asNumber() == 120);
    MXCHECK(qd_clip_effect_edit(p, seq, track, fx, "enable", 0) == 1 && !strip(at, 0).at("effects").asArray()[0].at("enabled").asBool());
    MXCHECK(qd_clip_effect_edit(p, seq, track, fx, "remove", 0) == 1 && strip(at, 0).at("effects").size() == 0);
    const qd_id sub = qd_submix_add(p, seq, nullptr);
    MXCHECK(sub != 0 && qd_track_set_output(p, seq, track, sub) == 1 && qd_track_set_output(p, seq, sub, track) == 0);
    MXCHECK(qd_track_set_send(p, seq, track, 0, sub, -3, 0, 0, 1) == 1 && strip(at, 0).at("sends").asArray()[0].at("preFader").asBool());
    MXCHECK(qd_track_set_send(p, seq, track, 0, 0, 0, 0, 0, 0) == 1 && strip(at, 0).at("sends").size() == 0);
    MXCHECK(qd_track_set(p, seq, sub, "automation", 4) == 1 && qd_track_set(p, seq, sub, "automation", 5) == 0);
    MXCHECK(qd_submix_remove(p, seq, sub) == 1 && strip(at, 0).at("output").asU64(9) == 0);
    qd_project_free(p);
}

MXTEST(mixer_levels_are_told_for_every_strip) {
    const std::string file = steady();
    if (file.empty()) return;
    Desk d(file);
    d.b->volumeDb = -6.0206f;
    MixMeters meters;
    Renderer r(*d.project);
    r.setMeters(&meters);
    for (int i = 0; i < 48; ++i) MXCHECK(r.renderAudio(*d.seq, Rational(i * 1000, 48000), 1000).ok());
    const auto level = [&](ObjectId id, double t) {
        for (const auto& [strip, peak] : meters.at(t, 0.05))
            if (strip == id) return peak[0];
        return -1.0f;
    };
    MXCHECK(near(level(d.a->id, 0.5), 0.2f) && near(level(d.b->id, 0.5), 0.1f) && near(level(d.seq->mix->id, 0.5), 0.3f));
    MXCHECK(level(d.a->id, 3) == -1.0f);  // nothing was mixed there
}

// What the opening screen says: the names of what this thread loads, and nothing once it no longer asks.
MXTEST(loading_is_told_by_name) {
    std::vector<std::string> names;
    qd_on_loading([](const char* name, void* user) { static_cast<std::vector<std::string>*>(user)->push_back(name); }, &names);
    (void)qd_node_types_json();
    MXCHECK(names.size() > 200 && std::find(names.begin(), names.end(), "Gaussian Blur") != names.end());
    qd_on_loading(nullptr, nullptr);
    const std::size_t told = names.size();
    (void)qd_node_types_json();
    MXCHECK(names.size() == told);
}

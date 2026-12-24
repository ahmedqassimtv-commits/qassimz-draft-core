// Fades in the engine: a sound comes up and goes down with even loudness, a cut and a save keep them right.
#include <cmath>
#include <functional>
#include <memory>

#include "qassimz/draft.h"
#include "qd/core/Json.h"
#include "qd/timeline/Timeline.h"

using namespace qd;
void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define FDTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define FDCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

FDTEST(fades_rise_fall_and_share_a_short_clip) {
    Clip c;
    c.duration = Rational(4);
    FDCHECK(c.fadeAt(Rational(0)) == 1.0f && c.fadeAt(Rational(4)) == 1.0f);
    c.fadeIn = Rational(1);
    c.fadeOut = Rational(2);
    FDCHECK(c.fadeAt(Rational(0)) == 0.0f && std::fabs(c.fadeAt(Rational(1, 2)) - 0.5f) < 1e-6f && c.fadeAt(Rational(3, 2)) == 1.0f && std::fabs(c.fadeAt(Rational(3)) - 0.5f) < 1e-6f);
    auto back = Clip::fromJson(c.toJson());
    FDCHECK(back && back.value()->fadeIn == c.fadeIn && back.value()->fadeOut == c.fadeOut);
    c.duration = Rational(3, 2);  // trimmed to half of them: they meet, and it still comes up and goes down
    FDCHECK(c.fadeAt(Rational(0)) == 0.0f && c.fadeAt(Rational(1, 2)) > 0.99f && c.fadeAt(Rational(3, 2)) < 1e-6f);
}

FDTEST(fades_are_heard_and_a_cut_keeps_each_end) {
    qd_project* p = qd_project_new("Fades");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), a = qd_track_add(p, seq, QD_TRACK_AUDIO);
    qd_id ids[4]{};
    qd_clip_add_media_linked(p, seq, 0, a, QD_SOURCE_DIR "/tests/media/acceptance/clip-a.mp4", 0, 0, 3, ids, 4);
    const qd_id clip = ids[0] ? ids[0] : ids[1];
    const auto level = [&](double from) {
        qd_loudness l{};
        return qd_sequence_measure_loudness(p, seq, from, from + 0.5, &l) == 1 ? l.sample_peak : 0.0;
    };
    const double start = level(0), middle = level(1.6), end = level(2.5);
    FDCHECK(clip && qd_clip_set_fades(p, seq, clip, 2, -1) == 1);
    FDCHECK(level(0) < start - 5 && std::fabs(level(2.2) - middle) < 1 && std::fabs(level(2.5) - end) < 0.5);  // a quarter of the way: 38 % of it
    FDCHECK(qd_clip_set_fades(p, seq, clip, std::nan(""), 0) == 0 && qd_clip_set_fades(p, seq, 12345, 1, 1) == 0);
    FDCHECK(qd_clip_set_fades(p, seq, clip, 0.4, 0.6) == 1);
    const std::string q = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}";
    const auto clips = [&]() -> std::vector<Json> { const Json r = Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value(); return Json(r.at("result").at("audioTracks").asArray().front().at("clips")).asArray(); };
    FDCHECK(qd_clip_split(p, seq, clip, 1.5) != 0);
    const auto both = clips();
    FDCHECK(both.size() == 2);
    if (both.size() == 2) {
        FDCHECK(std::fabs(both[0].at("fadeIn").asNumber(0) - 0.4) < 1e-6 && both[0].at("fadeOut").asNumber(0) == 0);
        FDCHECK(both[1].at("fadeIn").asNumber(0) == 0 && std::fabs(both[1].at("fadeOut").asNumber(0) - 0.6) < 1e-6);
    }
    qd_project_free(p);
}

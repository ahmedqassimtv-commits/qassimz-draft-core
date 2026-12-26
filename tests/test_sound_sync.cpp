// Recordings of one event brought together by their sound; what the mixer wrote going along with a clip; cuts that do not click.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <random>

#include "qd/audio/SoundSync.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define YTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define YCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)
using namespace qd;
namespace fs = std::filesystem;

namespace {
// Syllables of all heights with uneven rests, as a talk has them.
std::vector<double> talk(double seconds, int rate, unsigned seed) {
    std::mt19937 any(seed);
    const auto u = [&] { return double(any()) / 4294967296.0; };
    std::vector<double> out(std::size_t(seconds * rate), 0.0);
    for (double t = 0; t < seconds;) {
        t += 0.05 + u() * (u() < 0.15 ? 1.5 : 0.15);
        const double length = 0.05 + u() * 0.25, pitch = 200 + u() * u() * 2800, loud = 0.2 + u() * 0.6;
        for (std::size_t i = std::size_t(t * rate); i < out.size() && double(i) < (t + length) * rate; ++i) {
            const double k = double(i) / rate - t;
            out[i] += loud * std::sin(3.14159265 * k / length) * (std::sin(6.2831853 * pitch * k) + 0.3 * (u() - 0.5));
        }
        t += length;
    }
    return out;
}
// One recorder in the room: from second `from`, its clock, its level, its noise and the walls.
std::vector<float> heard(const std::vector<double>& room, int roomRate, double from, double seconds, int rate, double clock, double gain, double noise, double walls) {
    std::mt19937 any(99);
    std::vector<float> out(std::size_t(seconds * rate), 0.f);
    const auto at = [&](double t) {
        const double x = t * roomRate;
        if (x < 0 || x >= double(room.size() - 1)) return 0.0;
        const std::size_t k = std::size_t(x);
        return room[k] + (room[k + 1] - room[k]) * (x - double(k));
    };
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t = from + double(i) / rate * clock;
        out[i] = float(gain * (at(t) + walls * at(t - 0.031) + walls * 0.7 * at(t - 0.083)) + noise * (double(any()) / 2147483648.0 - 1));
    }
    return out;
}
std::string wav(const char* name, const std::vector<float>& mono, int rate) {
    const std::string path = (fs::temp_directory_path() / name).string();
    EncodeSettings es;
    es.audioOnly = true, es.audioCodec = "pcm_s16le", es.audioFormat = AudioFormat{rate, 1};
    auto w = createMediaWriter(path, es);
    YCHECK(w.ok());
    if (!w) return path;
    AudioBuffer a(mono.size(), 1);
    std::copy(mono.begin(), mono.end(), a.data());
    YCHECK(w.value()->writeAudio(a).ok() && w.value()->finish().ok());
    return path;
}
}  // namespace

YTEST(two_recordings_find_each_other) {
    constexpr int kRoom = 16000;
    const auto room = talk(420, kRoom, 3);
    const auto first = audio::soundPrint(heard(room, kRoom, 0, 420, audio::kSyncRate, 1, 0.5, 0.002, 0));
    struct Case { const char* what; double from, seconds, clock, gain, noise, walls; };
    for (const Case& c : {Case{"the same", 100, 60, 1, 0.5, 0.002, 0}, Case{"very quiet, far away", 200, 120, 1, 0.004, 0.0008, 0.5}, Case{"more noise than voice", 80, 300, 1, 0.1, 0.12, 0.4},
                          Case{"a clock that runs", 10, 400, 1.0001, 0.1, 0.01, 0.4}, Case{"began before", -20, 120, 1, 0.3, 0.005, 0.2}}) {
        const auto m = audio::matchSounds(first, audio::soundPrint(heard(room, kRoom, c.from, c.seconds, audio::kSyncRate, c.clock, c.gain, c.noise, c.walls)), true);
        YCHECK(m.has_value());
        if (!m) continue;
        const double start = m->offset - c.from, end = m->offset + c.seconds * m->rate - c.from - c.seconds * c.clock;
        if (std::fabs(start) > 0.001 || std::fabs(end) > 0.001 || m->sure < audio::kSure) std::printf("  %s: off by %g and %g, sure %g\n", c.what, start, end, m->sure);
        YCHECK(m->sure >= audio::kSure && std::fabs(start) < 0.001 && std::fabs(end) < 0.001);
    }
    const auto other = audio::matchSounds(first, audio::soundPrint(heard(talk(60, kRoom, 77), kRoom, 0, 60, audio::kSyncRate, 1, 0.5, 0.01, 0)), true);
    YCHECK(!other || other->sure < audio::kSure);  // another talk is not taken for this one
}

YTEST(clips_are_lined_up_by_way_of_each_other) {
    if (!mediaBackendAvailable()) return;
    constexpr int kRoom = 16000;
    const auto room = talk(150, kRoom, 5);
    // The third shares nothing with the first, only with the second; the fourth is of another place.
    const std::string a = wav("qd_sync_1.wav", heard(room, kRoom, 0, 60, 16000, 1, 0.5, 0.002, 0), 16000), b = wav("qd_sync_2.wav", heard(room, kRoom, 40, 80, 16000, 1.0002, 0.05, 0.002, 0.3), 16000),
                      c = wav("qd_sync_3.wav", heard(room, kRoom, 100, 40, 16000, 1, 0.2, 0.002, 0), 16000), d = wav("qd_sync_4.wav", heard(talk(30, kRoom, 8), kRoom, 0, 30, 16000, 1, 0.5, 0.002, 0), 16000);
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("S", 64, 36, FrameRate{Rational(25)});
    Editor ed{p};
    std::vector<ObjectId> ids;
    for (const auto& file : {a, b, c, d}) {
        auto t = ed.addTrack(*seq, TrackType::Audio);
        auto clip = ed.addMediaClip(*seq, t.value()->id, file, Time(3));
        YCHECK(clip.ok());
        if (!clip) return;
        ids.push_back(clip.value()->id);
    }
    const auto places = ed.listenTogether(*seq, ids, true);
    YCHECK(places.ok());
    if (!places) return;
    YCHECK(seq->findClip(ids[1]).second->start == Time(3));  // listening moves nothing
    YCHECK(places.value()[1].found && places.value()[2].found && !places.value()[3].found);
    YCHECK(ed.placeSounds(*seq, places.value()).ok());
    const auto start = [&](int i) { return seq->findClip(ids[std::size_t(i)]).second->start.toDouble(); };
    std::printf("  %g %g %g, speed %g\n", start(1), start(2), start(3), seq->findClip(ids[1]).second->speed.toDouble());
    YCHECK(std::fabs(start(1) - 43) < 0.002 && std::fabs(start(2) - 103) < 0.003 && start(0) == 3 && start(3) == 3);
    const auto& second = *seq->findClip(ids[1]).second;
    YCHECK(std::fabs(second.duration.toDouble() - 80 * 1.0002) < 0.003);  // it lasts as long as what it recorded did
    ed.undo();
    YCHECK(start(1) == 3 && seq->findClip(ids[1]).second->speed == Rational(1));
}

YTEST(what_the_mixer_wrote_goes_with_the_clip) {
    if (!mediaBackendAvailable()) return;
    const std::string file = wav("qd_sync_tone.wav", std::vector<float>(48000 * 10, 0.25f), 48000);
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("S", 64, 36, FrameRate{Rational(25)});
    Editor ed{p};
    const auto one = ed.addTrack(*seq, TrackType::Audio).value(), two = ed.addTrack(*seq, TrackType::Audio).value();
    const ObjectId clip = ed.addMediaClip(*seq, one->id, file, Time(2)).value()->id;
    one->volumeDb.setKeyframe(Time(1), 0), one->volumeDb.setKeyframe(Time(4), -12), one->volumeDb.setKeyframe(Time(6), -3), one->volumeDb.setKeyframe(Time(20), 0);
    const float mid = one->volumeDb.valueAt(Time(5));
    YCHECK(ed.moveClip(*seq, clip, Time(7), 0).ok());
    YCHECK(one->volumeDb.valueAt(Time(5)) == mid);  // as it always was: the track's own time
    ed.undo();
    YCHECK(ed.setSoundHabit(*seq, &Sequence::automationFollows, true).ok());
    YCHECK(ed.moveClip(*seq, clip, Time(7), 0).ok());
    YCHECK(std::fabs(one->volumeDb.valueAt(Time(10)) - mid) < 1e-4f && std::fabs(one->volumeDb.valueAt(Time(9)) + 12) < 1e-4f && one->volumeDb.valueAt(Time(20)) == 0);
    ed.undo();
    YCHECK(one->volumeDb.keyframes().size() == 4 && one->volumeDb.valueAt(Time(4)) == -12);
    YCHECK(ed.moveClip(*seq, clip, Time(3), two->id).ok());  // to another track
    YCHECK(std::fabs(two->volumeDb.valueAt(Time(5)) + 12) < 1e-4f && std::fabs(two->volumeDb.valueAt(Time(6)) - mid) < 1e-4f);
    ed.undo();
    YCHECK(!two->volumeDb.isAnimated());
    ed.redo();
    YCHECK(two->volumeDb.isAnimated());
}

YTEST(a_cut_does_not_click) {
    if (!mediaBackendAvailable()) return;
    std::vector<float> wave(48000 * 4);
    for (std::size_t i = 0; i < wave.size(); ++i) wave[i] = float(0.5 * std::cos(double(i) * 0.02));
    const std::string file = wav("qd_soft.wav", wave, 48000);
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("S", 64, 36, FrameRate{Rational(25)});
    Editor ed{p};
    const auto track = ed.addTrack(*seq, TrackType::Audio).value();
    YCHECK(ed.addMediaClip(*seq, track->id, file, Time(1), Time(0), Time(1)).ok() && ed.addMediaClip(*seq, track->id, file, Time(2), Time(1), Time(1)).ok() && ed.addMediaClip(*seq, track->id, file, Time(3), Time(5, 2), Time(1)).ok());
    Renderer r(*p);
    const auto step = [&](double at) {  // the largest step from one sample to the next about a place
        const auto a = r.renderAudio(*seq, Time(std::llround(at * 1000) - 5, 1000), 480).value();
        float most = 0;
        for (std::size_t i = 1; i < a.frames(); ++i) most = std::max(most, std::fabs(a.data()[i * 2] - a.data()[(i - 1) * 2]));
        return most;
    };
    const float hard = step(1), goesOn = step(2);
    seq->softCuts = true, seq->touch();
    YCHECK(hard > 0.2f && step(1) < 0.02f && step(3) < 0.03f && step(4) < 0.03f);
    YCHECK(step(2) == goesOn && goesOn < 0.02f);  // a cut in a sound that simply goes on is not touched
}

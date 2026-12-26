// Sound with more or fewer channels than two: what a sequence is mixed to, what a track holds and where it stands, what a
// device or a file with other channels is given, and the effects and the meter that go with it.
#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "qassimz/draft.h"
#include "qd/audio/Channels.h"
#include "qd/audio/Loudness.h"
#include "qd/core/Json.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/Media.h"
#include "qd/playback/Playback.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
using audio::MixFormat;
using audio::Mixdown;
using audio::TrackSound;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MCTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MCCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

// How often this thread asked for memory while it was told to count. Left alone where a sanitizer has its own.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define QD_COUNTS_MEMORY 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define QD_COUNTS_MEMORY 0
#endif
#endif
#if !defined(QD_COUNTS_MEMORY) && defined(__GNUC__)
#define QD_COUNTS_MEMORY 1
#elif !defined(QD_COUNTS_MEMORY)
#define QD_COUNTS_MEMORY 0
#endif
#if QD_COUNTS_MEMORY
static thread_local bool t_counting = false;
static thread_local int t_asked = 0;
void* operator new(std::size_t n) {
    if (t_counting) ++t_asked;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#endif

namespace {

constexpr int kRate = 48000;

// A file whose every channel holds a level of its own (steady) or a pitch of its own.
std::string soundFile(const std::string& name, int channels, bool pitches, double seconds = 3) {
    const fs::path d = fs::temp_directory_path() / "qd_multichannel";
    std::error_code ec;
    fs::create_directories(d, ec);
    const std::string path = (d / name).string();
    EncodeSettings es;
    es.audioOnly = true;
    es.audioCodec = "pcm_f32le";
    es.audioFormat = AudioFormat{kRate, channels};
    auto w = createMediaWriter(path, es);
    if (!w) return {};
    AudioBuffer a(std::size_t(seconds * kRate), channels);
    for (std::size_t i = 0; i < a.frames(); ++i)
        for (int c = 0; c < channels; ++c)
            a.data()[i * std::size_t(channels) + std::size_t(c)] = pitches ? 0.3f * float(std::sin(2 * 3.14159265358979 * (c == 3 ? 60 : 400 + 300 * c) * double(i) / kRate)) : 0.02f * float(c + 1);
    MUST(w.value()->writeAudio(a));
    MUST(w.value()->finish());
    return path;
}

struct Desk {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    explicit Desk(int channels, bool numbered = false) {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        seq->audioFormat.channels = channels;
        seq->multichannel = numbered;
    }
    TrackPtr track(const std::string& file, TrackSound sound = TrackSound::Standard) {
        TrackPtr t = ed.addTrack(*seq, TrackType::Audio, {}, sound).value();
        if (!file.empty()) MCCHECK(ed.addMediaClip(*seq, t->id, file, Rational(0)).ok());
        return t;
    }
    std::vector<float> at(double seconds) {
        Renderer r(*project);
        auto s = r.renderAudio(*seq, Rational(int64_t(seconds * 1000), 1000), 64);
        MCCHECK(s.ok());
        return s ? std::vector<float>(s.value().samples().begin(), s.value().samples().begin() + s.value().channels()) : std::vector<float>();
    }
    AudioBuffer all(int64_t from, std::size_t frames, std::size_t block) {
        Renderer r(*project);
        AudioBuffer out(frames, seq->audioFormat.channels);
        for (std::size_t done = 0; done < frames; done += block) {
            const std::size_t n = std::min(block, frames - done);
            auto s = r.renderAudio(*seq, Rational(from + int64_t(done), kRate), n);
            MCCHECK(s.ok());
            if (s) std::copy(s.value().samples().begin(), s.value().samples().end(), out.data() + done * std::size_t(out.channels()));
        }
        return out;
    }
};

// 5.1 in two by this way, for as long as it stands.
struct Down {
    Mixdown was = audio::mixdown();
    explicit Down(Mixdown how) { audio::setMixdown(how); }
    ~Down() { audio::setMixdown(was); }
};

bool are(const std::vector<float>& a, std::vector<float> b, float off = 0.0005f) {
    bool same = a.size() == b.size();
    for (std::size_t i = 0; same && i < a.size(); ++i) same = std::fabs(a[i] - b[i]) < off;
    if (!same) {
        std::printf("  got");
        for (const float v : a) std::printf(" %.4f", double(v));
        std::printf("\n");
    }
    return same;
}

float apart(const AudioBuffer& a, const AudioBuffer& b) {
    float most = a.samples().size() == b.samples().size() ? 0.0f : 1e9f;
    for (std::size_t i = 0; i < std::min(a.samples().size(), b.samples().size()); ++i) most = std::max(most, std::fabs(a.samples()[i] - b.samples()[i]));
    return most;
}

// How much of a pitch is in one channel.
double pitchIn(const AudioBuffer& a, int channel, double hz) {
    double re = 0, im = 0;
    const std::size_t from = a.frames() / 4, to = a.frames() * 3 / 4;
    for (std::size_t i = from; i < to; ++i) {
        const double v = a.data()[i * std::size_t(a.channels()) + std::size_t(channel)], t = 2 * 3.14159265358979 * hz * double(i) / kRate;
        re += v * std::cos(t), im += v * std::sin(t);
    }
    return 2 * std::hypot(re, im) / double(to - from);
}

}  // namespace

// Whatever the sequence is mixed to and whatever is plugged in, every channel is heard, and none of it on one side only.
MCTEST(channels_every_device_hears_all_of_the_mix) {
    for (const int from : {1, 2, 4, 6, 8, 16, 32})
        for (const bool numbered : {false, true})
            for (const int to : {1, 2, 3, 4, 6, 8, 12}) {
                if (numbered && from < 3) continue;
                const MixFormat kind = numbered ? MixFormat::Multichannel : from == 1 ? MixFormat::Mono : from == 2 ? MixFormat::Stereo : from == 6 ? MixFormat::Surround : MixFormat::Multichannel;
                const audio::Shares s = audio::foldShares(kind, from, to, Mixdown::FrontRear);
                float left = 0, right = 0;
                for (int i = 0; i < from; ++i) {
                    float heard = 0;
                    for (int o = 0; o < to; ++o) heard += s.at(o, i), (o % 2 ? right : left) += s.at(o, i);
                    const bool low = kind == MixFormat::Surround && i == 3 && to < 6;  // Front + Rear leaves the low channel out
                    MCCHECK(low ? heard == 0 : heard > 0);
                }
                if (to > 1) MCCHECK(std::fabs(left - right) < 1e-5f);
            }
    // 5.1 in two, by the four ways: each adds up to 1.
    for (const Mixdown how : {Mixdown::Front, Mixdown::FrontRear, Mixdown::FrontLfe, Mixdown::FrontRearLfe}) {
        const audio::Shares s = audio::foldShares(MixFormat::Surround, 6, 2, how);
        float all = 0;
        for (int i = 0; i < 6; ++i) all += s.at(0, i);
        MCCHECK(std::fabs(all - 1) < 1e-5f && s.at(1, 0) == 0 && s.at(0, 1) == 0 && std::fabs(s.at(0, 2) / s.at(0, 0) - 2.0f / 3) < 1e-5f);
    }
    MCCHECK(std::fabs(audio::foldShares(MixFormat::Surround, 6, 2, Mixdown::FrontRear).at(0, 0) - 9.0f / 19) < 1e-6f);
}

MCTEST(channels_a_device_is_fed_without_asking_for_memory) {
    AudioBuffer mix(5000, 6);
    for (std::size_t i = 0; i < mix.samples().size(); ++i) mix.data()[i] = 0.4f * float(std::sin(double(i) * 0.0137));
    const auto fed = [&](std::size_t block, int to, bool count) {
        audio::DeviceFold fold(MixFormat::Surround, 6, to);
        std::size_t at = 0;
        const audio::DeviceFold::Source source = [&](float* out, std::size_t n) {
            n = std::min(n, mix.frames() - at);
            std::copy_n(mix.data() + at * 6, n * 6, out);
            at += n;
            return n;
        };
        AudioBuffer out(5000, to);
        std::array<float, 6> peaks{};
#if QD_COUNTS_MEMORY
        t_asked = 0, t_counting = count;
#endif
        std::size_t got = 0;
        for (std::size_t done = 0; done < 5000; done += block) got += fold.pull(out.data() + done * std::size_t(to), std::min(block, 5000 - done), source, peaks);
#if QD_COUNTS_MEMORY
        t_counting = false;
        MCCHECK(t_asked == 0);
#else
        (void)count;
#endif
        MCCHECK(got == 5000 && peaks[4] > 0.3f);
        return out;
    };
    for (const int to : {1, 2, 6, 8}) {
        const AudioBuffer whole = fed(5000, to, true);
        MCCHECK(apart(whole, fed(480, to, true)) == 0 && apart(whole, fed(77, to, true)) == 0 && whole.peak() > 0.1f);
        // Another device in the middle of playing: the new one goes on from the same sample.
        if (to == 6) MCCHECK(apart(whole, mix) == 0);
    }
}

#if QD_COUNTS_MEMORY
MCTEST(playback_hands_sound_over_without_asking_for_memory) {
    const std::string file = soundFile("six.wav", 6, false);
    if (file.empty()) return;
    Desk d(6);
    d.track(file, TrackSound::Surround);
    PlaybackEngine::Options o;
    PlaybackEngine pe(d.project, d.seq, o);
    MCCHECK(pe.options().audio.channels == 6 && pe.mixFormat() == MixFormat::Surround);
    pe.play();
    std::vector<float> out(480 * 6);
    float heard = 0;
    int asked = 0;
    for (int i = 0; i < 100; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        t_asked = 0, t_counting = true;
        pe.pullAudio(out.data(), 480);
        t_counting = false;
        asked += t_asked;
        for (const float v : out) heard = std::max(heard, v);
    }
    MCCHECK(asked == 0 && heard > 0.1f);
    // One channel alone, and the meters of every channel.
    const auto levels = pe.stripLevels();
    MCCHECK(!levels.empty() && levels.front().second.channels == 6 && std::fabs(levels.front().second[5] - 0.12f) < 0.002f);
    pe.setHeard(static_cast<PlaybackEngine::Heard>(5));
    pe.pullAudio(out.data(), 480);
    MCCHECK(out[0] == 0 && out[3] == 0 && out[5] == 0);
}
#endif

MCTEST(surround_a_track_stands_among_the_speakers) {
    const std::string two = soundFile("two.wav", 2, false), six = soundFile("six.wav", 6, false);
    MCCHECK(!two.empty() && !six.empty());
    if (two.empty() || six.empty()) return;
    Desk d(6);
    const TrackPtr t = d.track(two);  // 0.02 on the left, 0.04 on the right
    const float h = std::sqrt(0.5f);
    MCCHECK(are(d.at(1), {0.02f * h, 0.04f * h, 0, 0, 0.02f * h, 0.04f * h}));  // in the middle of the room
    t->panDepth = -1.0f;
    MCCHECK(are(d.at(1), {0.02f, 0.04f, 0, 0, 0, 0}));
    t->panDepth = 1.0f;
    MCCHECK(are(d.at(1), {0, 0, 0, 0, 0.02f, 0.04f}));
    t->panDepth = -1.0f, t->panCenter = 1.0f;
    MCCHECK(are(d.at(1), {0, 0, 0.06f * h, 0, 0, 0}));
    t->pan = -1.0f;  // all the way to one side there is no middle left
    MCCHECK(are(d.at(1), {0.02f * std::sqrt(2.0f), 0, 0, 0, 0, 0}));
    t->pan = 0.0f, t->panCenter = 0.0f, t->panLfe = 0.0f;
    MCCHECK(are(d.at(1), {0.02f, 0.04f, 0, 0.03f, 0, 0}));
    // The same power wherever a sound stands that is the same on both sides.
    for (const float x : {-1.0f, -0.4f, 0.0f, 0.7f})
        for (const float y : {-1.0f, -0.3f, 0.0f, 1.0f})
            for (const float c : {0.0f, 0.5f, 1.0f}) {
                const audio::Shares s = audio::placeShares(TrackSound::Mono, MixFormat::Surround, 6, {.pan = x, .depth = y, .center = c}, Mixdown::FrontRear);
                float power = 0;
                for (int o = 0; o < 6; ++o) power += s.at(o, 0) * s.at(o, 0);
                // The two halves meet in the centre speaker as one, which is the only place where it is not the plain sum.
                const float l = std::cos((x + 1) * 0.7853982f), r = std::sin((x + 1) * 0.7853982f), front = std::cos((y + 1) * 0.7853982f);
                const float joined = c * std::sin(2 * std::atan2(r, l)) * front * front * (2 * l * r);
                MCCHECK(std::fabs(power - 2 - joined + c * std::sin(2 * std::atan2(r, l)) * front * front) < 0.01f);
            }
    // 5.1 sound on its own kind of track goes straight through, whatever the place says.
    t->muted = true;
    const TrackPtr s = d.track(six, TrackSound::Surround);
    s->pan = 1.0f;
    MCCHECK(are(d.at(1), {0.02f, 0.04f, 0.06f, 0.08f, 0.10f, 0.12f}));
    // Kept in the file, and nothing of it in the file of a stereo sequence.
    t->routes = {3, 12};
    auto again = Sequence::fromJson(d.seq->toJson());
    MCCHECK(again.ok() && again.value()->mixFormat() == MixFormat::Surround && again.value()->audioTracks[1]->sound == TrackSound::Surround);
    MCCHECK(again.ok() && again.value()->toJson().dump(0) == d.seq->toJson().dump(0));
    Desk plain(2);
    plain.track(two);
    const std::string kept = plain.seq->toJson().dump(0);
    for (const char* added : {"multichannel", "sound", "routes", "panDepth", "panCenter", "panLfe"}) MCCHECK(kept.find("\"" + std::string(added) + "\"") == std::string::npos);
}

MCTEST(surround_is_the_same_in_any_blocks) {
    const std::string two = soundFile("tones.wav", 2, true);
    if (two.empty()) return;
    Desk d(6);
    const TrackPtr t = d.track(two), m = d.track(two, TrackSound::Mono);
    t->panDepth.setKeyframe(Rational(0), -1.0f);
    t->panDepth.setKeyframe(Rational(1), 1.0f);
    t->pan.setKeyframe(Rational(1, 4), -1.0f);
    t->pan.setKeyframe(Rational(3, 4), 1.0f);
    t->panLfe.setKeyframe(Rational(0), -20.0f);
    t->panLfe.setKeyframe(Rational(1), 0.0f);
    t->volumeDb.setKeyframe(Rational(0), 0.0f);
    t->volumeDb.setKeyframe(Rational(1), -12.0f);
    m->audioEffects.push_back(AudioEffectRegistry::instance().create("afx.surround_reverb"));
    const TrackPtr sub = d.ed.addSubmix(*d.seq).value();
    MCCHECK(d.ed.routeStrip(*d.seq, m->id, sub->id).ok());
    sub->audioEffects.push_back(AudioEffectRegistry::instance().create("afx.surround_reverb"));
    d.seq->mix->volumeDb.setKeyframe(Rational(0), -3.0f);
    d.seq->mix->volumeDb.setKeyframe(Rational(1), 0.0f);
    const AudioBuffer whole = d.all(0, kRate, kRate);
    MCCHECK(whole.peak() > 0.1f);
    for (const std::size_t block : {std::size_t(1024), std::size_t(777), std::size_t(64)}) MCCHECK(apart(whole, d.all(0, kRate, block)) < 2e-5f);
}

MCTEST(multichannel_tracks_play_into_the_channels_they_are_given) {
    const std::string two = soundFile("two.wav", 2, false), four = soundFile("four.wav", 4, false);
    if (two.empty() || four.empty()) return;
    Desk d(8, true);
    const TrackPtr t = d.track(two);
    MCCHECK(are(d.at(1), {0.02f, 0.04f, 0, 0, 0, 0, 0, 0}));
    t->routes = {1u << 4, 1u << 5};
    MCCHECK(are(d.at(1), {0, 0, 0, 0, 0.02f, 0.04f, 0, 0}));
    t->routes = {1u << 0 | 1u << 6, 1u << 1 | 1u << 7};
    MCCHECK(are(d.at(1), {0.02f, 0.04f, 0, 0, 0, 0, 0.02f, 0.04f}));
    t->routes = {0, 1u << 30};  // nowhere, and a channel that is not there
    MCCHECK(are(d.at(1), std::vector<float>(8, 0.0f)));
    const TrackPtr a = d.track(four, TrackSound::Adaptive);
    MCCHECK(are(d.at(1), {0.02f, 0.04f, 0.06f, 0.08f, 0, 0, 0, 0}));
    a->routes = {1u << 7, 1u << 6, 1u << 5, 1u << 4};
    MCCHECK(are(d.at(1), {0, 0, 0, 0, 0.08f, 0.06f, 0.04f, 0.02f}));
    // The same track in two channels: the first and the third on the left, the others on the right; and in one.
    Desk s(2);
    s.track(four, TrackSound::Adaptive);
    MCCHECK(are(s.at(1), {0.08f, 0.12f}));
    Desk one(1);
    one.track(two);
    MCCHECK(are(one.at(1), {0.03f}));
    Desk mono(2);
    mono.track(two, TrackSound::Mono)->pan = -1.0f;
    MCCHECK(are(mono.at(1), {0.03f * std::sqrt(2.0f), 0}));
}

MCTEST(sequences_of_other_channels_play_inside_each_other) {
    const Down down(Mixdown::FrontRear);
    const std::string two = soundFile("two.wav", 2, false), six = soundFile("six.wav", 6, false);
    if (two.empty() || six.empty()) return;
    Desk d(6);
    d.track(six, TrackSound::Surround);
    const SequencePtr outer = d.project->addSequence("Outer", 320, 180, FrameRate{Rational(25)});
    const TrackPtr t = d.ed.addTrack(*outer, TrackType::Audio).value();
    MCCHECK(d.ed.addNestedClip(*outer, t->id, d.seq->id, Rational(0)).ok());
    d.seq = outer;
    MCCHECK(are(d.at(1), {(9 * 0.02f + 6 * 0.06f + 4 * 0.10f) / 19, (9 * 0.04f + 6 * 0.06f + 4 * 0.12f) / 19}));
    // Stereo inside 5.1, on a 5.1 track: from the front.
    Desk e(2);
    e.track(two);
    const SequencePtr wide = e.project->addSequence("Wide", 320, 180, FrameRate{Rational(25)});
    wide->audioFormat.channels = 6;
    const TrackPtr w = e.ed.addTrack(*wide, TrackType::Audio, {}, TrackSound::Surround).value();
    MCCHECK(e.ed.addNestedClip(*wide, w->id, e.seq->id, Rational(0)).ok());
    e.seq = wide;
    MCCHECK(are(e.at(1), {0.02f, 0.04f, 0, 0, 0, 0}));
}

MCTEST(surround_files_name_their_channels) {
    const Down down(Mixdown::FrontRear);
    if (!mediaBackendAvailable()) return;
    const std::string six = soundFile("sixtones.wav", 6, true);
    if (six.empty()) return;
    Desk d(6);
    d.track(six, TrackSound::Surround);
    struct Kind { const char* file; const char* codec; const char* box; };
    for (const Kind k : {Kind{"out.wav", "pcm_s24le", "wav"}, Kind{"out.m4a", "aac", "ipod"}, Kind{"out.ac3", "ac3", "ac3"}, Kind{"out.flac", "flac", "flac"}, Kind{"out.opus", "libopus", "opus"},
                         Kind{"out.mov", "pcm_s16le", "mov"}}) {
        const auto formats = audioExportFormats();
        if (const auto f = std::ranges::find_if(formats, [&](const ExportFormat& f) { return f.codec == k.codec; }); f != formats.end() && !f->available) continue;
        const std::string path = (fs::temp_directory_path() / "qd_multichannel" / k.file).string();
        Renderer r(*d.project);
        Renderer::ExportOptions o;
        o.encode.audioCodec = k.codec;
        o.encode.container = k.box;
        o.encode.audioBitrate = 448'000;
        const auto done = r.exportAudioOnly(*d.seq, path, o);
        if (!done) std::printf("  %s: %s\n", k.file, done.error().message.c_str());
        MCCHECK(done.ok());
        auto back = openMediaReader(path);
        MCCHECK(back.ok() && back.value()->info().channels == 6);
        if (!back) continue;
        const AudioBuffer got = back.value()->audio(Rational(0), kRate * 2, AudioFormat{kRate, 6}).value();
        for (int c = 0; c < 6; ++c) {
            const double own = pitchIn(got, c, c == 3 ? 60 : 400 + 300 * c), other = pitchIn(got, c, c == 0 ? 700 : 400);
            if (!(own > 0.2 && other < 0.02)) std::printf("  %s channel %d: %.3f and %.3f\n", k.file, c, own, other);
            MCCHECK(own > 0.2 && other < 0.02);
        }
        // In two, by choice.
        o.encode.audioChannels = 2;
        MCCHECK(r.exportAudioOnly(*d.seq, path, o).ok());
        auto two = openMediaReader(path);
        MCCHECK(two.ok() && two.value()->info().channels == 2);
        const AudioBuffer both = two.value()->audio(Rational(0), kRate * 2, AudioFormat{kRate, 2}).value();
        MCCHECK(std::fabs(pitchIn(both, 0, 400) - 0.3 * 9 / 19) < 0.02 && std::fabs(pitchIn(both, 0, 1000) - 0.3 * 6 / 19) < 0.02 && std::fabs(pitchIn(both, 0, 1600) - 0.3 * 4 / 19) < 0.02);
    }
    const auto maskOf = [](const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        std::array<unsigned char, 44> h{};
        in.read(reinterpret_cast<char*>(h.data()), 44);
        return unsigned(h[40]) | unsigned(h[41]) << 8 | unsigned(h[42]) << 16 | unsigned(h[43]) << 24;
    };
    const std::string wav = (fs::temp_directory_path() / "qd_multichannel" / "mask.wav").string();
    Renderer r(*d.project);
    Renderer::ExportOptions o;
    o.encode.audioCodec = "pcm_s16le";
    o.encode.container = "wav";
    MCCHECK(r.exportAudioOnly(*d.seq, wav, o).ok() && maskOf(wav) == 0x3F);
    // Numbered channels are written as so many, and no speaker is named for them; a coding that would name some gets two.
    const std::string four = soundFile("four.wav", 4, false);
    Desk n(4, true);
    n.track(four, TrackSound::Adaptive);
    Renderer rn(*n.project);
    MCCHECK(rn.exportAudioOnly(*n.seq, wav, o).ok() && maskOf(wav) == 0);
    MCCHECK(openMediaReader(wav).value()->info().channels == 4);
    const std::string m4a = (fs::temp_directory_path() / "qd_multichannel" / "four.m4a").string();
    o.encode.audioCodec = "aac", o.encode.container = "ipod";
    MCCHECK(rn.exportAudioOnly(*n.seq, m4a, o).ok() && openMediaReader(m4a).value()->info().channels == 2);
    MCCHECK(audio::foldShares(MixFormat::Multichannel, 4, 2, Mixdown::FrontRear).at(1, 3) == 1);
}

MCTEST(surround_reverb_answers_from_every_speaker) {
    auto fx = AudioEffectRegistry::instance().create("afx.surround_reverb");
    MCCHECK(fx != nullptr);
    if (!fx) return;
    const auto through = [&](const std::function<void(AudioEffect&)>& set, int channels = 6) {
        auto one = AudioEffectRegistry::instance().create("afx.surround_reverb");
        one->set("mix", 100);
        set(*one);
        AudioBuffer click(kRate, channels);
        for (int c = 0; c < std::min(2, channels); ++c) click.data()[c] = 0.5f;
        one->run(click, kRate, 0, Rational(0));
        return click;
    };
    const auto energy = [](const AudioBuffer& b, int c) {
        double sum = 0;
        for (std::size_t i = 0; i < b.frames(); ++i) sum += std::pow(double(b.data()[i * std::size_t(b.channels()) + std::size_t(c)]), 2);
        return sum;
    };
    const AudioBuffer all = through([](AudioEffect&) {});
    for (const int c : {0, 1, 2, 4, 5}) MCCHECK(energy(all, c) > 1e-4);
    MCCHECK(energy(all, 3) == 0);
    const AudioBuffer front = through([](AudioEffect& f) { f.set("frontBack", 100); });
    MCCHECK(energy(front, 4) == 0 && energy(front, 5) == 0 && energy(front, 0) > 1e-4);
    const AudioBuffer left = through([](AudioEffect& f) { f.set("leftRight", 100), f.set("centerWet", 0); });
    MCCHECK(energy(left, 1) == 0 && energy(left, 5) == 0 && energy(left, 2) == 0 && energy(left, 4) > 1e-4);
    const AudioBuffer narrow = through([](AudioEffect& f) { f.set("frontWidth", 0); });
    float most = 0;
    for (std::size_t i = 0; i < narrow.frames(); ++i) most = std::max(most, std::fabs(narrow.data()[i * 6] - narrow.data()[i * 6 + 1]));
    MCCHECK(most < 1e-6f);
    MCCHECK(energy(through([](AudioEffect&) {}, 2), 1) > 1e-4);
}

MCTEST(loudness_meter_changes_nothing_and_reads_by_the_standard) {
    // EBU Tech 3341, case 1: a tone of 1 kHz at -23 dBFS on both sides reads -23 LUFS.
    const std::size_t frames = std::size_t(kRate) * 5;
    AudioBuffer tone(frames, 2);
    const float level = std::pow(10.0f, -23.0f / 20);
    for (std::size_t i = 0; i < frames; ++i) tone.data()[i * 2] = tone.data()[i * 2 + 1] = level * float(std::sin(2 * 3.14159265358979 * 1000 * double(i) / kRate));
    std::vector<LoudnessReading> told;
    for (const std::size_t block : {std::size_t(1024), std::size_t(777), std::size_t(4800)}) {
        auto fx = AudioEffectRegistry::instance().create("afx.loudness_meter");
        MCCHECK(fx != nullptr);
        if (!fx) return;
        bool same = true;
        for (std::size_t at = 0; at < frames; at += block) {
            const std::size_t n = std::min(block, frames - at);
            AudioBuffer piece(n, 2);
            std::copy_n(tone.data() + at * 2, n * 2, piece.data());
            fx->run(piece, kRate, int64_t(at), Rational(int64_t(at), kRate));
            same = same && std::equal(piece.samples().begin(), piece.samples().end(), tone.data() + at * 2);
        }
        MCCHECK(same);
        MCCHECK(fx->loudnessAt(4.35).has_value());
        const auto r = fx->loudnessAt(4.35);  // read at the playhead, not at what is already mixed
        if (!r) return;
        MCCHECK(std::fabs(r->seconds - 4.3) < 1e-6 && std::fabs(r->integrated + 23) < 0.1 && std::fabs(r->momentary + 23) < 0.1 && std::fabs(r->shortTerm + 23) < 0.1 && std::fabs(r->truePeak + 23) < 0.2);
        told.push_back(*r);
        fx->startOver();
        MCCHECK(!fx->loudnessAt(4.3).has_value());
    }
    for (const auto& r : told) MCCHECK(r.integrated == told[0].integrated && r.shortTerm == told[0].shortTerm && r.truePeak == told[0].truePeak && r.range == told[0].range);
}

MCTEST(multichannel_through_the_door_of_the_programs) {
    qd_project* p = qd_project_new("channels");
    int n = 0;
    const qd_id s = qd_sequence_add_mixed(p, "S", 320, 180, 25, 1, "5.1", 0);
    MCCHECK(s != 0 && std::string(qd_sequence_mix(p, s, &n)) == "5.1" && n == 6);
    MCCHECK(qd_sequence_add_mixed(p, "S", 320, 180, 25, 1, "quad", 4) == 0 && qd_sequence_add_mixed(p, "S", 320, 180, 25, 1, "multichannel", 33) == 0);
    MCCHECK(std::string(qd_sequence_mix(p, qd_sequence_add(p, "T", 320, 180, 25, 1), &n)) == "stereo" && n == 2);
    const qd_id a = qd_track_add_sound(p, s, "standard"), b = qd_track_add_sound(p, s, "5.1");
    MCCHECK(a && b && !qd_track_add_sound(p, s, "stereo"));
    const auto strip = [&](qd_id seq, qd_id id, double t) {
        const Json all = Json::parse(qd_mixer_json(p, seq, t)).value();
        for (const Json& one : all.asArray())
            if (one.at("id").asU64(0) == id) return one;
        return Json();
    };
    MCCHECK(strip(s, a, 0).at("panner").asString() == "surround" && strip(s, b, 0).at("panner").asString() == "none" && strip(s, b, 0).at("channels").asInt() == 6);
    MCCHECK(qd_track_set_level(p, s, a, "depth", -0.5) == 1 && qd_track_set_level(p, s, a, "center", 7) == 1 && qd_track_set_level(p, s, a, "height", 0) == 0);
    MCCHECK(strip(s, a, 0).at("depth").asNumber() == -0.5 && strip(s, a, 0).at("center").asNumber() == 1);
    const double ramp[] = {0, -1, 1, 0, 2, 1};
    MCCHECK(qd_track_write_levels(p, s, a, "depth", 0, 2, ramp, 3) == 1 && strip(s, a, 1).at("depthAnimated").asBool() && std::fabs(strip(s, a, 0.5).at("depth").asNumber() + 0.5) < 0.01);
    MCCHECK(qd_track_hold_level(p, s, a, "lfe", -6, 1) == 1 && strip(s, a, 0).at("lfe").asNumber() == -6 && qd_track_hold_level(p, s, a, "lfe", 0, 0) == 1 && strip(s, a, 0).at("lfe").asNumber() == -96);
    const unsigned routes[] = {4, 8};
    MCCHECK(qd_track_set_routes(p, s, a, routes, 2) == 0);  // only a multichannel mix has them
    const qd_id m = qd_sequence_add_mixed(p, "M", 320, 180, 25, 1, "multichannel", 6), t = qd_track_add_sound(p, m, "mono");
    MCCHECK(std::string(qd_sequence_mix(p, m, &n)) == "multichannel" && n == 6);
    MCCHECK(strip(m, t, 0).at("routes").asArray()[1].asNumber() == 2 && qd_track_set_routes(p, m, t, routes, 2) == 1 && strip(m, t, 0).at("routes").asArray()[1].asNumber() == 8);
    MCCHECK(qd_undo(p) && strip(m, t, 0).at("routes").asArray()[1].asNumber() == 2);
    const int was = qd_mixdown();
    MCCHECK(qd_mixdown_set(3) == 1 && qd_mixdown() == 3 && qd_mixdown_set(4) == 0 && qd_mixdown_set(was) == 1);
    qd_project_free(p);
}

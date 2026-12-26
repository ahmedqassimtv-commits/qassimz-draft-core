// Music made longer and shorter: the beats that are found, the cuts between beats that are alike, and the clip that plays it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <random>
#include <string>

#include "qassimz/draft.h"
#include "qd/audio/Remix.h"
#include "qd/core/Json.h"
#include "qd/media/Media.h"
#include "qd/timeline/Timeline.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define RTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define RCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)
using namespace qd;
namespace fs = std::filesystem;

namespace {
constexpr double kBeat = 0.6;  // a hundred a minute

// A short song: a beginning, a verse and a chorus twice, an end. Four beats to a chord, a drum on every beat.
std::vector<float> song(int rate) {
    constexpr int A = 45, F = 41, C = 48, G = 43, D = 38, E = 40;
    const std::vector<int> chords = {A, A, A, F, C, G, F, G, A, E, A, F, C, G, F, G, A, E, A, A};
    std::vector<float> out(std::size_t(chords.size() * 4 * kBeat * rate), 0.f);
    std::mt19937 any(7);
    std::uniform_real_distribution<float> noise(-1, 1);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t = double(i) / rate;
        const std::size_t beat = std::size_t(t / kBeat), bar = std::min(chords.size() - 1, beat / 4);
        const double in = t - double(beat) * kBeat, held = t - double(bar) * 4 * kBeat;
        const bool minor = chords[bar] == A || chords[bar] == D || chords[bar] == E;
        double v = 0;
        for (const int up : {12, minor ? 15 : 16, 19, 24}) v += std::sin(2 * 3.14159265358979 * 440 * std::pow(2.0, (chords[bar] + up - 69) / 12.0) * t);
        v *= 0.07 * std::min(1.0, held * 40) * std::exp(-held * 0.4);
        v += (beat % 4 ? 0.25 : 0.5) * std::exp(-in * 40) * double(noise(any));
        out[i] = float(v);
    }
    return out;
}

// Harder music: any number of beats to a bar, phrases of odd lengths, a beat that swings or drifts, a melody that never comes
// back the same, with or without drums, and a hole in the middle.
struct Tune {
    const char* name;
    int bar = 4;
    double perMinute = 100, swing = 0.5, drift = 0;
    bool drums = true;
    double hole = 0;
    int rate = 22050;
    std::vector<double> at;  // the beats, seconds
    std::vector<float> sound;

    void play() {
        constexpr int A = 45, F = 41, C = 48, G = 43, D = 38, E = 40;
        const std::vector<int> chords = {A, D, E, A, F, C, G, E, F, G, A, A, F, C, G, E, F, G, A, D, A, E, A, F, C, G, E, F, G, A, F, G, A};
        const int n = int(chords.size()) * bar;
        const double beat = 60 / perMinute;
        double t = 0.1;
        for (int b = 0; b <= n; ++b) {
            at.push_back(t);
            t += beat * (1 + drift * std::sin(9.4 * b / n)) + (hole > 0 && b == n / 2 - 1 ? hole : 0);
        }
        sound.assign(std::size_t((at.back() + 0.3) * rate), 0.f);
        std::minstd_rand any(7);
        const auto roll = [&any] { return double(any() - 1) / double(std::minstd_rand::max()) * 2 - 1; };
        const auto add = [&](double when, double seconds, const std::function<double(double)>& wave) {
            for (std::size_t i = 0, first = std::size_t(when * rate); i < std::size_t(seconds * rate) && first + i < sound.size(); ++i) sound[first + i] += float(wave(double(i) / rate));
        };
        const auto pitch = [](double note) { return 2 * 3.14159265358979 * 440 * std::pow(2.0, (note - 69) / 12); };
        for (int b = 0; b < n; ++b) {
            const int chord = chords[std::size_t(b / bar)], third = chord == A || chord == D || chord == E ? 15 : 16;
            const double when = at[std::size_t(b)];
            if (b % bar == 0)
                for (const int up : {12, third, 19, 24})
                    add(when, bar * beat, [&, w = pitch(chord + up)](double q) { return 0.05 * std::min({1.0, q * 40, std::max(0.0, bar * beat - q) * 30}) * std::exp(-q * 0.4) * std::sin(w * q); });
            constexpr int kScale[] = {0, 2, 3, 5, 7, 8, 10};
            const double loud = 0.06 + 0.04 * roll();
            add(when, 0.4, [&, w = pitch(81 + kScale[int((roll() + 1) * 3.49)])](double q) { return loud * std::min(1.0, q * 100) * std::exp(-q * 5) * std::sin(w * q); });
            if (!drums) {
                add(when, 0.5, [&, w = pitch(chord + 24 + b % bar * 3)](double q) { return 0.12 * std::min(1.0, q * 200) * std::exp(-q * 6) * std::sin(w * q); });
                continue;
            }
            if (b % bar == 0) add(when, 0.15, [](double q) { return 0.7 * std::exp(-q * 25) * std::sin(377 * q); });
            else add(when, 0.1, [&](double q) { return 0.35 * std::exp(-q * 35) * roll(); });
            add(when + beat * swing, 0.06, [&](double q) { return 0.12 * std::exp(-q * 80) * roll(); });
        }
    }
    double beatAt(double t) const {
        const auto next = std::upper_bound(at.begin(), at.end(), t);
        if (next == at.begin()) return 0;
        if (next == at.end()) return double(at.size() - 1);
        return double(next - at.begin() - 1) + (t - *(next - 1)) / (*next - *(next - 1));
    }
};
}  // namespace

RTEST(a_remix_keeps_the_bar_of_harder_music) {
    for (Tune tune : {Tune{"swing", 4, 132, 0.667}, Tune{"drift", 4, 96, 0.5, 0.06}, Tune{"waltz", 3, 140}, Tune{"slow waltz", 3, 84}, Tune{"five", 5, 120}, Tune{"no drums", 4, 96, 0.5, 0, false},
                      Tune{"waltz without drums", 3, 120, 0.5, 0, false}, Tune{"silence", 4, 110, 0.5, 0, true, 5}}) {
        tune.play();
        const auto found = audio::beatsOf(tune.sound);
        RCHECK(found.ok());
        if (!found) continue;
        const audio::Beats& b = found.value();
        int on = 0;
        for (const double t : b.at) on += std::fabs(tune.beatAt(t) - std::round(tune.beatAt(t))) < 0.12;
        RCHECK(on >= int(b.at.size()) * 9 / 10);
        RCHECK(b.bar % tune.bar == 0 && b.place.size() == b.at.size());
        int joints = 0, right = 0;
        for (const double times : {0.4, 0.7, 1.5, 2.4})
            for (const float many : {0.f, 1.f}) {
                const auto made = audio::remix(b, {b.seconds * times, many, 0.5f});
                RCHECK(made.ok() && std::fabs(made.value().seconds - b.seconds * times) < 5.5);
                if (!made) continue;
                const auto& p = made.value().pieces;
                for (std::size_t i = 1; i < p.size(); ++i, ++joints) {
                    const double beats = tune.beatAt(p[i].from) - tune.beatAt(p[i - 1].from + p[i].at - p[i - 1].at);
                    right += std::fabs(beats - std::round(beats)) < 0.12 && int(std::lround(beats)) % tune.bar == 0;
                }
            }
        if (right != joints) std::printf("  %s: bar %d, %d of %d joints at the same place\n", tune.name, b.bar, right, joints);
        RCHECK(joints >= 8 && right == joints);
    }
}

RTEST(a_remix_cuts_on_the_beat_and_keeps_both_ends) {
    const auto found = audio::beatsOf(song(22050));
    RCHECK(found.ok());
    if (!found) return;
    const audio::Beats& b = found.value();
    RCHECK(b.at.size() >= 76 && b.at.size() <= 82);
    int even = 0;
    for (std::size_t i = 1; i < b.at.size(); ++i) even += std::fabs(b.at[i] - b.at[i - 1] - kBeat) < 0.03;
    RCHECK(even >= int(b.at.size()) - 3);
    for (const double wanted : {20.0, 31.0, 48.0, 75.0, 130.0}) {
        for (const float many : {0.f, 1.f}) {
            const auto made = audio::remix(b, {wanted, many, 0.5f});
            RCHECK(made.ok());
            if (!made) continue;
            const auto& p = made.value().pieces;
            if (std::fabs(made.value().seconds - wanted) > 5) std::printf("  %g became %g in %d\n", wanted, made.value().seconds, int(p.size()));
            RCHECK(std::fabs(made.value().seconds - wanted) <= 5);
            RCHECK(p.front().at == 0 && p.front().from == 0 && std::fabs(p.back().from + made.value().seconds - p.back().at - b.seconds) < 1e-6);
            RCHECK(wanted == 48.0 ? many > 0 || p.size() == 1 : p.size() > 1);
            for (std::size_t i = 1; i < p.size(); ++i) {
                RCHECK(p[i].at - p[i - 1].at > 3.5 * kBeat);
                // What comes next is as far from the beat as what would have come.
                const double leaves = p[i - 1].from + p[i].at - p[i - 1].at, beats = (p[i].from - leaves) / kBeat;
                RCHECK(std::fabs(beats - std::round(beats)) < 0.06);
                RCHECK(int(std::lround(beats)) % 4 == 0);  // and at the same place of its bar
            }
        }
    }
    RCHECK(!audio::remix(b, {0.5, 0.5f, 0.5f}).ok());
    RCHECK(!audio::beatsOf(std::vector<float>(22050, 0.f)).ok());
}

RTEST(a_remix_is_the_same_in_any_pieces) {
    const auto read = [](int64_t first, std::size_t n) -> Result<AudioBuffer> {
        AudioBuffer a(n, 2);
        for (std::size_t i = 0; i < n; ++i) a.data()[i * 2] = float(std::sin(double(first + int64_t(i)) * 0.01)), a.data()[i * 2 + 1] = 1;
        return a;
    };
    const std::vector<audio::RemixPiece> pieces = {{0, 0}, {0.5, 1.25}, {1.0, 0.25}};
    const auto whole = audio::readRemixed(pieces, 0, 72000, 48000, 2, read);
    RCHECK(whole.ok());
    float most = 0, level = 0;
    for (int at = 0; at < 72000; at += 700) {
        const std::size_t n = std::size_t(std::min(700, 72000 - at));
        const auto part = audio::readRemixed(pieces, at, n, 48000, 2, read);
        for (std::size_t i = 0; i < n * 2; ++i) most = std::max(most, std::fabs(part.value().data()[i] - whole.value().data()[std::size_t(at) * 2 + i]));
        for (std::size_t i = 0; i < n; ++i) level = std::max(level, std::fabs(part.value().data()[i * 2 + 1] - 1));
    }
    RCHECK(most < 1e-6f && level < 1e-5f);  // no joint is louder or quieter than what lies about it
    RCHECK(std::fabs(whole.value().data()[36000 * 2] - std::sin((36000 + 36000) * 0.01)) < 1e-3);
}

// As music comes: 44.1 kHz, two channels that are not the same, through the program's own door and out of the mix again.
RTEST(a_stereo_waltz_at_44100_is_remixed_whole) {
    if (!mediaBackendAvailable()) return;
    Tune tune{"waltz", 3, 126};
    tune.rate = 44100;
    tune.play();
    const std::string file = (fs::temp_directory_path() / "qd_remix_waltz.wav").string();
    {
        EncodeSettings es;
        es.audioOnly = true;
        es.audioCodec = "pcm_s16le";
        es.audioFormat = AudioFormat{44100, 2};
        auto w = createMediaWriter(file, es);
        RCHECK(w.ok());
        if (!w) return;
        AudioBuffer a(tune.sound.size(), 2);
        for (std::size_t i = 0; i < tune.sound.size(); ++i) a.data()[i * 2] = tune.sound[i], a.data()[i * 2 + 1] = i >= 200 ? 0.6f * tune.sound[i - 200] : 0.f;
        RCHECK(w.value()->writeAudio(a).ok() && w.value()->finish().ok());
    }
    qd_project* p = qd_project_new("waltz");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), track = qd_track_add(p, seq, 1);
    const qd_id clip = qd_clip_add_media(p, seq, track, file.c_str(), 0, 0, 0);
    RCHECK(clip != 0 && qd_remix_listen(p, seq, clip, 1, nullptr, nullptr) == 0 && qd_clip_remix(p, seq, clip, 25, 0.5, 0.5) == 1);
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0}}";
    const Json c = Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result");
    const auto& pieces = c.at("remix").at("pieces").asArray();
    RCHECK(pieces.size() > 1 && std::fabs(c.at("duration").asNumber() - 25) < 5);
    qd_project_free(p);
}

RTEST(a_clip_of_music_is_remixed_and_given_back) {
    if (!mediaBackendAvailable()) return;
    const std::string file = (fs::temp_directory_path() / "qd_remix_song.wav").string();
    {
        EncodeSettings es;
        es.audioOnly = true;
        es.audioCodec = "pcm_s16le";
        es.audioFormat = AudioFormat{44100, 1};
        auto w = createMediaWriter(file, es);
        RCHECK(w.ok());
        if (!w) return;
        const auto s = song(44100);
        AudioBuffer a(s.size(), 1);
        std::copy(s.begin(), s.end(), a.data());
        RCHECK(w.value()->writeAudio(a).ok() && w.value()->finish().ok());
    }
    qd_project* p = qd_project_new("remix");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), track = qd_track_add(p, seq, 1);
    const qd_id clip = qd_clip_add_media(p, seq, track, file.c_str(), 2, 0, 48);
    RCHECK(clip != 0);
    const auto now = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0}}";
        return Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result");
    };
    RCHECK(qd_remix_listen(p, seq, clip, 1, nullptr, nullptr) == 0);
    RCHECK(qd_remix_listen(p, seq, clip, 0, [](double, void*) { return 0; }, nullptr) == 0);  // stopped
    RCHECK(qd_clip_remix(p, seq, clip, 30, 0.5, 0.5) == 1);
    Json c = now();
    const double length = c.at("duration").asNumber();
    RCHECK(std::fabs(length - 30) < 5 && c.at("start").asNumber() == 2 && c.at("remix").at("pieces").size() > 1);
    RCHECK(qd_clip_remix(p, seq, clip, 90, 0.5, 0.5) == 1);  // from the music as it was, not from the remix
    RCHECK(std::fabs(now().at("duration").asNumber() - 90) < 5);
    RCHECK(qd_clip_trim(p, seq, clip, 5, 40) == 1);  // longer than the file is, and still inside the new sound
    RCHECK(qd_clip_trim(p, seq, clip, 5, 200) == 0);
    const std::string path = (fs::temp_directory_path() / "qd_remix.fdproj").string();
    RCHECK(qd_project_save(p, path.c_str(), 0, 0) == 1);
    qd_project* again = qd_project_open(path.c_str());
    RCHECK(again != nullptr);
    if (again) qd_project_free(again);
    RCHECK(qd_clip_remix_revert(p, seq, clip) == 1);
    c = now();
    RCHECK(!c.at("remix").isObject() && std::fabs(c.at("duration").asNumber() - 48) < 1e-6 && c.at("sourceIn").asNumber() == 0);
    qd_undo(p);
    RCHECK(now().at("remix").isObject());
    qd_project_free(p);
}

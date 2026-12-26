// Music made longer and shorter: the beats that are found, the cuts between beats that are alike, and the clip that plays it.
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
}  // namespace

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

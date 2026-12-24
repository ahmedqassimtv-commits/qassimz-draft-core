// Sound and picture that do not start together in the file (tests/media/sync): the sound has to come out where it was
// against the picture. Each stream used to be timed from its own first packet, which moved the sound by the difference.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "qd/media/Media.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define YTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define YCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

#if defined(QD_HAS_FFMPEG)
namespace {

constexpr AudioFormat kFormat{48000, 2};

std::string sample(const std::string& name) { return (fs::path(__FILE__).parent_path() / "media" / "sync" / name).string(); }

// The left channel of [0, 1.5 s), read in blocks of `block` frames the way playback does.
std::vector<float> listen(MediaReader& reader, size_t block) {
    std::vector<float> out;
    constexpr size_t kTotal = 72000;
    for (size_t at = 0; at < kTotal; at += block) {
        auto a = reader.audio(Rational(int64_t(at), kFormat.sampleRate), block, kFormat);
        if (!MUST(a)) return out;
        for (size_t i = 0; i < block; ++i) out.push_back(a.value().data()[i * 2]);
    }
    return out;
}

double toneStart(const std::vector<float>& sound) {
    for (size_t i = 0; i < sound.size(); ++i)
        if (std::fabs(sound[i]) > 0.2f) return double(i) / kFormat.sampleRate;
    return -1;
}

void checkTone(const std::string& name, double at) {
    auto reader = openMediaReader(sample(name));
    if (!MUST(reader)) return;
    const auto sound = listen(*reader.value(), 4800);
    const double heard = toneStart(sound);
    std::printf("  %s: the tone is heard at %.3f s\n", name.c_str(), heard);
    YCHECK(std::fabs(heard - at) < 0.045);  // a frame of picture at 25 fps, and the codec's soft onset

    // The same sound whatever the size of the blocks, and after a jump into the middle.
    auto other = openMediaReader(sample(name));
    if (!MUST(other)) return;
    YCHECK(listen(*other.value(), 1600) == sound);
    auto jump = other.value()->audio(Rational(1), 4800, kFormat);
    if (!MUST(jump)) return;
    // Matroska rounds its time stamps to a millisecond, so after a jump the same sound may sit half of one away.
    double nearest = 1;
    for (int shift = -24; shift <= 24; ++shift) {
        double apart = 0;
        for (size_t i = 100; i < 4700; ++i)
            apart = std::max(apart, std::fabs(double(jump.value().data()[i * 2]) - double(sound[size_t(int(48000 + i) + shift)])));
        nearest = std::min(nearest, apart);
    }
    YCHECK(nearest < 0.02);
}

} // namespace

YTEST(sound_that_starts_after_the_picture_stays_in_step) {
    checkTone("sound-late.mkv", 0.7);
    checkTone("sound-late.ts", 0.7);
}

YTEST(sound_that_starts_before_the_picture_stays_in_step) {
    checkTone("sound-early.mkv", 0.3);
    checkTone("sound-early.ts", 0.3);
}
#endif

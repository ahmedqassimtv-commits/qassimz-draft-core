// Audio reader: what a time range decodes to must not depend on what was read before (seek history),
// or playback, scrubbing and export would disagree.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ATEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ACHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
std::string chirpFile() {
    auto dir = fs::temp_directory_path() / "qd_audio_reader";
    fs::create_directories(dir);
    const std::string path = (dir / "chirp.mp4").string();
    if (fs::exists(path)) return path;
    EncodeSettings es;
    es.width = 64;
    es.height = 36;
    es.frameRate = FrameRate{Rational(25)};
    es.audioFormat = AudioFormat{48000, 2};
    auto w = createMediaWriter(path, es);
    if (!w) return "";
    for (int f = 0; f < 75; ++f) {
        MUST(w.value()->writeVideo(ops::solid(64, 36, Color(0, 0, 0, 1))));
        AudioBuffer a(1920, 2);
        for (size_t i = 0; i < 1920; ++i) {
            const double t = double(f * 1920 + int(i)) / 48000;
            a.data()[i * 2] = a.data()[i * 2 + 1] = float(0.5 * std::sin(2 * 3.14159265 * (200 + 300 * t) * t));
        }
        MUST(w.value()->writeAudio(a));
    }
    MUST(w.value()->finish());
    return path;
}
float maxDiff(const AudioBuffer& a, const AudioBuffer& b, size_t offsetB = 0) {
    float m = 0;
    for (size_t i = 0; i < a.samples().size(); ++i) m = std::max(m, std::fabs(a.samples()[i] - b.samples()[i + offsetB]));
    return m;
}
} // namespace

ATEST(audio_reads_do_not_depend_on_seek_history) {
    if (!mediaBackendAvailable()) return;
    const std::string path = chirpFile();
    ACHECK(!path.empty());
    if (path.empty()) return;
    const AudioFormat fmt{48000, 2};
    auto r = openMediaReader(path);
    ACHECK(r.ok());
    if (!r) return;
    auto& m = *r.value();
    auto first = m.audio(Rational(0), 24000, fmt);       // fresh decoder
    auto later = m.audio(Rational(2), 24000, fmt);       // jump ahead
    auto again = m.audio(Rational(0), 24000, fmt);       // back to the start
    auto mid1 = m.audio(Rational(3, 2), 24000, fmt);     // a seek into the middle...
    auto mid2 = m.audio(Rational(1, 3), 4800, fmt);
    auto mid3 = m.audio(Rational(3, 2), 24000, fmt);     // ...repeated after other reads
    ACHECK(mid1.ok() && mid3.ok() && maxDiff(mid1.value(), mid3.value()) == 0.0f);
    ACHECK(first.ok() && later.ok() && again.ok());
    ACHECK(maxDiff(first.value(), again.value()) == 0.0f); // the start re-reads bit-exact
    ACHECK(first.value().peak() > 0.3f);

    // A range read after a seek equals the same range from one continuous read.
    auto whole = m.audio(Rational(0), 96000, fmt);        // 0 .. 2 s continuous
    auto seeked = m.audio(Rational(1), 24000, fmt);       // 1 .. 1.5 s after a backwards jump
    ACHECK(whole.ok() && seeked.ok());
    const float d = maxDiff(seeked.value(), whole.value(), 48000 * 2);
    if (d >= 1e-4f) std::printf("  seek vs continuous: %g\n", double(d));
    ACHECK(d < 1e-4f);

    // A second reader (an export opens its own) agrees with the first.
    auto r2 = openMediaReader(path);
    auto other = r2.ok() ? r2.value()->audio(Rational(0), 24000, fmt) : Result<AudioBuffer>(makeError("x"));
    ACHECK(other.ok() && maxDiff(first.value(), other.value()) == 0.0f);
}

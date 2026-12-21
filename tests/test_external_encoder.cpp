// The separate GPL encoder process, from the engine's side.
//
// What is proven here: the engine finds the program, asks it what it can encode, sends it a header and exactly the
// frames it says it will send, and writes the final container with the picture the program produced and the sound
// the engine encoded itself. The program used in these tests is a stand-in (tests/tools/stand_in_encoder.cpp) that
// speaks the same protocol, because CI has no GPL FFmpeg to build the real one with; the real program's own encoding
// is proven by .github/workflows/encoder-gpl.yml. When the stand-in is not built (a Windows job, which has no GPL
// encoders), the tests that need it say so and pass - the ones that check the refusal path still run.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "qd/media/ExportFormats.h"
#include "qd/media/ExternalEncoder.h"
#include "qd/media/Media.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define EXT_TEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define EXT_CHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    const fs::path d = fs::temp_directory_path() / "qd_external_encoder";
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

// The stand-in the build produced, or "" when this build has none (no FFmpeg, or no development GPL encoders).
std::string standIn() {
#ifdef QD_STAND_IN_ENCODER
    const std::string path = QD_STAND_IN_ENCODER;
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) return path;
#endif
    return {};
}

// Under ThreadSanitizer the process is not started. The stand-in encodes with libx265 for the H.265 half, and
// x265's own worker pool reports a race through ThreadSanitizer's memset interceptor that no suppression can catch
// (run 50495434076). The same rows are proven on Linux, ASAN and Windows; here they are skipped with a line saying
// why rather than taking the whole run down.
bool processTestsAllowed() {
#if defined(__SANITIZE_THREAD__)
    return false;
#else
    return true;
#endif
}

// Every test leaves the cache as it found it: the export list is a static, and a path left behind would change what
// another test sees.
struct ScopedEncoderPath {
    explicit ScopedEncoderPath(std::string path) { setExternalEncoderPathForTests(std::move(path)); }
    ~ScopedEncoderPath() { setExternalEncoderPathForTests({}); }
};

Image ramp(int w, int h, int seed = 0) {
    Image img(w, h);
    for (int y = 0; y < h; ++y) {
        float* row = img.row(y);
        for (int x = 0; x < w; ++x) {
            const float u = float(x) / float(w - 1);
            const float v = float(y) / float(h - 1);
            row[x * 4 + 0] = 0.05f + 0.9f * u;
            row[x * 4 + 1] = 0.10f + 0.75f * v;
            row[x * 4 + 2] = 0.35f * (1.0f - u) + 0.05f * float(seed);
            row[x * 4 + 3] = 1.0f;
        }
    }
    return img;
}

AudioBuffer tone(size_t frames, int channels = 2) {
    AudioBuffer a(frames, channels);
    for (size_t i = 0; i < frames; ++i) {
        const double t = double(i) / 48000.0;
        const float v = float(0.4 * std::sin(2 * 3.14159265358979 * 440.0 * t));
        for (int c = 0; c < channels; ++c) a.data()[i * size_t(channels) + size_t(c)] = v;
    }
    return a;
}

EncodeSettings settingsFor(const std::string& codec, const std::string& container, int crf, bool withAudio) {
    EncodeSettings s;
    s.videoCodec = codec;
    s.container = container;
    s.width = 320;
    s.height = 180;
    s.frameRate = FrameRate{Rational(25)};
    s.crf = crf;
    s.hardware = HardwareMode::Off;
    s.allowGpl = false;          // the process is not a GPL link: this stays false on an LGPL build
    s.useExternalEncoder = true;
    s.withAudio = withAudio;
    s.audioCodec = "aac";
    s.audioFormat = AudioFormat{48000, 2};
    return s;
}

} // namespace

EXT_TEST(external_encoder_a_missing_program_is_a_sentence_not_a_crash) {
    ScopedEncoderPath none((dir() / "no-such-encoder-program").string());
    const ExternalEncoderProbe p = probeExternalEncoder();
    EXT_CHECK(!p.found);
    EXT_CHECK(!p.canEncode("h264") && !p.canEncode("hevc"));
    EXT_CHECK(!p.error.empty());
    EXT_CHECK(p.error.find("no-such-encoder-program") != std::string::npos);
}

EXT_TEST(external_encoder_says_which_codings_it_can_write) {
    const std::string exe = standIn();
    if (exe.empty()) {
        std::printf("  external encoder: NOT PROVEN here: no stand-in encoder in this build (the FFmpeg here has no x264/x265)\n");
        return;
    }
    ScopedEncoderPath stand(exe);
    const ExternalEncoderProbe p = probeExternalEncoder();
    EXT_CHECK(p.found);
    EXT_CHECK(p.version == 1);
    EXT_CHECK(p.path == exe);
    EXT_CHECK(p.error.empty());
    EXT_CHECK(p.canEncode("h264"));
    EXT_CHECK(!p.canEncode("av1"));  // the process speaks two codings and no others
    std::printf("  external encoder: h264=%d hevc=%d\n", int(p.h264), int(p.hevc));
}

EXT_TEST(external_encoder_writes_a_picture_a_reader_opens) {
    if (!processTestsAllowed()) {
        std::printf("  external encoder: not started under ThreadSanitizer (x265's own thread pool), skipped\n");
        return;
    }
    const std::string exe = standIn();
    if (exe.empty()) {
        std::printf("  external encoder: NOT PROVEN here: no stand-in encoder in this build (the FFmpeg here has no x264/x265)\n");
        return;
    }
    ScopedEncoderPath stand(exe);
    const std::string path = (dir() / "through-process.mp4").string();
    std::error_code ec;
    fs::remove(path, ec);
    Error err;
    auto w = createMediaWriter(path, settingsFor("h264", "mp4", 20, false));
    if (!w) {
        std::printf("  external encoder: %s\n", err.message.c_str());
        EXT_CHECK(false);
        return;
    }
    for (int i = 0; i < 25; ++i) MUST(w.value()->writeVideo(ramp(320, 180, i)));
    MUST(w.value()->finish());
    EXT_CHECK(w.value()->encoderName() == "draft-gpl-encoder");
    EXT_CHECK(fs::file_size(path, ec) > 1000);

    auto reader = openMediaReader(path);
    EXT_CHECK(reader.ok());
    if (!reader) return;
    const MediaInfo& info = reader.value()->info();
    EXT_CHECK(info.hasVideo);
    EXT_CHECK(info.width == 320 && info.height == 180);
    const std::string codec = info.videoCodec.substr(0, info.videoCodec.find(" ("));
    EXT_CHECK(codec == "h264");
    auto frame = reader.value()->videoFrame(Rational(0));
    EXT_CHECK(frame.ok());
}

EXT_TEST(external_encoder_quality_changes_the_file) {
    if (!processTestsAllowed()) {
        std::printf("  external encoder: not started under ThreadSanitizer (x265's own thread pool), skipped\n");
        return;
    }
    const std::string exe = standIn();
    if (exe.empty()) {
        std::printf("  external encoder: NOT PROVEN here: no stand-in encoder in this build (the FFmpeg here has no x264/x265)\n");
        return;
    }
    ScopedEncoderPath stand(exe);
    auto sizeAt = [&](int crf) -> long long {
        const std::string path = (dir() / ("quality-" + std::to_string(crf) + ".mkv")).string();
        std::error_code ec;
        fs::remove(path, ec);
        auto w = createMediaWriter(path, settingsFor("h264", "matroska", crf, false));
        if (!w) return -1;
        for (int i = 0; i < 25; ++i) MUST(w.value()->writeVideo(ramp(320, 180, i)));
        MUST(w.value()->finish());
        return static_cast<long long>(fs::file_size(path, ec));
    };
    const long long high = sizeAt(16);
    const long long low = sizeAt(26);
    std::printf("  external encoder: CRF 16 writes %lld bytes, CRF 26 writes %lld\n", high, low);
    EXT_CHECK(high > 0 && low > 0);
    EXT_CHECK(high > low);  // the whole reason the process exists: this setting reaches x264
}

EXT_TEST(external_encoder_keeps_the_sound_the_process_does_not_write) {
    if (!processTestsAllowed()) {
        std::printf("  external encoder: not started under ThreadSanitizer (x265's own thread pool), skipped\n");
        return;
    }
    const std::string exe = standIn();
    if (exe.empty()) {
        std::printf("  external encoder: NOT PROVEN here: no stand-in encoder in this build (the FFmpeg here has no x264/x265)\n");
        return;
    }
    ScopedEncoderPath stand(exe);
    const std::string path = (dir() / "with-sound.mp4").string();
    std::error_code ec;
    fs::remove(path, ec);
    auto w = createMediaWriter(path, settingsFor("h264", "mp4", 20, true));
    EXT_CHECK(w.ok());
    if (!w) return;
    for (int i = 0; i < 25; ++i) MUST(w.value()->writeVideo(ramp(320, 180, i)));
    MUST(w.value()->writeAudio(tone(48000)));
    MUST(w.value()->finish());
    auto reader = openMediaReader(path);
    EXT_CHECK(reader.ok());
    if (!reader) return;
    const MediaInfo& info = reader.value()->info();
    EXT_CHECK(info.hasVideo);
    EXT_CHECK(info.hasAudio);  // the picture came from the process; the sound is the engine's own
    auto frame = reader.value()->videoFrame(Rational(0));
    EXT_CHECK(frame.ok());
}

EXT_TEST(external_encoder_a_missing_program_is_an_error_not_a_different_encoder) {
    ScopedEncoderPath none((dir() / "no-such-encoder-program").string());
    const std::string path = (dir() / "never-written.mp4").string();
    std::error_code ec;
    fs::remove(path, ec);
    auto w = createMediaWriter(path, settingsFor("h264", "mp4", 20, false));
    EXT_CHECK(!w.ok());                              // asked for the process, did not get it
    if (!w) EXT_CHECK(!w.error().message.empty());   // and says why, in a sentence
    EXT_CHECK(!fs::exists(path));                    // and nothing was written under the same name
}

EXT_TEST(external_encoder_the_row_says_who_writes_it) {
    // Without the process: the H.264 row is the LGPL build's OpenH264 row, with no quality control and a reason;
    // the H.265 rows are unavailable and say the software encoder is a separate program that is not here.
    {
        ScopedEncoderPath none((dir() / "no-such-encoder-program").string());
        // What holds on every build: no row claims the process when it is not here, and every row's quality flag
        // matches its reason (a row with no quality setting always says why). What the row offers instead depends
        // on the build - a development build links x264/x265 and offers them, an LGPL build offers OpenH264 for
        // H.264 with no quality setting and no software H.265 at all - so the rest is asserted where it applies.
        for (const ExportFormat& f : videoExportFormats()) {
            EXT_CHECK(!f.externalEncoder);
            EXT_CHECK(f.qualityControl == f.qualityReason.empty());
            // Where the reason blames the GPL software encoder, it must name the separate program the encoder
            // lives in - that is the sentence a person reads instead of a menu entry that fails. A row that is
            // unavailable because a hardware encoder did not open says that instead, and is left alone.
            if (!f.available && f.codec == "hevc" && f.reason.find("is GPL") != std::string::npos)
                EXT_CHECK(f.reason.find("separate encoder program") != std::string::npos);
        }
        const ExportFormat* h264 = findExportFormat("h264-mp4");
        EXT_CHECK(h264 != nullptr);
        if (h264) EXT_CHECK(h264->available);  // one H.264 row must always be writable, process or not
    }
    // With it: the same rows are written by the process, and the quality control is real.
    if (!processTestsAllowed()) {
        std::printf("  external encoder: the matrix half is not checked under ThreadSanitizer, skipped\n");
        return;
    }
    const std::string exe = standIn();
    if (exe.empty()) {
        std::printf("  external encoder: NOT PROVEN here: no stand-in encoder in this build, so the matrix half did not run\n");
        return;
    }
    ScopedEncoderPath stand(exe);
    const ExportFormat* h264 = findExportFormat("h264-mp4");
    EXT_CHECK(h264 && h264->externalEncoder && h264->available && h264->qualityControl);
    if (h264) EXT_CHECK(h264->qualityReason.empty());
    const ExportFormat* hevc = findExportFormat("hevc-mp4");
    EXT_CHECK(hevc && hevc->available && hevc->externalEncoder && hevc->qualityControl);
}

// The installed layout, both halves on one head: the program sits beside the executable, the engine finds it there
// with no environment variable set, and an H.264 export gets a quality setting that changes the file and keeps its
// sound; remove the program and the rows grey with their reason and an export that asks for the process writes
// nothing. This is the half a release depends on, and the half a missing file would break.
EXT_TEST(external_encoder_is_found_beside_the_program) {
    if (!processTestsAllowed()) {
        std::printf("  external encoder: not started under ThreadSanitizer (x265's own thread pool), skipped\n");
        return;
    }
    const std::string exe = standIn();
    if (exe.empty()) {
        std::printf("  external encoder: NOT PROVEN here: no stand-in encoder in this build (the FFmpeg here has no x264/x265)\n");
        return;
    }
#ifdef _WIN32
    const char* kName = "draft-gpl-encoder.exe";
#else
    const char* kName = "draft-gpl-encoder";
#endif
    // The directory the running test binary is in - the same place the engine looks first.
    std::error_code ec;
#ifdef _WIN32
    char self[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    const fs::path beside = fs::path(self).parent_path() / kName;
#else
    const fs::path beside = fs::read_symlink("/proc/self/exe", ec).parent_path() / kName;
#endif
    struct Removed {
        fs::path path;
        ~Removed() { std::error_code e; fs::remove(path, e); }
    } cleanup{beside};

    fs::copy_file(exe, beside, fs::copy_options::overwrite_existing, ec);
    EXT_CHECK(!ec);
    {
        // No override: this is the search a shipped build does.
        ScopedEncoderPath search{std::string()};
        const ExternalEncoderProbe p = probeExternalEncoder();
        EXT_CHECK(p.found);
        EXT_CHECK(p.canEncode("h264"));
        EXT_CHECK(p.path == beside.string());

        const ExportFormat* h264 = findExportFormat("h264-mp4");
        EXT_CHECK(h264 && h264->externalEncoder && h264->qualityControl && h264->qualityReason.empty());

        auto sizeAt = [&](int crf) -> long long {
            const std::string path = (dir() / ("beside-" + std::to_string(crf) + ".mp4")).string();
            std::error_code e2;
            fs::remove(path, e2);
            auto w = createMediaWriter(path, settingsFor("h264", "mp4", crf, true));
            if (!w) return -1;
            for (int i = 0; i < 25; ++i) MUST(w.value()->writeVideo(ramp(320, 180, i)));
            MUST(w.value()->writeAudio(tone(48000)));
            MUST(w.value()->finish());
            auto reader = openMediaReader(path);
            if (!reader) return -1;
            EXT_CHECK(reader.value()->info().hasVideo);
            EXT_CHECK(reader.value()->info().hasAudio);
            return static_cast<long long>(fs::file_size(path, e2));
        };
        const long long high = sizeAt(16);
        const long long low = sizeAt(26);
        std::printf("  beside the program: CRF 16 writes %lld bytes, CRF 26 writes %lld\n", high, low);
        EXT_CHECK(high > 0 && low > 0);
        EXT_CHECK(high > low);  // the quality setting reached the encoder and changed the file
    }

    // The other half: the same head, the program removed.
    fs::remove(beside, ec);
    {
        ScopedEncoderPath search{std::string()};
        const ExternalEncoderProbe p = probeExternalEncoder();
        EXT_CHECK(!p.found);
        const ExportFormat* h264 = findExportFormat("h264-mp4");
        EXT_CHECK(h264 && !h264->externalEncoder);
        EXT_CHECK(h264 && (h264->qualityControl == h264->qualityReason.empty()));
        const std::string path = (dir() / "beside-removed.mp4").string();
        std::error_code e2;
        fs::remove(path, e2);
        auto w = createMediaWriter(path, settingsFor("h264", "mp4", 20, true));
        EXT_CHECK(!w.ok());
        EXT_CHECK(!fs::exists(path));
    }
}

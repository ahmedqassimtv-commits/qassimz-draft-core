// Hardware video decode / encode: capability probe, GPU vs CPU decode parity, encoder choice and fallback.
// Without a GPU (CI) everything must fall back to the CPU and still pass; with one (the owner's machine)
// the same checks compare the GPU paths against the CPU.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstring>
#include <filesystem>
#include <functional>

#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define HTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define HCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

bool isHwName(const std::string& n) {
    for (const char* s : {"_nvenc", "_amf", "_qsv", "_videotoolbox", "_mf", "_vaapi"})
        if (n.size() > std::strlen(s) && n.compare(n.size() - std::strlen(s), std::strlen(s), s) == 0) return true;
    return false;
}

Image card(int i, int w, int h) {
    Image img = ops::solid(w, h, Color(0.1f, 0.12f, 0.2f, 1));
    ops::drawRect(img, {float((i * 7) % (w - 40)), float(h / 4)}, {40, float(h / 2)}, Color(0.9f, 0.7f, 0.2f, 1));
    ops::drawRect(img, {float(w / 2), float((i * 3) % (h - 20))}, {float(w / 3), 20}, Color(0.2f, 0.8f, 0.5f, 1));
    return img;
}

// Writes `frames` frames with the given settings; returns the encoder used ("" on failure).
bool g_lastHw = false;
std::string writeClip(const std::string& path, EncodeSettings es, int frames) {
    es.withAudio = false;
    auto w = createMediaWriter(path, es);
    if (!w) return "";
    for (int i = 0; i < frames; ++i)
        if (!w.value()->writeVideo(card(i, es.width, es.height))) return "";
    if (!w.value()->finish()) return "";
    g_lastHw = w.value()->encoderIsHardware();
    return w.value()->encoderName();
}

EncodeSettings settings(int w = 320, int h = 180) {
    EncodeSettings es;
    es.width = w;
    es.height = h;
    es.frameRate = FrameRate{Rational(25)};
    es.crf = 18;
    return es;
}

std::string tmp(const std::string& name) {
    auto dir = fs::temp_directory_path() / "qd_hardware";
    fs::create_directories(dir);
    return (dir / name).string();
}

} // namespace

HTEST(hardware_capabilities_probe_is_safe) {
    if (!mediaBackendAvailable()) return;
    const auto caps = hardwareCapabilities();
    std::string dec, enc;
    for (const auto& d : caps.decodeDevices) dec += d + " ";
    for (const auto& e : caps.encoders) { enc += e + " "; HCHECK(isHwName(e)); }
    std::printf("  GPU decode: %s| GPU encode: %s\n", dec.empty() ? "none " : dec.c_str(), enc.empty() ? "none " : enc.c_str());
    // Probing twice is cached and stable.
    HCHECK(hardwareCapabilities().encoders == caps.encoders);
}

HTEST(gpu_decode_matches_cpu_decode) {
    if (!mediaBackendAvailable()) return;
    const std::string path = tmp("parity.mp4");
    const std::string used = writeClip(path, settings(640, 360), 50);
    HCHECK(!used.empty());
    if (used.empty()) return;

    setHardwareDecoding(HardwareMode::Off);
    auto cpu = openMediaReader(path);
    setHardwareDecoding(HardwareMode::On);  // force the GPU: Auto keeps small H.264 on the CPU
    auto gpu = openMediaReader(path);
    setHardwareDecoding(HardwareMode::Auto);
    HCHECK(cpu.ok() && gpu.ok());
    if (!cpu.ok() || !gpu.ok()) return;
    std::printf("  encoded with %s, decoded by %s\n", used.c_str(), gpu.value()->info().videoDecoder.c_str());
    HCHECK(cpu.value()->info().videoDecoder.find('(') == std::string::npos); // Off really means CPU
    float worst = 0;
    for (int f : {0, 1, 13, 30, 49, 7}) { // includes a backwards seek
        auto a = cpu.value()->videoFrame(Rational(f, 25));
        auto b = gpu.value()->videoFrame(Rational(f, 25));
        HCHECK(a.ok() && b.ok() && a.value() && b.value());
        if (a.ok() && b.ok() && a.value() && b.value()) worst = std::max(worst, ops::meanAbsDiff(*a.value(), *b.value()));
    }
    HCHECK(worst < 0.004f); // hardware decoders are bit-exact or within rounding of the CPU decoder

    // Decode speed (informational): 720p, CPU vs GPU.
    const std::string big = tmp("speed.mp4");
    if (writeClip(big, settings(1280, 720), 60).empty()) return;
    for (HardwareMode m : {HardwareMode::Off, HardwareMode::On, HardwareMode::Auto}) {
        setHardwareDecoding(m);
        auto r = openMediaReader(big);
        if (!r) continue;
        const auto t0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 60; ++f) MUST(r.value()->videoFrame(Rational(f, 25)));
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  720p decode %-22s %6.1f fps\n", r.value()->info().videoDecoder.c_str(), 60 / s);
    }
    setHardwareDecoding(HardwareMode::Auto);
}

HTEST(encoder_choice_follows_settings_and_falls_back) {
    if (!mediaBackendAvailable()) return;
    // Family "h264", hardware allowed: whatever is best here, and the file is H.264 (never another coding).
    std::string e = writeClip(tmp("auto.mp4"), settings(), 10);
    HCHECK(!e.empty());
    auto probe = openMediaReader(tmp("auto.mp4"));
    HCHECK(probe.ok() && probe.value()->info().videoCodec == "h264");
    // Hardware off: never a GPU encoder.
    EncodeSettings off = settings();
    off.hardware = HardwareMode::Off;
    e = writeClip(tmp("cpu.mp4"), off, 10);
    HCHECK(!e.empty() && !g_lastHw); // (h264_mf may appear here as Windows' software encoder)
    // GPL not allowed (closed commercial build): never x264. Where no other H.264 encoder exists (Linux with
    // the distribution's FFmpeg) the export fails instead of writing something else.
    off.allowGpl = false;
    e = writeClip(tmp("nogpl.mp4"), off, 10);
    HCHECK(e != "libx264" && !g_lastHw);
    std::printf("  no GPU, no GPL: %s\n", e.empty() ? "(no encoder: refused)" : e.c_str());
    // Exact names are honoured; an unknown name is refused, not replaced.
    EncodeSettings exact = settings();
    exact.videoCodec = "mpeg4";
    HCHECK(writeClip(tmp("mpeg4.mp4"), exact, 10) == "mpeg4");
    exact.videoCodec = "no_such_encoder";
    HCHECK(writeClip(tmp("unknown.mp4"), exact, 10).empty());
}

HTEST(every_gpu_encoder_here_writes_a_good_file) {
    if (!mediaBackendAvailable()) return;
    for (const auto& name : hardwareCapabilities().encoders) {
        EncodeSettings es = settings();
        es.videoCodec = name;
        const std::string path = tmp(name + ".mp4");
        const std::string used = writeClip(path, es, 25);
        HCHECK(used == name);
        setHardwareDecoding(HardwareMode::Off);
        auto r = openMediaReader(path);
        setHardwareDecoding(HardwareMode::Auto);
        HCHECK(r.ok());
        if (!r.ok()) continue;
        float worst = 0;
        int got = 0;
        for (int f : {0, 12, 24}) {
            auto img = r.value()->videoFrame(Rational(f, 25));
            if (!img.ok() || !img.value()) continue;
            ++got;
            worst = std::max(worst, ops::meanAbsDiff(*img.value(), card(f, 320, 180)));
        }
        std::printf("  %-18s mean error %.4f\n", name.c_str(), worst);
        HCHECK(got == 3 && worst < 0.03f);
    }
}

HTEST(auto_decode_policy) {
    auto gpu = [](const char* codec, int w, int h, int depth = 8, bool full = false, unsigned cores = 8) {
        DecodeCase c;
        c.codec = codec;
        c.width = w;
        c.height = h;
        c.bitDepth = depth;
        c.chromaFull = full;
        return autoPrefersGpuDecode(c, cores);
    };
    // 4+ cores: the CPU, at every size and for every codec (measured: the copy back is the bottleneck).
    HCHECK(!gpu("h264", 1920, 1080));
    HCHECK(!gpu("h264", 3840, 2160));
    HCHECK(!gpu("hevc", 3840, 2160));      // RX 580: 33 fps CPU vs 11 fps d3d11va
    HCHECK(!gpu("hevc", 3840, 2160, 10));
    HCHECK(!gpu("av1", 1920, 1080));
    // No hardware decoder for these, or 4:2:2 / 4:4:4 that most GPUs refuse.
    HCHECK(!gpu("prores", 3840, 2160, 10, false, 2));
    HCHECK(!gpu("hevc", 3840, 2160, 10, true, 2));
    // A weak CPU takes the GPU for anything it can decode.
    HCHECK(gpu("h264", 1280, 720, 8, false, 2));
    HCHECK(!gpu("prores", 1280, 720, 8, false, 2));
}

HTEST(decode_calibration_table_persists_per_machine) {
    const std::string file = tmp("calibration/decode.json");
    fs::remove_all(fs::path(file).parent_path());
    setDecodeCalibrationFile(file);
    DecodeCase c;
    c.codec = "hevc";
    c.width = 3840;
    c.height = 2160;
    c.bitDepth = 10;
    const std::string key = decodeCalibrationKey(c, "d3d11va");
    HCHECK(key == "hevc 2160p 10-bit 4:2:0 d3d11va");
    c.height = 1088;
    HCHECK(decodeCalibrationKey(c, "cuda") == "hevc 1080p 10-bit 4:2:0 cuda");  // 1088 decodes like 1080
    HCHECK(!findDecodeChoice(key));
    recordDecodeChoice({key, true, 20, 60});
    recordDecodeChoice({"h264 1080p 8-bit 4:2:0 d3d11va", false, 130, 40});
    recordDecodeChoice({key, false, 50, 40});  // replaces, doesn't duplicate
    HCHECK(decodeChoices().size() == 2);
    HCHECK(fs::exists(file));
    // A new session (same machine) reads the choices back.
    setDecodeCalibrationFile(file);
    auto again = findDecodeChoice(key);
    HCHECK(again && !again->gpu && again->cpuFps == 50 && again->gpuFps == 40);
    HCHECK(decodeChoices().size() == 2);
    // Choices measured on another machine are ignored (and overwritten on the next measurement).
    {
        std::ofstream f(file, std::ios::trunc);
        f << R"({"machine": "some other CPU | some other GPU | 2 cores", "choices": [{"key": "x", "gpu": true, "cpuFps": 1, "gpuFps": 2}]})";
    }
    setDecodeCalibrationFile(file);
    HCHECK(decodeChoices().empty());
    resetDecodeCalibration();
    HCHECK(!fs::exists(file));
    setDecodeCalibrationFile("");  // memory only for the rest of the tests
    recordDecodeChoice({key, true, 1, 2});
    HCHECK(findDecodeChoice(key).has_value());
    resetDecodeCalibration();
}

HTEST(auto_decode_calibrates_once_per_kind_of_stream) {
    if (!mediaBackendAvailable()) return;
    setDecodeCalibrationFile("");
    resetDecodeCalibration();
    const std::string path = tmp("calibrate.mp4");
    HCHECK(!writeClip(path, settings(), 40).empty());
    setHardwareDecoding(HardwareMode::Auto);
    auto r = openMediaReader(path);
    HCHECK(r.ok());
    if (!r.ok()) return;
    const auto choices = decodeChoices();
    if (hardwareCapabilities().decodeDevices.empty()) {
        HCHECK(choices.empty());  // nothing to compare against: no measurement
        HCHECK(r.value()->info().videoDecoder.find('(') == std::string::npos);
        return;
    }
    // A GPU decoder exists: the first open measured both and the reader follows the winner.
    HCHECK(choices.size() == 1);
    if (choices.size() != 1) return;
    std::printf("  %s: CPU %.0f fps, GPU %.0f fps -> %s\n", choices[0].key.c_str(), choices[0].cpuFps, choices[0].gpuFps,
                choices[0].gpu ? "GPU" : "CPU");
    const bool onGpu = r.value()->info().videoDecoder.find('(') != std::string::npos;
    HCHECK(onGpu == choices[0].gpu);
    // Same kind of stream again: no new measurement, same decision.
    auto r2 = openMediaReader(path);
    HCHECK(r2.ok() && decodeChoices().size() == 1);
    HCHECK(r2.ok() && (r2.value()->info().videoDecoder.find('(') != std::string::npos) == choices[0].gpu);
    auto f = r.value()->videoFrame(Rational(5, 25));
    HCHECK(f.ok());
    resetDecodeCalibration();
}

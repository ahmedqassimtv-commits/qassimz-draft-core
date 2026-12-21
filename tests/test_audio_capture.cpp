// Audio capture tests (WASAPI on Windows + deterministic virtual devices on Linux/CI):
// device listing & validation, WAV recording + MediaReader read-back + live peak/RMS levels,
// silent virtual input & monitor-only mode, and Windows WASAPI endpoint probe.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "qassimz/draft.h"
#include "qd/audio/AudioCapture.h"
#include "qd/core/Json.h"
#include "qd/media/Media.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ACTEST(name) \
    static void name(); \
    static int reg_##name = (qdTestRegister(#name, name), 0); \
    static void name()
#define ACCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path captureTestDir(const std::string& sub) {
    fs::path d = fs::temp_directory_path() / ("qd_audio_capture_" + sub);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}

} // namespace

ACTEST(audio_capture_devices_and_validation) {
    const char* raw = qd_audio_capture_devices_json();
    ACCHECK(raw != nullptr);
    auto parsed = Json::parse(raw ? raw : "");
    ACCHECK(parsed && parsed.value().isArray());

    bool hasTone = false;
    bool hasSilence = false;
    bool hasDefault = false;
    for (const auto& item : parsed.value().asArray()) {
        const std::string id = item.at("id").asString();
        if (id == "virtual:tone") {
            hasTone = true;
            ACCHECK(item.at("isVirtual").asBool());
        }
        if (id == "virtual:silence") {
            hasSilence = true;
            ACCHECK(item.at("isVirtual").asBool());
        }
        if (item.at("isDefault").asBool()) hasDefault = true;
    }
    ACCHECK(hasTone);
    ACCHECK(hasSilence);
    ACCHECK(hasDefault);

    qd_audio_capture* cap = qd_audio_capture_create();
    ACCHECK(cap != nullptr);
    ACCHECK(qd_audio_capture_set_device(cap, "virtual:nonexistent-device-id") == 0);
    ACCHECK(qd_audio_capture_set_device(cap, "virtual:tone") == 1);
    // Reject invalid sample rate & channel count before starting.
    ACCHECK(qd_audio_capture_start(cap, nullptr, 1000, 1) == 0);
    ACCHECK(qd_audio_capture_start(cap, nullptr, 48000, 9) == 0);
    // Null handle guards.
    ACCHECK(qd_audio_capture_set_device(nullptr, "virtual:tone") == 0);
    ACCHECK(qd_audio_capture_start(nullptr, nullptr, 48000, 1) == 0);
    ACCHECK(qd_audio_capture_stop(nullptr) == 0);
    ACCHECK(qd_audio_capture_level(nullptr) == 0.0);
    qd_audio_capture_free(cap);
}

ACTEST(audio_capture_virtual_records_wav_and_live_levels) {
    const fs::path dir = captureTestDir("tone_wav");
    const fs::path wavPath = dir / "voiceover_440hz.wav";

    qd_audio_capture* cap = qd_audio_capture_create();
    ACCHECK(cap != nullptr);
    ACCHECK(qd_audio_capture_set_device(cap, "virtual:tone") == 1);
    ACCHECK(qd_audio_capture_start(cap, wavPath.string().c_str(), 48000, 2) == 1);
    // Starting a second time while active must fail cleanly.
    ACCHECK(qd_audio_capture_start(cap, wavPath.string().c_str(), 48000, 2) == 0);

    double maxSeenLevel = 0.0;
    double maxSeenRms = 0.0;
    uint64_t liveFrames = 0;
    bool sawActive = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const double lv = qd_audio_capture_level(cap);
        if (lv > maxSeenLevel) maxSeenLevel = lv;
        const char* stRaw = qd_audio_capture_status_json(cap);
        auto st = Json::parse(stRaw ? stRaw : "");
        if (st && st.value().isObject()) {
            if (st.value().at("active").asBool()) sawActive = true;
            const double rms = st.value().at("rmsLevel").asNumber();
            if (rms > maxSeenRms) maxSeenRms = rms;
            const uint64_t fr = st.value().at("framesCaptured").asU64();
            if (fr > liveFrames) liveFrames = fr;
        }
    }

    ACCHECK(sawActive);
    ACCHECK(maxSeenLevel > 0.35 && maxSeenLevel <= 0.65); // 440 Hz tone amplitude = 0.5
    ACCHECK(maxSeenRms > 0.25 && maxSeenRms <= 0.50);     // 0.5 / sqrt(2) ~= 0.3535
    ACCHECK(liveFrames >= 4800);                          // at least ~100 ms captured

    ACCHECK(qd_audio_capture_stop(cap) == 1);
    ACCHECK(qd_audio_capture_level(cap) == 0.0);

    const char* finalRaw = qd_audio_capture_status_json(cap);
    auto finalSt = Json::parse(finalRaw ? finalRaw : "");
    ACCHECK(finalSt && finalSt.value().isObject());
    ACCHECK(!finalSt.value().at("active").asBool());
    ACCHECK(!finalSt.value().at("recording").asBool());
    ACCHECK(finalSt.value().at("isVirtual").asBool());
    ACCHECK(finalSt.value().at("sampleRate").asInt() == 48000);
    ACCHECK(finalSt.value().at("channels").asInt() == 2);
    ACCHECK(finalSt.value().at("durationSec").asNumber() >= 0.15);
    qd_audio_capture_free(cap);

    // Read back the recorded WAV through the engine's MediaReader and verify PCM integrity.
    ACCHECK(fs::exists(wavPath));
    ACCHECK(fs::file_size(wavPath) > 44 + 4800 * 4);
    auto reader = openMediaReader(wavPath.string());
    ACCHECK(reader.ok());
    if (reader) {
        const MediaInfo& info = reader.value()->info();
        ACCHECK(info.hasAudio);
        ACCHECK(!info.hasVideo);
        ACCHECK(info.sampleRate == 48000);
        ACCHECK(info.channels == 2);
        ACCHECK(info.duration.toDouble() >= 0.15);

        auto buf = reader.value()->audio(Time(0, 1), 4800, AudioFormat{48000, 2});
        ACCHECK(buf.ok());
        if (buf) {
            float peakL = 0.0f;
            float peakR = 0.0f;
            const float* d = buf.value().data();
            for (size_t i = 0; i < buf.value().frames(); ++i) {
                peakL = std::max(peakL, std::abs(d[i * 2 + 0]));
                peakR = std::max(peakR, std::abs(d[i * 2 + 1]));
            }
            ACCHECK(peakL > 0.40f && peakL < 0.60f);
            ACCHECK(peakR > 0.40f && peakR < 0.60f);
        }
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}

ACTEST(audio_capture_silence_and_monitor_only) {
    const fs::path dir = captureTestDir("monitor_only");
    const fs::path wavPath = dir / "silent.wav";

    // 1. Virtual silence writes a valid WAV with near-zero signal.
    qd_audio_capture* cap = qd_audio_capture_create();
    ACCHECK(cap != nullptr);
    ACCHECK(qd_audio_capture_set_device(cap, "virtual:silence") == 1);
    ACCHECK(qd_audio_capture_start(cap, wavPath.string().c_str(), 44100, 1) == 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    ACCHECK(qd_audio_capture_level(cap) < 1e-4);
    ACCHECK(qd_audio_capture_stop(cap) == 1);

    ACCHECK(fs::exists(wavPath));
    auto reader = openMediaReader(wavPath.string());
    ACCHECK(reader.ok());
    if (reader) {
        ACCHECK(reader.value()->info().sampleRate == 44100);
        ACCHECK(reader.value()->info().channels == 1);
        auto buf = reader.value()->audio(Time(0, 1), 2205, AudioFormat{44100, 1});
        ACCHECK(buf.ok());
        if (buf) {
            ACCHECK(buf.value().peak() < 1e-4f);
        }
    }

    // 2. Monitor-only mode (NULL wav_path) runs live metering without creating any file.
    ACCHECK(qd_audio_capture_set_device(cap, "virtual:tone") == 1);
    ACCHECK(qd_audio_capture_start(cap, nullptr, 48000, 1) == 1);
    double peak = 0.0;
    for (int i = 0; i < 12; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        peak = std::max(peak, qd_audio_capture_level(cap));
    }
    const char* stRaw = qd_audio_capture_status_json(cap);
    auto st = Json::parse(stRaw ? stRaw : "");
    ACCHECK(st && st.value().isObject());
    ACCHECK(st.value().at("active").asBool());
    ACCHECK(!st.value().at("recording").asBool());
    ACCHECK(st.value().at("outputPath").asString().empty());
    ACCHECK(peak > 0.35);
    ACCHECK(qd_audio_capture_stop(cap) == 1);
    qd_audio_capture_free(cap);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

ACTEST(audio_capture_windows_wasapi_device_probe) {
    // On Windows CI/machines with a physical WASAPI capture endpoint, run a real start/stop smoke check.
    // On headless Windows runners without a microphone (and on Linux), explicitly report that real
    // hardware capture is not present and verify virtual fallback stays healthy.
    const auto devices = audioCaptureDevices();
    ACCHECK(devices.size() >= 2);
#if defined(_WIN32)
    const CaptureDeviceInfo* physical = nullptr;
    for (const auto& d : devices) {
        if (!d.isVirtual) {
            physical = &d;
            break;
        }
    }
    if (physical) {
        AudioCapture cap;
        ACCHECK(cap.setDevice(physical->id).ok());
        CaptureConfig cfg;
        cfg.deviceId = physical->id;
        cfg.sampleRate = physical->sampleRate > 0 ? physical->sampleRate : 48000;
        cfg.channels = physical->channels > 0 ? physical->channels : 1;
        auto started = cap.start(cfg);
        ACCHECK(started.ok());
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        auto stopped = cap.stop();
        ACCHECK(stopped.ok());
        std::printf("  [audio_capture] Windows WASAPI physical device probed: %s (%llu frames)\n",
                    physical->name.c_str(), static_cast<unsigned long long>(stopped.value().framesCaptured));
    } else {
        std::printf("  [audio_capture] Windows runner has no physical WASAPI capture endpoint; hardware capture unproven here.\n");
    }
#else
    std::printf("  [audio_capture] Linux runner: virtual capture verified; Windows WASAPI hardware capture unproven here.\n");
#endif
}

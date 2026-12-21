#pragma once
// Draft Core engine (Qassimz Draft) - audio input capture (WASAPI on Windows + deterministic
// virtual capture device for headless Linux and CI testing).
//
// Supports:
//   - Device enumeration (real WASAPI eCapture endpoints on Windows + built-in virtual test devices)
//   - Device selection, start/stop lifecycle, monitor-only mode or streaming PCM-16 WAV recording
//   - Real-time peak & RMS level metering (linear 0..1 and dBFS) per channel and overall
#include <atomic>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"

namespace qd {

struct CaptureDeviceInfo {
    std::string id;
    std::string name;
    bool isDefault = false;
    bool isVirtual = false;
    int sampleRate = 48000;
    int channels = 1;
};

struct CaptureConfig {
    std::string deviceId;           // "" = default capture device (real WASAPI on Windows, virtual:tone elsewhere)
    std::string outputWavPath;      // "" = monitor-only (live levels, no file written)
    int sampleRate = 48000;         // 8000..192000
    int channels = 1;               // 1 (mono) or 2 (stereo)
    float virtualFrequencyHz = 440.0f;
    float virtualAmplitude = 0.5f;
};

struct CaptureStatus {
    bool active = false;
    bool recording = false;
    bool isVirtual = false;
    std::string deviceId;
    std::string deviceName;
    std::string outputPath;
    int sampleRate = 48000;
    int channels = 1;
    double durationSec = 0.0;
    uint64_t framesCaptured = 0;
    float peakLevel = 0.0f;         // 0..1 instantaneous peak across channels
    float rmsLevel = 0.0f;          // 0..1 instantaneous RMS across channels
    float peakDb = -120.0f;         // dBFS
    float rmsDb = -120.0f;          // dBFS
    std::vector<float> channelPeaks;
    std::string lastError;
};

// Enumerates available input devices (real WASAPI capture endpoints on Windows first, followed by
// built-in virtual test devices "virtual:tone" and "virtual:silence").
std::vector<CaptureDeviceInfo> audioCaptureDevices();
Json audioCaptureDevicesJson();

class AudioCapture {
public:
    AudioCapture() = default;
    ~AudioCapture();
    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    // Select preferred device id for subsequent start() calls ("" = default).
    Result<void> setDevice(const std::string& deviceId);
    std::string device() const;

    // Start capturing with `cfg` (if cfg.deviceId is empty, uses previously selected device or default).
    Result<void> start(const CaptureConfig& cfg);
    // Stop capturing, join the capture thread, finalize WAV header (if recording), and return final status.
    Result<CaptureStatus> stop();

    bool isActive() const;
    float peakLevel() const;
    CaptureStatus status() const;
    Json statusJson() const;

private:
    void runVirtual(CaptureConfig cfg);
#if defined(_WIN32)
    void runWasapi(CaptureConfig cfg);
#endif
    void ingestInterleavedFloat(const float* samples, size_t frames, int channels, int sampleRate);
    void finalizeWavLocked();

    mutable std::mutex m_mutex;
    std::string m_selectedDevice;
    CaptureStatus m_status;
    std::ofstream m_wav;
    uint64_t m_wavDataBytes = 0;
    std::atomic<bool> m_stop{false};
    std::atomic<float> m_livePeak{0.0f};
    std::thread m_thread;
};

} // namespace qd

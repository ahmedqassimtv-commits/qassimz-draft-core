#pragma once
// Draft Core engine - sound out of the speakers (docs/PLAYBACK_OUTPUT.md, step A).
//
// An AudioOutput owns one device stream and pulls interleaved float samples from a source (normally a
// PlaybackEngine) on the device's own schedule, so the device drives the playback clock. Windows: WASAPI shared
// mode, event-driven; the stream is opened at the source's rate with as many channels as the device has, the mix is
// folded into them here, and Windows converts the rate (AUTOCONVERTPCM). The device's latency is reported back so the picture follows what is heard. A lost
// device (unplugged, default changed) is reopened. Elsewhere, or with no device at all, the output is a null
// output: nothing is pulled and the playback engine keeps its wall clock.
#include <optional>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "qd/audio/AudioBuffer.h"
#include "qd/audio/Channels.h"
#include "qd/core/Result.h"

namespace qd {

class PlaybackEngine;

struct AudioDeviceInfo {
    std::string id;    // stable endpoint id (empty for none)
    std::string name;  // what Windows shows ("Speakers (Realtek(R) Audio)")
    bool isDefault = false;
};
// The active render devices; empty without any (or off Windows).
std::vector<AudioDeviceInfo> listAudioDevices();

struct AudioOutputStats {
    bool nullDevice = true;     // no device stream: the clock is the wall clock
    std::string device;         // name of the device being played to
    AudioFormat format;         // the stream's format (the source's)
    int deviceChannels = 0;     // how many outputs the device has; the mix is folded into them (audio::DeviceFold)
    double latencySec = 0;      // how long a sample handed over now waits before it is played (from the device position)
    uint64_t callbacks = 0;     // device periods served
    uint64_t framesWritten = 0; // sample frames handed to the device
    uint64_t reopenings = 0;    // times the stream was opened again (device lost or default changed)
    std::string lastError;      // the last device error, if any
    // Audio meters: the peak (0..1, linear) of each channel in the last period handed to the device.
    std::vector<float> peak;
    // What the device stream is made of (diagnostics for the sync measurement).
    int mixRate = 0;              // the rate Windows mixes this device at
    double bufferMs = 0;          // our stream's buffer
    double streamLatencyMs = 0;   // IAudioClient::GetStreamLatency
    double devicePeriodMs = 0;    // the default device period
    uint64_t clockFrequency = 0;  // IAudioClock units per second
    double streamQueuedMs = 0;    // queued after our hand-over, by the stream position (IAudioClock::GetPosition)
    // The same, by the hardware position (IAudioClock2::GetDevicePosition), when it is meaningful (0 to 1 s).
    // The device position counts from when the device started, not this stream, so while another program kept the
    // device playing it does not describe this stream: then this stays unset and the stream position is used.
    std::optional<double> hardwareQueuedMs;
};

class AudioOutput {
public:
    using Pull = std::function<size_t(float* interleaved, size_t frames)>;  // must not block for long
    using LatencyChanged = std::function<void(double seconds)>;

    // Opens `deviceId` (empty: the default device, followed when the default changes). Never fails: without a
    // usable device the result is a null output whose stats say why.
    static std::unique_ptr<AudioOutput> open(AudioFormat format, Pull pull, LatencyChanged latency,
                                             const std::string& deviceId = {}, audio::MixFormat kind = audio::MixFormat::Stereo);
    // The usual case: a playback engine's audio, in its format, latency fed back to its clock.
    static std::unique_ptr<AudioOutput> forPlayback(PlaybackEngine& engine, const std::string& deviceId = {});

    virtual ~AudioOutput() = default;
    virtual AudioOutputStats stats() const = 0;
};

// Records what the default render device plays (WASAPI loopback) for `seconds`, as interleaved float in the
// device's mix format (written to `format`). For tests that prove sound really left the program. Windows only;
// an error without a device.
Result<std::vector<float>> captureDefaultOutput(double seconds, AudioFormat* format);

// Audio/picture sync on this machine (docs/PLAYBACK_OUTPUT.md, step C). The picture follows the playback clock,
// which says sample k is heard once k + latency x rate samples have been handed to the device. This plays a short
// click every half second through the default device, records the device's own output (WASAPI loopback, with the
// device's timestamps), and compares when each click was really heard with when the clock said it would be:
// the difference is how far the picture is from the sound (positive: the sound comes after the picture).
// The display's own delay (monitor, compositor) is not part of it. Windows only; an error without a device.
struct OutputSyncReport {
    std::string device;
    double reportedLatencyMs = 0;   // what the device stream reports (and the clock subtracts)
    int clicks = 0;                 // clicks found in the recording
    double meanErrorMs = 0;         // heard - predicted, averaged
    double maxAbsErrorMs = 0;
    double medianErrorMs = 0;       // the middle value: one stray sound (an echo, a door) does not move it
    int outliers = 0;               // clicks more than 10 ms from the median, left out of the mean
    std::vector<double> errorsMs;   // every click, in order
    double periodMs = 0;            // device period: the clock moves in these steps
    AudioOutputStats output;        // the stream as it was at the end
    std::string listener;           // what heard the clicks (the output's loopback, or the microphone)
};
// listen = Loopback: the device's own output, copied inside Windows before the hardware (no extra equipment, but
// not the speaker itself). listen = Microphone: the default recording device placed next to the speaker hears the
// clicks: the sound as it really leaves the speaker (plus about 3 ms per metre of air).
enum class SyncListen { Loopback, Microphone };
Result<OutputSyncReport> measureOutputSync(double seconds = 3.0, SyncListen listen = SyncListen::Loopback);

} // namespace qd

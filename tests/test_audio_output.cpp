// Sound out of the speakers (docs/PLAYBACK_OUTPUT.md, step A). On Windows with an audio device, a 1 kHz tone
// is played through AudioOutput while the same device is recorded (WASAPI loopback): the recording must hold
// the tone. That proves the sound left the program, not only that a function returned. Without a device the
// test says it did not run; off Windows the output is the null output.
#include <cmath>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "qd/playback/AudioOutput.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define AOTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define AOCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
constexpr double kPi = 3.14159265358979323846;

// Power of one frequency in a mono signal (Goertzel).
double tonePower(const std::vector<float>& mono, int rate, double hz) {
    const double w = 2 * kPi * hz / rate, c = 2 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (float x : mono) {
        const double s0 = x + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return (s1 * s1 + s2 * s2 - c * s1 * s2) / double(mono.size());
}
} // namespace

#if defined(_WIN32)
AOTEST(audio_output_plays_a_tone_the_device_really_outputs) {
    const auto devices = listAudioDevices();
    if (devices.empty()) {
        std::printf("  NOT RUN: no audio output device on this machine (the null output is used)\n");
        return;
    }
    for (const auto& d : devices) std::printf("  device: %s%s\n", d.name.c_str(), d.isDefault ? " (default)" : "");
    // A quiet 1 kHz tone (-26 dBFS), from the output's own pull.
    const AudioFormat fmt{48000, 2};
    double phase = 0, reportedLatency = -1;
    auto out = AudioOutput::open(
        fmt,
        [&](float* buf, size_t frames) {
            for (size_t i = 0; i < frames; ++i) {
                const float v = float(0.05 * std::sin(phase));
                phase += 2 * kPi * 1000.0 / fmt.sampleRate;
                buf[i * 2] = buf[i * 2 + 1] = v;
            }
            return frames;
        },
        [&](double s) { reportedLatency = s; });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    AudioFormat capFmt;
    auto captured = captureDefaultOutput(0.6, &capFmt);
    const AudioOutputStats st = out->stats();
    out.reset();
    std::printf("  playing to: %s, latency %.1f ms, %llu periods, %s\n", st.device.c_str(), st.latencySec * 1000,
                static_cast<unsigned long long>(st.callbacks), st.lastError.c_str());
    AOCHECK(!st.nullDevice);
    AOCHECK(st.callbacks > 0 && st.framesWritten > 0);
    AOCHECK(reportedLatency > 0 && reportedLatency < 0.5);
    AOCHECK(captured.ok());
    if (!captured) { std::printf("  loopback: %s\n", captured.error().message.c_str()); return; }
    std::vector<float> mono;
    for (size_t i = 0; i + size_t(capFmt.channels) <= captured.value().size(); i += size_t(capFmt.channels))
        mono.push_back(captured.value()[i]);
    AOCHECK(mono.size() > size_t(capFmt.sampleRate) / 4);
    const double at = tonePower(mono, capFmt.sampleRate, 1000), below = tonePower(mono, capFmt.sampleRate, 700),
                 above = tonePower(mono, capFmt.sampleRate, 1300);
    std::printf("  recorded %zu frames at %d Hz: 1 kHz power %.3g (700 Hz %.3g, 1300 Hz %.3g)\n", mono.size(),
                capFmt.sampleRate, at, below, above);
    AOCHECK(at > 1e-6 && at > 10 * below && at > 10 * above);  // the tone is in what the device played
}
#else
AOTEST(audio_output_is_the_null_output_off_windows) {
    bool pulled = false;
    auto out = AudioOutput::open({48000, 2}, [&](float*, size_t n) { pulled = true; return n; }, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const AudioOutputStats st = out->stats();
    AOCHECK(st.nullDevice && !pulled && st.callbacks == 0);
    AOCHECK(st.lastError.find("Windows only") != std::string::npos);
    AOCHECK(listAudioDevices().empty());
    AOCHECK(!captureDefaultOutput(0.1, nullptr).ok());
}
#endif

AOTEST(tone_detector_finds_only_the_tone_it_was_given) {
    // The measuring tool itself: a 1 kHz tone shows at 1 kHz and not at its neighbours, silence shows nothing.
    std::vector<float> tone(24000), silence(24000, 0.0f);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = float(0.05 * std::sin(2 * kPi * 1000.0 * double(i) / 48000));
    AOCHECK(tonePower(tone, 48000, 1000) > 100 * tonePower(tone, 48000, 700));
    AOCHECK(tonePower(silence, 48000, 1000) == 0.0);
}

// Step C: the picture is within 20 ms (half a frame at 25 fps) of what is heard. Clicks are played through the
// default output and heard back with the recording device's timestamps.
AOTEST(audio_and_picture_stay_in_sync_on_this_device) {
#if defined(_WIN32)
    if (listAudioDevices().empty()) {
        std::printf("  NOT RUN: no audio output device on this machine\n");
        return;
    }
    auto r = measureOutputSync(3.0);
    AOCHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const OutputSyncReport& rep = r.value();
    std::printf("  %s: latency reported %.1f ms, %d clicks, sound after picture by %.1f ms on average (worst %.1f ms), "
                "device period %.1f ms\n", rep.device.c_str(), rep.reportedLatencyMs, rep.clicks, rep.meanErrorMs,
                rep.maxAbsErrorMs, rep.periodMs);
    std::printf("  stream: %d Hz mixed at %d Hz, buffer %.1f ms, stream latency %.1f ms, period %.1f ms, clock %llu/s\n",
                rep.output.format.sampleRate, rep.output.mixRate, rep.output.bufferMs, rep.output.streamLatencyMs,
                rep.output.devicePeriodMs, static_cast<unsigned long long>(rep.output.clockFrequency));
    if (rep.output.hardwareQueuedMs)
        std::printf("  queued after hand-over: %.1f ms by the stream position, %.1f ms by the hardware position\n",
                    rep.output.streamQueuedMs, *rep.output.hardwareQueuedMs);
    else
        std::printf("  queued after hand-over: %.1f ms by the stream position (hardware position not meaningful)\n",
                    rep.output.streamQueuedMs);
    AOCHECK(rep.clicks >= 3);
    // The loopback is a copy inside Windows, before the hardware: its time is not the speaker's, so it proves the
    // clock is steady (every click lands at the same offset), not the offset itself. The offset at the speaker is
    // measured with a microphone next to it (QD_AVSYNC_MIC=1, or qdraft-cli avsync 4 mic).
    AOCHECK(rep.maxAbsErrorMs - std::fabs(rep.meanErrorMs) < 5.0);
    if (const char* micEnv = std::getenv("QD_AVSYNC_MIC"); micEnv && std::string(micEnv) == "1") {
        auto m = measureOutputSync(4.0, SyncListen::Microphone);
        AOCHECK(m.ok());
        if (!m) { std::printf("  microphone: %s\n", m.error().message.c_str()); return; }
        std::printf("  heard by %s: %d clicks (%d stray), sound after picture by %.1f ms (median %.1f, worst %.1f)\n",
                    m.value().listener.c_str(), m.value().clicks, m.value().outliers, m.value().meanErrorMs,
                    m.value().medianErrorMs, m.value().maxAbsErrorMs);
        AOCHECK(m.value().clicks >= 3);
        AOCHECK(std::fabs(m.value().meanErrorMs) < 20.0);
    }
#else
    AOCHECK(!measureOutputSync(0.1).ok());  // Windows only: a clear error elsewhere
#endif
}

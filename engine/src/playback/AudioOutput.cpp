#include "qd/playback/AudioOutput.h"

#include "qd/playback/Playback.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "qd/core/Log.h"

#if defined(_WIN32)
#include <windows.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#endif

namespace qd {

namespace {

// Off Windows, and on a Windows machine without a usable device: nothing is pulled; the engine's wall clock runs.
class NullAudioOutput final : public AudioOutput {
public:
    NullAudioOutput(AudioFormat format, std::string why) {
        m_stats.format = format;
        m_stats.lastError = std::move(why);
    }
    AudioOutputStats stats() const override { return m_stats; }

private:
    AudioOutputStats m_stats;
};

#if defined(_WIN32)

// The smallest COM pointer this file needs: owns one reference.
template <class T> class Com {
public:
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    T** put() { reset(); return &m_p; }
    void** putVoid() { return reinterpret_cast<void**>(put()); }
    T* operator->() const { return m_p; }
    T* get() const { return m_p; }
    explicit operator bool() const { return m_p != nullptr; }
    void reset() { if (m_p) { m_p->Release(); m_p = nullptr; } }
    void swap(Com& other) noexcept { std::swap(m_p, other.m_p); }

private:
    T* m_p = nullptr;
};

// COM for the calling thread, apartment as COM already has it if it was initialised before.
class ComScope {
public:
    ComScope() : m_hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComScope() { if (SUCCEEDED(m_hr)) CoUninitialize(); }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    HRESULT m_hr;
};

std::string hr(const char* what, HRESULT h) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s failed (0x%08lX)", what, static_cast<unsigned long>(h));
    return buf;
}

std::string narrow(const wchar_t* w) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n - 1 : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(size_t(n > 0 ? n - 1 : 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string endpointId(IMMDevice* d) {
    LPWSTR id = nullptr;
    if (FAILED(d->GetId(&id)) || !id) return {};
    std::string s = narrow(id);
    CoTaskMemFree(id);
    return s;
}
// PKEY_Device_FriendlyName, spelled out: functiondiscoverykeys_devpkey.h needs initguid.h and propkeydef.h in
// a set order to define it, and only this one key is used.
constexpr PROPERTYKEY kDeviceFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

std::string endpointName(IMMDevice* d) {
    Com<IPropertyStore> props;
    if (FAILED(d->OpenPropertyStore(STGM_READ, props.put()))) return {};
    PROPVARIANT v;
    PropVariantInit(&v);
    std::string name;
    if (SUCCEEDED(props->GetValue(kDeviceFriendlyName, &v)) && v.vt == VT_LPWSTR) name = narrow(v.pwszVal);
    PropVariantClear(&v);
    return name;
}

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, spelled out so no extra import library is needed for it.
constexpr GUID kFloatSubtype = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

// The speakers of so many channels, in the order the mix has them.
DWORD speakersOf(int channels) {
    constexpr DWORD kTwo = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT, kRear = SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;
    switch (channels) {
    case 1: return SPEAKER_FRONT_CENTER;
    case 2: return kTwo;
    case 4: return kTwo | kRear;
    case 6: return kTwo | SPEAKER_FRONT_CENTER | SPEAKER_LOW_FREQUENCY | kRear;
    case 8: return kTwo | SPEAKER_FRONT_CENTER | SPEAKER_LOW_FREQUENCY | kRear | SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT;
    default: return 0;
    }
}

WAVEFORMATEXTENSIBLE floatFormat(AudioFormat f, DWORD speakers) {
    WAVEFORMATEXTENSIBLE w{};
    w.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    w.Format.nChannels = WORD(f.channels);
    w.Format.nSamplesPerSec = DWORD(f.sampleRate);
    w.Format.wBitsPerSample = 32;
    w.Format.nBlockAlign = WORD(f.channels * 4);
    w.Format.nAvgBytesPerSec = w.Format.nSamplesPerSec * w.Format.nBlockAlign;
    w.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    w.Samples.wValidBitsPerSample = 32;
    w.dwChannelMask = speakers;
    w.SubFormat = kFloatSubtype;
    return w;
}

// One device stream on its own thread. The thread owns every COM object; the rest of the program only reads
// the stats under the mutex.
class WasapiOutput final : public AudioOutput {
public:
    WasapiOutput(AudioFormat format, audio::MixFormat kind, Pull pull, LatencyChanged latency, std::string deviceId)
        : m_format(format), m_kind(kind), m_pull(std::move(pull)), m_latency(std::move(latency)), m_deviceId(std::move(deviceId)) {
        m_stats.format = format;
        m_stats.peak.assign(size_t(std::max(1, format.channels)), 0.0f);
        m_peaks = m_stats.peak;
        m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        m_thread = std::thread([this] { run(); });
    }
    ~WasapiOutput() override {
        m_stop = true;
        if (m_wake) SetEvent(m_wake);
        if (m_thread.joinable()) m_thread.join();
        if (m_wake) CloseHandle(m_wake);
    }
    AudioOutputStats stats() const override {
        std::lock_guard lock(m_mutex);
        return m_stats;
    }

private:
    void note(const std::string& error) {
        std::lock_guard lock(m_mutex);
        m_stats.lastError = error;
        m_stats.nullDevice = true;
    }

    static bool usable(IMMDeviceEnumerator* devices, const std::string& id) {
        Com<IMMDevice> d;
        DWORD state = 0;
        return SUCCEEDED(devices->GetDevice(widen(id).c_str(), d.put())) && SUCCEEDED(d->GetState(&state)) && state == DEVICE_STATE_ACTIVE;
    }

    // Plays until stopped or the stream is lost. Returns false when it should not be retried right away.
    bool stream(IMMDeviceEnumerator* devices) {
        Com<IMMDevice> device;
        // The chosen device while it is there. Unplugged or switched off, the sound goes where Windows sends it, and
        // comes back when the chosen one does.
        const bool chosen = !m_deviceId.empty() && usable(devices, m_deviceId);
        HRESULT h = chosen ? devices->GetDevice(widen(m_deviceId).c_str(), device.put()) : devices->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
        if (FAILED(h)) { note(chosen ? hr("GetDevice", h) : "no audio output device"); return false; }
        const std::string playingId = endpointId(device.get());
        Com<IAudioClient> client;
        if (FAILED(h = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid()))) {
            note(hr("IAudioClient", h));
            return false;
        }
        // The stream has as many channels as the device has outputs, and what goes to each of them is worked out here
        // (audio::DeviceFold): asked again each time a stream is opened, so another device in the middle of playing gets its own.
        AudioFormat out = m_format;
        DWORD speakers = speakersOf(out.channels);
        {
            WAVEFORMATEX* mix = nullptr;
            if (SUCCEEDED(client->GetMixFormat(&mix)) && mix) {
                if (mix->nChannels >= 1 && mix->nChannels <= audio::kMostChannels && mix->nChannels != out.channels) {
                    out.channels = mix->nChannels;
                    speakers = speakersOf(out.channels);
                    if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
                        speakers = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask;
                }
                CoTaskMemFree(mix);
            }
        }
        WAVEFORMATEXTENSIBLE wf = floatFormat(out, speakers);
        const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                            AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        // 60 ms asked; Windows may give more. It is filled up at every period, so what is played is never later for it
        // (the clock measures what is waiting), and a computer whose every core is making pictures does not break the sound.
        const REFERENCE_TIME bufferHns = 600000;
        h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferHns, 0, &wf.Format, nullptr);
        if (FAILED(h) && h != AUDCLNT_E_DEVICE_INVALIDATED && out.channels != 2) {  // a driver that takes two channels only
            Com<IAudioClient> again;
            if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, again.putVoid()))) {
                out.channels = 2;
                wf = floatFormat(out, speakersOf(2));
                client.swap(again);
                h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferHns, 0, &wf.Format, nullptr);
            }
        }
        if (FAILED(h)) {
            note(hr("IAudioClient::Initialize", h));
            return false;
        }
        HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        struct CloseEvent { HANDLE e; ~CloseEvent() { CloseHandle(e); } } closeReady{ready};
        client->SetEventHandle(ready);
        UINT32 bufferFrames = 0;
        client->GetBufferSize(&bufferFrames);
        Com<IAudioRenderClient> render;
        if (FAILED(h = client->GetService(__uuidof(IAudioRenderClient), render.putVoid()))) {
            note(hr("IAudioRenderClient", h));
            return false;
        }
        REFERENCE_TIME streamHns = 0, periodHns = 0;
        client->GetStreamLatency(&streamHns);
        client->GetDevicePeriod(&periodHns, nullptr);
        const double latency = double(streamHns + periodHns) / 1e7;
        {
            std::lock_guard lock(m_mutex);
            m_stats.nullDevice = false;
            m_stats.deviceChannels = out.channels;
            m_stats.device = endpointName(device.get());
            m_stats.latencySec = latency;
            m_stats.lastError.clear();
        }
        if (m_latency) m_latency(latency);

        audio::DeviceFold fold(m_kind, m_format.channels, out.channels);
        // Neither this nor what it calls here allocates; the figures for the meters are left out of a period in which
        // somebody is reading them.
        auto fill = [&](UINT32 frames) -> HRESULT {
            if (frames == 0) return S_OK;
            BYTE* data = nullptr;
            HRESULT r = render->GetBuffer(frames, &data);
            if (FAILED(r)) return r;
            fold.pull(reinterpret_cast<float*>(data), frames, m_pull, m_peaks);
            r = render->ReleaseBuffer(frames, 0);
            ++m_callbacks;
            m_framesWritten += frames;
            if (std::unique_lock lock(m_mutex, std::try_to_lock); lock) {
                m_stats.callbacks = m_callbacks;
                m_stats.framesWritten = m_framesWritten;
                std::copy(m_peaks.begin(), m_peaks.end(), m_stats.peak.begin());
            }
            return r;
        };
        // Where the device really is: the latency reported to the clock is how long the last sample handed over
        // waits before it is played (everything queued: our buffer, Windows' conversion and mixing), measured
        // from the device position on every period rather than estimated once. The estimate alone (stream latency
        // plus one period) was short by tens of milliseconds on a USB device during development; nothing asserts
        // that number, because the measurement depends on the room and the default device. `qdraft-cli avsync`
        // takes it and the run records what it prints.
        Com<IAudioClock> clock;
        Com<IAudioClock2> clock2;  // the position at the hardware ("the sample currently playing through the speakers")
        UINT64 clockFreq = 0;
        if (SUCCEEDED(client->GetService(__uuidof(IAudioClock), clock.putVoid()))) {
            clock->GetFrequency(&clockFreq);
            clock->QueryInterface(__uuidof(IAudioClock2), clock2.putVoid());
        }
        int deviceRate = 0;
        {
            WAVEFORMATEX* mix = nullptr;
            std::lock_guard lock(m_mutex);
            if (SUCCEEDED(client->GetMixFormat(&mix)) && mix) {
                m_stats.mixRate = deviceRate = int(mix->nSamplesPerSec);
                CoTaskMemFree(mix);
            }
            m_stats.bufferMs = 1000.0 * bufferFrames / m_format.sampleRate;
            m_stats.streamLatencyMs = double(streamHns) / 1e4;
            m_stats.devicePeriodMs = double(periodHns) / 1e4;
            m_stats.clockFrequency = clockFreq;
        }
        uint64_t written = 0;  // frames handed to this stream since it started
        double reported = latency;
        auto measureLatency = [&] {
            if (!clock || clockFreq == 0) return;
            LARGE_INTEGER c, f;
            QueryPerformanceCounter(&c);
            QueryPerformanceFrequency(&f);
            const double nowHns = double(c.QuadPart) * 1e7 / double(f.QuadPart);
            const double writtenSec = double(written) / m_format.sampleRate;
            UINT64 pos = 0, posQpc = 0;
            if (FAILED(clock->GetPosition(&pos, &posQpc))) return;
            const double streamQueued =
                writtenSec - (double(pos) / double(clockFreq) + std::max(0.0, nowHns - double(posQpc)) / 1e7);
            double queued = streamQueued;
            UINT64 dpos = 0, dposQpc = 0;
            if (clock2 && deviceRate > 0 && SUCCEEDED(clock2->GetDevicePosition(&dpos, &dposQpc))) {
                const double hwQueued =
                    writtenSec - (double(dpos) / deviceRate + std::max(0.0, nowHns - double(dposQpc)) / 1e7);
                const bool meaningful = hwQueued > 0 && hwQueued < 1.0;
                {
                    std::lock_guard lock(m_mutex);
                    m_stats.streamQueuedMs = streamQueued * 1000;
                    m_stats.hardwareQueuedMs = meaningful ? std::optional(hwQueued * 1000) : std::nullopt;
                }
                if (meaningful) queued = hwQueued;
            } else {
                std::lock_guard lock(m_mutex);
                m_stats.streamQueuedMs = streamQueued * 1000;
            }
            if (queued <= 0 || queued > 1.0) return;  // not started yet, or a position from before a reset
            if (std::fabs(queued - reported) < 0.001) return;  // within a millisecond: the clock keeps its value
            reported = reported + (queued - reported) * 0.25;  // follows the device without jumping on one period
            {
                std::lock_guard lock(m_mutex);
                m_stats.latencySec = reported;
            }
            if (m_latency) m_latency(reported);
        };
        if (FAILED(h = fill(bufferFrames))) { note(hr("first buffer", h)); return false; }
        written += bufferFrames;
        if (FAILED(h = client->Start())) { note(hr("IAudioClient::Start", h)); return false; }

        auto lastDefaultCheck = std::chrono::steady_clock::now();
        HANDLE waits[2] = {ready, m_wake};
        while (!m_stop) {
            const DWORD w = WaitForMultipleObjects(2, waits, FALSE, 200);
            if (m_stop) break;
            if (w == WAIT_OBJECT_0) {
                UINT32 padding = 0;
                if (FAILED(h = client->GetCurrentPadding(&padding)) || FAILED(h = fill(bufferFrames - padding))) {
                    client->Stop();
                    note(hr("device stream", h));  // AUDCLNT_E_DEVICE_INVALIDATED: unplugged, disabled...
                    return true;                     // reopen
                }
                written += bufferFrames - padding;
                measureLatency();
            }
            // Following Windows: a new default (headphones plugged in, or picked in the sound settings) gets the stream.
            if (!chosen && std::chrono::steady_clock::now() - lastDefaultCheck > std::chrono::milliseconds(400)) {
                if (!m_deviceId.empty() && usable(devices, m_deviceId)) {
                    client->Stop();
                    return true;  // the chosen one is back
                }
                lastDefaultCheck = std::chrono::steady_clock::now();
                Com<IMMDevice> now;
                if (SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, now.put())) &&
                    endpointId(now.get()) != playingId) {
                    client->Stop();
                    return true;  // reopen on the new default
                }
            }
        }
        client->Stop();
        return false;
    }

    void run() {
        ComScope com;
        Com<IMMDeviceEnumerator> devices;
        if (HRESULT h = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                         devices.putVoid());
            FAILED(h)) {
            note(hr("MMDeviceEnumerator", h));
            return;
        }
        // Ahead of the threads that make pictures: a late period is a click in the sound.
        struct ProAudio {
            DWORD task = 0;
            HANDLE h = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
            ~ProAudio() { if (h) AvRevertMmThreadCharacteristics(h); }
        } proAudio;
        while (!m_stop) {
            const bool again = stream(devices.get());
            if (m_stop) break;
            if (m_latency) m_latency(0.0);  // no device for now: the engine's wall clock takes over
            {
                std::lock_guard lock(m_mutex);
                m_stats.nullDevice = true;
                if (again) ++m_stats.reopenings;
            }
            // Try again soon after a lost stream, and every few seconds when there is no device at all.
            WaitForSingleObject(m_wake, again ? 30 : 3000);
        }
    }

    AudioFormat m_format;
    audio::MixFormat m_kind;
    std::vector<float> m_peaks;  // of the last period: the stream's thread only
    uint64_t m_callbacks = 0, m_framesWritten = 0;
    Pull m_pull;
    LatencyChanged m_latency;
    std::string m_deviceId;
    std::atomic<bool> m_stop{false};
    HANDLE m_wake = nullptr;
    mutable std::mutex m_mutex;
    AudioOutputStats m_stats;
    std::thread m_thread;
};

#endif

} // namespace

std::vector<AudioDeviceInfo> listAudioDevices() {
    std::vector<AudioDeviceInfo> out;
#if defined(_WIN32)
    ComScope com;
    Com<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                devices.putVoid())))
        return out;
    std::string defaultId;
    {
        Com<IMMDevice> d;
        if (SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, d.put()))) defaultId = endpointId(d.get());
    }
    Com<IMMDeviceCollection> all;
    if (FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, all.put()))) return out;
    UINT count = 0;
    all->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> d;
        if (FAILED(all->Item(i, d.put()))) continue;
        AudioDeviceInfo info;
        info.id = endpointId(d.get());
        info.name = endpointName(d.get());
        info.isDefault = !info.id.empty() && info.id == defaultId;
        out.push_back(std::move(info));
    }
#endif
    return out;
}

std::unique_ptr<AudioOutput> AudioOutput::open(AudioFormat format, Pull pull, LatencyChanged latency,
                                               const std::string& deviceId, audio::MixFormat kind) {
#if defined(_WIN32)
    return std::make_unique<WasapiOutput>(format, kind, std::move(pull), std::move(latency), deviceId);
#else
    (void)kind;
    (void)pull;
    (void)latency;
    (void)deviceId;
    return std::make_unique<NullAudioOutput>(format, "audio output is Windows only: the playback clock is the wall clock");
#endif
}

std::unique_ptr<AudioOutput> AudioOutput::forPlayback(PlaybackEngine& engine, const std::string& deviceId) {
    return open(
        engine.options().audio, [&engine](float* out, size_t frames) { return engine.pullAudio(out, frames); },
        [&engine](double seconds) { engine.setOutputLatency(seconds); }, deviceId, engine.mixFormat());
}

Result<std::vector<float>> captureDefaultOutput(double seconds, AudioFormat* format) {
#if defined(_WIN32)
    ComScope com;
    Com<IMMDeviceEnumerator> devices;
    HRESULT h = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 devices.putVoid());
    if (FAILED(h)) return makeError(hr("MMDeviceEnumerator", h));
    Com<IMMDevice> device;
    if (FAILED(h = devices->GetDefaultAudioEndpoint(eRender, eConsole, device.put()))) return makeError("no audio output device");
    Com<IAudioClient> client;
    if (FAILED(h = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid())))
        return makeError(hr("IAudioClient", h));
    WAVEFORMATEX* mix = nullptr;
    if (FAILED(h = client->GetMixFormat(&mix)) || !mix) return makeError(hr("GetMixFormat", h));
    struct FreeMix { WAVEFORMATEX* m; ~FreeMix() { CoTaskMemFree(m); } } freeMix{mix};
    const bool isFloat = mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                         (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                          IsEqualGUID(reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mix)->SubFormat, kFloatSubtype));
    if (!isFloat || mix->wBitsPerSample != 32) return makeError("the device's mix format is not 32-bit float");
    if (FAILED(h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, mix, nullptr)))
        return makeError(hr("loopback Initialize", h));
    Com<IAudioCaptureClient> capture;
    if (FAILED(h = client->GetService(__uuidof(IAudioCaptureClient), capture.putVoid())))
        return makeError(hr("IAudioCaptureClient", h));
    if (format) *format = AudioFormat{int(mix->nSamplesPerSec), int(mix->nChannels)};
    std::vector<float> out;
    const size_t want = size_t(seconds * mix->nSamplesPerSec) * mix->nChannels;
    out.reserve(want);
    client->Start();
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds + 1.0);
    while (out.size() < want && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        UINT32 packet = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            const size_t n = size_t(frames) * mix->nChannels;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) out.insert(out.end(), n, 0.0f);
            else out.insert(out.end(), reinterpret_cast<float*>(data), reinterpret_cast<float*>(data) + n);
            capture->ReleaseBuffer(frames);
        }
    }
    client->Stop();
    return out;
#else
    (void)seconds;
    (void)format;
    return makeError("loopback capture is Windows only");
#endif
}

#if defined(_WIN32)
namespace {
// QueryPerformanceCounter in 100 ns units: the time base WASAPI gives capture packets in.
uint64_t qpc100ns() {
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return uint64_t((long double)c.QuadPart * 1e7L / (long double)f.QuadPart);
}
} // namespace
#endif

Result<OutputSyncReport> measureOutputSync(double seconds, SyncListen listen) {
#if defined(_WIN32)
    if (listAudioDevices().empty()) return makeError("no audio output device");
    constexpr int kRate = 48000;
    constexpr int64_t kEvery = kRate / 2;  // a click every half second
    constexpr int kClickLen = 288;         // 6 ms of a 2 kHz burst, starting at full level (a sharp onset)
    const AudioFormat fmt{kRate, 2};
    struct Pulled { uint64_t at; int64_t samplesBefore; };
    std::mutex m;
    std::vector<Pulled> pulls;
    std::atomic<int64_t> total{0};
    std::atomic<double> latency{0};
    auto out = AudioOutput::open(
        fmt,
        [&](float* buf, size_t frames) {
            const uint64_t now = qpc100ns();
            const int64_t first = total.load();
            for (size_t i = 0; i < frames; ++i) {
                const int64_t k = first + int64_t(i), inClick = k % kEvery;
                const float v = (k >= kEvery && inClick < kClickLen)
                                    ? float(0.8 * std::sin(2 * 3.14159265358979 * 2000.0 * double(inClick) / kRate + 1.5707963))
                                    : 0.0f;
                buf[i * 2] = buf[i * 2 + 1] = v;
            }
            {
                std::lock_guard lock(m);
                pulls.push_back({now, first});
            }
            total += int64_t(frames);
            return frames;
        },
        [&](double s) { latency = s; });

    // What hears the clicks: a loopback of the same device, or the default microphone; each packet comes with the
    // time of its first sample.
    ComScope com;
    Com<IMMDeviceEnumerator> devices;
    HRESULT h = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 devices.putVoid());
    if (FAILED(h)) return makeError(hr("MMDeviceEnumerator", h));
    Com<IMMDevice> device;
    const bool mic = listen == SyncListen::Microphone;
    if (FAILED(h = devices->GetDefaultAudioEndpoint(mic ? eCapture : eRender, eConsole, device.put())))
        return makeError(mic ? "no microphone" : "no audio output device");
    Com<IAudioClient> client;
    if (FAILED(h = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid())))
        return makeError(hr("IAudioClient", h));
    WAVEFORMATEX* mix = nullptr;
    if (FAILED(h = client->GetMixFormat(&mix)) || !mix) return makeError(hr("GetMixFormat", h));
    struct FreeMix { WAVEFORMATEX* m; ~FreeMix() { CoTaskMemFree(m); } } freeMix{mix};
    if (mix->wBitsPerSample != 32) return makeError("the recording device's mix format is not 32-bit float");
    if (FAILED(h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, mic ? 0 : AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, mix,
                                      nullptr)))
        return makeError(hr(mic ? "microphone Initialize" : "loopback Initialize", h));
    std::string listener = endpointName(device.get());
    Com<IAudioCaptureClient> capture;
    if (FAILED(h = client->GetService(__uuidof(IAudioCaptureClient), capture.putVoid())))
        return makeError(hr("IAudioCaptureClient", h));
    const int capRate = int(mix->nSamplesPerSec), capCh = int(mix->nChannels);
    std::vector<uint64_t> onsets;  // time each click was heard
    bool inClick = false;
    int64_t quiet = 0;
    // A microphone hears the room too, so levels are judged on a 1 ms envelope (the RMS of the last 1 ms), never on
    // single samples, and the thresholds are set from the room's noise in the first 300 ms (before any click).
    double noiseSum = 0;
    int64_t noiseN = 0, seen = 0;
    float rise = 0.1f, fall = 0.01f, peak = 0.0f;
    int64_t quietBefore = 0;
    const int envLen = std::max(1, capRate / 1000);
    std::vector<float> envRing(size_t(envLen), 0.0f);
    double envSum = 0;
    size_t envPos = 0;
    client->Start();
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        UINT32 packet = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 qpc = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, &qpc))) break;
            const auto* f = reinterpret_cast<const float*>(data);
            for (UINT32 i = 0; i < frames; ++i) {
                const float x = (flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0f : f[size_t(i) * capCh];
                envSum += double(x) * x - double(envRing[envPos]) * envRing[envPos];
                envRing[envPos] = x;
                envPos = (envPos + 1) % envRing.size();
                const float v = float(std::sqrt(std::max(0.0, envSum) / envLen));
                if (seen++ < capRate * 3 / 10) {
                    noiseSum += double(v) * v;
                    ++noiseN;
                    if (seen == capRate * 3 / 10 && mic) {
                        const float rms = float(std::sqrt(noiseSum / std::max<int64_t>(1, noiseN)));
                        rise = std::max(0.01f, rms * 4);
                        fall = std::max(0.003f, rms * 2.5f);
                    }
                    continue;
                }
                peak = std::max(peak, v);
                // A click is a rise above `rise` after at least 100 ms under `fall`. The quiet run is kept from the
                // moment the level leaves `fall`, since an envelope climbs through the levels in between.
                if (v < fall) {
                    ++quiet;
                    if (quiet > capRate / 100) inClick = false;
                } else {
                    if (quiet > 0) quietBefore = quiet;
                    quiet = 0;
                    if (!inClick && v > rise && quietBefore > capRate / 30) {  // 33 ms under the floor
                        onsets.push_back(qpc + uint64_t(double(i) * 1e7 / capRate));
                        inClick = true;
                    }
                }
            }
            capture->ReleaseBuffer(frames);
        }
    }
    client->Stop();
    const AudioOutputStats st = out->stats();
    out.reset();
    if (st.nullDevice) return makeError("the output did not open: " + st.lastError);

    OutputSyncReport rep;
    rep.listener = listener;
    rep.output = st;
    rep.device = st.device;
    rep.reportedLatencyMs = latency.load() * 1000;
    std::vector<Pulled> p;
    {
        std::lock_guard lock(m);
        p = pulls;
    }
    if (p.size() > 1) rep.periodMs = double(p.back().at - p.front().at) / 1e4 / double(p.size() - 1);
    // The clock: sample k counts as heard at the first pull after which k + latency x rate samples were handed over.
    const int64_t latencySamples = int64_t(std::llround(latency.load() * kRate));
    auto predicted = [&](int64_t k) -> std::optional<uint64_t> {
        for (size_t i = 0; i + 1 < p.size(); ++i)
            if (p[i + 1].samplesBefore >= k + latencySamples) return p[i].at;
        return std::nullopt;
    };
    // Each onset belongs to the click whose predicted time is nearest.
    double sum = 0;
    for (const uint64_t heard : onsets) {
        double best = 1e18;
        for (int64_t k = kEvery; k < total.load(); k += kEvery)
            if (auto t = predicted(k)) {
                const double e = (double(heard) - double(*t)) / 1e4;  // ms
                if (std::fabs(e) < std::fabs(best)) best = e;
            }
        if (std::fabs(best) > 250) continue;  // not one of ours
        rep.errorsMs.push_back(best);
    }
    // The median, then the mean and worst of the clicks within 10 ms of it (a stray sound is counted, not used).
    if (!rep.errorsMs.empty()) {
        std::vector<double> sorted = rep.errorsMs;
        std::ranges::sort(sorted);
        const size_t mid = sorted.size() / 2;
        rep.medianErrorMs = sorted.size() % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2;
    }
    for (const double e : rep.errorsMs) {
        if (std::fabs(e - rep.medianErrorMs) > 10.0) {
            ++rep.outliers;
            continue;
        }
        ++rep.clicks;
        sum += e;
        rep.maxAbsErrorMs = std::max(rep.maxAbsErrorMs, std::fabs(e));
    }
    if (rep.clicks == 0) {
        char why[256];
        std::snprintf(why, sizeof why, "no click was heard by %s (loudest %.4f, needed %.4f, %zu rises)",
                      listener.c_str(), double(peak), double(rise), onsets.size());
        return makeError(why);
    }
    rep.meanErrorMs = sum / rep.clicks;
    return rep;
#else
    (void)seconds;
    return makeError("sync measurement is Windows only");
#endif
}

} // namespace qd

// Draft Core engine (Qassimz Draft) - WASAPI audio input capture + virtual test capture device.
#include "qd/audio/AudioCapture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#endif

namespace qd {

namespace {

namespace fs = std::filesystem;

constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kMinDb = -120.0f;

float linearToDb(float v) {
    if (v <= 1e-6f) return kMinDb;
    return std::max(kMinDb, 20.0f * std::log10(v));
}

void writeU16LE(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void writeU32LE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

void writeWavHeader(std::ofstream& out, int sampleRate, int channels, uint32_t dataBytes) {
    uint8_t hdr[44]{};
    std::memcpy(hdr + 0, "RIFF", 4);
    writeU32LE(hdr + 4, 36u + dataBytes);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    writeU32LE(hdr + 16, 16u);                                          // PCM fmt chunk size
    writeU16LE(hdr + 20, 1u);                                           // PCM integer
    writeU16LE(hdr + 22, static_cast<uint16_t>(channels));
    writeU32LE(hdr + 24, static_cast<uint32_t>(sampleRate));
    const uint16_t blockAlign = static_cast<uint16_t>(channels * 2);    // 16-bit PCM
    writeU32LE(hdr + 28, static_cast<uint32_t>(sampleRate) * blockAlign);
    writeU16LE(hdr + 32, blockAlign);
    writeU16LE(hdr + 34, 16u);                                          // bits per sample
    std::memcpy(hdr + 36, "data", 4);
    writeU32LE(hdr + 40, dataBytes);
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
}

bool isVirtualId(const std::string& id) {
    return id == "virtual:tone" || id == "virtual:silence";
}

#if defined(_WIN32)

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
    void reset() {
        if (m_p) {
            m_p->Release();
            m_p = nullptr;
        }
    }

private:
    T* m_p = nullptr;
};

class ComScope {
public:
    ComScope() : m_hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComScope() {
        if (SUCCEEDED(m_hr)) CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    HRESULT m_hr;
};

std::string hrText(const char* what, HRESULT h) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s failed (0x%08lX)", what, static_cast<unsigned long>(h));
    return buf;
}

std::string narrowUtf8(const wchar_t* w) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring widenUtf8(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

constexpr PROPERTYKEY kDeviceFriendlyName = {
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

constexpr GUID kFloatSubtype = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

std::string endpointId(IMMDevice* d) {
    LPWSTR id = nullptr;
    if (FAILED(d->GetId(&id)) || !id) return {};
    std::string s = narrowUtf8(id);
    CoTaskMemFree(id);
    return s;
}

std::string endpointName(IMMDevice* d) {
    Com<IPropertyStore> props;
    if (FAILED(d->OpenPropertyStore(STGM_READ, props.put()))) return {};
    PROPVARIANT v;
    PropVariantInit(&v);
    std::string name;
    if (SUCCEEDED(props->GetValue(kDeviceFriendlyName, &v)) && v.vt == VT_LPWSTR) name = narrowUtf8(v.pwszVal);
    PropVariantClear(&v);
    return name;
}

WAVEFORMATEXTENSIBLE makeFloatWaveFormat(int sampleRate, int channels) {
    WAVEFORMATEXTENSIBLE w{};
    w.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    w.Format.nChannels = static_cast<WORD>(channels);
    w.Format.nSamplesPerSec = static_cast<DWORD>(sampleRate);
    w.Format.wBitsPerSample = 32;
    w.Format.nBlockAlign = static_cast<WORD>(channels * 4);
    w.Format.nAvgBytesPerSec = w.Format.nSamplesPerSec * w.Format.nBlockAlign;
    w.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    w.Samples.wValidBitsPerSample = 32;
    w.dwChannelMask = channels == 1 ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
    w.SubFormat = kFloatSubtype;
    return w;
}

#endif // _WIN32

} // namespace

std::vector<CaptureDeviceInfo> audioCaptureDevices() {
    std::vector<CaptureDeviceInfo> out;
    bool hasRealDefault = false;

#if defined(_WIN32)
    ComScope com;
    Com<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                   enumerator.putVoid()))) {
        std::string defId;
        Com<IMMDevice> defDev;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, defDev.put())) && defDev) {
            defId = endpointId(defDev.get());
        }
        Com<IMMDeviceCollection> coll;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, coll.put())) && coll) {
            UINT count = 0;
            coll->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                Com<IMMDevice> dev;
                if (FAILED(coll->Item(i, dev.put())) || !dev) continue;
                CaptureDeviceInfo info;
                info.id = endpointId(dev.get());
                info.name = endpointName(dev.get());
                if (info.name.empty()) info.name = "Capture Device " + std::to_string(i + 1);
                info.isDefault = (!defId.empty() && info.id == defId);
                if (info.isDefault) hasRealDefault = true;
                info.isVirtual = false;
                Com<IAudioClient> client;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid())) && client) {
                    WAVEFORMATEX* mix = nullptr;
                    if (SUCCEEDED(client->GetMixFormat(&mix)) && mix) {
                        info.sampleRate = static_cast<int>(mix->nSamplesPerSec);
                        info.channels = std::clamp(static_cast<int>(mix->nChannels), 1, 2);
                        CoTaskMemFree(mix);
                    }
                }
                out.push_back(std::move(info));
            }
        }
    }
#endif

    // Deterministic built-in virtual capture devices (default off-Windows or on headless runners without a mic).
    CaptureDeviceInfo tone;
    tone.id = "virtual:tone";
    tone.name = "Virtual Test Microphone (440 Hz)";
    tone.isDefault = !hasRealDefault;
    tone.isVirtual = true;
    tone.sampleRate = 48000;
    tone.channels = 2;
    out.push_back(std::move(tone));

    CaptureDeviceInfo silence;
    silence.id = "virtual:silence";
    silence.name = "Virtual Silent Input";
    silence.isDefault = false;
    silence.isVirtual = true;
    silence.sampleRate = 48000;
    silence.channels = 2;
    out.push_back(std::move(silence));

    return out;
}

Json audioCaptureDevicesJson() {
    Json arr = Json::array();
    for (const auto& d : audioCaptureDevices()) {
        Json j = Json::object();
        j["id"] = d.id;
        j["name"] = d.name;
        j["isDefault"] = d.isDefault;
        j["isVirtual"] = d.isVirtual;
        j["sampleRate"] = d.sampleRate;
        j["channels"] = d.channels;
        arr.push(std::move(j));
    }
    return arr;
}

AudioCapture::~AudioCapture() { (void)stop(); }

Result<void> AudioCapture::setDevice(const std::string& deviceId) {
    if (!deviceId.empty()) {
        const auto devices = audioCaptureDevices();
        const bool found =
            std::any_of(devices.begin(), devices.end(), [&](const CaptureDeviceInfo& d) { return d.id == deviceId; });
        if (!found) return makeError("unknown audio capture device: '" + deviceId + "'");
    }
    std::lock_guard lk(m_mutex);
    m_selectedDevice = deviceId;
    return {};
}

std::string AudioCapture::device() const {
    std::lock_guard lk(m_mutex);
    return m_selectedDevice;
}

Result<void> AudioCapture::start(const CaptureConfig& inputCfg) {
    if (isActive()) return makeError("audio capture is already running");

    CaptureConfig cfg = inputCfg;
    if (cfg.sampleRate <= 0) cfg.sampleRate = 48000;
    if (cfg.channels <= 0) cfg.channels = 1;
    if (cfg.sampleRate < 8000 || cfg.sampleRate > 192000)
        return makeError("capture sample rate must be between 8000 and 192000 Hz");
    if (cfg.channels < 1 || cfg.channels > 2) return makeError("capture channels must be 1 (mono) or 2 (stereo)");

    {
        std::lock_guard lk(m_mutex);
        if (cfg.deviceId.empty()) cfg.deviceId = m_selectedDevice;
    }

    const auto devices = audioCaptureDevices();
    const CaptureDeviceInfo* chosen = nullptr;
    if (cfg.deviceId.empty()) {
        for (const auto& d : devices) {
            if (d.isDefault) {
                chosen = &d;
                break;
            }
        }
        if (!chosen && !devices.empty()) chosen = &devices.front();
    } else {
        for (const auto& d : devices) {
            if (d.id == cfg.deviceId) {
                chosen = &d;
                break;
            }
        }
    }
    if (!chosen) return makeError("unknown audio capture device: '" + cfg.deviceId + "'");
    cfg.deviceId = chosen->id;

    // Open and initialize WAV header up front if recording to disk.
    std::ofstream wavFile;
    if (!cfg.outputWavPath.empty()) {
        std::error_code ec;
        fs::path p(cfg.outputWavPath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
        wavFile.open(p, std::ios::binary | std::ios::trunc);
        if (!wavFile) return makeError("cannot open output WAV file: " + cfg.outputWavPath);
        writeWavHeader(wavFile, cfg.sampleRate, cfg.channels, 0);
        if (!wavFile.good()) return makeError("failed writing WAV header: " + cfg.outputWavPath);
    }

    {
        std::lock_guard lk(m_mutex);
        m_wav = std::move(wavFile);
        m_wavDataBytes = 0;
        m_status = CaptureStatus{};
        m_status.active = true;
        m_status.recording = !cfg.outputWavPath.empty();
        m_status.isVirtual = chosen->isVirtual;
        m_status.deviceId = chosen->id;
        m_status.deviceName = chosen->name;
        m_status.outputPath = cfg.outputWavPath;
        m_status.sampleRate = cfg.sampleRate;
        m_status.channels = cfg.channels;
        m_status.channelPeaks.assign(static_cast<size_t>(cfg.channels), 0.0f);
    }
    m_livePeak.store(0.0f, std::memory_order_relaxed);
    m_stop.store(false, std::memory_order_relaxed);

    if (chosen->isVirtual || isVirtualId(cfg.deviceId)) {
        m_thread = std::thread(&AudioCapture::runVirtual, this, cfg);
    } else {
#if defined(_WIN32)
        m_thread = std::thread(&AudioCapture::runWasapi, this, cfg);
#else
        std::lock_guard lk(m_mutex);
        finalizeWavLocked();
        m_status.active = false;
        m_status.recording = false;
        return makeError("WASAPI capture is only available on Windows");
#endif
    }
    return {};
}

Result<CaptureStatus> AudioCapture::stop() {
    m_stop.store(true, std::memory_order_relaxed);
    if (m_thread.joinable()) m_thread.join();

    std::lock_guard lk(m_mutex);
    finalizeWavLocked();
    m_status.active = false;
    m_status.recording = false;
    m_livePeak.store(0.0f, std::memory_order_relaxed);
    return m_status;
}

bool AudioCapture::isActive() const {
    std::lock_guard lk(m_mutex);
    return m_status.active;
}

float AudioCapture::peakLevel() const { return m_livePeak.load(std::memory_order_relaxed); }

CaptureStatus AudioCapture::status() const {
    std::lock_guard lk(m_mutex);
    return m_status;
}

Json AudioCapture::statusJson() const {
    CaptureStatus s = status();
    Json j = Json::object();
    j["active"] = s.active;
    j["recording"] = s.recording;
    j["isVirtual"] = s.isVirtual;
    j["deviceId"] = s.deviceId;
    j["deviceName"] = s.deviceName;
    j["outputPath"] = s.outputPath;
    j["sampleRate"] = s.sampleRate;
    j["channels"] = s.channels;
    j["durationSec"] = s.durationSec;
    j["framesCaptured"] = Json(s.framesCaptured);
    j["peakLevel"] = s.peakLevel;
    j["rmsLevel"] = s.rmsLevel;
    j["peakDb"] = s.peakDb;
    j["rmsDb"] = s.rmsDb;
    Json cp = Json::array();
    for (float p : s.channelPeaks) cp.push(p);
    j["channelPeaks"] = std::move(cp);
    j["lastError"] = s.lastError;
    return j;
}

void AudioCapture::finalizeWavLocked() {
    if (!m_wav.is_open()) return;
    const uint32_t dataBytes =
        m_wavDataBytes > 0xFFFFF000ULL ? 0xFFFFF000U : static_cast<uint32_t>(m_wavDataBytes);
    uint8_t u32[4];
    writeU32LE(u32, 36u + dataBytes);
    m_wav.seekp(4, std::ios::beg);
    m_wav.write(reinterpret_cast<const char*>(u32), 4);
    writeU32LE(u32, dataBytes);
    m_wav.seekp(40, std::ios::beg);
    m_wav.write(reinterpret_cast<const char*>(u32), 4);
    m_wav.flush();
    m_wav.close();
}

void AudioCapture::ingestInterleavedFloat(const float* samples, size_t frames, int channels, int sampleRate) {
    if (!samples || frames == 0 || channels <= 0) return;
    std::vector<float> chPeaks(static_cast<size_t>(channels), 0.0f);
    double sumSq = 0.0;
    float maxPeak = 0.0f;

    std::vector<int16_t> pcm16;
    const size_t total = frames * static_cast<size_t>(channels);
    pcm16.resize(total);
    for (size_t i = 0; i < total; ++i) {
        const float v = std::clamp(samples[i], -1.0f, 1.0f);
        const float av = std::abs(v);
        const size_t ch = i % static_cast<size_t>(channels);
        if (av > chPeaks[ch]) chPeaks[ch] = av;
        if (av > maxPeak) maxPeak = av;
        sumSq += static_cast<double>(v) * static_cast<double>(v);
        const long q = std::lround(static_cast<double>(v) * 32767.0);
        pcm16[i] = static_cast<int16_t>(std::clamp(q, -32768L, 32767L));
    }

    const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(total)));
    m_livePeak.store(maxPeak, std::memory_order_relaxed);

    std::lock_guard lk(m_mutex);
    if (m_wav.is_open()) {
        const size_t bytes = pcm16.size() * sizeof(int16_t);
        m_wav.write(reinterpret_cast<const char*>(pcm16.data()), static_cast<std::streamsize>(bytes));
        m_wavDataBytes += bytes;
    }
    m_status.framesCaptured += frames;
    m_status.durationSec = static_cast<double>(m_status.framesCaptured) / static_cast<double>(sampleRate);
    m_status.peakLevel = maxPeak;
    m_status.rmsLevel = rms;
    m_status.peakDb = linearToDb(maxPeak);
    m_status.rmsDb = linearToDb(rms);
    m_status.channelPeaks = std::move(chPeaks);
}

void AudioCapture::runVirtual(CaptureConfig cfg) {
    const int sr = cfg.sampleRate;
    const int ch = cfg.channels;
    const bool silent = (cfg.deviceId == "virtual:silence");
    const size_t blockFrames = static_cast<size_t>(std::max(1, sr / 100)); // 10 ms blocks
    const auto blockDur = std::chrono::milliseconds(10);
    std::vector<float> buf(blockFrames * static_cast<size_t>(ch), 0.0f);
    double phase = 0.0;
    const double phaseStep = kTwoPi * static_cast<double>(cfg.virtualFrequencyHz) / static_cast<double>(sr);
    auto nextWake = std::chrono::steady_clock::now();

    while (!m_stop.load(std::memory_order_relaxed)) {
        if (silent) {
            std::fill(buf.begin(), buf.end(), 0.0f);
        } else {
            for (size_t i = 0; i < blockFrames; ++i) {
                const float s = cfg.virtualAmplitude * static_cast<float>(std::sin(phase));
                phase += phaseStep;
                if (phase >= kTwoPi) phase -= kTwoPi;
                for (int c = 0; c < ch; ++c) buf[i * static_cast<size_t>(ch) + static_cast<size_t>(c)] = s;
            }
        }
        ingestInterleavedFloat(buf.data(), blockFrames, ch, sr);
        nextWake += blockDur;
        std::this_thread::sleep_until(nextWake);
    }
}

#if defined(_WIN32)
void AudioCapture::runWasapi(CaptureConfig cfg) {
    ComScope com;
    auto failNote = [&](const std::string& msg) {
        std::lock_guard lk(m_mutex);
        m_status.lastError = msg;
        m_status.active = false;
        m_status.recording = false;
    };

    Com<IMMDeviceEnumerator> enumerator;
    HRESULT h = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 enumerator.putVoid());
    if (FAILED(h)) {
        failNote(hrText("MMDeviceEnumerator", h));
        return;
    }

    Com<IMMDevice> device;
    h = cfg.deviceId.empty() ? enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, device.put())
                             : enumerator->GetDevice(widenUtf8(cfg.deviceId).c_str(), device.put());
    if (FAILED(h) || !device) {
        failNote(hrText("GetCaptureDevice", h));
        return;
    }

    Com<IAudioClient> client;
    if (FAILED(h = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.putVoid())) || !client) {
        failNote(hrText("IAudioClient", h));
        return;
    }

    WAVEFORMATEXTENSIBLE wf = makeFloatWaveFormat(cfg.sampleRate, cfg.channels);
    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                        AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    const REFERENCE_TIME bufferHns = 400000; // 40 ms shared-mode capture buffer
    if (FAILED(h = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferHns, 0, &wf.Format, nullptr))) {
        failNote(hrText("IAudioClient::Initialize", h));
        return;
    }

    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ready) {
        failNote("CreateEventW failed");
        return;
    }
    struct CloseEvent {
        HANDLE e;
        ~CloseEvent() { CloseHandle(e); }
    } closeReady{ready};

    if (FAILED(h = client->SetEventHandle(ready))) {
        failNote(hrText("SetEventHandle", h));
        return;
    }

    Com<IAudioCaptureClient> capture;
    if (FAILED(h = client->GetService(__uuidof(IAudioCaptureClient), capture.putVoid())) || !capture) {
        failNote(hrText("IAudioCaptureClient", h));
        return;
    }

    if (FAILED(h = client->Start())) {
        failNote(hrText("IAudioClient::Start", h));
        return;
    }

    std::vector<float> silenceBuf;
    while (!m_stop.load(std::memory_order_relaxed)) {
        WaitForSingleObject(ready, 25);
        UINT32 packetFrames = 0;
        while (!m_stop.load(std::memory_order_relaxed) && SUCCEEDED(capture->GetNextPacketSize(&packetFrames)) &&
               packetFrames > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD pktFlags = 0;
            HRESULT gh = capture->GetBuffer(&data, &frames, &pktFlags, nullptr, nullptr);
            if (FAILED(gh)) break;
            if (frames > 0) {
                if ((pktFlags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                    silenceBuf.assign(static_cast<size_t>(frames) * static_cast<size_t>(cfg.channels), 0.0f);
                    ingestInterleavedFloat(silenceBuf.data(), frames, cfg.channels, cfg.sampleRate);
                } else {
                    ingestInterleavedFloat(reinterpret_cast<const float*>(data), frames, cfg.channels, cfg.sampleRate);
                }
            }
            capture->ReleaseBuffer(frames);
        }
    }

    client->Stop();
}
#endif // _WIN32

} // namespace qd

#pragma once
// Draft Core engine (Qassimz Draft) - media I/O interfaces. Backends: FFmpeg (default). Other backends
// (e.g. platform hardware decoders, RAW camera SDKs) implement the same interfaces.
#include <memory>
#include <string>
#include <vector>

#include "qd/audio/AudioBuffer.h"
#include "qd/core/Result.h"
#include "qd/core/Time.h"
#include "qd/image/Image.h"

namespace qd {

struct MediaInfo {
    std::string path;
    Time duration;
    bool hasVideo = false;
    int width = 0, height = 0;
    FrameRate frameRate;
    std::string videoCodec;
    bool hasAudio = false;
    int sampleRate = 0, channels = 0;
    std::string audioCodec;
    // Stills (PNG, JPEG, TIFF, WebP, EXR...): one frame, shown for any time; default clip length 5 s.
    bool isStill = false;
    int bitDepth = 8;                 // per channel of the source
    bool sceneLinear = false;         // EXR etc.: values are already linear light
    std::string colorPrimaries;       // "bt709", "bt2020", ...
    std::string colorTransfer;        // "bt709", "smpte2084" (PQ), "arib-std-b67" (HLG), ...
    std::vector<uint8_t> iccProfile;  // embedded ICC profile (photos), applied on decode
    std::string videoDecoder;         // what decodes the video: "h264" (CPU) or "h264 (d3d11va)" (GPU)
};

// ---- hardware video decode / encode
// Decode: D3D11VA / DXVA2 (any GPU on Windows), NVDEC (cuda), VAAPI (Linux), VideoToolbox (macOS).
// Encode: NVENC, AMD AMF, Intel QuickSync, Media Foundation (Windows), VideoToolbox.
// Decode, per file: Auto uses the GPU only where it beats the CPU (autoPrefersGpuDecode), On always tries
// the GPU, Off never does. Encode: Auto and On try GPU encoders first. Any GPU failure falls back to the
// CPU, so every mode is always safe.
enum class HardwareMode { Auto, Off, On };
void setHardwareDecoding(HardwareMode mode); // affects readers opened afterwards
HardwareMode hardwareDecoding();

// What a file needs to decode, for the Auto decode policy.
struct DecodeCase {
    std::string codec;      // FFmpeg decoder name: "h264", "hevc", "av1", "vp9", "prores"...
    int width = 0, height = 0;
    int bitDepth = 8;
    bool chromaFull = false; // 4:2:2 or 4:4:4 (most GPU decoders only do 4:2:0)
};
// Auto decode policy. Copying a GPU frame back to memory costs about as much as decoding light H.264 on a
// few CPU cores, so the GPU only pays off for heavy streams: HEVC / AV1 / VP9 from 720p up, 10-bit, H.264
// above 1440p, or any GPU-decodable stream when the CPU has fewer than 4 cores. Pure function (tested).
bool autoPrefersGpuDecode(const DecodeCase& c, unsigned physicalCores);
struct HardwareCapabilities {
    std::vector<std::string> decodeDevices; // device types that opened on this machine ("d3d11va", "cuda"...)
    std::vector<std::string> encoders;      // hardware encoders that opened here ("h264_amf", "hevc_nvenc"...)
};
HardwareCapabilities hardwareCapabilities(); // probed once, then cached

class MediaReader {
public:
    virtual ~MediaReader() = default;
    virtual const MediaInfo& info() const = 0;
    // Frame displayed at media time t (seconds from start). Seeks as needed.
    virtual Result<ConstImagePtr> videoFrame(Time t) = 0;
    // Reads `frames` audio frames starting at media time `start`, converted to `fmt`.
    // Missing samples (before start / after end) are zero-filled.
    virtual Result<AudioBuffer> audio(Time start, size_t frames, AudioFormat fmt) = 0;
};

struct EncodeSettings {
    int width = 1920, height = 1080;
    FrameRate frameRate;
    // A codec family ("h264", "hevc", "av1": the best encoder available is picked, GPU first when
    // `hardware` is Auto) or an exact FFmpeg encoder name ("libx264", "h264_nvenc", "mpeg4"...).
    std::string videoCodec = "h264";
    HardwareMode hardware = HardwareMode::Auto;
    bool allowGpl = true;  // libx264/libx265 may be picked (GPL: not for closed commercial builds)
    int64_t videoBitrate = 8'000'000;
    int crf = 20;                         // quality (x264 CRF scale; mapped to each encoder's own quality setting)
    std::string preset = "veryfast";
    bool withAudio = true;
    AudioFormat audioFormat;
    int64_t audioBitrate = 192'000;
    int gop = 0;  // keyframe interval in frames; 0 = 2 seconds. Proxies use short GOPs for fast seeking.
};

class MediaWriter {
public:
    virtual ~MediaWriter() = default;
    virtual Result<void> writeVideo(const Image& frame) = 0;
    virtual Result<void> writeAudio(const AudioBuffer& samples) = 0;
    virtual Result<void> finish() = 0;
    virtual std::string encoderName() const { return {}; } // the FFmpeg encoder actually used
    virtual bool encoderIsHardware() const { return false; } // true when it encodes on the GPU
};

// Still-image export: format from the extension.
//   .png (8/16 bit, alpha)  .jpg/.jpeg  .tif/.tiff (8/16 bit, alpha)  .webp  .exr (32-bit float, scene linear)
//   .psd (single layer; use psd::save for layered documents)
struct ImageWriteOptions {
    int quality = 92;  // JPEG / WebP, 1..100
    int bitDepth = 8;  // PNG / TIFF: 8 or 16 (EXR is always float)
};
Result<void> writeImage(const Image& image, const std::string& path, const ImageWriteOptions& options = {});

bool mediaBackendAvailable();
Result<std::unique_ptr<MediaReader>> openMediaReader(const std::string& path);
Result<std::unique_ptr<MediaWriter>> createMediaWriter(const std::string& path, const EncodeSettings& settings);

} // namespace qd

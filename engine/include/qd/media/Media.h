#pragma once
// Draft Core engine (EffectDraft Suite) - media I/O interfaces. Backends: FFmpeg (default). Other backends
// (e.g. platform hardware decoders, RAW camera SDKs) implement the same interfaces.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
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
    // Stills opened by the qcore image readers (qd/media/StillImage.h):
    std::string imageFormat;          // "png", "jpeg", "tiff", "webp", "psd", "kra"...; empty otherwise
    int orientation = 1;              // EXIF orientation as stored (1..8); the pixels are already upright
    Rational fileRate{0};             // Interpret Footage: the file's own rate, where frameRate is another; else 0
    std::string interpretation;       // Interpret Footage: how it is read when not as the file says ("" when so)
    std::string metadataJson;         // the file's XMP as a qcore::metadata packet; empty when none
};

// ---- hardware video decode / encode
// Decode: D3D11VA / DXVA2 (any GPU on Windows), NVDEC (cuda), VAAPI (Linux), VideoToolbox (macOS).
// Encode: NVENC, AMD AMF, Intel QuickSync, Media Foundation (Windows), VideoToolbox.
// Decode, per file: Auto uses the GPU only where it beats the CPU on this machine (measured once per kind of
// stream, see "Decode calibration" below), On always tries the GPU, Off never does. Encode: Auto and On try GPU encoders first. Any GPU failure falls back to the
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
// Fallback when a stream can't be measured (too short, a still): GPU decoders only on CPUs with fewer than 4
// cores. Pure function (tested).
bool autoPrefersGpuDecode(const DecodeCase& c, unsigned physicalCores);

// ---- Decode calibration
// GPUs differ too much for one rule: on an RX 580 the copy of each frame back to memory makes d3d11va 3x
// slower than 4 CPU cores, while NVDEC, QuickSync or VideoToolbox may win easily - and HEVC 10-bit or AV1 can
// overwhelm a CPU. So the first time Auto meets a kind of stream (codec, height class, bit depth, chroma,
// GPU decoder) it decodes a few frames both ways and keeps the faster. Choices are kept for this machine
// in a small JSON file and reused; they reset when the CPU or GPU changes.
struct DecodeChoice {
    std::string key;     // "hevc 2160p 10-bit 4:2:0 d3d11va"
    bool gpu = false;    // the GPU decoder won
    double cpuFps = 0, gpuFps = 0;
};
std::string decodeCalibrationKey(const DecodeCase& c, const std::string& gpuDecoder);
std::optional<DecodeChoice> findDecodeChoice(const std::string& key);
void recordDecodeChoice(const DecodeChoice& choice);
std::vector<DecodeChoice> decodeChoices();
void resetDecodeCalibration();
// Where choices are kept. Default: %LOCALAPPDATA%\QassimzDraft (Windows), ~/Library/Caches/QassimzDraft
// (macOS), $XDG_CACHE_HOME or ~/.cache/qassimz-draft (Linux), file decode-calibration.json. "" keeps them in
// memory only (tests).
void setDecodeCalibrationFile(const std::string& path);
std::string decodeCalibrationFile();
struct HardwareCapabilities {
    std::vector<std::string> decodeDevices; // device types that opened on this machine ("d3d11va", "cuda"...)
    std::vector<std::string> encoders;      // hardware encoders that opened here ("h264_amf", "hevc_nvenc"...)
};
HardwareCapabilities hardwareCapabilities(); // probed once, then cached

// ---- smart rendering (export copies untouched frames from the source, no decode / encode)
// Copying is only done for codecs whose frames stand alone (ProRes, DNxHR), between streams that a decoder
// cannot tell apart: same codec, profile, size, alpha, scan and colour tags.
struct CompressedFormat {
    std::string codec;        // FFmpeg codec id name: "prores", "dnxhd", ...
    uint32_t tag = 0;         // container fourcc (for ProRes it is the profile: apco apcs apcn apch ap4h ap4x)
    int width = 0, height = 0;
    bool alpha = false;
    bool progressive = true;
    std::string color;        // "primaries/transfer/matrix/range"
    int dnxCid = 0;           // DNxHD/HR compression id (its profile)
    bool intraOnly = false;
    bool matches(const CompressedFormat& o) const;
};
struct CompressedFrame {
    std::vector<uint8_t> data;
    bool keyframe = true;
};

// What a thread that asks for frames wants of them, for as long as the wish stands: every reader it asks meanwhile sees it,
// through whatever stands between them (a renderer, a nested sequence). Without one a reader decodes to the frame that was
// asked for and gives exactly that. One wish belongs to one thread.
class FrameWish {
public:
    FrameWish() : m_before(s_now) { s_now = this; }
    ~FrameWish() { s_now = m_before; }
    FrameWish(const FrameWish&) = delete;
    FrameWish& operator=(const FrameWish&) = delete;
    static FrameWish* now() { return s_now; }

    // Asked between two decoded frames, and from another thread that waits for this one's place: it must be quick, take no
    // lock and be safe to call from anywhere. False: the reader stops where it is (the next one goes on from there), gives
    // an error, and `givenUp` says so.
    std::function<bool()> stillWanted;
    // Something to look at now rather than the frame itself later: where that would take long, the nearest frame that is at
    // hand or the key frame before it. `approximate` says that it was so. What is no nearer than `within` seconds is of no
    // use, and given up.
    bool glimpse = false;
    double within = 1e18;
    std::function<void()> onApproximate;  // called once, as soon as it is known that it will be, with no lock of a reader held

    bool givenUp = false;
    bool approximate = false;
    double offBy = 0;  // the picture's time less the one asked for, in the file's seconds: the farthest of all that were given

    void willApproximate() {
        if (const auto tell = std::exchange(onApproximate, nullptr)) tell();
    }
    bool wanted() const { return !stillWanted || stillWanted(); }
    bool exact() const { return !givenUp && !approximate; }
    static bool keepable() { return !s_now || s_now->exact(); }  // what is made now is what was asked for: caches may have it

private:
    static thread_local FrameWish* s_now;
    FrameWish* m_before;
};

class MediaReader {
public:
    virtual ~MediaReader() = default;
    virtual const MediaInfo& info() const = 0;
    // Frame displayed at media time t (seconds from start). Seeks as needed.
    virtual Result<ConstImagePtr> videoFrame(Time t) = 0;
    // The frame for a window that shows it at `width` x `height`, smaller than it is: a reader that can make it at that
    // size from the start does, in a fraction of the time; another gives the whole frame, and the caller resizes it.
    virtual Result<ConstImagePtr> videoFrameAt(Time t, [[maybe_unused]] int width, [[maybe_unused]] int height) { return videoFrame(t); }
    // Soon asked for: a reader that has to go somewhere for it goes now, and nobody else waits meanwhile.
    virtual void prepare(Time) {}
    // Reads `frames` audio frames starting at media time `start`, converted to `fmt`.
    // Missing samples (before start / after end) are zero-filled.
    virtual Result<AudioBuffer> audio(Time start, size_t frames, AudioFormat fmt) = 0;
    // Smart rendering: the video stream's coding, and the compressed frame shown at media time t (which must
    // fall exactly on a frame). Readers that cannot do it say so.
    virtual Result<CompressedFormat> compressedFormat() { return makeError("not supported"); }
    virtual Result<CompressedFrame> compressedVideo(Time) { return makeError("not supported"); }
};

#if defined(QD_DEVELOPMENT_GPL_ENCODERS)
inline constexpr bool kGplEncodersByDefault = true;   // development build only: never shipped
#else
inline constexpr bool kGplEncodersByDefault = false;
#endif

// What an exported file declares it holds. The render path is 8-bit RGBA, Rec.709 primaries, display-encoded, so
// the defaults are exactly that and the writer refuses anything it cannot fill (FFmpegWriter::open). These are
// separate types from qd::color's working-space ones on purpose: they are what a container can declare, not what a
// colour transform can target.
enum class EncodePrimaries { Rec709, Rec2020, DisplayP3 };
enum class EncodeTransfer { BT709, BT1886, SRGB, PQ, HLG, Linear };
enum class EncodeMatrix { BT709, BT2020NCL };
enum class EncodeRange { Limited, Full };

struct EncodeSettings {
    int width = 1920, height = 1080;
    FrameRate frameRate;
    // A codec family ("h264", "hevc", "av1": the best encoder available is picked, GPU first when
    // `hardware` is Auto) or an exact FFmpeg encoder name ("libx264", "h264_nvenc", "mpeg4"...).
    std::string videoCodec = "h264";
    HardwareMode hardware = HardwareMode::Auto;
    // libx264/libx265 (GPL) only when the caller says so: never in closed commercial builds (sdk draft.h).
    // The one exception is the development build option QD_DEVELOPMENT_GPL_ENCODERS (off by default), for Linux
    // test builds that link a distribution's FFmpeg, which is GPL already and has no LGPL H.264 encoder.
    bool allowGpl = kGplEncodersByDefault;
    // Write the picture through the separate GPL encoder process (encoder-gpl/) instead of an encoder in this
    // build. The engine never links that program: it starts it, writes frames into a pipe and reads a file back.
    // Off unless a caller asks, and refused with a reason when the program is not here - never a quiet fallback to
    // another encoder under the same name.
    bool useExternalEncoder = false;
    int64_t videoBitrate = 8'000'000;
    int crf = 20;                         // quality (x264 CRF scale; mapped to each encoder's own quality setting)
    // How the bits are given out: by quality (crf above, whatever size that comes to), or by a rate the person sets -
    // the same in every second (Constant), or more where the picture needs it (Variable, up to maxBitrate).
    enum class RateControl { Quality, Constant, Variable };
    RateControl rateControl = RateControl::Quality;
    int64_t targetBitrate = 10'000'000;  // bits a second, for Constant and Variable
    int64_t maxBitrate = 12'000'000;     // for Variable; never under the target
    std::string preset = "veryfast";
    bool withAudio = true;
    AudioFormat audioFormat;
    int64_t audioBitrate = 192'000;
    int audioSampleRate = 0;  // the file's own rate and channels; 0 = the sound as it comes (audioFormat)
    int audioChannels = 0;
    std::map<std::string, std::string> metadata;  // written into the file: title, artist, copyright, comment ...
    int level = 0;  // H.264 and HEVC, times ten (41 = 4.1); 0 = as the size and the rate need
    int gop = 0;  // keyframe interval in frames; 0 = 2 seconds. Proxies use short GOPs for fast seeking.
    // Codec profile. ProRes ("prores_ks"): proxy | lt | standard | hq (default) | 4444 | 4444xq.
    // DNxHR ("dnxhd"): dnxhr_lb | dnxhr_sq | dnxhr_hq (default) | dnxhr_hqx | dnxhr_444.
    std::string profile;
    // What the file says it holds, and how the pixels are coded. Before this existed the writer tagged every stream
    // BT.709 / MPEG range no matter what, so the tags were a constant rather than a property of the export.
    EncodePrimaries primaries = EncodePrimaries::Rec709;
    EncodeTransfer transfer = EncodeTransfer::BT709;
    EncodeMatrix matrix = EncodeMatrix::BT709;
    EncodeRange range = EncodeRange::Limited;
    // Bits per channel the encoder is given. 8 is what the render path produces; 10 and 12 are honoured when the
    // encoder has a pixel format of that depth (ProRes and DNxHR always run at 10 or 12), and refused when it has
    // none, rather than handing it 8-bit data under a 10-bit name.
    int bitDepth = 8;
    // What nothing covers stays see-through in the file, where the coding can hold that (GIF, animated PNG, ProRes 4444,
    // CineForm, VP9); another coding gets the background as before. MediaWriter::keepsAlpha says which it was.
    bool alpha = false;
    bool ditherAlpha = false;  // a GIF, which has no half-clear pixels, shows them as a pattern
    // Audio only: every channel in a file of its own beside the name asked for (name_L, name_R).
    bool separateChannels = false;

    // Audio-only export: the file holds a sound stream and no picture at all (an MP3, WAV, M4A, FLAC, Opus or
    // AIFF). `audioCodec` is the FFmpeg encoder; `withAudio` is ignored (there is nothing else to write).
    bool audioOnly = false;
    // The audio encoder, by FFmpeg name: "aac", "libmp3lame", "flac", "libopus", "libvorbis", "pcm_s16le",
    // "pcm_s16be", "pcm_s24le". A name this build has no encoder for is an error, never another coding.
    std::string audioCodec = "aac";
    // The container, by FFmpeg muxer name: "mp4", "mov", "ipod" (an Apple .m4v/.m4a), "matroska", "webm",
    // "avi", "mpegts", "mxf", "mp3", "wav", "flac", "opus", "aiff". Empty = chosen from the file name,
    // which is wrong for .m4v (FFmpeg reads that extension as raw MPEG-4 video), so a caller that wants an
    // Apple .m4v names "ipod".
    std::string container;
};

// A picture in the form its writer encodes, made ahead of its turn.
struct PreparedFrame {
    virtual ~PreparedFrame() = default;
};

class MediaWriter {
public:
    virtual ~MediaWriter() = default;
    virtual Result<void> writeVideo(const Image& frame) = 0;
    // The same in two steps: the picture is prepared on any thread, several at once, and written in its turn. A writer that
    // cannot answers null, and takes the picture itself.
    virtual Result<std::shared_ptr<PreparedFrame>> prepareVideo(const Image&) { return std::shared_ptr<PreparedFrame>(); }
    virtual Result<void> writePrepared(PreparedFrame&) { return makeError("not supported"); }
    virtual Result<void> writeAudio(const AudioBuffer& samples) = 0;
    virtual Result<void> finish() = 0;
    virtual std::string encoderName() const { return {}; } // the FFmpeg encoder actually used
    // Smart rendering: what the video stream is coded as, and writing a compressed frame (from a source of a
    // matching format) in place of an encoded one.
    virtual CompressedFormat videoFormat() const { return {}; }
    virtual bool keepsAlpha() const { return false; }  // EncodeSettings::alpha was asked for and this coding holds it
    virtual Result<void> writeVideoPacket(const CompressedFrame&) { return makeError("not supported"); }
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
// JSON: {"backend":"ffmpeg","libraries":{"avcodec":{"licence","gpl","nonfree"},...}} as the linked libraries
// report it at run time ({"backend":"none"} without FFmpeg). Read by the licence gate.
std::string mediaBackendLicenceJson();
Result<std::unique_ptr<MediaReader>> openMediaReader(const std::string& path);
Result<std::unique_ptr<MediaWriter>> createMediaWriter(const std::string& path, const EncodeSettings& settings);

} // namespace qd

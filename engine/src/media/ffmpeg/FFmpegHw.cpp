// Draft Core engine (EffectDraft Suite) - FFmpeg hardware acceleration helpers (see FFmpegHw.h).
#include "FFmpegHw.h"

extern "C" {
#include <limits>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <libavutil/pixdesc.h>
}

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <set>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>

#include "FFmpegCommon.h"
#include "qd/core/Log.h"

namespace qd {
namespace {
std::atomic<HardwareMode> g_decodeMode{HardwareMode::Auto};
}

void setHardwareDecoding(HardwareMode mode) { g_decodeMode = mode; }
HardwareMode hardwareDecoding() { return g_decodeMode.load(); }

namespace ffhw {
namespace {

std::mutex g_devMutex;
std::map<AVHWDeviceType, AVBufferRef*> g_devices; // process lifetime (drivers dislike repeated init)

bool isHwFormat(AVPixelFormat f) {
    const AVPixFmtDescriptor* d = av_pix_fmt_desc_get(f);
    return d && (d->flags & AV_PIX_FMT_FLAG_HWACCEL);
}

AVPixelFormat pickFormat(AVCodecContext* ctx, const AVPixelFormat* fmts) {
    const auto want = static_cast<AVPixelFormat>(reinterpret_cast<intptr_t>(ctx->opaque));
    for (const AVPixelFormat* p = fmts; *p != AV_PIX_FMT_NONE; ++p)
        if (*p == want) return *p;
    // This stream can't be decoded on the GPU (e.g. 4:2:2 10-bit H.264): first software format.
    for (const AVPixelFormat* p = fmts; *p != AV_PIX_FMT_NONE; ++p)
        if (!isHwFormat(*p)) return *p;
    return fmts[0];
}

std::vector<AVPixelFormat> supportedPixFmts(const AVCodec* codec) {
    std::vector<AVPixelFormat> out;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void* cfg = nullptr;
    int n = 0;
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_PIX_FORMAT, 0, &cfg, &n) >= 0 && cfg)
        for (int i = 0; i < n; ++i) out.push_back(static_cast<const AVPixelFormat*>(cfg)[i]);
#else
    if (codec->pix_fmts)
        for (const AVPixelFormat* p = codec->pix_fmts; *p != AV_PIX_FMT_NONE; ++p) out.push_back(*p);
#endif
    return out;
}

std::vector<AVSampleFormat> supportedSampleFmts(const AVCodec* codec) {
    std::vector<AVSampleFormat> out;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void* cfg = nullptr;
    int n = 0;
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0, &cfg, &n) >= 0 && cfg)
        for (int i = 0; i < n; ++i) out.push_back(static_cast<const AVSampleFormat*>(cfg)[i]);
#else
    if (codec->sample_fmts)
        for (const AVSampleFormat* p = codec->sample_fmts; *p != AV_SAMPLE_FMT_NONE; ++p) out.push_back(*p);
#endif
    return out;
}

std::vector<int> supportedRates(const AVCodec* codec) {
    std::vector<int> out;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void* cfg = nullptr;
    int n = 0;
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_RATE, 0, &cfg, &n) >= 0 && cfg)
        for (int i = 0; i < n; ++i) out.push_back(static_cast<const int*>(cfg)[i]);
#else
    if (codec->supported_samplerates)
        for (const int* p = codec->supported_samplerates; *p; ++p) out.push_back(*p);
#endif
    return out;
}

bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
bool endsWith(const std::string& s, const char* e) {
    const size_t n = std::char_traits<char>::length(e);
    return s.size() >= n && s.compare(s.size() - n, n, e) == 0;
}

} // namespace

std::vector<AVHWDeviceType> decodeDeviceTypes() {
    std::vector<const char*> names;
#if defined(_WIN32)
    names = {"d3d11va", "cuda", "dxva2"};
#elif defined(__APPLE__)
    names = {"videotoolbox"};
#else
    names = {"cuda", "vaapi"};
#endif
    std::vector<AVHWDeviceType> out;
    for (const char* n : names) {
        AVHWDeviceType t = av_hwdevice_find_type_by_name(n);
        if (t != AV_HWDEVICE_TYPE_NONE) out.push_back(t);
    }
    return out;
}

AVBufferRef* device(AVHWDeviceType type) {
    std::lock_guard lock(g_devMutex);
    if (auto it = g_devices.find(type); it != g_devices.end()) return it->second;
    AVBufferRef* ref = nullptr;
    if (av_hwdevice_ctx_create(&ref, type, nullptr, nullptr, 0) < 0) ref = nullptr;
    g_devices[type] = ref; // remember failures too: probing a missing driver is slow
    if (ref) QD_INFO("hardware device ready: {}", av_hwdevice_get_type_name(type));
    return ref;
}

AVPixelFormat attachDecoder(AVCodecContext* dec, const AVCodec* codec, std::string* deviceName) {
    if (hardwareDecoding() == HardwareMode::Off) return AV_PIX_FMT_NONE;
    for (AVHWDeviceType type : decodeDeviceTypes()) {
        for (int i = 0;; ++i) {
            const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
            if (!cfg) break;
            if (cfg->device_type != type || !(cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) continue;
            AVBufferRef* dev = device(type);
            if (!dev) break;
            dec->hw_device_ctx = av_buffer_ref(dev);
            dec->opaque = reinterpret_cast<void*>(static_cast<intptr_t>(cfg->pix_fmt));
            dec->get_format = pickFormat;
            if (deviceName) *deviceName = av_hwdevice_get_type_name(type);
            return cfg->pix_fmt;
        }
    }
    return AV_PIX_FMT_NONE;
}

std::vector<EncoderChoice> encoderCandidates(const EncodeSettings& s) {
    installQuietHardwareLog();
    const bool hw = s.hardware != HardwareMode::Off;
    std::vector<EncoderChoice> out;
    auto add = [&](const char* name, bool isHw) {
        if (isHw && !hw) return;
        if (!s.allowGpl && (startsWith(name, "libx264") || startsWith(name, "libx265"))) return;
        if (avcodec_find_encoder_by_name(name)) out.push_back({name, isHw});
    };
    const std::string& c = s.videoCodec;
    if (c == "h264" || c == "avc") {
        for (const char* n : {"h264_nvenc", "h264_amf", "h264_qsv", "h264_videotoolbox"}) add(n, true);
#if defined(_WIN32)
        add("h264_mf", true);  // Media Foundation hardware MFT (any vendor)
#endif
        add("libx264", false);
        add("libopenh264", false);
#if defined(_WIN32)
        // Windows' own software H.264 encoder (Media Foundation): no GPU and no x264 still gives H.264.
        if (avcodec_find_encoder_by_name("h264_mf")) out.push_back({"h264_mf", false});
#endif
    } else if (c == "hevc" || c == "h265") {
        for (const char* n : {"hevc_nvenc", "hevc_amf", "hevc_qsv", "hevc_videotoolbox"}) add(n, true);
#if defined(_WIN32)
        add("hevc_mf", true);
#endif
        add("libx265", false);
    } else if (c == "av1") {
        for (const char* n : {"av1_nvenc", "av1_amf", "av1_qsv"}) add(n, true);
        add("libsvtav1", false);
        add("libaom-av1", false);
    } else if ((s.allowGpl || !(startsWith(c, "libx264") || startsWith(c, "libx265"))) &&
               avcodec_find_encoder_by_name(c.c_str())) {  // an exact name; a GPL one only when allowed
        const bool exactHw = endsWith(c, "_nvenc") || endsWith(c, "_amf") || endsWith(c, "_qsv") ||
                             endsWith(c, "_videotoolbox") || endsWith(c, "_mf") || endsWith(c, "_vaapi");
        out.push_back({c, exactHw});
    }
    // No silent substitute: a family with no encoder in this build is an error for the caller to show, never a
    // file in another coding under the name that was asked for. MPEG-4 Part 2 is used only when asked by name.
    return out;
}

AVPixelFormat encoderInputFormat(const AVCodec* codec, const EncodeSettings& s) {
    const std::string name = codec->name;
    if (name == "gif") return AV_PIX_FMT_PAL8;  // 255 colours of each picture's own (Palette.h), not the same 256 for every one
    if (s.alpha) {
        if (name == "prores_ks" && (s.profile == "4444" || s.profile == "4444xq")) return AV_PIX_FMT_YUVA444P10LE;
        const auto fmts = supportedPixFmts(codec);
        for (const auto& [codecName, f] : {std::pair{"apng", AV_PIX_FMT_RGBA}, std::pair{"cfhd", AV_PIX_FMT_GBRAP12LE}, std::pair{"libvpx-vp9", AV_PIX_FMT_YUVA420P}})
            if (name == codecName && std::find(fmts.begin(), fmts.end(), f) != fmts.end()) return f;
    }
    if (name == "prores_ks" || name == "prores_aw")
        return s.profile == "4444" || s.profile == "4444xq" ? AV_PIX_FMT_YUV444P10LE : AV_PIX_FMT_YUV422P10LE;
    if (name == "dnxhd") {
        if (s.profile == "dnxhr_444") return AV_PIX_FMT_YUV444P10LE;
        if (s.profile == "dnxhr_hqx") return AV_PIX_FMT_YUV422P10LE;
        return AV_PIX_FMT_YUV422P;
    }
    if (s.bitDepth > 8) {
        // Only a format of the depth that was asked for: handing an encoder 8-bit input and calling the stream
        // 10-bit is the same lie one layer down. AV_PIX_FMT_NONE means this encoder has none, and the caller says so.
        for (AVPixelFormat f : supportedPixFmts(codec)) {
            const AVPixFmtDescriptor* d = av_pix_fmt_desc_get(f);
            if (d != nullptr && !isHwFormat(f) && d->comp[0].depth == s.bitDepth) return f;
        }
        return AV_PIX_FMT_NONE;
    }
    return encoderInputFormat(codec);
}

AVPixelFormat encoderInputFormat(const AVCodec* codec) {
    const auto fmts = supportedPixFmts(codec);
    if (fmts.empty() || std::find(fmts.begin(), fmts.end(), AV_PIX_FMT_YUV420P) != fmts.end()) return AV_PIX_FMT_YUV420P;
    if (std::find(fmts.begin(), fmts.end(), AV_PIX_FMT_NV12) != fmts.end()) return AV_PIX_FMT_NV12;
    for (AVPixelFormat f : fmts) if (!isHwFormat(f)) return f;
    return AV_PIX_FMT_YUV420P;
}

std::vector<AVSampleFormat> supportedSampleFormats(const AVCodec* codec) { return supportedSampleFmts(codec); }

AVSampleFormat audioSampleFormat(const AVCodec* codec) {
    const auto fmts = supportedSampleFmts(codec);
    return fmts.empty() ? AV_SAMPLE_FMT_NONE : fmts.front();  // the encoder's own first choice
}

std::vector<int> supportedSampleRates(const AVCodec* codec) { return supportedRates(codec); }

bool audioEncoderIsLossless(const AVCodec* codec) {
    switch (codec->id) {
    case AV_CODEC_ID_FLAC:
    case AV_CODEC_ID_ALAC:
    case AV_CODEC_ID_WAVPACK:
    case AV_CODEC_ID_TTA:
        return true;
    default:
        // The PCM codecs are one contiguous block of ids (s16le ... s64be): the samples are the file.
        return codec->id >= AV_CODEC_ID_PCM_S16LE && codec->id <= AV_CODEC_ID_PCM_S64BE;
    }
}

// One sentence for a piece of hardware the machine does not have, or nullptr when the line is FFmpeg's own business.
// The owner reads these logs himself; a stack of warnings that all mean "your card cannot do this" reads as a broken
// program, and it cost him confidence in an export that was working.
const char* hardwareAbsence(const char* line) {
    const std::string m(line);
    auto has = [&](const char* s) { return m.find(s) != std::string::npos; };
    if (has("Cannot load nvcuda.dll") || has("nvcuda.dll") || has("Could not dynamically load CUDA"))
        return "this machine has no NVIDIA encoder: no NVIDIA driver is installed (nvcuda.dll is absent), so H.264 and "
               "HEVC come from another encoder";
    if (has("Operation not permitted"))
        return "this machine's NVIDIA driver refused an encoder session; H.264 and HEVC come from another encoder";
    if (has("amfrt64.dll") || has("Failed to create  hardware device context") ||
        has("Failed to create hardware device context"))
        return "this machine has no AMD hardware encoder: the AMF driver library did not open or refused a device, so "
               "H.264, HEVC and AV1 come from another encoder";
    if (has("COM must not be in STA mode") || has("could not find any MFT") || has("could not create MFT"))
        return "the Windows Media Foundation encoder cannot be used for this format here (no matching transform, or "
               "the thread is in STA mode), so another encoder is used";
    if (has("CreateComponent(AMFVideoEncoderHW_AV1)"))
        return "this GPU has no AV1 encoder: AMD's AMF refused to create one (error 11), which is normal on an older "
               "Radeon; AV1 export needs a newer card or a software encoder";
    if (has("CreateComponent(AMFVideoEncoderHW_"))
        return "this GPU has no hardware encoder for this coding: AMD's AMF refused to create one, so another "
               "encoder is used";
    if (has("Error creating a MFX session") || has("mfx implementation is not supported"))
        return "this machine has no Intel Quick Sync encoder: no MFX session could be created, so another encoder is "
               "used";
    if (has("format negotiation failed"))
        return "the Windows Media Foundation encoder does not take this frame size and format here, so another encoder "
               "is used";
    if (has("Failed setup for format d3d11") || has("Failed setup for format dxva2"))
        return "this machine cannot decode this file on the GPU; it is decoded on the processor instead";
    if (has("encoder->Init() failed with error 5"))
        return "this GPU refused to start its hardware encoder, so another encoder is used";
    return nullptr;
}

void qdHardwareLog(void* avcl, int level, const char* fmt, va_list vl) {
    if (level > AV_LOG_WARNING) {
        av_log_default_callback(avcl, level, fmt, vl);
        return;
    }
    char buf[512];
    va_list copy;
    va_copy(copy, vl);
    std::vsnprintf(buf, sizeof buf, fmt, copy);
    va_end(copy);
    if (const char* sentence = hardwareAbsence(buf)) {
        static std::mutex mutex;
        static std::set<std::string> said;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!said.insert(sentence).second) return;  // one sentence per absence, not one per attempt
        }
        QD_INFO("{}", sentence);
        return;
    }
    av_log_default_callback(avcl, level, fmt, vl);
}

void installQuietHardwareLog() {
    static std::once_flag once;
    std::call_once(once, [] {
        av_log_set_flags(AV_LOG_SKIP_REPEATED);
        av_log_set_callback(qdHardwareLog);
    });
}

// A rate the person set. One second of buffer: the peaks a player has to read ahead for.
static void configureRate(AVCodecContext* enc, const std::string& name, const EncodeSettings& s, bool hardware) {
    void* p = enc->priv_data;
    const bool constant = s.rateControl == EncodeSettings::RateControl::Constant;
    const int64_t target = std::clamp<int64_t>(s.targetBitrate, 100'000, 800'000'000);
    const int64_t most = constant ? target : std::clamp<int64_t>(std::max(target, s.maxBitrate), target, 800'000'000);
    enc->bit_rate = target;
    enc->rc_max_rate = most;
    enc->rc_min_rate = constant ? target : 0;
    enc->rc_buffer_size = static_cast<int>(std::min<int64_t>(most, std::numeric_limits<int>::max()));
    if (name == "libx264" || name == "libx265") {
        av_opt_set(p, "preset", s.preset.c_str(), 0);
        if (name == "libx264" && constant) av_opt_set(p, "nal-hrd", "cbr", 0);  // filled up to the rate, as CBR promises
    } else if (endsWith(name, "_nvenc")) {
        av_opt_set(p, "preset", "p5", 0);
        av_opt_set(p, "rc", constant ? "cbr" : "vbr", 0);
    } else if (endsWith(name, "_amf")) {
        av_opt_set(p, "usage", "transcoding", 0);
        av_opt_set(p, "quality", "quality", 0);
        av_opt_set(p, "rc", constant ? "cbr" : "vbr_peak", 0);
    } else if (endsWith(name, "_mf")) {
        av_opt_set_int(p, "hw_encoding", hardware ? 1 : 0, 0);
        av_opt_set(p, "rate_control", constant ? "cbr" : "pc_vbr", 0);
    } else if (name == "libopenh264") {
        av_opt_set(p, "rc_mode", "bitrate", 0);
        // Left alone it never goes past quantizer 42, and a grainy picture then comes out several times over the rate.
        enc->qmin = 12;
        enc->qmax = 51;
    } else if (name == "libsvtav1") {
        enc->rc_min_rate = 0;  // it takes a target (and a peak only with a quality of its own)
        enc->rc_max_rate = 0;
        enc->rc_buffer_size = 0;
    }
}

void configureEncoder(AVCodecContext* enc, const AVCodec* codec, const EncodeSettings& s, bool hardware) {
    installQuietHardwareLog();
    const std::string name = codec->name;
    void* p = enc->priv_data;
    const int q = std::clamp(s.crf, 0, 51);
    if (!s.profile.empty() && name.rfind("h264", 0) == 0) av_opt_set(p, "profile", s.profile.c_str(), 0);
    if (!s.profile.empty() && name == "libx264") av_opt_set(p, "profile", s.profile.c_str(), 0);
    if (!s.profile.empty() && name == "libopenh264")
        enc->profile = s.profile == "high" ? AV_PROFILE_H264_HIGH : s.profile == "main" ? AV_PROFILE_H264_MAIN : AV_PROFILE_H264_CONSTRAINED_BASELINE;
    if (s.rateControl != EncodeSettings::RateControl::Quality && name != "prores_ks" && name != "dnxhd") {
        configureRate(enc, name, s, hardware);
        return;
    }
    if (name == "libx264" || name == "libx265") {
        av_opt_set(p, "preset", s.preset.c_str(), 0);
        av_opt_set_int(p, "crf", q, 0);
    } else if (endsWith(name, "_nvenc")) {
        av_opt_set(p, "preset", "p5", 0);
        av_opt_set(p, "rc", "vbr", 0);
        av_opt_set_int(p, "cq", q, 0);
        enc->bit_rate = 0;
        enc->rc_max_rate = s.videoBitrate * 2;
        enc->rc_buffer_size = static_cast<int>(s.videoBitrate * 2);
    } else if (endsWith(name, "_amf")) {
        av_opt_set(p, "usage", "transcoding", 0);
        av_opt_set(p, "quality", "quality", 0);
        av_opt_set(p, "rc", "cqp", 0);
        av_opt_set_int(p, "qp_i", q, 0);
        av_opt_set_int(p, "qp_p", q, 0);
        av_opt_set_int(p, "qp_b", q, 0);
    } else if (endsWith(name, "_qsv")) {
        enc->global_quality = q; // ICQ
        enc->bit_rate = 0;
    } else if (endsWith(name, "_mf")) {
        av_opt_set_int(p, "hw_encoding", hardware ? 1 : 0, 0);
        av_opt_set(p, "rate_control", "quality", 0);
        av_opt_set_int(p, "quality", std::clamp(100 - (q - 10) * 2, 1, 100), 0);
        enc->bit_rate = s.videoBitrate;
    } else if (name == "libopenh264") {
        // OpenH264's default rate-control mode ignores the target rate completely: two exports at 12.7 and 4 Mbit/s
        // wrote files of the same size, byte for byte. Its rate control has to be asked for by name, and then the
        // rate derived from the quality does reach the file.
        av_opt_set(p, "rc_mode", "bitrate", 0);
        const double scale = std::pow(2.0, (20.0 - double(q)) / 6.0);
        const double base = double(s.videoBitrate > 0 ? s.videoBitrate : 8'000'000);
        enc->bit_rate = static_cast<int64_t>(std::clamp(base * scale, 200'000.0, 100'000'000.0));
    } else if (name == "libvpx-vp9") {
        if (enc->pix_fmt == AV_PIX_FMT_YUVA420P) av_opt_set_int(p, "auto-alt-ref", 0, 0);  // it refuses see-through pictures otherwise
        // libvpx's own quality scale runs 0..63 where 0 is lossless; the program's CRF scale is 0..51.
        av_opt_set_int(p, "crf", int(std::lround(double(q) * 63.0 / 51.0)), 0);
        av_opt_set(p, "b", "0", 0);  // constant quality, no target rate
        enc->bit_rate = 0;
    } else if (name == "prores_ks") {
        av_opt_set(p, "profile", s.profile.empty() ? "hq" : s.profile.c_str(), 0);
        enc->thread_type = FF_THREAD_SLICE;  // no frame delay: smart rendering mixes copied frames in order
    } else if (name == "dnxhd") {
        av_opt_set(p, "profile", s.profile.empty() ? "dnxhr_hq" : s.profile.c_str(), 0);  // DNxHR: any frame size
        enc->thread_type = FF_THREAD_SLICE;
    } else {
        // An encoder with no quality parameter of its own still has to honour the quality the program shows:
        // libopenh264 (the LGPL build's software H.264) takes a bit rate and nothing else, and a fixed rate meant
        // the quality control changed nothing at all in the file. The rate follows the quality instead, halving
        // every six steps around the program's default, so the setting is visible on every machine.
        const double scale = std::pow(2.0, (20.0 - double(q)) / 6.0);
        const double base = double(s.videoBitrate > 0 ? s.videoBitrate : 8'000'000);
        enc->bit_rate = static_cast<int64_t>(std::clamp(base * scale, 200'000.0, 100'000'000.0));
    }
}

} // namespace ffhw

// The licence each linked FFmpeg library states about itself, and whether its configure line enabled GPL or
// nonfree parts: what the running binary really links, not what a manifest asked for (licence gate, order 5.3).
std::string mediaBackendLicenceJson() {
    auto lib = [](const char* licence, const char* configuration) {
        const std::string l = licence ? licence : "", c = configuration ? configuration : "";
        return "{\"licence\":\"" + l + "\",\"gpl\":" +
               ((c.find("--enable-gpl") != std::string::npos || l.rfind("GPL", 0) == 0) ? "true" : "false") +
               ",\"nonfree\":" + (c.find("--enable-nonfree") != std::string::npos ? "true" : "false") + "}";
    };
    return std::string("{\"backend\":\"ffmpeg\",\"libraries\":{") +
           "\"avcodec\":" + lib(avcodec_license(), avcodec_configuration()) +
           ",\"avformat\":" + lib(avformat_license(), avformat_configuration()) +
           ",\"avutil\":" + lib(avutil_license(), avutil_configuration()) +
           ",\"swscale\":" + lib(swscale_license(), swscale_configuration()) +
           ",\"swresample\":" + lib(swresample_license(), swresample_configuration()) + "}}";
}

HardwareCapabilities hardwareCapabilities() {
    static const HardwareCapabilities caps = [] {
        HardwareCapabilities c;
        for (AVHWDeviceType t : ffhw::decodeDeviceTypes())
            if (ffhw::device(t)) c.decodeDevices.push_back(av_hwdevice_get_type_name(t));
        // An encoder "exists" here only if it opens: build without the GPU and every hw encoder fails.
        for (const char* family : {"h264", "hevc", "av1"}) {
            EncodeSettings s;
            s.videoCodec = family;
            s.width = 256;
            s.height = 144;
            for (const auto& e : ffhw::encoderCandidates(s)) {
                if (!e.hardware) continue;
                const AVCodec* codec = avcodec_find_encoder_by_name(e.name.c_str());
                AVCodecContext* ctx = avcodec_alloc_context3(codec);
                ctx->width = s.width;
                ctx->height = s.height;
                ctx->time_base = AVRational{1, 30};
                ctx->framerate = AVRational{30, 1};
                ctx->pix_fmt = ffhw::encoderInputFormat(codec);
                ffhw::configureEncoder(ctx, codec, s, true);
                if (avcodec_open2(ctx, codec, nullptr) >= 0) c.encoders.push_back(e.name);
                avcodec_free_context(&ctx);
            }
        }
        return c;
    }();
    return caps;
}

} // namespace qd

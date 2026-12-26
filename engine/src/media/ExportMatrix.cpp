// Draft Core (EffectDraft Suite) - the video and still export formats, and the whole list as the program shows it.
//
// A row is here only if this build and this machine can write it: every row that is offered is written and read
// back by tests/test_export_formats.cpp. A row that cannot run carries the reason, so the program says why instead
// of offering a choice that fails at the muxer.
#include "qd/media/ExportFormats.h"

#include "qd/media/ExternalEncoder.h"

#include <algorithm>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/media/ImageSequence.h"

#ifdef QD_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}
#include "ffmpeg/FFmpegHw.h"
#include "qd/media/EncoderAvailability.h"
#include "qd/media/Media.h"
#endif

namespace qd {
namespace {

struct VideoRow {
    const char* id;
    const char* label;
    const char* container;
    const char* codec;  // a family ("h264", "hevc", "av1") or an exact encoder name
    const char* profile;
    const char* audio;
    const char* audioLabel;
    const char* extension;
    const char* profiles;  // comma separated alternatives, "" when the coding has one form
};

// The video matrix. Every container takes the sound it actually accepts: MXF and AVI take PCM, WebM takes Opus,
// MP4 and the rest take AAC. A container given a coding it refuses fails at write header, which is why each row
// names its own audio.
const VideoRow kVideo[] = {
    {"h264-mp4", "H.264 · MP4", "mp4", "h264", "", "aac", "AAC 192 kbit/s", "mp4", ""},
    {"h264-mov", "H.264 · QuickTime", "mov", "h264", "", "pcm_s16le", "PCM 16-bit", "mov", ""},
    {"h264-mkv", "H.264 · Matroska", "matroska", "h264", "", "aac", "AAC 192 kbit/s", "mkv", ""},
    {"h264-ts", "H.264 · MPEG-TS", "mpegts", "h264", "", "aac", "AAC 192 kbit/s", "ts", ""},
    {"h264-m4v", "H.264 · Apple M4V", "ipod", "h264", "", "aac", "AAC 192 kbit/s", "m4v", ""},
    {"h264-avi", "H.264 · AVI", "avi", "h264", "", "pcm_s16le", "PCM 16-bit", "avi", ""},
    {"hevc-mp4", "H.265 (HEVC) · MP4", "mp4", "hevc", "", "aac", "AAC 192 kbit/s", "mp4", ""},
    {"hevc-mkv", "H.265 (HEVC) · Matroska", "matroska", "hevc", "", "aac", "AAC 192 kbit/s", "mkv", ""},
    {"av1-mp4", "AV1 · MP4", "mp4", "av1", "", "aac", "AAC 192 kbit/s", "mp4", ""},
    {"av1-mkv", "AV1 · Matroska", "matroska", "av1", "", "aac", "AAC 192 kbit/s", "mkv", ""},
    {"vp9-webm", "VP9 · WebM", "webm", "libvpx-vp9", "", "libopus", "Opus 192 kbit/s", "webm", ""},
    {"vp9-mkv", "VP9 · Matroska", "matroska", "libvpx-vp9", "", "libopus", "Opus 192 kbit/s", "mkv", ""},
    {"prores-mov", "ProRes 422 · QuickTime", "mov", "prores_ks", "hq", "pcm_s16le", "PCM 16-bit", "mov",
     "proxy,lt,standard,hq,4444,4444xq"},
    {"dnxhr-mxf", "DNxHR · MXF", "mxf", "dnxhd", "dnxhr_hq", "pcm_s16le", "PCM 16-bit", "mxf",
     "dnxhr_lb,dnxhr_sq,dnxhr_hq,dnxhr_hqx,dnxhr_444"},
    {"dnxhr-mov", "DNxHR · QuickTime", "mov", "dnxhd", "dnxhr_hq", "pcm_s16le", "PCM 16-bit", "mov",
     "dnxhr_lb,dnxhr_sq,dnxhr_hq,dnxhr_hqx,dnxhr_444"},
    {"mpeg4-avi", "MPEG-4 Part 2 · AVI", "avi", "mpeg4", "", "pcm_s16le", "PCM 16-bit", "avi", ""},
    // AV1 was offered in MP4 and Matroska only. WebM takes it too, with Opus, and its own muxer refuses anything
    // else - the row carries that sound and no other.
    {"av1-webm", "AV1 · WebM", "webm", "av1", "", "libopus", "Opus 192 kbit/s", "webm", ""},
    // CineForm: an editing coding, wavelet, intra-only, and one of the few that opens in After Effects and Resolve
    // without a licence. FFmpeg's own encoder, so it is in every build.
    {"cineform-mov", "CineForm · QuickTime", "mov", "cfhd", "", "pcm_s16le", "PCM 16-bit", "mov", ""},
    // Animated stills. No sound in either container, so the row carries none and the page offers none.
    {"gif", "GIF · animated", "gif", "gif", "", "", "", "gif", ""},
    {"apng", "APNG · animated PNG", "apng", "apng", "", "", "", "png", ""},
};

struct StillRow {
    const char* id;
    const char* label;
    const char* codec;  // the FFmpeg image encoder behind it; "psd" is the engine's own writer
    const char* extension;
};

const StillRow kStills[] = {
    {"still-png", "PNG · 8 or 16-bit", "png", "png"},
    {"still-jpeg", "JPEG · quality 92", "mjpeg", "jpg"},
    {"still-tiff", "TIFF · 8 or 16-bit", "tiff", "tif"},
    {"still-exr", "OpenEXR · 32-bit float", "exr", "exr"},
    {"still-webp", "WebP · quality 92", "libwebp", "webp"},
    {"still-psd", "Photoshop PSD · one layer", "psd", "psd"},
};

bool isFamily(const std::string& codec) { return codec == "h264" || codec == "hevc" || codec == "av1"; }

std::vector<std::string> split(const char* list) {
    std::vector<std::string> out;
    if (!list || !*list) return out;
    std::string cur;
    for (const char* p = list;; ++p) {
        if (*p == ',' || *p == 0) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
            if (*p == 0) break;
        } else {
            cur += *p;
        }
    }
    return out;
}

#ifdef QD_HAS_FFMPEG
bool haveMuxer(const std::string& container) {
    return !container.empty() && av_guess_format(container.c_str(), nullptr, nullptr) != nullptr;
}
bool haveEncoder(const std::string& name) { return avcodec_find_encoder_by_name(name.c_str()) != nullptr; }

// Why this build cannot encode a codec family here ("" when it can). The three answers a person can act on:
// nothing in the build, only hardware and none of it opened, or fine.
std::string familyUnavailable(const std::string& family, bool* hardware) {
    // The separate GPL encoder process is where software H.264 with a real quality setting, and software H.265 at
    // all, come from on an LGPL build. It is a program the engine starts, not an encoder in this build's link graph,
    // so it is asked before the build is asked.
    if (externalEncoderAvailableFor(family)) {
        if (hardware) *hardware = false;
        return {};
    }
    EncodeSettings s;
    s.videoCodec = family;
    s.hardware = HardwareMode::Auto;
    s.width = 320;
    s.height = 180;
    s.frameRate = FrameRate{Rational(25)};
    const std::vector<ffhw::EncoderChoice> candidates = ffhw::encoderCandidates(s);
    bool software = false, hardwareInBuild = false;
    for (const auto& c : candidates) (c.hardware ? hardwareInBuild : software) = true;
    if (!candidates.empty()) {
        const HardwareCapabilities caps = hardwareCapabilities();  // probed once, then cached
        bool hardwareOpens = false;
        for (const auto& c : candidates)
            if (c.hardware && std::find(caps.encoders.begin(), caps.encoders.end(), c.name) != caps.encoders.end())
                hardwareOpens = true;
        if (software || hardwareOpens) {
            if (hardware) *hardware = !software && hardwareOpens;
            return {};
        }
    }
    const char* gpl = family == "h264" ? "libx264" : family == "hevc" ? "libx265" : "";
    if (hardwareInBuild)
        return "needs a hardware encoder on this machine: the GPU encoder is in this build but did not open here";
    if (*gpl) {
        // The honest sentence: the coding exists, its software encoder is a separate program, and that program is
        // what is missing - not the coding, and not a GPU.
        const std::string probe = probeExternalEncoder().error;
        return std::string("this build has no ") + family + " encoder: the software one (" + gpl +
               ") is GPL and lives in the separate encoder program, which is not available here" +
               (probe.empty() ? std::string() : " (" + probe + ")") +
               ", and no GPU encoder is in it";
    }
    return std::string("this build has no ") + family + " encoder";
}

// The same answer for anything outside this file that needs it (the proxy presets): one implementation, so the
// sentence a person reads is the sentence the export row shows.
std::string familyUnavailableReasonImpl(const std::string& family, bool* hardware) {
    return familyUnavailable(family, hardware);
}

std::string rowUnavailable(const VideoRow& r, bool* hardware) {
    if (!haveMuxer(r.container)) return std::string("this build has no ") + r.container + " writer";
    const std::string codec = r.codec;
    if (isFamily(codec)) {
        const std::string why = familyUnavailable(codec, hardware);
        if (!why.empty()) return why;
    } else if (!haveEncoder(codec)) {
        return "this build has no " + codec + " encoder";
    }
    if (r.audio && *r.audio && !haveEncoder(r.audio))
        return std::string("this build has no ") + r.audio + " encoder for the sound in a " + r.container + " file";
    return {};
}
#else
std::string rowUnavailable(const VideoRow&, bool*) { return "this build has no media backend (FFmpeg)"; }
bool haveEncoder(const std::string&) { return false; }
#endif

} // namespace

std::string familyUnavailableReason(const std::string& family, bool* hardware) {
#ifdef QD_HAS_FFMPEG
    return familyUnavailableReasonImpl(family, hardware);
#else
    if (hardware) *hardware = false;
    return "this build has no media backend (FFmpeg)";
#endif
}

#ifdef QD_HAS_FFMPEG
// Which encoder this row will actually use with no GPU and no GPL encoders, and whether that encoder has a quality
// setting. OpenH264 is the one that does not: its rate control ignores the target rate, so every quality writes the
// same bytes (measured at 320x180: CRF 16 and CRF 26 both 23584). x264, x265, libvpx and the GPU encoders all take a
// quality number, so nothing is said about them.
void qualitySupport(ExportFormat& f) {
    if (f.group != "video" || f.codec.empty()) return;
    EncodeSettings s;
    s.videoCodec = f.codec;
    s.allowGpl = false;
    s.width = 320;
    s.height = 180;
    s.frameRate = FrameRate{Rational(25)};
    s.hardware = HardwareMode::Auto;
    const HardwareCapabilities caps = hardwareCapabilities();  // probed once, then cached
    for (const auto& c : ffhw::encoderCandidates(s))
        if (c.hardware && std::find(caps.encoders.begin(), caps.encoders.end(), c.name) != caps.encoders.end()) f.gpuQuality = true;
    s.hardware = HardwareMode::Off;
    std::string software;
    for (const auto& c : ffhw::encoderCandidates(s))
        if (!c.hardware) { software = c.name; break; }
    if (software == "libopenh264") {
        f.qualityControl = false;
        f.qualityReason = "this build's software H.264 encoder (OpenH264) has no quality setting: it encodes at a "
                          "fixed quality, so the quality control would change nothing in the file";
    }
}
#else
void qualitySupport(ExportFormat&) {}
#endif

const std::vector<ExportFormat>& videoExportFormats() {
    static const std::vector<ExportFormat> formats = [] {
        std::vector<ExportFormat> out;
        for (const VideoRow& r : kVideo) {
            ExportFormat f;
            f.id = r.id;
            f.label = r.label;
            f.group = "video";
            f.container = r.container;
            f.extension = r.extension;
            f.codec = r.codec;
            f.profile = r.profile;
            f.profiles = split(r.profiles);
            f.audioCodec = r.audio;
            f.audioLabel = r.audioLabel;
            // What each container really takes. MP4 and the Apple/MPEG containers: AAC. MOV, MXF and AVI: PCM.
            // Matroska: AAC or Opus. WebM: Opus only.
            const std::string c = r.container;
            if (c == "gif" || c == "apng") {
                f.audioOptions = {};  // neither container has a sound stream at all
            } else if (c == "matroska") {
                f.audioOptions = {{"aac", "AAC 192 kbit/s"}, {"libopus", "Opus 192 kbit/s"}, {"ac3", "AC-3"}};
            } else if (c == "webm") {
                f.audioOptions = {{"libopus", "Opus 192 kbit/s"}};
            } else if (c == "mxf") {
                // MXF takes PCM and nothing else here: handed AAC, FFmpeg's muxer fails at write header ("Codec
                // 'aac' is not supported by the bitstream filter 'pcm_rechunk'"). Measured by the sound-option test,
                // which writes every sound a row offers - the row had been claiming AAC since the matrix was built.
                f.audioOptions = {{"pcm_s16le", "PCM 16-bit"}};
            } else if (c == "mov" || c == "avi") {
                f.audioOptions = {{"pcm_s16le", "PCM 16-bit"}, {"aac", "AAC 192 kbit/s"}, {"ac3", "AC-3"}};
            } else if (c == "mp4") {
                // MP4 takes Opus as well as AAC (FFmpeg's muxer accepts it; the QuickTime muxer does not - "opus
                // only supported in MP4" - which is why MOV keeps AAC and PCM and gains nothing here).
                f.audioOptions = {{"aac", "AAC 192 kbit/s"}, {"libopus", "Opus 192 kbit/s"}, {"ac3", "AC-3"}};
            } else if (c == "mpegts") {
                f.audioOptions = {{"aac", "AAC 192 kbit/s"}, {"ac3", "AC-3"}};
            } else {
                f.audioOptions = {{"aac", "AAC 192 kbit/s"}};
            }
            // Only what this build can actually encode is offered.
            f.audioOptions.erase(std::remove_if(f.audioOptions.begin(), f.audioOptions.end(),
                                                [](const ExportAudioOption& o) {
#ifdef QD_HAS_FFMPEG
                                                    return !haveEncoder(o.codec);
#else
                                                    (void)o;
                                                    return true;
#endif
                                                }),
                                 f.audioOptions.end());
            f.reason = rowUnavailable(r, &f.hardware);
            f.available = f.reason.empty();
            qualitySupport(f);
            // Which encoder will write this row, and therefore whether its quality control does anything: the
            // separate process (x264/x265, a real CRF) when it is here, otherwise whatever this build has.
            if (f.available && isFamily(f.codec) && externalEncoderAvailableFor(f.codec)) {
                f.externalEncoder = true;
                f.qualityControl = true;   // x264 and x265 take a quality number; that is the whole point of it
                f.qualityReason.clear();
            }
            out.push_back(std::move(f));
        }
        return out;
    }();
    return formats;
}

const ExportFormat* findVideoExportFormat(const std::string& id) {
    const auto& all = videoExportFormats();
    const auto it = std::find_if(all.begin(), all.end(), [&](const ExportFormat& f) { return f.id == id; });
    return it == all.end() ? nullptr : &*it;
}

const std::vector<ExportFormat>& stillExportFormats() {
    static const std::vector<ExportFormat> formats = [] {
        std::vector<ExportFormat> out;
        for (const StillRow& r : kStills) {
            ExportFormat f;
            f.id = r.id;
            f.label = r.label;
            f.group = "still";
            f.extension = r.extension;
            f.codec = r.codec;
            // The PSD writer is the engine's own (qd::psd::save), not an FFmpeg encoder.
            if (std::string(r.codec) == "psd") {
                f.available = true;
            } else if (!haveEncoder(r.codec)) {
                f.reason = std::string("this build has no ") + r.codec + " image encoder";
            }
            f.available = f.reason.empty();
            out.push_back(std::move(f));
        }
        return out;
    }();
    return formats;
}

const std::vector<ExportFormat>& exportFormats() {
    static const std::vector<ExportFormat> all = [] {
        std::vector<ExportFormat> out = videoExportFormats();
        for (const auto& f : audioExportFormats()) out.push_back(f);
        for (const auto& f : sequenceExportFormats()) out.push_back(f);
        for (const auto& f : stillExportFormats()) out.push_back(f);
        return out;
    }();
    return all;
}

const ExportFormat* findExportFormat(const std::string& id) {
    const auto& all = exportFormats();
    const auto it = std::find_if(all.begin(), all.end(), [&](const ExportFormat& f) { return f.id == id; });
    return it == all.end() ? nullptr : &*it;
}

std::string exportFormatsJson() {
    struct Group {
        const char* id;
        const char* name;
        const std::vector<ExportFormat>* formats;
    };
    const Group groups[] = {
        {"video", "Video", &videoExportFormats()},
        {"audio", "Audio only", &audioExportFormats()},
        {"sequence", "Image sequence", &sequenceExportFormats()},
        {"still", "Still image", &stillExportFormats()},
    };
    Json root = Json::object();
    root["default"] = "h264-mp4";
    Json list = Json::array();
    for (const Group& g : groups) {
        Json group = Json::object();
        group["id"] = g.id;
        group["name"] = g.name;
        Json formats = Json::array();
        for (const ExportFormat& f : *g.formats) {
            Json o = Json::object();
            o["id"] = f.id;
            o["label"] = f.label;
            o["container"] = f.container;
            o["extension"] = f.extension;
            o["codec"] = f.codec;
            o["profile"] = f.profile;
            Json profiles = Json::array();
            for (const auto& p : f.profiles) profiles.push(p);
            o["profiles"] = std::move(profiles);
            o["audio"] = f.audioCodec;
            o["audioLabel"] = f.audioLabel;
            Json audioOptions = Json::array();
            for (const ExportAudioOption& a : f.audioOptions) {
                Json ao = Json::object();
                ao["codec"] = a.codec;
                ao["label"] = a.label;
                ao["surround"] = carriesChannels(a.codec, f.container, 6, false);
                ao["multichannel"] = carriesChannels(a.codec, f.container, 32, true);
                audioOptions.push(std::move(ao));
            }
            o["audioOptions"] = std::move(audioOptions);
            o["hardware"] = f.hardware;
            o["available"] = f.available;
            o["reason"] = f.reason;
            o["qualityControl"] = f.qualityControl;
            o["qualityReason"] = f.qualityReason;
            o["gpuQuality"] = f.gpuQuality;
            o["externalEncoder"] = f.externalEncoder;  // the picture is written by the separate GPL process
            formats.push(std::move(o));
        }
        group["formats"] = std::move(formats);
        list.push(std::move(group));
    }
    root["groups"] = std::move(list);
    return root.dump(0);  // compact: one line for the UI, the same shape the other qd_*_json functions return
}

} // namespace qd

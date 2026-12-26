// Draft Core (EffectDraft Suite) - the audio-only export formats, and whether this build can write each of them.
#include "qd/media/ExportFormats.h"

#include <algorithm>

#ifdef QD_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}
#endif

namespace qd {
namespace {

#ifdef QD_HAS_FFMPEG
// The muxer a container name stands for. av_guess_format answers for both a name and an extension.
bool haveMuxer(const char* container) { return av_guess_format(container, nullptr, nullptr) != nullptr; }
bool haveEncoder(const char* name) { return avcodec_find_encoder_by_name(name) != nullptr; }
#else
bool haveMuxer(const char*) { return false; }
bool haveEncoder(const char*) { return false; }
#endif

ExportFormat audioFormat(const char* id, const char* label, const char* codec, const char* container, const char* ext) {
    ExportFormat f;
    f.id = id;
    f.label = label;
    f.group = "audio";
    f.container = container;
    f.extension = ext;
    f.codec = codec;
    return f;
}

// Why a format cannot be written here, in the words the program shows. An encoder that this build has no library
// for and one that needs hardware are different answers, and a person can act on each of them.
std::string audioUnavailable(const char* codec, const char* container) {
#ifdef QD_HAS_FFMPEG
    if (!haveMuxer(container)) return std::string("this build has no ") + container + " writer";
    if (!haveEncoder(codec)) return std::string("this build has no ") + codec + " encoder (the library was not built in)";
#else
    (void)codec;
    (void)container;
    return "this build has no media backend (FFmpeg)";
#endif
    return {};
}

} // namespace

bool carriesChannels(const std::string& codec, const std::string& container, int channels, bool withoutPlaces) {
    if (channels <= 2) return channels >= 1;
    const bool plain = codec.rfind("pcm_", 0) == 0;
    if (withoutPlaces) return plain && channels <= 32 && (container == "wav" || container == "mov" || container == "aiff");
    if (channels != 6) return false;
    if (plain) return container == "wav" || container == "mov";  // AIFF, AVI and MXF as written here do not name them
    return codec == "aac" || codec == "ac3" || codec == "flac" || codec == "libopus";
}

const std::vector<ExportFormat>& audioExportFormats() {
    static const std::vector<ExportFormat> formats = [] {
        std::vector<ExportFormat> out = {
            audioFormat("mp3", "MP3 · 320 kbit/s", "libmp3lame", "mp3", "mp3"),
            audioFormat("wav", "WAV · 16-bit PCM", "pcm_s16le", "wav", "wav"),
            audioFormat("m4a", "M4A · AAC 192 kbit/s", "aac", "ipod", "m4a"),
            audioFormat("flac", "FLAC · lossless", "flac", "flac", "flac"),
            audioFormat("opus", "Opus · 192 kbit/s", "libopus", "opus", "opus"),
            audioFormat("aiff", "AIFF · 16-bit PCM", "pcm_s16be", "aiff", "aiff"),
            audioFormat("ac3", "AC-3", "ac3", "ac3", "ac3"),
        };
        // How fine each sample is kept.
        for (auto& f : out) {
            if (f.id == "wav") f.audioOptions = {{"pcm_s16le", "PCM 16-bit"}, {"pcm_s24le", "PCM 24-bit"}, {"pcm_f32le", "PCM 32-bit float"}};
            if (f.id == "aiff") f.audioOptions = {{"pcm_s16be", "PCM 16-bit"}, {"pcm_s24be", "PCM 24-bit"}, {"pcm_f32be", "PCM 32-bit float"}};
            std::erase_if(f.audioOptions, [](const ExportAudioOption& o) { return !audioUnavailable(o.codec.c_str(), "wav").empty(); });
        }
        for (auto& f : out) {
            f.reason = audioUnavailable(f.codec.c_str(), f.container.c_str());
            f.available = f.reason.empty();
        }
        return out;
    }();
    return formats;
}

const ExportFormat* findAudioExportFormat(const std::string& id) {
    const auto& all = audioExportFormats();
    const auto it = std::find_if(all.begin(), all.end(), [&](const ExportFormat& f) { return f.id == id; });
    return it == all.end() ? nullptr : &*it;
}

} // namespace qd

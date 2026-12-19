#pragma once
// Draft Core (Qassimz Draft) - the export formats the engine offers, and which of them this build and this machine
// can really write. The program lists exactly this: a format that cannot run is reported with the reason, never
// offered and then failed.
#include <string>
#include <vector>

namespace qd {

// One way of writing a file: a container and the coding inside it.
struct ExportFormat {
    std::string id;          // "mp3", "prores-mov": what the program keeps and passes back to the export
    std::string label;       // "MP3 · 320 kbit/s": what a person reads
    std::string group;       // "video", "audio", "sequence" or "still"
    std::string container;   // FFmpeg muxer name ("mp4", "mxf"...); "" = taken from the file name
    std::string extension;   // "mp4"
    // For a video format: the video encoder (a family such as "h264", or an exact name such as "prores_ks").
    // For an audio format: the audio encoder. For a sequence or a still: the still encoder behind it.
    std::string codec;
    std::string profile;     // ProRes / DNxHR profile; "" when the coding has none
    std::string audioCodec;  // the sound that rides along with the picture; "" for none
    bool available = false;  // can this build and this machine write it now?
    std::string reason;      // why not, in words a person reads ("" when it can)
};

// The audio-only formats: MP3, WAV, M4A, FLAC, Opus, AIFF - in the order the program lists them.
const std::vector<ExportFormat>& audioExportFormats();
const ExportFormat* findAudioExportFormat(const std::string& id);

} // namespace qd

#pragma once
// Draft Core (Qassimz Draft) - the export formats the engine offers, and which of them this build and this machine
// can really write. The program lists exactly this: a format that cannot run is reported with the reason, never
// offered and then failed.
#include <string>
#include <vector>

namespace qd {

// A sound coding a container accepts, with the words the program shows for it.
struct ExportAudioOption {
    std::string codec;  // FFmpeg audio encoder name ("aac", "pcm_s16le", "libopus")
    std::string label;  // "AAC 192 kbit/s"
};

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
    // The profiles the coding offers, best-known first (ProRes: proxy, lt, standard, hq, 4444, 4444xq;
    // DNxHR: dnxhr_lb, dnxhr_sq, dnxhr_hq, dnxhr_hqx, dnxhr_444). Empty when the coding has one form.
    std::vector<std::string> profiles;
    std::string audioCodec;  // the sound that rides along with the picture; "" for none
    std::string audioLabel;  // "AAC 192 kbit/s", "PCM 16-bit": what a person reads
    // Every sound coding this container accepts, the default first: the page offers exactly these and no other, so
    // a container is never handed a coding it would refuse at write header.
    std::vector<ExportAudioOption> audioOptions;
    bool hardware = false;   // this row encodes on the GPU here (there is no software encoder for it)
    bool available = false;  // can this build and this machine write it now?
    std::string reason;      // why not, in words a person reads ("" when it can)
    // Whether the encoder this row ends up using has a quality setting that changes the file. OpenH264, the LGPL
    // build's software H.264 encoder, has none: it takes a target rate and ignores it, and two exports at different
    // qualities come out byte for byte identical (measured). The page disables the quality control and shows
    // qualityReason instead of offering a control that does nothing.
    bool qualityControl = true;
    std::string qualityReason;
    // This row's picture is written by the separate GPL encoder process (encoder-gpl/): that is where software
    // H.264 and H.265 with a real quality setting come from on an LGPL build. False for every row the engine's own
    // encoders write. When the program is not installed the row is unavailable with the reason, never quietly
    // written by OpenH264 under a quality control that would do nothing.
    bool externalEncoder = false;
    // The frame size this row requires, and 0 when it takes the sequence's own. A format that is a shape as well as
    // a coding says so here: DV is 720x480 (NTSC) or 720x576 (PAL), XDCAM HD is 1920x1080. Choosing such a row for a
    // sequence of another size scales the picture to fit inside it, keeping the aspect and filling the rest with
    // black - never cropped - and the page says the output size and that it will be scaled (ExportFit.h holds the
    // rule, and planExportFit is what a test checks).
    int width = 0, height = 0;
    // The pixel format the encoder must be given, by FFmpeg name; "" for the encoder's own choice. NTSC DV is 4:1:1
    // (yuv411p) and PAL DV is 4:2:0, and dvvideo will not open at 720x480 on yuv420p at all.
    std::string pixelFormat;
};

// The audio-only formats: MP3, WAV, M4A, FLAC, Opus, AIFF - in the order the program lists them.
const std::vector<ExportFormat>& audioExportFormats();
const ExportFormat* findAudioExportFormat(const std::string& id);

// The video formats: container and coding pairs (MP4/MOV/MKV/TS/M4V/AVI/MXF/WebM with H.264/H.265/AV1/VP9/ProRes/
// DNxHR/MPEG-4), each with the sound that container takes. A machine without the encoder for one of them says so.
const std::vector<ExportFormat>& videoExportFormats();
const ExportFormat* findVideoExportFormat(const std::string& id);

// Single stills: one frame at a time (PNG, JPEG, TIFF, OpenEXR, WebP, PSD).
const std::vector<ExportFormat>& stillExportFormats();

// Every format the engine offers, in listing order: video, audio, sequence, still. Each id names one format.
const std::vector<ExportFormat>& exportFormats();
const ExportFormat* findExportFormat(const std::string& id);

// The whole list as the program shows it:
// {"default":"h264-mp4","groups":[{"id":"video","name":"Video","formats":[{"id","label","container",
//  "extension","codec","profile","profiles":[...],"audio","audioLabel","hardware","available","reason"}]},...]}
std::string exportFormatsJson();

} // namespace qd

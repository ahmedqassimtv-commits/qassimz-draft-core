// Draft Core (EffectDraft Suite) - image sequences: numbered stills in a folder.
#include "qd/media/ImageSequence.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

#ifdef QD_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
}
#endif

namespace qd {
namespace {

#ifdef QD_HAS_FFMPEG
bool haveEncoder(const char* name) { return avcodec_find_encoder_by_name(name) != nullptr; }
#else
bool haveEncoder(const char*) { return false; }
#endif

ExportFormat stillFormat(const char* id, const char* label, const char* codec, const char* ext) {
    ExportFormat f;
    f.id = id;
    f.label = label;
    f.group = "sequence";
    f.extension = ext;
    f.codec = codec;
    return f;  // no container: one file per frame
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

} // namespace

std::string imageSequencePath(const ImageSequenceSettings& s, int64_t index) {
    const int64_t number = static_cast<int64_t>(s.startNumber) + index;
    const int digits = std::clamp(s.digits, 1, 12);
    std::string name = s.baseName.empty() ? std::string("frame") : s.baseName;
    name += '_';
    std::string digitsText = std::to_string(number < 0 ? 0 : number);
    if (static_cast<int>(digitsText.size()) < digits)
        digitsText.insert(0, static_cast<size_t>(digits) - digitsText.size(), '0');
    name += digitsText;
    std::string ext = s.extension;
    if (!ext.empty() && ext.front() != '.') ext.insert(ext.begin(), '.');
    name += ext;
    if (s.directory.empty()) return name;
    return (std::filesystem::path(s.directory) / name).string();
}

Result<void> writeImageSequenceFrame(const Image& frame, const ImageSequenceSettings& s, int64_t index) {
    if (frame.empty()) return makeError("writeImageSequenceFrame: empty image");
    std::error_code ec;
    if (!s.directory.empty()) {
        std::filesystem::create_directories(std::filesystem::path(s.directory), ec);
        if (ec) return makeError("cannot make the folder '" + s.directory + "': " + ec.message());
    }
    ImageWriteOptions o;
    o.bitDepth = s.bitDepth == 16 ? 16 : 8;
    o.quality = std::clamp(s.quality, 1, 100);
    return writeImage(frame, imageSequencePath(s, index), o);
}

const std::vector<ExportFormat>& sequenceExportFormats() {
    static const std::vector<ExportFormat> formats = [] {
        std::vector<ExportFormat> out = {
            stillFormat("png", "PNG sequence · 8 or 16-bit", "png", "png"),
            stillFormat("tiff", "TIFF sequence · 8 or 16-bit", "tiff", "tif"),
            stillFormat("jpeg", "JPEG sequence · quality 92", "mjpeg", "jpg"),
            stillFormat("exr", "OpenEXR sequence · 32-bit float", "exr", "exr"),
        };
        for (auto& f : out) {
            if (!mediaBackendAvailable())
                f.reason = "this build has no media backend (FFmpeg)";
            else if (!haveEncoder(f.codec.c_str()))
                f.reason = "this build has no " + f.codec + " image encoder";
            f.available = f.reason.empty();
        }
        return out;
    }();
    return formats;
}

const ExportFormat* findSequenceExportFormat(const std::string& id) {
    const auto& all = sequenceExportFormats();
    const std::string key = lower(id);
    const auto it = std::find_if(all.begin(), all.end(), [&](const ExportFormat& f) { return f.id == key; });
    return it == all.end() ? nullptr : &*it;
}

} // namespace qd

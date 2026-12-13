#include "qd/media/Media.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "qd/interop/Psd.h"

namespace qd {

#ifdef QD_HAS_FFMPEG
std::unique_ptr<MediaReader> createFFmpegReader(const std::string& path, Error& err);
std::unique_ptr<MediaWriter> createFFmpegWriter(const std::string& path, const EncodeSettings& s, Error& err);
Result<void> writeImageFFmpeg(const Image& image, const std::string& path, const std::string& ext, const ImageWriteOptions& o);
#endif

Result<void> writeImage(const Image& image, const std::string& path, const ImageWriteOptions& options) {
    if (image.empty()) return makeError("writeImage: empty image");
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (ext == ".psd") {
        psd::Document doc;
        doc.width = image.width();
        doc.height = image.height();
        psd::Layer layer;
        layer.name = "Layer 1";
        layer.pixels = image;
        doc.layers.push_back(std::move(layer));
        return psd::save(path, doc);
    }
#ifdef QD_HAS_FFMPEG
    return writeImageFFmpeg(image, path, ext, options);
#else
    (void)options;
    return makeError("built without a media backend (FFmpeg)");
#endif
}

bool autoPrefersGpuDecode(const DecodeCase& c, unsigned physicalCores) {
    static const char* gpuCodecs[] = {"h264", "hevc", "av1", "vp9", "vp8", "mpeg2video", "vc1"};
    bool known = false;
    for (const char* n : gpuCodecs) known = known || c.codec == n;
    if (!known || c.chromaFull) return false;  // ProRes, DNx, MJPEG...: CPU decoders only; 4:2:2: rarely on GPUs
    if (physicalCores < 4) return true;         // a weak CPU loses to any hardware decoder
    const int64_t px = int64_t(c.width) * int64_t(c.height);
    if (c.codec == "hevc" || c.codec == "av1" || c.codec == "vp9")
        return px >= int64_t(1280) * 720 || c.bitDepth > 8;
    // H.264 / MPEG-2 / VC-1: the CPU wins at every size on 4+ cores. RX 580 + i5-6500 (qd-bench):
    // 1080p 135 fps CPU vs 43 fps d3d11va, UHD 31 vs 12 fps - the copy back to memory is the bottleneck.
    (void)px;
    return false;
}

#ifndef QD_HAS_FFMPEG
void setHardwareDecoding(HardwareMode) {}
HardwareMode hardwareDecoding() { return HardwareMode::Off; }
HardwareCapabilities hardwareCapabilities() { return {}; }
#endif

bool mediaBackendAvailable() {
#ifdef QD_HAS_FFMPEG
    return true;
#else
    return false;
#endif
}

Result<std::unique_ptr<MediaReader>> openMediaReader(const std::string& path) {
#ifdef QD_HAS_FFMPEG
    Error err;
    auto r = createFFmpegReader(path, err);
    if (!r) return err;
    return r;
#else
    return makeError("built without a media backend (FFmpeg)");
#endif
}

Result<std::unique_ptr<MediaWriter>> createMediaWriter(const std::string& path, const EncodeSettings& settings) {
#ifdef QD_HAS_FFMPEG
    Error err;
    auto w = createFFmpegWriter(path, settings, err);
    if (!w) return err;
    return w;
#else
    return makeError("built without a media backend (FFmpeg)");
#endif
}

} // namespace qd

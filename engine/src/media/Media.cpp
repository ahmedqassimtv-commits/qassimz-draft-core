#include "qd/media/ExternalEncoder.h"
#include "qd/media/Media.h"
#include "qd/media/StillImage.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "qd/core/Json.h"
#include "qd/core/Log.h"
#include "qd/interop/Psd.h"
#include "qd/perf/Profile.h"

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

// ---- decode calibration
namespace {
struct Calibration {
    std::mutex mutex;
    bool loaded = false;
    std::string file = "<default>";
    std::string machine;  // the CPU and GPU the stored choices were measured on
    std::vector<DecodeChoice> choices;
};
Calibration& calibration() {
    static Calibration* c = new Calibration;
    return *c;
}

std::string defaultCalibrationFile() {
    namespace fs = std::filesystem;
    fs::path base;
#if defined(_WIN32)
    if (const char* d = std::getenv("LOCALAPPDATA")) base = fs::path(d) / "QassimzDraft";
#elif defined(__APPLE__)
    if (const char* d = std::getenv("HOME")) base = fs::path(d) / "Library" / "Caches" / "QassimzDraft";
#else
    if (const char* d = std::getenv("XDG_CACHE_HOME"); d && *d) base = fs::path(d) / "qassimz-draft";
    else if (const char* home = std::getenv("HOME")) base = fs::path(home) / ".cache" / "qassimz-draft";
#endif
    return base.empty() ? std::string() : (base / "decode-calibration.json").string();
}

std::string machineId() {
    const auto& m = perf::currentMachine();
    return m.cpu + " | " + (m.hasGpu ? m.gpuName : std::string("no GPU")) + " | " + std::to_string(m.physicalCores) + " cores";
}

std::string resolvedFile(Calibration& c) {
    if (c.file == "<default>") c.file = defaultCalibrationFile();
    return c.file;
}

void loadLocked(Calibration& c) {
    if (c.loaded) return;
    c.loaded = true;
    c.machine = machineId();
    const std::string path = resolvedFile(c);
    if (path.empty()) return;
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    auto j = Json::parse(ss.str());
    if (!j || j.value().at("machine").asString() != c.machine) return;  // another machine (or none): measure again
    const Json& arr = j.value().at("choices");
    if (!arr.isArray()) return;
    for (const Json& e : arr.asArray()) {
        DecodeChoice d;
        d.key = e.at("key").asString();
        d.gpu = e.at("gpu").asBool();
        d.cpuFps = e.at("cpuFps").asNumber();
        d.gpuFps = e.at("gpuFps").asNumber();
        if (!d.key.empty()) c.choices.push_back(d);
    }
}

void saveLocked(Calibration& c) {
    const std::string path = resolvedFile(c);
    if (path.empty()) return;
    Json j = Json::object();
    j["machine"] = c.machine;
    Json arr = Json::array();
    for (const auto& d : c.choices) {
        Json e = Json::object();
        e["key"] = d.key;
        e["gpu"] = d.gpu;
        e["cpuFps"] = d.cpuFps;
        e["gpuFps"] = d.gpuFps;
        arr.push(std::move(e));
    }
    j["choices"] = std::move(arr);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return;
        f << j.dump() << "\n";
    }
    std::filesystem::rename(tmp, path, ec);
}
} // namespace

std::string decodeCalibrationKey(const DecodeCase& c, const std::string& gpuDecoder) {
    // Height classes: a 1080p and a 1088p stream decode alike; 720p and 2160p don't.
    const int h = c.height;
    const char* cls = h <= 576 ? "SD" : h <= 720 ? "720p" : h <= 1088 ? "1080p" : h <= 1440 ? "1440p" : h <= 2160 ? "2160p" : "8K";
    return c.codec + " " + cls + " " + std::to_string(c.bitDepth) + "-bit " + (c.chromaFull ? "4:2:2+" : "4:2:0") + " " +
           gpuDecoder;
}

std::optional<DecodeChoice> findDecodeChoice(const std::string& key) {
    auto& c = calibration();
    std::lock_guard lk(c.mutex);
    loadLocked(c);
    for (const auto& d : c.choices)
        if (d.key == key) return d;
    return std::nullopt;
}

void recordDecodeChoice(const DecodeChoice& choice) {
    auto& c = calibration();
    std::lock_guard lk(c.mutex);
    loadLocked(c);
    bool replaced = false;
    for (auto& d : c.choices)
        if (d.key == choice.key) { d = choice; replaced = true; }
    if (!replaced) c.choices.push_back(choice);
    saveLocked(c);
}

std::vector<DecodeChoice> decodeChoices() {
    auto& c = calibration();
    std::lock_guard lk(c.mutex);
    loadLocked(c);
    return c.choices;
}

void resetDecodeCalibration() {
    auto& c = calibration();
    std::lock_guard lk(c.mutex);
    loadLocked(c);
    c.choices.clear();
    std::error_code ec;
    if (!resolvedFile(c).empty()) std::filesystem::remove(resolvedFile(c), ec);
}

void setDecodeCalibrationFile(const std::string& path) {
    auto& c = calibration();
    std::lock_guard lk(c.mutex);
    c.file = path;
    c.loaded = false;
    c.choices.clear();
}

std::string decodeCalibrationFile() {
    auto& c = calibration();
    std::lock_guard lk(c.mutex);
    return resolvedFile(c);
}

bool autoPrefersGpuDecode(const DecodeCase& c, unsigned physicalCores) {
    static const char* gpuCodecs[] = {"h264", "hevc", "av1", "vp9", "vp8", "mpeg2video", "vc1"};
    bool known = false;
    for (const char* n : gpuCodecs) known = known || c.codec == n;
    if (!known || c.chromaFull) return false;  // ProRes, DNx, MJPEG...: CPU decoders only; 4:2:2: rarely on GPUs
    // With 4+ cores the CPU wins at every size we measured: the copy of each decoded frame from the GPU
    // back to memory is the bottleneck, not the decoding. RX 580 + 4-core i5-6500 (qd-bench):
    //   H.264 1080p 125 fps CPU vs 41 fps d3d11va, H.264 UHD 28 vs 11 fps, HEVC UHD 33 vs 11 fps.
    // Frames that stay on the GPU (no copy back) will change this; until then a weak CPU is the only case.
    return physicalCores < 4;
}

#ifndef QD_HAS_FFMPEG
void setHardwareDecoding(HardwareMode) {}
HardwareMode hardwareDecoding() { return HardwareMode::Off; }
HardwareCapabilities hardwareCapabilities() { return {}; }
#endif

bool CompressedFormat::matches(const CompressedFormat& o) const {
    if (codec.empty() || codec != o.codec || !intraOnly || !o.intraOnly) return false;
    if (width != o.width || height != o.height || alpha != o.alpha || !progressive || !o.progressive) return false;
    if (color != o.color) return false;
    if (codec == "prores") return tag == o.tag;
    if (codec == "dnxhd") return dnxCid != 0 && dnxCid == o.dnxCid;
    return false;  // other intra codecs: not proven safe to mix yet
}

#ifndef QD_HAS_FFMPEG
std::string mediaBackendLicenceJson() { return "{\"backend\":\"none\"}"; }
#endif

bool mediaBackendAvailable() {
#ifdef QD_HAS_FFMPEG
    return true;
#else
    return false;
#endif
}

Result<std::unique_ptr<MediaReader>> openMediaReader(const std::string& path) {
    // Photos and design files: the hardened qcore readers first. A file they found broken is refused here; only
    // one they decline (an unsupported variant, too large for memory) goes on to FFmpeg.
    if (stillRouteFor(path) == StillRoute::Qcore) {
        bool declined = false;
        auto still = openQcoreStill(path, &declined);
        if (still || !declined) return still;
        QD_INFO("{}; trying the FFmpeg reader", still.error().message);
    }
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
    // A caller that asked for the separate encoder process gets that process or an error: falling back to another
    // encoder here would write a file under a name whose quality setting then does nothing.
    if (settings.useExternalEncoder && settings.hdr()) return makeError("the separate encoder program takes pictures in 8 bits, and HDR needs 10");
    if (settings.useExternalEncoder) return createExternalEncoderWriter(path, settings, err);
    auto w = createFFmpegWriter(path, settings, err);
    if (!w) return err;
    return w;
#else
    return makeError("built without a media backend (FFmpeg)");
#endif
}

} // namespace qd

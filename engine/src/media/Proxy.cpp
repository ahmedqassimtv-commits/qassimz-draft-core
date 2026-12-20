// Draft Core engine (EffectDraft Space) - proxy generation.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "qd/image/ImageOps.h"
#include "qd/media/EncoderAvailability.h"
#include "qd/project/Project.h"

namespace qd {

namespace {

const char* codecLabel(const std::string& c) {
    return c == "prores" ? "ProRes Proxy" : c == "dnxhr" ? "DNxHR LB" : c == "hevc" ? "H.265 (HEVC)" : "H.264";
}

// FNV-1a of the absolute source path: tells apart files with the same name in different folders.
std::string pathHash(const std::string& source) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path abs = fs::absolute(source, ec);
    const std::string key = (ec ? fs::path(source) : abs).lexically_normal().generic_string();
    uint32_t h = 2166136261u;
    for (unsigned char c : key) { h ^= c; h *= 16777619u; }
    char buf[9];
    std::snprintf(buf, sizeof buf, "%08x", h);
    return buf;
}

std::string partPathFor(const std::string& out) {
    namespace fs = std::filesystem;
    const fs::path p(out);
    return (p.parent_path() / (p.stem().string() + ".part" + p.extension().string())).string();
}

} // namespace

bool validProxyCodec(const std::string& codec) {
    return codec == "h264" || codec == "hevc" || codec == "prores" || codec == "dnxhr";
}

std::string proxyCodecUnavailable(const std::string& codec, bool* hardware) {
    if (codec == "prores" || codec == "dnxhr") {  // FFmpeg's own encoders, in every build that has FFmpeg
        if (hardware) *hardware = false;
        return {};
    }
    if (codec != "h264" && codec != "hevc") return "there is no proxy coding called " + codec;
    // The export rows' own answer, asked here rather than answered twice: H.265 is offered only where a hardware
    // encoder opened or the separate GPL encoder process is there, and never through libx265 in a closed build.
    return familyUnavailableReason(codec, hardware);
}

const std::vector<ProxyPreset>& proxyPresets() {
    static const std::vector<ProxyPreset> presets = [] {
        std::vector<ProxyPreset> v;
        for (const char* codec : {"h264", "hevc", "prores", "dnxhr"})
            for (int h : {540, 720, 1080})
                v.push_back({std::string(codec) + "-" + std::to_string(h),
                             std::string(codecLabel(codec)) + " " + std::to_string(h) + "p", ProxyFormat{h, codec}});
        return v;
    }();
    return presets;
}

const ProxyPreset* findProxyPreset(const std::string& id) {
    for (const auto& p : proxyPresets())
        if (p.id == id) return &p;
    return nullptr;
}

std::string proxyPathFor(const std::string& source, const std::string& outDir, const ProxyFormat& format) {
    namespace fs = std::filesystem;
    const char* ext = (format.codec == "h264" || format.codec == "hevc") ? ".mp4" : ".mov";
    const std::string codec = format.codec == "h264" ? "" : "_" + format.codec;
    return (fs::path(outDir) / (fs::path(source).stem().string() + "_" + pathHash(source) + "_proxy_" +
                                std::to_string(format.height) + "p" + codec + ext))
        .string();
}

std::string freshProxyPathFor(const std::string& source, const std::string& outDir, const ProxyFormat& format) {
    namespace fs = std::filesystem;
    const fs::path base = proxyPathFor(source, outDir, format);
    std::error_code ec;
    if (!fs::exists(base, ec)) return base.string();
    for (int n = 2;; ++n) {
        const fs::path p = base.parent_path() / (base.stem().string() + "_" + std::to_string(n) + base.extension().string());
        if (!fs::exists(p, ec)) return p.string();
    }
}

Result<void> checkProxyMatches(const MediaInfo& original, const MediaInfo& proxy) {
    if (!original.hasVideo || original.isStill) return makeError("proxies are only for video files");
    if (!proxy.hasVideo || proxy.isStill) return makeError("the proxy has no video");
    // Containers store rates differently (30000/1001 vs 2997/100): compare to 0.1%.
    const double f0 = original.frameRate.fps.toDouble(), f1 = proxy.frameRate.fps.toDouble();
    if (std::abs(f0 - f1) > 0.001 * f0)
        return makeError("frame rate differs: " + std::to_string(original.frameRate.fps.toDouble()) + " vs " +
                         std::to_string(proxy.frameRate.fps.toDouble()));
    const double frame = original.frameRate.frameDuration().toDouble();
    const double dd = std::abs((original.duration - proxy.duration).toDouble());
    if (dd > frame + 1e-9) return makeError("length differs by " + std::to_string(dd) + " s");
    const double ar0 = double(original.width) / std::max(1, original.height);
    const double ar1 = double(proxy.width) / std::max(1, proxy.height);
    if (std::abs(ar0 - ar1) > 0.01 * ar0) return makeError("picture shape differs");
    if (original.hasAudio && !proxy.hasAudio) return makeError("the original has audio and the proxy has none");
    return {};
}

Result<void> attachProxy(MediaPool& pool, const std::string& original, const std::string& proxy) {
    auto a = pool.probe(original);
    if (!a) return a.error();
    auto b = pool.probe(proxy);
    if (!b) return b.error();
    if (auto r = checkProxyMatches(a.value(), b.value()); !r) return makeError("cannot attach proxy: " + r.error().message);
    pool.setProxy(original, proxy);
    return {};
}

Result<std::string> createProxy(const std::string& source, const std::string& outDir, const ProxyFormat& format,
                                std::function<void(double)> onProgress, const std::atomic<bool>* cancel) {
    return createProxyFile(source, proxyPathFor(source, outDir, format), format, std::move(onProgress), cancel);
}

Result<std::string> createProxyFile(const std::string& source, const std::string& outPath, const ProxyFormat& format,
                                    std::function<void(double)> onProgress, const std::atomic<bool>* cancel) {
    namespace fs = std::filesystem;
    if (!validProxyCodec(format.codec)) return makeError("unknown proxy codec: " + format.codec);
    // A coding this machine cannot encode here is refused with the reason before any file is made, the same way an
    // export row refuses: never a proxy in another coding under the name that was asked for.
    if (const std::string why = proxyCodecUnavailable(format.codec, nullptr); !why.empty())
        return makeError("cannot write a " + format.codec + " proxy: " + why);
    auto rr = openMediaReader(source);
    if (!rr) return rr.error();
    MediaReader& in = *rr.value();
    const MediaInfo info = in.info();
    if (!info.hasVideo || info.isStill) return makeError("proxies are only for video files: " + source);
    std::error_code ec;
    const fs::path out = outPath;
    fs::create_directories(out.parent_path(), ec);
    const fs::path part = partPathFor(out.string());

    EncodeSettings es;
    const int height = std::max(2, std::min(format.height, info.height)) & ~1;
    es.height = height;
    es.width = std::max(2, int(std::lround(double(info.width) * height / std::max(1, info.height)))) & ~1;
    es.frameRate = info.frameRate;
    es.crf = 26;
    es.preset = "veryfast";
    if (format.codec == "hevc") {
        es.videoCodec = "hevc";  // the family: a hardware encoder when one opened here, the GPL process otherwise
    } else if (format.codec == "prores") {
        es.videoCodec = "prores_ks";  // FFmpeg's own encoder (LGPL)
        es.profile = "proxy";
        es.videoBitrate = 0;
    } else if (format.codec == "dnxhr") {
        es.videoCodec = "dnxhd";
        es.profile = "dnxhr_lb";
        es.videoBitrate = 0;
    }
    es.gop = 1 + int(std::lround(info.frameRate.fps.toDouble() / 2));  // keyframe every half second
    es.withAudio = info.hasAudio;
    if (info.hasAudio) es.audioFormat = AudioFormat{info.sampleRate > 0 ? info.sampleRate : 48000, std::max(1, std::min(info.channels, 2))};
    es.audioBitrate = 128'000;
    auto wr = createMediaWriter(part.string(), es);
    if (!wr) return wr.error();
    MediaWriter& w = *wr.value();

    const Rational fd = info.frameRate.frameDuration();
    const int64_t frames = std::max<int64_t>(1, int64_t(std::llround((info.duration / fd).toDouble())));
    const size_t spf = es.withAudio ? size_t(std::llround(es.audioFormat.sampleRate * fd.toDouble())) : 0;
    int64_t audioDone = 0;
    for (int64_t i = 0; i < frames; ++i) {
        if (cancel && cancel->load()) {
            wr.value().reset();  // close the file before removing it
            fs::remove(part, ec);
            return makeError("proxy cancelled");
        }
        const Time t = Rational(i) * fd;
        auto f = in.videoFrame(t);
        if (!f) return f.error();
        Image small = ops::resize(*f.value(), es.width, es.height);
        if (auto r = w.writeVideo(small); !r) return r.error();
        if (es.withAudio) {
            // Exact sample count per frame (keeps audio locked to video over long files).
            const int64_t target = int64_t(std::llround((Rational(i + 1) * fd).toDouble() * es.audioFormat.sampleRate));
            const size_t n = size_t(std::max<int64_t>(0, target - audioDone));
            auto a = in.audio(Rational(audioDone, es.audioFormat.sampleRate), n, es.audioFormat);
            if (a) { if (auto r = w.writeAudio(a.value()); !r) return r.error(); }
            audioDone += int64_t(n);
        }
        if (onProgress && (i % 10 == 0 || i + 1 == frames)) onProgress(double(i + 1) / double(frames));
    }
    (void)spf;
    if (auto r = w.finish(); !r) return r.error();
    wr.value().reset();
    fs::remove(out, ec);
    fs::rename(part, out, ec);
    if (ec) return makeError("proxy rename: " + ec.message());
    return out.string();
}

} // namespace qd

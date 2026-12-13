// Draft Core engine (Qassimz Draft) - proxy generation.
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "qd/image/ImageOps.h"
#include "qd/project/Project.h"

namespace qd {

std::string proxyPathFor(const std::string& source, const std::string& outDir) {
    namespace fs = std::filesystem;
    return (fs::path(outDir) / (fs::path(source).stem().string() + "_proxy.mp4")).string();
}

Result<std::string> createProxy(const std::string& source, const std::string& outDir, int height,
                                std::function<void(double)> onProgress, const std::atomic<bool>* cancel) {
    namespace fs = std::filesystem;
    auto rr = openMediaReader(source);
    if (!rr) return rr.error();
    MediaReader& in = *rr.value();
    const MediaInfo info = in.info();
    if (!info.hasVideo || info.isStill) return makeError("proxies are only for video files: " + source);
    std::error_code ec;
    fs::create_directories(outDir, ec);
    const fs::path out = proxyPathFor(source, outDir);
    const fs::path part = fs::path(outDir) / (fs::path(source).stem().string() + "_proxy.part.mp4");

    EncodeSettings es;
    height = std::max(2, std::min(height, info.height)) & ~1;
    es.height = height;
    es.width = std::max(2, int(std::lround(double(info.width) * height / std::max(1, info.height)))) & ~1;
    es.frameRate = info.frameRate;
    es.crf = 26;
    es.preset = "veryfast";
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

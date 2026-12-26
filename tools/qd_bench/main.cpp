// qd-bench - Draft Core performance benchmark (internal tool, links the engine directly).
//
// Measures, on this machine, what decides whether editing feels real-time:
//   1. decode   : frames/s reading H.264 1080p and UHD, CPU vs GPU decoder
//   2. render   : frames/s of a 1080p sequence with a typical effect stack, CPU vs GPU, Full and Half
//   3. playback : share of frames shown on time while playing that sequence with the adaptive profile
//   4. export   : frames/s exporting it to H.264, GPU encoder vs CPU encoder
// and prints the machine, the adaptive profile and a table; --out writes everything as JSON.
//
//   qd-bench [--quick] [--out report.json] [--media-dir DIR]
//   qd-bench --hands [--gpu] [--clip FILE] [--media-dir DIR]     only what a hand feels: see hands.cpp
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "qd/core/Json.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/perf/Profile.h"
#include "qd/perf/Stages.h"
#include "qd/playback/Playback.h"
#include "qd/render/RenderCache.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

int handsBench(const std::filesystem::path& mediaDir, const std::string& clip, bool gpu);  // hands.cpp

using namespace qd;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

struct Options {
    bool quick = false;
    bool hands = false, gpu = false;
    std::string clip;
    bool recalibrate = false;  // forget this machine's decode choices and measure again
    std::string out;
    fs::path mediaDir = fs::temp_directory_path() / "qd_bench";
};

// Moving shapes over a gradient, with fine detail, so the encoder and the effects have real work.
Image testFrame(int w, int h, int i) {
    Image img = ops::solid(w, h, Color(0.08f, 0.09f, 0.12f, 1));
    const float s = float(h) / 1080.0f;
    for (int k = 0; k < 12; ++k) {
        const float x = std::fmod(float(i * (7 + k) * 3) * s + float(k * 160) * s, float(w));
        const float y = float(h) * (0.05f + 0.075f * float(k));
        ops::drawRect(img, {x, y}, {140 * s, 60 * s}, Color(0.2f + 0.06f * float(k), 0.5f, 1.0f - 0.07f * float(k), 1));
    }
    for (int k = 0; k < 40; ++k) {
        const float x = float((i * 13 + k * 97) % w), y = float((k * 61 + i * 5) % h);
        ops::drawRect(img, {x, y}, {6 * s, 6 * s}, Color(1, 1, 1, 1));
    }
    return img;
}

// H.264 test clip; reused across runs when it already exists.
std::string makeMedia(const Options& o, const std::string& name, int w, int h, int frames, const char* codec = "h264") {
    fs::create_directories(o.mediaDir);
    const fs::path p = o.mediaDir / name;
    if (fs::exists(p) && fs::file_size(p) > 0) return p.string();
    EncodeSettings es;
    es.width = w;
    es.height = h;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = codec;
    es.crf = 20;
    es.withAudio = true;
    es.audioFormat = AudioFormat{48000, 2};
    std::printf("  making %s (%dx%d, %d frames)...\n", name.c_str(), w, h, frames);
    std::fflush(stdout);
    auto wr = createMediaWriter(p.string(), es);
    if (!wr) {
        std::printf("  cannot create %s: %s\n", name.c_str(), wr.error().message.c_str());
        return {};
    }
    for (int i = 0; i < frames; ++i) {
        if (!wr.value()->writeVideo(testFrame(w, h, i))) return {};
        AudioBuffer a(1920, 2);
        for (size_t s = 0; s < 1920; ++s) {
            const float v = 0.3f * std::sin(2 * 3.14159265f * 440 * float(size_t(i) * 1920 + s) / 48000);
            a.data()[s * 2] = a.data()[s * 2 + 1] = v;
        }
        (void)wr.value()->writeAudio(a);
    }
    if (!wr.value()->finish()) return {};
    // No encoder for that codec here (the writer fell back to another one): skip this clip.
    auto probe = openMediaReader(p.string());
    if (!probe || probe.value()->info().videoCodec != codec) {
        std::printf("  no %s encoder on this machine: skipping %s\n", codec, name.c_str());
        return {};
    }
    return p.string();
}

Json decodeBench(const std::string& path, const std::string& label, HardwareMode mode, int frames) {
    Json j = Json::object();
    j["media"] = label;
    j["mode"] = mode == HardwareMode::Off ? "cpu" : mode == HardwareMode::On ? "gpu" : "auto";
    setHardwareDecoding(mode);
    auto r = openMediaReader(path);
    setHardwareDecoding(HardwareMode::Auto);
    if (!r) {
        j["error"] = r.error().message;
        return j;
    }
    auto& reader = *r.value();
    const Rational fd = reader.info().frameRate.fps.inverse();
    (void)reader.videoFrame(Rational(0));  // open + first frame outside the timing
    const auto t0 = Clock::now();
    int n = 0;
    for (int i = 1; i <= frames; ++i, ++n) {
        if (!reader.videoFrame(Rational(i) * fd)) break;
    }
    const double s = since(t0);
    j["decoder"] = reader.info().videoDecoder;
    j["frames"] = n;
    j["fps"] = s > 0 ? double(n) / s : 0.0;
    return j;
}

struct Bench {
    ProjectPtr project = std::make_shared<Project>();
    std::unique_ptr<Editor> editor = std::make_unique<Editor>(project);
    SequencePtr seq;
    bool ok = false;

    // 1080p25 sequence: the clip with a basic correction, a blur and a scaled picture-in-picture copy on V2.
    explicit Bench(const std::string& media) {
        if (media.empty()) return;
        seq = project->addSequence("Bench", 1920, 1080, FrameRate{Rational(25)});
        auto v1 = editor->addTrack(*seq, TrackType::Video);
        auto v2 = editor->addTrack(*seq, TrackType::Video);
        auto a = editor->addMediaClip(*seq, v1.value()->id, media, Rational(0));
        auto b = editor->addMediaClip(*seq, v2.value()->id, media, Rational(0));
        if (!a || !b) return;
        auto lum = editor->addEffect(*seq, a.value()->id, "fx.color.lumetri_basic");
        if (lum) {
            lum.value()->setFloat("exposure", 0.3f);
            lum.value()->setFloat("saturation", 120.0f);
        }
        auto blur = editor->addEffect(*seq, b.value()->id, "filter.blur");
        if (blur) blur.value()->setFloat("radius", 6.0f);
        (void)editor->addEffect(*seq, b.value()->id, "filter.vignette");
        (void)editor->modifyClip(*seq, b.value()->id, "pip", [](Clip& c) {
            c.motion.scale.set(Vec2{0.4f, 0.4f});
            c.motion.position.set(Vec2{500, -240});  // offset from the frame centre
        });
        ok = true;
    }
};

Json renderBench(Bench& b, RenderBackend backend, float quality, int frames) {
    Json j = Json::object();
    j["backend"] = backend == RenderBackend::Gpu ? "gpu" : "cpu";
    j["quality"] = double(quality);
    Renderer r(*b.project);
    RenderSettings rs;
    rs.quality = quality;
    rs.backend = backend;
    const Rational fd = b.seq->frameRate.fps.inverse();
    if (!r.renderFrame(*b.seq, Rational(0), rs)) {  // warm-up: device, shaders, readers
        j["error"] = "render failed";
        return j;
    }
    perf::resetStageTimes();
    perf::enableStageTiming(true);
    const auto t0 = Clock::now();
    int n = 0;
    for (int i = 1; i <= frames; ++i, ++n) {
        if (!r.renderFrame(*b.seq, Rational(i) * fd, rs)) break;
    }
    const double s = since(t0);
    perf::enableStageTiming(false);
    Json stages = Json::object();
    const auto ms = perf::stageMillis();
    for (size_t k = 0; k < ms.size(); ++k) stages[perf::stageName(perf::Stage(k))] = n > 0 ? ms[k] / n : 0.0;
    j["stagesMsPerFrame"] = std::move(stages);
    j["frames"] = n;
    j["fps"] = s > 0 ? double(n) / s : 0.0;
    j["msPerFrame"] = n > 0 ? s * 1000.0 / n : 0.0;
    j["used"] = r.lastBackend();
    return j;
}

Json playbackBench(Bench& b, const perf::Profile& prof, double seconds) {
    Json j = Json::object();
    PlaybackEngine::Options o;
    o.quality = prof.playbackQuality(b.seq->width, b.seq->height);
    o.backend = prof.preferGpuRender ? RenderBackend::Auto : RenderBackend::Cpu;
    o.framesAhead = prof.framesAhead;
    PlaybackEngine pe(b.project, b.seq, o);
    pe.seek(Rational(0));
    pe.waitForFrame(0, 10000);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));  // let the prefetch fill like a user pressing play after a moment
    pe.play();
    const auto t0 = Clock::now();
    while (since(t0) < seconds) {
        (void)pe.frame();  // the program monitor asks ~every display refresh
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    pe.pause();
    const auto st = pe.stats();
    const double shown = double(st.framesShown), dropped = double(st.framesDropped);
    j["quality"] = double(o.quality);
    j["seconds"] = seconds;
    j["framesShown"] = int64_t(st.framesShown);
    j["framesDropped"] = int64_t(st.framesDropped);
    j["onTimePercent"] = shown + dropped > 0 ? 100.0 * shown / (shown + dropped) : 0.0;
    j["avgRenderMs"] = st.avgRenderMs;
    j["backend"] = st.backend;
    j["renderWorkers"] = st.renderWorkers;
    return j;
}

Json exportBench(Bench& b, const Options& o, HardwareMode hw, int frames) {
    Json j = Json::object();
    j["mode"] = hw == HardwareMode::Off ? "cpu" : "auto";
    Renderer r(*b.project);
    Renderer::ExportOptions eo;
    eo.encode.width = 1920;
    eo.encode.height = 1080;
    eo.encode.frameRate = b.seq->frameRate;
    eo.encode.videoCodec = "h264";
    eo.encode.hardware = hw;
    eo.encode.allowGpl = false;  // what a commercial build ships with
    eo.encode.audioFormat = AudioFormat{48000, 2};
    eo.rangeEnd = Rational(frames) * b.seq->frameRate.fps.inverse();
    std::string enc;
    eo.onEncoder = [&](const std::string& e) { enc = e; };
    const fs::path out = o.mediaDir / (std::string("export_") + (hw == HardwareMode::Off ? "cpu" : "auto") + ".mp4");
    const auto t0 = Clock::now();
    auto res = r.exportSequence(*b.seq, out.string(), eo);
    const double s = since(t0);
    if (!res) {
        j["error"] = res.error().message;
        return j;
    }
    j["encoder"] = enc;
    j["frames"] = frames;
    j["fps"] = s > 0 ? double(frames) / s : 0.0;
    fs::remove(out);
    return j;
}

std::string str(const Json& j, const char* key) { return j.at(key).isString() ? j.at(key).asString() : std::string(); }

std::string num(const Json& j, const char* key, int digits = 1) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, j.at(key).asNumber());
    return buf;
}

} // namespace

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--quick")) o.quick = true;
        else if (!std::strcmp(argv[i], "--recalibrate")) o.recalibrate = true;
        else if (!std::strcmp(argv[i], "--hands")) o.hands = true;
        else if (!std::strcmp(argv[i], "--gpu")) o.gpu = true;
        else if (!std::strcmp(argv[i], "--clip") && i + 1 < argc) o.clip = argv[++i];
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) o.out = argv[++i];
        else if (!std::strcmp(argv[i], "--media-dir") && i + 1 < argc) o.mediaDir = argv[++i];
        else {
            std::printf("usage: qd-bench [--quick] [--recalibrate] [--hands [--gpu] [--clip FILE]] [--out report.json] [--media-dir DIR]\n");
            return 2;
        }
    }
    if (!mediaBackendAvailable()) {
        std::printf("qd-bench needs the FFmpeg media backend.\n");
        return 1;
    }
    if (o.hands) return handsBench(o.mediaDir, o.clip, o.gpu);
    const auto& machine = perf::measuredMachine();
    const auto& prof = perf::currentProfile();
    std::printf("Draft Core benchmark\n");
    std::printf("  CPU : %s (%u cores / %u threads)\n", machine.cpu.c_str(), machine.physicalCores, machine.logicalCores);
    std::printf("  RAM : %.1f GB   OS: %s\n", double(machine.ramBytes) / double(1ull << 30), machine.os.c_str());
    std::printf("  GPU : %s\n", machine.hasGpu ? machine.gpuName.c_str() : "none");
    std::printf("Adaptive profile:\n");
    for (const auto& n : prof.notes) std::printf("  - %s\n", n.c_str());

    const int decodeFrames = o.quick ? 60 : 200;
    const int renderFrames = o.quick ? 25 : 75;
    const int exportFrames = o.quick ? 50 : 150;
    const double playSeconds = o.quick ? 3.0 : 6.0;

    std::printf("\nPreparing test media in %s\n", o.mediaDir.string().c_str());
    const std::string hd = makeMedia(o, "bench_1080p.mp4", 1920, 1080, 250);
    const std::string uhd = makeMedia(o, "bench_2160p.mp4", 3840, 2160, 125);
    const std::string uhdHevc = makeMedia(o, "bench_2160p_hevc.mp4", 3840, 2160, 125, "hevc");
    if (hd.empty()) return 1;

    Json report = Json::object();
    report["machine"] = perf::toJson(machine);
    report["profile"] = prof.toJson();
    report["quick"] = o.quick;

    std::printf("\n%-46s %10s   %s\n", "test", "result", "details");
    auto row = [](const std::string& name, const std::string& value, const std::string& details) {
        std::printf("%-46s %10s   %s\n", name.c_str(), value.c_str(), details.c_str());
        std::fflush(stdout);
    };

    if (o.recalibrate) resetDecodeCalibration();
    Json dec = Json::array();
    for (const auto& [path, label] : {std::pair{hd, std::string("1080p")}, std::pair{uhd, std::string("2160p")},
                                      std::pair{uhdHevc, std::string("2160p HEVC")}}) {
        if (path.empty()) continue;
        for (HardwareMode m : {HardwareMode::Off, HardwareMode::On, HardwareMode::Auto}) {
            Json j = decodeBench(path, label, m, std::min(decodeFrames, label == "1080p" ? 245 : 120));
            row("decode " + label + (m == HardwareMode::Off ? " (CPU)" : m == HardwareMode::On ? " (GPU)" : " (Auto)"),
                j.at("error").isString() ? "error" : num(j, "fps") + " fps", str(j, "error").empty() ? str(j, "decoder") : str(j, "error"));
            dec.push(std::move(j));
        }
    }
    report["decode"] = std::move(dec);
    Json cal = Json::array();
    for (const auto& c : decodeChoices()) {
        row("auto decode: " + c.key, c.gpu ? "GPU" : "CPU",
            "CPU " + std::to_string(int(c.cpuFps)) + " fps, GPU " + std::to_string(int(c.gpuFps)) + " fps (measured once, decode only)");
        Json j = Json::object();
        j["key"] = c.key;
        j["gpu"] = c.gpu;
        j["cpuFps"] = c.cpuFps;
        j["gpuFps"] = c.gpuFps;
        cal.push(std::move(j));
    }
    report["decodeCalibration"] = std::move(cal);
    report["decodeCalibrationFile"] = decodeCalibrationFile();

    Bench b(hd);
    if (!b.ok) {
        std::printf("could not build the benchmark sequence\n");
        return 1;
    }
    Json ren = Json::array();
    std::vector<RenderBackend> backends{RenderBackend::Cpu};
    if (gpu::defaultDevice()) backends.push_back(RenderBackend::Gpu);
    for (RenderBackend be : backends) {
        for (float q : {1.0f, 0.5f}) {
            Json j = renderBench(b, be, q, renderFrames);
            row(std::string("render 1080p ") + (be == RenderBackend::Gpu ? "GPU" : "CPU") + (q == 1.0f ? " Full" : " Half"),
                j.at("error").isString() ? "error" : num(j, "fps") + " fps", num(j, "msPerFrame") + " ms/frame");
            if (j.at("stagesMsPerFrame").isObject()) {  // where the time went (ms per frame, all threads)
                std::string parts;
                for (const auto& [k, v] : j.at("stagesMsPerFrame").asObject()) {
                    char buf[48];
                    std::snprintf(buf, sizeof buf, "%s %.1f  ", k.c_str(), v.asNumber());
                    parts += buf;
                }
                row("    stages", "", parts);
            }
            ren.push(std::move(j));
        }
    }
    report["render"] = std::move(ren);

    Json pb = playbackBench(b, prof, playSeconds);
    row("playback 1080p (profile)", num(pb, "onTimePercent", 0) + " %",
        "on time, quality " + num(pb, "quality", 2) + ", " + num(pb, "avgRenderMs") + " ms/frame, " +
        std::to_string(pb.at("renderWorkers").asInt()) + " workers, " + str(pb, "backend"));
    report["playback"] = pb;

    // Disk render cache: Render In to Out, then reading green frames back, then playback from them.
    {
        Json rc = Json::object();
        const fs::path dir = o.mediaDir / "render-cache";
        fs::remove_all(dir);
        b.project->renderCache = std::make_shared<RenderCache>(dir.string());
        const int n = o.quick ? 50 : 100;
        const Rational fd = b.seq->frameRate.fps.inverse();
        auto t0 = Clock::now();
        auto pr = renderPreviews(*b.project, *b.seq, Rational(0), Rational(n) * fd);
        const double renderS = since(t0);
        if (!pr) {
            rc["error"] = pr.error().message;
            row("render previews 1080p", "error", pr.error().message);
        } else {
            const auto st = b.project->renderCache->stats();
            rc["rendered"] = pr.value().rendered;
            rc["skipped"] = pr.value().skipped;
            rc["failed"] = pr.value().failed;
            rc["renderFps"] = renderS > 0 ? double(pr.value().rendered) / renderS : 0.0;
            rc["mbPerFrame"] = st.frames ? double(st.bytes) / double(st.frames) / double(1 << 20) : 0.0;
            Renderer r(*b.project);
            t0 = Clock::now();
            int read = 0;
            for (int i = 0; i < n; ++i)
                if (r.renderFrame(*b.seq, Rational(i) * fd) && r.lastBackend() == "render cache") ++read;
            const double readS = since(t0);
            rc["readFps"] = readS > 0 ? double(read) / readS : 0.0;
            rc["readFrames"] = read;
            row("render previews 1080p (In to Out)", num(rc, "renderFps") + " fps",
                std::to_string(pr.value().rendered) + " frames stored, " + num(rc, "mbPerFrame", 2) + " MB/frame");
            row("play from render cache 1080p", num(rc, "readFps") + " fps",
                "green frames read back (" + std::to_string(read) + "/" + std::to_string(n) + ")");
            Json pbc = playbackBench(b, prof, std::min(playSeconds, double(n) / 25.0));
            row("playback 1080p, rendered (green)", num(pbc, "onTimePercent", 0) + " %",
                "on time, quality " + num(pbc, "quality", 2) + ", " + num(pbc, "avgRenderMs") + " ms/frame");
            rc["playback"] = pbc;
        }
        report["renderCache"] = std::move(rc);
        b.project->renderCache.reset();
        fs::remove_all(dir);
    }

    // Smart rendering: a 1080p ProRes HQ clip exported to ProRes HQ, untouched (copied) and fully re-encoded.
    {
        Json sr = Json::object();
        const int n = o.quick ? 50 : 100;
        const std::string src = (o.mediaDir / "smart_src.mov").string();
        EncodeSettings es;
        es.width = 1920;
        es.height = 1080;
        es.frameRate = FrameRate{Rational(25)};
        es.videoCodec = "prores_ks";
        es.profile = "hq";
        es.hardware = HardwareMode::Off;
        es.withAudio = false;
        bool made = false;
        if (auto wr = createMediaWriter(src, es)) {
            made = true;
            for (int i = 0; i < n && made; ++i) {
                Image img = ops::solid(1920, 1080, Color(0.2f, 0.25f, 0.3f, 1));
                ops::drawRect(img, {float(i * 37 % 1800), 300}, {120, 400}, Color(0.9f, 0.6f, 0.2f, 1));
                made = static_cast<bool>(wr.value()->writeVideo(img));
            }
            made = made && static_cast<bool>(wr.value()->finish());
        }
        if (made) {
            auto project = std::make_shared<Project>();
            Editor ed(project);
            auto seq = project->addSequence("Smart", 1920, 1080, FrameRate{Rational(25)});
            auto v = ed.addTrack(*seq, TrackType::Video);
            (void)ed.addMediaClip(*seq, v.value()->id, src, Rational(0));
            for (bool smart : {true, false}) {
                Renderer r(*project);
                Renderer::ExportOptions eo;
                eo.encode = es;
                eo.encode.withAudio = false;
                eo.smartRender = smart;
                const fs::path out = o.mediaDir / (smart ? "smart_on.mov" : "smart_off.mov");
                const auto t0 = Clock::now();
                auto res = r.exportSequence(*seq, out.string(), eo);
                const double secs = since(t0);
                Json j = Json::object();
                j["fps"] = res && secs > 0 ? double(n) / secs : 0.0;
                j["copied"] = r.lastExportStats().copied;
                row(std::string("export 1080p ProRes HQ ") + (smart ? "(smart render)" : "(re-encode)"),
                    res ? num(j, "fps") + " fps" : "error",
                    res ? std::to_string(r.lastExportStats().copied) + "/" + std::to_string(n) + " frames copied" : res.error().message);
                sr[smart ? "smart" : "reencode"] = std::move(j);
                fs::remove(out);
            }
        }
        fs::remove(src);
        report["smartRender"] = std::move(sr);
    }

    Json ex = Json::array();
    for (HardwareMode m : {HardwareMode::Auto, HardwareMode::Off}) {
        Json j = exportBench(b, o, m, exportFrames);
        row(std::string("export 1080p H.264 ") + (m == HardwareMode::Off ? "(CPU)" : "(Auto)"),
            j.at("error").isString() ? "error" : num(j, "fps") + " fps", str(j, "error").empty() ? str(j, "encoder") : str(j, "error"));
        ex.push(std::move(j));
    }
    report["export"] = std::move(ex);

    if (!o.out.empty()) {
        std::ofstream f(o.out, std::ios::binary);
        f << report.dump() << "\n";
        std::printf("\nreport written to %s\n", o.out.c_str());
    }
    return 0;
}

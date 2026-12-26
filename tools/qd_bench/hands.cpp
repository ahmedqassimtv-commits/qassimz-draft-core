// qd-bench --hands: what a hand on the program feels with a 4K file that has a key frame only every five seconds.
//   click   : a jump anywhere: until something of that place is seen, and until the very frame is
//   drag    : across the whole file in two seconds, at sixty moves a second; and slowly backwards
//   play    : the first second after Play, pressed at once after a jump and after a rest
//   preview : frames a second at a half and a quarter of the size
//   export  : frames a second to H.264, and where the time went
// Counts of frames decoded stand beside the times: they are the same on every computer.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "qd/media/Media.h"
#include "qd/perf/Stages.h"
#include "qd/playback/Playback.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kFrames = 500, kGop = 125;

double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
void rest(double ms) { std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(ms)); }

// A picture with detail everywhere, which moves: as much for a decoder to do as a camera's.
std::string makeClip(const fs::path& dir) {
    fs::create_directories(dir);
    const fs::path file = dir / "hands_2160p_gop125.mp4";
    if (fs::exists(file) && fs::file_size(file) > 0) return file.string();
    constexpr int w = 3840, h = 2160, spare = 1024;
    std::vector<uint8_t> field(std::size_t(w + spare) * std::size_t(h) * 4);
    std::mt19937 dice(7);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w + spare; ++x) {
            uint8_t* px = &field[(std::size_t(y) * std::size_t(w + spare) + std::size_t(x)) * 4];
            const double soft = 110 + 60 * std::sin(x * 0.013) * std::cos(y * 0.017) + 30 * std::sin((x + y) * 0.11);
            const int grain = int(dice() % 13) - 6;
            for (int c = 0; c < 3; ++c) px[c] = uint8_t(std::clamp(int(soft) + grain + c * 12, 0, 255));
            px[3] = 255;
        }
    EncodeSettings es;
    es.width = w, es.height = h, es.frameRate = FrameRate{Rational(25)}, es.videoCodec = "h264", es.gop = kGop, es.crf = 24;
    es.audioFormat = AudioFormat{48000, 2};
    std::printf("making %s ...\n", file.string().c_str());
    std::fflush(stdout);
    auto writer = createMediaWriter(file.string(), es);
    if (!writer) return {};
    for (int i = 0; i < kFrames; ++i) {
        std::vector<uint8_t> px(std::size_t(w) * h * 4);
        const int to = (i * 6) % spare;
        for (int y = 0; y < h; ++y)
            std::copy_n(&field[(std::size_t(y) * std::size_t(w + spare) + std::size_t(to)) * 4], std::size_t(w) * 4, &px[std::size_t(y) * w * 4]);
        for (int y = 200; y < 700; ++y)  // something that goes its own way
            std::fill_n(&px[(std::size_t(y) * w + std::size_t((i * 23) % (w - 500))) * 4], 500 * 4, uint8_t(i % 250));
        if (!writer.value()->writeVideo(Image::fromRGBA8(std::move(px), w, h, w * 4))) return {};
        AudioBuffer sound(1920, 2);
        for (std::size_t s = 0; s < 1920; ++s) sound.data()[s * 2] = sound.data()[s * 2 + 1] = 0.2f * float(std::sin(0.05 * double(std::size_t(i) * 1920 + s)));
        if (!writer.value()->writeAudio(sound)) return {};
    }
    return writer.value()->finish() ? file.string() : std::string();
}

struct Counts {
    Counts() { perf::resetStageTimes(); perf::enableStageTiming(true); m_cpu = std::clock(); }
    ~Counts() { perf::enableStageTiming(false); }
    std::string text() const {
        char buf[200];
        using perf::Work;
        std::snprintf(buf, sizeof buf, "decoded %lld, let off %lld, jumps %lld, glimpses %lld, given up %lld, cpu %.1f s", static_cast<long long>(perf::workDone(Work::Decoded)),
                      static_cast<long long>(perf::workDone(Work::Passed)), static_cast<long long>(perf::workDone(Work::Sought)),
                      static_cast<long long>(perf::workDone(Work::Glimpsed)), static_cast<long long>(perf::workDone(Work::GivenUp)),
                      double(std::clock() - m_cpu) / CLOCKS_PER_SEC);
        return buf;
    }

private:
    std::clock_t m_cpu = 0;
};

struct Desk {
    ProjectPtr project = std::make_shared<Project>();
    SequencePtr seq;
    std::unique_ptr<PlaybackEngine> engine;
    Desk(const std::string& file, RenderBackend backend, float quality) {
        seq = project->addSequence("hands", 1920, 1080, FrameRate{Rational(25)});
        Editor e(project);
        auto v = e.addTrack(*seq, TrackType::Video), a = e.addTrack(*seq, TrackType::Audio);
        (void)e.addMediaClip(*seq, v.value()->id, file, Rational(0));
        (void)e.addMediaClip(*seq, a.value()->id, file, Rational(0));
        PlaybackEngine::Options o;
        o.quality = quality, o.backend = backend;
        engine = std::make_unique<PlaybackEngine>(project, seq, o);
        engine->waitForFrame(0, 20000);
        rest(400);
    }
    Time at(int frame) const { return seq->frameRate.timeOfFrame(frame); }
    int64_t shown() const { int64_t i = -1; engine->frame(&i); return i; }
};

struct Spread {
    std::vector<double> v;
    double mean() const { double s = 0; for (double x : v) s += x; return v.empty() ? 0 : s / double(v.size()); }
    double worst() const { return v.empty() ? 0 : *std::max_element(v.begin(), v.end()); }
};

void click(const std::string& file, RenderBackend backend) {
    Desk d(file, backend, 0.5f);
    Counts counts;
    Spread sight, exact;
    for (const int f : {330, 90, 470, 200, 118, 401, 30, 249, 360, 160}) {
        const uint64_t before = d.engine->picture();
        const auto t0 = Clock::now();
        d.engine->seek(d.at(f));
        double first = -1;
        while (msSince(t0) < 20000) {
            if (first < 0 && d.engine->picture() != before) first = msSince(t0);
            if (d.shown() == f) break;
            rest(1);
        }
        exact.v.push_back(msSince(t0));
        sight.v.push_back(first < 0 ? exact.v.back() : first);
        rest(120);
    }
    std::printf("click    something of it after %4.0f ms (worst %4.0f), the frame after %4.0f ms (worst %4.0f)   %s\n", sight.mean(), sight.worst(), exact.mean(), exact.worst(), counts.text().c_str());
}

void drag(const std::string& file, RenderBackend backend, const char* name, int from, int to, int moves) {
    Desk d(file, backend, 0.5f);
    d.engine->seek(d.at(from));
    d.engine->waitForFrame(from, 20000);
    rest(300);
    Counts counts;
    uint64_t seen = d.engine->picture();
    int pictures = 0;
    double off = 0;
    int looks = 0;
    Spread gaps;
    auto last = Clock::now();
    const auto t0 = Clock::now();
    const auto look = [&] {
        if (const uint64_t now = d.engine->picture(); now != seen) {
            seen = now, ++pictures;
            gaps.v.push_back(msSince(last));
            last = Clock::now();
        }
    };
    for (int i = 1; i <= moves; ++i) {
        const int f = from + int(std::lround(double(to - from) * i / moves));
        d.engine->scrub(d.at(f));
        while (msSince(t0) < i * 1000.0 / 60) { look(); rest(1); }
        off += std::abs(double(d.shown() - f)), ++looks;
    }
    gaps.v.push_back(msSince(last));
    const double went = msSince(t0);
    const auto released = Clock::now();
    while (d.shown() != to && msSince(released) < 20000) rest(1);
    std::printf("%-8s %3d pictures in %.1f s, longest without a new one %4.0f ms, on average %5.1f frames off, the last frame %4.0f ms after the hand stopped   %s\n", name, pictures, went / 1000, gaps.worst(), off / std::max(1, looks),
                msSince(released), counts.text().c_str());
}

void play(const std::string& file, RenderBackend backend, bool rested) {
    Desk d(file, backend, 0.25f);
    Counts counts;
    const int from = 330;
    d.engine->seek(d.at(from));
    if (rested) {
        d.engine->waitForFrame(from, 20000);
        rest(600);
    }
    const auto before = d.engine->stats();
    const auto t0 = Clock::now();
    d.engine->play();
    double first = -1;
    std::vector<float> sound(480 * 2);
    int calls = 0;
    int64_t seen = -1;
    int pictures = 0;
    while (msSince(t0) < 1500) {
        while (calls * 10 <= msSince(t0)) d.engine->pullAudio(sound.data(), 480), ++calls;
        const int64_t now = d.shown();
        if (now > from && now != seen) {
            if (first < 0) first = msSince(t0);
            ++pictures;
        }
        seen = now;
        rest(2);
    }
    const auto after = d.engine->stats();
    std::printf("%-8s first new frame after %4.0f ms, %d pictures and %llu dropped in 1.5 s, sound ran dry %llu times   %s\n", rested ? "play" : "play now", first, pictures,
                static_cast<unsigned long long>(after.framesDropped - before.framesDropped), static_cast<unsigned long long>(after.audioUnderruns - before.audioUnderruns), counts.text().c_str());
}

void stages(int n) {
    const auto ms = perf::stageMillis();
    for (std::size_t i = 0; i < ms.size(); ++i)
        if (ms[i] > 0) std::printf("  %s %.1f", perf::stageName(perf::Stage(i)), ms[i] / n);
    std::printf(" ms a frame\n");
}

void preview(const std::string& file, RenderBackend backend, float quality) {
    Desk d(file, RenderBackend::Cpu, 0.25f);
    d.engine.reset();
    Renderer r(*d.project);
    RenderSettings rs;
    rs.quality = quality, rs.backend = backend, rs.forDisplay = true;
    (void)r.renderFrame(*d.seq, d.at(0), rs);
    Counts counts;
    const auto t0 = Clock::now();
    constexpr int n = 60;
    for (int i = 1; i <= n; ++i) (void)r.renderFrame(*d.seq, d.at(i), rs);
    const double ms = msSince(t0);
    std::printf("preview  at %.2f: %5.1f frames a second   %s\n        ", double(quality), n * 1000 / ms, counts.text().c_str());
    stages(n);
}

void exported(const std::string& file, RenderBackend backend, const fs::path& dir, int frames) {
    Desk d(file, RenderBackend::Cpu, 0.25f);
    d.engine.reset();
    Renderer r(*d.project);
    if (backend == RenderBackend::Cpu) r.setGpuDevice(nullptr);
    Renderer::ExportOptions eo;
    eo.encode.videoCodec = "h264";
    eo.rangeEnd = d.at(frames);
    const std::string out = (dir / "hands_export.mp4").string();
    Counts counts;
    const auto t0 = Clock::now();
    const auto done = r.exportSequence(*d.seq, out, eo);
    const double ms = msSince(t0);
    if (!done) { std::printf("export   %s\n", done.error().message.c_str()); return; }
    std::printf("export   %5.1f frames a second   %s\n        ", frames * 1000 / ms, counts.text().c_str());
    stages(frames);
}

}  // namespace

int handsBench(const fs::path& dir, const std::string& clip, bool gpu) {
    const std::string file = clip.empty() ? makeClip(dir) : clip;
    if (file.empty()) { std::printf("no test clip\n"); return 1; }
    const RenderBackend backend = gpu ? RenderBackend::Auto : RenderBackend::Cpu;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    click(file, backend);
    drag(file, backend, "drag", 0, 499, 120);
    drag(file, backend, "back", 240, 165, 180);
    drag(file, backend, "on", 130, 230, 180);
    play(file, backend, true);
    play(file, backend, false);
    preview(file, backend, 1.0f);
    preview(file, backend, 0.5f);
    preview(file, backend, 0.25f);
    exported(file, backend, dir, 75);
    return 0;
}

// Time remapping (keyframed speed, frame holds) and in-between frames (Frame Blending, Optical Flow).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/audio/TimeRemap.h"
#include "qd/image/FrameInterp.h"
#include "qd/image/ImageOps.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define RTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define RCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

constexpr int kFrames = 75;

// 3 s, 320x180 @ 25: frame i has a white bar at x = 4i; audio 440 Hz.
std::string media() {
    static std::string path;
    if (!path.empty()) return path;
    auto dir = fs::temp_directory_path() / "qd_time_remap";
    fs::create_directories(dir);
    path = (dir / "bars.mp4").string();
    EncodeSettings es;
    es.width = 320;
    es.height = 180;
    es.frameRate = FrameRate{Rational(25)};
    es.audioFormat = AudioFormat{48000, 2};
    es.crf = 12;
    auto w = createMediaWriter(path, es);
    if (!w) return path = "";
    for (int i = 0; i < kFrames; ++i) {
        Image img = ops::solid(320, 180, Color(0.02f, 0.02f, 0.02f, 1));
        ops::drawRect(img, {float(i * 4), 0}, {4, 180}, Color(1, 1, 1, 1));
        MUST(w.value()->writeVideo(img));
        AudioBuffer a(1920, 2);
        for (size_t s = 0; s < 1920; ++s)
            a.data()[s * 2] = a.data()[s * 2 + 1] = 0.4f * std::sin(2 * 3.14159265f * 440 * float(i * 1920 + int(s)) / 48000);
        MUST(w.value()->writeAudio(a));
    }
    MUST(w.value()->finish());
    return path;
}

int shownFrame(const Image& img) {
    const int y = img.height() / 2;
    int first = -1, last = -1;
    for (int x = 0; x < img.width(); ++x)
        if (img.pixel(x, y).r > 0.5f) { if (first < 0) first = x; last = x; }
    if (first < 0) return -1;
    return static_cast<int>(std::lround(((first + last) * 0.5 - 1.5) / 4.0));
}

struct Fx {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    TrackPtr v1;
    ClipPtr clip;
    bool ok = false;
    Fx() {
        if (!mediaBackendAvailable() || media().empty()) return;
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        v1 = ed.addTrack(*seq, TrackType::Video).value();
        clip = ed.addMediaClip(*seq, v1->id, media(), Rational(0)).value();
        ok = true;
    }
    const Clip& c() const { return *seq->findClip(clip->id).second; }
    ConstImagePtr frame(Renderer& r, int f) { return r.renderFrame(*seq, seq->frameRate.timeOfFrame(f), {1.0f, RenderBackend::Cpu}).value(); }
};

// A textured square on a dark background, at x = cx (sub-pixel via bilinear placement).
Image square(float cx) {
    Image img = ops::solid(160, 96, Color(0.05f, 0.05f, 0.08f, 1));
    for (int y = 28; y < 68; ++y)
        for (int x = 0; x < 160; ++x) {
            const float lx = x - cx;
            if (lx < 0 || lx >= 40) continue;
            const float v = ((int(lx) / 5 + (y - 28) / 5) % 2) ? 0.9f : 0.35f;
            img.setPixel(x, y, Color(v, v * 0.8f, 0.3f, 1));
        }
    return img;
}

} // namespace

RTEST(remap_curve_math_is_exact_on_holds) {
    TimeRemapCurve c;
    c.keys = {{Rational(0), Rational(1)}, {Rational(1), Rational(0)}, {Rational(2), Rational(2)}};
    c.normalize();
    RCHECK(c.offsetAt(Rational(1, 2)) == Rational(1, 2));
    RCHECK(c.offsetAt(Rational(3, 2)) == Rational(1));          // frozen
    RCHECK(c.offsetAt(Rational(5, 2)) == Rational(2));          // 1 + 0 + 0.5*2
    RCHECK(c.offsetAt(Rational(-1, 2)) == Rational(-1, 2));     // before the start: first speed
    RCHECK(c.speedAt(Rational(3, 2)) == Rational(0));
    // Ramp 1x -> 3x over 2 s: offset = 2*1 + (3-1)*2/2 = 4.
    TimeRemapCurve r;
    r.keys = {{Rational(0), Rational(1), true}, {Rational(2), Rational(3)}};
    r.normalize();
    RCHECK(std::fabs(r.offsetAt(Rational(2)).toDouble() - 4.0) < 1e-6);
    RCHECK(std::fabs(r.offsetSeconds(1.0) - 1.5) < 1e-12 && std::fabs(r.speedSeconds(1.0) - 2.0) < 1e-12);
    // Slicing keeps the mapping: offset differences survive a razor anywhere, ramps included.
    for (const TimeRemapCurve* cur : {&c, &r})
        for (Rational cut : {Rational(1, 3), Rational(1), Rational(7, 5)}) {
            const TimeRemapCurve tail = cur->slice(cut, Rational(3));
            for (Rational l : {Rational(0), Rational(1, 4), Rational(1, 2)}) {
                const double want = (cur->offsetAt(cut + l) - cur->offsetAt(cut)).toDouble();
                RCHECK(std::fabs(tail.offsetAt(l).toDouble() - want) < 1e-5);
            }
        }
    // After Effects style keys: source 0 at 0, source 2 at 1 (2x), held after.
    auto ae = TimeRemapCurve::fromSourceKeys({{Rational(0), Rational(0)}, {Rational(1), Rational(2)}, {Rational(2), Rational(2)}});
    RCHECK(ae.offsetAt(Rational(1, 2)) == Rational(1) && ae.offsetAt(Rational(3, 2)) == Rational(2));
    // Extent finds the turnaround of a ramp through zero (1x -> -1x over 2 s peaks at offset 0.5).
    TimeRemapCurve back;
    back.keys = {{Rational(0), Rational(1), true}, {Rational(2), Rational(-1)}};
    back.normalize();
    const auto ext = back.extent(Rational(2));
    RCHECK(std::fabs(ext.second.toDouble() - 0.5) < 1e-5 && std::fabs(ext.first.toDouble()) < 1e-6);
    auto j = TimeRemapCurve::fromJson(r.toJson());
    RCHECK(j.keys.size() == 2 && j.keys[0].ramp && j.keys[1].speed == Rational(3));
}

RTEST(time_remapped_clip_shows_the_curve) {
    Fx fx;
    RCHECK(fx.ok);
    if (!fx.ok) return;
    // 1x for 0.4 s, freeze 0.4 s, then 2x.
    TimeRemapCurve c;
    c.keys = {{Rational(0), Rational(1)}, {Rational(2, 5), Rational(0)}, {Rational(4, 5), Rational(2)}};
    RCHECK(fx.ed.setTimeRemap(*fx.seq, fx.clip->id, c).ok());
    Renderer r(*fx.project);
    for (auto [f, want] : std::vector<std::pair<int, int>>{{0, 0}, {5, 5}, {12, 10}, {19, 10}, {20, 10}, {25, 20}, {30, 30}}) {
        const int got = shownFrame(*fx.frame(r, f));
        if (got != want) std::printf("  frame %d shows %d (want %d)\n", f, got, want);
        RCHECK(got == want);
    }
    // Constant speed can't be set on top; removing the curve gives normal playback back.
    RCHECK(!fx.ed.setClipSpeed(*fx.seq, fx.clip->id, Rational(2)).ok());
    RCHECK(fx.ed.setTimeRemap(*fx.seq, fx.clip->id, {}).ok());
    RCHECK(shownFrame(*fx.frame(r, 30)) == 30);
    RCHECK(fx.ed.undo() && !fx.c().timeRemap.empty());
}

RTEST(razor_and_trim_keep_a_remapped_picture) {
    Fx fx;
    RCHECK(fx.ok);
    if (!fx.ok) return;
    TimeRemapCurve c;
    c.keys = {{Rational(0), Rational(1, 2), true}, {Rational(1), Rational(2)}, {Rational(6, 5), Rational(0)}, {Rational(8, 5), Rational(1)}};
    RCHECK(fx.ed.setTimeRemap(*fx.seq, fx.clip->id, c).ok());
    Renderer r(*fx.project);
    std::vector<int> before;
    for (int f = 0; f < 60; ++f) before.push_back(shownFrame(*fx.frame(r, f)));
    RCHECK(fx.ed.splitClip(*fx.seq, fx.clip->id, Rational(3, 5)).ok());   // inside the ramp
    auto parts = fx.v1->clips;
    RCHECK(parts.size() == 2);
    if (parts.size() == 2) RCHECK(fx.ed.splitClip(*fx.seq, parts[1]->id, Rational(7, 5)).ok()); // inside the freeze
    int bad = 0;
    for (int f = 0; f < 60; ++f) bad += shownFrame(*fx.frame(r, f)) != before[size_t(f)];
    RCHECK(bad == 0);
}

RTEST(frame_hold_freezes_and_lengthens) {
    Fx fx;
    RCHECK(fx.ok);
    if (!fx.ok) return;
    RCHECK(fx.ed.insertFrameHold(*fx.seq, fx.clip->id, Rational(1), Rational(1, 2)).ok());
    RCHECK(fx.c().duration == Rational(7, 2));
    Renderer r(*fx.project);
    RCHECK(shownFrame(*fx.frame(r, 24)) == 24);
    RCHECK(shownFrame(*fx.frame(r, 25)) == 25 && shownFrame(*fx.frame(r, 36)) == 25); // held
    RCHECK(shownFrame(*fx.frame(r, 40)) == 27);                                     // continues after
    RCHECK(!fx.ed.insertFrameHold(*fx.seq, fx.clip->id, Rational(9), Rational(1)).ok());
}

RTEST(remapped_audio_follows_the_curve) {
    Fx fx;
    RCHECK(fx.ok);
    if (!fx.ok) return;
    // A constant 2x curve sounds like varispeed 2x.
    RCHECK(fx.ed.setClipSpeed(*fx.seq, fx.clip->id, Rational(2), false, false).ok());
    Renderer r(*fx.project);
    auto vari = r.renderAudio(*fx.seq, Rational(1, 4), 24000).value();
    RCHECK(fx.ed.setClipSpeed(*fx.seq, fx.clip->id, Rational(1)).ok());
    TimeRemapCurve two;
    two.keys = {{Rational(0), Rational(2)}};
    RCHECK(fx.ed.setTimeRemap(*fx.seq, fx.clip->id, two).ok());
    auto curve = r.renderAudio(*fx.seq, Rational(1, 4), 24000).value();
    float d = 0;
    for (size_t i = 0; i < curve.samples().size(); ++i) d = std::max(d, std::fabs(curve.samples()[i] - vari.samples()[i]));
    RCHECK(d < 1e-4f);
    // A freeze is silent.
    TimeRemapCurve hold;
    hold.keys = {{Rational(0), Rational(1)}, {Rational(1, 2), Rational(0)}, {Rational(1), Rational(1)}};
    RCHECK(fx.ed.setTimeRemap(*fx.seq, fx.clip->id, hold).ok());
    auto frozen = r.renderAudio(*fx.seq, Rational(3, 5), 9600).value();
    auto moving = r.renderAudio(*fx.seq, Rational(1, 10), 9600).value();
    RCHECK(frozen.peak() < 1e-4f && moving.peak() > 0.3f);
    // Chunking does not change a ramp.
    TimeRemapCurve ramp;
    ramp.keys = {{Rational(0), Rational(1, 2), true}, {Rational(2), Rational(2)}};
    RCHECK(fx.ed.setTimeRemap(*fx.seq, fx.clip->id, ramp).ok());
    auto whole = r.renderAudio(*fx.seq, Rational(1, 2), 19200).value();
    float worst = 0;
    for (int part = 0; part < 4; ++part) {
        auto p = r.renderAudio(*fx.seq, Rational(1, 2) + Rational(part * 4800, 48000), 4800).value();
        for (size_t i = 0; i < p.samples().size(); ++i)
            worst = std::max(worst, std::fabs(p.samples()[i] - whole.samples()[size_t(part) * 4800 * 2 + i]));
    }
    RCHECK(worst < 1e-6f);
}

RTEST(frame_blending_mixes_the_two_neighbours) {
    Fx fx;
    RCHECK(fx.ok);
    if (!fx.ok) return;
    RCHECK(fx.ed.setClipSpeed(*fx.seq, fx.clip->id, Rational(1, 2)).ok());
    RCHECK(fx.ed.modifyClip(*fx.seq, fx.clip->id, "blend", [](Clip& c) { c.frameInterpolation = FrameInterpolation::Blending; }).ok());
    Renderer r(*fx.project);
    // Timeline frame 21 = source 10.5: bars of frames 10 (x 40..43) and 11 (x 44..47) at about half strength.
    auto img = fx.frame(r, 21);
    const float a = img->pixel(41, 90).r, b = img->pixel(45, 90).r, off = img->pixel(60, 90).r;
    RCHECK(a > 0.35f && a < 0.7f && b > 0.35f && b < 0.7f && off < 0.1f);
    // Whole frames are untouched.
    RCHECK(shownFrame(*fx.frame(r, 20)) == 10 && fx.frame(r, 20)->pixel(41, 90).r > 0.85f);
}

RTEST(optical_flow_moves_instead_of_blending) {
    // Synthetic pair: a textured square moving 8 px. The in-between from flow is close to the square
    // drawn at the halfway point; a blend is not.
    const Image a = square(40), b = square(48), truth = square(44);
    const auto flow = interp::computeFlow(a, b);
    const float mu = flow.u[size_t(48) * flow.width + 60] * flow.scale; // inside the square
    RCHECK(std::fabs(mu - 8.0f) < 1.5f);
    const Image mid = interp::opticalFlow(a, b, 0.5f);
    const Image mix = interp::blend(a, b, 0.5f);
    const float eFlow = ops::meanAbsDiff(mid, truth), eBlend = ops::meanAbsDiff(mix, truth);
    std::printf("  in-between error: flow %.4f, blend %.4f\n", eFlow, eBlend);
    RCHECK(eFlow < eBlend * 0.6f);
    // Through the renderer: slow motion with optical flow shows one bar, halfway (not two faint ones).
    Fx fx;
    if (!fx.ok) return;
    RCHECK(fx.ed.setClipSpeed(*fx.seq, fx.clip->id, Rational(1, 2)).ok());
    RCHECK(fx.ed.modifyClip(*fx.seq, fx.clip->id, "flow", [](Clip& c) { c.frameInterpolation = FrameInterpolation::OpticalFlow; }).ok());
    Renderer r(*fx.project);
    auto img = fx.frame(r, 21);
    float peak = 0;
    int at = -1;
    for (int x = 30; x < 60; ++x)
        if (img->pixel(x, 90).r > peak) { peak = img->pixel(x, 90).r; at = x; }
    RCHECK(peak > 0.6f && at >= 41 && at <= 46);
}

// The GPU warp of an optical-flow in-between matches the CPU warp (same flows).
static void flowWarpGpuMatchesCpu() {
    auto dev = gpu::defaultDevice();
    if (!dev) return;
    Image a = ops::checkerboard(96, 64, 8, Color(0.2f, 0.3f, 0.4f, 1), Color(0.8f, 0.7f, 0.6f, 1));
    Image b = ops::solid(96, 64, Color(0.2f, 0.3f, 0.4f, 1));
    ops::composite(b, a, Mat3::translate({3, 2}));
    const auto flow = interp::computeFlowPair(a, b);
    for (float t : {0.25f, 0.5f, 0.8f}) {
        const Image cpu = interp::warpInBetween(a, b, flow, t);
        const Image gpu = interp::warpInBetweenGpu(*dev, a, b, flow, t);
        const float d = ops::meanAbsDiff(cpu, gpu);
        if (d > 2e-3f) std::printf("  flow warp t=%.2f GPU/CPU diff %g\n", t, d);
        qdTestCheck(d <= 2e-3f, "flow warp GPU == CPU", __FILE__, __LINE__);
    }
    // The cached-flow path equals the one-shot function.
    qdTestCheck(ops::meanAbsDiff(interp::opticalFlow(a, b, 0.5f), interp::warpInBetween(a, b, flow, 0.5f)) == 0.0f,
                "opticalFlow == warpInBetween(computeFlowPair)", __FILE__, __LINE__);
}
static int reg_flowWarpGpuMatchesCpu = (qdTestRegister("time_remap_flow_warp_gpu_matches_cpu", flowWarpGpuMatchesCpu), 0);

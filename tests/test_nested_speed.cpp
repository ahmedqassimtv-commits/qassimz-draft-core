// Nested sequences, speed and reverse: time mapping, editing, picture, audio, undo, save/load.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/audio/TimeRemap.h"
#include "qd/image/ImageOps.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define NTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define NCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

constexpr int kFrames = 75; // 3 s at 25 fps

// 3 s, 320x180, 25 fps. Frame i has a bright bar at x = 4i (so the shown source frame can be read
// back from the picture) and the audio is a 440 Hz tone.
std::string barsMedia() {
    static std::string path;
    if (!path.empty()) return path;
    auto dir = fs::temp_directory_path() / "qd_nested_speed";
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
        w.value()->writeVideo(img);
        AudioBuffer a(1920, 2);
        for (size_t s = 0; s < 1920; ++s) {
            const float v = 0.4f * std::sin(2 * 3.14159265f * 440 * float(i * 1920 + s) / 48000);
            a.data()[s * 2] = a.data()[s * 2 + 1] = v;
        }
        w.value()->writeAudio(a);
    }
    w.value()->finish();
    return path;
}

// Source frame index shown in a rendered picture (centre of the bright bar / 4), -1 if no bar.
int shownFrame(const Image& img) {
    const int y = img.height() / 2;
    int first = -1, last = -1;
    for (int x = 0; x < img.width(); ++x)
        if (img.pixel(x, y).r > 0.5f) { if (first < 0) first = x; last = x; }
    if (first < 0) return -1;
    return static_cast<int>(std::lround(((first + last) * 0.5 - 1.5) / 4.0));
}

// Frequency of a (mono-ish) tone from zero crossings of the left channel.
double toneHz(const AudioBuffer& b, int rate) {
    int crossings = 0;
    const float* d = b.data();
    for (size_t i = 1; i < b.frames(); ++i)
        if ((d[(i - 1) * b.channels()] < 0) != (d[i * b.channels()] < 0)) ++crossings;
    return crossings / 2.0 / (double(b.frames()) / rate);
}

struct Fx {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    TrackPtr v1, v2;
    bool ok = false;
    Fx() {
        if (!mediaBackendAvailable() || barsMedia().empty()) return;
        seq = project->addSequence("Main", 320, 180, FrameRate{Rational(25)});
        v1 = ed.addTrack(*seq, TrackType::Video).value();
        v2 = ed.addTrack(*seq, TrackType::Video).value();
        ok = true;
    }
    Result<ConstImagePtr> frame(Renderer& r, const Sequence& s, int f) {
        return r.renderFrame(s, s.frameRate.timeOfFrame(f), {1.0f, RenderBackend::Cpu});
    }
};

std::shared_ptr<NodeGraph> solid(Color c) {
    NodeGraph g;
    auto n = NodeRegistry::instance().create("source.solid");
    n->setColor("color", c);
    g.setOutput(g.add(n));
    return std::make_shared<NodeGraph>(g);
}

} // namespace

NTEST(clip_time_mapping_with_speed_and_reverse_is_exact) {
    Clip c;
    c.start = Rational(10);
    c.sourceIn = Rational(1);
    c.duration = Rational(2);
    c.speed = Rational(2);
    NCHECK(c.sourceSpan() == Rational(4));
    NCHECK(c.sourceTime(Rational(11)) == Rational(3));
    NCHECK(c.sourceInFor(Rational(1, 2), Rational(2)) == Rational(2));
    c.reverse = true;
    const Time fd(1, 25);
    NCHECK(c.sourceFrameTime(Rational(10), fd) == Rational(1) + (Rational(2) - fd) * Rational(2)); // last frame first
    NCHECK(c.sourceFrameTime(c.end() - fd, fd) == Rational(1));                                     // ends on sourceIn
    NCHECK(c.sourceInFor(Rational(0), Rational(1, 2)) == Rational(1) + Rational(3, 2) * Rational(2));
    // 29.97 stays exact through a speed change.
    Clip n;
    n.duration = Rational(1001, 30);
    n.speed = Rational(30000, 1001);
    NCHECK(n.sourceSpan() == Rational(1000));
    auto back = Clip::fromJson(c.toJson());
    NCHECK(back.ok() && back.value()->speed == Rational(2) && back.value()->reverse && back.value()->maintainPitch);
}

NTEST(speed_duration_ripple_and_rate_stretch) {
    Fx fx;
    NCHECK(fx.ok);
    if (!fx.ok) return;
    auto a = fx.ed.addMediaClip(*fx.seq, fx.v1->id, barsMedia(), Rational(0)).value();
    auto b = fx.ed.addMediaClip(*fx.seq, fx.v1->id, barsMedia(), Rational(3)).value();
    const ObjectId aid = a->id, bid = b->id;
    NCHECK(!fx.ed.setClipSpeed(*fx.seq, aid, Rational(1, 2)).ok());              // would overlap b
    NCHECK(fx.ed.setClipSpeed(*fx.seq, aid, Rational(1, 2), false, true, true).ok()); // ripple
    NCHECK(fx.seq->findClip(aid).second->duration == Rational(6));
    NCHECK(fx.seq->findClip(bid).second->start == Rational(6));
    NCHECK(fx.ed.undo());
    NCHECK(fx.seq->findClip(aid).second->duration == Rational(3) && fx.seq->findClip(bid).second->start == Rational(3));
    NCHECK(fx.ed.setClipSpeed(*fx.seq, aid, Rational(2)).ok()); // shorter: leaves a gap
    NCHECK(fx.seq->findClip(aid).second->duration == Rational(3, 2) && fx.seq->findClip(bid).second->start == Rational(3));
    NCHECK(fx.ed.rateStretchClip(*fx.seq, aid, Rational(3)).ok()); // back to 100 %
    NCHECK(fx.seq->findClip(aid).second->speed == Rational(1));
    NCHECK(!fx.ed.setClipSpeed(*fx.seq, aid, Rational(0)).ok());
    auto g = fx.ed.addGeneratorClip(*fx.seq, fx.v2->id, solid(Color(1, 0, 0, 1)), Rational(0), Rational(1)).value();
    NCHECK(!fx.ed.setClipSpeed(*fx.seq, g->id, Rational(2)).ok());
}

NTEST(video_speed_and_reverse_show_the_right_source_frames) {
    Fx fx;
    NCHECK(fx.ok);
    if (!fx.ok) return;
    auto c = fx.ed.addMediaClip(*fx.seq, fx.v1->id, barsMedia(), Rational(0)).value();
    Renderer r(*fx.project);
    for (int f : {0, 10, 30}) {
        auto img = fx.frame(r, *fx.seq, f);
        NCHECK(img.ok() && shownFrame(*img.value()) == f);
    }
    NCHECK(fx.ed.setClipSpeed(*fx.seq, c->id, Rational(2)).ok());
    for (int f : {0, 5, 20, 36}) {
        auto img = fx.frame(r, *fx.seq, f);
        NCHECK(img.ok() && shownFrame(*img.value()) == 2 * f);
    }
    NCHECK(fx.ed.setClipSpeed(*fx.seq, c->id, Rational(1), true).ok()); // reverse, 100 %
    for (int f : {0, 1, 40, kFrames - 1}) {
        auto img = fx.frame(r, *fx.seq, f);
        const int got = img.ok() ? shownFrame(*img.value()) : -2;
        if (got != kFrames - 1 - f) std::printf("  reverse frame %d shows %d\n", f, got);
        NCHECK(got == kFrames - 1 - f);
    }
    NCHECK(fx.ed.setClipSpeed(*fx.seq, c->id, Rational(1, 2)).ok()); // slow motion: each frame twice
    for (int f : {0, 1, 2, 3, 41}) {
        auto img = fx.frame(r, *fx.seq, f);
        NCHECK(img.ok() && shownFrame(*img.value()) == f / 2);
    }
}

NTEST(razor_and_trim_keep_the_picture_with_speed_and_reverse) {
    Fx fx;
    NCHECK(fx.ok);
    if (!fx.ok) return;
    auto c = fx.ed.addMediaClip(*fx.seq, fx.v1->id, barsMedia(), Rational(0)).value();
    NCHECK(fx.ed.setClipSpeed(*fx.seq, c->id, Rational(3, 2), true).ok()); // reverse at 150 %: 2 s
    Renderer r(*fx.project);
    std::vector<int> before;
    for (int f = 0; f < 50; ++f) before.push_back(shownFrame(*fx.frame(r, *fx.seq, f).value()));
    auto right = fx.ed.splitClip(*fx.seq, c->id, Rational(4, 5));
    NCHECK(right.ok());
    bool same = true;
    for (int f = 0; f < 50; ++f) same &= shownFrame(*fx.frame(r, *fx.seq, f).value()) == before[size_t(f)];
    NCHECK(same);
    // Trim the right part's head by 0.2 s: what is still visible does not move.
    const ObjectId rid = right.value()->id;
    NCHECK(fx.ed.trimClip(*fx.seq, rid, Rational(1), Rational(1)).ok());
    same = true;
    for (int f = 25; f < 50; ++f) same &= shownFrame(*fx.frame(r, *fx.seq, f).value()) == before[size_t(f)];
    NCHECK(same);
    // Trimming past the start of the media is refused (reverse: the tail end of the clip is media 0).
    NCHECK(!fx.ed.trimClip(*fx.seq, rid, Rational(1), Rational(2)).ok());
}

NTEST(remapped_audio_reverse_is_an_exact_mirror_and_chunking_does_not_matter) {
    // Source sample i has value i (a ramp), so every output sample says where it came from.
    audio::SourceSamples ramp = [](int64_t first, size_t n) -> Result<AudioBuffer> {
        AudioBuffer b(n, 1);
        for (size_t k = 0; k < n; ++k) b.data()[k] = float(first + int64_t(k)) * 1e-4f;
        return b;
    };
    audio::TimeRemap rev;
    rev.reverse = true;
    rev.spanSamples = 10000;
    auto out = audio::remapAudio(rev, 100, 500, 1, ramp);
    NCHECK(out.ok());
    bool mirror = true;
    for (size_t k = 0; k < 500; ++k) mirror &= out.value().data()[k] == float(10000 - 1 - (100 + int64_t(k))) * 1e-4f;
    NCHECK(mirror);

    // Any speed/pitch mode: one big render equals the same range rendered in odd-sized pieces.
    audio::SourceSamples tone = [](int64_t first, size_t n) -> Result<AudioBuffer> {
        AudioBuffer b(n, 2);
        for (size_t k = 0; k < n; ++k)
            b.data()[k * 2] = b.data()[k * 2 + 1] = 0.5f * std::sin(0.0576f * float(first + int64_t(k)));
        return b;
    };
    for (bool pitch : {false, true})
        for (Rational sp : {Rational(2), Rational(2, 3), Rational(30000, 1001)}) {
            audio::TimeRemap m;
            m.speed = sp;
            m.maintainPitch = pitch;
            m.spanSamples = 96000;
            auto whole = audio::remapAudio(m, 3000, 20000, 2, tone);
            float worst = 0;
            for (int64_t at = 3000; at < 23000;) {
                const size_t n = std::min<size_t>(1297, size_t(23000 - at));
                auto part = audio::remapAudio(m, at, n, 2, tone);
                for (size_t k = 0; k < n * 2; ++k)
                    worst = std::max(worst, std::fabs(part.value().data()[k] - whole.value().data()[size_t(at - 3000) * 2 + k]));
                at += int64_t(n);
            }
            NCHECK(whole.ok() && worst < 1e-6f);
        }
}

NTEST(speed_changes_pitch_only_without_maintain_pitch) {
    Fx fx;
    NCHECK(fx.ok);
    if (!fx.ok) return;
    auto c = fx.ed.addMediaClip(*fx.seq, fx.v1->id, barsMedia(), Rational(0)).value();
    Renderer r(*fx.project);
    auto hzAt = [&](Rational speed, bool pitch) {
        fx.ed.setClipSpeed(*fx.seq, c->id, speed, false, pitch, true);
        auto a = r.renderAudio(*fx.seq, Rational(1, 4), 24000);
        return a.ok() ? toneHz(a.value(), 48000) : 0.0;
    };
    NCHECK(std::fabs(hzAt(Rational(1), true) - 440) < 10);
    NCHECK(std::fabs(hzAt(Rational(2), false) - 880) < 15);  // varispeed: octave up
    NCHECK(std::fabs(hzAt(Rational(2), true) - 440) < 15);   // time-stretch: same pitch
    NCHECK(std::fabs(hzAt(Rational(1, 2), false) - 220) < 10);
    NCHECK(std::fabs(hzAt(Rational(1, 2), true) - 440) < 15);
    // Reverse at 100 % keeps the tone (a reversed sine is still 440 Hz) and the level.
    fx.ed.setClipSpeed(*fx.seq, c->id, Rational(1), true, true, true);
    auto a = r.renderAudio(*fx.seq, Rational(1, 4), 24000);
    NCHECK(a.ok() && std::fabs(toneHz(a.value(), 48000) - 440) < 10 && a.value().peak() > 0.3f);
}

NTEST(nested_sequence_renders_its_content_and_follows_edits) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto inner = project->addSequence("Inner", 160, 90, FrameRate{Rational(25)});
    auto outer = project->addSequence("Outer", 160, 90, FrameRate{Rational(25)});
    auto iv = ed.addTrack(*inner, TrackType::Video).value();
    auto ov = ed.addTrack(*outer, TrackType::Video).value();
    auto red = ed.addGeneratorClip(*inner, iv->id, solid(Color(1, 0, 0, 1)), Rational(0), Rational(2)).value();
    auto nc = ed.addNestedClip(*outer, ov->id, inner->id, Rational(1));
    NCHECK(nc.ok() && nc.value()->duration == Rational(2));
    Renderer r(*project);
    auto f1 = r.renderFrame(*outer, Rational(3, 2), {1.0f, RenderBackend::Cpu});
    NCHECK(f1.ok() && f1.value()->pixel(80, 45).r > 0.99f && f1.value()->pixel(80, 45).b < 0.01f);
    // Editing the inner sequence shows up in the outer one (no stale cache).
    NCHECK(ed.modifyClip(*inner, red->id, "Blue", [](Clip& c) { c.generator = solid(Color(0, 0, 1, 1)); }).ok());
    auto f2 = r.renderFrame(*outer, Rational(3, 2), {1.0f, RenderBackend::Cpu});
    NCHECK(f2.ok() && f2.value()->pixel(80, 45).b > 0.99f && f2.value()->pixel(80, 45).r < 0.01f);
    // GPU path (when a device exists) gives the same picture.
    if (r.gpuDevice()) {
        auto g = r.renderFrame(*outer, Rational(3, 2), {1.0f, RenderBackend::Gpu});
        NCHECK(g.ok() && ops::meanAbsDiff(*g.value(), *f2.value()) < 1e-3f);
    }
    // Cycles are refused.
    NCHECK(!ed.addNestedClip(*inner, iv->id, inner->id, Rational(5)).ok());
    NCHECK(!ed.addNestedClip(*inner, iv->id, outer->id, Rational(5)).ok());
    // Save / load keeps the nest.
    auto loaded = Project::fromJson(project->toJson());
    NCHECK(loaded.ok());
    if (loaded.ok()) {
        Renderer lr(*loaded.value());
        auto lo = loaded.value()->findSequence(outer->id);
        auto f3 = lo ? lr.renderFrame(*lo, Rational(3, 2), {1.0f, RenderBackend::Cpu}) : Result<ConstImagePtr>(makeError("x"));
        NCHECK(f3.ok() && ops::meanAbsDiff(*f3.value(), *f2.value()) < 1e-6f);
    }
}

NTEST(nest_command_keeps_picture_and_sound_and_undoes) {
    Fx fx;
    NCHECK(fx.ok);
    if (!fx.ok) return;
    // sourceIn 0.5 s: away from the first AAC frames, which the reader decodes slightly differently
    // depending on seek history (see ROADMAP) - not what this test is about.
    // Frame-aligned placement (12 and 25 frames), as edits always are.
    auto m = fx.ed.addMediaClip(*fx.seq, fx.v1->id, barsMedia(), Rational(12, 25), Rational(1, 2), Rational(2)).value();
    auto top = fx.ed.addGeneratorClip(*fx.seq, fx.v2->id, solid(Color(0, 0.8f, 0, 0.5f)), Rational(1), Rational(2)).value();
    fx.ed.modifyClip(*fx.seq, top->id, "small", [](Clip& c) { c.motion.scale.set({0.5f, 0.5f}); });
    Renderer r(*fx.project);
    std::vector<ConstImagePtr> before;
    for (int f = 0; f < 80; f += 7) before.push_back(fx.frame(r, *fx.seq, f).value());
    auto audioBefore = r.renderAudio(*fx.seq, Rational(12, 25), 48000).value();
    const size_t seqCount = fx.project->sequences.size();

    auto nested = fx.ed.nestClips(*fx.seq, {m->id, top->id}, "Shot 1");
    NCHECK(nested.ok());
    if (!nested.ok()) return;
    NCHECK(fx.project->sequences.size() == seqCount + 1);
    NCHECK(fx.v1->clips.size() == 1 && fx.v2->clips.empty());
    NCHECK(nested.value()->start == Rational(12, 25) && nested.value()->duration == Rational(3) - Rational(12, 25));
    auto ns = fx.project->findSequence(nested.value()->nestedSequence);
    NCHECK(ns && ns->name == "Shot 1" && ns->videoTracks.size() == 2 && ns->videoTracks[0]->clips.size() == 1);
    float worst = 0;
    size_t i = 0;
    for (int f = 0; f < 80; f += 7, ++i) worst = std::max(worst, ops::meanAbsDiff(*fx.frame(r, *fx.seq, f).value(), *before[i]));
    NCHECK(worst < 1e-4f);
    auto audioAfter = r.renderAudio(*fx.seq, Rational(12, 25), 48000).value();
    float aw = 0;
    for (size_t k = 0; k < audioAfter.samples().size(); ++k) aw = std::max(aw, std::fabs(audioAfter.samples()[k] - audioBefore.samples()[k]));
    NCHECK(aw < 1e-4f); // AAC re-reads differ by ~1e-5 on their own

    // A nested clip takes speed like any clip: frame f of the parent = frame 2f of the nest.
    NCHECK(fx.ed.setClipSpeed(*fx.seq, nested.value()->id, Rational(2)).ok());
    auto direct = r.renderFrame(*ns, Rational(26, 25), {1.0f, RenderBackend::Cpu}).value();
    auto viaNest = r.renderFrame(*fx.seq, Rational(12, 25) + Rational(13, 25), {1.0f, RenderBackend::Cpu}).value();
    NCHECK(ops::meanAbsDiff(*direct, *viaNest) < 1e-4f);

    NCHECK(fx.ed.undo()); // speed
    NCHECK(fx.ed.undo()); // nest
    NCHECK(fx.project->sequences.size() == seqCount && fx.v1->clips.size() == 1 && fx.v2->clips.size() == 1);
    NCHECK(fx.v1->clips[0]->kind == Clip::Kind::Media);
    NCHECK(ops::meanAbsDiff(*fx.frame(r, *fx.seq, 35).value(), *before[5]) < 1e-6f);
    NCHECK(fx.ed.redo());
    NCHECK(fx.project->sequences.size() == seqCount + 1 && fx.v1->clips[0]->kind == Clip::Kind::Nested);
}

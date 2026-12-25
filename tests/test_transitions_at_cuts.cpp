// A transition stands on the cut: before it, over it or after it, and both clips play on under it.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>

#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define XTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define XCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
// 8 s at 25 frames a second: each frame a little lighter than the one before it, and a tone that never stops.
std::string ramp() {
    static std::string path;
    if (!path.empty()) return path;
    const auto dir = std::filesystem::temp_directory_path() / "qd_transitions";
    std::filesystem::create_directories(dir);
    path = (dir / "ramp.mp4").string();
    EncodeSettings es;
    es.width = 160, es.height = 90, es.frameRate = FrameRate{Rational(25)}, es.crf = 6;
    auto w = createMediaWriter(path, es);
    if (!w) return path = "";
    for (int i = 0; i < 200; ++i) {
        const float v = 0.05f + 0.9f * float(i) / 200;
        if (!w.value()->writeVideo(ops::solid(160, 90, Color(v, v, v, 1)))) return path = "";
    }
    if (!w.value()->finish()) return path = "";
    return path;
}
float grey(const Result<ConstImagePtr>& f) { return f && f.value() ? f.value()->pixel(80, 45).g : -1.f; }
}  // namespace

XTEST(transitions_stand_on_the_cut_and_both_clips_play_on) {
    const std::string file = ramp();
    XCHECK(!file.empty());
    if (file.empty()) return;
    auto p = std::make_shared<Project>();
    Editor e(p);
    auto s = p->addSequence("s", 160, 90, FrameRate{Rational(25)});
    auto v = e.addTrack(*s, TrackType::Video);
    auto a = e.addMediaClip(*s, v.value()->id, file, Rational(0)), b = e.addMediaClip(*s, v.value()->id, file, Rational(60));
    XCHECK(a && b);
    if (!a || !b) return;
    a.value()->sourceIn = Rational(1), a.value()->duration = Rational(2);
    b.value()->start = Rational(2), b.value()->sourceIn = Rational(5), b.value()->duration = Rational(2);
    s->touch();
    auto reader = openMediaReader(file);
    XCHECK(reader.ok());
    if (!reader) return;
    const auto file_at = [&](Rational t) { return grey(reader.value()->videoFrame(t)); };
    const auto shown = [&](Rational t, RenderBackend on) {
        Renderer r(*p);
        return grey(r.renderFrame(*s, t, {1.0f, on}));
    };
    for (const Rational before : {Rational(0), Rational(12, 25), Rational(1)}) {
        b.value()->transitionIn = Transition{"transition.dissolve", Rational(1), before};
        s->touch();
        const Rational from = Rational(2) - before;
        XCHECK(std::fabs(shown(from - Rational(1, 25), RenderBackend::Cpu) - file_at(from - Rational(1, 25) + Rational(1))) < 0.004f);
        for (const int k : {5, 12, 13, 20}) {
            const Rational t = from + Rational(k, 25);
            const float g = float(k) / 25, want = file_at(t + Rational(1)) * (1 - g) + file_at(t + Rational(3)) * g;
            const float cpu = shown(t, RenderBackend::Cpu), any = shown(t, RenderBackend::Auto);
            if (std::fabs(cpu - want) >= 0.01f) std::printf("  before %.2f at %.2f: %.4f, not %.4f\n", before.toDouble(), t.toDouble(), double(cpu), double(want));
            XCHECK(std::fabs(cpu - want) < 0.01f);
            XCHECK(std::fabs(cpu - any) < 0.002f);
        }
        const Rational after = from + Rational(1);
        const float there = shown(after, RenderBackend::Cpu), plain = file_at(after + Rational(3));
        if (std::fabs(there - plain) >= 0.004f) std::printf("  after, before %.2f: %.4f, not %.4f\n", before.toDouble(), double(there), double(plain));
        XCHECK(std::fabs(there - plain) < 0.004f);
    }
    // At an end with nothing after it, it goes to nothing.
    b.value()->transitionIn.reset();
    b.value()->transitionOut = Transition{"transition.dissolve", Rational(1)};
    s->touch();
    const float half = shown(Rational(7, 2), RenderBackend::Cpu), whole = file_at(Rational(13, 2));
    XCHECK(half > whole * 0.4f && half < whole * 0.6f);
    // Saved and opened again, both are there.
    b.value()->transitionIn = Transition{"transition.push", Rational(1), Rational(1, 4)};
    const auto again = Clip::fromJson(b.value()->toJson());
    XCHECK(again && again.value()->transitionIn && again.value()->transitionIn->before == Rational(1, 4) && again.value()->transitionOut);
}

XTEST(transitions_of_sound_cross_and_do_not_only_fade_in) {
    const auto wav = (std::filesystem::temp_directory_path() / "qd_transitions" / "even.wav").string();
    std::filesystem::create_directories(std::filesystem::path(wav).parent_path());
    {  // 4 s of one level, 16-bit stereo
        std::ofstream f(wav, std::ios::binary);
        const auto put = [&f](std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) f.put(char(v >> (8 * i))); };
        const std::uint32_t bytes = 48000 * 4 * 4;
        f << "RIFF", put(36 + bytes, 4), f << "WAVEfmt ", put(16, 4), put(1, 2), put(2, 2), put(48000, 4), put(48000 * 4, 4), put(4, 2), put(16, 2), f << "data", put(bytes, 4);
        for (std::uint32_t i = 0; i < bytes / 2; ++i) put(8192, 2);
    }
    auto p = std::make_shared<Project>();
    Editor e(p);
    auto s = p->addSequence("s", 160, 90, FrameRate{Rational(25)});
    auto t = e.addTrack(*s, TrackType::Audio);
    auto a = e.addMediaClip(*s, t.value()->id, wav, Rational(0)), b = e.addMediaClip(*s, t.value()->id, wav, Rational(60));
    XCHECK(a && b);
    if (!a || !b) return;
    a.value()->duration = Rational(1), b.value()->start = Rational(1), b.value()->duration = Rational(1), b.value()->sourceIn = Rational(2);
    b.value()->transitionIn = Transition{"atrans.constant_gain", Rational(1, 2), Rational(1, 4)};
    s->touch();
    Renderer r(*p);
    const auto out = r.renderAudio(*s, Rational(1, 2), 48000, AudioFormat{48000, 2}, false);
    XCHECK(out.ok());
    if (!out) return;
    float low = 1, high = 0;
    for (std::size_t i = 100; i + 100 < out.value().frames(); ++i) low = std::min(low, out.value().data()[i * 2]), high = std::max(high, out.value().data()[i * 2]);
    if (low < 0.245f || high > 0.255f) std::printf("  from %.4f to %.4f\n", double(low), double(high));
    XCHECK(low > 0.245f && high < 0.255f);  // what goes and what comes make one even sound
}

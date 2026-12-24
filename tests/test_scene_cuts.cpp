// Scene Edit Detection, and sound mixed ahead of time (Render Audio).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/audio/AudioEffects.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/media/SceneCuts.h"
#include "qd/project/Project.h"
#include "qd/render/AudioPreview.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

// A moving pattern of one shot: bars that slide, over a tone of its own.
Image shot(int kind, int frame, int w, int h) {
    Image img(w, h, Color(0, 0, 0, 1));
    const Color tones[] = {{0.7f, 0.35f, 0.2f, 1}, {0.15f, 0.3f, 0.6f, 1}, {0.2f, 0.5f, 0.25f, 1}, {0.55f, 0.55f, 0.5f, 1}};
    const Color t = tones[kind % 4];
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = 0.75f + 0.25f * std::sin(float(x + frame * 3) * 0.12f + float(y) * 0.05f * float(kind + 1));
            img.setPixel(x, y, Color(t.r * v, t.g * v, t.b * v, 1));
        }
    return img;
}

std::string film(const char* name, const std::function<Image(int)>& frame, int frames) {
    const auto p = fs::temp_directory_path() / name;
    fs::remove(p);
    EncodeSettings es;
    es.width = 192;
    es.height = 108;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = "mpeg4";
    es.hardware = HardwareMode::Off;
    es.withAudio = true;
    es.audioFormat = AudioFormat{48000, 2};
    auto wr = createMediaWriter(p.string(), es);
    if (!wr) return {};
    AudioBuffer all = audio::sine(440, std::size_t(1920 * frames), 48000);
    for (int i = 0; i < frames; ++i) {
        AudioBuffer a(1920, 2);
        std::copy_n(all.data() + std::ptrdiff_t(i) * 1920 * 2, 1920 * 2, a.data());
        if (!wr.value()->writeVideo(frame(i)) || !wr.value()->writeAudio(a)) return {};
    }
    return wr.value()->finish() ? p.string() : std::string();
}

}  // namespace

STEST(scene_cuts_are_found_where_they_are_and_nowhere_else) {
    const std::string path = film("qd_scenes.mp4", [](int i) {
        Image img = shot(i < 20 ? 0 : i < 45 ? 1 : i < 60 ? 2 : 3, i, 192, 108);
        if (i == 52) img = Image(192, 108, Color(1, 1, 1, 1));  // a flash inside the third shot
        return img;
    }, 90);
    SCHECK(!path.empty());
    if (path.empty()) return;
    double last = 0;
    const auto r = findSceneCuts(path, Time{}, Time(Rational(100)), 0.5, [&](double p) { last = p; });
    SCHECK(r.ok() && last == 1);
    if (!r) return;
    const std::vector<Time> want{Time(Rational(20, 25)), Time(Rational(45, 25)), Time(Rational(60, 25))};
    std::vector<Time> hard;
    for (const Time t : r.value())
        if (t < Time(Rational(51, 25)) || t > Time(Rational(54, 25))) hard.push_back(t);
    SCHECK(hard == want);
    if (hard != want)
        for (const Time t : r.value()) std::printf("  found frame %.2f\n", t.toDouble() * 25);
    SCHECK(r.value().size() <= want.size() + 1);
    // From the middle, and nothing in a shot that only moves.
    SCHECK(findSceneCuts(path, Time(Rational(24, 25)), Time(Rational(44, 25))).value().empty());
    std::atomic<bool> stop{true};
    SCHECK(!findSceneCuts(path, Time{}, Time(Rational(3)), 0.5, {}, &stop).ok());
    // Changes that are all alike, however great, are a moving camera.
    SCHECK(cutsIn(std::vector<double>(50, 0.4), 0.5).empty());
}

STEST(sound_mixed_ahead_is_the_sound_mixed_live) {
    const std::string path = film("qd_ahead.mp4", [](int i) { return shot(0, i, 192, 108); }, 75);
    SCHECK(!path.empty());
    if (path.empty()) return;
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 192, 108, FrameRate{Rational(25)});
    const auto v = ed.addTrack(*seq, TrackType::Video).value(), a = ed.addTrack(*seq, TrackType::Audio).value();
    const auto clips = ed.addMediaClipLinked(*seq, v->id, a->id, path, Time{});
    SCHECK(clips.ok());
    if (!clips) return;
    const ObjectId sound = a->clips.front()->id;
    SCHECK(ed.modifyClip(*seq, sound, "Volume", [](Clip& c) { c.volumeDb.set(-6); c.fadeIn = Time(Rational(1, 2)); }).ok());
    Renderer live(*project);
    const Time at(Rational(1, 5));
    const auto before = live.renderAudio(*seq, at, 9600);
    SCHECK(before.ok() && before.value().peak() > 0.05f);
    const auto dir = fs::temp_directory_path() / "qd_ahead";
    fs::remove_all(dir);
    {
        project->audioPreview = std::make_shared<AudioPreview>(dir.string());
        AudioPreview& ahead = *project->audioPreview;
        SCHECK(!ahead.read(*project, *seq, at, 9600));
        SCHECK(ahead.render(*project, *seq, Time{}, Time(Rational(2))).ok() && ahead.ready(*project, *seq) == 1);
        const auto got = ahead.read(*project, *seq, at, 9600);
        SCHECK(got.has_value());
        float off = 0;
        for (std::size_t i = 0; got && i < got->samples().size(); ++i) off = std::max(off, std::fabs(got->samples()[i] - before.value().samples()[i]));
        SCHECK(off < 1e-4f);
        SCHECK(!ahead.read(*project, *seq, Time(Rational(2)), 9600));  // past what was mixed
        // What is only seen changes nothing; what is heard does, and undo brings the mix back.
        SCHECK(ed.modifyClip(*seq, v->clips.front()->id, "Move", [](Clip& c) { c.motion.opacity.set(0.5f); }).ok());
        SCHECK(ahead.read(*project, *seq, at, 9600).has_value());
        SCHECK(ed.modifyClip(*seq, sound, "Volume", [](Clip& c) { c.volumeDb.set(-20); }).ok());
        SCHECK(!ahead.read(*project, *seq, at, 9600));
        SCHECK(live.renderAudio(*seq, at, 9600).value().peak() < before.value().peak() * 0.5f);
        SCHECK(ed.undo() && ahead.read(*project, *seq, at, 9600).has_value());
        project->audioPreview.reset();
    }
    SCHECK(!fs::exists(dir) || fs::is_empty(dir));
}

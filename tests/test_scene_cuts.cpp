// Scene Edit Detection, and sound mixed ahead of time (Render Audio).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/audio/AudioEffects.h"
#include "qd/gpu/Gpu.h"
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

// Linear Overlay on a clip: it draws around what moves from one frame to the next, not around what stands still, and a
// grade before it is not taken for movement.
STEST(linear_overlay_on_a_clip_marks_what_moves) {
    const std::string file = film("qd-linear-moves.mp4", [](int i) {
        Image img(192, 108, Color(0.05f, 0.06f, 0.08f, 1));
        ops::drawRect(img, {150, 10}, {24, 24}, Color(0.8f, 0.8f, 0.8f, 1));                       // stands
        ops::drawRect(img, {20.0f + float(i) * 6, 60}, {26, 30}, Color(0.9f, 0.5f, 0.2f, 1));  // goes
        return img;
    }, 20);
    SCHECK(!file.empty());
    if (file.empty()) return;
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 192, 108, FrameRate{Rational(25)});
    if (seq->videoTracks.empty()) SCHECK(ed.addTrack(*seq, TrackType::Video).ok());
    auto clip = ed.addMediaClip(*seq, seq->videoTracks[0]->id, file, Time(0));
    SCHECK(clip.ok());
    if (!clip) return;
    const auto grade = ed.addEffect(*seq, clip.value()->id, "fx.color.brightness_contrast");
    SCHECK(grade.ok());
    const auto fx = ed.addEffect(*seq, clip.value()->id, "fx.linear.overlay");
    SCHECK(fx.ok());
    if (!fx || !grade) return;
    grade.value()->setFloat("brightness", 20);
    fx.value()->setFloat("minimumArea", 20);
    fx.value()->setFloat("labelMode", 0);  // on a picture this small a name reaches over what stands
    const auto drawnIn = [&](float quality, bool gpu) {
        RenderSettings rs;
        rs.quality = quality;
        rs.backend = gpu ? RenderBackend::Gpu : RenderBackend::Cpu;
        fx.value()->setEnabled(true);
        const auto with = Renderer(*project).renderFrame(*seq, Time(10, 25), rs);  // a renderer each: no frame kept from the other
        fx.value()->setEnabled(false);
        const auto without = Renderer(*project).renderFrame(*seq, Time(10, 25), rs);
        double stands = 0, goes = 0;
        if (with && without)
            for (int y = 0; y < with.value()->height(); ++y)
                for (int x = 0; x < with.value()->width(); ++x) {
                    const Color a = with.value()->pixel(x, y), b = without.value()->pixel(x, y);
                    const float X = float(x) / quality, Y = float(y) / quality;
                    const double d = std::fabs(a.r - b.r) + std::fabs(a.g - b.g) + std::fabs(a.b - b.b);
                    if (X > 140 && Y < 44) stands += d;
                    if (Y > 44) goes += d;
                }
        return std::pair{stands, goes};
    };
    const bool card = gpu::defaultDevice() != nullptr;  // a machine may have none
    // Muted, the clip is as it was before any effect; the same renderer then shows the effects again.
    Renderer r(*project);
    for (const auto backend : {RenderBackend::Cpu, RenderBackend::Gpu}) {
        if (backend == RenderBackend::Gpu && !card) continue;
        RenderSettings rs;
        rs.backend = backend;
        const auto as = r.renderFrame(*seq, Time(10, 25), rs);
        rs.muteEffects = true;
        const auto muted = r.renderFrame(*seq, Time(10, 25), rs);
        rs.muteEffects = false;
        const auto again = r.renderFrame(*seq, Time(10, 25), rs);
        SCHECK(as.ok() && muted.ok() && again.ok());
        if (!as || !muted || !again) continue;
        SCHECK(ops::meanAbsDiff(*as.value(), *muted.value()) > 0.02f);
        SCHECK(std::fabs(muted.value()->pixel(10, 10).b - 0.08f) < 0.02f);
        SCHECK(ops::meanAbsDiff(*as.value(), *again.value()) < 1e-6f);
    }
    for (const auto& [q, gpu] : {std::pair{1.0f, false}, std::pair{0.5f, false}, std::pair{1.0f, true}}) {
        if (gpu && !card) continue;
        const auto [stands, goes] = drawnIn(q, gpu);
        std::printf("  at %.1f%s: %.1f around what goes, %.1f around what stands\n", q, gpu ? " on the graphics card" : "", goes, stands);
        SCHECK(goes > 20);
        SCHECK(stands < goes * 0.05);
    }
}

// Interpret Footage: 25 frames a second read at 20 is a quarter longer, each frame where it belongs and the sound with it;
// clips stay and begin on the same frame; undo and the project file keep it all.
STEST(interpret_footage_reads_a_file_at_another_rate) {
    const std::string file = film("qd-interpret.mp4", [](int i) { return ops::solid(192, 108, Color(0.1f + 0.02f * float(i), 0.2f, 0.3f, 1)); }, 30);
    SCHECK(!file.empty());
    if (file.empty()) return;
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 192, 108, FrameRate{Rational(25)});
    SCHECK(ed.importMedia({file}).ok());
    if (seq->videoTracks.empty()) SCHECK(ed.addTrack(*seq, TrackType::Video).ok());
    auto clip = ed.addMediaClip(*seq, seq->videoTracks[0]->id, file, Time(1), Rational(10, 25), Rational(10, 25));
    SCHECK(clip.ok());
    if (!clip) return;
    const auto colour = [&](Time t) {
        auto r = Renderer(*project).renderFrame(*seq, t, {1.0f, RenderBackend::Cpu});
        return r && r.value() ? r.value()->pixel(96, 54).r : -1.0f;
    };
    Marker mark;
    mark.id = generateId();
    mark.time = Rational(14, 25);
    clip.value()->markers.push_back(mark);
    const float first = colour(Time(1));
    const auto info = [&] { return project->media.probe(file).value(); };
    const double length = info().duration.toDouble();
    SCHECK(ed.interpretMedia(file, {Rational(20)}).ok());
    SCHECK(info().frameRate.fps == Rational(20) && std::fabs(info().duration.toDouble() - length * 1.25) < 1e-3);
    ClipPtr c = seq->findClip(clip.value()->id).second;
    SCHECK(c && c->start == Time(1) && c->duration == Rational(10, 25) && c->sourceIn == Rational(1, 2));
    SCHECK(std::fabs(colour(Time(1)) - first) < 0.004f);  // the same frame of the file
    SCHECK(c && c->markers.size() == 1 && c->markers[0].time == Rational(14, 20));  // on its frame
    SCHECK(info().fileRate == Rational(25));
    auto own = project->media.openOwn(file);  // what a scan or a measurement reads
    SCHECK(own.ok() && own.value()->info().frameRate.fps == Rational(20));
    // 0.36 s on, the file has gone 7.2 of its frames and not 9: a darker one than before.
    const float later = colour(Rational(34, 25));
    ed.history().undo();
    SCHECK(info().frameRate.fps == Rational(25) && seq->findClip(clip.value()->id).second->sourceIn == Rational(10, 25));
    SCHECK(colour(Rational(34, 25)) > later + 0.015f);
    ed.history().redo();
    // The sound is as long as the picture, and as many periods lower.
    auto reader = project->media.originalReader(file);
    SCHECK(reader.ok());
    if (reader) {
        auto a = reader.value()->audio(Rational(1, 4), 48000, AudioFormat{48000, 1});
        SCHECK(a.ok());
        int turns = 0;
        if (a) for (size_t i = 1; i < a.value().samples().size(); ++i) turns += a.value().samples()[i - 1] < 0 && a.value().samples()[i] >= 0;
        SCHECK(std::abs(turns - 352) <= 2);  // 440 Hz at four fifths
        SCHECK(!reader.value()->compressedFormat());
    }
    // Whoever is reading a file goes on reading it although an undo lets go of it meanwhile: playback gets the clip after
    // the next cut ready on its own thread.
    if (reader) {
        const std::weak_ptr<qd::MediaReader> watched = reader.value();
        ed.history().undo();
        SCHECK(!watched.expired());
        SCHECK(reader.value()->videoFrame(Rational(1, 2)).ok());
        reader = qd::makeError("let go");
        SCHECK(watched.expired());
        ed.history().redo();
    }
    auto again = Project::fromJson(project->toJson());
    SCHECK(again.ok() && again.value()->media.probe(file).value().frameRate.fps == Rational(20));
    // Faster than the clip has film for: refused, and nothing has changed.
    SCHECK(!ed.interpretMedia(file, {Rational(200)}).ok());
    SCHECK(info().frameRate.fps == Rational(20));
    SCHECK(ed.interpretMedia(file, {}).ok() && project->panel.interpret.empty() && info().frameRate.fps == Rational(25));
}

// Transparency Grid: squares where nothing covers the frame, the clip where it does, and the same on both backends.
STEST(transparency_grid_shows_where_nothing_is) {
    const std::string file = film("qd-grid.mp4", [](int) { return ops::solid(192, 108, Color(0.8f, 0.1f, 0.1f, 1)); }, 5);
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 192, 108, FrameRate{Rational(25)});
    if (seq->videoTracks.empty()) SCHECK(ed.addTrack(*seq, TrackType::Video).ok());
    auto clip = ed.addMediaClip(*seq, seq->videoTracks[0]->id, file, Time(0));
    SCHECK(clip.ok());
    if (!clip) return;
    clip.value()->motion.scale.set({0.5f, 0.5f});
    seq->touch();
    Renderer r(*project);
    ConstImagePtr first;
    for (const auto backend : {RenderBackend::Cpu, RenderBackend::Gpu}) {
        if (backend == RenderBackend::Gpu && !gpu::defaultDevice()) continue;
        RenderSettings rs;
        rs.backend = backend;
        const auto plain = r.renderFrame(*seq, Time(0), rs);
        rs.transparencyGrid = true;
        const auto grid = r.renderFrame(*seq, Time(0), rs);
        SCHECK(plain.ok() && grid.ok());
        if (!plain || !grid) continue;
        const Color a = grid.value()->pixel(0, 0), b = grid.value()->pixel(2, 0), middle = grid.value()->pixel(96, 54);
        SCHECK(plain.value()->pixel(0, 0).r < 0.01f && a.a > 0.99f && std::fabs(a.r - b.r) > 0.05f && std::fabs(a.r - a.b) < 1e-3f);
        SCHECK(std::fabs(middle.r - plain.value()->pixel(96, 54).r) < 1e-3f);
        if (first) SCHECK(ops::meanAbsDiff(*first, *grid.value()) < 1e-3f);
        else first = grid.value();
    }
}

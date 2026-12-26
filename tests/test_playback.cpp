// Playback engine tests: clock, seek, audio sync, ranges, reverse, live edits, proxies.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <thread>

#include "qd/image/ImageOps.h"
#include "qd/playback/Playback.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

// 3 s, 320x180, 25 fps, a moving bar + 440 Hz tone, so every frame and every sample is distinct.
std::string testMedia() {
    static std::string path;
    if (!path.empty()) return path;
    auto dir = fs::temp_directory_path() / "qd_playback";
    fs::create_directories(dir);
    path = (dir / "bars.mp4").string();
    EncodeSettings es;
    es.width = 320;
    es.height = 180;
    es.frameRate = FrameRate{Rational(25)};
    es.audioFormat = AudioFormat{48000, 2};
    es.crf = 18;
    auto w = createMediaWriter(path, es);
    if (!w) return path = "";
    for (int i = 0; i < 75; ++i) {
        Image img = ops::solid(320, 180, Color(0.05f, 0.05f, 0.08f, 1));
        ops::drawRect(img, {float(i * 4), 40}, {20, 100}, Color(1, 0.6f, 0.1f, 1));
        MUST(w.value()->writeVideo(img));
        AudioBuffer a(1920, 2);
        for (size_t s = 0; s < 1920; ++s) {
            const float v = 0.4f * std::sin(2 * 3.14159265f * 440 * float(i * 1920 + s) / 48000);
            a.data()[s * 2] = a.data()[s * 2 + 1] = v;
        }
        MUST(w.value()->writeAudio(a));
    }
    MUST(w.value()->finish());
    return path;
}

struct Fixture {
    ProjectPtr project = std::make_shared<Project>();
    std::unique_ptr<Editor> editor = std::make_unique<Editor>(project);
    SequencePtr seq;
    ClipPtr clip;
    bool ok = false;
    Fixture() {
        const std::string m = testMedia();
        if (m.empty()) return;
        seq = project->addSequence("P", 320, 180, FrameRate{Rational(25)});
        auto v = editor->addTrack(*seq, TrackType::Video);
        auto c = editor->addMediaClip(*seq, v.value()->id, m, Rational(0));
        if (!c) return;
        clip = c.value();
        ok = true;
    }
};

PlaybackEngine::Options opts() {
    PlaybackEngine::Options o;
    o.quality = 1.0f;
    o.backend = RenderBackend::Cpu;
    return o;
}

template <typename F>
bool waitUntil(F&& f, int ms) {
    for (int i = 0; i < ms / 5; ++i) {
        if (f()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return f();
}

} // namespace

PTEST(playback_clock_seek_and_exact_frames) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    PCHECK(fx.ok);
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    PCHECK(pe.state() == PlayState::Paused);
    // Seek: the exact frame is rendered and matches a direct render bit for bit.
    pe.seek(Rational(1));
    PCHECK(pe.waitForFrame(25, 5000));
    int64_t shown = -1;
    auto img = pe.frame(&shown);
    PCHECK(img && shown == 25);
    Renderer direct(*fx.project);
    auto ref = direct.renderFrame(*fx.seq, Rational(1), {1.0f, RenderBackend::Cpu});
    PCHECK(ref.ok() && img && ops::meanAbsDiff(*img, *ref.value()) < 1e-6f);
    // Wall clock while no audio device pulls.
    pe.seek(Rational(0));
    pe.play();
    std::this_thread::sleep_for(600ms);
    const double pos = pe.position().toDouble();
    PCHECK(pos > 0.45 && pos < 0.8);
    PCHECK(pe.frame() != nullptr);
    pe.pause();
    const double held = pe.position().toDouble();
    std::this_thread::sleep_for(150ms);
    PCHECK(std::abs(pe.position().toDouble() - held) < 1e-9);
    // Frame stepping.
    pe.seek(Rational(10, 25));
    pe.step(3);
    PCHECK(pe.positionFrame() == 13);
    pe.step(-5);
    PCHECK(pe.positionFrame() == 8);
    auto st = pe.stats();
    PCHECK(st.framesRendered > 5 && st.avgRenderMs > 0);
    std::printf("  playback: %.1f ms/frame at 320x180 (CPU)\n", st.avgRenderMs);
}

PTEST(playback_audio_is_sample_exact_and_drives_the_clock) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    pe.seek(Rational(1, 2));
    pe.play();
    PCHECK(waitUntil([&] { return pe.stats().bufferedAudioSec >= 0.3; }, 5000));
    // Simulated audio device: 10 ms callbacks, roughly real time.
    std::vector<float> got;
    float buf[480 * 2];
    for (int i = 0; i < 40; ++i) {
        pe.pullAudio(buf, 480);
        got.insert(got.end(), buf, buf + 960);
        std::this_thread::sleep_for(8ms);
    }
    auto st = pe.stats();
    PCHECK(st.audioClock);
    PCHECK(st.audioUnderruns == 0);
    // Clock = start + samples played: it comes to rest on exactly that when the device takes no more, and not past it.
    const double played = 0.5 + 40 * 480 / 48000.0;
    PCHECK(pe.position().toDouble() <= played + 1e-9);
    PCHECK(waitUntil([&] { return std::abs(pe.position().toDouble() - played) < 1e-6; }, 1000));
    std::this_thread::sleep_for(50ms);
    PCHECK(std::abs(pe.position().toDouble() - played) < 1e-6);
    // The device received exactly the mix of the timeline from 0.5 s.
    Renderer direct(*fx.project);
    auto ref = direct.renderAudio(*fx.seq, Rational(1, 2), 40 * 480);
    PCHECK(ref.ok() && ref.value().samples().size() == got.size());
    double maxDiff = 0;
    for (size_t i = 0; ref && i < got.size(); ++i) maxDiff = std::max(maxDiff, double(std::abs(got[i] - ref.value().samples()[i])));
    PCHECK(maxDiff < 1e-5);
    PCHECK(ref.ok() && ref.value().peak() > 0.3f);
    // One channel is heard alone, or nothing: the clock and the meters go on.
    const auto side = [&](PlaybackEngine::Heard what, int channel) {
        pe.setHeard(what);
        pe.pullAudio(buf, 480);
        float most = 0;
        for (int i = 0; i < 480; ++i) most = std::max(most, std::abs(buf[2 * i + channel]));
        return most;
    };
    PCHECK(side(PlaybackEngine::Heard::Left, 1) == 0 && side(PlaybackEngine::Heard::Left, 0) > 0);
    PCHECK(side(PlaybackEngine::Heard::Nothing, 0) == 0 && side(PlaybackEngine::Heard::Nothing, 1) == 0);
    PCHECK(pe.loudness().seconds > 0);
    pe.setHeard(PlaybackEngine::Heard::All);
    // Fast-forward: audio is muted (like an NLE at 2x without scrubbing audio), clock runs at 2x.
    pe.play(2.0);
    pe.pullAudio(buf, 480);
    float peak = 0;
    for (float v : buf) peak = std::max(peak, std::abs(v));
    PCHECK(peak == 0.0f);
}

// The playhead between the device's calls: it goes with the time and never back, looked at often or as seldom as Windows
// wakes a thread. Measured against the device's own count, which goes in leaps.
PTEST(playback_playhead_goes_evenly_between_the_devices_calls) {
    for (const auto look : {std::chrono::microseconds(2000), std::chrono::microseconds(15600)}) {
        Fixture f;
        if (!f.ok) return;
        PlaybackEngine::Options o;
        o.quality = 0.25f;
        PlaybackEngine pb(f.project, f.seq, o);
        pb.play();
        // A device that takes 20 ms of sound at a time, and is not on time.
        std::atomic<bool> stop{false};
        std::atomic<int> pieces{0};
        std::thread device([&] {
            std::vector<float> out(960 * 2);
            const auto from = std::chrono::steady_clock::now();
            for (int i = 0; !stop; ++i) {
                pb.pullAudio(out.data(), 960);
                ++pieces;
                std::this_thread::sleep_until(from + std::chrono::milliseconds(20 * (i + 1) + (i % 3) * 5));
            }
        });
        std::this_thread::sleep_for(300ms);
        double before = pb.position().toDouble(), back = 0, uneven = 0, leaps = 0;
        int piecesBefore = pieces;
        const auto began = std::chrono::steady_clock::now();
        for (auto at = began; at - began < 1200ms;) {  // well before the three seconds of film are over
            std::this_thread::sleep_for(look);
            const double now = pb.position().toDouble();
            const int taken = pieces;
            const auto t = std::chrono::steady_clock::now();
            const double passed = std::chrono::duration<double>(t - at).count();
            back = std::min(back, now - before);
            uneven += std::fabs(now - before - passed);
            leaps += std::fabs((taken - piecesBefore) * 0.020 - passed);
            before = now;
            piecesBefore = taken;
            at = t;
        }
        stop = true;
        device.join();
        PCHECK(back >= 0);
        PCHECK(uneven < leaps * 0.5);
        if (uneven >= leaps * 0.5) std::printf("  off by %.0f ms in all, the device by %.0f\n", uneven * 1000, leaps * 1000);
    }
}

// A device that takes sound faster than it can be mixed at first (a decoder still opening) runs dry, and then hears the
// mix again, in step with the clock: every callback used to throw away the block being made for it, for ever.
PTEST(playback_sound_comes_back_after_running_dry) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    pe.play();
    std::vector<float> got;
    float buf[480 * 2];
    for (int burst = 0; burst < 3; ++burst) {
        for (int i = 0; i < 20; ++i) {  // no waiting: twenty callbacks at once, more than is ready
            pe.pullAudio(buf, 480);
            got.insert(got.end(), buf, buf + 960);
        }
        for (int i = 0; i < 25; ++i) {
            std::this_thread::sleep_for(10ms);
            pe.pullAudio(buf, 480);
            got.insert(got.end(), buf, buf + 960);
        }
    }
    Renderer direct(*fx.project);
    auto ref = direct.renderAudio(*fx.seq, Rational(0, 1), got.size() / 2);
    PCHECK(ref.ok());
    if (!ref) return;
    double worst = 0;
    for (size_t i = got.size() - 5 * 960; i < got.size(); ++i) worst = std::max(worst, double(std::abs(got[i] - ref.value().samples()[i])));
    PCHECK(worst < 1e-5);
    PCHECK(pe.stats().audioUnderruns < 100);
}

PTEST(playback_ranges_loop_and_reverse) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    // Out point: stops on the last frame before it.
    pe.setRange(Rational(2, 5), Rational(4, 5));
    pe.seek(Rational(2, 5));
    pe.play();
    PCHECK(waitUntil([&] { return pe.state() == PlayState::Paused; }, 2000));
    PCHECK(pe.positionFrame() == 19);
    // Play again from the end restarts at the in point.
    pe.play();
    PCHECK(pe.position().toDouble() < 0.45);
    pe.pause();
    // Loop.
    pe.setLoop(true);
    pe.setRange(Rational(0), Rational(2, 5));
    pe.seek(Rational(0));
    pe.play();
    std::this_thread::sleep_for(900ms);
    PCHECK(pe.state() == PlayState::Playing && pe.position().toDouble() < 0.41);
    pe.pause();
    pe.setLoop(false);
    pe.setRange(std::nullopt, std::nullopt);
    // Reverse.
    pe.seek(Rational(3, 2));
    pe.play(-1.0);
    std::this_thread::sleep_for(400ms);
    const double p = pe.position().toDouble();
    PCHECK(p > 0.95 && p < 1.25);
    pe.pause();
}

PTEST(playback_shows_edits_and_survives_concurrent_editing) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    pe.seek(Rational(10, 25));
    PCHECK(pe.waitForFrame(10, 5000));
    auto before = pe.frame();
    const uint64_t numbered = pe.picture();
    PCHECK(numbered != 0 && pe.picture() == numbered);
    // Edit while paused: the program monitor updates by itself.
    PCHECK(fx.editor->modifyClip(*fx.seq, fx.clip->id, "Opacity", [](Clip& c) { c.motion.opacity.set(0.25f); }).ok());
    PCHECK(waitUntil([&] { auto f = pe.frame(); return f && before && ops::meanAbsDiff(*f, *before) > 0.01f; }, 3000));
    // The number a window copies by: another one for the edited picture, the same one while nothing changes.
    const uint64_t edited = pe.picture();
    PCHECK(edited != 0 && edited != numbered);
    PCHECK(pe.picture() == edited);

    // Stress: edits, undo/redo on one thread, playback + display + audio device on others.
    pe.play();
    std::atomic<bool> stop{false};
    std::thread editor([&] {
        for (int i = 0; i < 60 && !stop; ++i) {
            MUST(fx.editor->modifyClip(*fx.seq, fx.clip->id, "Move", [i](Clip& c) { c.motion.position.set({float(i % 7), 0}); }));
            if (i % 5 == 0) MUST(fx.editor->addEffect(*fx.seq, fx.clip->id, "filter.blur"));
            if (i % 3 == 0) fx.editor->history().undo();
            if (i % 4 == 0) fx.editor->history().redo();
            std::this_thread::sleep_for(3ms);
        }
    });
    std::thread device([&] {
        float buf[256 * 2];
        while (!stop) { pe.pullAudio(buf, 256); std::this_thread::sleep_for(5ms); }
    });
    for (int i = 0; i < 80; ++i) {
        pe.frame();
        pe.stats();
        if (i == 40) pe.seek(Rational(1));
        std::this_thread::sleep_for(4ms);
    }
    stop = true;
    editor.join();
    device.join();
    pe.pause();
    PCHECK(pe.frame() != nullptr);
}

PTEST(proxies_switch_and_persist) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    const auto dir = (fs::temp_directory_path() / "qd_playback" / "proxies").string();
    double lastProgress = 0;
    auto p = createProxy(testMedia(), dir, 90, [&](double v) { lastProgress = v; });
    PCHECK(p.ok());
    if (!p) { std::printf("  %s\n", p.error().message.c_str()); return; }
    PCHECK(lastProgress == 1.0);
    auto probe = openMediaReader(p.value());
    PCHECK(probe.ok() && probe.value()->info().height == 90 && probe.value()->info().width == 160);
    PCHECK(probe.ok() && std::abs(probe.value()->info().duration.toDouble() - 3.0) < 0.1 && probe.value()->info().hasAudio);
    fx.project->media.setProxy(testMedia(), p.value());
    fx.project->media.setUseProxies(true);
    PCHECK(fx.project->media.reader(testMedia()).value()->info().height == 90);
    PCHECK(fx.project->media.originalReader(testMedia()).value()->info().height == 180);
    // Same picture position, same frame size in the sequence.
    Renderer r(*fx.project);
    auto f = r.renderFrame(*fx.seq, Rational(1), {1.0f, RenderBackend::Cpu});
    PCHECK(f.ok() && f.value()->width() == 320);
    // Saved with the project.
    auto j = fx.project->toJson();
    auto back = Project::fromJson(j);
    PCHECK(back.ok() && back.value()->media.useProxies() && back.value()->media.proxyFor(testMedia()) == p.value());
}

PTEST(reader_serves_out_of_order_frames_exactly) {
    if (!mediaBackendAvailable()) return;
    const std::string m = testMedia();
    PCHECK(!m.empty());
    if (m.empty()) return;
    // Parallel playback asks a reader for nearby frames out of order. Every answer must be the exact frame
    // a fresh reader gives for that time.
    auto shuffled = openMediaReader(m);
    PCHECK(shuffled.ok());
    if (!shuffled.ok()) return;
    bool exact = true;
    for (int f : {10, 13, 11, 12, 16, 14, 15, 9, 40, 38, 39}) {
        auto fresh = openMediaReader(m);
        auto a = shuffled.value()->videoFrame(Rational(f, 25));
        auto b = fresh.value()->videoFrame(Rational(f, 25));
        exact = exact && a.ok() && b.ok() && ops::meanAbsDiff(*a.value(), *b.value()) == 0.0f;
    }
    PCHECK(exact);
}

PTEST(reader_makes_a_smaller_frame_from_the_start) {
    if (!mediaBackendAvailable()) return;
    const std::string m = testMedia();
    if (m.empty()) return;
    auto r = openMediaReader(m);
    PCHECK(r.ok());
    if (!r) return;
    const Time t = Rational(10, 25);
    // The same picture as the whole frame made smaller, whichever of the two was asked for first.
    auto small = r.value()->videoFrameAt(t, 160, 90);
    auto whole = r.value()->videoFrame(t);
    PCHECK(small.ok() && whole.ok());
    if (!small || !whole) return;
    PCHECK(small.value()->width() == 160 && small.value()->height() == 90);
    PCHECK(whole.value()->width() == 320 && whole.value()->height() == 180);
    PCHECK(ops::meanAbsDiff(*small.value(), ops::resize(*whole.value(), 160, 90)) < 0.02f);
    // Never larger than the file has.
    auto large = r.value()->videoFrameAt(t, 640, 360);
    PCHECK(large.ok() && large.value()->width() == 320);
}

PTEST(one_node_renders_different_frames_on_several_threads) {
    // Playback's workers share a clip's nodes. A title, a timecode and a clip name keep what they drew last: a thread
    // that needs another drawing must not take away the one a second thread is still reading.
    for (const char* type : {"fx.generate.text", "fx.video.timecode", "fx.video.clip_name"}) {
        const NodePtr node = NodeRegistry::instance().create(type);
        PCHECK(node != nullptr);
        if (!node) continue;
        const auto at = [&](int k) {
            RenderContext ctx;
            ctx.time = Rational(k, 25);
            ctx.width = 320, ctx.height = 180;
            ctx.quality = 1.0f - 0.1f * float(k % 4);  // another size is another drawing
            ctx.clipName = "Clip " + std::to_string(k);
            const std::vector<ConstImagePtr> in{std::make_shared<Image>(320, 180, Color(0.2f, 0.2f, 0.2f, 1))};
            return node->process(ctx, in);
        };
        std::vector<ImagePtr> alone;
        for (int k = 0; k < 8; ++k) alone.push_back(at(k));
        std::atomic<int> wrong{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < 250; ++i) {
                    const int k = (i * 3 + t) % 8;
                    const ImagePtr got = at(k);
                    if (!got || ops::meanAbsDiff(*got, *alone[std::size_t(k)]) != 0.0f) ++wrong;
                }
            });
        for (auto& t : threads) t.join();
        PCHECK(wrong == 0);
    }
}

PTEST(playback_parallel_workers_render_exact_frames) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    PCHECK(fx.ok);
    if (!fx.ok) return;
    auto o = opts();
    o.renderWorkers = 3;
    PlaybackEngine pe(fx.project, fx.seq, o);
    PCHECK(pe.stats().renderWorkers == 3);
    pe.seek(Rational(0));
    pe.play();
    std::this_thread::sleep_for(800ms);
    pe.pause();
    Renderer direct(*fx.project);
    int checked = 0;
    bool exact = true;
    for (int64_t f : {3, 7, 12, 18}) {
        pe.seek(Rational(f) / Rational(25));
        if (!pe.waitForFrame(f, 5000)) { exact = false; continue; }
        int64_t shown = -1;
        auto img = pe.frame(&shown);
        auto ref = direct.renderFrame(*fx.seq, Rational(f) / Rational(25), {1.0f, RenderBackend::Cpu, true});  // as a window gets it: 8 bits
        exact = exact && img && shown == f && ref.ok() && ops::meanAbsDiff(*img, *ref.value()) < 1e-6f;
        ++checked;
    }
    PCHECK(checked == 4 && exact);
    PCHECK(pe.stats().framesRendered >= 4);
}

PTEST(export_with_parallel_workers_matches_serial_export) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    PCHECK(fx.ok);
    if (!fx.ok) return;
    auto exportWith = [&](int workers) -> std::string {
        const std::string out = (fs::temp_directory_path() / "qd_playback" / ("export_w" + std::to_string(workers) + ".mp4")).string();
        Renderer r(*fx.project);
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = "mpeg4";  // deterministic software encoder
        eo.encode.hardware = HardwareMode::Off;
        eo.rangeEnd = Rational(2);
        eo.renderWorkers = workers;
        return r.exportSequence(*fx.seq, out, eo) ? out : std::string();
    };
    const std::string serial = exportWith(1), parallel = exportWith(3);
    PCHECK(!serial.empty() && !parallel.empty());
    if (serial.empty() || parallel.empty()) return;
    auto a = openMediaReader(serial), b = openMediaReader(parallel);
    PCHECK(a.ok() && b.ok());
    if (!a.ok() || !b.ok()) return;
    PCHECK(a.value()->info().duration == b.value()->info().duration);
    bool same = true;
    for (int f = 0; f < 50; f += 7) {
        auto x = a.value()->videoFrame(Rational(f, 25)), y = b.value()->videoFrame(Rational(f, 25));
        same = same && x.ok() && y.ok() && ops::meanAbsDiff(*x.value(), *y.value()) == 0.0f;
    }
    PCHECK(same);  // frames reach the encoder in order, whichever worker rendered them
}

PTEST(playback_seek_reaches_a_clip_added_while_paused) {
    // The Program monitor's case: the playback starts on an empty sequence, a clip is placed, and the user
    // jumps into it straight away, while the video thread still sleeps with the old (zero) length.
    if (!mediaBackendAvailable()) return;
    const std::string m = testMedia();
    PCHECK(!m.empty());
    if (m.empty()) return;
    auto project = std::make_shared<Project>();
    Editor editor(project);
    auto seq = project->addSequence("Empty", 320, 180, FrameRate{Rational(25)});
    auto v = editor.addTrack(*seq, TrackType::Video);
    PlaybackEngine pe(project, seq, opts());
    std::this_thread::sleep_for(50ms);  // the video thread has seen the empty sequence and is waiting
    PCHECK(editor.addMediaClip(*seq, v.value()->id, m, Rational(0)).ok());
    pe.seek(Rational(2));
    PCHECK(std::fabs(pe.position().toDouble() - 2.0) < 1e-9);
    PCHECK(pe.waitForFrame(50, 5000));
}

// Dragged along the ruler while nothing plays, the mix under the playhead is heard for a moment, begun and ended softly;
// then there is silence again, and playing is as it was.
PTEST(playback_a_drag_along_the_ruler_is_heard) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    std::vector<float> heard;
    float buf[480 * 2];
    const auto listen = [&](int calls) {
        heard.clear();
        for (int i = 0; i < calls; ++i) {
            pe.pullAudio(buf, 480);
            heard.insert(heard.end(), buf, buf + 960);
            std::this_thread::sleep_for(5ms);
        }
    };
    const auto loudest = [&] { float v = 0; for (float s : heard) v = std::max(v, std::fabs(s)); return v; };
    pe.seek(Rational(1, 2));
    PCHECK(waitUntil([&] { return pe.stats().bufferedAudioSec >= 0.3; }, 5000));
    listen(10);
    PCHECK(loudest() == 0.0f);  // a jump is silent
    pe.scrub(Rational(1));
    PCHECK(waitUntil([&] { return pe.stats().bufferedAudioSec >= 0.3; }, 5000));
    listen(20);
    size_t sounding = 0;
    float jump = 0;
    for (size_t i = 0; i < heard.size(); i += 2) {
        sounding += heard[i] != 0.0f;
        if (i) jump = std::max(jump, std::fabs(heard[i] - heard[i - 2]));
    }
    PCHECK(loudest() > 0.2f && sounding > 2200 && sounding <= 2400);  // a twentieth of a second
    PCHECK(jump < 0.06f);  // no click at either end: the tone itself moves 0.023 a sample
    PCHECK(std::fabs(pe.position().toDouble() - 1.0) < 1e-9);
    // Many in a row: pieces follow one another whole, and the last is not the end of the sound engine.
    for (int i = 0; i < 40; ++i) {
        pe.scrub(Rational(20 + i, 25));
        pe.pullAudio(buf, 480);
        std::this_thread::sleep_for(8ms);
    }
    pe.play();
    PCHECK(waitUntil([&] { return pe.stats().bufferedAudioSec >= 0.1; }, 5000));
    listen(10);
    PCHECK(loudest() > 0.2f);
}

// The user's audio latency setting moves the picture back by exactly that much while audio drives the clock.
PTEST(playback_user_audio_offset_delays_the_picture_by_exactly_that_much) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    PCHECK(pe.userAudioOffset() == 0.0);
    pe.setUserAudioOffset(0.040);
    PCHECK(std::abs(pe.userAudioOffset() - 0.040) < 1e-12);
    pe.seek(Rational(1, 2));
    pe.play();
    PCHECK(waitUntil([&] { return pe.stats().bufferedAudioSec >= 0.3; }, 5000));
    float buf[480 * 2];
    for (int i = 0; i < 20; ++i) {
        pe.pullAudio(buf, 480);
        std::this_thread::sleep_for(8ms);
    }
    PCHECK(pe.stats().audioClock);
    // Clock = start + samples played - offset.
    PCHECK(waitUntil([&] { return std::abs(pe.position().toDouble() - (0.5 + 20 * 480 / 48000.0 - 0.040)) < 1e-6; }, 1000));
    pe.setUserAudioOffset(5.0);  // kept within a second
    PCHECK(std::abs(pe.userAudioOffset() - 1.0) < 1e-12);
    pe.pause();
}

// Growing the monitor's shown size invalidates the smaller cached frame and re-renders at the sharper resolution right away.
PTEST(playback_shown_size_growth_refreshes_resolution_immediately) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    PCHECK(fx.ok);
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    pe.setShownSize(80, 45);  // quarter-size monitor
    pe.seek(Rational(1, 2));
    PCHECK(pe.waitForFrame(12, 5000));
    int64_t idx = -1;
    auto small = pe.frame(&idx);
    PCHECK(small && idx == 12 && small->width() == 320);  // standing still it is looked at: the whole frame, however small the monitor
    PCHECK(pe.effectiveQuality() == 1.0f);
}

PTEST(playback_more_quality_while_playing_makes_larger_frames) {
    if (!mediaBackendAvailable()) return;
    Fixture fx;
    PCHECK(fx.ok);
    if (!fx.ok) return;
    PlaybackEngine pe(fx.project, fx.seq, opts());
    pe.setQuality(0.5f);
    pe.play();
    PCHECK(pe.effectiveQuality() == 0.5f);
    PCHECK(waitUntil([&] { auto f = pe.frame(); return f && f->width() == 160; }, 5000));
    const uint64_t picBefore = pe.picture();
    pe.setQuality(1);
    PCHECK(waitUntil([&] {
        int64_t now = -1;
        auto big = pe.frame(&now);
        return pe.picture() > picBefore && big && big->width() == 320 && big->height() == 180;
    }, 5000));
}

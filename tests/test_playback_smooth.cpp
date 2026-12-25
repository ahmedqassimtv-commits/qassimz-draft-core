// What keeps the interface quick while it plays: a frame being drawn holds up no edit, and no more of a picture is made
// than its place on the screen shows.
#include <atomic>
#include <chrono>
#include <functional>
#include <shared_mutex>
#include <thread>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <vector>

#include "qd/gpu/Gpu.h"
#include "qd/graph/NodeGraph.h"
#include "qd/media/Media.h"
#include "qd/perf/Stages.h"
#include "qd/image/ImageOps.h"
#include "qd/playback/Playback.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;
void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
std::shared_ptr<Clip> solid(Color c, Time start, Time length) {
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Generator;
    clip->start = start, clip->duration = length;
    auto g = std::make_shared<NodeGraph>();
    auto n = NodeRegistry::instance().create("source.solid");
    n->setColor("color", c);
    g->setOutput(g->add(n));
    clip->generator = g;
    return clip;
}
}  // namespace

PTEST(playback_draws_from_a_copy_that_looks_the_same) {
    Project p;
    auto s = p.addSequence("s", 320, 180, FrameRate{Rational(25)});
    if (s->videoTracks.empty()) s->videoTracks.push_back(std::make_shared<Track>());
    auto& clips = s->videoTracks[0]->clips;
    clips.push_back(solid({1, 0, 0, 1}, Time(0), Time(2)));
    clips.push_back(solid({0, 1, 0, 1}, Time(2), Time(2)));
    clips.push_back(solid({0, 0, 1, 1}, Time(20), Time(2)));
    auto fx = NodeRegistry::instance().create("filter.blur");
    PCHECK(fx != nullptr);
    if (fx) clips[1]->effects.push_back(fx);
    s->touch();
    const auto copy = s->picturesOf(Time(1), Time(3));
    PCHECK(copy && copy->id == s->id && copy->revision == s->revision);
    if (!copy) return;
    PCHECK(copy->videoTracks[0]->clips.size() == 3);  // both there, and the neighbour
    PCHECK(copy->videoTracks[0]->clips[1] != clips[1] && copy->videoTracks[0]->clips[1]->id == clips[1]->id);
    PCHECK(copy->videoTracks[0]->clips[1]->effects.size() == clips[1]->effects.size());
    PCHECK(s->picturesOf(Time(30), Time(31))->videoTracks[0]->clips.empty());
    Renderer a(p), b(p);
    for (const Time t : {Time(1), Rational(5, 2)}) {
        const auto one = a.renderFrame(*s, t, {}), two = b.renderFrame(*copy, t, {});
        PCHECK(one && two && ops::meanAbsDiff(*one.value(), *two.value()) < 1e-6f);
    }
    // One renderer, the timeline changed and copied again: the new picture, not the one it remembers.
    clips[0]->generator = solid({1, 1, 1, 1}, Time(0), Time(1))->generator;
    s->touch();
    const auto after = b.renderFrame(*s->picturesOf(Time(0), Time(2)), Time(1), {});
    PCHECK(after && after.value()->pixel(5, 5).g > 0.9f);
}

PTEST(playback_makes_the_size_that_was_chosen) {
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 1920, 1080, FrameRate{Rational(25)});
    if (s->videoTracks.empty()) s->videoTracks.push_back(std::make_shared<Track>());
    s->videoTracks[0]->clips.push_back(solid({1, 0, 0, 1}, Time(0), Time(4)));
    s->touch();
    PlaybackEngine pb(p, s, {});
    pb.setQuality(1);
    PCHECK(pb.effectiveQuality() == 1.0f);
    pb.setShownSize(558, 314);
    PCHECK(pb.effectiveQuality() == 1.0f);  // standing still: all of it
    pb.play();
    PCHECK(pb.effectiveQuality() == 1.0f);  // Full is Full, however small the monitor, while this computer keeps up
    for (const float q : {0.5f, 0.25f, 0.125f, 0.0625f}) {
        pb.setQuality(q);
        PCHECK(pb.effectiveQuality() == q);
    }
    pb.setPausedQuality(1);
    pb.pause();
    PCHECK(pb.effectiveQuality() == 1.0f);  // standing still it has a size of its own
    pb.setPausedQuality(0.5f);
    PCHECK(pb.effectiveQuality() == 0.5f);
    pb.setPausedQuality(1);
    pb.seek(Time(1));
    PCHECK(pb.waitForFrame(25, 5000));
    const auto f = pb.frame();
    PCHECK(f && f->width() == 1920 && f->height() == 1080);
}

// The hand that drags a clip takes the project for itself for a moment, many times a second. It waited for the frame that
// was being drawn; now it waits for none.
PTEST(playback_drawing_holds_up_no_edit) {
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 1920, 1080, FrameRate{Rational(25)});
    if (s->videoTracks.empty()) s->videoTracks.push_back(std::make_shared<Track>());
    auto c = solid({1, 0, 0, 1}, Time(0), Time(60));
    for (int i = 0; i < 4; ++i)
        if (auto fx = NodeRegistry::instance().create("filter.blur")) fx->setFloat("radius", 60), c->effects.push_back(fx);
    s->videoTracks[0]->clips.push_back(c);
    s->touch();
    PlaybackEngine::Options slow;
    slow.backend = RenderBackend::Cpu, slow.renderWorkers = 2;
    PlaybackEngine pb(p, s, slow);
    pb.play();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    double worst = 0;
    for (int i = 0; i < 20; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        { std::unique_lock lock(p->lock); }
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    const double frame = pb.stats().avgRenderMs;
    std::fprintf(stderr, "a frame takes %.0f ms, an edit waited %.1f ms at most\n", frame, worst);
    PCHECK(worst < 25 || worst < frame / 4);
}

// A control dragged while it stands still: edits come faster than pictures are made, and the monitor follows all the same,
// always forwards, and ends on the last one.
PTEST(playback_a_drag_is_seen_while_it_goes) {
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 640, 360, FrameRate{Rational(25)});
    if (s->videoTracks.empty()) s->videoTracks.push_back(std::make_shared<Track>());
    auto c = solid({1, 1, 1, 1}, Time(0), Time(60));
    if (auto fx = NodeRegistry::instance().create("filter.blur")) fx->setFloat("radius", 60), c->effects.push_back(fx);
    s->videoTracks[0]->clips.push_back(c);
    s->touch();
    PlaybackEngine::Options o;
    o.backend = RenderBackend::Cpu, o.renderWorkers = 2;
    PlaybackEngine pb(p, s, o);
    pb.seek(Rational(1));
    PCHECK(pb.waitForFrame(25, 5000));
    const double frame = std::max(1.0, pb.stats().avgRenderMs);
    const auto brightness = [&] {
        const auto f = pb.frame();
        const auto m = f ? f->pixel(f->width() / 2, f->height() / 2) : Color(0, 0, 0, 0);
        return m.r;
    };
    // It gets darker with every edit, each a third of a picture's time after the one before.
    int seen = 0, back = 0;
    float was = brightness();
    const auto began = std::chrono::steady_clock::now();
    const int edits = 60;
    for (int i = 1; i <= edits; ++i) {
        {
            std::unique_lock lock(p->lock);
            c->motion.opacity.set(1.0f - 0.9f * float(i) / edits);
            s->touch();
        }
        const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double, std::milli>(std::clamp(frame / 3, 1.0, 40.0));
        while (std::chrono::steady_clock::now() < until) {
            const float now = brightness();
            if (now < was - 1e-4f) ++seen;
            if (now > was + 1e-4f) ++back;
            was = now;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    std::fprintf(stderr, "a frame takes %.0f ms; of %d edits %d were seen on the way\n", frame, edits, seen);
    // A build that checks its threads makes only five pictures in all this time: a third of what there was time for.
    const double could = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() / frame;
    PCHECK(seen >= 5 || (seen >= 2 && seen >= could / 3));
    PCHECK(back == 0);
    float last = 1;
    for (int i = 0; i < 400 && std::abs(last - 0.1f) > 0.05f; ++i) {
        last = brightness();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    PCHECK(std::abs(last - 0.1f) <= 0.05f);
}

// A control dragged while it plays: the device never runs dry and the playhead only goes forwards.
PTEST(playback_goes_on_under_a_dragged_control) {
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 64, 36, FrameRate{Rational(25)});
    if (s->videoTracks.empty()) s->videoTracks.push_back(std::make_shared<Track>());
    auto c = solid({1, 1, 1, 1}, Time(0), Time(60));
    s->videoTracks[0]->clips.push_back(c);
    s->touch();
    PlaybackEngine::Options o;
    o.backend = RenderBackend::Cpu;
    PlaybackEngine pb(p, s, o);
    pb.seek(Rational(1));
    PCHECK(pb.waitForFrame(25, 5000));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // the sound to begin with is mixed
    pb.play();
    // The device: ten milliseconds of sound every ten milliseconds, on a clock of its own.
    std::atomic<bool> stop{false};
    std::thread device([&] {
        std::vector<float> buf(480 * 2);
        for (auto at = std::chrono::steady_clock::now(); !stop; at += std::chrono::milliseconds(10)) {
            std::this_thread::sleep_until(at);
            pb.pullAudio(buf.data(), 480);
        }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto dry = pb.stats().audioUnderruns;
    double was = pb.position().toDouble();
    const double from = was;
    int back = 0;
    const auto began = std::chrono::steady_clock::now();
    for (int i = 1; i <= 100; ++i) {
        {
            std::unique_lock lock(p->lock);
            c->motion.opacity.set(1.0f - 0.005f * float(i));
            s->touch();
        }
        pb.refresh();
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        const double now = pb.position().toDouble();
        if (now < was - 1e-6) ++back;
        was = now;
    }
    const double real = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    const auto ran = pb.stats().audioUnderruns - dry;
    stop = true;
    device.join();
    std::fprintf(stderr, "in %.2f s it went %.2f s, ran dry %d times, went back %d times\n", real, was - from, int(ran), back);
    PCHECK(back == 0);
    PCHECK(ran == 0);
    PCHECK(std::abs((was - from) - real) < 0.12);
}

namespace {
// 12 s, one key frame in every 250, each frame a grey of its own.
std::string longGop() {
    static std::string path;
    if (!path.empty()) return path;
    const auto dir = std::filesystem::temp_directory_path() / "qd_playback_smooth";
    std::filesystem::create_directories(dir);
    path = (dir / "steps.mp4").string();
    EncodeSettings es;
    es.width = 320, es.height = 180, es.frameRate = FrameRate{Rational(25)}, es.crf = 12;
    auto w = createMediaWriter(path, es);
    if (!w) return path = "";
    for (int i = 0; i < 300; ++i) {
        const float v = 0.1f + 0.8f * float(i % 50) / 50;
        if (!w.value()->writeVideo(ops::solid(320, 180, Color(v, v, v, 1)))) return path = "";
    }
    if (!w.value()->finish()) return path = "";
    return path;
}
}  // namespace

// A file read in several places at once gives, in each of them, the frames it gives when it is read from one end to the other.
PTEST(playback_reads_a_file_in_several_places_at_once) {
    const std::string file = longGop();
    PCHECK(!file.empty());
    if (file.empty()) return;
    auto plain = openMediaReader(file), shared = openMediaReader(file);
    PCHECK(plain && shared);
    if (!plain || !shared) return;
    std::vector<float> want;
    for (int i = 0; i < 300; ++i) {
        const auto f = plain.value()->videoFrame(Rational(i, 25));
        PCHECK(f && f.value());
        want.push_back(f && f.value() ? f.value()->pixel(160, 90).g : -1);
    }
    std::atomic<int> wrong{0};
    const auto read = [&](int from, int step) {
        for (int k = 0; k < 60; ++k) {
            const int i = std::clamp(from + k * step, 0, 299);
            const auto f = shared.value()->videoFrame(Rational(i, 25));
            if (!f || !f.value() || std::fabs(f.value()->pixel(160, 90).g - want[std::size_t(i)]) > 1e-4f) ++wrong;
        }
    };
    std::vector<std::thread> at;
    for (const auto& [from, step] : {std::pair{0, 1}, std::pair{120, 1}, std::pair{230, 1}, std::pair{299, -5}, std::pair{60, 3}}) at.emplace_back(read, from, step);
    shared.value()->prepare(Rational(7));
    for (auto& t : at) t.join();
    PCHECK(wrong == 0);
}

// QD_CUTS_BENCH=<file>: how many frames of a timeline of short pieces of it are there in time.
PTEST(playback_of_many_cuts) {
    const char* file = std::getenv("QD_CUTS_BENCH");
    if (!file) return;
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 480, 270, FrameRate{Rational(30)});
    Editor e(p);
    auto v = e.addTrack(*s, TrackType::Video);
    for (int i = 0; i < 24; ++i) {
        auto c = e.addMediaClip(*s, v.value()->id, file, Rational(i, 2));
        if (!c) return;
        c.value()->sourceIn = Rational((i * 37) % 28);
        c.value()->duration = Rational(1, 2);
    }
    s->touch();
    PlaybackEngine pb(p, s, {});
    pb.setQuality(1);
    pb.setShownSize(558, 314);
    pb.waitForFrame(0, 5000);
    pb.play();
    std::set<int64_t> shown;
    const auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(11)) {
        int64_t i = -1;
        if (pb.frame(&i)) shown.insert(i);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const auto st = pb.stats();
    std::fprintf(stderr, "BENCH cuts: %zu of 330 frames shown, %llu dropped, %.1f ms each\n", shown.size(), static_cast<unsigned long long>(st.framesDropped), st.avgRenderMs);
}

namespace {
struct FakeCard final : Image::OnCard {
    mutable std::atomic<int> fetched{0};
    bool gone = false;
    void* handle() const override { return nullptr; }
    std::uint64_t serial() const override { return 7; }
    std::vector<std::uint8_t> pixels() const override {
        ++fetched;
        if (gone) return {};
        std::vector<std::uint8_t> px(4 * 2 * 4);
        for (std::size_t i = 0; i < px.size(); ++i) px[i] = i % 4 == 3 ? 255 : std::uint8_t(i * 7);
        return px;
    }
};
}  // namespace

// A picture left on the graphics card stays there until its pixels are asked for, comes over once whoever asks, and is
// then what a picture fetched at once would have been.
PTEST(playback_a_picture_on_the_card_is_fetched_only_when_read) {
    const auto card = std::make_shared<FakeCard>();
    const Image img = Image::fromCard(card, 4, 2);
    PCHECK(img.onCard() == card && img.memoryBytes() == 4 * 2 * 4 && card->fetched == 0);
    const Image copy = img;
    PCHECK(copy.onCard() == card && card->fetched == 0);
    std::vector<std::uint8_t> out(4 * 2 * 4);
    {
        std::vector<std::jthread> readers;
        std::atomic<int> right{0};
        for (int i = 0; i < 6; ++i)
            readers.emplace_back([&, i] {
                std::vector<std::uint8_t> mine(4 * 2 * 4);
                i % 2 ? img.toRGBA8(mine.data(), 16) : (void)img.data();
                if (i % 2 == 0 || mine == FakeCard().pixels()) ++right;
            });
        readers.clear();
        PCHECK(right == 6);
    }
    PCHECK(card->fetched == 1);
    img.toRGBA8(out.data(), 16);
    PCHECK(out == FakeCard().pixels() && card->fetched == 1);
    const Image at = Image::fromRGBA8(FakeCard().pixels(), 4, 2, 16);
    PCHECK(img.pixel(1, 1).r == at.pixel(1, 1).r && img.pixel(3, 0).g == at.pixel(3, 0).g);
    Image written = img;
    written.setPixel(0, 0, Color(1, 1, 1, 1));  // no longer what the card holds
    PCHECK(!written.onCard() && img.onCard());
    const auto lost = std::make_shared<FakeCard>();
    lost->gone = true;
    PCHECK(Image::fromCard(lost, 4, 2).pixel(3, 1).a == 0);
}

// Dragging back through a file with few key frames: the frames that were passed on the way to where the hand was are still
// there, so going back over them decodes nothing. And they are the right ones.
PTEST(playback_going_back_reads_nothing_again) {
    const std::string file = longGop();
    if (file.empty()) return;
    auto there = openMediaReader(file), straight = openMediaReader(file);
    PCHECK(there && straight);
    if (!there || !straight) return;
    std::vector<float> right;
    for (int i = 0; i <= 45; ++i) {
        auto f = straight.value()->videoFrame(Rational(i, 25));
        right.push_back(f ? f.value()->pixel(100, 90).r : -1);
    }
    PCHECK(bool(there.value()->videoFrame(Rational(45, 25))));
    perf::enableStageTiming(true);
    perf::resetStageTimes();
    bool same = true;
    for (int i = 44; i >= 0; --i) {
        auto f = there.value()->videoFrame(Rational(i, 25));
        same = same && f && std::abs(f.value()->pixel(100, 90).r - right[std::size_t(i)]) < 1e-4f;
    }
    PCHECK(same);
    PCHECK(perf::stageMillis()[std::size_t(perf::Stage::Decode)] == 0);
    perf::enableStageTiming(false);
}

// Decoded video goes to the graphics card as its file codes it and is turned into colour there. It is the picture the
// processor makes of the same frame, to a code or two, at odd sizes as well.
PTEST(playback_video_turned_into_colour_on_the_card_is_the_same) {
    const auto dev = gpu::defaultDevice();
    if (!dev) { std::printf("  (no GPU/driver available - skipped)\n"); return; }
    const auto dir = std::filesystem::temp_directory_path() / "qd_playback_smooth";
    std::filesystem::create_directories(dir);
    const std::string file = (dir / "colours.mp4").string();
    EncodeSettings es;
    es.width = 642, es.height = 362, es.frameRate = FrameRate{Rational(25)}, es.crf = 8;
    auto w = createMediaWriter(file, es);
    PCHECK(bool(w));
    if (!w) return;
    Image bars = ops::linearGradient(642, 362, Color(0.9f, 0.05f, 0.1f, 1), Color(0.05f, 0.3f, 0.95f, 1));
    ops::drawRect(bars, Vec2(100, 60), Vec2(300, 200), Color(0.1f, 0.8f, 0.15f, 1));
    ops::drawRect(bars, Vec2(420, 200), Vec2(560, 300), Color(1, 1, 1, 1));
    for (int i = 0; i < 3; ++i) PCHECK(bool(w.value()->writeVideo(bars)));
    PCHECK(bool(w.value()->finish()));
    auto reader = openMediaReader(file);
    PCHECK(bool(reader));
    if (!reader) return;
    const auto frame = reader.value()->videoFrame(Rational(1, 25));
    PCHECK(frame && frame.value()->planes());
    if (!frame || !frame.value()->planes()) return;
    const std::size_t size = 642 * 362 * 4;
    std::vector<std::uint8_t> card(size), here(size);
    dev->downloadSrgb8(*dev->uploadImage(*frame.value())).toRGBA8(card.data(), 642 * 4);
    frame.value()->toRGBA8(here.data(), 642 * 4);
    int worst = 0;
    double sum = 0;
    for (std::size_t i = 0; i < size; ++i) {
        const int off = std::abs(int(card[i]) - int(here[i]));
        worst = std::max(worst, off);
        sum += off;
    }
    std::printf("  colour on the card: %d codes off at most, %.3f on average\n", worst, sum / double(size));
    PCHECK(worst <= 1);
    PCHECK(sum / double(size) < 0.01);
}

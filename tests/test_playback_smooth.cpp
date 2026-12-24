// What keeps the interface quick while it plays: a frame being drawn holds up no edit, and no more of a picture is made
// than its place on the screen shows.
#include <atomic>
#include <chrono>
#include <functional>
#include <shared_mutex>
#include <thread>

#include "qd/graph/NodeGraph.h"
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

PTEST(playback_makes_no_more_than_is_seen) {
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 1920, 1080, FrameRate{Rational(25)});
    if (s->videoTracks.empty()) s->videoTracks.push_back(std::make_shared<Track>());
    s->videoTracks[0]->clips.push_back(solid({1, 0, 0, 1}, Time(0), Time(4)));
    s->touch();
    PlaybackEngine pb(p, s, {});
    pb.setQuality(1);
    PCHECK(pb.effectiveQuality() == 1.0f);
    pb.setShownSize(558, 314);
    PCHECK(pb.effectiveQuality() == 0.5f);  // 960 wide: still more than is shown
    pb.setShownSize(961, 541);
    PCHECK(pb.effectiveQuality() == 1.0f);
    pb.setShownSize(300, 169);
    PCHECK(pb.effectiveQuality() == 0.25f);
    pb.setQuality(0.5f);
    PCHECK(pb.effectiveQuality() == 0.25f);
    pb.seek(Time(1));
    PCHECK(pb.waitForFrame(25, 5000));
    const auto f = pb.frame();
    PCHECK(f && f->width() == 480 && f->height() == 270);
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

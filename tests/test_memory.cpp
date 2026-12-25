// What the program keeps in memory, on computers of every size, and what it does when a graphics card has no more to give.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "qd/core/MemoryBudget.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/NodeGraph.h"
#include "qd/image/ImageOps.h"
#include "qd/playback/Playback.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

constexpr uint64_t MiB = uint64_t(1) << 20, GiB = uint64_t(1) << 30;

struct Budget {  // for one test
    explicit Budget(uint64_t bytes) { memory::setPictureBudget(bytes); }
    ~Budget() { memory::setPictureBudget(0); }
};

struct Scene {
    ProjectPtr project = std::make_shared<Project>();
    Editor editor{project};
    SequencePtr seq;
    Scene(int w, int h) {
        seq = project->addSequence("M", w, h, FrameRate{Rational(25)});
        auto v = editor.addTrack(*seq, TrackType::Video);
        auto g = std::make_shared<NodeGraph>();
        g->setOutput(g->add(NodeRegistry::instance().create("source.gradient")));
        (void)editor.addGeneratorClip(*seq, v.value()->id, g, Time{}, Rational(20), "G");
    }
};

// A card that says no: out of memory, or gone, from the first picture it is given.
class RefusingCard final : public gpu::Device {
public:
    explicit RefusingCard(bool goes) : m_goes(goes) { m_info.name = "Refusing card"; }
    const gpu::AdapterInfo& info() const override { return m_info; }
    bool lost() const override { return m_lost; }
    gpu::TexturePtr create(int, int) override { return refuse(); }
    gpu::TexturePtr upload(const Image&) override { return refuse(); }
    Image download(gpu::Texture&) override { refuse(); return {}; }
    void dispatch(const gpu::Dispatch&) override { refuse(); }
    void finish() override {}
    gpu::TexturePtr uploadBytes(const void*, size_t) override { return refuse(); }
    gpu::TexturePtr createBytes(size_t) override { return refuse(); }
    void downloadBytes(gpu::Texture&, size_t, const std::function<void(const uint8_t*)>&) override { refuse(); }
    std::atomic<int> asked{0};

private:
    gpu::TexturePtr refuse() {
        ++asked;
        if (!m_goes) throw std::bad_alloc();
        m_lost = true;
        throw gpu::DeviceError("the graphics device was reset");
    }
    gpu::AdapterInfo m_info;
    bool m_goes;
    std::atomic<bool> m_lost{false};
};

} // namespace

MTEST(memory_budget_suits_the_computer) {
    MCHECK(memory::pictureBudgetFor(2 * GiB) == 192 * MiB);
    MCHECK(memory::pictureBudgetFor(4 * GiB) == 192 * MiB);
    MCHECK(memory::pictureBudgetFor(16 * GiB) == 512 * MiB);
    MCHECK(memory::pictureBudgetFor(128 * GiB) == 2 * GiB);
    MCHECK(memory::recycledLimitFor(4 * GiB) == 128 * MiB && memory::recycledLimitFor(64 * GiB) == 512 * MiB);
    // Plenty free: the budget. Little free: what is there beyond the part left for other programs. None: give some back.
    MCHECK(memory::pictureLimitFor(16 * GiB, 10 * GiB, 0) == 512 * MiB);
    const uint64_t leave = 16 * GiB / 10;
    MCHECK(memory::pictureLimitFor(16 * GiB, leave + 100 * MiB, 200 * MiB) == 300 * MiB);
    MCHECK(memory::pictureLimitFor(16 * GiB, leave - 100 * MiB, 200 * MiB) == 100 * MiB);
    MCHECK(memory::pictureLimitFor(16 * GiB, 0, 200 * MiB) == 0);
}

MTEST(memory_left_to_the_other_programs_is_taken_from_the_pictures) {
    const uint64_t all = memory::machineBytes();
    memory::setShare(all / 4);
    MCHECK(memory::machineBytes() < all / 2);
    MCHECK(memory::pictureBudget() <= memory::pictureBudgetFor(all));
    memory::setShare(all * 4);  // more than there is counts as all of it
    MCHECK(memory::machineBytes() >= all && memory::machineBytes() < all * 2);
    memory::setShare(0);
    MCHECK(memory::machineBytes() == all);
}

MTEST(memory_frames_kept_by_every_render_thread_share_one_budget) {
    const Budget budget(40 * MiB);
    const size_t before = FrameCache::bytesInAll();
    FrameCache a, b;
    const auto frame = [] { return std::make_shared<const Image>(1024, 512); };  // 8 MB
    for (uint64_t k = 0; k < 5; ++k) a.put(k, frame());
    MCHECK(a.get(4) != nullptr);
    for (uint64_t k = 0; k < 4; ++k) b.put(k, frame());
    MCHECK(FrameCache::bytesInAll() <= 40 * MiB);
    MCHECK(b.get(0) && b.get(3));               // the ones in use stay
    MCHECK(!a.get(0) && !a.get(1));             // the ones that waited longest went, from the other cache
    MCHECK(a.get(4) != nullptr);
    a.clear();
    b.clear();
    MCHECK(FrameCache::bytesInAll() <= before);
}

MTEST(memory_an_eight_bit_picture_counts_as_what_it_takes) {
    const Image im = Image::fromRGBA8(std::vector<uint8_t>(size_t(64) * 64 * 4, 200), 64, 64, 64 * 4);
    MCHECK(im.memoryBytes() == size_t(64) * 64 * 4);
    (void)im.row(0);
    MCHECK(im.memoryBytes() == size_t(64) * 64 * 20);
}

MTEST(memory_playback_makes_fewer_large_frames_ahead) {
    const Budget budget(12 * MiB);
    Scene s(1024, 1024);  // 4 MB each as a window gets them: six fit
    PlaybackEngine::Options o;
    o.quality = 1.0f;
    o.backend = RenderBackend::Cpu;
    o.renderWorkers = 2;
    o.framesAhead = 24;
    o.framesBehind = 2;
    PlaybackEngine pe(s.project, s.seq, o);
    pe.seek(Rational(0));
    MCHECK(pe.waitForFrame(0, 20000));
    MCHECK(pe.waitForFrame(1, 20000));
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    MCHECK(pe.stats().bufferedFrames <= 6 + 2 + 2);
}

MTEST(memory_a_card_that_runs_out_gives_the_frame_to_the_processor) {
    Scene s(320, 180);
    Renderer cpu(*s.project);
    const auto want = cpu.renderFrame(*s.seq, Rational(1), {1.0f, RenderBackend::Cpu});
    for (const bool goes : {false, true}) {
        Renderer r(*s.project);
        const auto card = std::make_shared<RefusingCard>(goes);
        r.setGpuDevice(card);
        const auto got = r.renderFrame(*s.seq, Rational(1), {});
        MCHECK(card->asked > 0);
        MCHECK(got.ok() && want.ok() && ops::meanAbsDiff(*got.value(), *want.value()) == 0.0f);
        MCHECK(r.lastBackend() == "CPU");
        // Gone for good: the next frame is not even offered to it.
        const int asked = card->asked;
        MCHECK(r.renderFrame(*s.seq, Rational(2), {}).ok());
        MCHECK(goes ? card->asked == asked : card->asked > asked);
    }
}

MTEST(the_best_graphics_card_is_tried_first_and_the_others_after_it) {
    const auto card = [](int index, bool discrete, bool software, uint64_t memory) {
        gpu::AdapterInfo a;
        a.index = index, a.discrete = discrete, a.software = software, a.memoryBytes = memory;
        return a;
    };
    using Order = std::vector<int>;
    // A laptop: the processor's own graphics listed first, with more (shared) memory than the card beside it.
    MCHECK((gpu::adapterOrder({card(0, false, false, 16 * GiB), card(1, true, false, 4 * GiB)}) == Order{1, 0}));
    // Two cards: the bigger one, wherever it is listed. Software only when there is nothing else.
    MCHECK((gpu::adapterOrder({card(0, false, true, 32 * GiB), card(1, true, false, 2 * GiB), card(2, true, false, 8 * GiB)}) == Order{2, 1, 0}));
    MCHECK((gpu::adapterOrder({card(0, false, true, 8 * GiB)}) == Order{0}));
    MCHECK(gpu::adapterOrder({}).empty());
}

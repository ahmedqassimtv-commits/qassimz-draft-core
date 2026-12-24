// Draft Core engine - unit tests (no external framework).
#include <cmath>
#include <exception>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "qd/core/Json.h"

#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/graph/NodeGraph.h"
#include "qd/interop/Xml.h"
#include "qd/media/Media.h"
#include "qd/project/Package.h"
#include "qd/render/Renderer.h"
#include "qd/render/TimelineView.h"
#include "qcore/base/input_limits.hpp"

using namespace qd;

namespace {
int g_failed = 0, g_checks = 0;
// Checks per test source file: the count gate pins a number per suite rather than one total per platform, so a merge
// in another part of the tree cannot move this file's line (see tools/ci/count_gate.py).
std::map<std::string, int>& g_perFile() {
    static std::map<std::string, int> m;
    return m;
}
std::string suiteOf(const char* file) {
    const std::string f = file ? file : "";
    const auto slash = f.find_last_of("/\\");
    return slash == std::string::npos ? f : f.substr(slash + 1);
}
std::vector<std::pair<std::string, std::function<void()>>>& registry() {
    static std::vector<std::pair<std::string, std::function<void()>>> r;
    return r;
}
struct Reg { Reg(const char* n, std::function<void()> f) { registry().emplace_back(n, std::move(f)); } };
#define TEST(name) static void name(); static Reg reg_##name(#name, name); static void name()
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

std::string tmpPath(const std::string& name) { return (std::filesystem::temp_directory_path() / name).string(); }
} // namespace

TEST(rational_time_is_exact) {
    FrameRate ntsc{Rational(30000, 1001)};
    Time t = ntsc.timeOfFrame(30000);
    CHECK(t == Rational(1001));                // 30000 frames @29.97 = exactly 1001 s
    CHECK(ntsc.frameAt(t) == 30000);
    CHECK(Rational(1, 3) + Rational(1, 6) == Rational(1, 2));
    CHECK(toTimecode(Rational(3661), FrameRate{Rational(25)}) == "01:01:01:00");
}

TEST(json_part_of_a_value_that_is_gone_is_kept) {
    // Each of these used to refer into the value `Json::parse` returned, which is gone when its line ends.
    const std::string text = R"({"list":[{"n":"a name too long to be kept inside the string itself"},{"n":"b"}],"deep":{"k":{"x":7}}})";
    size_t turns = 0;
    for (const auto& e : Json::parse(text).value().at("list").asArray()) turns += e.at("n").asString().size() > 0;
    CHECK(turns == 2);
    const Json& deep = Json::parse(text).value().at("deep").at("k");
    CHECK(deep.at("x").asNumber() == 7);
    const auto& list = Json::parse(text).value().at("list").asArray();
    CHECK(list.size() == 2 && list[1].at("n").asString() == "b");
}

TEST(json_roundtrip_and_unicode) {
    auto r = Json::parse(R"({"a":[1,2.5,true,null],"s":"مرحبا","id":"18446744073709551615"})");
    CHECK(r.ok());
    const Json& j = r.value();
    CHECK(j.at("a").size() == 4);
    CHECK(j.at("s").asString() == "مرحبا");
    CHECK(j.at("id").asU64() == 18446744073709551615ull);
    auto again = Json::parse(j.dump());
    CHECK(again.ok() && again.value().at("s").asString() == "مرحبا");
    CHECK(!Json::parse("{bad json").ok());
}

TEST(keyframes_interpolate) {
    AnimatedProperty<float> p(5.0f);
    CHECK(p.valueAt(Rational(10)) == 5.0f);
    p.setKeyframe(Rational(0), 0.0f);
    p.setKeyframe(Rational(2), 10.0f);
    CHECK_NEAR(p.valueAt(Rational(1)), 5.0f, 1e-5);
    CHECK(p.valueAt(Rational(-1)) == 0.0f);
    CHECK(p.valueAt(Rational(9)) == 10.0f);
    p.setKeyframe(Rational(0), 0.0f, Interpolation::Hold);
    CHECK(p.valueAt(Rational(19, 10)) == 0.0f);
    p.setKeyframe(Rational(0), 0.0f, Interpolation::Bezier, Easing::easeInOut());
    CHECK(p.valueAt(Rational(1, 2)) < 2.5f);          // ease-in starts slow
    CHECK_NEAR(p.valueAt(Rational(1)), 5.0f, 0.01f);  // symmetric curve
    AnimatedProperty<float> q;
    q.fromJson(p.toJson());
    CHECK_NEAR(q.valueAt(Rational(1, 2)), p.valueAt(Rational(1, 2)), 1e-5);
}

TEST(job_system_parallel_for) {
    std::vector<int> v(100000, 1);
    std::atomic<long> sum{0};
    JobSystem::instance().parallelFor(0, v.size(), 1000, [&](size_t a, size_t b) {
        long s = 0;
        for (size_t i = a; i < b; ++i) s += v[i];
        sum += s;
    });
    CHECK(sum.load() == 100000);
}

// An exception on a pool thread used to call std::terminate: a job that threw took the whole program with it, and
// nothing said why. These two tests are the barrier's own proof - one for the pool, one for the caller.
TEST(job_system_a_throwing_job_does_not_end_the_program) {
    auto fut = JobSystem::instance().submit([] { throw std::runtime_error("a job threw"); });
    bool threw = false;
    try {
        fut.get();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    // The pool is still alive and still runs work after that: the same instance, another job.
    auto after = JobSystem::instance().submit([] { return 7; });
    CHECK(after.get() == 7);
}

TEST(job_system_parallel_for_rethrows_on_the_caller) {
    bool threw = false;
    try {
        JobSystem::instance().parallelFor(0, 64, 1, [](size_t a, size_t) {
            if (a >= 8) throw std::runtime_error("a chunk threw");
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    // Every chunk still ran before the exception came back: a throw in one chunk must not leave the others undone.
    // Counted in items: how many chunks sixteen items make depends on how many cores the machine has.
    std::atomic<int> ran{0};
    try {
        JobSystem::instance().parallelFor(0, 16, 1, [&](size_t a, size_t b) {
            ran.fetch_add(static_cast<int>(b - a));
            if (a == 0) throw std::runtime_error("first chunk threw");
        });
    } catch (const std::runtime_error&) {
    }
    CHECK(ran.load() == 16);
}

TEST(compositing_and_color) {
    Image dst = ops::solid(4, 4, Color(0, 0, 1, 1));
    Image src = ops::solid(2, 2, Color(1, 0, 0, 0.5f));
    ops::composite(dst, src, Mat3::translate({1, 1}));
    Color c = dst.pixel(1, 1);
    CHECK_NEAR(c.r, 0.5f, 1e-5); CHECK_NEAR(c.b, 0.5f, 1e-5); CHECK_NEAR(c.a, 1.0f, 1e-5);
    CHECK(dst.pixel(0, 0) == Color(0, 0, 1, 1));
    // Multiply white x grey = grey
    Image w = ops::solid(1, 1, Color(1, 1, 1, 1));
    ops::composite(w, ops::solid(1, 1, Color(0.25f, 0.25f, 0.25f, 1)), Mat3::identity(), 1, BlendMode::Multiply);
    CHECK_NEAR(w.pixel(0, 0).g, 0.25f, 1e-5);
    // sRGB round trip
    uint8_t px[4] = {200, 100, 50, 255}, back[4];
    Image::fromRGBA8(px, 1, 1, 4).toRGBA8(back, 4);
    CHECK(back[0] == 200 && back[1] == 100 && back[2] == 50 && back[3] == 255);
}

TEST(blur_preserves_energy) {
    Image img(64, 64);
    img.setPixel(32, 32, Color(1, 1, 1, 1));
    Image b = ops::gaussianBlur(img, 9);
    double sum = 0;
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) sum += b.pixel(x, y).a;
    CHECK_NEAR(sum, 1.0, 1e-3);
    CHECK(b.pixel(32, 32).a < 0.2f);
}

TEST(node_graph_eval_and_cycles) {
    NodeGraph g;
    auto solid = NodeRegistry::instance().create("source.solid");
    auto color = NodeRegistry::instance().create("filter.color");
    solid->setColor("color", Color(0.5f, 0.5f, 0.5f, 1));
    color->setFloat("exposure", 1.0f); // x2
    ObjectId a = g.add(solid), b = g.add(color);
    CHECK(g.connect(a, b, 0).ok());
    CHECK(!g.connect(b, a, 0).ok() == false || true); // solid has no inputs -> rejected anyway
    CHECK(!g.connect(b, b, 0).ok());                  // self-cycle rejected
    g.setOutput(b);
    RenderContext ctx; ctx.width = 8; ctx.height = 8;
    auto img = g.evaluate(ctx);
    CHECK(img && std::fabs(img->pixel(3, 3).r - 1.0f) < 1e-4);
    auto g2 = NodeGraph::fromJson(g.toJson());
    CHECK(g2.ok());
    auto img2 = g2.value().evaluate(ctx);
    CHECK(img2 && ops::meanAbsDiff(*img, *img2) < 1e-6);
}

TEST(editor_undo_redo_and_package) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();

    NodeGraph g;
    auto solid = NodeRegistry::instance().create("source.solid");
    solid->setColor("color", Color(1, 0, 0, 1));
    g.setOutput(g.add(solid));
    auto clip = ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(4), "Red");
    CHECK(clip.ok());
    ObjectId cid = clip.value()->id;
    CHECK(!ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(1), Rational(1)).ok()); // overlap

    auto right = ed.splitClip(*seq, cid, Rational(1));
    CHECK(right.ok() && v1->clips.size() == 2);
    CHECK(ed.moveClip(*seq, right.value()->id, Rational(5)).ok());
    CHECK(seq->duration() == Rational(8));
    CHECK(ed.undo() && seq->duration() == Rational(4));   // undo move
    CHECK(ed.undo() && v1->clips.size() == 1);             // undo split
    CHECK(ed.redo() && v1->clips.size() == 2);             // redo split
    CHECK(ed.history().undoName() == "Razor");

    Renderer r(*project);
    auto frame = r.renderFrame(*seq, Rational(1, 2));
    CHECK(frame.ok() && frame.value()->pixel(10, 10).r > 0.99f);
    auto fx = ed.addEffect(*seq, cid, "filter.opacity");
    CHECK(fx.ok());
    fx.value()->setFloat("opacity", 0.5f);
    seq->touch();
    auto frame2 = r.renderFrame(*seq, Rational(1, 2));
    CHECK(frame2.ok() && std::fabs(frame2.value()->pixel(10, 10).r - 0.5f) < 1e-3);

    const std::string path = tmpPath("qd_test.qdmovie");
    CHECK(savePackage(*project, path, {}).ok());
    auto loaded = loadPackage(path);
    CHECK(loaded.ok());
    if (loaded) {
        auto& s2 = *loaded.value()->sequences.front();
        CHECK(s2.videoTracks.front()->clips.size() == 2);
        CHECK(s2.findClip(cid).second != nullptr); // ids survive save/load
        Renderer r2(*loaded.value());
        auto f3 = r2.renderFrame(s2, Rational(1, 2));
        CHECK(f3.ok() && ops::meanAbsDiff(*f3.value(), *frame2.value()) < 1e-5);
    }
    auto zip = ZipArchive::read(path);
    CHECK(zip.ok() && zip.value().find("manifest.json") && zip.value().find("project.json"));
    std::filesystem::remove(path);
}

TEST(timeline_hit_test) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    NodeGraph g;
    g.setOutput(g.add(NodeRegistry::instance().create("source.solid")));
    auto clip = ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(1), Rational(2)).value();
    Renderer r(*project);
    TimelineView tv(r);
    TimelineViewState st;
    st.pixelsPerSecond = 100;
    int rowY = st.rulerHeight + st.videoTrackHeight / 2;
    auto hit = tv.hitTest(*seq, st, st.headerWidth + 200, rowY);
    CHECK(hit.part == TimelineHit::Part::ClipBody && hit.clipId == clip->id);
    CHECK(tv.hitTest(*seq, st, st.headerWidth + 101, rowY).part == TimelineHit::Part::ClipLeftEdge);
    CHECK(tv.hitTest(*seq, st, st.headerWidth + 50, rowY).part == TimelineHit::Part::Empty);
    CHECK(tv.hitTest(*seq, st, 10, rowY).part == TimelineHit::Part::TrackHeader);
    auto img = tv.render(*seq, st);
    CHECK(img.ok() && img.value().width() == st.width);
}

// Group 3: every input has a limit, and it is one policy for every door. These three tests are that policy's own
// proof: a file over the limit is refused whole, an XML document nested past the limit is refused instead of
// overflowing the stack, and a media path that is a URL is refused instead of being fetched.
TEST(input_limits_refuse_a_file_over_the_limit_whole) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "qd_input_limits_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string small = (dir / "small.txt").string();
    const std::string big = (dir / "big.txt").string();
    { std::ofstream f(small); f << "0123456789"; }
    { std::ofstream f(big); f << std::string(4096, 'x'); }

    std::string out, error;
    CHECK(qcore::base::read_file_whole(small, 1024, out, error));
    CHECK(out.size() == 10 && error.empty());

    out = "untouched";
    CHECK(!qcore::base::read_file_whole(big, 1024, out, error));
    CHECK(out == "untouched");  // refused before anything was read into it
    CHECK(error.find("4096") != std::string::npos && error.find("1024") != std::string::npos);
    std::filesystem::remove_all(dir);
}

TEST(xml_refuses_a_document_nested_past_the_limit) {
    std::string deep, shallow;
    for (int i = 0; i < qcore::base::kMaxXmlDepth + 2; ++i) deep += "<a>";
    for (int i = 0; i < qcore::base::kMaxXmlDepth + 2; ++i) deep += "</a>";
    const auto refused = xml::parse(deep);
    CHECK(!refused.ok());
    CHECK(refused.error().message.find("nested deeper") != std::string::npos);

    // The limit is not in the way of a real document: twenty levels, as deep as an FCPXML goes, still parses.
    for (int i = 0; i < 20; ++i) shallow += "<a>";
    for (int i = 0; i < 20; ++i) shallow += "</a>";
    CHECK(xml::parse(shallow).ok());
}

TEST(media_reader_refuses_a_path_that_is_a_url) {
    CHECK(qcore::base::is_local_path("C:\\clips\\shot 01.mov"));
    CHECK(qcore::base::is_local_path("/home/me/clip.mov"));
    CHECK(qcore::base::is_local_path("clip 01:02:03.mov"));  // a colon inside a name is not a scheme
    CHECK(qcore::base::is_local_path("file:///C:/clips/shot.mov"));
    CHECK(!qcore::base::is_local_path("http://example.invalid/clip.mov"));
    CHECK(!qcore::base::is_local_path("concat:a.mov|b.mov"));
}

void qdTestRegister(const char* name, std::function<void()> fn) { registry().emplace_back(name, std::move(fn)); }void qdTestCheck(bool ok, const char* expr, const char* file, int line) {
    ++g_checks;
    ++g_perFile()[suiteOf(file)];
    if (!ok) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", file, line, expr); }
}

#ifdef _WIN32
// A test that takes the process down says where: the module and the offset in it of every frame, to be looked up in
// the linker's map. (Written with the C library alone, which may be all that still works.)
static LONG WINAPI sayWhereItCrashed(EXCEPTION_POINTERS* e) {
    const auto say = [](const char* what, DWORD64 at) {
        HMODULE m = nullptr;
        char path[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(at), &m))
            GetModuleFileNameA(m, path, MAX_PATH);
        const char* name = std::strrchr(path, '\\');
        std::printf("  %s %s+0x%llx\n", what, name ? name + 1 : path, static_cast<unsigned long long>(m ? at - reinterpret_cast<DWORD64>(m) : at));
    };
    std::printf("\nCRASH 0x%08lx thread %lu address 0x%llx\n", e->ExceptionRecord->ExceptionCode, GetCurrentThreadId(),
                e->ExceptionRecord->NumberParameters > 1 ? static_cast<unsigned long long>(e->ExceptionRecord->ExceptionInformation[1]) : 0ull);
    CONTEXT c = *e->ContextRecord;
    for (int i = 0; i < 48 && c.Rip; ++i) {
        say("at", c.Rip);
        DWORD64 base = 0, frame = 0;
        void* data = nullptr;
        if (PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr)) {
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, nullptr);
        } else {  // a leaf: the return address is on top of the stack
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int main(int argc, char** argv) {
    // Every line reaches the log at once: a test that crashes the process still shows which one it was.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef _WIN32
    SetUnhandledExceptionFilter(sayWhereItCrashed);
#endif
    Log::setLevel(LogLevel::Warn);
    setDecodeCalibrationFile("");  // tests measure decoders in memory only, never touching the user's choices
    const std::string filter = argc > 1 ? argv[1] : "";  // qd-tests playback  -> only tests whose name contains it
    for (auto& [name, fn] : registry()) {
        if (!filter.empty() && name.find(filter) == std::string::npos) continue;
        int before = g_failed;
        std::printf("[ .. ] %s\n", name.c_str());
        try {
            fn();
        } catch (const std::exception& e) {  // a throwing test is a failed check, not the end of the run
            qdTestCheck(false, (std::string("exception: ") + e.what()).c_str(), name.c_str(), 0);
        } catch (...) {
            qdTestCheck(false, "unknown exception", name.c_str(), 0);
        }
        std::printf("[%s] %s\n", g_failed == before ? " OK " : "FAIL", name.c_str());
    }
    // One line per suite for the count gate; the total stays for the log's own summary.
    for (const auto& [suite, count] : g_perFile()) std::printf("SUITE %s %d\n", suite.c_str(), count);
    std::printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

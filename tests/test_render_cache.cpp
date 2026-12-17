// Disk render cache: frame codec, content signatures, render bar, render previews, playback from the cache.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <shared_mutex>

#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/media/FrameCodec.h"
#include "qd/perf/Profile.h"
#include "qd/render/RenderCache.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define CTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define CCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path tmp(const std::string& sub) {
    auto d = fs::temp_directory_path() / "qd_render_cache" / sub;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

// Smooth gradients plus fine detail: what a real frame looks like to a codec.
Image testFrame(int w, int h, bool alpha) {
    Image img = Image::uninitialized(w, h);
    for (int y = 0; y < h; ++y) {
        float* d = img.row(y);
        for (int x = 0; x < w; ++x, d += 4) {
            const float a = alpha ? 0.25f + 0.75f * float(x) / float(w) : 1.0f;
            const float r = srgbToLinear(float(x) / float(w - 1));
            const float g = srgbToLinear(float(y) / float(h - 1));
            const float b = srgbToLinear(0.5f + 0.4f * std::sin(float(x * 7 + y * 3) * 0.05f));
            d[0] = r * a;
            d[1] = g * a;
            d[2] = b * a;
            d[3] = a;
        }
    }
    return img;
}

std::shared_ptr<NodeGraph> gradient(Color c) {
    NodeGraph g;
    auto s = NodeRegistry::instance().create("source.gradient");
    s->setColor("from", c);
    g.setOutput(g.add(s));
    return std::make_shared<NodeGraph>(g);
}

struct Setup {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    TrackPtr v1, v2;
    ClipPtr a, b;
    Setup() {
        seq = project->addSequence("S", 160, 90, FrameRate{Rational(25)});
        v1 = ed.addTrack(*seq, TrackType::Video).value();
        v2 = ed.addTrack(*seq, TrackType::Video).value();
        a = ed.addGeneratorClip(*seq, v1->id, gradient(Color(1, 0, 0, 1)), Rational(0), Rational(2)).value();
        b = ed.addGeneratorClip(*seq, v1->id, gradient(Color(0, 0, 1, 1)), Rational(3), Rational(1)).value();
        MUST(ed.addEffect(*seq, a->id, "filter.blur"));
    }
};

} // namespace

CTEST(render_cache_frame_codec_round_trip) {
    if (!framecodec::available()) { std::printf("  (no ProRes - skipped)\n"); return; }
    for (bool alpha : {false, true}) {
        const Image src = testFrame(320, 180, alpha);
        auto bytes = framecodec::encode(src);
        CCHECK(bytes.ok());
        if (!bytes) { std::printf("  encode: %s\n", bytes.error().message.c_str()); continue; }
        const size_t raw = src.pixelCount() * 16;
        CCHECK(bytes.value().size() * (alpha ? 4 : 8) < raw);  // far smaller than the float frame
        auto back = framecodec::decode(bytes.value());
        CCHECK(back.ok() && back.value().width() == 320 && back.value().height() == 180);
        if (!back) continue;
        const float d = ops::meanAbsDiff(src, back.value());
        float worstAlpha = 0;
        for (size_t i = 0; i < src.pixelCount(); ++i)
            worstAlpha = std::max(worstAlpha, std::abs(src.data()[i * 4 + 3] - back.value().data()[i * 4 + 3]));
        std::printf("  %s: %zu bytes (float %zu), mean diff %.5f, alpha max diff %.5f\n", alpha ? "with alpha" : "opaque",
                    bytes.value().size(), raw, d, worstAlpha);
        CCHECK(d < 3e-3f);
        CCHECK(worstAlpha < 2e-3f);
    }
    // Overs from grading (exposure up): stored as the monitor shows them, clipped to 1.
    Image over = testFrame(64, 36, false), clipped = over;
    for (size_t i = 0; i < over.pixelCount(); ++i)
        for (int c = 0; c < 3; ++c) {
            over.data()[i * 4 + c] *= 1.8f;
            clipped.data()[i * 4 + c] = std::min(1.0f, over.data()[i * 4 + c]);
        }
    auto ob = framecodec::encode(over);
    CCHECK(ob.ok());
    if (ob) {
        auto oi = framecodec::decode(ob.value());
        CCHECK(oi.ok() && ops::meanAbsDiff(oi.value(), clipped) < 3e-3f);
    }
    Image bad = over;
    bad.data()[5] = std::nanf("");
    CCHECK(!framecodec::storable(bad) && !framecodec::encode(bad).ok());
    CCHECK(!framecodec::decode(std::vector<uint8_t>{1, 2, 3}).ok());
}

CTEST(render_cache_signatures_follow_content_not_position) {
    Setup s;
    Renderer r(*s.project);
    std::shared_lock pl(s.project->lock);
    const uint64_t a10 = r.frameSignature(*s.seq, 10), b80 = r.frameSignature(*s.seq, 80);
    CCHECK(a10 != 0 && b80 != 0 && a10 != b80);
    CCHECK(r.frameSignature(*s.seq, 10) == a10);           // stable
    CCHECK(r.frameSignature(*s.seq, 11) != a10);           // another moment of the clip
    pl.unlock();

    // Moving a clip keeps the signatures of its frames (Premiere keeps those renders).
    CCHECK(s.ed.moveClip(*s.seq, s.a->id, Rational(1, 5)).ok());   // +5 frames
    pl.lock();
    CCHECK(r.frameSignature(*s.seq, 15) == a10);
    CCHECK(r.frameSignature(*s.seq, 80) == b80);
    pl.unlock();
    // Renaming changes nothing; trimming the end keeps the rest of the clip.
    CCHECK(s.ed.modifyClip(*s.seq, s.a->id, "rename", [](Clip& c) { c.name = "Hero"; }).ok());
    CCHECK(s.ed.trimClip(*s.seq, s.a->id, s.a->start, Rational(3, 2)).ok());
    pl.lock();
    CCHECK(r.frameSignature(*s.seq, 15) == a10);
    pl.unlock();
    // An effect parameter changes this clip's frames only.
    CCHECK(s.ed.modifyClip(*s.seq, s.a->id, "blur", [](Clip& c) { c.effects[0]->setFloat("radius", 9.0f); }).ok());
    pl.lock();
    CCHECK(r.frameSignature(*s.seq, 15) != a10);
    CCHECK(r.frameSignature(*s.seq, 80) == b80);
    pl.unlock();
    // A layer on top, or the track switched off, change what the frame shows.
    const uint64_t before = [&] { std::shared_lock l(s.project->lock); return r.frameSignature(*s.seq, 80); }();
    auto top = s.ed.addGeneratorClip(*s.seq, s.v2->id, gradient(Color(0, 1, 0, 1)), Rational(3), Rational(1));
    CCHECK(top.ok());
    pl.lock();
    const uint64_t withTop = r.frameSignature(*s.seq, 80);
    CCHECK(withTop != before);
    pl.unlock();
    CCHECK(s.ed.modifyClip(*s.seq, top.value()->id, "off", [](Clip& c) { c.enabled = false; }).ok());
    pl.lock();
    CCHECK(r.frameSignature(*s.seq, 80) == before);
    pl.unlock();
    // The sequence's frame size is part of it.
    s.seq->width = 320;
    s.seq->touch();
    pl.lock();
    CCHECK(r.frameSignature(*s.seq, 80) != before);
}

CTEST(render_cache_bar_previews_and_playback) {
    if (!framecodec::available()) { std::printf("  (no ProRes - skipped)\n"); return; }
    Setup s;
    s.project->renderCache = std::make_shared<RenderCache>(tmp("bar").string());
    Renderer r(*s.project);
    auto bar = [&] {
        std::shared_lock pl(s.project->lock);
        return r.renderBar(*s.seq, Rational(0), Rational(4));
    };
    // Blurred clip (yellow or red: depends on the machine's class), a gap, a plain generator.
    const RenderState heavy = perf::currentProfile().tier == perf::Tier::Low ? RenderState::Red : RenderState::Yellow;
    auto b0 = bar();
    CCHECK(b0.size() == 3);
    if (b0.size() == 3) {
        CCHECK(b0[0].start == Rational(0) && b0[0].end == Rational(2) && b0[0].state == heavy);
        CCHECK(b0[1].state == RenderState::None && b0[1].end == Rational(3));
        CCHECK(b0[2].state == RenderState::Yellow && b0[2].end == Rational(4));
    }
    // Live render of one frame for comparison.
    Renderer live(*s.project);
    live.setUseDiskCache(false);
    ConstImagePtr liveFrame;
    {
        std::shared_lock pl(s.project->lock);
        liveFrame = live.renderFrame(*s.seq, Rational(10, 25)).value();
    }

    // Render In to Out over the first clip only.
    double lastProgress = 0;
    PreviewOptions po;
    po.onProgress = [&](double p) { lastProgress = p; };
    auto res = renderPreviews(*s.project, *s.seq, Rational(0), Rational(2), po);
    CCHECK(res.ok() && res.value().rendered == 50 && res.value().failed == 0 && lastProgress == 1.0);
    auto b1 = bar();
    CCHECK(!b1.empty() && b1[0].state == RenderState::Green && b1[0].end == Rational(2));
    CCHECK(b1.size() == 3 && b1[2].state == RenderState::Yellow);
    // Rendering again does nothing: those frames are green.
    auto again = renderPreviews(*s.project, *s.seq, Rational(0), Rational(2), po);
    CCHECK(again.ok() && again.value().rendered == 0);

    // Playback reads the stored frame (close to the live render), at any preview size.
    Renderer play(*s.project);
    {
        std::shared_lock pl(s.project->lock);
        auto f = play.renderFrame(*s.seq, Rational(10, 25));
        CCHECK(f.ok() && play.lastBackend() == "render cache");
        if (f) CCHECK(ops::meanAbsDiff(*f.value(), *liveFrame) < 3e-3f);
        auto half = play.renderFrame(*s.seq, Rational(11, 25), {0.5f, RenderBackend::Auto});
        CCHECK(half.ok() && half.value()->width() == 80 && play.lastBackend() == "render cache");
    }
    const auto st = s.project->renderCache->stats();
    CCHECK(st.frames == 50 && st.hits >= 2 && st.bytes > 0);

    // An edit sends only the edited clip back; moving it keeps it green.
    CCHECK(s.ed.moveClip(*s.seq, s.b->id, Rational(5, 2)).ok());
    CCHECK(s.ed.moveClip(*s.seq, s.a->id, Rational(1, 5)).ok());
    auto b2 = bar();
    CCHECK(!b2.empty() && b2[0].state == RenderState::None && b2[0].end == Rational(1, 5));
    CCHECK(b2.size() >= 2 && b2[1].state == RenderState::Green && b2[1].end == Rational(11, 5));
    CCHECK(s.ed.modifyClip(*s.seq, s.a->id, "blur", [](Clip& c) { c.effects[0]->setFloat("radius", 3.0f); }).ok());
    auto b3 = bar();
    CCHECK(b3.size() >= 2 && b3[1].state == heavy);
    CCHECK(s.ed.undo());
    auto b4 = bar();
    CCHECK(b4.size() >= 2 && b4[1].state == RenderState::Green);  // undo brings the renders back

    // Renders survive closing: a new cache on the same folder finds them.
    const std::string dir = s.project->renderCache->directory();
    s.project->renderCache = std::make_shared<RenderCache>(dir);
    CCHECK(s.project->renderCache->stats().frames == 50);
    auto b5 = bar();
    CCHECK(b5.size() >= 2 && b5[1].state == RenderState::Green);

    // A stored file removed behind our back: the frame renders live and the bar turns back.
    {
        std::shared_lock pl(s.project->lock);
        const uint64_t sig = play.frameSignature(*s.seq, 20);
        for (auto& e : fs::recursive_directory_iterator(dir)) {
            char name[24];
            std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(sig));
            if (e.path().stem() == name) { fs::remove(e.path()); break; }
        }
        Renderer fresh(*s.project);
        auto f = fresh.renderFrame(*s.seq, Rational(20, 25));
        CCHECK(f.ok() && fresh.lastBackend() != "render cache");
        CCHECK(!s.project->renderCache->contains(sig));
    }

    // Delete Render Files In to Out, then all of them.
    std::vector<uint64_t> sigs;
    {
        std::shared_lock pl(s.project->lock);
        sigs = play.frameSignatures(*s.seq, Rational(1, 5), Rational(6, 5));
    }
    CCHECK(sigs.size() == 25 && s.project->renderCache->erase(sigs) == 24);  // one already gone
    CCHECK(s.project->renderCache->stats().frames == 25);
    s.project->renderCache->clear();
    CCHECK(s.project->renderCache->stats().frames == 0 && s.project->renderCache->stats().bytes == 0);
}

CTEST(render_cache_limit_removes_oldest_and_measured_times_decide_red) {
    if (!framecodec::available()) { std::printf("  (no ProRes - skipped)\n"); return; }
    RenderCache cache(tmp("limit").string());
    const Image img = testFrame(160, 90, false);
    for (uint64_t s = 1; s <= 10; ++s) CCHECK(cache.store(s, img).ok());
    const uint64_t one = cache.stats().bytes / 10;
    CCHECK(cache.load(1).ok());           // 1 is now the most recently used
    cache.setLimit(one * 5);              // trims to 90%: 4 frames stay
    CCHECK(cache.stats().frames == 4 && cache.stats().bytes <= one * 5);
    CCHECK(cache.contains(1) && cache.contains(10) && cache.contains(9) && cache.contains(8));
    CCHECK(!cache.contains(2) && !cache.contains(7));
    CCHECK(!cache.store(0, img).ok());    // 0 = not cacheable

    // The bar's guess gives way to what this machine measured: a frame rendered here faster than real time
    // stays yellow however heavy it looks.
    Setup s;
    for (int i = 0; i < 8; ++i) MUST(s.ed.addEffect(*s.seq, s.a->id, "filter.blur"));
    s.project->renderCache = std::make_shared<RenderCache>(tmp("measured").string());
    // One frame per second: a 160x90 frame is far inside that budget on any machine, even under sanitizers.
    s.seq->frameRate = FrameRate{Rational(1)};
    s.seq->touch();
    Renderer r(*s.project);
    std::shared_lock pl(s.project->lock);
    CCHECK(r.frameState(*s.seq, 1) == RenderState::Red);  // 9 heavy effects: a guess
    CCHECK(r.renderFrame(*s.seq, Rational(1)).ok());       // measured here
    CCHECK(r.frameState(*s.seq, 1) == RenderState::Yellow);
    CCHECK(r.frameState(*s.seq, 0) == RenderState::Red);   // not measured yet
}

// Smart rendering: untouched frames of ProRes / DNxHR sources are copied into a matching export.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/image/ImageOps.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    auto d = fs::temp_directory_path() / "qd_smart_render";
    fs::create_directories(d);
    return d;
}

// A moving pattern, so every frame differs.
std::string source(const std::string& name, const std::string& codec, const std::string& profile, int frames = 30) {
    const std::string path = (dir() / name).string();
    fs::remove(path);
    EncodeSettings es;
    es.width = 320;
    es.height = 176;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = codec;
    es.profile = profile;
    es.hardware = HardwareMode::Off;
    es.withAudio = true;
    es.audioFormat = AudioFormat{48000, 2};
    auto wr = createMediaWriter(path, es);
    if (!wr) { std::printf("  source %s: %s\n", name.c_str(), wr.error().message.c_str()); return {}; }
    for (int i = 0; i < frames; ++i) {
        Image img = ops::solid(320, 176, Color(0.15f, 0.2f, 0.25f, 1));
        ops::drawRect(img, {float(i * 9 % 300), 40}, {20, 60}, Color(0.9f, 0.7f, 0.2f, 1));
        if (!wr.value()->writeVideo(img)) return {};
        if (!wr.value()->writeAudio(AudioBuffer(1920, 2))) return {};
    }
    if (!wr.value()->finish()) return {};
    return path;
}

struct Timeline {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    ClipPtr plain, graded;
    explicit Timeline(const std::string& src) {
        seq = project->addSequence("S", 320, 176, FrameRate{Rational(25)});
        auto v = ed.addTrack(*seq, TrackType::Video).value();
        auto a = ed.addTrack(*seq, TrackType::Audio).value();
        (void)a;
        // 0..20 frames untouched, then 10 frames of the same source with an effect.
        plain = ed.addMediaClip(*seq, v->id, src, Rational(0), Rational(0), Rational(20, 25)).value();
        graded = ed.addMediaClip(*seq, v->id, src, Rational(20, 25), Rational(20, 25), Rational(10, 25)).value();
        MUST(ed.addEffect(*seq, graded->id, "filter.blur"));
    }
};

int64_t exportWith(Timeline& tl, const std::string& out, const std::string& codec, const std::string& profile, bool smart = true) {
    Renderer r(*tl.project);
    Renderer::ExportOptions eo;
    eo.encode.videoCodec = codec;
    eo.encode.profile = profile;
    eo.encode.hardware = HardwareMode::Off;
    eo.smartRender = smart;
    auto res = r.exportSequence(*tl.seq, out, eo);
    if (!res) { std::printf("  export: %s\n", res.error().message.c_str()); return -1; }
    SCHECK(r.lastExportStats().frames == 30);
    return r.lastExportStats().copied;
}

// Every frame of the file decodes, and there are `frames` of them.
bool decodesWhole(const std::string& path, int frames) {
    auto rd = openMediaReader(path);
    if (!rd) return false;
    for (int i = 0; i < frames; ++i)
        if (!rd.value()->videoFrame(Rational(i, 25))) return false;
    return std::abs(rd.value()->info().duration.toDouble() - frames / 25.0) < 0.05;
}

} // namespace

STEST(smart_render_copies_untouched_prores_frames) {
    if (!mediaBackendAvailable()) return;
    const std::string src = source("hq.mov", "prores_ks", "hq");
    SCHECK(!src.empty());
    if (src.empty()) return;
    Timeline tl(src);
    const std::string out = (dir() / "out_hq.mov").string();
    const int64_t copied = exportWith(tl, out, "prores_ks", "hq");
    SCHECK(copied == 20);  // the untouched clip; the blurred one is rendered
    SCHECK(decodesWhole(out, 30));

    // The copied frames are the source's bytes, and decode to the source's pictures.
    auto a = openMediaReader(src), b = openMediaReader(out);
    SCHECK(a.ok() && b.ok());
    if (a && b) {
        for (int f : {0, 7, 19}) {
            auto pa = a.value()->compressedVideo(Rational(f, 25)), pb = b.value()->compressedVideo(Rational(f, 25));
            SCHECK(pa.ok() && pb.ok() && pa.value().data == pb.value().data);
            auto ia = a.value()->videoFrame(Rational(f, 25)), ib = b.value()->videoFrame(Rational(f, 25));
            SCHECK(ia.ok() && ib.ok() && ops::meanAbsDiff(*ia.value(), *ib.value()) == 0.0f);
        }
        // The rendered part is really the blurred picture, not a copy.
        auto pa = a.value()->compressedVideo(Rational(25, 25)), pb = b.value()->compressedVideo(Rational(25, 25));
        SCHECK(pa.ok() && pb.ok() && pa.value().data != pb.value().data);
    }
    // Same picture as a full render (copy vs render: only the encode differs).
    const std::string full = (dir() / "out_hq_full.mov").string();
    SCHECK(exportWith(tl, full, "prores_ks", "hq", false) == 0);
    auto c = openMediaReader(full);
    if (b && c) {
        auto x = b.value()->videoFrame(Rational(10, 25)), y = c.value()->videoFrame(Rational(10, 25));
        SCHECK(x.ok() && y.ok() && ops::meanAbsDiff(*x.value(), *y.value()) < 0.01f);
    }
}

STEST(smart_render_only_when_everything_matches) {
    if (!mediaBackendAvailable()) return;
    const std::string src = source("hq2.mov", "prores_ks", "hq");
    if (src.empty()) return;
    {
        Timeline tl(src);
        SCHECK(exportWith(tl, (dir() / "lt.mov").string(), "prores_ks", "lt") == 0);       // other profile
        SCHECK(exportWith(tl, (dir() / "h264.mp4").string(), "mpeg4", "") == 0);           // long-GOP export
        SCHECK(decodesWhole((dir() / "lt.mov").string(), 30));
    }
    {
        // Motion, opacity or a second layer on top: rendered.
        Timeline tl(src);
        SCHECK(tl.ed.modifyClip(*tl.seq, tl.plain->id, "scale", [](Clip& c) { c.motion.scale.set(Vec2{0.5f, 0.5f}); }).ok());
        SCHECK(exportWith(tl, (dir() / "scaled.mov").string(), "prores_ks", "hq") == 0);
    }
    {
        Timeline tl(src);
        SCHECK(tl.ed.modifyClip(*tl.seq, tl.plain->id, "fade", [](Clip& c) { c.motion.opacity.set(0.5f); }).ok());
        SCHECK(exportWith(tl, (dir() / "faded.mov").string(), "prores_ks", "hq") == 0);
    }
    {
        Timeline tl(src);
        auto v2 = tl.ed.addTrack(*tl.seq, TrackType::Video).value();
        NodeGraph g;
        auto title = NodeRegistry::instance().create("source.gradient");
        g.setOutput(g.add(title));
        SCHECK(tl.ed.addGeneratorClip(*tl.seq, v2->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(10, 25)).ok());
        SCHECK(exportWith(tl, (dir() / "layered.mov").string(), "prores_ks", "hq") == 10);  // frames 10..19 only
        SCHECK(decodesWhole((dir() / "layered.mov").string(), 30));
    }
    {
        // A source in another size than the sequence: scaled to fit, so rendered.
        const std::string big = (dir() / "big.mov").string();
        Timeline tl(src);
        tl.seq->width = 640;
        tl.seq->height = 352;
        tl.seq->touch();
        Renderer r(*tl.project);
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = "prores_ks";
        eo.encode.profile = "hq";
        eo.encode.hardware = HardwareMode::Off;
        SCHECK(r.exportSequence(*tl.seq, big, eo).ok() && r.lastExportStats().copied == 0);
    }
}

STEST(smart_render_dnxhr_by_profile) {
    if (!mediaBackendAvailable()) return;
    const std::string src = source("hq.mxf.mov", "dnxhd", "dnxhr_hq");
    SCHECK(!src.empty());
    if (src.empty()) return;
    auto rd = openMediaReader(src);
    SCHECK(rd.ok());
    if (rd) {
        auto fmt = rd.value()->compressedFormat();
        SCHECK(fmt.ok() && fmt.value().codec == "dnxhd" && fmt.value().dnxCid != 0 && fmt.value().intraOnly);
    }
    Timeline tl(src);
    SCHECK(exportWith(tl, (dir() / "dnx_hq.mov").string(), "dnxhd", "dnxhr_hq") == 20);
    SCHECK(decodesWhole((dir() / "dnx_hq.mov").string(), 30));
    SCHECK(exportWith(tl, (dir() / "dnx_sq.mov").string(), "dnxhd", "dnxhr_sq") == 0);  // another profile id
}

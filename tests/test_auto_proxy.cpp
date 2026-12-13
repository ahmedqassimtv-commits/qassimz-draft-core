// Automatic proxies: policy, background service, reuse, cancellation, and export reading originals.
#include <chrono>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <functional>
#include <thread>

#include "qd/image/ImageOps.h"
#include "qd/perf/Profile.h"
#include "qd/project/AutoProxy.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define XTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define XCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    auto d = fs::temp_directory_path() / "qd_auto_proxy";
    fs::create_directories(d);
    return d;
}

// Fine diagonal stripes: a 240p proxy visibly loses them, so original and proxy frames differ.
std::string clip(const std::string& name, int w, int h, int frames) {
    const std::string path = (dir() / name).string();
    if (fs::exists(path)) return path;
    EncodeSettings es;
    es.width = w;
    es.height = h;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = "mpeg4";
    es.hardware = HardwareMode::Off;
    es.crf = 4;
    es.withAudio = true;
    es.audioFormat = AudioFormat{48000, 2};
    auto wr = createMediaWriter(path, es);
    if (!wr) return {};
    for (int i = 0; i < frames; ++i) {
        Image img = ops::solid(w, h, Color(0.1f, 0.1f, 0.1f, 1));
        for (int x = (i * 3) % 8; x < w; x += 8) ops::drawRect(img, {float(x), 0}, {2, float(h)}, Color(0.9f, 0.8f, 0.2f, 1));
        if (!wr.value()->writeVideo(img)) return {};
        AudioBuffer a(1920, 2);
        if (!wr.value()->writeAudio(a)) return {};
    }
    if (!wr.value()->finish()) return {};
    return path;
}

ProxyPolicy policy(const std::string& sub) {
    ProxyPolicy p;
    p.enabled = true;
    p.aboveHeight = 480;
    p.proxyHeight = 240;
    p.directory = (dir() / sub).string();
    fs::remove_all(p.directory);
    return p;
}

} // namespace

XTEST(auto_proxy_policy) {
    MediaInfo uhd;
    uhd.hasVideo = true;
    uhd.width = 3840;
    uhd.height = 2160;
    ProxyPolicy p;
    p.enabled = true;
    p.aboveHeight = 1440;
    p.proxyHeight = 720;
    XCHECK(needsProxy(uhd, p));
    MediaInfo hd = uhd;
    hd.width = 1920;
    hd.height = 1080;
    XCHECK(!needsProxy(hd, p));
    MediaInfo still = uhd;
    still.isStill = true;
    XCHECK(!needsProxy(still, p));
    MediaInfo audio;
    XCHECK(!needsProxy(audio, p));
    p.enabled = false;
    XCHECK(!needsProxy(uhd, p));
    // From the performance profile: a mid machine proxies above 1440p, a workstation never.
    perf::Machine mid;
    mid.physicalCores = 6;
    mid.ramBytes = 16ull << 30;
    mid.hasGpu = mid.gpuDiscrete = true;
    mid.gpuMemoryBytes = 8ull << 30;
    const auto pm = proxyPolicyFrom(perf::profileFor(mid), "x");
    XCHECK(pm.enabled && pm.aboveHeight == 1440 && pm.proxyHeight == 720 && pm.directory == "x");
    perf::Machine ws = mid;
    ws.physicalCores = 16;
    ws.ramBytes = 64ull << 30;
    ws.gpuMemoryBytes = 16ull << 30;
    XCHECK(!proxyPolicyFrom(perf::profileFor(ws), "x").enabled);
}

XTEST(auto_proxy_service_makes_reuses_and_export_reads_originals) {
    if (!mediaBackendAvailable()) return;
    const std::string src = clip("big.avi", 854, 480 + 64, 30);  // taller than the 480 threshold
    const std::string small = clip("small.avi", 320, 240, 10);   // below it: no proxy
    XCHECK(!src.empty() && !small.empty());
    if (src.empty() || small.empty()) return;

    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 854, 544, FrameRate{Rational(25)});
    auto v = ed.addTrack(*seq, TrackType::Video);
    auto v2 = ed.addTrack(*seq, TrackType::Video);
    XCHECK(ed.addMediaClip(*seq, v.value()->id, src, Rational(0)).ok());
    XCHECK(ed.addMediaClip(*seq, v2.value()->id, small, Rational(0)).ok());

    const auto pol = policy("proxies");
    std::string proxyPath;
    {
        ProxyService svc(project, pol);
        XCHECK(svc.scan() == 1);         // only the big clip
        XCHECK(svc.scan() == 0);         // already known
        XCHECK(svc.waitIdle(60000));
        auto jobs = svc.jobs();
        XCHECK(jobs.size() == 1 && jobs[0].state == ProxyService::Job::State::Done && jobs[0].progress == 1.0);
        proxyPath = jobs.empty() ? "" : jobs[0].proxy;
    }
    XCHECK(!proxyPath.empty() && fs::exists(proxyPath));
    XCHECK(project->media.proxyFor(src) == proxyPath && project->media.useProxies());
    XCHECK(!fs::exists(fs::path(pol.directory) / "big_proxy.part.mp4"));
    auto pr = openMediaReader(proxyPath);
    XCHECK(pr.ok() && pr.value()->info().height == 240);

    // Playback renders from the proxy, at the sequence (authoring) size.
    Renderer r(*project);
    auto withProxy = r.renderFrame(*seq, Rational(10, 25), {1.0f, RenderBackend::Cpu});
    XCHECK(withProxy.ok() && withProxy.value()->width() == 854 && withProxy.value()->height() == 544);
    project->media.setUseProxies(false);
    Renderer ro(*project);
    auto original = ro.renderFrame(*seq, Rational(10, 25), {1.0f, RenderBackend::Cpu});
    project->media.setUseProxies(true);
    XCHECK(original.ok() && withProxy.ok() && ops::meanAbsDiff(*original.value(), *withProxy.value()) > 0.01f);

    // Export reads the originals even with proxies on, and leaves the toggle as it was: the file is the same
    // as an export made with proxies off (deterministic software encoder).
    auto exportTo = [&](const std::string& name) {
        const std::string out = (dir() / name).string();
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = "mpeg4";
        eo.encode.hardware = HardwareMode::Off;
        eo.rangeEnd = Rational(20, 25);
        Renderer er(*project);
        return er.exportSequence(*seq, out, eo) ? out : std::string();
    };
    const std::string withProxiesOn = exportTo("export_on.avi");
    XCHECK(project->media.useProxies());
    project->media.setUseProxies(false);
    const std::string withProxiesOff = exportTo("export_off.avi");
    project->media.setUseProxies(true);
    XCHECK(r.exportSequence(*seq, (dir() / "export_r.avi").string(), [] {
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = "mpeg4";
        eo.encode.hardware = HardwareMode::Off;
        eo.rangeEnd = Rational(20, 25);
        return eo;
    }()).ok());  // a renderer that already played proxies exports originals too
    auto a = openMediaReader(withProxiesOn), b = openMediaReader(withProxiesOff),
         c = openMediaReader((dir() / "export_r.avi").string());
    XCHECK(a.ok() && b.ok() && c.ok());
    if (a.ok() && b.ok() && c.ok()) {
        bool same = true;
        for (int f : {0, 5, 10, 19}) {
            auto x = a.value()->videoFrame(Rational(f, 25)), y = b.value()->videoFrame(Rational(f, 25)),
                 z = c.value()->videoFrame(Rational(f, 25));
            same = same && x.ok() && y.ok() && z.ok() && ops::meanAbsDiff(*x.value(), *y.value()) == 0.0f &&
                   ops::meanAbsDiff(*z.value(), *y.value()) == 0.0f;
        }
        XCHECK(same);
    }
    // After the export the renderer serves proxy frames again (not the originals it cached for the file).
    auto again = r.renderFrame(*seq, Rational(10, 25), {1.0f, RenderBackend::Cpu});
    XCHECK(again.ok() && withProxy.ok() && ops::meanAbsDiff(*again.value(), *withProxy.value()) < 1e-6f);

    // A new session finds the proxy on disk and reuses it without encoding again.
    const auto mtime = fs::last_write_time(proxyPath);
    auto project2 = std::make_shared<Project>();
    Editor ed2(project2);
    auto seq2 = project2->addSequence("S", 854, 544, FrameRate{Rational(25)});
    auto t2 = ed2.addTrack(*seq2, TrackType::Video);
    XCHECK(ed2.addMediaClip(*seq2, t2.value()->id, src, Rational(0)).ok());
    ProxyPolicy keep = pol;
    {
        ProxyService svc(project2, keep);
        XCHECK(svc.scan() == 1);
        XCHECK(svc.waitIdle(10000));
        auto jobs = svc.jobs();
        XCHECK(jobs.size() == 1 && jobs[0].state == ProxyService::Job::State::Done && jobs[0].proxy == proxyPath);
    }
    XCHECK(fs::last_write_time(proxyPath) == mtime);
}

XTEST(auto_proxy_cancel_leaves_no_file) {
    if (!mediaBackendAvailable()) return;
    const std::string src = clip("long.avi", 854, 544, 250);
    XCHECK(!src.empty());
    if (src.empty()) return;
    auto project = std::make_shared<Project>();
    const auto pol = policy("cancelled");
    {
        ProxyService svc(project, pol);
        XCHECK(svc.request(src));
        XCHECK(!svc.request(src));  // already queued
        for (int i = 0; i < 400; ++i) {
            auto jobs = svc.jobs();
            if (!jobs.empty() && jobs[0].state == ProxyService::Job::State::Working && jobs[0].progress > 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }  // destroyed mid-job
    XCHECK(!fs::exists(proxyPathFor(src, pol.directory)));
    XCHECK(!fs::exists(fs::path(pol.directory) / "long_proxy.part.mp4"));
    XCHECK(project->media.proxyFor(src).empty() && !project->media.useProxies());
}

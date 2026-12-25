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
#include "qassimz/draft.h"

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
        XCHECK(svc.waitIdle(240000));  // a bound, not a speed: ThreadSanitizer alone takes most of a minute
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
    for (const auto& e : fs::directory_iterator(pol.directory))
        XCHECK(e.path().filename().string().rfind("long_", 0) != 0);  // no partial file left
    XCHECK(project->media.proxyFor(src).empty() && !project->media.useProxies());
}

XTEST(proxy_presets_and_paths) {
    const auto& ps = proxyPresets();
    // Every coding at every height, and no other: the count comes from the codings the engine accepts rather than a
    // number, so adding one (H.265) does not silently pass with a preset missing.
    int heightsPerCodec = 0;
    for (const auto& pr : ps)
        if (pr.format.codec == "h264") ++heightsPerCodec;
    XCHECK(heightsPerCodec == 3);
    XCHECK(int(ps.size()) == heightsPerCodec * 4);  // h264, hevc, prores, dnxhr
    for (const auto& pr : ps) XCHECK(validProxyCodec(pr.format.codec));
    const ProxyPreset* p = findProxyPreset("prores-720");
    XCHECK(p && p->format.codec == "prores" && p->format.height == 720 && p->name == "ProRes Proxy 720p");
    XCHECK(!findProxyPreset("nope"));
    XCHECK(validProxyCodec("dnxhr") && !validProxyCodec("libx264"));
    // Same file name in two folders: two proxies. Each format: its own file and container.
    const std::string a = proxyPathFor("/media/day1/A001.mov", "/px", {720, "h264"});
    const std::string b = proxyPathFor("/media/day2/A001.mov", "/px", {720, "h264"});
    XCHECK(a != b);
    XCHECK(fs::path(a).extension() == ".mp4" && fs::path(proxyPathFor("/m/A.mov", "/px", {540, "dnxhr"})).extension() == ".mov");
    XCHECK(proxyPathFor("/m/A.mov", "/px", {540, "h264"}) != proxyPathFor("/m/A.mov", "/px", {720, "h264"}));
    XCHECK(a.find("A001_") != std::string::npos && a.find("_proxy_720p") != std::string::npos);
    // ProRes and DNxHR at the same size are both .mov: the codec keeps them apart.
    XCHECK(proxyPathFor("/m/A.mov", "/px", {540, "prores"}) != proxyPathFor("/m/A.mov", "/px", {540, "dnxhr"}));
}

XTEST(proxy_intra_codecs_encode_and_match) {
    if (!mediaBackendAvailable()) return;
    const std::string src = clip("intra.avi", 854, 480, 12);
    XCHECK(!src.empty());
    if (src.empty()) return;
    const std::string out = (dir() / "intra_out").string();
    fs::remove_all(out);
    MediaPool pool;
    for (const char* codec : {"prores", "dnxhr", "h264"}) {
        auto r = createProxy(src, out, ProxyFormat{240, codec});
        XCHECK(r.ok());
        if (!r) { std::printf("  %s proxy: %s\n", codec, r.error().message.c_str()); continue; }
        auto rd = openMediaReader(r.value());
        XCHECK(rd.ok() && rd.value()->info().height == 240);
        if (rd && std::string(codec) != "h264")
            XCHECK(rd.value()->info().videoCodec == (std::string(codec) == "prores" ? "prores" : "dnxhd"));
        // A proxy made by Draft always passes the attach check.
        XCHECK(attachProxy(pool, src, r.value()).ok());
        XCHECK(pool.proxyFor(src) == r.value());
    }
}

XTEST(proxy_attach_rejects_files_that_do_not_match) {
    MediaInfo o;
    o.hasVideo = true;
    o.width = 3840;
    o.height = 2160;
    o.frameRate = FrameRate{Rational(25)};
    o.duration = Rational(10);
    o.hasAudio = true;
    MediaInfo px = o;
    px.width = 1280;
    px.height = 720;
    XCHECK(checkProxyMatches(o, px).ok());
    MediaInfo ntsc = o, ntsc2 = px;
    ntsc.frameRate = FrameRate{Rational(30000, 1001)};
    ntsc2.frameRate = FrameRate{Rational(2997, 100)};
    XCHECK(checkProxyMatches(ntsc, ntsc2).ok());           // same rate written two ways
    MediaInfo bad = px;
    bad.frameRate = FrameRate{Rational(30)};
    XCHECK(!checkProxyMatches(o, bad).ok());               // other frame rate
    bad = px;
    bad.duration = Rational(10) + Rational(2, 25);
    XCHECK(!checkProxyMatches(o, bad).ok());               // two frames longer
    bad.duration = Rational(10) + Rational(1, 50);
    XCHECK(checkProxyMatches(o, bad).ok());                // within a frame
    bad = px;
    bad.width = 960;
    XCHECK(!checkProxyMatches(o, bad).ok());               // 4:3 for a 16:9 original
    bad = px;
    bad.hasAudio = false;
    XCHECK(!checkProxyMatches(o, bad).ok());               // lost the audio
    MediaPool pool;
    XCHECK(!attachProxy(pool, "/nope/a.mov", "/nope/b.mov").ok());
    XCHECK(pool.proxyFor("/nope/a.mov").empty());
}

XTEST(proxy_manual_requests_format_and_cancel) {
    if (!mediaBackendAvailable()) return;
    const std::string small = clip("small.avi", 320, 240, 10);  // below every threshold
    const std::string longer = clip("long.avi", 854, 544, 250);
    XCHECK(!small.empty() && !longer.empty());
    if (small.empty() || longer.empty()) return;
    auto project = std::make_shared<Project>();
    ProxyPolicy pol = policy("manual");
    pol.enabled = false;  // automatic off: only what the user asks for
    ProxyService svc(project, pol);
    XCHECK(!svc.request(small));                // automatic request: off
    svc.setFormat({200, "dnxhr"});  // DNxHR's smallest frame is 256x120: 200 high gives 266x200 here
    XCHECK(svc.request(small, true));           // "Create Proxies" on a small clip still works
    XCHECK(!svc.request(small, true) || svc.jobs().size() == 1);
    XCHECK(svc.waitIdle(60000));
    auto jobs = svc.jobs();
    XCHECK(!jobs.empty() && jobs[0].state == ProxyService::Job::State::Done && jobs[0].forced);
    const std::string first = jobs.empty() ? "" : jobs[0].proxy;
    XCHECK(fs::path(first).extension() == ".mov" && project->media.proxyFor(small) == first);
    // The same preset again while that proxy is attached (and its file open): written beside it, not over it.
    XCHECK(svc.request(small, true));
    XCHECK(svc.waitIdle(60000));
    const std::string again = project->media.proxyFor(small);
    XCHECK(!again.empty() && again != first && fs::exists(first));
    XCHECK(fs::path(again).stem().string().size() > fs::path(first).stem().string().size());  // ..._2
    // Another preset, asked again: a new proxy in the new format replaces the attached one.
    svc.setFormat({180, "h264"});
    XCHECK(svc.request(small, true));
    XCHECK(svc.waitIdle(60000));
    const std::string second = project->media.proxyFor(small);
    XCHECK(second != first && fs::path(second).extension() == ".mp4");
    auto rd = openMediaReader(second);
    XCHECK(rd.ok() && rd.value()->info().height == 180);

    // Cancel: the running job stops, the queued one is dropped, the service keeps working.
    XCHECK(svc.request(longer, true));
    const std::string other = clip("other.avi", 320, 240, 8);
    XCHECK(svc.request(other, true));
    for (int i = 0; i < 400; ++i) {
        auto js = svc.jobs();
        bool working = false;
        for (const auto& j : js) working = working || (j.source == longer && j.state == ProxyService::Job::State::Working && j.progress > 0);
        if (working) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    svc.cancelAll();
    XCHECK(svc.waitIdle(30000));
    for (const auto& j : svc.jobs())
        if (j.source == longer || j.source == other) XCHECK(j.state == ProxyService::Job::State::Failed && j.error == "proxy cancelled");
    XCHECK(project->media.proxyFor(longer).empty());
    for (const auto& e : fs::directory_iterator(pol.directory))
        XCHECK(e.path().filename().string().find(".part") == std::string::npos);
    XCHECK(svc.request(other, true));           // still alive
    XCHECK(svc.waitIdle(60000) && !project->media.proxyFor(other).empty());
}

// An H.265 proxy is offered exactly where this machine can write one, and the answer is the export rows' own: one
// function answers both, so a person cannot be told one thing by the preset list and another by the export page.
XTEST(hevc_proxy_preset_is_offered_exactly_where_it_can_be_written) {
    const ProxyPreset* preset = findProxyPreset("hevc-720");
    XCHECK(preset != nullptr);
    if (!preset) return;
    XCHECK(preset->format.codec == "hevc");

    bool hardware = false;
    const std::string why = proxyCodecUnavailable("hevc", &hardware);

    // The export row for the same coding says the same thing.
    const Json formats = Json::parse(qd_export_formats_json()).value();
    bool rowAvailable = false;
    std::string rowReason;
    for (const auto& g : formats.at("groups").asArray())
        for (const auto& f : g.at("formats").asArray())
            if (f.at("id").asString() == "hevc-mp4") {
                rowAvailable = f.at("available").asBool();
                rowReason = f.at("reason").asString();
            }
    if (rowAvailable != why.empty() || rowReason != why)
        std::printf("  export row says available=%d \"%s\", proxy says \"%s\"\n", int(rowAvailable),
                    rowReason.c_str(), why.c_str());
    XCHECK(rowAvailable == why.empty());
    XCHECK(rowReason == why);

    // And the preset list a panel reads says it too.
    const Json presets = Json::parse(qd_proxy_presets_json()).value();
    bool seen = false;
    for (const auto& o : presets.asArray())
        if (o.at("id").asString() == "hevc-720") {
            seen = true;
            XCHECK(o.at("available").asBool() == why.empty());
            XCHECK(o.at("reason").asString() == why);
        }
    XCHECK(seen);

    const std::string src = clip("hevc_proxy_src.avi", 320, 180, 10);
    XCHECK(!src.empty());
    if (src.empty()) return;
    const ProxyFormat format{720, "hevc"};
    const std::string target = proxyPathFor(src, dir().string(), format);
    std::error_code ec;
    fs::remove(target, ec);
    auto made = createProxy(src, dir().string(), format);
    if (!why.empty()) {
        // Refused before a file is made, with the reason a person can act on.
        XCHECK(!made);
        if (!made) XCHECK(made.error().message.find(why) != std::string::npos);
        XCHECK(!fs::exists(target));
    } else {
        XCHECK(made.ok());
        if (made.ok()) {
            MediaPool pool;
            auto info = pool.probe(made.value());
            XCHECK(info.ok());
            if (info.ok()) XCHECK(info.value().videoCodec.find("hevc") != std::string::npos);
        }
    }
}

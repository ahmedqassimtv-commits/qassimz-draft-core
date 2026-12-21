// qdraft-cli - command-line host for the Draft Core engine.
// Uses ONLY the public C API (qassimz/draft.h), exactly like the real apps will.
#include <qassimz/draft.h>

#include <cctype>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>
#include <cstring>
#include <string>
#include <vector>

namespace {

bool writePPM(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) {
        // composite over a dark checker-free grey for transparent areas
        float a = rgba[i * 4 + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) std::fputc(static_cast<int>(rgba[i * 4 + c] * a + 30 * (1 - a)), f);
    }
    std::fclose(f);
    return true;
}

int check(int ok, const char* what) {
    if (!ok) std::fprintf(stderr, "error: %s: %s\n", what, qd_last_error());
    return ok;
}
qd_id checkId(qd_id id, const char* what) {
    if (!id) std::fprintf(stderr, "error: %s: %s\n", what, qd_last_error());
    return id;
}

void progressBar(double p, void*) {
    static int last = -1;
    if (static_cast<int>(p * 100) == last) return;
    last = static_cast<int>(p * 100);
    int n = static_cast<int>(p * 40);
    std::fprintf(stderr, "\r  exporting [%.*s%*s] %3d%%", n, "########################################", 40 - n, "",
                 static_cast<int>(p * 100));
    if (p >= 1.0) std::fprintf(stderr, "\n");
}

bool renderFramePPM(qd_project* p, qd_id seq, double t, const std::string& path, float quality = 1.0f) {
    int w = 0, h = 0;
    if (!check(qd_render_frame(p, seq, t, quality, nullptr, 0, &w, &h), "size")) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4);
    if (!check(qd_render_frame(p, seq, t, quality, buf.data(), w * 4, &w, &h), "render frame")) return false;
    return writePPM(path, buf, w, h);
}

// A frame decoded out of a media file, through the engine's own reader: an exported file is opened the way an
// import opens it, put on a track at 0 and rendered, so what comes back is the picture the engine reads out of that
// file and not a second decoder. The acceptance run compares it with the sequence's own render.
bool mediaFramePPM(const std::string& file, double t, const std::string& path) {
    qd_media_info info{};
    if (!check(qd_media_probe(file.c_str(), &info), "probe")) return false;
    if (!info.has_video || info.width <= 0 || info.height <= 0) {
        std::printf("%s has no picture to read\n", file.c_str());
        return false;
    }
    qd_project* p = qd_project_new("frame");
    if (!p) { std::printf("no project\n"); return false; }
    const int num = info.fps > 0 ? int(std::lround(info.fps * 1000)) : 25000;
    const qd_id seq = qd_sequence_add(p, "frame", info.width, info.height, num, 1000);
    const qd_id v = seq ? qd_track_add(p, seq, QD_TRACK_VIDEO) : 0;
    qd_id ids[4] = {};
    const bool placed = seq && v && qd_edit_overwrite(p, seq, file.c_str(), 0, info.duration, 0.0, v, 0, ids, 4) > 0;
    const bool ok = placed && renderFramePPM(p, seq, t, path);
    if (!placed) std::printf("the file was not placed: %s\n", qd_last_error());
    qd_project_free(p);
    return ok;
}

bool renderTimelinePPM(qd_project* p, qd_id seq, double playhead, qd_id selected, const std::string& path) {
    qd_timeline_view v{1600, 360, 0.0, 150.0, playhead, selected};
    std::vector<uint8_t> buf(static_cast<size_t>(v.width) * v.height * 4);
    if (!check(qd_render_timeline(p, seq, &v, buf.data(), v.width * 4), "render timeline")) return false;
    return writePPM(path, buf, v.width, v.height);
}

// A title-card generator graph: animated gradient background + pulsing circle + glow.
const char* kTitleGraph = R"JSON({
  "nodes": [
    {"id": "1", "type": "source.gradient", "params": {
        "from": {"value": [0.02, 0.01, 0.06, 1]},
        "to":   {"value": [0.30, 0.03, 0.25, 1]}}},
    {"id": "2", "type": "shape.circle", "params": {
        "center": {"value": [960, 540], "keys": [
            {"t": [0, 1], "v": [560, 540], "interp": "bezier", "ease": [0.42, 0, 0.58, 1]},
            {"t": [4, 1], "v": [1360, 540]}]},
        "radius": {"value": 160, "keys": [
            {"t": [0, 1], "v": 40}, {"t": [2, 1], "v": 220}, {"t": [4, 1], "v": 120}]},
        "color": {"value": [1.0, 0.55, 0.08, 1]}}},
    {"id": "3", "type": "filter.glow", "params": {
        "threshold": {"value": 0.3}, "radius": {"value": 60}, "intensity": {"value": 1.4}}}
  ],
  "connections": [ {"from": "1", "to": "2", "input": 0}, {"from": "2", "to": "3", "input": 0} ],
  "output": "3"
})JSON";

// Arabic lower third: shaped, bidi-correct, typewriter reveal, stroke + soft shadow.
const char* kArabicTitle = R"JSON({
  "nodes": [
    {"id": "1", "type": "fx.generate.text", "params": {
        "text": "قاسمز درافت — محرّك Draft Core 2027",
        "font": "Noto Sans Arabic",
        "weight": {"value": 4},
        "size": {"value": 52},
        "fill": {"value": [1.0, 0.86, 0.45, 1]},
        "stroke_width": {"value": 2},
        "stroke": {"value": [0.02, 0.02, 0.06, 1]},
        "shadow": {"value": [0, 0, 0, 0.7]},
        "shadow_offset": {"value": [4, 4]},
        "shadow_blur": {"value": 10},
        "position": {"value": [640, 615]},
        "reveal": {"value": 1, "keys": [{"t": [0, 1], "v": 0}, {"t": [2, 1], "v": 1}]}}}
  ],
  "connections": [],
  "output": "1"
})JSON";

int demo(const std::string& outDir, const std::string& clipA, const std::string& clipB, const std::string& music) {
    std::printf("%s\n", qd_version());
    qd_project* p = qd_project_new("FilmDraft Pro demo");
    qd_id seq = checkId(qd_sequence_add(p, "Main Edit", 1280, 720, 30, 1), "sequence");
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    qd_id v2 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    qd_id v3 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    qd_id a1 = qd_track_add(p, seq, QD_TRACK_AUDIO);

    // V1: two media clips, cross-dissolve between them.
    qd_id c1 = checkId(qd_clip_add_media(p, seq, v1, clipA.c_str(), 0.0, 0.0, 4.0), "clip A");
    qd_id c2 = checkId(qd_clip_add_media(p, seq, v1, clipB.c_str(), 4.0, 0.5, 4.0), "clip B");
    if (!c1 || !c2) return 1;
    check(qd_clip_set_transition(p, seq, c2, "transition.dissolve", 1.0), "transition");

    // Grade clip A: color correction + vignette; push-in with eased scale keyframes.
    qd_id grade = qd_effect_add(p, seq, c1, "filter.color");
    double sat[] = {1.35}, con[] = {1.15}, tint[] = {1.05, 0.98, 0.9, 1.0};
    check(qd_effect_set(p, seq, c1, grade, "saturation", sat, 1, -1), "saturation");
    check(qd_effect_set(p, seq, c1, grade, "contrast", con, 1, -1), "contrast");
    check(qd_effect_set(p, seq, c1, grade, "tint", tint, 4, -1), "tint");
    qd_effect_add(p, seq, c1, "filter.vignette");
    check(qd_clip_set_motion(p, seq, c1, "scale", 1.0, 1.0, 0.0, 1), "scale k1");
    check(qd_clip_set_motion(p, seq, c1, "scale", 1.15, 1.15, 4.0, 1), "scale k2");

    // Clip A: Lumetri-style grade on top (GPU kernel).
    qd_id lum = qd_effect_add(p, seq, c1, "fx.color.lumetri_basic");
    double warm[] = {25}, vib[] = {30};
    check(qd_effect_set(p, seq, c1, lum, "temperature", warm, 1, -1), "temperature");
    check(qd_effect_set(p, seq, c1, lum, "vibrance", vib, 1, -1), "vibrance");

    // Clip B: animated blur (defocus -> sharp).
    qd_id blur = qd_effect_add(p, seq, c2, "filter.blur");
    double b0[] = {25}, b1[] = {0};
    check(qd_effect_set(p, seq, c2, blur, "radius", b0, 1, 0.0), "blur k1");
    check(qd_effect_set(p, seq, c2, blur, "radius", b1, 1, 1.5), "blur k2");

    // V2: generated title graphic, screen-blended, fading in/out, scaled to a picture-in-picture.
    qd_id title = checkId(qd_clip_add_generator(p, seq, v2, kTitleGraph, 1.0, 5.0, "Title FX"), "generator");
    check(qd_clip_set_blend(p, seq, title, "screen"), "blend");
    check(qd_clip_set_motion(p, seq, title, "opacity", 0, 0, 0.0, 0), "op k1");
    check(qd_clip_set_motion(p, seq, title, "opacity", 0.9, 0, 0.8, 0), "op k2");
    check(qd_clip_set_motion(p, seq, title, "opacity", 0.9, 0, 4.2, 0), "op k3");
    check(qd_clip_set_motion(p, seq, title, "opacity", 0, 0, 5.0, 0), "op k4");
    check(qd_clip_set_motion(p, seq, title, "scale", 0.45, 0.45, -1, 0), "pip scale");
    check(qd_clip_set_motion(p, seq, title, "position", 330, -170, -1, 0), "pip pos");

    // V3: Arabic title, typing on over 2 s, fading out at the end.
    qd_id ar = checkId(qd_clip_add_generator(p, seq, v3, kArabicTitle, 0.5, 6.5, "Arabic lower third"), "arabic title");
    check(qd_clip_set_motion(p, seq, ar, "opacity", 1, 0, 5.8, 0), "ar op k1");
    check(qd_clip_set_motion(p, seq, ar, "opacity", 0, 0, 6.5, 0), "ar op k2");

    // A1: music bed at -8 dB with a fade out.
    if (!music.empty()) {
        qd_id m = checkId(qd_clip_add_media(p, seq, a1, music.c_str(), 0.0, 0.0, 8.0), "music");
        check(qd_clip_set_volume(p, seq, m, -8.0, 6.5), "vol k1");
        check(qd_clip_set_volume(p, seq, m, -60.0, 8.0), "vol k2");
        qd_id eq = qd_audio_effect_add(p, seq, a1, m, "afx.parametric_eq");
        check(qd_audio_effect_set(p, seq, a1, m, eq, "lowGain", 4.0, -1), "eq low");
        qd_audio_effect_add(p, seq, a1, m, "afx.compressor");
        qd_id rev = qd_audio_effect_add(p, seq, a1, 0, "afx.studio_reverb"); // track insert
        check(qd_audio_effect_set(p, seq, a1, 0, rev, "mix", 18, -1), "reverb mix");
    }

    // Undo / redo round-trip on a razor cut.
    qd_id right = qd_clip_split(p, seq, c1, 2.0);
    std::printf("razor -> new clip %llu, undo stack top: '%s'\n", static_cast<unsigned long long>(right), qd_undo_name(p));
    check(qd_undo(p), "undo");
    std::printf("after undo, top: '%s'\n", qd_undo_name(p));
    check(qd_redo(p), "redo");
    check(qd_undo(p), "undo again"); // leave the edit un-cut for the export

    std::printf("sequence duration: %.2fs\n", qd_sequence_duration(p, seq));
    std::printf("GPUs: %s\n", qd_gpu_list_json());

    // Program monitor stills + timeline panel.
    for (double t : {0.5, 3.5, 4.5, 6.0}) {
        char name[64];
        std::snprintf(name, sizeof(name), "/frame_%04.1fs.ppm", t);
        renderFramePPM(p, seq, t, outDir + name);
    }
    renderTimelinePPM(p, seq, 4.5, c2, outDir + "/timeline.ppm");
    std::printf("program monitor rendered on: %s\n", qd_render_backend_name(p));

    // Hit test: what is under the mouse at x=900 on the V1 row?
    qd_timeline_view v{1600, 360, 0.0, 150.0, 4.5, 0};
    qd_timeline_hit hit{};
    qd_timeline_hit_test(p, seq, &v, 900, 30 + 64 + 30, &hit);
    std::printf("hit test (900,124): part=%d clip=%llu time=%.2fs\n", hit.part, static_cast<unsigned long long>(hit.clip), hit.time);

    // Save native document, reopen, and export from the reopened project.
    const std::string doc = outDir + "/demo.qdmovie";
    if (!check(qd_project_save(p, doc.c_str(), QD_DOC_MOVIE, 0), "save")) return 1;
    qd_project_free(p);
    qd_project* q = qd_project_open(doc.c_str());
    if (!q) { std::fprintf(stderr, "reopen failed: %s\n", qd_last_error()); return 1; }
    qd_id seq2 = qd_project_active_sequence(q);
    std::printf("reopened %s: duration %.2fs\n", doc.c_str(), qd_sequence_duration(q, seq2));
    int ok = check(qd_export(q, seq2, (outDir + "/demo.mp4").c_str(), 20, progressBar, nullptr), "export");

    // Stills (16-bit PNG, float EXR, Photoshop) and hand-off to other editors.
    for (const char* f : {"/still_3s.png", "/still_3s.exr", "/still_3s.psd", "/still_3s.jpg"})
        check(qd_frame_export_image(q, seq2, 3.0, (outDir + f).c_str(), 16), f);
    for (const char* f : {"/demo_premiere.xml", "/demo.fcpxml", "/demo.edl", "/demo.otio"})
        check(qd_sequence_export_interchange(q, seq2, (outDir + f).c_str()), f);
    std::printf("stills + Premiere XML / FCPXML / EDL / OTIO written\n");
    qd_project_free(q);
    return ok ? 0 : 1;
}

// Every value of "key":"..." in a JSON text, in order (enough for the status lists the engine prints).
std::vector<std::string> jsonStrings(const std::string& json, const std::string& key) {
    std::vector<std::string> out;
    const std::string pat = "\"" + key + "\":\"";
    for (size_t at = json.find(pat); at != std::string::npos; at = json.find(pat, at + 1)) {
        std::string v;
        for (size_t i = at + pat.size(); i < json.size() && json[i] != '"'; ++i) {
            if (json[i] == '\\' && i + 1 < json.size()) ++i;
            v += json[i];
        }
        out.push_back(v);
    }
    return out;
}

// adobe <folder> <outdir>: scans the folder's After Effects effects, prints what each one reported, then renders
// each on a test picture (a gradient with a circle, 960x540) and writes <outdir>/<node type>.png, plus the picture
// without any effect as <outdir>/_input.png.
const char* kAdobeTestGraph = R"JSON({
  "nodes": [
    {"id": "1", "type": "source.gradient", "params": {
        "from": {"value": [0.05, 0.08, 0.2, 1]}, "to": {"value": [0.6, 0.3, 0.1, 1]}}},
    {"id": "2", "type": "shape.circle", "params": {
        "center": {"value": [480, 270]}, "radius": {"value": 120}, "color": {"value": [0.9, 0.9, 0.95, 1]}}}
  ],
  "connections": [{"from": "1", "to": "2", "input": 0}],
  "output": "2"
})JSON";

int adobeTest(const std::string& folder, const std::string& outDir) {
    int failures = 0;
    auto renderWith = [&](const std::string& nodeType, const std::string& out) {
        qd_project* p = qd_project_new("adobe test");
        qd_id seq = qd_sequence_add(p, "Test", 960, 540, 25, 1);
        qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
        qd_id clip = qd_clip_add_generator(p, seq, v1, kAdobeTestGraph, 0.0, 4.0, "Test picture");
        bool ok = clip != 0;
        if (ok && !nodeType.empty()) ok = qd_effect_add(p, seq, clip, nodeType.c_str()) != 0;
        const auto t0 = std::chrono::steady_clock::now();
        if (ok) ok = qd_frame_export_image(p, seq, 1.0, out.c_str(), 8) != 0;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%s %s: %s (%.0f ms)\n", ok ? "rendered" : "FAILED", nodeType.empty() ? "(no effect)" : nodeType.c_str(),
                    ok ? out.c_str() : qd_last_error(), ms);
        qd_project_free(p);
        return ok;
    };
    if (!renderWith("", outDir + "/_input.png")) ++failures;
    // "installed": every plug-ins folder on this machine (qd_plugin_folders_json), as the program does at start-up.
    if (folder == "installed") {
        std::printf("plug-in folders: %s\n", qd_plugin_folders_json());
        if (!check(qd_adobe_effects_scan_installed(), "scan")) return 1;
    } else if (!check(qd_adobe_effects_scan(folder.c_str()), "scan")) {
        return 1;
    }
    const std::string status = qd_adobe_effects_status_json();
    std::printf("%s\n", status.c_str());
    for (const std::string& type : jsonStrings(status, "nodeType")) {
        if (type.empty()) continue;
        std::string file = type;
        for (char& c : file)
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) c = '_';
        if (!renderWith(type, outDir + "/" + file + ".png")) ++failures;
    }
    return failures == 0 ? 0 : 1;
}

void usage() {
    std::printf(
        "qdraft-cli  (%s)\n"
        "  probe  <media>\n"
        "  media-frame <media> <seconds> <out.ppm>   one frame decoded out of a file\n"
        "  demo   <outdir> <clipA> <clipB> [music]\n"
        "  frame  <project.qdmovie> <seconds> <out.ppm>\n"
        "  export <project.qdmovie> <out.mp4>\n"
        "  timeline <project.qdmovie> <playhead> <out.ppm>\n"
        "  psd    <file.psd> <out.ppm>\n"
        "  import  <file.xml|.fcpxml|.edl|.otio|.prproj> [out.qdmovie]\n"
        "  convert <in.xml|.fcpxml|.edl|.otio|.prproj> <out.xml|.fcpxml|.edl|.otio|.prproj>\n"
        "  still   <project.qdmovie> <seconds> <out.png|jpg|tif|webp|exr|psd>\n"
        "  play    <project.qdmovie> [quality 1|0.5|0.25] [seconds] [cpu|gpu]   real-time playback benchmark\n"
        "  adobe   <plugin folder|installed> <outdir>   scan After Effects effects (.aex) and render each on a test picture\n"
        "  avsync  [seconds] [mic]   audio/picture sync on this machine (clicks through the speakers, heard back by\n"
        "                            the output's loopback, or by the microphone next to the speaker with 'mic')\n"
        "  nodes | gpu | fonts | licence\n"
        "  bridge '<json>' [project] [permissions]\n"
        "  backend <cpu|gpu> <project> <seconds>\n"
        "  render <project.qdmovie> [from] [to] [yellow|red|all]   Render In to Out (disk render cache)\n"
        "  proxy presets\n"
        "  proxy create <preset|auto> <outdir> <media>...      make proxies (Create Proxies)\n"
        "  proxy attach <media> <proxy>                          check and attach a proxy made elsewhere\n", qd_version());
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }
    std::string cmd = argv[1];
    if (cmd == "probe" && argc >= 3) {
        qd_media_info i{};
        if (!check(qd_media_probe(argv[2], &i), "probe")) return 1;
        std::printf("duration %.3fs\nvideo %d: %dx%d @ %.3f fps (%s)\naudio %d: %d Hz x%d (%s)\n", i.duration,
                    i.has_video, i.width, i.height, i.fps, i.video_codec, i.has_audio, i.sample_rate, i.channels,
                    i.audio_codec);
        return 0;
    }
    if (cmd == "media-frame" && argc >= 5) return mediaFramePPM(argv[2], std::atof(argv[3]), argv[4]) ? 0 : 1;
    if (cmd == "demo" && argc >= 5) return demo(argv[2], argv[3], argv[4], argc >= 6 ? argv[5] : "");
    if ((cmd == "frame" && argc >= 5) || (cmd == "export" && argc >= 4)) {
        qd_project* p = qd_project_open(argv[2]);
        if (!p) { std::fprintf(stderr, "error: %s\n", qd_last_error()); return 1; }
        qd_id seq = qd_project_active_sequence(p);
        int ok = cmd == "frame" ? renderFramePPM(p, seq, std::atof(argv[3]), argv[4])
                                : check(qd_export(p, seq, argv[3], 20, progressBar, nullptr), "export");
        qd_project_free(p);
        return ok ? 0 : 1;
    }
    if (cmd == "psd" && argc >= 4) {
        int w = 0, h = 0, layers = 0;
        if (!check(qd_psd_render(argv[2], nullptr, 0, &w, &h, &layers), "psd")) return 1;
        std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4);
        if (!check(qd_psd_render(argv[2], buf.data(), w * 4, &w, &h, &layers), "psd render")) return 1;
        std::printf("%dx%d, %d layers\n%s\n", w, h, layers, qd_psd_layers_json(argv[2]));
        return writePPM(argv[3], buf, w, h) ? 0 : 1;
    }
    if (cmd == "timeline" && argc >= 5) {
        qd_project* p = qd_project_open(argv[2]);
        if (!p) { std::fprintf(stderr, "error: %s\n", qd_last_error()); return 1; }
        int ok = renderTimelinePPM(p, qd_project_active_sequence(p), std::atof(argv[3]), 0, argv[4]);
        qd_project_free(p);
        return ok ? 0 : 1;
    }
    if (cmd == "import" && argc >= 3) {  // import <file.xml|.fcpxml|.edl|.otio|.prproj> [out.qdmovie]
        qd_project* p = qd_project_import(argv[2]);
        std::printf("%s\n", qd_import_report_json());
        if (!check(p != nullptr, "import")) return 1;
        if (argc >= 4) check(qd_project_save(p, argv[3], 0, 0), "save");
        qd_project_free(p);
        return 0;
    }
    if (cmd == "convert" && argc >= 4) {  // convert <in> <out>: any interchange format to any other
        qd_project* p = qd_project_import(argv[2]);
        if (!check(p != nullptr, "import")) { std::printf("%s\n", qd_import_report_json()); return 1; }
        const bool ok = check(qd_sequence_export_interchange(p, qd_project_active_sequence(p), argv[3]), "export");
        std::printf("%s\n", qd_import_report_json());
        qd_project_free(p);
        return ok ? 0 : 1;
    }
    if (cmd == "still" && argc >= 5) {  // still <project> <time> <out.png|jpg|tif|webp|exr|psd>
        qd_project* p = qd_project_open(argv[2]);
        if (!check(p != nullptr, "open")) return 1;
        const bool ok = check(qd_frame_export_image(p, qd_project_active_sequence(p), std::atof(argv[3]), argv[4], 16), "still");
        qd_project_free(p);
        return ok ? 0 : 1;
    }
    if (cmd == "play" && argc >= 3) {  // play <project> [quality] [seconds]: real-time playback benchmark
        qd_project* p = qd_project_open(argv[2]);
        if (!check(p != nullptr, "open")) return 1;
        const float q = argc >= 4 ? float(std::atof(argv[3])) : 0.5f;
        const double secsToPlay = argc >= 5 ? std::atof(argv[4]) : 4.0;
        if (argc >= 6) qd_render_set_backend(p, std::string(argv[5]) == "cpu" ? 1 : std::string(argv[5]) == "gpu" ? 2 : 0);
        qd_playback* pb = qd_playback_create(p, qd_project_active_sequence(p), q);
        qd_playback_seek(pb, 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));  // let it pre-roll, like pressing play after parking
        qd_playback_play(pb, 1.0);
        std::vector<float> audio(480 * 2);
        const auto t0 = std::chrono::steady_clock::now();
        // Simulated 60 Hz display + 10 ms audio device.
        while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < secsToPlay && qd_playback_is_playing(pb)) {
            qd_playback_frame(pb, nullptr, 0, nullptr, nullptr);
            qd_playback_pull_audio(pb, audio.data(), 480);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::printf("%s\n", qd_playback_stats_json(pb));
        qd_playback_free(pb);
        qd_project_free(p);
        return 0;
    }
    if (cmd == "adobe" && argc >= 4) return adobeTest(argv[2], argv[3]);
    if (cmd == "fonts") { std::printf("%s\n", qd_fonts_json()); return 0; }
    if (cmd == "nodes") { std::printf("%s\n", qd_node_types_json()); return 0; }
    if (cmd == "avsync") {
        const bool mic = argc >= 4 && std::string(argv[3]) == "mic";
        const char* j = qd_audio_sync_measure_json(argc >= 3 ? std::atof(argv[2]) : 3.0, mic ? 1 : 0);
        if (!j) { std::fprintf(stderr, "error: %s\n", qd_last_error()); return 1; }
        std::printf("%s\n", j);
        return 0;
    }
    if (cmd == "licence") { std::printf("%s\n", qd_media_licence_json()); return 0; }
    if (cmd == "gpu") { std::printf("%s\n", qd_gpu_list_json()); return 0; }
    if (cmd == "bridge" && argc >= 3) {
        // qdraft-cli bridge '<json request>' [project] [permissions]
        qd_project* p = argc >= 4 ? qd_project_open(argv[3]) : nullptr;
        std::printf("%s\n", qd_bridge_call(p, argv[2], argc >= 5 ? argv[4] : "project.read"));
        if (p) qd_project_free(p);
        return 0;
    }
    if (cmd == "render" && argc >= 3) {
        qd_project* p = qd_project_open(argv[2]);
        if (!p) { std::fprintf(stderr, "error: %s\n", qd_last_error()); return 1; }
        const qd_id seq = qd_project_active_sequence(p);
        const double from = argc >= 4 ? std::atof(argv[3]) : 0, to = argc >= 5 ? std::atof(argv[4]) : -1;
        const std::string m = argc >= 6 ? argv[5] : "yellow";
        std::printf("bar before: %s\n", qd_render_bar_json(p, seq, from, to));
        const auto t0 = std::chrono::steady_clock::now();
        const int n = qd_render_previews(p, seq, from, to, m == "red" ? 1 : m == "all" ? 2 : 0, nullptr, nullptr);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (n < 0) std::fprintf(stderr, "error: %s\n", qd_last_error());
        else std::printf("rendered %d frames in %.1f s\nbar after: %s\ncache: %s\n", n, s, qd_render_bar_json(p, seq, from, to),
                         qd_render_cache_stats_json());
        qd_project_free(p);
        return n < 0 ? 1 : 0;
    }
    if (cmd == "proxy" && argc >= 3) {
        const std::string sub = argv[2];
        if (sub == "presets") { std::printf("%s\n", qd_proxy_presets_json()); return 0; }
        qd_project* p = qd_project_new("proxies");
        int rc = 1;
        if (sub == "create" && argc >= 6) {
            if (!qd_proxies_configure(p, argv[4], argv[3], 0)) {
                std::fprintf(stderr, "error: %s\n", qd_last_error());
            } else {
                std::vector<const char*> media(argv + 5, argv + argc);
                const int n = qd_proxies_create(p, media.data(), int(media.size()));
                std::printf("queued %d (%s)\n", n, qd_proxies_settings_json(p));
                for (;;) {  // wait for the background jobs
                    const std::string st = qd_proxies_status_json(p);
                    if (st.find("\"queued\"") == std::string::npos && st.find("\"working\"") == std::string::npos) {
                        std::printf("%s\n", st.c_str());
                        rc = st.find("\"failed\"") == std::string::npos ? 0 : 1;
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
            }
        } else if (sub == "attach" && argc >= 5) {
            if (qd_proxy_attach(p, argv[3], argv[4])) {
                std::printf("attached: %s\n", qd_proxy_for(p, argv[3]));
                rc = 0;
            } else {
                std::fprintf(stderr, "error: %s\n", qd_last_error());
            }
        } else {
            usage();
        }
        qd_project_free(p);
        return rc;
    }
    if (cmd == "backend" && argc >= 5) {
        // qdraft-cli backend <cpu|gpu> <project> <seconds> -> renders a frame and reports timing
        qd_project* p = qd_project_open(argv[3]);
        if (!p) { std::fprintf(stderr, "error: %s\n", qd_last_error()); return 1; }
        qd_render_set_backend(p, std::string(argv[2]) == "gpu" ? 2 : 1);
        int ok = renderFramePPM(p, qd_project_active_sequence(p), std::atof(argv[4]), std::string("frame_") + argv[2] + ".ppm");
        std::printf("rendered on %s\n", qd_render_backend_name(p));
        qd_project_free(p);
        return ok ? 0 : 1;
    }
    usage();
    return 1;
}

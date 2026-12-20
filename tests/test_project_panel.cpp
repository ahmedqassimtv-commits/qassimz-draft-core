// Project panel: import (probe, duplicates, failures), bins, rename, labels, move, clear, undo, save/load,
// packages with collected media, Replace Footage, and the C API.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

#include "qassimz/draft.h"
#include "qd/image/ImageOps.h"
#include "qd/project/Package.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

std::string panelClip(const std::string& name, int frames) {
    const auto p = fs::temp_directory_path() / name;
    if (fs::exists(p)) return p.string();
    EncodeSettings es;
    es.width = 64;
    es.height = 36;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = "mpeg4";
    es.hardware = HardwareMode::Off;
    es.withAudio = true;
    es.audioFormat = AudioFormat{48000, 2};
    auto wr = createMediaWriter(p.string(), es);
    if (!wr) return {};
    for (int i = 0; i < frames; ++i) {
        if (!wr.value()->writeVideo(ops::solid(64, 36, Color(0.2f, 0.4f, float(i) / float(frames), 1)))) return {};
        if (!wr.value()->writeAudio(AudioBuffer(1920, 2))) return {};
    }
    if (!wr.value()->finish()) return {};
    return p.string();
}

std::string notMedia() {
    const auto p = fs::temp_directory_path() / "qd_panel_notes.txt";
    std::ofstream(p) << "not a video";
    return p.string();
}

} // namespace

PTEST(project_panel_import_probes_and_skips_duplicates) {
    const auto a = panelClip("qd_panel_a.mp4", 25), b = panelClip("qd_panel_b.mp4", 50);
    PCHECK(!a.empty() && !b.empty());
    auto proj = std::make_shared<Project>();
    Editor ed(proj);
    auto r = ed.importMedia({a, b, notMedia(), "/no/such/file.mov", a});
    PCHECK(r.ok());
    PCHECK(r.value().imported.size() == 2);
    PCHECK(r.value().failed.size() == 2);
    PCHECK(proj->panel.items.size() == 2);
    PCHECK(proj->panel.items[0].name == "qd_panel_a.mp4");
    PCHECK(proj->panel.items[0].bin == 0 && proj->panel.items[0].label == 0);
    // importing the same file again points at the existing item and adds nothing
    auto again = ed.importMedia({b});
    PCHECK(again.ok() && again.value().imported.empty() && again.value().existing.size() == 1);
    PCHECK(again.value().existing[0] == proj->panel.items[1].id);
    PCHECK(proj->panel.items.size() == 2);
    // one undo step removes the whole first import
    PCHECK(ed.undo());
    PCHECK(proj->panel.items.empty());
    PCHECK(ed.redo());
    PCHECK(proj->panel.items.size() == 2);
}

PTEST(project_panel_bins_rename_label_move_remove) {
    const auto a = panelClip("qd_panel_a.mp4", 25), b = panelClip("qd_panel_b.mp4", 50);
    auto proj = std::make_shared<Project>();
    Editor ed(proj);
    auto day1 = ed.addBin("Day 1");
    auto auto1 = ed.addBin();
    auto auto2 = ed.addBin();
    PCHECK(day1 && auto1 && auto2);
    PCHECK(proj->panel.findBin(auto1.value())->name == "Bin");
    PCHECK(proj->panel.findBin(auto2.value())->name == "Bin 01");
    auto inner = ed.addBin("Interviews", day1.value());
    PCHECK(inner && proj->panel.findBin(inner.value())->parent == day1.value());
    PCHECK(!ed.addBin("x", 12345));                           // parent must exist

    auto imp = ed.importMedia({a, b}, inner.value());
    PCHECK(imp && imp.value().imported.size() == 2);
    const ObjectId ia = imp.value().imported[0], ib = imp.value().imported[1];
    PCHECK(proj->panel.findItem(ia)->bin == inner.value());
    PCHECK(!ed.importMedia({a}, 999).ok());             // unknown bin refused

    PCHECK(ed.renamePanelEntry(ia, "Interview A").ok());
    PCHECK(proj->panel.findItem(ia)->name == "Interview A");
    PCHECK(ed.renamePanelEntry(day1.value(), "Aswan").ok());
    PCHECK(proj->panel.findBin(day1.value())->name == "Aswan");
    PCHECK(!ed.renamePanelEntry(ia, "").ok());
    PCHECK(ed.setPanelLabel({ia, ib}, 3).ok());
    PCHECK(proj->panel.findItem(ib)->label == 3);
    PCHECK(!ed.setPanelLabel({ia}, 17).ok());

    PCHECK(ed.movePanelEntries({ib}, 0).ok());
    PCHECK(proj->panel.findItem(ib)->bin == 0);
    PCHECK(!ed.movePanelEntries({day1.value()}, inner.value()).ok()); // into its own child: refused
    PCHECK(proj->panel.findBin(day1.value())->parent == 0);

    // clearing a bin clears what is inside it, bins inside it included; one undo brings it all back
    const size_t bins = proj->panel.bins.size(), items = proj->panel.items.size();
    PCHECK(ed.removePanelEntries({day1.value()}).ok());
    PCHECK(!proj->panel.findBin(inner.value()) && !proj->panel.findItem(ia));
    PCHECK(proj->panel.findItem(ib) != nullptr);
    PCHECK(ed.undo());
    PCHECK(proj->panel.bins.size() == bins && proj->panel.items.size() == items);
    PCHECK(proj->panel.findItem(ia)->name == "Interview A");
}

PTEST(project_panel_saves_loads_and_packages) {
    const auto a = panelClip("qd_panel_a.mp4", 25);
    auto proj = std::make_shared<Project>();
    proj->name = "Panel";
    Editor ed(proj);
    auto bin = ed.addBin("Footage");
    auto imp = ed.importMedia({a}, bin.value());
    PCHECK(ed.setPanelLabel(imp.value().imported, 5).ok());

    const auto json = (fs::temp_directory_path() / "qd_panel_project.json").string();
    PCHECK(proj->save(json).ok());
    auto back = Project::load(json);
    PCHECK(back.ok());
    PCHECK(back.value()->panel.bins.size() == 1 && back.value()->panel.items.size() == 1);
    const MediaItem& m = back.value()->panel.items[0];
    PCHECK(m.id == imp.value().imported[0] && m.bin == bin.value() && m.label == 5 && m.path == proj->panel.items[0].path);

    // a package with collected media relinks the panel item to the extracted copy
    const auto pkg = fs::temp_directory_path() / "qd_panel_pkg.qdmovie";
    fs::remove_all(fs::temp_directory_path() / "qd_panel_pkg_media");
    PackageOptions o;
    o.collectMedia = true;
    PCHECK(savePackage(*proj, pkg.string(), o).ok());
    auto loaded = loadPackage(pkg.string());
    PCHECK(loaded.ok());
    const std::string moved = loaded.value()->panel.items.at(0).path;
    PCHECK(moved.find("qd_panel_pkg_media") != std::string::npos && fs::exists(moved));
    PCHECK(loaded.value()->media.probe(moved).ok());

    // an old project without a panel still loads, with an empty panel
    Project plain;
    auto pj = plain.toJson();
    PCHECK(!pj.contains("panel"));
    auto pr = Project::fromJson(pj);
    PCHECK(pr.ok() && pr.value()->panel.items.empty());
}

PTEST(project_panel_replace_footage_follows) {
    const auto a = panelClip("qd_panel_a.mp4", 25), b = panelClip("qd_panel_b.mp4", 50);
    auto proj = std::make_shared<Project>();
    Editor ed(proj);
    auto imp = ed.importMedia({a});
    const std::string abs = proj->panel.items[0].path;
    auto changed = ed.relinkMedia(abs, b);
    PCHECK(changed.ok());
    PCHECK(proj->panel.items[0].path == b);
}

PTEST(project_panel_c_api) {
    const auto a = panelClip("qd_panel_a.mp4", 25), b = panelClip("qd_panel_b.mp4", 50);
    qd_project* p = qd_project_new("Api");
    PCHECK(std::strcmp(qd_project_name(p), "Api") == 0);
    PCHECK(qd_project_set_name(p, "Nile") == 1 && std::strcmp(qd_project_name(p), "Nile") == 0);
    PCHECK(qd_project_set_name(p, "") == 0);

    const qd_id bin = qd_bin_add(p, "Day 2", 0);
    PCHECK(bin != 0);
    const std::string bad = notMedia();
    const char* files[] = {a.c_str(), b.c_str(), bad.c_str()};
    const char* rep = qd_media_import(p, files, 3, bin);
    PCHECK(rep != nullptr);
    const std::string report = rep ? rep : "";
    PCHECK(report.find("\"failed\"") != std::string::npos && report.find("qd_panel_notes.txt") != std::string::npos);

    const std::string panel = qd_panel_json(p);
    PCHECK(panel.find("\"Day 2\"") != std::string::npos);
    PCHECK(panel.find("qd_panel_b.mp4") != std::string::npos);
    PCHECK(panel.find("\"online\":true") != std::string::npos);
    PCHECK(panel.find("\"hasAudio\":true") != std::string::npos);

    const std::string info = qd_project_info_json(p);
    PCHECK(info.find("\"name\":\"Nile\"") != std::string::npos);
    PCHECK(info.find("\"undo\":\"Import 2 files\"") != std::string::npos);
    PCHECK(qd_undo(p) == 1);
    PCHECK(std::string(qd_panel_json(p)).find("qd_panel_b.mp4") == std::string::npos);
    PCHECK(qd_redo(p) == 1);

    PCHECK(qd_panel_remove(p, &bin, 1) == 1);
    PCHECK(std::string(qd_panel_json(p)).find("qd_panel_a.mp4") == std::string::npos);
    PCHECK(qd_panel_remove(p, &bin, 1) == 0);  // nothing left to clear
    qd_project_free(p);
}

PTEST(project_panel_thumbnail) {
    const auto a = panelClip("qd_panel_a.mp4", 25);
    int w = 0, h = 0;
    PCHECK(qd_media_thumbnail(a.c_str(), 0.5, 32, 32, nullptr, 0, &w, &h) == 1);
    PCHECK(w == 32 && h == 18);                                   // 64x36 fitted in 32x32, aspect kept
    std::vector<uint8_t> px(size_t(w) * h * 4);
    PCHECK(qd_media_thumbnail(a.c_str(), 0.5, 32, 32, px.data(), w * 4, &w, &h) == 1);
    const uint8_t* c = &px[(size_t(h / 2) * w + w / 2) * 4];
    PCHECK(c[3] == 255 && c[1] > c[0]);                           // the clip is blue-green, opaque
    PCHECK(qd_media_thumbnail(a.c_str(), 99, 4000, 4000, nullptr, 0, &w, &h) == 1 && w == 64 && h == 36); // never enlarged
    PCHECK(qd_media_thumbnail(notMedia().c_str(), 0, 32, 32, nullptr, 0, &w, &h) == 0);
}

// Saving and opening in a folder with an Arabic name (Windows Documents is "المستندات" on Arabic systems).
PTEST(project_saves_in_arabic_folder) {
    const auto a = panelClip("qd_panel_a.mp4", 25);
    const fs::path dir = fs::temp_directory_path() / fs::path(u8"مشروع تجربة");
    fs::create_directories(dir);
    const auto u8 = (dir / fs::path(u8"فيلم.qdmovie")).u8string();
    const std::string file(u8.begin(), u8.end());
    qd_project* p = qd_project_new("عربي");
    const char* files[] = {a.c_str()};
    PCHECK(qd_media_import(p, files, 1, 0) != nullptr);
    PCHECK(qd_project_save(p, file.c_str(), QD_DOC_MOVIE, 0) == 1);
    qd_project_free(p);
    qd_project* back = qd_project_open(file.c_str());
    PCHECK(back != nullptr);
    if (back) {
        PCHECK(std::string(qd_project_name(back)) == "عربي");
        PCHECK(std::string(qd_panel_json(back)).find("qd_panel_a.mp4") != std::string::npos);
        qd_project_free(back);
    }
}

// Design tokens built into the engine: themes, resolved colours and sizes.
PTEST(design_tokens_from_engine) {
    const std::string themes = qd_ui_token_themes_json();
    PCHECK(themes.find("\"dark\"") != std::string::npos && themes.find("\"light\"") != std::string::npos);
    const char* dark = qd_ui_tokens_json("dark");
    PCHECK(dark != nullptr);
    const std::string d = dark ? dark : "";
    PCHECK(d.find("\"accent-background-color-default\":\"#4069FD\"") != std::string::npos);
    PCHECK(d.find("\"color-gray-50\":\"#1B1B1B\"") != std::string::npos);
    PCHECK(d.find("\"font-size-75\":\"12px\"") != std::string::npos);
    PCHECK(d.find("\"base-height-s\":\"24px\"") != std::string::npos);
    PCHECK(d.find("{font-size-100}") == std::string::npos);          // references resolved
    const std::string l = qd_ui_tokens_json("light");
    PCHECK(l.find("\"color-gray-50\":\"#1B1B1B\"") == std::string::npos); // the light theme differs
    PCHECK(qd_ui_tokens_json("nope") == nullptr);
}

// A file that is not on this computer when the project opens leaves the clip exactly where it is, offline: the project
// opens, the clip keeps its place and its in-point, and the render draws the offline card instead of failing, so a
// preview and an export both still work with one file missing.
PTEST(offline_media_opens_where_the_clip_was_and_renders_the_card) {
    const auto src = panelClip("qd_panel_offline_src.mp4", 25);
    PCHECK(!src.empty());
    const fs::path dir = fs::temp_directory_path() / "qd_offline";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path media = dir / "shot.mp4";
    fs::copy_file(src, media, fs::copy_options::overwrite_existing, ec);
    PCHECK(fs::exists(media));
    const fs::path projectFile = dir / "offline.qdmovie";
    fs::remove(projectFile, ec);
    const std::string m = media.string();

    ObjectId clipId = 0;
    double start = 0, duration = 0, sourceIn = 0;
    {
        auto project = std::make_shared<Project>();
        Editor ed(project);
        auto seq = project->addSequence("Offline", 320, 180, FrameRate{Rational(25)});
        PCHECK(seq != nullptr);
        auto v1 = ed.addTrack(*seq, TrackType::Video);
        PCHECK(v1.ok());
        auto clip = ed.addMediaClip(*seq, v1.value()->id, m, Time(Rational(1, 2)), Time(Rational(1, 4)));
        PCHECK(clip.ok());
        if (clip.ok()) {
            clipId = clip.value()->id;
            start = clip.value()->start.toDouble();
            duration = clip.value()->duration.toDouble();
            sourceIn = clip.value()->sourceIn.toDouble();
        }
        PCHECK(savePackage(*project, projectFile.string(), PackageOptions{}).ok());
    }
    fs::remove(media, ec);
    PCHECK(!fs::exists(media));

    auto back = loadPackage(projectFile.string());
    PCHECK(back.ok());
    if (!back.ok()) return;
    PCHECK(back.value()->sequences.size() == 1);
    Sequence& seq = *back.value()->sequences.front();
    const Clip* clip = nullptr;
    for (const auto& t : seq.videoTracks)
        for (const auto& c : t->clips) clip = c.get();
    PCHECK(clip != nullptr);
    if (!clip) return;
    // The clip is where it was, with the same source in-point, and its file is simply not there.
    PCHECK(clip->id == clipId && clip->mediaPath == m);
    PCHECK(std::fabs(clip->start.toDouble() - start) < 1e-9);
    PCHECK(std::fabs(clip->duration.toDouble() - duration) < 1e-9);
    PCHECK(std::fabs(clip->sourceIn.toDouble() - sourceIn) < 1e-9);
    PCHECK(!back.value()->media.probe(m).ok());  // offline, and the pool says so

    // The frame is drawn, not refused, and it is not a black frame: the card carries the words and the clip's name.
    Renderer r(*back.value());
    auto img = r.renderFrame(seq, Time(Rational(1, 2)) + Time(Rational(1, 10)), {1.0f, RenderBackend::Cpu});
    PCHECK(img.ok());
    if (img.ok() && img.value()) {
        int lit = 0;
        for (int y = 0; y < img.value()->height(); ++y)
            for (int x = 0; x < img.value()->width(); ++x) {
                const Color c = img.value()->pixel(x, y);
                if (c.r + c.g + c.b > 0.15f) ++lit;
            }
        PCHECK(lit > 40);
    }
    // And it exports: one missing file does not stop the file being written.
    const fs::path out = dir / "offline_export.mp4";
    fs::remove(out, ec);
    Renderer::ExportOptions opts;
    opts.encode.width = 320;
    opts.encode.height = 180;
    opts.encode.frameRate = FrameRate{Rational(25)};
    opts.encode.videoCodec = "mpeg4";
    opts.encode.hardware = HardwareMode::Off;
    opts.encode.withAudio = false;
    opts.smartRender = false;
    PCHECK(r.exportSequence(seq, out.string(), opts).ok());
    PCHECK(fs::exists(out) && fs::file_size(out, ec) > 0);
}

// Replace Footage: the new file has to be able to stand in for the old one. A file with no picture cannot take the
// place of a clip that plays picture, and nothing is rebound when it is refused. When it is accepted the clip keeps its
// place, its in-point and its effects, and undo puts the old file back.
PTEST(relink_keeps_the_clip_and_refuses_a_file_that_cannot_stand_in) {
    const auto a = panelClip("qd_panel_relink_a.mp4", 25);   // 1 s, picture and sound
    const auto b = panelClip("qd_panel_relink_b.mp4", 50);   // 2 s
    PCHECK(!a.empty() && !b.empty());
    // An audio-only file, for the refusal: a video clip cannot play a file with no picture.
    const fs::path wav = fs::temp_directory_path() / "qd_relink_tone.wav";
    {
        const int rate = 8000, n = rate;
        std::ofstream f(wav, std::ios::binary);
        auto u32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        f.write("RIFF", 4); u32(36 + n * 2); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2);
        u16(2); u16(16);
        f.write("data", 4); u32(n * 2);
        for (int i = 0; i < n; ++i) u16(std::uint16_t(std::int16_t(4096 * std::sin(2 * 3.14159265 * 440 * i / rate))));
    }

    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("Relink", 320, 180, FrameRate{Rational(25)});
    PCHECK(seq != nullptr);
    auto v1 = ed.addTrack(*seq, TrackType::Video);
    PCHECK(v1.ok());
    auto clipR = ed.addMediaClip(*seq, v1.value()->id, a, Time(Rational(0)), Time(Rational(1, 4)), Time(Rational(1, 2)));
    PCHECK(clipR.ok());
    if (!clipR.ok()) return;
    const ObjectId clipId = clipR.value()->id;
    PCHECK(ed.modifyClip(*seq, clipId, "Gain", [](Clip& c) { c.volumeDb.set(-6.0f); }).ok());

    // A file with no picture is refused, and the clip still points at the old one.
    PCHECK(!ed.relinkMedia(a, wav.string()).ok());
    PCHECK(seq->findClip(clipId).second && seq->findClip(clipId).second->mediaPath == a);

    // The right file is accepted: same clip, same place, same in-point, same gain.
    auto relinked = ed.relinkMedia(a, b);
    PCHECK(relinked.ok() && relinked.value() == 1);
    const Clip* clip = seq->findClip(clipId).second.get();
    PCHECK(clip != nullptr && clip->mediaPath == b);
    if (clip) {
        PCHECK(std::fabs(clip->start.toDouble()) < 1e-9);
        PCHECK(std::fabs(clip->duration.toDouble() - 0.5) < 1e-6);
        PCHECK(std::fabs(clip->sourceIn.toDouble() - 0.25) < 1e-6);
        PCHECK(std::fabs(clip->volumeDb.valueAt(Time{}) - (-6.0f)) < 1e-3);
    }
    // Undo puts the old file back, in the same place.
    PCHECK(ed.undo());
    const Clip* undone = seq->findClip(clipId).second.get();
    PCHECK(undone != nullptr && undone->mediaPath == a);
}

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

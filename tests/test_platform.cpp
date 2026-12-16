// Platform tests: workspace docking, web panel manifests, hub/updater logic.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>

#include "qd/hub/Hub.h"
#include "qd/workspace/Workspace.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

PTEST(workspace_presets_layout_and_docking) {
    for (const char* app : {"effect", "motion", "foto", "sound"})
        for (const auto& n : ws::presetNames(app)) {
            auto w = ws::preset(app, n);
            PCHECK(w.ok());
            if (!w) continue;
            // every visible panel gets a non-empty rectangle that stays inside the window
            for (const auto& pr : w.value().layout(1920, 1080)) {
                PCHECK(pr.rect.w > 0 && pr.rect.h > 0);
                PCHECK(pr.rect.x >= 0 && pr.rect.y >= 0 && pr.rect.x + pr.rect.w <= 1920 && pr.rect.y + pr.rect.h <= 1080);
            }
            auto again = ws::Workspace::fromJson(w.value().toJson());
            PCHECK(again.ok() && again.value().layout(1920, 1080).size() == w.value().layout(1920, 1080).size());
        }

    auto w = ws::preset("effect", "Editing").value();
    // Editing: the timeline spans the bottom row, ~48% of the height, as in the tokens file.
    ws::Rect tl{};
    for (const auto& pr : w.layout(1920, 1080)) if (pr.panel == "timeline") tl = pr.rect;
    PCHECK(tl.y > 500 && tl.h > 450 && tl.w > 1700);

    // Drag "history" (not open) onto the right edge of the program monitor -> new split.
    std::string programStack;
    for (const auto& pr : w.layout(1920, 1080)) if (pr.panel == "program") programStack = pr.stackPath;
    PCHECK(w.dock("history", programStack, ws::DockZone::Right));
    PCHECK(w.contains("history"));
    // Move the timeline into the project stack as a tab, then close it: no empty holes remain.
    std::string projectStack;
    for (const auto& pr : w.layout(1920, 1080)) if (pr.panel == "project") projectStack = pr.stackPath;
    PCHECK(w.dock("timeline", projectStack, ws::DockZone::Center));
    PCHECK(w.close("timeline") && !w.contains("timeline"));
    for (const auto& pr : w.layout(1920, 1080)) PCHECK(pr.rect.w > 0 && pr.rect.h > 0);

    // Drop-zone hit testing: center of a panel = tab, near its left edge = split left.
    auto rects = w.layout(1920, 1080);
    const auto& r = rects.front().rect;
    auto c = w.dropTargetAt(1920, 1080, r.x + r.w / 2, r.y + r.h / 2);
    auto l = w.dropTargetAt(1920, 1080, r.x + 3, r.y + r.h / 2);
    PCHECK(c && c->zone == ws::DockZone::Center);
    PCHECK(l && l->zone == ws::DockZone::Left);
}

PTEST(web_panel_manifest) {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "qd_panels" / "captions";
    fs::create_directories(dir);
    std::ofstream(dir / "panel.json") << R"({"id":"com.qassimz.captions","name":"Auto Captions","version":"1.0.0",
        "main":"index.html","hosts":["effect"],"permissions":["project.read"],"minSize":{"width":300,"height":200}})";
    std::ofstream(dir / "index.html") << "<!doctype html><title>Captions</title>";
    auto m = ws::loadPanelManifest(dir.string());
    PCHECK(m.ok() && m.value().id == "com.qassimz.captions" && m.value().minWidth == 300);
    PCHECK(ws::scanPanels((fs::temp_directory_path() / "qd_panels").string()).size() == 1);
    fs::remove_all(fs::temp_directory_path() / "qd_panels");
}

PTEST(hub_versions_plan_and_sha256) {
    using hub::Version;
    PCHECK(Version::parse("1.2.10").value() < Version::parse("1.10.0").value());
    PCHECK(Version::parse("2.0.0-beta.1").value() < Version::parse("2.0.0").value());
    PCHECK(!Version::parse("abc").ok());

    // Known SHA-256 test vectors (FIPS 180-4).
    PCHECK(hub::sha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    PCHECK(hub::sha256Hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    std::string million(1000000, 'a');
    PCHECK(hub::sha256Hex(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    const char* feedText = R"({"format":"qassimz-draft-feed","releases":[
      {"app":"filmdraft-pro","version":"1.1.0","url":"https://updates.qassimz.dev/edp-1.1.0.zip","sha256":"%s","minEngine":"0.2.0","notes":["GPU rendering"]},
      {"app":"filmdraft-pro","version":"1.2.0-beta.1","channel":"beta","url":"https://updates.qassimz.dev/edp-1.2.0b1.zip","sha256":"%s","minEngine":"0.2.0"},
      {"app":"motion-draft-pro","version":"1.0.0","url":"https://updates.qassimz.dev/mdp-1.0.0.zip","sha256":"%s","minEngine":"0.3.0"},
      {"app":"foto-draft","version":"1.0.0","url":"https://updates.qassimz.dev/fd-1.0.0.zip","sha256":"%s"}]})";
    std::string h(64, 'a');
    char buf[2048];
    std::snprintf(buf, sizeof(buf), feedText, h.c_str(), h.c_str(), h.c_str(), h.c_str());
    auto feed = hub::parseFeed(Json::parse(buf).value());
    PCHECK(feed.ok() && feed.value().size() == 4);
    std::vector<hub::Installed> inst = {{"filmdraft-pro", Version::parse("1.0.3").value()}};
    auto plan = hub::planUpdates(inst, feed.value(), "stable", Version::parse("0.2.0").value(), {"motion-draft-pro", "foto-draft"});
    auto find = [&](const std::string& id) { for (auto& s : plan) if (s.app == id) return s; return hub::PlanStep{}; };
    PCHECK(find("filmdraft-pro").action == hub::PlanStep::Action::Update && find("filmdraft-pro").to == "1.1.0");
    PCHECK(find("motion-draft-pro").action == hub::PlanStep::Action::Blocked);   // needs a newer engine
    PCHECK(find("foto-draft").action == hub::PlanStep::Action::Install);
    auto betaPlan = hub::planUpdates(inst, feed.value(), "beta", Version::parse("0.2.0").value(), {});
    PCHECK(betaPlan.front().to == "1.2.0-beta.1");
    // http (not https) or missing hash is rejected: updates must be authenticated.
    PCHECK(!hub::parseFeed(Json::parse(R"({"format":"qassimz-draft-feed","releases":[{"app":"x","version":"1.0.0","url":"http://a/b","sha256":"00"}]})").value()).ok());
}

PTEST(hub_suite_registry_comes_from_the_validated_manifest) {
    const auto& all = hub::apps();
    PCHECK(all.size() == 5);
    const hub::AppInfo* space = hub::findApp("draft-space");
    const hub::AppInfo* film = hub::findApp("filmdraft-pro");
    PCHECK(space && space->wave == 0 && space->status == "active" && space->adobeEquivalent == "Creative Cloud Desktop");
    PCHECK(film && film->name == "FilmDraft Pro" && film->wave == 1 && film->status == "active");
    PCHECK(film && !film->extensions.empty() && film->extensions.front() == ".qdmovie");
    PCHECK(film && film->executable == "FilmDraft Pro/FilmDraftPro.exe" && film->adobeEquivalent == "Adobe Premiere Pro");
    for (const char* planned : {"motion-draft-pro", "foto-draft", "sound-draft"}) {
        const hub::AppInfo* a = hub::findApp(planned);
        PCHECK(a && a->status == "planned" && a->wave == 2 && !a->role.empty() && !a->accent.empty());
    }
    PCHECK(hub::findApp("effect-draft-pro") == nullptr);  // the old name is gone
    // Every app's own folders, under its own id; an id that could climb out of the suite root is refused.
    auto f = hub::appFolders("/suite", "filmdraft-pro");
    PCHECK(f.ok());
    if (f) {
        PCHECK(f.value().root.find("filmdraft-pro") != std::string::npos);
        PCHECK(f.value().recovery.find("filmdraft-pro") != std::string::npos && f.value().recovery != f.value().cache);
    }
    PCHECK(!hub::appFolders("/suite", "../other").ok());
    PCHECK(!hub::appFolders("/suite", "FilmDraft").ok());
    PCHECK(!hub::appFolders("", "filmdraft-pro").ok());
}

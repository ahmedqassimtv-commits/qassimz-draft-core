// Platform tests: workspace docking, web panel manifests, hub/updater logic.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>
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

    {
        // Opening a panel puts it where the board puts it. Every panel opened from the Window menu used to land in the
        // largest stack, which is the timeline's, so a Reference Monitor or a clip turned up as a tab beside the
        // sequence. A panel the board does not place still falls back to the largest stack.
        auto e = ws::preset("effect", "Editing").value();
        auto stackOf = [](ws::Workspace& x, const std::string& panel) {
            std::string path;
            for (const auto& pr : x.layout(1920, 1080))
                if (pr.panel == panel) path = pr.stackPath;
            return path;
        };
        const std::string srcHome = stackOf(e, "source"), progHome = stackOf(e, "program");
        const std::string tlHome = stackOf(e, "timeline"), propsHome = stackOf(e, "properties");
        PCHECK(!srcHome.empty() && !tlHome.empty() && srcHome != tlHome);
        PCHECK(e.close("source") && !e.contains("source"));
        PCHECK(e.open("source") && stackOf(e, "source") == srcHome);
        // The board does not draw the Reference Monitor in this layout, so it goes where the program asks - beside the
        // Program monitor - and never into the timeline's tabs, which is where it used to land.
        PCHECK(e.open("reference_monitor", "program") && stackOf(e, "reference_monitor") == progHome);
        PCHECK(stackOf(e, "reference_monitor") != tlHome);
        // A hidden panel opens as its own stack's visible tab.
        PCHECK(e.close("properties") && e.open("properties") && stackOf(e, "properties") == propsHome);
        // A panel the board does not place has no home, so it goes to the largest stack rather than nowhere.
        PCHECK(e.open("nowhere_panel") && e.contains("nowhere_panel"));
    }

    auto w = ws::preset("effect", "Editing").value();
    // Editing is the board "Main": its panels fill 1432 x 822 (from 4,74 to 1436,896) with 4 px gaps, and the
    // groups land where the board draws them (Source 562 wide, Program 562, Properties 300; Tools 48, Timeline 912).
    ws::Rect tl{}, src{}, prog{}, props{}, proj{};
    for (const auto& pr : w.layout(1432, 822, ws::kGutter)) {
        if (pr.panel == "timeline") tl = pr.rect;
        if (pr.panel == "source") src = pr.rect;
        if (pr.panel == "program") prog = pr.rect;
        if (pr.panel == "properties") props = pr.rect;
        if (pr.panel == "project") proj = pr.rect;
    }
    PCHECK(std::abs(src.w - 562) <= 1 && std::abs(prog.w - 562) <= 1 && std::abs(props.w - 300) <= 1);
    PCHECK(std::abs(tl.w - 912) <= 1 && std::abs(proj.w - 384) <= 1 && std::abs(src.h - 392) <= 1 && std::abs(tl.h - 426) <= 1);
    PCHECK(prog.x == src.x + src.w + ws::kGutter && tl.y == src.y + src.h + ws::kGutter);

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
    auto l = w.dropTargetAt(1920, 1080, r.x + 20, r.y + r.h / 2);  // inside the frame's 14 px outer band
    PCHECK(c && c->zone == ws::DockZone::Center);
    PCHECK(l && l->zone == ws::DockZone::Left);
}

// Board "Docking": minimum sizes, gaps, the drop zones and their previews, the outer edge, resizing.
// The workspaces of the header (boards Color, Audio, Captions) put their panels where the boards draw them.
PTEST(workspace_presets_follow_their_boards) {
    auto at = [](const ws::Workspace& w, const char* panel) {
        for (const auto& pr : w.layout(1432, 822, ws::kGutter)) if (pr.panel == panel) return pr.rect;
        return ws::Rect{};
    };
    auto color = ws::preset("effect", "Color with Timeline").value();
    PCHECK(std::abs(at(color, "scopes").w - 330) <= 1 && std::abs(at(color, "program").w - 764) <= 1);
    PCHECK(std::abs(at(color, "lumetri_color").w - 330) <= 1 && at(color, "lumetri_color").h == 822);
    auto audio = ws::preset("effect", "Audio").value();
    PCHECK(std::abs(at(audio, "audio_mixer").w - 536) <= 1 && std::abs(at(audio, "audio_meters").w - 44) <= 1);
    PCHECK(std::abs(at(audio, "essential_sound").w - 320) <= 1);
    auto captions = ws::preset("effect", "Captions and Graphics").value();
    PCHECK(std::abs(at(captions, "text").w - 380) <= 1 && at(captions, "timeline").w == 1432);
}

PTEST(workspace_follows_the_docking_board) {
    auto w = ws::preset("effect", "Editing").value();
    // A frame too narrow for the ratios: every group keeps a size a hand can use (Tools keeps its own 36).
    for (const auto& pr : w.layout(1100, 700, ws::kGutter)) {
        const ws::PanelType* t = ws::findPanelType(pr.panel);
        PCHECK(t != nullptr);
        if (t && pr.visible) PCHECK(pr.rect.w >= std::min(t->minWidth, ws::kNarrowest) && pr.rect.h >= std::min(t->minHeight, ws::kLowest));
    }
    // Gaps: 4 px bands between neighbours (2 in the monitors row, 3 in the timeline row, 1 between the rows).
    const auto gaps = w.gaps(1440, 830, ws::kGutter);
    PCHECK(gaps.size() == 6);
    for (const auto& g : gaps) PCHECK((g.horizontal ? g.rect.w : g.rect.h) == ws::kGutter);

    // Drop zones of the Program group: the centre previews a centred 44 % box (a tab), the left 26 % a band.
    ws::Rect prog{};
    for (const auto& pr : w.layout(1440, 830, ws::kGutter)) if (pr.panel == "program") prog = pr.rect;
    auto centre = w.dropTargetAt(1440, 830, prog.x + prog.w / 2, prog.y + prog.h / 2, ws::kGutter);
    PCHECK(centre && centre->zone == ws::DockZone::Center);
    PCHECK(centre && std::abs(centre->highlight.w - int(prog.w * ws::kCentrePreview)) <= 1);
    auto left = w.dropTargetAt(1440, 830, prog.x + 20, prog.y + prog.h / 2, ws::kGutter);
    PCHECK(left && left->zone == ws::DockZone::Left && std::abs(left->highlight.w - int(prog.w * ws::kEdgeZoneX)) <= 1);
    auto top = w.dropTargetAt(1440, 830, prog.x + prog.w / 2, prog.y + 20, ws::kGutter);
    PCHECK(top && top->zone == ws::DockZone::Top);
    // The frame's outer edge: across the whole height.
    auto outer = w.dropTargetAt(1440, 830, 3, 400, ws::kGutter);
    PCHECK(outer && outer->zone == ws::DockZone::OuterLeft && outer->highlight.h == 830);
    PCHECK(w.dock("effects", "", ws::DockZone::OuterLeft));
    ws::Rect fx{};
    for (const auto& pr : w.layout(1440, 830, ws::kGutter)) if (pr.panel == "effects") fx = pr.rect;
    PCHECK(fx.x == 0 && fx.h == 830);

    // Resizing: the gap follows the pointer, but no neighbour goes under its minimum; double-click equalizes.
    auto e = ws::preset("effect", "Editing").value();
    const auto g0 = e.gaps(1440, 830, ws::kGutter);
    const ws::Gap* row = nullptr;
    for (const auto& g : g0) if (g.horizontal && g.splitPath == "0" && g.index == 0) row = &g;  // Source | Program
    PCHECK(row != nullptr);
    if (row) {
        PCHECK(e.resizeTo(row->splitPath, 0, 700, 1440, 830, ws::kGutter));
        ws::Rect s1{};
        for (const auto& pr : e.layout(1440, 830, ws::kGutter)) if (pr.panel == "source") s1 = pr.rect;
        PCHECK(std::abs(s1.w - 700) <= 1);
        PCHECK(e.resizeTo(row->splitPath, 0, 50, 1440, 830, ws::kGutter));  // far left: it stops where a panel is still one
        for (const auto& pr : e.layout(1440, 830, ws::kGutter)) if (pr.panel == "source") s1 = pr.rect;
        PCHECK(s1.w == ws::kNarrowest);  // whatever the other tabs of the group would like
        PCHECK(e.equalize(row->splitPath, 0));
        ws::Rect s2{}, p2{};
        for (const auto& pr : e.layout(1440, 830, ws::kGutter)) {
            if (pr.panel == "source") s2 = pr.rect;
            if (pr.panel == "program") p2 = pr.rect;
        }
        PCHECK(std::abs(s2.w - p2.w) <= 1);
    }
    // Tabs: reorder, open next to another panel, close.
    PCHECK(e.moveTab("metadata", 0) && e.toJson().dump(0).find("\"stack\":[\"metadata\"") != std::string::npos);
    PCHECK(e.open("info", "timeline") && e.contains("info"));
    PCHECK(e.close("info") && !e.contains("info"));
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
    PCHECK(film && film->name == "FilmDraft Pro 2027" && film->wave == 1 && film->status == "active");
    PCHECK(film && !film->extensions.empty() && film->extensions.front() == ".fdproj" &&
           std::find(film->extensions.begin(), film->extensions.end(), ".qdmovie") != film->extensions.end());
    PCHECK(film && film->executable == "FilmDraft Pro/FilmDraftPro2027.exe" && film->adobeEquivalent == "Adobe Premiere Pro");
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

// The workspace through the C API, as FilmDraft Pro 2027 uses it: the caller keeps the JSON and sends it back.
#include "qassimz/draft.h"
// A panel docked beside a group takes its room from that group alone: every other panel stays where it was, to the pixel,
// at every window size. The drop used to push its neighbours when the two minimums did not fit side by side.
PTEST(workspace_docking_splits_only_the_place_it_lands_on) {
    using namespace qd::ws;
    for (const auto& [w, h] : {std::pair{1272, 640}, {1912, 1000}, {2552, 1360}, {3832, 2080}})
        for (const char* onto : {"properties", "program", "timeline", "project"})
            for (const DockZone zone : {DockZone::Left, DockZone::Right, DockZone::Top, DockZone::Bottom}) {
                auto made = preset("effect", "Editing");
                PCHECK(bool(made));
                if (!made) return;
                Workspace ws = std::move(made.value());
                std::map<std::string, Rect> before;
                std::string target;
                Rect place{};
                for (const auto& p : ws.layout(w, h, 6)) {
                    before[p.panel] = p.rect;
                    if (p.panel == onto) { target = p.stackPath; place = p.rect; }
                }
                PCHECK(ws.dock("effects", target, zone));
                for (const auto& p : ws.layout(w, h, 6)) {
                    const Rect& was = before[p.panel];
                    const bool there = was.x == place.x && was.y == place.y;  // a tab of the group it landed on
                    if (p.panel == "effects" || there) {
                        PCHECK(p.rect.x >= place.x - 1 && p.rect.y >= place.y - 1 && p.rect.x + p.rect.w <= place.x + place.w + 1 &&
                               p.rect.y + p.rect.h <= place.y + place.h + 1);
                    } else {
                        PCHECK(std::abs(p.rect.x - was.x) <= 1 && std::abs(p.rect.y - was.y) <= 1 && std::abs(p.rect.w - was.w) <= 1 &&
                               std::abs(p.rect.h - was.h) <= 1);
                    }
                }
            }
}

PTEST(workspace_bridge_methods) {
    auto call = [](const std::string& method, const std::string& params) {
        const std::string req = "{\"id\":1,\"method\":\"" + method + "\",\"params\":" + params + "}";
        auto r = Json::parse(qd_bridge_call(nullptr, req.c_str(), ""));
        return r ? r.value().at("result") : Json();
    };
    const Json first = call("workspace.layout", R"({"app":"effect","name":"Editing","width":1432,"height":822,"gutter":4})");
    PCHECK(first.at("rects").size() == 16 && first.at("gaps").size() == 6);
    bool titled = false;
    for (const auto& r : first.at("rects").asArray()) if (r.at("panel").asString() == "program") titled = r.at("title").asString() == "Program";
    PCHECK(titled);
    Json ws = Json::object();
    ws["name"] = first.at("name");
    ws["layout"] = first.at("layout");
    const std::string wsText = ws.dump(0);
    // Where a tab dropped on Program's left edge goes, then the drop.
    const Json drop = call("workspace.dropTarget", "{\"workspace\":" + wsText + R"(,"x":600,"y":200,"width":1432,"height":822,"gutter":4})");
    PCHECK(drop.at("zone").asString() == "left");
    const Json docked = call("workspace.dock", "{\"workspace\":" + wsText + ",\"panel\":\"history\",\"stack\":\"" +
                                                   drop.at("stack").asString() + R"(","zone":"left","width":1432,"height":822,"gutter":4})");
    PCHECK(docked.at("gaps").size() == 7);
    const Json closed = call("workspace.close", "{\"workspace\":" + wsText + R"(,"panel":"metadata","width":1432,"height":822,"gutter":4})");
    PCHECK(closed.at("rects").size() == 15);
    const Json panels = call("workspace.panels", R"({"app":"effect"})");
    PCHECK(panels.isArray() && panels.size() >= 30);
}

// clip.get: what Properties shows for the selected clip (motion at the playhead, opacity, blend, volume, effects).
PTEST(bridge_clip_get_for_properties) {
    qd_project* p = qd_project_new("Props");
    const qd_id seq = qd_sequence_add(p, "Sequence 01", 1920, 1080, 25, 1);
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id clip = qd_clip_add_generator(p, seq, v1, R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})",
                                             2.0, 4.0, "Matte");
    PCHECK(clip != 0);
    PCHECK(qd_clip_set_motion(p, seq, clip, "scale", 1.12, 1.12, -1, 0) == 1);
    PCHECK(qd_clip_set_motion(p, seq, clip, "opacity", 0.0, 0, 0.0, 0) == 1);  // keyframes 0 % at 0 s ...
    PCHECK(qd_clip_set_motion(p, seq, clip, "opacity", 1.0, 0, 2.0, 0) == 1);  // ... 100 % at 2 s (clip time)
    PCHECK(qd_clip_set_blend(p, seq, clip, "screen") == 1);
    const std::string req = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) +
                            "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":3.0}}";
    auto r = Json::parse(qd_bridge_call(p, req.c_str(), "project.read"));
    PCHECK(r.ok());
    if (r) {
        const Json& c = r.value().at("result");
        PCHECK(c.at("name").asString() == "Matte" && c.at("start").asNumber() == 2.0 && c.at("duration").asNumber() == 4.0);
        PCHECK(std::abs(c.at("motion").at("scale").asArray()[0].asNumber() - 1.12) < 1e-6);
        PCHECK(std::abs(c.at("motion").at("opacity").asNumber() - 0.5) < 1e-3);  // 1 s into the 2 s ramp
        PCHECK(c.at("motion").at("blend").asString() == "screen");
        PCHECK(c.at("motion").at("animated").size() == 1);
        PCHECK(c.at("keyframes").at("opacity").size() == 2 && c.at("keyframes").at("opacity").asArray()[1].asNumber() == 2.0);
    }
    // The stopwatch off: no keyframes left, the property holds the first keyframe's value (0 %).
    PCHECK(qd_clip_clear_keyframes(p, seq, clip, 0, "opacity") == 1);
    auto r2 = Json::parse(qd_bridge_call(p, req.c_str(), "project.read"));
    PCHECK(r2.ok() && r2.value().at("result").at("keyframes").at("opacity").size() == 0 &&
           std::abs(r2.value().at("result").at("motion").at("opacity").asNumber()) < 1e-6);
    PCHECK(qd_clip_clear_keyframes(p, seq, clip, 0, "nonsense") == 0);
    // History: the steps by name, how many are done; going back to a step undoes the later ones.
    auto hist = [&](const std::string& method, const std::string& params) {
        const std::string q = "{\"id\":1,\"method\":\"" + method + "\",\"params\":" + params + "}";
        return Json::parse(qd_bridge_call(p, q.c_str(), "project.read,project.write")).value().at("result");
    };
    const Json h1 = hist("history.list", "{}");
    PCHECK(h1.at("steps").size() >= 5 && h1.at("done").asInt() == int64_t(h1.at("steps").size()));
    const Json h2 = hist("history.goto", "{\"done\":1}");
    PCHECK(h2.at("done").asInt() == 1 && h2.at("steps").size() == h1.at("steps").size());
    qd_project_free(p);
}

// An id sent as a number: the engine's ids pass 2^53, where a JSON number stops being exact, so the request is refused
// with a sentence that names the parameter instead of being answered "sequence not found" for an object that is there.
PTEST(bridge_refuses_an_id_sent_as_a_number) {
    qd_project* p = qd_project_new("Ids");
    const qd_id seq = qd_sequence_add(p, "Sequence 01", 1920, 1080, 25, 1);
    PCHECK(seq != 0);
    const std::string numeric = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":4612705536289276004,\"clip\":1}}";
    auto r = Json::parse(qd_bridge_call(p, numeric.c_str(), "project.read"));
    PCHECK(r.ok());
    if (r) {
        const Json& answer = r.value();
        PCHECK(answer.at("result").isNull());
        const std::string why = answer.at("error").asString();
        PCHECK(why.find("'sequence'") != std::string::npos);
        PCHECK(why.find("2^53") != std::string::npos && why.find("strings") != std::string::npos);
    }
    // The same id as a string is read, and reaches the project: it is not found because it is not this sequence's id,
    // which is a different answer from the one above.
    const std::string asText = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" +
                               std::to_string(seq) + "\",\"clip\":\"1\"}}";
    auto r2 = Json::parse(qd_bridge_call(p, asText.c_str(), "project.read"));
    PCHECK(r2.ok());
    if (r2) PCHECK(r2.value().at("error").asString().find("2^53") == std::string::npos);
    qd_project_free(p);
}

// qd_media_waveform: the timeline's audio clips draw the file's real sound.
// The Audio Track Mixer and Essential Sound read and set through the C API what the timeline holds.
PTEST(track_levels_and_clip_audio_effects) {
    qd_project* p = qd_project_new("Mixer");
    const qd_id seq = qd_sequence_add(p, "Sequence 01", 1920, 1080, 25, 1);
    const qd_id a1 = qd_track_add(p, seq, QD_TRACK_AUDIO);
    PCHECK(qd_track_set_level(p, seq, a1, "volume", -6.5) == 1);
    PCHECK(qd_track_set_level(p, seq, a1, "pan", 2.0) == 1);  // held to the right end
    PCHECK(qd_track_set_level(p, seq, a1, "nonsense", 1) == 0);
    PCHECK(qd_track_set(p, seq, a1, "solo", 1) == 1);
    const std::string tl = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}";
    auto r = Json::parse(qd_bridge_call(p, tl.c_str(), "project.read"));
    PCHECK(r.ok());
    if (r) {
        const Json& t = r.value().at("result").at("audioTracks").asArray()[0];
        PCHECK(std::abs(t.at("volumeDb").asNumber() + 6.5) < 1e-6 && t.at("pan").asNumber() == 1.0 && t.at("solo").asBool());
    }
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id clip = qd_clip_add_generator(p, seq, v1, R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})",
                                             0.0, 2.0, "Matte");
    const qd_id fx = qd_audio_effect_add(p, seq, v1, clip, "afx.highpass");
    PCHECK(fx != 0);
    PCHECK(qd_audio_effect_set(p, seq, v1, clip, fx, "frequency", 120.0, -1) == 1);
    const std::string cg = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" +
                           std::to_string(clip) + "\",\"time\":0}}";
    auto c = Json::parse(qd_bridge_call(p, cg.c_str(), "project.read"));
    PCHECK(c.ok());
    if (c) {
        const Json& afx = c.value().at("result").at("audioEffects");
        PCHECK(afx.size() == 1 && afx.asArray()[0].at("type").asString() == "afx.highpass" &&
               std::abs(afx.asArray()[0].at("params").at("frequency").asNumber() - 120.0) < 1e-3);
    }
    qd_project_free(p);
}

// Keyframe interpolation and removal (board Keyframes: Effect Controls' right-click), reported by clip.get.
PTEST(keyframe_kinds_set_and_removed) {
    qd_project* p = qd_project_new("Keys");
    const qd_id seq = qd_sequence_add(p, "S", 1920, 1080, 25, 1);
    const qd_id v = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id c = qd_clip_add_generator(p, seq, v, R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})", 0.0, 4.0, "M");
    PCHECK(qd_clip_set_motion(p, seq, c, "opacity", 1.0, 0, 0.0, 0) == 1);
    PCHECK(qd_clip_set_motion(p, seq, c, "opacity", 0.0, 0, 2.0, 0) == 1);
    PCHECK(qd_keyframe_set_kind(p, seq, c, 0, "opacity", 0.01, 4) == 1);   // within half a frame: the first keyframe
    PCHECK(qd_keyframe_set_kind(p, seq, c, 0, "opacity", 1.0, 4) == 0);    // no keyframe there
    PCHECK(qd_keyframe_set_kind(p, seq, c, 0, "opacity", 2.0, 5) == 1);
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" +
                          std::to_string(c) + "\",\"time\":1}}";
    auto r = Json::parse(qd_bridge_call(p, q.c_str(), "project.read"));
    PCHECK(r.ok());
    if (r) {
        const Json& kinds = r.value().at("result").at("keyframeKinds").at("opacity");
        PCHECK(kinds.size() == 2 && kinds.asArray()[0].asNumber() == 4 && kinds.asArray()[1].asNumber() == 5);
        // hold: the value stays 1 until the next keyframe
        PCHECK(std::abs(r.value().at("result").at("motion").at("opacity").asNumber() - 1.0) < 1e-6);
    }
    PCHECK(qd_keyframe_remove(p, seq, c, 0, "opacity", 2.0) == 1);
    PCHECK(qd_undo(p) == 1);  // undoable
    qd_project_free(p);
}

// Sign-in gate (engine/src/account): what the app may do with the session it holds.
PTEST(account_gate_and_session_check) {
    const long long now = 1800000000, day = 86400;
    PCHECK(qd_account_gate(0, 0, now, 0, 0, 0) == 1);                          // no session: sign in
    PCHECK(qd_account_gate(now - 3600, 0, now, 0, 0, 0) == 0);                 // fresh: open
    PCHECK(qd_account_gate(now - 8 * day, 0, now, 0, 0, 0) == 2);              // more than 7 days: check in
    PCHECK(qd_account_gate(now - 6 * day, 0, now, 0, 0, 0) == 0);
    // the computer's clock behind the server's (battery, dual boot, set after installing): no time passed, open
    PCHECK(qd_account_gate(now + 3 * 3600, 0, now, 0, 0, 0) == 0);
    PCHECK(qd_account_gate(now + 400 * day, 0, now, 0, 0, 0) == 0);
    // setting the clock back gains nothing: the latest time shown (high water) still counts
    PCHECK(qd_account_gate(now - 8 * day, 0, now - 7 * day, now, 0, 0) == 2);
    PCHECK(qd_account_gate(now - 3600, 0, now, now, now, 0) == 1);             // an older session put back: not accepted
    PCHECK(qd_account_gate(now - 3600, 1, now, 0, 0, 0) == 3);                 // banned by the server
    PCHECK(qd_account_gate(0, 0, now, 0, 0, 1) == 3);                          // this computer is banned
    auto bad = Json::parse(qd_account_session_json("not json", ""));
    PCHECK(bad && !bad.value().at("ok").asBool());
    const std::string sig(88, 'A');  // 64 zero bytes in base64
    auto unsigned_ = Json::parse(qd_account_session_json(R"({"user":"u","device":"d","issued":5})", (sig.substr(0, 86) + "==").c_str()));
    PCHECK(unsigned_ && !unsigned_.value().at("ok").asBool());
    char id[80] = {};
    if (qd_account_device_id(id, int(sizeof id)) == 1) PCHECK(std::string(id).size() == 64);
}

PTEST(media_waveform_peaks) {
    namespace fs = std::filesystem;
    const fs::path wav = fs::temp_directory_path() / "qd_waveform_test.wav";
    {   // 1 s of a 440 Hz tone at half scale, then 1 s of silence: 16-bit mono 8 kHz PCM.
        const int rate = 8000, n = 2 * rate;
        std::ofstream f(wav, std::ios::binary);
        auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        f.write("RIFF", 4); u32(36 + n * 2); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
        f.write("data", 4); u32(n * 2);
        for (int i = 0; i < n; ++i) u16(uint16_t(int16_t(i < rate ? 16383 * std::sin(2 * 3.14159265 * 440 * i / rate) : 0)));
    }
    const std::string path = wav.string();
    const int count = qd_media_waveform(path.c_str(), 10, nullptr, 0);
    PCHECK(count == 20);
    std::vector<float> peaks(std::size_t(std::max(count, 0)));
    PCHECK(qd_media_waveform(path.c_str(), 10, peaks.data(), count) == count);
    if (count == 20) {
        PCHECK(peaks[3] > 0.45f && peaks[3] < 0.55f);  // the tone
        PCHECK(peaks[15] < 0.01f);                      // the silence
    }
    PCHECK(qd_media_waveform("no-such-file.wav", 10, nullptr, 0) == 0);
}

// Multi-camera (board Multicam): angles are stacked video tracks; switching cuts them and shows one angle.
PTEST(multicam_switch_angle_cuts_and_shows_one_angle) {
    qd_project* p = qd_project_new("Multicam");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1);
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO), v2 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    auto solid = [](const char* rgba) {
        return std::string(R"({"nodes":[{"type":"source.solid","id":"7","params":{"color":{"value":)") + rgba + R"(}}}],"connections":[],"output":"7"})";
    };
    const qd_id a = qd_clip_add_generator(p, seq, v1, solid("[1,0,0,1]").c_str(), 0.0, 8.0, "Wide");
    const qd_id b = qd_clip_add_generator(p, seq, v2, solid("[0,0,1,1]").c_str(), 0.0, 8.0, "Karim");
    PCHECK(a && b);
    const qd_id angles[] = {v1, v2};
    PCHECK(qd_sequence_switch_angle(p, seq, angles, 2, v1, 0.0) == 1);  // angle 1 from the start
    PCHECK(qd_sequence_switch_angle(p, seq, angles, 2, v2, 4.0) == 1);  // angle 2 from 4 s
    std::vector<std::uint8_t> px(320 * 180 * 4);
    int w = 0, h = 0;
    auto centre = [&](double t) {
        PCHECK(qd_render_frame(p, seq, t, 1.0f, px.data(), 320 * 4, &w, &h) == 1);
        return std::array<int, 3>{px[(90 * 320 + 160) * 4], px[(90 * 320 + 160) * 4 + 1], px[(90 * 320 + 160) * 4 + 2]};
    };
    const auto before = centre(2.0), after = centre(6.0);
    PCHECK(before[0] > 200 && before[2] < 50);  // red: angle 1 (angle 2 above it is disabled)
    PCHECK(after[2] > 200 && after[0] < 50);    // blue: angle 2
    // switching back to angle 1 at 2 s lasts only until the cut at 4 s
    PCHECK(qd_sequence_switch_angle(p, seq, angles, 2, v1, 2.0) == 1);
    PCHECK(centre(3.0)[0] > 200 && centre(6.0)[2] > 200);
    // each angle alone, whatever is enabled: angle 2 at 3 s is blue though disabled there
    PCHECK(qd_render_track_frame(p, seq, v2, 3.0, 1.0f, px.data(), 320 * 4, &w, &h) == 1);
    PCHECK(px[(90 * 320 + 160) * 4 + 2] > 200 && px[(90 * 320 + 160) * 4] < 50);
    PCHECK(qd_render_track_frame(p, seq, v1, 6.0, 1.0f, px.data(), 320 * 4, &w, &h) == 1);
    PCHECK(px[(90 * 320 + 160) * 4] > 200);
    PCHECK(qd_sequence_switch_angle(p, seq, angles, 2, 12345, 1.0) == 0);  // not an angle
    // Without a cut the whole shot changes: from the edit at 4 s to the end, and no clip more.
    const auto clipsNow = [&] { return qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}").c_str(), "project.read")).value().at("result").at("videoTracks").asArray().at(0).at("clips").size(); };
    const auto had = clipsNow();
    PCHECK(qd_sequence_set_angle(p, seq, angles, 2, v1, 6.5) == 1);
    PCHECK(clipsNow() == had);
    PCHECK(centre(4.2)[0] > 200 && centre(7.5)[0] > 200);
    PCHECK(qd_undo(p) == 1);
    PCHECK(qd_undo(p) == 1);  // one step: the last switch, and only that one
    {
        // Angle 1 from 0 s is back at 3 s (the switch at 2 s is gone), and the cut to angle 2 at 4 s is still there.
        const auto mid = centre(3.0), late = centre(6.0);
        PCHECK(mid[0] > 200 && mid[2] < 50);
        PCHECK(late[2] > 200 && late[0] < 50);
    }
    PCHECK(qd_undo(p) == 1);  // the step before it: the cut to angle 2 at 4 s goes too
    {
        const auto late = centre(6.0);
        PCHECK(late[0] > 200 && late[2] < 50);
    }
    qd_project_free(p);
}

PTEST(track_remove_takes_an_empty_track_and_refuses_a_full_one) {
    // qd_track_remove exists so a sequence can be built with exactly the tracks it needs (a multicam sequence has one
    // video track per angle). It refuses a track that still holds clips rather than removing them with it, and undo
    // puts the track back.
    qd_project* p = qd_project_new("Tracks");
    const qd_id seq = qd_sequence_add(p, "Sequence 01", 1920, 1080, 25, 1);
    PCHECK(seq != 0);
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id v2 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    PCHECK(v1 != 0 && v2 != 0);
    const qd_id clip = qd_clip_add_generator(p, seq, v1, R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})",
                                             0.0, 2.0, "Matte");
    PCHECK(clip != 0);
    const auto trackCount = [&](const char* key) {
        auto r = Json::parse(qd_sequence_tracks_json(p, seq));
        int n = 0;
        if (r)
            for (const Json& t : r.value().asArray())
                if (t.at("kind").asString() == key) ++n;
        return n;
    };
    const int videosBefore = trackCount("video");
    // The empty one goes.
    PCHECK(qd_track_remove(p, seq, v2) == 1);
    PCHECK(trackCount("video") == videosBefore - 1);
    // The one with a clip on it does not, and says why.
    PCHECK(qd_track_remove(p, seq, v1) == 0);
    PCHECK(std::string(qd_last_error()).find("not empty") != std::string::npos);
    PCHECK(trackCount("video") == videosBefore - 1);
    // Undo puts it back where it was.
    PCHECK(qd_undo(p) == 1);
    PCHECK(trackCount("video") == videosBefore);
    qd_project_free(p);
}

// Frame Hold Options (board ClipDialogs): the nested clip shows red for its first second and blue after; held
// at 0.5 s it stays red at 1.5 s, saved and loaded with the project; released, blue comes back.
PTEST(frame_hold_options_hold_one_frame_for_the_whole_clip) {
    namespace fs = std::filesystem;
    qd_project* p = qd_project_new("Hold");
    const qd_id inner = qd_sequence_add(p, "Inner", 64, 36, 25, 1);
    const qd_id iv = qd_track_add(p, inner, QD_TRACK_VIDEO);
    auto solid = [](const char* rgba) {
        return std::string(R"({"nodes":[{"type":"source.solid","id":"7","params":{"color":{"value":)") + rgba + R"(}}}],"connections":[],"output":"7"})";
    };
    PCHECK(qd_clip_add_generator(p, inner, iv, solid("[1,0,0,1]").c_str(), 0.0, 1.0, "Red") != 0);
    PCHECK(qd_clip_add_generator(p, inner, iv, solid("[0,0,1,1]").c_str(), 1.0, 1.0, "Blue") != 0);
    const qd_id outer = qd_sequence_add(p, "Outer", 64, 36, 25, 1);
    const qd_id ov = qd_track_add(p, outer, QD_TRACK_VIDEO);
    const qd_id nested = qd_clip_add_nested(p, outer, ov, inner, 0.0);
    PCHECK(nested != 0);
    std::vector<std::uint8_t> px(64 * 36 * 4);
    int w = 0, h = 0;
    auto centre = [&](qd_project* q, double t) {
        PCHECK(qd_render_frame(q, outer, t, 1.0f, px.data(), 64 * 4, &w, &h) == 1);
        return std::array<int, 3>{px[(18 * 64 + 32) * 4], px[(18 * 64 + 32) * 4 + 1], px[(18 * 64 + 32) * 4 + 2]};
    };
    PCHECK(centre(p, 1.5)[2] > 200);                                 // blue before the hold
    PCHECK(qd_clip_set_frame_hold(p, outer, nested, 1, 0.5, 0) == 1);
    PCHECK(centre(p, 1.5)[0] > 200 && centre(p, 1.5)[2] < 50);      // red: held
    PCHECK(qd_clip_set_frame_hold(p, outer, nested, 1, 5.0, 0) == 0);  // not in the clip
    const fs::path file = fs::temp_directory_path() / "qd_frame_hold.fdproj";
    PCHECK(qd_project_save(p, file.string().c_str(), QD_DOC_MOVIE, 0) == 1);
    if (qd_project* back = qd_project_open(file.string().c_str())) {
        PCHECK(centre(back, 1.5)[0] > 200);                          // the hold is saved with the project
        qd_project_free(back);
    } else {
        PCHECK(false);
    }
    PCHECK(qd_clip_set_frame_hold(p, outer, nested, 0, 0, 0) == 1);
    PCHECK(centre(p, 1.5)[2] > 200);                                 // released
    PCHECK(qd_undo(p) == 1 && centre(p, 1.5)[0] > 200);              // one undo step brings the hold back
    qd_project_free(p);
}

// Synchronize (board ClipDialogs): by clip end, by clip marker, and by sound - the second WAV has the same
// clicks 370 ms later, so it moves 370 ms earlier than the reference.
PTEST(synchronize_lines_clips_up_by_ends_markers_and_sound) {
    namespace fs = std::filesystem;
    const fs::path a = fs::temp_directory_path() / "qd_sync_a.wav", b = fs::temp_directory_path() / "qd_sync_b.wav";
    auto wav = [](const fs::path& path, int delayMs) {  // 4 s, 8 kHz mono: five clicks of noise at uneven times
        const int rate = 8000, n = 4 * rate;
        std::vector<std::int16_t> s(std::size_t(n), 0);
        unsigned seed = 7;
        for (int at : {300, 900, 1650, 2100, 3050}) {
            const int from = (at + delayMs) * rate / 1000;
            for (int i = 0; i < 400 && from + i < n; ++i) {
                seed = seed * 1103515245u + 12345u;
                s[std::size_t(from + i)] = std::int16_t(int((seed >> 16) % 20000) - 10000);
            }
        }
        std::ofstream f(path, std::ios::binary);
        auto u32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        f.write("RIFF", 4); u32(36 + n * 2); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
        f.write("data", 4); u32(n * 2);
        f.write(reinterpret_cast<const char*>(s.data()), std::streamsize(s.size() * 2));
    };
    wav(a, 0);
    wav(b, 370);
    qd_project* p = qd_project_new("Sync");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1);
    const qd_id a1 = qd_track_add(p, seq, QD_TRACK_AUDIO), a2 = qd_track_add(p, seq, QD_TRACK_AUDIO);
    const qd_id ca = qd_clip_add_media(p, seq, a1, a.string().c_str(), 2.0, 0.0, 0.0);
    const qd_id cb = qd_clip_add_media(p, seq, a2, b.string().c_str(), 2.0, 0.0, 3.0);
    PCHECK(ca && cb);
    auto startOf = [&](qd_id c) {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" +
                              std::to_string(c) + "\",\"time\":0}}";
        auto r = Json::parse(qd_bridge_call(p, q.c_str(), "project.read"));
        return r ? r.value().at("result").at("start").asNumber() : -1.0;
    };
    const qd_id both[] = {ca, cb};
    PCHECK(qd_clips_synchronize(p, seq, both, 1, 0) == 0);     // one clip is not enough
    PCHECK(qd_clips_synchronize(p, seq, both, 2, 1) == 1);     // ends: B (3 s) ends where A (4 s) ends
    PCHECK(std::abs(startOf(cb) - 3.0) < 1e-6);
    PCHECK(qd_clips_synchronize(p, seq, both, 2, 2) == 0);     // no clip markers yet
    PCHECK(qd_marker_add(p, seq, ca, R"({"time":1.0})") != 0);
    PCHECK(qd_marker_add(p, seq, cb, R"({"time":0.5})") != 0);
    PCHECK(qd_clips_synchronize(p, seq, both, 2, 2) == 1);     // markers: B's 0.5 s on A's 1.0 s
    PCHECK(std::abs(startOf(cb) - 2.5) < 1e-6);
    PCHECK(qd_clips_synchronize(p, seq, both, 2, 3) == 1);     // sound
    PCHECK(std::abs(startOf(cb) - (2.0 - 0.37)) < 0.005);
    PCHECK(std::abs(startOf(ca) - 2.0) < 1e-9);                // the reference stays
    PCHECK(qd_undo(p) == 1 && std::abs(startOf(cb) - 2.5) < 1e-6);
    qd_project_free(p);
}

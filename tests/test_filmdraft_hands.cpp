// FilmDraft Pro 2027 worked with the mouse, as a person works: panels carried by their tabs, dividers, clips on the
// timeline. The screen is painted and the pointer is pressed, moved and released at the places the paint put things.
#include <algorithm>
#include <cmath>
#include <thread>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <mutex>

#include "Editor.h"
#include "Style.h"
#include "TimeCode.h"
#include "../apps/shared/Curve.h"
#include "draftui/Canvas.h"
#include "qd/audio/AudioBuffer.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define FTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define FCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
namespace fs = std::filesystem;

struct FakeHost : fd::Host {
    std::string dir;
    std::vector<std::string> answers;  // what the popup menus answer, in order
    int invalidations = 0;
    explicit FakeHost(std::string d) : dir(std::move(d)) {}
    // the account server, as the tests want it to answer
    fd::HttpReply serverReply{0, {}, "offline"};
    std::vector<std::string> requests;
    fd::HttpReply http(const std::string& method, const std::string& url, const std::string& body, const std::string&) override {
        requests.push_back(method + " " + url + " " + body);
        return serverReply;
    }
    void invalidate() override { ++invalidations; }
    // The tests have no window to paint: a click step asks for a frame and is told there is none.
    int paintNowCalls = 0;
    bool paintNow() override {
        ++paintNowCalls;
        return false;
    }
    std::vector<std::string> opened;  // the pages asked for
    void openUrl(const std::string& url) override { opened.push_back(url); }
    std::string popupMenu(const std::vector<draftui::MenuItem>& items, float, float, int) override {
        if (answers.empty()) return {};
        std::string a = answers.front();
        answers.erase(answers.begin());
        if (!a.starts_with('=')) return a;
        for (const auto& it : items)  // "=Label": the row that says so
            if (it.label == a.substr(1)) return it.command.empty() ? it.label : it.command;
        return {};
    }
    void setCursor(fd::Cursor) override {}
    void capture(bool) override {}
    std::vector<std::string> openFiles(const std::string&, const std::vector<fd::FileType>&, bool) override { return std::exchange(opens, {}); }
    std::vector<std::string> opens;    // what the next open dialog answers
    std::vector<std::string> revealed;
    std::string saveFile(const std::string&, const std::vector<fd::FileType>&, const std::string&, const std::string&) override { return saveTo; }
    std::string saveTo;              // what the save dialog answers
    std::string copied;
    std::vector<std::string> raised;
    void raisePanel(const std::string& panel) override { raised.push_back(panel); }
    std::vector<Screen> monitors;
    std::vector<Screen> screens() override { return monitors; }
    void copyText(const std::string& text) override { copied = text; }
    std::string clipboardText() override { return copied; }
    int answer = 1;                  // what ask() answers
    std::vector<std::string> asks;  // every dialog the interface put in front of the person, in order
    int ask(const std::string& title, const std::string& message, int, const std::vector<std::string>&) override {
        asks.push_back(title + ": " + message);
        return answer;
    }
    void about() override {}
    // Inline by default; `queued` keeps them for pump(), as the window's own message queue does.
    bool queued = false;
    std::mutex postedMutex;
    std::vector<std::function<void()>> posted;
    void post(std::function<void()> fn) override {
        if (!queued) { fn(); return; }
        std::lock_guard lock(postedMutex);
        posted.push_back(std::move(fn));
    }
    void pump() {
        std::vector<std::function<void()>> now;
        {
            std::lock_guard lock(postedMutex);
            now.swap(posted);
        }
        for (auto& fn : now) fn();
    }
    int quits = 0;
    void quit() override { ++quits; }
    void reveal(const std::string& path) override { revealed.push_back(path); }
    std::string settingsDir() override { return dir; }
    std::string chooseFolder(const std::string&, const std::string&) override { return {}; }
    std::string documentsDir() override { return dir; }
};

fd::Paths paths() {
    fd::Paths p;
    p.fonts = QD_DRAFTUI_FONTS;
    p.menus = QD_FILMDRAFT2027_MENUS;
    p.tokens = QD_FILMDRAFT2027_TOKENS;
    p.icons = std::string(QD_SOURCE_DIR) + "/draftui/icons";
    p.boards = std::string(QD_SOURCE_DIR) + "/draftui/boards";
    return p;
}

std::string freshDir(const char* name) {
    const fs::path d = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d.string();
}

constexpr unsigned kCtrl = fd::ModCtrl, kAlt = fd::ModAlt, kShift = fd::ModShift;

struct Span { double start = -1, length = -1; };

// Three two-second clips side by side on V1, and a way to read where they are.
struct Cut {
    FakeHost host;
    fd::Editor ed;
    qd_id seq = 0, v = 0, a = 0, b = 0, c = 0;
    explicit Cut(const char* name) : host(freshDir(name)), ed(host, paths()) {
        std::string err;
        FCHECK(ed.load(err));
        FCHECK(ed.newProject());
        qd_project* p = ed.projectForTests();
        seq = ed.sequenceForTests();
        const auto tracks = qd::Json::parse(qd_sequence_tracks_json(p, seq)).value();
        for (const auto& t : tracks.asArray())
            if (!v && t.at("kind").asString() == "video") v = qd_id(std::stoull(t.at("id").asString()));
        FCHECK(v != 0);
        const char* g = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";
        a = qd_clip_add_generator(p, seq, v, g, 0.0, 2.0, "A");
        b = qd_clip_add_generator(p, seq, v, g, 2.0, 2.0, "B");
        c = qd_clip_add_generator(p, seq, v, g, 4.0, 2.0, "C");
        FCHECK(a && b && c);
        ed.refreshForTests();
    }
    Span at(qd_id clip) {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" +
                              std::to_string(clip) + "\",\"time\":0}}";
        const auto r = qd::Json::parse(qd_bridge_call(ed.projectForTests(), q.c_str(), "project.read"));
        if (!r || !r.value().at("result").isObject()) return {};
        return {r.value().at("result").at("start").asNumber(), r.value().at("result").at("duration").asNumber()};
    }
};
bool near(double x, double y) { return std::fabs(x - y) < 1e-3; }
bool is(const Span& s, double start, double length) { return near(s.start, start) && near(s.length, length); }

// The editor on a 1440 x 900 screen. `ready` is false where there is no canvas to paint on (Linux in CI).
struct Desk : Cut {
    std::unique_ptr<draftui::Canvas> canvas;
    bool ready = false;
    explicit Desk(const char* name) : Cut(name) {
        auto c = draftui::Canvas::create(1440, 900, draftui::Scale(1.0f));
        if (!c) return;
        canvas = std::move(c.value());
        ready = canvas->loadFonts(QD_DRAFTUI_FONTS).ok();
        paint();
    }
    void paint() {
        ed.settleForTests();
        canvas->begin();
        ed.paint(*canvas, 1440, 900);
        FCHECK(canvas->end().ok());
    }
    draftui::Rect group(const std::string& panel) {
        for (const auto& g : ed.groups())
            if (std::find(g.panels.begin(), g.panels.end(), panel) != g.panels.end()) return g.r;
        return {};
    }
    std::vector<std::string> tabsOf(const std::string& panel) {
        for (const auto& g : ed.groups())
            if (std::find(g.panels.begin(), g.panels.end(), panel) != g.panels.end()) return g.panels;
        return {};
    }
    std::pair<float, float> spot(const std::string& hit) {
        float x = -1, y = -1;
        // What lies on the picture is there once the picture is, and a busy computer may still be making it.
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!ed.controlPoint(hit, &x, &y) && canvas && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            paint();
        }
        if (!ed.controlPoint(hit, &x, &y)) std::printf("  not there: %s\n", hit.c_str());
        FCHECK(ed.controlPoint(hit, &x, &y));
        return {x, y};
    }
    void drag(float x0, float y0, float x1, float y1, unsigned mods = 0) {
        ed.mouseMove(x0, y0, mods, false);
        ed.mouseDown(x0, y0, 0, false, mods);
        for (int i = 1; i <= 8; ++i) ed.mouseMove(x0 + (x1 - x0) * float(i) / 8, y0 + (y1 - y0) * float(i) / 8, mods, true);
        paint();
        ed.mouseUp(x1, y1, 0);
        paint();
        if (std::getenv("HANDS")) {
            std::printf("drag %.0f,%.0f > %.0f,%.0f tool %s:", x0, y0, x1, y1, ed.toolForTests().c_str());
            for (qd_id id : {a, b, c}) std::printf(" %.3f+%.3f", at(id).start, at(id).length);
            for (const auto& q : host.asks) std::printf(" ASK %s", q.c_str());
            std::printf(" clips %zu\n", ed.clipCountForTests());
        }
    }
};
std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += x + " ";
    return s;
}
}  // namespace

FTEST(filmdraft_tabs_are_put_in_any_order_and_into_any_group) {
    Desk d("fd_hand_tabs");
    if (!d.ready) return;
    const auto before = d.tabsOf("project");
    FCHECK(before.size() >= 3 && before[0] == "project" && before[1] == "media_browser");
    // the first tab to after the second
    auto [px, py] = d.spot("tab:project");
    auto [mx, my] = d.spot("tab:media_browser");
    d.drag(px, py, mx, my);
    auto now = d.tabsOf("project");
    FCHECK(now.size() == before.size() && now[0] == "media_browser" && now[1] == "project");
    // onto another group's tab row: a tab there, first in it
    const auto props = d.group("properties");
    std::tie(px, py) = d.spot("tab:project");
    d.drag(px, py, props.x + 12, props.y + 12);
    now = d.tabsOf("project");
    FCHECK(!now.empty() && now[0] == "project" && std::find(now.begin(), now.end(), "properties") != now.end());
    // a click on a tab that slips by two pixels moves nothing
    const std::string same = joined(now);
    std::tie(px, py) = d.spot("tab:project");
    d.drag(px, py, px + 2, py + 1);
    FCHECK(joined(d.tabsOf("project")) == same);
}

FTEST(filmdraft_a_group_is_carried_whole_by_its_tab_row) {
    Desk d("fd_hand_group");
    if (!d.ready) return;
    const auto tabs = d.tabsOf("project");
    const auto r = d.group("project"), prog = d.group("program"), tl = d.group("timeline");
    // the free end of the row, before the overflow arrows
    d.drag(r.right() - 37, r.y + 3, prog.x + 20, prog.y + prog.h / 2);
    FCHECK(joined(d.tabsOf("project")) == joined(tabs));
    const auto moved = d.group("project"), beside = d.group("program");
    FCHECK(std::fabs(moved.y - beside.y) < 1 && moved.right() < beside.x);
    FCHECK(std::fabs(moved.right() + fd::S::panelGutter - beside.x) < 2 && std::fabs(beside.right() - prog.right()) < 2);  // inside the old place
    FCHECK(d.group("timeline").h == tl.h);
}

FTEST(filmdraft_dividers_meet_and_move_together) {
    Desk d("fd_hand_corner");
    if (!d.ready) return;
    const auto src = d.group("source"), prog = d.group("program");
    const float x = (src.right() + prog.x) / 2, y = src.bottom() + 4;
    d.drag(x, y, x - 60, y - 50);
    const auto s2 = d.group("source"), p2 = d.group("program");
    FCHECK(std::fabs(s2.right() - (src.right() - 60)) < 5 && std::fabs(p2.x - (prog.x - 60)) < 5);
    FCHECK(std::fabs(s2.bottom() - (src.bottom() - 50)) < 5);
    // the wheel over a tab row goes through the tabs
    const auto r = d.group("source");
    d.ed.wheel(r.x + 20, r.y + 10, -1, 0);
    d.paint();
    float hx, hy;
    FCHECK(d.ed.controlPoint("tabmenu:effect_controls", &hx, &hy));
}

FTEST(filmdraft_a_workspace_is_saved_reset_and_locked) {
    Desk d("fd_hand_saved");
    if (!d.ready) return;
    const std::string first = joined(d.tabsOf("project"));
    auto [px, py] = d.spot("tab:project");
    auto [mx, my] = d.spot("tab:media_browser");
    d.drag(px, py, mx + 45, my);
    const std::string mine = joined(d.tabsOf("project"));
    FCHECK(mine != first);
    d.ed.command("Reset to Saved Layout");
    d.paint();
    FCHECK(joined(d.tabsOf("project")) == first);
    // saved: reset goes back to what was saved
    std::tie(px, py) = d.spot("tab:project");
    std::tie(mx, my) = d.spot("tab:media_browser");
    d.drag(px, py, mx + 45, my);
    d.ed.command("Save Changes to this Workspace");
    std::tie(px, py) = d.spot("tab:project");
    const auto props = d.group("properties");
    d.drag(px, py, props.x + 12, props.y + 12);
    d.ed.command("Reset to Saved Layout");
    d.paint();
    FCHECK(joined(d.tabsOf("project")) == mine);
    // locked: the same drag moves nothing, and neither does a divider
    d.ed.command("Lock Workspace");
    d.paint();
    std::tie(px, py) = d.spot("tab:project");
    d.drag(px, py, props.x + 12, props.y + 12);
    FCHECK(joined(d.tabsOf("project")) == mine);
    const auto src = d.group("source");
    d.drag(src.right() + 4, src.y + 100, src.right() - 80, src.y + 100);
    FCHECK(d.group("source").w == src.w);
    d.ed.command("Lock Workspace");
}

FTEST(filmdraft_clips_are_moved_trimmed_and_rolled_by_hand) {
    Desk d("fd_hand_clips");
    if (!d.ready) return;
    for (int i = 0; i < 4; ++i) d.ed.key(fd::KeyPlus, 0);
    d.paint();
    const float x0 = d.ed.timeXForTests(0), sec = d.ed.timeXForTests(1) - x0, y = d.ed.trackYForTests(d.v);
    // the end of C pulled out by a second leaves the others alone
    d.drag(x0 + 6 * sec - 3, y, x0 + 7 * sec - 3, y);
    FCHECK(is(d.at(d.c), 4, 3) && is(d.at(d.b), 2, 2));
    d.ed.key('Z', fd::ModCtrl);
    d.paint();
    // the end of A cannot be pulled over B
    d.drag(x0 + 2 * sec - 3, y, x0 + 3 * sec, y);
    FCHECK(is(d.at(d.a), 0, 2) && is(d.at(d.b), 2, 2));
    // with Ctrl it ripples: A longer, B and C later
    d.drag(x0 + 2 * sec - 4, y, x0 + 3 * sec - 4, y, fd::ModCtrl);
    FCHECK(is(d.at(d.a), 0, 3) && is(d.at(d.b), 3, 2) && is(d.at(d.c), 5, 2));
    d.ed.key('Z', fd::ModCtrl);
    d.paint();
    // the Rolling Edit tool moves the cut between B and C
    d.ed.key('N', 0);
    d.drag(x0 + 4 * sec + 2, y, x0 + 3 * sec + 2, y);
    FCHECK(is(d.at(d.b), 2, 1) && is(d.at(d.c), 3, 3));
    d.ed.key('Z', fd::ModCtrl);
    d.ed.key('V', 0);
    d.paint();
    // moved past the end, off its track's end, and snapped nowhere: C to 8 s
    d.drag(x0 + 5 * sec, y, x0 + 9 * sec, y);
    FCHECK(is(d.at(d.c), 8, 2));
}

FTEST(filmdraft_clips_change_track_and_are_chosen_with_a_rectangle) {
    Desk d("fd_hand_tracks");
    if (!d.ready) return;
    const qd_id v2 = d.ed.trackForTests("V2");
    FCHECK(v2 != 0);
    const float x0 = d.ed.timeXForTests(0), sec = d.ed.timeXForTests(1) - x0;
    const float y = d.ed.trackYForTests(d.v), y2 = d.ed.trackYForTests(v2);
    d.drag(x0 + 5 * sec, y, x0 + 5 * sec, y2);
    FCHECK(is(d.at(d.c), 4, 2));
    FCHECK(d.ed.trackOfForTests(d.c) == v2);
    // a rectangle over A and B, then both a second later: they keep their lengths and their order
    d.drag(x0 + 8 * sec, y - 4, x0 + 0.5f * sec, y + 6);
    d.drag(x0 + 1 * sec, y, x0 + 2 * sec, y);
    FCHECK(is(d.at(d.a), 1, 2) && is(d.at(d.b), 3, 2) && is(d.at(d.c), 4, 2));
    // Alt makes a copy and leaves the clip where it was
    const std::size_t n = d.ed.clipCountForTests();
    d.ed.selectForTests({});
    d.drag(x0 + 2 * sec, y, x0 + 8 * sec, y, fd::ModAlt);
    FCHECK(d.ed.clipCountForTests() == n + 1 && is(d.at(d.a), 1, 2));
}

FTEST(filmdraft_the_zoom_handles_keep_the_other_end) {
    Desk d("fd_hand_zoom");
    if (!d.ready) return;
    const float x0 = d.ed.timeXForTests(0), sec = d.ed.timeXForTests(1) - x0;
    auto [hx, hy] = d.spot("tl:hright");
    d.drag(hx, hy, hx - 200, hy);
    FCHECK(std::fabs(d.ed.timeXForTests(0) - x0) < 1);
    FCHECK(d.ed.timeXForTests(1) - d.ed.timeXForTests(0) > sec * 1.2f);
    const float t0 = d.ed.trackHeightForTests(d.v);
    auto [vx, vy] = d.spot("tl:vtop");
    d.drag(vx, vy, vx, vy + 60);
    FCHECK(std::fabs(d.ed.trackHeightForTests(d.v) - 2 * t0) < 2);
}

// The settings of Preferences that nobody read until now: each changes what the hand does.
FTEST(filmdraft_preferences_change_what_the_hand_does) {
    Desk d("fd_hand_prefs_act");
    if (!d.ready) return;
    const auto prefs = [&](const std::string& text) {
        std::ofstream(fs::path(d.host.settingsDir()) / "preferences.json") << text;
        d.ed.reloadPrefsForTests();
        d.paint();
    };
    prefs(R"({"Playback/Step forward / back many frames": "7", "General/First run": "done"})");
    d.ed.seekForTests(1);
    d.ed.key(fd::KeyRight, fd::ModShift);
    d.ed.tick();
    FCHECK(std::fabs(d.ed.positionForTests() - 1 - 7 / 25.0) < 0.005);
    // the edge of a clip ripples by itself, and Ctrl gives the plain trim
    prefs(R"({"Trim/Allow selection tool to choose Roll and Ripple trims without modifier key": true, "General/First run": "done"})");
    const double after = d.at(d.b).start;
    const float x = d.ed.timeXForTests(d.at(d.a).start + d.at(d.a).length) - 4, y = d.ed.clipPointForTests(d.a).second;
    d.drag(x, y, x - 40, y);
    FCHECK(d.at(d.b).start < after - 0.05);
    // the wheel goes through the tracks, and Ctrl with it through the time
    prefs(R"({"Timeline/Mouse scrolling": "Vertical", "General/First run": "done"})");
    const float zero = d.ed.timeXForTests(0);
    d.ed.wheel(d.ed.timeXForTests(1), y, -1, 0);
    d.paint();
    FCHECK(std::fabs(d.ed.timeXForTests(0) - zero) < 1);
}

// Every open sequence has a tab and is as it was left; closing the last one leaves an empty timeline to come back from.
FTEST(filmdraft_open_sequences_have_a_tab_each) {
    Desk d("fd_hand_sequences");
    if (!d.ready) return;
    const qd_id one = d.ed.sequenceForTests();
    const qd_id two = qd_sequence_add(d.ed.projectForTests(), "Second", 1280, 720, 25, 1);
    d.ed.refreshForTests();
    d.paint();
    float x = 0, y = 0;
    FCHECK(!d.ed.controlPoint("tab:seq:" + std::to_string(two), &x, &y));  // in the project, not open
    auto [hx, hy] = d.spot("tl:hright");
    d.drag(hx, hy, hx - 200, hy);
    d.ed.seekForTests(1);
    d.paint();
    const float second = d.ed.timeXForTests(1) - d.ed.timeXForTests(0);
    d.ed.openSequenceForTests(two);
    d.paint();
    FCHECK(d.ed.sequenceForTests() == two);
    const auto [bx, by] = d.spot("tab:seq:" + std::to_string(one));
    d.ed.mouseDown(bx, by, 0, false, 0);
    d.ed.mouseUp(bx, by, 0);
    d.paint();
    FCHECK(d.ed.sequenceForTests() == one);
    FCHECK(std::fabs(d.ed.positionForTests() - 1) < 1e-6);
    FCHECK(std::fabs(d.ed.timeXForTests(1) - d.ed.timeXForTests(0) - second) < 0.01f);
    // saved and opened again, the same tabs are there
    const std::string file = (fs::path(d.host.settingsDir()) / "tabs.fdproj").string();
    d.host.saveTo = file;
    d.ed.command("Save As…");
    FCHECK(d.ed.openProject(file));
    d.paint();
    FCHECK(d.ed.sequenceForTests() == one && d.ed.controlPoint("tab:seq:" + std::to_string(two), &x, &y));
    for (const qd_id gone : {one, two}) {
        const auto [cx, cy] = d.spot("tab:close:" + std::to_string(gone));
        d.ed.mouseDown(cx, cy, 0, false, 0);
        d.ed.mouseUp(cx, cy, 0);
        d.paint();
        FCHECK(d.ed.sequenceForTests() == (gone == one ? two : 0));
    }
    FCHECK(d.ed.controlPoint("tl:drop", &x, &y));
    d.ed.command("Play");  // nothing to play, and nothing falls over
    d.paint();
    d.ed.openSequenceForTests(one);
    d.paint();
    FCHECK(d.ed.sequenceForTests() == one && d.ed.clipCountForTests() > 0);
}

// The mix has a row under the sound tracks, and its level there is the mixer's.
FTEST(filmdraft_the_mix_is_under_the_sound_tracks) {
    Desk d("fd_hand_mix_row");
    if (!d.ready) return;
    const auto level = [&] {
        const auto all = qd::Json::parse(qd_mixer_json(d.ed.projectForTests(), d.ed.sequenceForTests(), 0));
        return all.value().asArray().back().at("volumeDb").asNumber();
    };
    FCHECK(std::fabs(level()) < 1e-9);
    const auto [x, y] = d.spot("trk:mix");
    d.drag(x, y, x - 40, y);
    FCHECK(level() < -1);
}

FTEST(filmdraft_effect_controls_every_control_acts) {
    Desk d("fd_hand_effects");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id blur = qd_effect_add(p, d.seq, d.a, "fx.blur.directional"), second = qd_effect_add(p, d.seq, d.a, "fx.color.brightness_contrast");
    FCHECK(blur && second);
    auto effects = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        return qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result").at("effects");
    };
    d.ed.selectForTests({d.a});
    d.ed.refreshForTests();
    d.ed.key('5', fd::ModShift);  // Effect Controls to the front
    d.paint();
    const std::string one = std::to_string(blur), two = std::to_string(second);
    float x, y;
    // the triangle closes a section: its rows are gone and what is below comes up
    FCHECK(d.ed.controlPoint("ec:watch:position", &x, &y));
    FCHECK(d.ed.pressControl("ec:open:motion"));
    d.paint();
    FCHECK(!d.ed.controlPoint("ec:watch:position", &x, &y));
    FCHECK(d.ed.pressControl("ec:open:opacity"));
    d.paint();
    // fx turns the effect off, and on again
    FCHECK(d.ed.pressControl("ec:fx:fx" + one));
    FCHECK(!effects().asArray()[0].at("enabled").asBool(true));
    d.paint();
    FCHECK(d.ed.pressControl("ec:fx:fx" + one));
    FCHECK(effects().asArray()[0].at("enabled").asBool(false));
    d.paint();
    // the second effect carried above the first
    const auto r = d.group("effect_controls");
    std::tie(x, y) = d.spot("ec:bar:fx" + one);
    auto [x2, y2] = d.spot("ec:bar:fx" + two);
    if (y2 < r.bottom() - 10) {
        d.drag(r.x + 70, y2, r.x + 70, y - 8);
        FCHECK(effects().asArray()[0].at("id").asString() == two);
    }
    // Delete removes the one that is chosen, and leaves the clip
    d.ed.key(fd::KeyDelete, 0);
    FCHECK(effects().size() == 1 && d.ed.clipCountForTests() == 3);
    // the arrow puts Motion back
    qd_clip_set_motion(p, d.seq, d.a, "rotation", 30, 0, -1, 0);
    d.ed.refreshForTests();
    d.paint();
    FCHECK(d.ed.pressControl("ec:reset:motion"));
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
    FCHECK(near(qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result").at("motion").at("rotation").asNumber(), 0));
}

FTEST(filmdraft_a_bin_opens_by_double_click) {
    Desk d("fd_hand_bins");
    if (!d.ready) return;
    const qd_id bin = qd_bin_add(d.ed.projectForTests(), "Footage", 0);
    FCHECK(bin != 0);
    d.ed.refreshForTests();
    d.paint();
    auto [x, y] = d.spot("bin:" + std::to_string(bin));
    d.ed.mouseDown(x, y, 0, true, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    float ux, uy;
    FCHECK(d.ed.controlPoint("prj:up", &ux, &uy));
    FCHECK(d.ed.pressControl("prj:up"));
    d.paint();
    FCHECK(!d.ed.controlPoint("prj:up", &ux, &uy));
}

FTEST(filmdraft_clips_are_inserted_and_swapped_with_the_keys_held) {
    Desk d("fd_hand_insert");
    if (!d.ready) return;
    for (int i = 0; i < 4; ++i) d.ed.key(fd::KeyPlus, 0);
    d.paint();
    const float x0 = d.ed.timeXForTests(0), sec = d.ed.timeXForTests(1) - x0, y = d.ed.trackYForTests(d.v);
    // Ctrl+Alt: A goes after B, and they have changed places
    d.drag(x0 + 1 * sec, y, x0 + 5 * sec, y, kCtrl | kAlt);
    FCHECK(is(d.at(d.a), 2, 2) && is(d.at(d.b), 0, 2) && is(d.at(d.c), 4, 2));
    d.ed.key('Z', kCtrl);
    d.paint();
    // picked up without Ctrl, let go with it: C is inserted at the start and leaves its hole
    d.ed.mouseMove(x0 + 5 * sec, y, 0, false);
    d.ed.mouseDown(x0 + 5 * sec, y, 0, false, 0);
    d.ed.mouseMove(x0 + 1 * sec, y, 0, true);
    d.ed.modifiers(kCtrl);  // the key alone, the hand still
    d.paint();
    d.ed.mouseUp(x0 + 1 * sec, y, 0);
    FCHECK(is(d.at(d.c), 0, 2) && is(d.at(d.a), 2, 2) && is(d.at(d.b), 4, 2));
}

FTEST(filmdraft_the_timeline_travels_to_a_zoom_and_scrolls_at_its_edge) {
    Desk d("fd_hand_travel");
    if (!d.ready || std::getenv("FILMDRAFT_REDUCED_MOTION")) return;
    const float x = d.ed.timeXForTests(3), y = d.ed.trackYForTests(d.v);
    d.ed.mouseMove(x, y, kAlt, false);
    d.ed.wheel(x, y, 1, kAlt);
    d.ed.wheel(x, y, 1, kAlt);
    FCHECK(d.ed.travellingForTests() || d.ed.timeXForTests(4) - x > 0);
    FCHECK(std::fabs(d.ed.timeXForTests(3) - x) < 1);
    d.ed.settleForTests();
    FCHECK(std::fabs(d.ed.timeXForTests(3) - x) < 1 && std::fabs((d.ed.timeXForTests(4) - x) - 25) < 1);  // 16 x 1.25 x 1.25
    // a clip held at the right edge: the timeline comes in without the hand moving
    d.paint();
    const float cx = d.ed.timeXForTests(1), before = d.ed.timeXForTests(0);
    d.ed.mouseDown(cx, y, 0, false, 0);
    const auto tl = d.group("timeline");
    d.ed.mouseMove(tl.right() - 16, y, 0, true);
    for (int i = 0; i < 6; ++i) d.ed.tick();
    FCHECK(d.ed.timeXForTests(0) <= before);
    d.ed.mouseUp(tl.right() - 16, y, 0);
}

FTEST(filmdraft_a_drop_says_what_it_would_cover_even_out_of_sight) {
    Desk d("fd_hand_cover");
    if (!d.ready) return;
    const float x0 = d.ed.timeXForTests(0), sec = d.ed.timeXForTests(1) - x0, y = d.ed.trackYForTests(d.v);
    const auto hold = [&](double from, double to, unsigned mods) {
        d.ed.mouseMove(x0 + float(from) * sec, y, mods, false);
        d.ed.mouseDown(x0 + float(from) * sec, y, 0, false, mods);
        d.ed.mouseMove(x0 + float(to) * sec, y, mods, true);
        d.paint();
        const auto c = d.ed.coveredForTests();
        d.ed.mouseMove(x0 + float(from) * sec, y, 0, true);  // back where it was: nothing is edited
        d.ed.mouseUp(x0 + float(from) * sec, y, 0);
        d.paint();
        return c;
    };
    FCHECK(hold(1, 4, 0) == std::make_pair(2, 0));      // A over the end of B and the start of C
    FCHECK(hold(5, 11, 0) == std::make_pair(0, 0));     // C to an empty place
    FCHECK(hold(1, 4, kCtrl) == std::make_pair(0, 0));  // inserted: nothing is covered
    FCHECK(is(d.at(d.a), 0, 2) && is(d.at(d.b), 2, 2) && is(d.at(d.c), 4, 2));
}

FTEST(filmdraft_cut_paste_group_and_empty_tracks) {
    Desk d("fd_hand_board");
    if (!d.ready) return;
    const auto undo = [&] { d.ed.key('Z', kCtrl); d.paint(); };
    // cut A, paste it at 3 s: over B and C, and it says so; one undo for each
    d.ed.selectForTests({d.a});
    d.ed.key('X', kCtrl);
    FCHECK(d.ed.clipCountForTests() == 2);
    d.ed.seekForTests(3);
    d.ed.key('V', kCtrl);
    FCHECK(d.ed.clipCountForTests() == 3 && d.ed.selectedForTests().size() == 1 && d.ed.saidForTests().find("2") != std::string::npos);
    FCHECK(is(d.at(*d.ed.selectedForTests().begin()), 3, 2) && is(d.at(d.b), 2, 1) && is(d.at(d.c), 5, 1));
    undo();
    FCHECK(is(d.at(d.b), 2, 2) && is(d.at(d.c), 4, 2));
    // inserted instead: B is parted and nothing is lost
    d.ed.seekForTests(3);
    d.ed.key('V', kCtrl | kShift);
    FCHECK(is(d.at(d.b), 2, 1) && is(d.at(d.c), 6, 2) && d.ed.clipCountForTests() == 4);
    undo();
    undo();
    FCHECK(d.ed.clipCountForTests() == 3 && is(d.at(d.a), 0, 2));
    // A and C in a group: picked up by one, they go together, and B stays
    d.ed.selectForTests({d.a, d.c});
    d.ed.command("Group");
    d.ed.selectForTests({});
    d.paint();
    const float x0 = d.ed.timeXForTests(0), sec = d.ed.timeXForTests(1) - x0, y = d.ed.trackYForTests(d.v);
    d.drag(x0 + 1 * sec, y, x0 + 11 * sec, y);
    FCHECK(is(d.at(d.a), 10, 2) && is(d.at(d.c), 14, 2) && is(d.at(d.b), 2, 2));
    undo();
    FCHECK(is(d.at(d.a), 0, 2) && is(d.at(d.c), 4, 2));
    // the empty tracks go, V1 and one audio track stay, and one undo brings them back
    const qd_id v2 = d.ed.trackForTests("V2");
    FCHECK(v2 != 0);
    d.ed.command("Delete Tracks…");
    d.paint();
    FCHECK(d.ed.dialogOpen() == "delete-tracks");
    d.ed.key(fd::KeyEnter, 0);
    FCHECK(d.ed.trackForTests("V2") == 0 && d.ed.trackForTests("V1") == d.v && d.ed.trackForTests("A1") != 0 && d.ed.trackForTests("A2") == 0);
    undo();
    FCHECK(d.ed.trackForTests("V2") == v2);
    // the strip under the panels says what a press would do here
    d.ed.mouseMove(x0 + 1 * sec, y, 0, false);
    FCHECK(d.ed.hintForTests().find("Alt") != std::string::npos);
    d.ed.mouseMove(x0 + 2 * sec - 3, y, 0, false);
    FCHECK(d.ed.hintForTests().find("trim") != std::string::npos);
}

FTEST(filmdraft_a_slider_drag_is_one_step_to_undo) {
    Desk d("fd_hand_onestep");
    if (!d.ready) return;
    d.ed.selectForTests({d.a});
    d.ed.refreshForTests();
    d.paint();
    float x = 0, y = 0;
    const auto scale = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        const auto r = qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read"));
        return r.value().at("result").at("motion").dump(0);
    };
    if (!d.ed.controlPoint("prop:Scale", &x, &y)) {
        FCHECK(!"the Scale control was not found");
        return;
    }
    const std::string first = scale();
    d.drag(x, y, x + 40, y);
    FCHECK(scale() != first);
    d.ed.key('Z', kCtrl);
    FCHECK(scale() == first);
}

// The sizes the interface is laid out with are the design file's, and the strip of tools is exactly its buttons and
// their margins, whatever the window's width.
FTEST(filmdraft_sizes_come_from_the_design_file) {
    const auto t = draftui::ThemeTokens::load(QD_FILMDRAFT2027_TOKENS);
    FCHECK(t.ok());
    const float was[] = {fd::S::panelGutter, fd::S::control, fd::S::controlGap, fd::S::stripInset, fd::S::stripTop, fd::S::trackHeight, fd::S::trackLine};
    fd::S::take(t.value());
    const float now[] = {fd::S::panelGutter, fd::S::control, fd::S::controlGap, fd::S::stripInset, fd::S::stripTop, fd::S::trackHeight, fd::S::trackLine};
    for (int i = 0; i < 7; ++i) FCHECK(was[i] == now[i]);  // the program's own numbers say the same as the file
    for (const char* name : {"spacing-75", "spacing-100", "spacing-200", "spacing-300"}) FCHECK(t.value().px("spacing", name, -1) > 0);
    FCHECK(t.value().px("sizing", "base-height-s", -1) > 0 && t.value().px("sizing", "base-height-l", -1) > 0);
    Desk d("fd_hand_sizes");
    if (!d.ready) return;
    const auto tools = d.group("tools"), project = d.group("project"), tl = d.group("timeline");
    FCHECK(near(tools.w, fd::S::control + 2 * fd::S::stripInset));
    FCHECK(near(tools.x - project.right(), fd::S::panelGutter) && near(tl.x - tools.right(), fd::S::panelGutter));
    const auto [x, y] = d.spot("tool:blade");
    FCHECK(std::fabs(x - (tools.x + tools.w / 2)) < 1);
}

// Properties: a number is pulled or typed, the diamond puts a keyframe, Crop puts its effect on, and each is one undo.
FTEST(filmdraft_properties_are_typed_keyed_and_cropped) {
    Desk d("fd_hand_props");
    if (!d.ready) return;
    d.ed.selectForTests({d.a});
    d.ed.refreshForTests();
    d.paint();
    const auto clip = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        return qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read")).value().at("result");
    };
    const auto type = [&](const char* id, const char* number, int with) {
        const auto [x, y] = d.spot(id);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.ed.mouseDown(x, y, 0, true, 0);
        d.ed.mouseUp(x, y, 0);
        d.ed.key('A', kCtrl);
        for (const char* c = number; *c; ++c) d.ed.character(std::uint32_t(*c));
        if (with) d.ed.key(with, 0);
        d.paint();
    };
    const auto scale = [&](int i) { return clip().at("motion").at("scale").asArray()[std::size_t(i)].asNumber(); };
    type("prop:Scale", "150", fd::KeyEnter);
    FCHECK(near(scale(0), 1.5) && near(scale(1), 1.5));  // the height goes with the width
    type("prop:Scale", "80", fd::KeyEscape);
    FCHECK(near(scale(0), 1.5));  // Escape leaves it as it was
    type("prop:Scale", "nonsense", fd::KeyEnter);
    FCHECK(near(scale(0), 1.5));
    FCHECK(d.ed.pressControl("prop:scale-link"));
    d.paint();
    type("prop:ScaleY", "50", fd::KeyTab);
    FCHECK(d.ed.typingForTests() == "prop:Rotation");  // Tab goes on to the next number
    d.ed.key(fd::KeyEscape, 0);
    d.paint();
    FCHECK(near(scale(0), 1.5) && near(scale(1), 0.5));
    FCHECK(d.ed.pressControl("prop:key:rotation"));
    FCHECK(clip().at("keyframes").at("rotation").size() == 1);
    d.paint();
    FCHECK(d.ed.pressControl("prop:key:rotation"));
    FCHECK(clip().at("keyframes").at("rotation").size() == 0);
    d.paint();
    FCHECK(d.ed.pressControl("prop:reset:Transform"));
    d.paint();
    FCHECK(near(scale(0), 1) && near(scale(1), 1));
    // Crop is closed at first, under what the panel shows: the wheel brings it up.
    const auto r = d.group("properties");
    for (int i = 0; i < 12; ++i) d.ed.wheel(r.x + r.w / 2, r.y + 100, -1, 0);
    d.paint();
    FCHECK(d.ed.pressControl("prop:part:Crop"));
    d.paint();
    for (int i = 0; i < 12; ++i) d.ed.wheel(r.x + r.w / 2, r.y + 100, -1, 0);
    d.paint();
    FCHECK(clip().at("effects").size() == 0);
    const auto [x, y] = d.spot("prop:CropLeft");
    d.drag(x, y, x + 40, y);
    const auto fx = clip().at("effects").asArray();
    FCHECK(fx.size() == 1 && fx[0].at("type").asString() == "fx.transform.crop");
    for (const auto& p : fx.empty() ? std::vector<qd::Json>{} : fx[0].at("params").asArray())
        if (p.at("key").asString() == "left") FCHECK(near(p.at("value").asNumber(), 20));
    d.ed.key('Z', kCtrl);
    FCHECK(clip().at("effects").size() == 0);  // putting it on and pulling it are one step
}

// The bar under a monitor's ruler: an end pulled in shows less of the sequence, and a press on the ruler goes to the
// time under it at that size.
FTEST(filmdraft_a_monitors_ruler_is_looked_at_closer) {
    Desk d("fd_hand_ruler");
    if (!d.ready) return;
    const auto [x0, y0] = d.spot("pgm:zoomfrom");
    const auto [x1, y1] = d.spot("pgm:zoomto");
    const auto [sx, sy] = d.spot("pgm:scrub");
    d.drag(sx, sy, sx, sy);
    FCHECK(std::fabs(d.ed.positionForTests() - 3) < 0.1);  // six seconds, pressed in the middle
    d.drag(x1, y1, (x0 + x1) / 2, y1);
    d.drag(sx, sy, sx, sy);
    FCHECK(std::fabs(d.ed.positionForTests() - 1.5) < 0.1);
    FCHECK(d.ed.pressControl("pgm:Safe Margins"));
}

// A track's colour is chosen from its header, and a clip without one of its own takes it - also when it is moved there.
FTEST(filmdraft_tracks_and_clips_are_coloured) {
    Desk d("fd_hand_colour");
    if (!d.ready) return;
    const auto drawn = [&](qd_id clip) { return d.ed.clipColourForTests(clip); };
    const auto kind = drawn(d.a);
    const auto [hx, hy] = d.spot("trk:head:V1");
    const auto pick = [&](const char* answer, float x, float y) {
        d.host.answers = {answer};
        d.ed.mouseDown(x, y, 1, false, 0);
        d.ed.mouseUp(x, y, 1);
        d.paint();
    };
    pick("colour:12", hx, hy);
    FCHECK(drawn(d.a) == draftui::kLabels[11].clip && drawn(d.b) == draftui::kLabels[11].clip);
    d.ed.selectForTests({d.a});
    const auto [cx, cy] = d.ed.clipPointForTests(d.a);
    pick("label:7", cx, cy);
    FCHECK(drawn(d.a) == draftui::kLabels[6].clip && drawn(d.b) == draftui::kLabels[11].clip);
    pick("label:0", cx, cy);
    FCHECK(drawn(d.a) == draftui::kLabels[11].clip);
    pick("colour:0", hx, hy);
    FCHECK(drawn(d.a) == kind && drawn(d.b) == kind);
}

// The labels are the person's: a name typed on the page, a colour chosen over it, a set kept by its name; Cancel puts all
// of it back, and the page is there again after a colour was asked for.
FTEST(filmdraft_labels_are_renamed_recoloured_and_kept) {
    Desk d("fd_hand_labels");
    if (!d.ready) return;
    const auto first = draftui::kLabels[0].clip;
    const auto press = [&](const char* id) { const bool ok = d.ed.pressControl(id); d.paint(); return ok; };
    d.ed.command("prefs:Labels");
    d.paint();
    (*d.ed.dialogTextForTests())["label:0"] = "Interview";
    d.ed.pressControl("pref:label:0");
    for (const char* c = "s"; *c; ++c) d.ed.character(std::uint32_t(*c));
    d.paint();
    FCHECK(draftui::kLabels[0].name != "Violet");
    FCHECK(press("pref:label:0:colour"));
    FCHECK(d.ed.controlPoint("colour:ok", nullptr, nullptr) || d.ed.dialogTextForTests()->count("hex"));
    d.ed.key(fd::KeyEscape, 0);
    d.paint();
    FCHECK(draftui::kLabels[0].clip == first);  // the colour was not taken
    d.host.answers = {"Deep"};
    FCHECK(press("pref:Labels/preset"));
    FCHECK(!(draftui::kLabels[0].clip == first));
    FCHECK(press("pref:cancel"));
    FCHECK(draftui::kLabels[0].clip == first && draftui::kLabels[0].name == "Violet");
}

// Appearance is the themes and one switch: no sliders, and what an older version kept of them changes nothing.
FTEST(filmdraft_a_theme_is_chosen_whole) {
    Desk d("fd_hand_brightness");
    if (!d.ready) return;
    const auto panel = [&] { return d.ed.palette()(draftui::rgb(0x1E1E1E)).rgba; };
    const auto before = panel();
    std::ofstream(fs::path(d.host.settingsDir()) / "preferences.json") << R"({"Appearance/Brightness": 0.9, "Appearance/Interactive controls": 0.1})";
    d.ed.command("prefs:Appearance");
    d.paint();
    for (const auto& [id, r] : d.ed.hitPlacesForTests()) FCHECK(id != "pref:Appearance/Brightness" && id != "pref:Appearance/Interactive controls" && id != "pref:Appearance/Focus indicators");
    FCHECK(panel() == before);
    FCHECK(d.ed.pressControl("pref:Appearance/Accessible colour contrast"));
    d.paint();
    FCHECK(d.ed.palette()(draftui::rgb(0x8A8A8A)).r() > 0x8A);  // the quieter words come forward
    FCHECK(d.ed.pressControl("pref:cancel"));
    d.paint();
    FCHECK(panel() == before);
}

// Preferences > Labels: what is chosen there colours the next track and every clip nothing else has coloured; undo takes
// the track and its colour together, and Cancel takes the choice back.
FTEST(filmdraft_new_tracks_take_the_colour_from_preferences) {
    Desk d("fd_hand_newtrack");
    if (!d.ready) return;
    FCHECK(std::string(d.ed.prefPageWhy("Labels")).empty());
    const auto tracks = [&] { return qd::Json::parse(qd_sequence_tracks_json(d.ed.projectForTests(), d.seq)).value().size(); };
    const auto set = [&](const char* row, const char* answer) {
        d.ed.command("prefs:Labels");
        d.paint();
        d.host.answers = {answer};
        FCHECK(d.ed.pressControl(std::string("pref:Labels/") + row));
        d.paint();
    };
    set("New video tracks", "pref:12");
    FCHECK(d.ed.pressControl("pref:cancel"));
    d.paint();
    set("Graphic", "pref:7");  // the desk's clips are graphics
    FCHECK(d.ed.pressControl("pref:ok"));
    d.paint();
    set("New video tracks", "pref:12");
    FCHECK(d.ed.pressControl("pref:ok"));
    d.paint();
    FCHECK(d.ed.clipColourForTests(d.a) == draftui::kLabels[6].clip);
    const auto before = tracks();
    const auto [hx, hy] = d.spot("trk:head:V1");
    d.host.answers = {"track:Add Track"};
    d.ed.mouseDown(hx, hy, 1, false, 0);
    d.ed.mouseUp(hx, hy, 1);
    d.paint();
    FCHECK(tracks() == before + 1);
    const std::string q = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\"}}";
    const std::string json = qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read");
    FCHECK(json.find("\"label\":12") != std::string::npos);
    d.ed.key('Z', kCtrl);
    FCHECK(tracks() == before);
}

// Pressing marks the button that was pressed. Everything else - the empty part of a panel, a picture, a track, a list -
// stays exactly as bright as it was, in every workspace.
FTEST(filmdraft_only_buttons_darken_when_pressed) {
    Desk d("fd_hand_press");
    if (!d.ready) return;
    int buttons = 0;
    for (const char* workspace : {"Editing", "Color", "Color with Timeline", "Audio"}) {
        d.ed.command(std::string("workspace:") + workspace);
        d.paint();
        for (const auto& [id, r] : d.ed.hitPlacesForTests()) {
            const bool place = r.h > 36 || r.w > 280;
            if (!place && id.rfind("pgm:", 0) != 0 && id.rfind("src:", 0) != 0) continue;
            if (place) {  // an empty corner of it
                d.ed.mouseDown(r.right() - 3, r.bottom() - 3, 0, false, 0);
                d.paint();
                const auto mark = d.ed.pressMarkForTests();
                FCHECK(!mark || (mark->h <= 36 && mark->w <= 280));
                d.ed.mouseUp(r.right() - 3, r.bottom() - 3, 0);
                d.paint();
            } else {
                ++buttons;
            }
        }
    }
    FCHECK(buttons > 10);
    for (const char* place : {"prop:list", "tl:clips", "tl:ruler"}) {
        d.ed.command("workspace:Editing");
        d.paint();
        const auto all = d.ed.hitPlacesForTests();
        const auto it = std::find_if(all.begin(), all.end(), [&](const auto& h) { return h.first == place; });
        if (it == all.end()) continue;
        const auto r = it->second;
        d.ed.mouseDown(r.right() - 20, r.bottom() - 4, 0, false, 0);
        d.paint();
        FCHECK(!d.ed.pressMarkForTests());
        d.ed.mouseUp(r.right() - 20, r.bottom() - 4, 0);
        d.paint();
    }
    d.ed.command("workspace:Editing");
    d.paint();
    // A small button answers in its own shape: nothing is laid over it, its ground gets firmer while the finger is down.
    const auto [x, y] = d.spot("pgm:Mark In");
    const auto ground = [&, x = x, y = y] { return d.canvas->pixel(int(x) - 9, int(y) + 8).rgba; };
    d.ed.mouseMove(x, y, 0, false);
    d.paint();
    d.paint();
    const auto over = ground();
    d.ed.mouseDown(x, y, 0, false, 0);
    d.paint();
    d.paint();  // the first asks for the change, the second shows where it ends
    FCHECK(!d.ed.pressMarkForTests());
    FCHECK(ground() != over);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    d.paint();
    FCHECK(ground() == over);
}

// What the owner met on 25 December: a dark block over a pressed tab, three tabs where seven had room, a tooltip that came
// up over whatever was pressed, and a time bar whose ends covered the thumb they belong to.
FTEST(filmdraft_tabs_and_tips_stay_out_of_the_way) {
    Desk d("fd_hand_quiet");
    if (!d.ready) return;
    d.ed.command("workspace:Editing");
    d.paint();
    const auto [x, y] = d.spot("tab:program");
    d.ed.mouseMove(x, y, 0, false);
    d.ed.mouseDown(x, y, 0, false, 0);
    d.paint();
    FCHECK(!d.ed.pressMarkForTests());
    d.ed.mouseUp(x, y, 0);
    // Every tab that fits is shown, and the arrows for the rest are there only when there is a rest.
    for (const auto& g : d.ed.groups()) {
        std::size_t shown = 0;
        float last = 0, used = 0;
        bool more = false;
        for (const auto& [id, r] : d.ed.hitPlacesForTests()) {
            if (r.y < g.r.y - 1 || r.y > g.r.y + 32 || r.x < g.r.x - 1 || r.x > g.r.right()) continue;
            if (id.rfind("tab:", 0) == 0) ++shown, last = std::max(last, r.right()), used += r.w;
            more = more || id.rfind("overflow:", 0) == 0;
        }
        if (shown == 0) continue;
        FCHECK(more == (shown < g.panels.size()));
        FCHECK(last <= g.r.right());
        if (more) FCHECK(last > g.r.right() - 200);  // no wider hole than one more long name
    }
    // The time bar: its thumb is held in the middle, its ends beside it, and none covers another.
    draftui::Rect left{}, right{};
    for (const auto& [id, r] : d.ed.hitPlacesForTests()) {
        if (id == "tl:hleft") left = r;
        if (id == "tl:hright") right = r;
    }
    FCHECK(right.x - left.right() >= 40);
}

// A paint for the playhead alone leaves the screen exactly as a whole one would, and every control where it was.
FTEST(filmdraft_a_paint_for_the_playhead_is_the_same_picture) {
    Desk d("fd_hand_moving");
    if (!d.ready) return;
    for (const char* workspace : {"Editing", "Color with Timeline", "Audio"}) {
        d.ed.command(std::string("workspace:") + workspace);
        d.paint();
        d.paint();
        const auto draw = [&](bool moving) {
            d.canvas->begin();
            d.ed.paint(*d.canvas, 1440, 900, moving);
            FCHECK(d.canvas->end().ok());
            std::vector<draftui::Color> px;
            px.reserve(1440 * 900);
            for (int py = 0; py < 900; ++py)
                for (int at = 0; at < 1440; ++at) px.push_back(d.canvas->pixel(at, py));
            return px;
        };
        const auto [x, y] = d.spot("tl:clips");
        d.ed.mouseMove(x, y, 0, false);
        d.paint();
        d.ed.wheel(x, y, -1, 0);  // the view goes on
        d.ed.settleForTests();
        const auto part = draw(true);
        FCHECK(!d.ed.paintedWholeForTests());
        const auto held = d.ed.hitPlacesForTests();
        const auto whole = draw(false);
        FCHECK(d.ed.paintedWholeForTests());
        FCHECK(part == whole);
        const auto after = d.ed.hitPlacesForTests();
        FCHECK(held.size() == after.size());
        for (std::size_t i = 0; i < std::min(held.size(), after.size()); ++i) FCHECK(held[i].first == after[i].first);
    }
}

// The pointer comes to a control and goes: its panel alone is painted, the change takes its time, and what is left at the end
// is the picture a whole paint makes.
FTEST(filmdraft_what_the_pointer_lights_comes_and_goes) {
    Desk d("fd_hand_light");
    if (!d.ready || draftui::reducedMotion()) return;
    d.ed.command("workspace:Editing");
    for (int i = 0; i < 4; ++i) d.paint();
    const auto [ax, ay] = d.spot("pgm:play");
    const auto [bx, by] = d.spot("tl:clips");
    const int x = int(ax) - 10, y = int(ay) - 9;  // beside the icon, on the button's ground
    const auto draw = [&](bool moving) {
        d.canvas->begin();
        d.ed.paint(*d.canvas, 1440, 900, moving);
        FCHECK(d.canvas->end().ok());
        std::vector<draftui::Color> px;
        for (int py = 0; py < 900; ++py)
            for (int at = 0; at < 1440; ++at) px.push_back(d.canvas->pixel(at, py));
        return px;
    };
    const auto at = [&](const std::vector<draftui::Color>& px) { return int(px[std::size_t(y) * 1440 + std::size_t(x)].r()); };
    d.ed.mouseMove(bx, by, 0, false);
    const int rest = at(draw(false));
    d.ed.mouseMove(ax, ay, 0, false);
    (void)draw(true);
    FCHECK(!d.ed.paintedWholeForTests());
    std::this_thread::sleep_for(std::chrono::milliseconds(75));
    d.ed.tick();
    const int mid = at(draw(true));
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    d.ed.tick();
    const auto part = draw(true);
    FCHECK(!d.ed.paintedWholeForTests());
    const int full = at(part);
    if (!(rest < mid && mid < full)) std::printf("  the ground: %d, %d, %d\n", rest, mid, full);
    FCHECK(rest < full && mid <= full);
    FCHECK(part == draw(false));
    d.ed.mouseMove(bx, by, 0, false);
    (void)draw(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    d.ed.tick();
    FCHECK(at(draw(true)) == rest);
}

// A dialog worked with the keyboard: Tab goes round its controls and comes back, and Enter on the one it is on is a press.
FTEST(filmdraft_a_dialog_is_worked_with_the_keyboard) {
    Desk d("fd_hand_keyed");
    if (!d.ready) return;
    d.ed.command("Sequence…");
    d.paint();
    std::set<std::string> seen;
    std::string first;
    for (int i = 0; i < 80; ++i) {
        FCHECK(d.ed.key(fd::KeyTab, 0));
        d.paint();
        const std::string now = d.ed.keyedForTests();
        FCHECK(!now.empty());
        if (i == 0) first = now;
        else if (now == first) break;
        seen.insert(now);
    }
    FCHECK(seen.count("ns:cancel") == 1 && seen.size() >= 5);
    FCHECK(d.ed.keyedForTests() == first);  // round once
    for (int i = 0; i < 80 && d.ed.keyedForTests() != "ns:cancel"; ++i) d.ed.key(fd::KeyTab, kShift), d.paint();
    FCHECK(d.ed.dialogForTests() == "new-sequence");
    d.ed.key(fd::KeyEnter, 0);
    d.paint();
    FCHECK(d.ed.dialogForTests().empty());
}

FTEST(filmdraft_a_new_project_opens_on_its_files) {
    Desk d("fd_hand_new_project");
    if (!d.ready) return;
    d.ed.newProjectForTests();
    d.paint();
    d.host.answer = 0;
    const auto [x, y] = d.spot("np:create");
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    const auto [sx, sy] = d.spot("imp:skip");  // the Import page is up
    d.ed.mouseDown(sx, sy, 0, false, 0);
    d.ed.mouseUp(sx, sy, 0);
    d.paint();
    (void)d.spot("tl:clips");
}

// The colour panel by hand: a part opens and the others fold, a slider is one undo, a curve takes a point and gives it
// back, a part is switched off without losing its settings, and Auto says why when there is nothing to measure.
FTEST(filmdraft_the_colour_panel_grades_by_hand) {
    Desk d("fd_hand_lumetri");
    if (!d.ready) return;
    d.ed.command("workspace:Color with Timeline");
    d.ed.selectForTests({d.a});
    d.ed.refreshForTests();
    d.paint();
    const auto value = [&](const char* type, const char* key) -> qd::Json {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        const auto r = qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read")).value();
        for (const auto& fx : r.at("result").at("effects").asArray())
            if (fx.at("type").asString() == type) {
                if (std::string(key) == "enabled" || std::string(key) == "given") return fx.at(key);
                for (const auto& p : fx.at("params").asArray())
                    if (p.at("key").asString() == key) return p.at("value");
            }
        return {};
    };
    const auto [cx, cy] = d.spot("lum:fx.color.lumetri_basic:contrast");
    d.drag(cx, cy, cx + 40, cy);
    FCHECK(value("fx.color.lumetri_basic", "contrast").asNumber() > 10);
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(value("fx.color.lumetri_basic", "contrast").isNull() || value("fx.color.lumetri_basic", "contrast").asNumber() == 0);
    d.ed.key('Z', kCtrl | kShift);
    d.paint();
    FCHECK(d.ed.pressControl("lum:sw:Basic Correction"));
    d.paint();
    FCHECK(!value("fx.color.lumetri_basic", "enabled").asBool() && value("fx.color.lumetri_basic", "contrast").asNumber() > 10);
    FCHECK(d.ed.pressControl("lum:auto"));  // a graphic has no picture file: nothing changes
    d.paint();
    FCHECK(value("fx.color.lumetri_basic", "contrast").asNumber() > 10);
    FCHECK(d.ed.pressControl("lum:open:Curves"));
    d.paint();
    const auto all = d.ed.hitPlacesForTests();
    const auto has = [&](const char* id) { return std::any_of(all.begin(), all.end(), [&](const auto& h) { return h.first == id; }); };
    FCHECK(has("lum:curve:master") && !has("lum:auto"));  // one part at a time
    const auto [gx, gy] = d.spot("lum:curve:master");
    d.drag(gx, gy, gx, gy - 30);
    const std::string points = value("fx.color.lumetri_curves", "master").asString();
    FCHECK(std::count(points.begin(), points.end(), ';') == 2);
    d.drag(gx, gy - 30, gx, gy - 30, kCtrl);
    const std::string back = value("fx.color.lumetri_curves", "master").asString();
    FCHECK(std::count(back.begin(), back.end(), ';') == 1);
    // The look: the arrow puts the next one on, and what is made last still works after the correction and before the curves.
    FCHECK(d.ed.pressControl("lum:open:Creative"));
    d.paint();
    FCHECK(d.ed.pressControl("lum:look-next"));
    d.paint();
    FCHECK(value("fx.color.lumetri_creative", "given").asString().rfind("look:", 0) == 0);
    std::vector<std::string> order;
    {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        const auto got = qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read")).value();
        for (const auto& fx : got.at("result").at("effects").asArray()) order.push_back(fx.at("type").asString());
    }
    FCHECK((order == std::vector<std::string>{"fx.color.lumetri_basic", "fx.color.lumetri_creative", "fx.color.lumetri_curves"}));
    // A wheel pulled up is red, whatever its slot says of the light; the slot is its own setting.
    FCHECK(d.ed.pressControl("lum:open:Color Wheels & Match"));
    d.paint();
    const auto [wx, wy] = d.spot("lum:wheel:midtone");
    d.drag(wx, wy, wx, wy - 40);
    FCHECK(value("fx.color.color_balance", "midtoneRed").asNumber() > 5 && value("fx.color.color_balance", "midtoneGreen").asNumber() < -2 && value("fx.color.color_balance", "shadowRed").asNumber() == 0);
    const auto [lx, ly] = d.spot("lum:wheel:midtone:luma");
    d.drag(lx, ly, lx, ly - 12);
    FCHECK(value("fx.color.color_balance", "midtoneLuma").asNumber() > 5);
    FCHECK(d.ed.pressControl("lum:open:HSL Secondary"));
    d.paint();
    FCHECK(d.ed.pressControl("lum:count:sat"));
    d.paint();
    FCHECK(value("fx.color.hsl_secondary", "satOff").asBool() || value("fx.color.hsl_secondary", "satOff").asNumber() > 0);
    FCHECK(d.ed.pressControl("lum:reset"));
    d.paint();
    FCHECK(value("fx.color.lumetri_curves", "master").isNull() && value("fx.color.lumetri_basic", "contrast").isNull());
}

// A fade is pulled from the clip's corner: the picture comes up from nothing over that long, a cut leaves each half its
// own end, double-click takes it away, and all of it is undone.
FTEST(filmdraft_a_fade_is_pulled_from_the_corner) {
    Desk d("fd_hand_fade");
    if (!d.ready) return;
    const auto brightness = [&](double t) {
        int w = 0, h = 0;
        if (qd_render_frame(d.ed.projectForTests(), d.seq, t, 0.25f, nullptr, 0, &w, &h) != 1) return -1.0;
        std::vector<std::uint8_t> px(std::size_t(w) * std::size_t(h) * 4);
        if (qd_render_frame(d.ed.projectForTests(), d.seq, t, 0.25f, px.data(), w * 4, &w, &h) != 1) return -1.0;
        double sum = 0;
        for (std::size_t i = 0; i < px.size(); i += 4) sum += px[i] + px[i + 1] + px[i + 2];
        return sum / double(px.size() / 4);
    };
    const double full = brightness(0.04);
    const auto area = d.ed.lineAreaForTests(d.a);  // two seconds
    const auto h = d.ed.fadeHandleForTests(d.a, false);
    const float hx = h.x + h.w / 2, hy = h.y + h.h / 2;
    d.drag(hx, hy, hx + area.w / 2, hy);  // a second of it
    FCHECK(full > 10 && brightness(0) < 1 && brightness(1.2) > full * 0.95 && brightness(0.5) < full * 0.9 && brightness(0.5) > full * 0.2);
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(std::fabs(brightness(0.04) - full) < 2);
    d.ed.key('Z', kCtrl | kShift);
    d.paint();
    auto all = d.ed.transitionsForTests();
    FCHECK(all.size() == 1 && std::get<0>(all[0]) == d.a && !std::get<1>(all[0]) && std::fabs(std::get<3>(all[0]) - 1) < 0.05);
    // the handle of the end that meets another clip: one transition over the cut, half of it on each side
    const auto e = d.ed.fadeHandleForTests(d.a, true);
    const float ex = e.x + e.w / 2, ey = e.y + e.h / 2;
    d.drag(ex, ey, ex - area.w / 4, ey);
    all = d.ed.transitionsForTests();
    FCHECK(all.size() == 2);
    for (const auto& [clip, out, from, to] : all)
        if (clip == d.b) FCHECK(!out && std::fabs(to - from - 1) < 0.1 && from < 2 && to >= 2);
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(d.ed.transitionsForTests().size() == 1);
    // twice pressed: as long as the preferences say
    d.ed.mouseDown(ex, ey, 0, true, 0);
    d.ed.mouseUp(ex, ey, 0);
    d.paint();
    FCHECK(d.ed.transitionsForTests().size() == 2);
}

// An open track's header: its name is changed with a double-click, the diamond puts a keyframe under the playhead and takes
// it away, the arrows go from one to the next, and the microphone records a clip onto the track where the playhead was.
FTEST(filmdraft_an_open_tracks_header_does_its_work) {
    Desk d("fd_hand_header");
    if (!d.ready) return;
    const auto press = [&](const char* id) { const bool ok = d.ed.pressControl(id); d.paint(); return ok; };
    FCHECK(press("trk:key:V1"));  // a track is open from the start
    d.ed.key('Z', kCtrl);
    {
        const auto [lowX, lowY] = d.spot("trk:target:V1");
        d.host.answers = {"height:Small"};
        d.ed.mouseDown(lowX, lowY, 1, false, 0);
        d.ed.mouseUp(lowX, lowY, 1);
    }
    d.paint();
    FCHECK(!press("trk:key:V1"));  // a low track has no room for it
    for (int i = 0; i < 6; ++i) d.ed.key(fd::KeyPlus, kCtrl), d.ed.key(fd::KeyPlus, fd::ModAlt);
    d.paint();
    d.ed.seekForTests(0.4);
    d.paint();
    FCHECK(press("trk:key:V1") && d.ed.curveForTests(d.a, true).size() == 1);
    d.ed.seekForTests(1.6);
    d.paint();
    FCHECK(press("trk:key:V1") && d.ed.curveForTests(d.a, true).size() == 2);
    FCHECK(press("trk:prev-key:V1") && std::fabs(d.ed.positionForTests() - 0.4) < 0.03);
    FCHECK(!press("trk:prev-key:V1") && press("trk:next-key:V1") && std::fabs(d.ed.positionForTests() - 1.6) < 0.03);
    FCHECK(press("trk:key:V1") && d.ed.curveForTests(d.a, true).size() == 1);
    const auto [nx, ny] = d.spot("trk:name:V1");
    d.ed.mouseDown(nx, ny, 0, true, 0);
    d.ed.mouseUp(nx, ny, 0);
    d.paint();
    for (const char* c = "Interview"; *c; ++c) d.ed.character(std::uint32_t(*c));
    d.ed.key(fd::KeyEnter, 0);
    d.paint();
    FCHECK(std::string(qd_sequence_tracks_json(d.ed.projectForTests(), d.seq)).find("Interview") != std::string::npos);
#ifndef _WIN32  // the machine's own microphone is not a test's to open; elsewhere the engine has one that hums
    const auto clips = d.ed.clipCountForTests();
    d.ed.seekForTests(0.5);
    d.paint();
    FCHECK(press("trk:mic:A1"));
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    d.paint();
    FCHECK(press("trk:mic:A1") && d.ed.clipCountForTests() == clips + 1);
    // The microphone chosen in Preferences is the one that is recorded: here the engine's silent one, not the one that hums.
    std::string silent;
    const auto inputs = qd::Json::parse(qd_audio_capture_devices_json());
    for (const auto& in : inputs.value().asArray())
        if (in.at("id").asString() == "virtual:silence") silent = in.at("name").asString();
    FCHECK(!silent.empty());
    const auto loudest = [&] {
        double most = -1;  // no file at all is not silence
        for (const auto& e : std::filesystem::recursive_directory_iterator(d.host.dir))
            if (e.path().extension() == ".wav" && e.path().string().find("02") != std::string::npos) {
                std::ifstream in(e.path(), std::ios::binary);
                in.seekg(44);
                for (std::int16_t s; in.read(reinterpret_cast<char*>(&s), 2);) most = std::max(most, std::fabs(double(s)));
            }
        return most;
    };
    std::ofstream(d.host.dir + "/preferences.json") << "{\"Audio Hardware/Default input\":\"" + silent + "\"}";
    d.ed.reloadPrefsForTests();
    d.ed.seekForTests(1.5);
    d.paint();
    FCHECK(press("trk:mic:A1"));
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    d.paint();
    FCHECK(press("trk:mic:A1") && d.ed.clipCountForTests() >= clips + 2);
    FCHECK(loudest() == 0);
#endif
}

// The line on a clip, by hand: the Pen adds a point and carries it, Ctrl-click bends it, a stretch goes up and down
// between its points, Delete takes the point and not the clip, and each is one undo. What is drawn is what is played.
FTEST(filmdraft_a_clips_line_is_drawn_with_the_pen) {
    Desk d("fd_hand_line");
    if (!d.ready) return;
    const auto line = [&] { return d.ed.curveForTests(d.a, true); };
    const auto played = [&](double t) {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":" + std::to_string(t) + "}}";
        return qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read")).value().at("result").at("motion").at("opacity").asNumber();
    };
    d.ed.key('P', 0);
    d.paint();
    FCHECK(d.ed.toolForTests() == "pen");
    const auto area = d.ed.lineAreaForTests(d.a);  // two seconds wide
    const auto at = [&](double t) { return area.x + float(t / 2) * area.w; };
    const float top = area.y + 3, low = area.bottom() - 3;
    d.drag(at(0.4), top, at(0.4), top);
    FCHECK(line().size() == 1 && near(line()[0].value, 1) && std::fabs(line()[0].time - 0.4) < 0.03);  // on the line: nothing is heard or seen to change
    d.drag(at(1.6), top, at(1.6), low);
    FCHECK(line().size() == 2 && line()[1].value < 0.01 && std::fabs(line()[1].time - 1.6) < 0.03);
    FCHECK(std::fabs(played(1.0) - 0.5) < 0.03);
    d.ed.key('Z', kCtrl);
    FCHECK(line().size() == 1);  // the press and the drag are one step
    d.ed.key('Z', kCtrl | kShift);
    d.paint();
    FCHECK(line().size() == 2);
    // bent, and drawn the way it is played
    d.drag(at(0.4), top, at(0.4), top, kCtrl);
    FCHECK(line()[0].kind == curve::Bezier && line()[1].kind == curve::Linear);
    bool same = true, bends = false;
    for (double t = 0; t <= 2; t += 0.05) {
        same = same && std::fabs(curve::valueAt(line(), t, 1) - played(t)) < 2e-3;
        bends = bends || std::fabs(played(t) - std::clamp((1.6 - t) / 1.2, 0.0, 1.0)) > 0.03;
    }
    FCHECK(same && bends);
    // the stretch after the last point, with the Selection tool
    d.ed.key('V', 0);
    d.paint();
    d.drag(at(1.8), low, at(1.8), (top + low) / 2);
    FCHECK(line().size() == 2 && std::fabs(line()[1].value - 0.5) < 0.05 && near(line()[0].value, 1));
    // Delete takes the chosen point; the clip stays
    d.drag(at(0.4), top, at(0.4), top);
    d.ed.key(fd::KeyDelete, 0);
    d.paint();
    FCHECK(line().size() == 1 && d.ed.clipCountForTests() == 3);
    d.host.answers = {"all"};
    d.ed.mouseMove(at(1.0), top + (low - top) / 2, 0, false);
    d.ed.mouseDown(at(1.0), top + (low - top) / 2, 1, false, 0);
    d.ed.mouseUp(at(1.0), top + (low - top) / 2, 1);
    d.paint();
    FCHECK(line().empty());
}

// Color Mode by hand: a control pressed and let go stays in hand until the next press, Escape gives back what was there,
// adjustments are added, copied and taken away, and a mask is drawn, moved, made softer and undone.
FTEST(filmdraft_color_mode_grades_at_the_picture) {
    Desk d("fd_hand_color_mode");
    if (!d.ready) return;
    d.ed.command("workspace:Color");
    d.paint();
    const auto modes = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        const auto r = qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read")).value();
        std::vector<qd::Json> out;
        for (const auto& fx : r.at("result").at("effects").asArray())
            if (fx.at("type").asString() == "fx.color.mode") out.push_back(fx);
        return out;
    };
    const auto value = [&](const char* key) {
        const auto m = modes();
        if (!m.empty())
            for (const auto& p : m.back().at("params").asArray())
                if (p.at("key").asString() == key) return p.at("value").asNumber();
        return -999.0;
    };
    FCHECK(modes().empty());  // the first change makes the adjustment, not the visit
    const auto [x, y] = d.spot("cm:knob:contrast");
    d.ed.mouseMove(x, y, 0, false);
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    for (int i = 1; i <= 10; ++i) d.ed.mouseMove(x, y - float(i) * 5, 0, false);  // no button is down
    d.paint();
    FCHECK(modes().size() == 1 && std::fabs(value("contrast") - 1.3) < 0.02 && value("pivot") == 0);
    d.ed.mouseDown(x, y - 50, 0, false, 0);
    d.ed.mouseUp(x, y - 50, 0);
    d.ed.mouseMove(x, y - 90, 0, false);
    d.paint();
    FCHECK(std::fabs(value("contrast") - 1.3) < 0.02);  // put down
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(modes().empty());  // one step, the adjustment with it
    d.ed.key('Z', kCtrl | kShift);
    d.paint();
    d.drag(x, y, x + 60, y);  // held down: sideways is the second value
    FCHECK(value("pivot") > 0.02 && std::fabs(value("contrast") - 1.3) < 0.02);
    const double pivot = value("pivot");
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.ed.mouseMove(x, y - 60, 0, false);
    FCHECK(value("contrast") > 1.5);
    d.ed.key(0x1B, 0);
    d.paint();
    FCHECK(std::fabs(value("contrast") - 1.3) < 0.02 && std::fabs(value("pivot") - pivot) < 1e-6);
    // a colour is a place: both values at once
    const auto [bx, by] = d.spot("cm:knob:balance");
    d.drag(bx, by, bx + 30, by - 40);
    FCHECK(std::fabs(value("balanceX") - 0.075) < 0.01 && std::fabs(value("balanceY") - 0.1) < 0.01);
    FCHECK(d.ed.pressControl("cm:eye:tone"));
    d.paint();
    FCHECK(value("toneOff") == 1);
    FCHECK(d.ed.pressControl("cm:back:tone"));
    d.paint();
    FCHECK(value("contrast") == 1 && value("balanceX") == 0);

    // a mask, drawn on the picture
    FCHECK(d.ed.pressControl("cm:mask"));
    d.paint();
    const auto [px, py] = d.spot("cm:draw");
    d.drag(px - 80, py - 60, px + 80, py + 60);
    const auto masks = [&] { return modes().back().contains("masks") ? modes().back().at("masks").asArray() : qd::Json::Array{}; };
    FCHECK(masks().size() == 1 && masks()[0].at("kind").asString() == "ellipse");
    const std::string shape = masks()[0].at("shapeNow").asString();
    d.drag(px, py, px + 30, py);
    FCHECK(masks()[0].at("shapeNow").asString() != shape);
    const double feather = masks()[0].at("featherNow").asNumber();
    const auto [fx, fy] = d.spot("cm:mask:feather");
    d.drag(fx, fy, fx + 25, fy);
    FCHECK(masks()[0].at("featherNow").asNumber() > feather + 10);
    FCHECK(d.ed.pressControl("cp:mk:feather"));  // the diamond keys it
    d.paint();
    FCHECK(masks()[0].at("feather").contains("keys"));
    d.ed.key(0x2E, 0);  // Delete, with the pointer's work on the picture: the mask, not the clip
    d.paint();
    FCHECK(masks().empty() && d.ed.clipCountForTests() == 3);

    // the sequence's own grade is another place
    d.host.answers.push_back("Black and White");
    FCHECK(d.ed.pressControl("cm:add:Sequence"));
    d.paint();
    FCHECK(modes().size() == 1);
    std::vector<unsigned char> frame(1920 * 1080 * 4);
    const qd_id grade = qd_sequence_grade(d.ed.projectForTests(), d.seq);
    FCHECK(grade != 0 && std::string(qd_effect_copy(d.ed.projectForTests(), d.seq, grade, 0)).empty());
    // short and narrow windows keep every control apart
    for (const auto& [id, r] : d.ed.hitPlacesForTests()) {
        if (id.rfind("cm:knob:", 0) != 0) continue;
        for (const auto& [other, q] : d.ed.hitPlacesForTests())
            if (other.rfind("cm:knob:", 0) == 0 && other != id && other.find(id) == std::string::npos && id.find(other) == std::string::npos)
                FCHECK(r.right() <= q.x || q.right() <= r.x || r.bottom() <= q.y || q.bottom() <= r.y);
    }
}

// In the mirrored interface a press lands on what is drawn under the pointer: panels that read from the right are drawn
// there by the canvas, and the pointer has to follow them.
FTEST(filmdraft_a_press_lands_where_it_is_drawn_when_mirrored) {
    Desk d("fd_hand_mirrored");
    if (!d.ready) return;
    std::ofstream(d.host.dir + "/preferences.json") << "{\"Appearance/Interface language\":\"\xd8\xa7\xd9\x84\xd8\xb9\xd8\xb1\xd8\xa8\xd9\x8a\xd8\xa9\",\"Appearance/Right-to-left panel layout\":true}";
    d.ed.reloadPrefsForTests();
    d.paint();
    FCHECK(d.ed.rtlLayout());
    const auto [x, y] = d.spot("ws:Color");
    FCHECK(x < 720);  // the workspaces are on the left now
    d.ed.mouseMove(x, y, 0, false);
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    FCHECK(d.group("color_controls").w > 0);
    const auto [kx, ky] = d.spot("cm:knob:contrast");
    FCHECK(kx > 720);  // the first control is the rightmost
    d.drag(kx, ky, kx, ky - 40);
    const auto all = d.ed.hitPlacesForTests();
    const auto at = std::find_if(all.begin(), all.end(), [](const auto& h) { return h.first == "cm:draw" || h.first == "pgm:pic"; });
    FCHECK(at != all.end());
    // a panel that keeps its direction still answers where it is
    d.ed.command("workspace:Editing");
    d.paint();
    const double before = d.ed.positionForTests();
    const auto [rx, ry] = d.spot("tl:ruler");
    d.ed.mouseDown(rx + 60, ry, 0, false, 0);
    d.ed.mouseUp(rx + 60, ry, 0);
    d.paint();
    FCHECK(d.ed.positionForTests() > before);
}

// A window goes with the hand that holds its title, left for left and right for right, in both layouts; and it stays where
// it was put while its pages are turned.
FTEST(filmdraft_a_window_goes_with_the_hand_in_both_layouts) {
    for (const bool mirrored : {false, true}) {
        Desk d(mirrored ? "fd_hand_window_rtl" : "fd_hand_window");
        if (!d.ready) return;
        std::ofstream(d.host.dir + "/preferences.json") << "{\"General/First run\":\"done\",\"Appearance/Right-to-left panel layout\":" << (mirrored ? "true" : "false") << "}";
        d.ed.reloadPrefsForTests();
        d.paint();
        FCHECK(d.ed.rtlLayout() == mirrored);
        const auto title = [&] {
            draftui::Rect at{};
            for (const auto& [name, r] : d.ed.hitPlacesForTests())
                if (name == "dlg:move") at = r;  // the last one is the window on top
            return at;
        };
        for (const char* page : {"prefs:Labels", "prefs:Appearance"}) {
            d.ed.command(page);
            d.paint();
            const auto from = title();
            FCHECK(from.w > 100);
            const float x = from.x + from.w / 2, y = from.y + 15;
            d.drag(x, y, x + 120, y + 40);
            d.paint();
            FCHECK(std::fabs(title().x - from.x - 120) < 1.5f && std::fabs(title().y - from.y - 40) < 1.5f);
            d.drag(x + 120, y + 40, x - 80, y);
            d.paint();
            FCHECK(std::fabs(title().x - from.x + 80) < 1.5f && std::fabs(title().y - from.y) < 1.5f);
            d.ed.key(fd::KeyEscape, 0);
            d.paint();
            FCHECK(d.ed.dialogOpen().empty());
        }
        // The window of colours over Preferences: it goes with the hand while Preferences stays where it is, and OK takes it
        // away as it came, in a moment and not at once.
        d.ed.command("prefs:Labels");
        d.paint();
        const auto under = title();
        std::string swatch;
        for (const auto& [name, r] : d.ed.hitPlacesForTests())
            if (swatch.empty() && name.starts_with("pref:") && name.ends_with(":colour")) swatch = name;
        FCHECK(!swatch.empty() && d.ed.pressControl(swatch));
        d.paint();
        FCHECK(d.ed.dialogOpen() == "colour");
        const auto from = title();
        const float x = from.x + from.w / 2, y = from.y + 15;
        d.drag(x, y, x - 150, y + 60);
        d.paint();
        FCHECK(std::fabs(title().x - from.x + 150) < 1.5f && std::fabs(title().y - from.y - 60) < 1.5f);
        const auto raw = [&] {
            d.canvas->begin();
            d.ed.paint(*d.canvas, 1440, 900);
            FCHECK(d.canvas->end().ok());
        };
        FCHECK(d.ed.pressControl("dlg:ok"));
        raw();
        FCHECK(d.ed.dialogOpen() == "preferences" && d.ed.overGoingForTests());
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        raw();
        FCHECK(!d.ed.overGoingForTests());
        FCHECK(std::fabs(title().x - under.x) < 1.5f && std::fabs(title().y - under.y) < 1.5f);
    }
}

// Waits for an export or a render to let go, running what it posts, and says whether it did in time.
bool workEnds(Cut& t) {
    for (int i = 0; i < 6000 && (t.ed.exporting() || t.ed.rendering()); ++i) {
        t.host.pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return !t.ed.exporting() && !t.ed.rendering();
}

// Export Media, then Escape: it stops, nothing half written is left, and a cancel is not reported as a failure.
FTEST(filmdraft_an_export_can_be_cancelled) {
    Cut t("qd-hands-cancel-export");
    t.host.queued = true;
    t.host.saveTo = t.host.dir + "/film.mp4";
    t.ed.exportForTests();
    FCHECK(t.ed.exporting());
    FCHECK(t.ed.key(fd::KeySpace, 0));  // the card takes the keys: nothing plays or cuts under it
    FCHECK(t.ed.key(fd::KeyEscape, 0));
    FCHECK(workEnds(t));
    FCHECK(t.host.asks.empty());
    FCHECK(!fs::exists(t.host.saveTo));
    FCHECK(t.host.quits == 0);
}

// Closing the window during an export asks once; No keeps going, Yes stops it and then closes by itself.
FTEST(filmdraft_quitting_during_an_export_stops_it_and_quits) {
    Cut t("qd-hands-quit-export");
    t.host.queued = true;
    FCHECK(t.ed.mayStopWork());  // nothing running: nothing asked
    FCHECK(t.host.asks.empty());
    t.host.saveTo = t.host.dir + "/film.mp4";
    t.ed.exportForTests();
    t.host.answer = 1;
    FCHECK(!t.ed.mayStopWork());
    FCHECK(t.ed.exporting());
    t.host.answer = 0;
    FCHECK(!t.ed.mayStopWork());
    FCHECK(!t.ed.mayStopWork());  // a second press of X while it stops does not ask again
    FCHECK(t.host.asks.size() == 2);
    FCHECK(workEnds(t));
    FCHECK(t.host.quits == 1);
    FCHECK(t.ed.mayStopWork());
    FCHECK(t.host.asks.size() == 2);
}

// The same for Render In to Out; and an editor that goes away mid-render does not wait for the end of it or crash.
FTEST(filmdraft_a_render_can_be_cancelled_and_left) {
    {
        Cut t("qd-hands-cancel-render");
        t.host.queued = true;
        t.ed.renderForTests(0, 6);
        FCHECK(t.ed.rendering());
        FCHECK(t.ed.key(fd::KeyEscape, 0));
        FCHECK(workEnds(t));
        FCHECK(t.host.asks.empty());
    }
    Cut left("qd-hands-leave-render");
    left.host.queued = true;
    left.ed.renderForTests(0, 6);
}

// The Export page: the settings stand in Premiere's order and scroll, a preset fills the bit rates in, and the file is
// written at the size, the rate and with the sound the page shows.
FTEST(filmdraft_the_export_page_writes_what_it_shows) {
    Desk d("qd-hands-export-page");
    if (!d.ready) return;  // no drawing on this system
    const auto press = [&](const std::string& id, const std::string& answer = {}) {
        if (!answer.empty()) d.host.answers = {answer};
        const auto [x, y] = d.spot(id);
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    const auto shown = [&](const std::string& id) {
        const auto all = d.ed.hitPlacesForTests();
        const auto at = std::find_if(all.begin(), all.end(), [&](const auto& h) { return h.first == id; });
        return at == all.end() ? -1.f : at->second.y;
    };
    const auto reveal = [&](const std::string& id) {
        const auto [x, y] = d.spot("exp:list");
        for (int i = 0; i < 40 && shown(id) < 0; ++i) {
            d.ed.wheel(x, y, -1, 0);
            d.paint();
        }
        FCHECK(shown(id) >= 0);
    };
    press("mode:Export");
    // Every section starts closed, all of them in sight; one opens from its own line.
    FCHECK(shown("exp:preset") >= 0 && shown("exp:size") < 0 && shown("exp:section:general") > shown("exp:section:video"));
    press("exp:section:video");
    FCHECK(shown("exp:size") < 0 && shown("exp:follow:size") > shown("exp:preset"));  // it follows the source until its box is cleared
    press("exp:preset", "2");  // Adaptive Low Bitrate
    press("exp:follow:size");
    FCHECK(shown("exp:size") > shown("exp:preset"));
    press("exp:size", "1");    // the next size under the sequence's
    reveal("exp:rest");
    FCHECK(shown("exp:rate") < 0);
    press("exp:rest");  // More
    reveal("exp:rate");
    press("exp:rate", "0");    // CBR: there is no maximum to set then
    reveal("exp:target");
    FCHECK(shown("exp:most") < 0);
    reveal("exp:section:audio");
    press("exp:section:audio");
    reveal("exp:channels");
    press("exp:channels", "1");
    reveal("exp:section:general");
    press("exp:section:general");
    reveal("exp:previews");
    // A section closes and opens again from its heading, and the fixed part is never covered by what has scrolled.
    FCHECK(shown("exp:preset") >= 0 && shown("exp:size") < 0);
    d.host.queued = true;
    press("exp:go");
    FCHECK(workEnds(d));
    for (const auto& a : d.host.asks) std::printf("  %s\n", a.c_str());
    std::string file;
    for (const auto& e : fs::recursive_directory_iterator(d.host.dir))
        if (e.path().extension() == ".mp4") file = e.path().string();
    // A machine with no graphics card and without the separate encoder program has nothing that writes H.264: the page
    // then says so, and that is all there is to check. Every check still runs, so the suite's size is the same everywhere.
    const bool none = std::any_of(d.host.asks.begin(), d.host.asks.end(), [](const std::string& a) {
        return a.find("no video encoder could be opened") != std::string::npos || a.find("this build has no h264 encoder") != std::string::npos;
    });
    FCHECK(none == file.empty());
    qd_media_info info{};
    FCHECK(none || qd_media_probe(file.c_str(), &info) == 1);
    FCHECK(none || (info.width == 1280 && info.height == 720));
    FCHECK(none || (info.channels == 1 && info.sample_rate == 48000));
}

// The switches of the page do what they say: a file without its sound, a file without its picture, up to the end as it was
// moved on the page's own bar, and handed to the service that is switched on.
FTEST(filmdraft_the_export_page_leaves_out_what_is_switched_off) {
    Desk d("qd-hands-export-switches");
    if (!d.ready) return;  // no drawing on this system
    const auto press = [&](const std::string& id, const std::string& answer = {}, float by = 0) {
        if (!answer.empty()) d.host.answers = {answer};
        const auto [x, y] = d.spot(id);
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        if (by != 0) d.ed.mouseMove(x + by, y, 0, true);
        d.ed.mouseUp(x + by, y, 0);
        d.paint();
    };
    const auto written = [&](const std::string& ext) {
        for (const auto& e : fs::recursive_directory_iterator(d.host.dir))
            if (e.path().extension() == ext) return e.path().string();
        return std::string();
    };
    const double whole = qd_sequence_duration(d.ed.projectForTests(), d.seq);
    press("mode:Export");
    press("exp:format", "=QuickTime ProRes 422");  // written by the engine itself on every machine
    press("exp:use:audio");
    press("exp:range:out", {}, -560);
    press("exp:dest:to:youtube");
    d.host.queued = true;
    press("exp:go");
    FCHECK(workEnds(d));
    qd_media_info info{};
    FCHECK(qd_media_probe(written(".mov").c_str(), &info) == 1);
    FCHECK(info.width > 0 && info.channels == 0);
    FCHECK(info.duration > 0 && info.duration < whole - 0.1);
    FCHECK(d.host.opened == std::vector<std::string>{"https://www.youtube.com/upload"} && d.host.revealed.size() == 1);
    d.paint();  // the card of the export is gone
    // The sound alone.
    press("exp:dest:to:youtube");
    press("exp:use:audio");
    press("exp:use:video");
    press("exp:go");
    FCHECK(workEnds(d));
    const std::string sound = written(".m4a").empty() ? written(".wav") : written(".m4a");
    info = {};
    FCHECK(qd_media_probe(sound.c_str(), &info) == 1);
    FCHECK(info.width == 0 && info.channels == 2);
    FCHECK(d.host.opened.size() == 1);
    for (const auto& a : d.host.asks) std::printf("  %s\n", a.c_str());
}

// What the fields hold is kept under a name, comes back when it is chosen, and is gone when it is deleted.
FTEST(filmdraft_the_export_page_keeps_a_preset) {
    Desk d("qd-hands-export-preset");
    if (!d.ready) return;  // no drawing on this system
    const auto press = [&](const std::string& id, const std::string& answer = {}) {
        if (!answer.empty()) d.host.answers = {answer};
        const auto [x, y] = d.spot(id);
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    const fs::path kept = fs::path(d.host.settingsDir()) / "Export Presets.json";
    const auto presets = [&] {
        std::ifstream in(kept, std::ios::binary);
        const auto all = qd::Json::parse(std::string((std::istreambuf_iterator<char>(in)), {}));
        return all && all.value().isArray() ? all.value() : qd::Json::array();
    };
    press("mode:Export");
    press("exp:format", "=QuickTime ProRes 422");
    press("exp:use:audio");
    press("exp:more:preset", "save");
    FCHECK(d.ed.dialogForTests() == "edit-text");
    d.ed.key(13, 0);
    d.paint();
    FCHECK(presets().asArray().size() == 1);
    FCHECK(presets().asArray().size() == 1 && presets().asArray()[0].at("format").asString() == "prores-mov" && !presets().asArray()[0].at("sound").asBool(true));
    press("exp:preset", "0");
    press("exp:preset", "=My preset");
    press("exp:more:preset", "delete");
    FCHECK(presets().asArray().empty());
}

// The tool strip is pulled wider and its tools take the room, column after column up to one row; pulled back it is one
// column again, and what the rest of the window had is still there.
FTEST(filmdraft_the_tools_spread_out_as_their_strip_is_pulled) {
    Desk d("qd-hands-tools-wide");
    if (!d.ready) return;  // no drawing on this system
    const auto place = [&](const std::string& id) {
        const auto all = d.ed.hitPlacesForTests();
        const auto at = std::find_if(all.begin(), all.end(), [&](const auto& h) { return h.first == id; });
        return at == all.end() ? draftui::Rect{} : at->second;
    };
    const auto pull = [&](float by) {  // the edge between the tools and the timeline
        const draftui::Rect g = d.group("tools");
        d.drag(g.right() + 2, g.y + g.h / 2, g.right() + 2 + by, g.y + g.h / 2);
        d.paint();
    };
    const draftui::Rect before = d.group("tools"), project = d.group("project"), line = d.group("timeline");
    FCHECK(place("tool:select").x == place("tool:track").x && place("tool:select").y < place("tool:track").y);
    pull(72);
    FCHECK(std::abs(d.group("tools").w - before.w - 72) <= 2);
    FCHECK(place("tool:ripple").y == place("tool:select").y && place("tool:blade").y > place("tool:select").y);  // three in a row
    pull(300);
    FCHECK(place("tool:type").y == place("tool:select").y && place("tool:type").x > place("tool:hand").x);  // all in one
    FCHECK(std::abs(d.group("project").w - project.w) <= 2);  // the timeline gave the room, nobody else
    pull(-600);  // past one column: it stays one, and the strip is pushed along
    FCHECK(std::abs(d.group("tools").w - before.w) <= 2 && place("tool:select").x == place("tool:track").x);
    FCHECK(d.group("project").w < project.w && d.group("timeline").w > line.w);
}

// Add to Queue: the job is written behind the work with what the page shows, its panel opens, and closing asks while it runs.
FTEST(filmdraft_the_export_page_can_queue_its_job) {
    Desk d("qd-hands-export-queue");
    if (!d.ready) return;  // no drawing on this system
    const auto press = [&](const std::string& id) {
        const auto [x, y] = d.spot(id);
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    press("mode:Export");
    press("exp:queue");
    FCHECK(!d.ed.exporting());  // nothing stands over the work
    FCHECK(d.ed.checkedForTests("Export Queue"));
    const auto told = [&] {
        for (const auto& e : d.ed.eventsForTests())
            if (e == "Export finished" || e == "Export failed") return e;
        return std::string();
    };
    std::string end;
    for (int i = 0; i < 6000 && end.empty(); ++i) {
        d.ed.tick();
        end = told();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    FCHECK(!end.empty());
    std::string file;
    for (const auto& e : fs::recursive_directory_iterator(d.host.dir))
        if (e.path().extension() == ".mp4") file = e.path().string();
    FCHECK((end == "Export finished") == !file.empty());  // a machine that writes no H.264 says so instead
}

// The commands that used to be greyed out: rulers and guides over the picture, a held frame, synchronizing, markers.
FTEST(filmdraft_the_view_and_clip_commands_do_their_work) {
    Desk d("qd-hands-commands");
    if (!d.ready) return;  // no drawing on this system
    const auto run = [&](const char* cmd) {
        FCHECK(d.ed.enabledForTests(cmd));
        d.ed.command(cmd);
        d.paint();
    };
    run("Show Rulers");
    FCHECK(d.ed.checkedForTests("Show Rulers"));
    // A guide pulled out of the ruler on the left, let go over the picture; then taken off it again.
    const auto picture = d.ed.pictureForTests();
    const auto pull = [&](float fx, float fy, float x, float y) {
        d.ed.mouseMove(fx, fy, 0, false);
        d.ed.mouseDown(fx, fy, 0, false, 0);
        d.ed.mouseMove((fx + x) / 2, (fy + y) / 2, 0, true);
        d.ed.mouseMove(x, y, 0, true);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    const auto [rx, ry] = d.spot("pgm:ruler-y");
    pull(rx, ry, picture.x + picture.w * 0.501f, ry);
    const auto kept = d.ed.guidesForTests();
    FCHECK(kept.size() == 1 && kept[0].second && kept[0].first == 0.5);  // it snapped to the middle
    const auto [gx, gy] = d.spot("pgm:guide0");
    pull(gx, gy, picture.x - 60, gy);
    FCHECK(d.ed.guidesForTests().empty() && !d.ed.enabledForTests("Clear Guides"));
    run("Show Rulers");
    FCHECK(!d.ed.checkedForTests("Show Rulers"));

    run("Workspaces Bar");
    FCHECK(!d.ed.checkedForTests("Workspaces Bar"));
    run("Workspaces Bar");

    const std::size_t before = d.ed.clipCountForTests();
    d.ed.command("Deselect All");
    d.ed.seekForTests(1.0);
    d.paint();
    run("Add Frame Hold");
    FCHECK(d.ed.clipCountForTests() > before);
    d.ed.command("Undo");
    FCHECK(d.ed.clipCountForTests() == before);  // one step
}

// Every dialog a command opens is drawn and can be left. Five of them dimmed the whole program and showed nothing.
FTEST(filmdraft_every_clip_dialog_is_drawn) {
    Desk d("qd-hands-dialogs");
    if (!d.ready) return;  // no drawing on this system
    int opened = 0;
    for (const char* cmd : {"Speed/Duration…", "Audio Gain…", "Nest…", "Create Proxies…", "Export Frame", "Create Multi-Camera Source Sequence…",
                            "Normalize Mix Track…", "Auto Ducking…", "Remove Attributes…", "Paste Attributes…", "Synchronize…", "Frame Hold Options…", "Add Guide…"}) {
        d.ed.command("Select All");
        d.ed.command("Copy");
        if (!d.ed.enabledForTests(cmd)) continue;
        d.ed.command(cmd);
        d.paint();
        const auto& hits = d.ed.hitsForTests();
        const auto has = [&](const char* id) { return std::ranges::any_of(hits, [&](const auto& h) { return h.id == id; }); };
        if (!has("dlg:modal")) continue;  // it answered with a message instead (a track with no sound)
        FCHECK(has("dlg:ok") && has("dlg:cancel"));
        if (!has("dlg:ok")) std::printf("  not drawn: %s\n", cmd);
        ++opened;
        const auto [x, y] = d.spot("dlg:cancel");
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    }
    FCHECK(opened >= 8);
}

// A file with a picture that cuts from one shot to another at 1 s, and its sound: 2 s at 25.
static std::string twoShots(const char* name = "qd-hands-two-shots.mp4", int w0 = 160, int h0 = 90) {
    const auto p = fs::temp_directory_path() / name;
    qd::EncodeSettings es;
    es.width = w0;
    es.height = h0;
    es.frameRate = qd::FrameRate{qd::Rational(25)};
    es.videoCodec = "mpeg4";
    es.hardware = qd::HardwareMode::Off;
    es.withAudio = true;
    es.audioFormat = qd::AudioFormat{48000, 2};
    auto w = qd::createMediaWriter(p.string(), es);
    if (!w) return {};
    const auto tone = qd::audio::sine(300, 1920, 48000);
    for (int i = 0; i < 50; ++i) {
        const float k = float(i % 10) * 0.01f;
        if (!w.value()->writeVideo(qd::ops::solid(w0, h0, i < 25 ? qd::Color(0.7f + k, 0.2f, 0.1f, 1) : qd::Color(0.1f, 0.3f, 0.7f + k, 1))) || !w.value()->writeAudio(tone)) return {};
    }
    return w.value()->finish() ? p.string() : std::string();
}

// The fx mark of a clip says what was done to it, on a sound clip as on a picture.
FTEST(filmdraft_the_fx_mark_tells_what_was_done_to_a_clip) {
    const std::string file = twoShots();
    FCHECK(!file.empty());
    Desk d("qd-hands-fx-mark");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id seq = d.ed.sequenceForTests();
    const qd_id video = qd_track_add(p, seq, 0), audio = qd_track_add(p, seq, 1);
    qd_id made[2] = {};
    FCHECK(qd_clip_add_media_linked(p, seq, video, audio, file.c_str(), 0, 0, 1, made, 2) == 2);
    const qd_id picture = made[0], sound = made[1];
    FCHECK(picture != 0 && sound != 0);
    const auto marks = [&](qd_id id) {
        d.ed.refreshForTests();
        return d.ed.fxMarkForTests(id);
    };
    FCHECK(marks(picture) == 0 && marks(sound) == 0);
    qd_clip_set_volume(p, seq, sound, -6, -1);
    FCHECK(marks(sound) == 1);                                                  // what every clip has was changed
    FCHECK(qd_audio_effect_add(p, seq, audio, sound, "afx.delay") != 0);
    FCHECK(marks(sound) == 3 && marks(picture) == 0);                           // and an effect was added
    FCHECK(qd_effect_add(p, seq, picture, "fx.blur.directional") != 0);
    FCHECK(marks(picture) == 2);                                                // only the effect
}

// The Audio Track Mixer, by hand: a fader, a balance, a mute, and what is played writes automation; and the window of a
// sound effect, whose knobs reach the effect and which goes when the effect goes.
FTEST(filmdraft_the_track_mixer_and_the_effect_windows_answer_the_hand) {
    const std::string file = twoShots();
    FCHECK(!file.empty());
    Desk d("qd-hands-mixer");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id seq = d.ed.sequenceForTests();
    d.ed.command("Audio Track Mixer");
    d.paint();
    const auto strips = [&] { return qd::Json::parse(qd_mixer_json(p, seq, 0)).value(); };
    const auto first = strips().asArray().at(0);
    const std::string id = std::to_string(first.at("id").asU64(0));
    const qd_id track = first.at("id").asU64(0);
    const auto pull = [&](const std::string& what, float dx, float dy) {
        const auto [x, y] = d.spot(what.c_str());
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseMove(x + dx, y + dy, 0, true);
        d.ed.mouseUp(x + dx, y + dy, 0);
        d.paint();
    };
    pull("mix:pan:" + id, 30, 0);
    FCHECK(strips().asArray()[0].at("pan").asNumber() > 0.2);
    pull("mix:fader:" + id, 0, 30);
    const double after = strips().asArray()[0].at("volumeDb").asNumber();
    FCHECK(after != 0);
    FCHECK(qd_undo(p) == 1 && strips().asArray()[0].at("volumeDb").asNumber() == 0);  // one pull, one step
    d.ed.refreshForTests();
    d.paint();
    pull("mix:M:" + id, 0, 0);
    FCHECK(strips().asArray()[0].at("muted").asBool());
    pull("mix:M:" + id, 0, 0);

    // A window for an effect of the track.
    const qd_id fx = qd_audio_effect_add(p, seq, track, 0, "afx.analog_delay");
    d.ed.refreshForTests();
    d.ed.openSoundWindowForTests(track, fx);
    const auto windows = d.ed.floating();
    FCHECK(windows.size() == 1 && windows[0].title.find("Analog Delay") == 0);
    if (windows.empty()) return;
    const std::string panel = windows[0].panel, sw = "sw:" + std::to_string(fx) + ":";
    const auto show = [&] {
        d.canvas->begin();
        d.ed.paintFloating(*d.canvas, panel, windows[0].w, windows[0].h);
        FCHECK(d.canvas->end().ok());
    };
    const auto setting = [&](const char* key) { return strips().asArray()[0].at("effects").asArray()[0].at("params").at(key).asNumber(); };
    show();
    const auto inWindow = [&](const std::string& what, float dx) {
        d.ed.pointerOn(panel);
        const auto [x, y] = d.spot(what.c_str());
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseMove(x + dx, y, 0, true);
        d.ed.mouseUp(x + dx, y, 0);
        d.ed.pointerOn("");
        show();
    };
    inWindow(sw + "mode2", 0);
    FCHECK(setting("mode") == 2);
    inWindow(sw + "wet", 40);
    FCHECK(setting("wet") > 55);
    inWindow(sw + "power", 0);
    FCHECK(!strips().asArray()[0].at("effects").asArray()[0].at("enabled").asBool());
    FCHECK(qd_clip_effect_edit(p, seq, track, fx, "remove", 0) == 1);
    d.ed.refreshForTests();
    d.ed.tick();
    FCHECK(d.ed.floating().empty());

    // Written while it plays: the hand is heard at once, and leaves keyframes when the sequence stops.
    if (qd_clip_add_media(p, seq, track, file.c_str(), 0, 0, 0) == 0) return;
    d.ed.refreshForTests();
    FCHECK(qd_track_set(p, seq, track, "automation", 2) == 1);
    d.ed.seekForTests(0);
    d.paint();
    pull("mix:go:play", 0, 0);
    const auto run = [&](int ms) {
        for (int i = 0; i < ms / 10; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            d.host.pump();
            d.ed.tick();
        }
        d.paint();
    };
    FCHECK(d.ed.playingForTests());
    run(250);
    pull("mix:fader:" + id, 0, 30);
    run(250);
    pull("mix:go:play", 0, 0);
    run(60);
    const auto written = strips().asArray()[0];
    FCHECK(written.at("volumeAnimated").asBool());
}

// Essential Sound: a clip is said to be speech, its switches are real effects on it, and one switch undone is one step.
FTEST(filmdraft_essential_sound_puts_real_effects_on_the_clip) {
    const std::string file = twoShots();
    FCHECK(!file.empty());
    Desk d("qd-hands-essential-sound");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id seq = d.ed.sequenceForTests(), track = qd_track_add(p, seq, 1);
    const qd_id clip = qd_clip_add_media(p, seq, track, file.c_str(), 0, 0, 0);
    if (!clip) return;
    d.ed.selectForTests({clip});
    d.ed.refreshForTests();
    d.ed.command("Essential Sound");
    d.paint();
    const auto info = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0}}";
        return qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result");
    };
    FCHECK(info().at("soundKind").asNumber() == -1);
    FCHECK(d.ed.pressControl("es:kind:Dialogue"));
    d.paint();
    FCHECK(info().at("soundKind").asNumber() == 0);
    FCHECK(d.ed.pressControl("es:afx.denoise:amount:on"));
    d.paint();
    const auto on = info().at("audioEffects");
    FCHECK(on.size() == 1 && on.asArray()[0].at("type").asString() == "afx.denoise" && on.asArray()[0].at("enabled").asBool());
    FCHECK(d.ed.pressControl("es:part:Repair:on"));  // the switch of the whole part passes over it, and keeps it
    d.paint();
    FCHECK(info().at("audioEffects").size() == 1 && !info().at("audioEffects").asArray()[0].at("enabled").asBool());
    FCHECK(qd_undo(p) == 1 && info().at("audioEffects").asArray()[0].at("enabled").asBool());
    FCHECK(qd_undo(p) == 1 && info().at("audioEffects").size() == 0);
}

FTEST(filmdraft_the_project_tools_do_their_work) {
    const std::string file = twoShots();
    FCHECK(!file.empty());
    Desk d("qd-hands-tools");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const auto settle = [&] {  // work on a thread of its own ends, and what it posted has run
        for (int i = 0; i < 1500 && (d.ed.workingForTests() || i < 2); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            d.host.pump();
        }
        FCHECK(!d.ed.workingForTests());
        d.paint();
    };
    d.host.queued = true;
    const auto run = [&](const char* cmd) {
        const bool can = d.ed.enabledForTests(cmd);
        if (!can) std::printf("  cannot: %s\n", cmd);
        FCHECK(can);
        d.ed.command(cmd);
        d.paint();
    };
    const auto press = [&](const char* id, unsigned mods = 0) {
        const auto [x, y] = d.spot(id);
        d.ed.mouseMove(x, y, mods, false);
        d.ed.mouseDown(x, y, 0, false, mods);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    d.ed.importFilesForTests({file});
    settle();
    const auto panel = [&] { return qd::Json::parse(qd_panel_json(p)).value(); };
    const auto items = [&] { return panel().at("items").size(); };
    FCHECK(items() == 1);

    // Analyze Content: a bin with a subclip for each of the two shots.
    FCHECK(d.ed.selectMediaForTests(d.ed.mediaPathsForTests().front()));
    run("Analyze Content…");
    press("dlg:ok");
    settle();
    FCHECK(items() == 3 && panel().at("bins").size() == 1);
    int subs = 0;
    const auto analyzed = panel();  // by name: a loop over a part of a value that is gone reads what is no longer there
    for (const auto& it : analyzed.at("items").asArray())
        if (it.at("subclip").asBool()) ++subs, FCHECK(std::fabs(it.at("duration").asNumber() - 1.0) < 0.021);
    FCHECK(subs == 2);

    // Automate to Sequence at the playhead, past what is there: the two subclips one after another.
    d.ed.seekForTests(6.0);
    const auto clipsBefore = d.ed.clipCountForTests();
    run("Automate to Sequence…");
    press("dlg:ok");
    const auto placed = d.ed.clipCountForTests();
    // Every file shown, picture and sound each, and nothing for the sequence that is listed among them: its row was once
    // taken for a file that is not there.
    const auto [files, sequences] = d.ed.rowsForTests();
    FCHECK(files >= 1 && sequences >= 1 && placed == clipsBefore + std::size_t(files) * 2);
    // From the first file to the last with Shift: the files between them, and no sequence.
    const auto paths = d.ed.mediaPathsForTests();
    d.ed.pickMediaForTests(0, 0);
    d.ed.pickMediaForTests(int(paths.size()) - 1, fd::ModShift);
    FCHECK(d.ed.pickedCountForTests() >= 2 && d.ed.pickedCountForTests() <= paths.size());
    d.ed.pickMediaForTests(0, 0);

    // Sequence Settings, and undo brings the frame back.
    int w = 0, h = 0, num = 0, den = 0, rate = 0;
    run("Sequence Settings…");
    press("dlg:ok");
    run("Find…");
    FCHECK(d.ed.dialogForTests() == "find");
    (*d.ed.dialogTextForTests())["words"] = "two-shots";
    press("dlg:ok");
    FCHECK(d.ed.dialogForTests() == "find");  // it stays for the next one
    press("dlg:cancel");
    FCHECK(d.ed.dialogForTests().empty());

    // A search bin fills itself.
    FCHECK(qd_search_bin_add(p, "two-shots", 0) != 0 && qd_search_bin_add(p, "", 0) == 0);
    d.ed.refreshForTests();
    d.paint();

    // Scene Edit Detection on a clip of the whole file: one cut more.
    FCHECK(qd_sequence_format(p, d.seq, &w, &h, &num, &den, &rate) == 1 && w > 0 && rate == 48000);
    qd_id ids[4];
    FCHECK(qd_clip_add_media_linked(p, d.seq, d.v, 0, file.c_str(), 20, 0, 0, ids, 4) == 1);
    d.ed.refreshForTests();
    d.ed.selectForTests({ids[0]});
    const auto n = d.ed.clipCountForTests();
    run("Scene Edit Detection…");
    press("dlg:ok");
    settle();
    FCHECK(d.ed.clipCountForTests() == n + 1);
    d.ed.command("Undo");
    FCHECK(d.ed.clipCountForTests() == n);

    // Render Audio, and the mix is there; Make Offline and back.
    run("Render Audio");
    settle();
    FCHECK(qd_audio_rendered(p, d.seq) == 1);
    d.ed.selectForTests({ids[0]});
    d.host.answer = 0;
    run("Make Offline…");
    FCHECK(!panel().at("items").asArray()[0].at("online").asBool());
    d.ed.command("Undo");
    FCHECK(panel().at("items").asArray()[0].at("online").asBool());

    // The switches.
    run("Ripple Sequence Markers");
    FCHECK(d.ed.checkedForTests("Ripple Sequence Markers"));
    run("Ripple Sequence Markers");
    run("Toggle Full Screen");
    FCHECK(d.ed.checkedForTests("Toggle Full Screen"));
    d.ed.key(fd::KeyEscape, 0);
    FCHECK(!d.ed.checkedForTests("Toggle Full Screen"));
    d.paint();
    press("prj:freeform");
    press("prj:grid");
    const auto bins = panel().at("bins").size();
    run("New Bin");
    FCHECK(panel().at("bins").size() == bins + 1);
    run("Refresh All Projects");
    for (const auto& a : d.host.asks) std::printf("  asked: %s\n", a.c_str());
}

// The playhead of the timeline is the same drawing wherever it stands, on every screen: between two pixels it went soft
// and sharp by turns as it ran, and trembled when the timeline was looked at closely. Clips keep their distance as well.
FTEST(filmdraft_the_playhead_is_as_sharp_wherever_it_stands) {
    for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f}) {
        Desk d("fd_hand_playhead");
        if (!d.ready) return;
        auto c = draftui::Canvas::create(int(1440 * scale), int(900 * scale), draftui::Scale(scale));
        FCHECK(c.ok());
        if (!c) return;
        d.canvas = std::move(c.value());
        FCHECK(d.canvas->loadFonts(QD_DRAFTUI_FONTS).ok());
        d.paint();
        const int row = int(std::lround((d.spot("tl:ruler").second + 27 - 2) * scale));  // through the point of its head
        std::vector<unsigned> first;
        bool told = false;
        for (int i = 0; i < 24; ++i) {
            d.ed.seekForTests(1.0 + i * 0.0417);
            d.paint();
            const int at = int(std::lround(d.ed.timeXForTests(d.ed.positionForTests()) * scale)), reach = int(8 * scale);
            std::vector<unsigned> now;
            for (int x = at - reach; x <= at + reach; ++x) now.push_back(unsigned(d.canvas->pixel(x, row).rgba));
            if (first.empty()) first = now;
            if (now != first && !told) {  // what was there instead, once
                told = true;
                for (std::size_t x = 0; x < now.size(); ++x)
                    if (now[x] != first[x]) std::printf("  scale %.2f, place %d, pixel %d: %08x, was %08x\n", double(scale), i, int(x) - reach, now[x], first[x]);
            }
            FCHECK(now == first);
            FCHECK(std::set<unsigned>(now.begin(), now.end()).size() > 1);  // it is there
        }
    }
}

// The right-click menus of clips, Project items and track headers.
FTEST(filmdraft_the_right_click_menus_do_their_work) {
    const std::string small = twoShots(), large = twoShots("qd-hands-large.mp4", 640, 360), other = twoShots("qd-hands-other.mp4", 320, 180);
    Desk d("qd-hands-right-click");
    if (!d.ready || small.empty() || large.empty() || other.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const auto run = [&](const char* cmd) {
        const bool can = d.ed.enabledForTests(cmd);
        if (!can) std::printf("  cannot: %s\n", cmd);
        FCHECK(can);
        d.ed.command(cmd);
        d.paint();
    };
    d.ed.importFilesForTests({small});
    d.ed.refreshForTests();
    d.paint();
    FCHECK(d.ed.selectMediaForTests(small));

    // Every row of the two menus says something else than "cannot", or says why.
    for (const char* menu : {"CLIP IN TIMELINE", "PROJECT ITEM"})
        for (const auto& it : d.ed.contextItemsForTests(menu))
            if (!it.separator && !it.enabled) {
                if (it.reason.empty()) std::printf("  no reason given: %s\n", it.label.c_str());
                FCHECK(!it.reason.empty());
            }

    // A sequence as large as the clip, with the clip in it.
    const qd_id first = d.ed.sequenceForTests();
    run("New Sequence From Clip");
    const qd_id made = d.ed.sequenceForTests();
    FCHECK(made != first);
    int w = 0, h = 0, num = 0, den = 0, rate = 0;
    FCHECK(qd_sequence_format(p, made, &w, &h, &num, &den, &rate) == 1 && w == 160 && h == 90 && num == 25 * den);
    FCHECK(d.ed.clipCountForTests() == 2);  // its picture and its sound

    // Set to Frame Size takes a scale away; Reveal and Properties show the file.
    const auto timeline = [&] { return qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(made) + "\"}}").c_str(), "project.read")).value(); };
    qd_id picture = 0;
    const auto tl = timeline();
    for (const auto& t : tl.at("result").at("videoTracks").asArray())
        for (const auto& c : t.at("clips").asArray()) picture = qd_id(std::stoull(c.at("id").asString()));
    FCHECK(picture != 0);
    if (!picture) return;
    const auto scaleNow = [&] {
        const auto r = qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(made) + "\",\"clip\":\"" + std::to_string(picture) + "\",\"time\":0}}").c_str(), "project.read")).value();
        return r.at("result").at("motion").at("scale").asArray().at(0).asNumber();
    };
    FCHECK(qd_clip_set_motion(p, made, picture, "scale", 2.5, 2.5, -1, 0) == 1);
    d.ed.refreshForTests();
    d.ed.selectForTests({picture});
    FCHECK(near(scaleNow(), 2.5));
    run("Set to Frame Size");
    FCHECK(near(scaleNow(), 1));
    d.ed.command("Undo");
    FCHECK(near(scaleNow(), 2.5));
    // As an adjustment layer and as itself again; the file comes back with it.
    const auto kindNow = [&] {
        const auto t = timeline();
        std::string k;
        for (const auto& tr : t.at("result").at("videoTracks").asArray())
            for (const auto& c : tr.at("clips").asArray()) k = c.at("kind").asString() + " " + c.at("media").asString();
        return k;
    };
    d.ed.selectForTests({picture});
    run("Adjustment Layer");
    FCHECK(kindNow() == "adjustment " + small && d.ed.checkedForTests("Adjustment Layer"));
    run("Adjustment Layer");
    FCHECK(kindNow() == "media " + small);
    d.ed.selectForTests({picture});
    run("clip:Reveal File");
    FCHECK(!d.host.revealed.empty() && d.host.revealed.back() == small);
    run("clip:Properties");
    FCHECK(!d.host.asks.empty() && d.host.asks.back().find("160 x 90") != std::string::npos);
    run("Reveal in Project");
    run("item:Properties");
    FCHECK(d.host.asks.back().find(small) != std::string::npos);

    // The small file becomes the proxy of the large one, and the clip takes the large one.
    const auto asked = d.host.asks.size();
    d.host.opens = {large};
    run("Reconnect Full-Res Media…");
    FCHECK(d.host.asks.size() == asked);
    FCHECK(std::string(qd_proxy_for(p, large.c_str())) == small);
    FCHECK(d.ed.mediaPathsForTests() == std::vector<std::string>{large});
    // Interpret Footage at half the rate, and at its own again.
    FCHECK(d.ed.selectMediaForTests(large));
    const auto fpsNow = [&] { const auto j = qd::Json::parse(qd_panel_json(p)).value(); return j.at("items").asArray().at(0).at("fps").asNumber(); };
    run("Interpret Footage…");
    FCHECK(d.ed.dialogForTests() == "interpret");
    (*d.ed.dialogTextForTests())["fps"] = "12.5";
    const auto pressed = [&](const char* id) { const auto [px, py] = d.spot(id); d.ed.mouseMove(px, py, 0, false); d.ed.mouseDown(px, py, 0, false, 0); d.ed.mouseUp(px, py, 0); d.paint(); };
    pressed("dlg:rate1");
    pressed("dlg:ok");
    FCHECK(d.ed.dialogForTests().empty() && near(fpsNow(), 12.5));
    d.ed.command("Undo");
    FCHECK(near(fpsNow(), 25));
    // Another file in its place; and a proxy that does not belong to it is refused with the reason.
    FCHECK(d.ed.selectMediaForTests(large));
    d.host.opens = {other};
    run("Replace Footage…");
    FCHECK(d.ed.mediaPathsForTests() == std::vector<std::string>{other});
    FCHECK(d.ed.selectMediaForTests(other));
    d.host.opens = {small};
    run("Attach Proxies…");
    FCHECK(std::string(qd_proxy_for(p, other.c_str())) == small && d.host.asks.size() == asked);

    // Proxies on and off, and the effects of the Program monitor.
    const bool proxies = d.ed.checkedForTests("Toggle Proxies");
    run("Toggle Proxies");
    FCHECK(d.ed.checkedForTests("Toggle Proxies") != proxies);
    run("Global FX Mute");
    FCHECK(d.ed.checkedForTests("Global FX Mute"));
    run("Global FX Mute");

    // Transparency Grid and Show Audio Time Units, on and off.
    d.ed.seekForTests(0.5);
    FCHECK(d.ed.shownTimeForTests(0.5) == "00:00:00:12");
    for (const char* cmd : {"Transparency Grid", "Show Audio Time Units"}) {
        run(cmd);
        FCHECK(d.ed.checkedForTests(cmd));
        if (cmd[0] == 'S') FCHECK(d.ed.shownTimeForTests(0.5) == "00:00:00:24000");
        run(cmd);
        FCHECK(!d.ed.checkedForTests(cmd));
    }

    // A track's height from its menu, and its name.
    const qd_id v1 = d.ed.trackForTests("V1");
    const auto [tx, ty] = d.spot("trk:target:V1");
    d.host.answers = {"height:Large"};
    d.ed.mouseDown(tx, ty, 1, false, 0);
    d.ed.mouseUp(tx, ty, 1);
    d.paint();
    const float tall = d.ed.trackHeightForTests(v1);
    d.host.answers = {"height:Small"};
    d.ed.mouseDown(tx, ty, 1, false, 0);
    d.ed.mouseUp(tx, ty, 1);
    d.paint();
    FCHECK(tall > 2 * d.ed.trackHeightForTests(v1));
    for (std::size_t i = asked; i < d.host.asks.size(); ++i) std::printf("  asked: %s\n", d.host.asks[i].c_str());
}

// Captions from a file, and the way to captions from speech as far as its question: no model is fetched without a yes.
FTEST(filmdraft_captions_come_from_a_file_and_speech_asks_first) {
    const std::string file = twoShots();
    Desk d("qd-hands-captions");
    if (!d.ready || file.empty()) return;
    const auto press = [&](const char* id) { const auto [x, y] = d.spot(id); d.ed.mouseMove(x, y, 0, false); d.ed.mouseDown(x, y, 0, false, 0); d.ed.mouseUp(x, y, 0); d.paint(); };
    qd_project* p = d.ed.projectForTests();
    const auto srt = fs::temp_directory_path() / fs::path(u8"qd-ترجمة.srt");
    std::ofstream(srt, std::ios::binary) << "1\r\n00:00:07,000 --> 00:00:08,500\r\n\xD8\xA3\xD9\x87\xD9\x84\xD8\xA7\r\n\r\n2\r\n00:00:09,000 --> 00:00:10,000\r\nHello there\r\n";
    const auto name = srt.u8string();
    d.host.opens = {std::string(name.begin(), name.end())};
    const auto before = d.ed.clipCountForTests();
    d.ed.command("Import Captions…");
    d.paint();
    FCHECK(d.host.asks.empty() && d.ed.clipCountForTests() == before + 2);
    const auto texts = d.ed.textLayerTexts();
    FCHECK(texts.size() == 2 && texts[0] == "\xD8\xA3\xD9\x87\xD9\x84\xD8\xA7" && texts[1] == "Hello there");
    d.ed.command("Undo");  // all of it is one step
    FCHECK(d.ed.clipCountForTests() == before);

    FCHECK(!d.ed.enabledForTests("Create Captions…"));  // nothing to listen to
    qd_id ids[4];
    const qd_id a1 = d.ed.trackForTests("A1");
    FCHECK(qd_clip_add_media_linked(p, d.seq, 0, a1, file.c_str(), 0, 0, 0, ids, 4) == 1);
    d.ed.refreshForTests();
    qd_transcribe_set_models_dir(freshDir("qd-hands-no-models").c_str());
    if (qd::Json::parse(qd_transcribe_models_json()).value().at("models").size() == 0) return;
    FCHECK(d.ed.enabledForTests("Create Captions…"));
    d.ed.command("Create Captions…");
    d.paint();
    FCHECK(d.ed.dialogForTests() == "transcribe");
    d.host.answer = 1;  // no
    press("dlg:ok");
    FCHECK(d.host.asks.size() == 1 && d.host.asks[0].find("181 MB") != std::string::npos);
    FCHECK(d.ed.dialogForTests() == "transcribe" && !d.ed.workingForTests());
    press("dlg:cancel");
    FCHECK(d.ed.dialogForTests().empty());
    qd_transcribe_set_models_dir(nullptr);
}

// Sequences lie in the Project panel: opened, put into one another, renamed and deleted there.
FTEST(filmdraft_sequences_are_items_of_the_project_panel) {
    Desk d("qd-hands-sequences");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const auto sequences = [&] { return qd::Json::parse(qd_project_info_json(p)).value().at("sequences").size(); };
    const auto clips = [&](qd_id seq) {
        const std::string q = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}";
        std::vector<std::string> kinds;
        for (const auto& t : qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result").at("videoTracks").asArray())
            for (const auto& c : t.at("clips").asArray()) kinds.push_back(c.at("kind").asString());
        return kinds;
    };
    const qd_id outer = qd_sequence_add(p, "Outer", 1280, 720, 25, 1);
    FCHECK(qd_track_add(p, outer, QD_TRACK_VIDEO) && qd_track_add(p, outer, QD_TRACK_AUDIO));
    d.ed.refreshForTests();
    d.paint();
    const std::string inner = "seq:" + std::to_string(d.seq), empty = "seq:" + std::to_string(outer);
    const auto [ox, oy] = d.spot(empty);
    for (int i = 0; i < 2; ++i) {  // in the list, then as tiles
        d.ed.command(i ? "Thumbnails" : "List");
        d.paint();
        (void)d.spot(inner);
        (void)d.spot(empty);
    }
    d.ed.mouseDown(ox, oy, 0, true, 0);
    d.ed.mouseUp(ox, oy, 0);
    d.paint();
    FCHECK(d.ed.sequenceForTests() == outer && d.ed.clipCountForTests() == 0);

    const auto menu = [&](const std::string& id, const char* what) {
        const auto [x, y] = d.spot(id);
        d.host.answers = {what};
        d.ed.mouseDown(x, y, 1, false, 0);
        d.ed.mouseUp(x, y, 1);
        d.paint();
    };
    // Dropped on a track it is one clip as long as it is, and one undo takes it out.
    const auto drop = [&](unsigned mods = 0) {
        const auto [x, y] = d.spot(inner);
        const auto [tx, ty] = d.spot("trk:target:V1");
        d.drag(x, y, d.ed.timeXForTests(0) + 1, ty, mods);
        (void)tx;
    };
    drop();
    FCHECK(clips(outer) == std::vector<std::string>{"nested"});
    FCHECK(near(qd_sequence_duration(p, outer), 6));
    const auto [nestX, nestY] = std::pair{d.ed.timeXForTests(3), d.spot("trk:target:V1").second};
    d.ed.mouseDown(nestX, nestY, 0, true, 0);  // a double-click on it goes into it
    d.ed.mouseUp(nestX, nestY, 0);
    d.paint();
    FCHECK(d.ed.sequenceForTests() == d.seq);
    menu(empty, "Open in Timeline");
    FCHECK(d.ed.sequenceForTests() == outer);
    // What holds the other cannot go into it, and what lies in another is not deleted.
    d.ed.command("Undo");
    FCHECK(clips(outer).empty());
    d.ed.command("Redo");
    FCHECK(qd_edit_nest(p, d.seq, outer, 6, d.v, 0, 0, nullptr, 0) < 0 && std::string(qd_last_error()).find("contain itself") != std::string::npos);
    FCHECK(qd_sequence_remove(p, d.seq) == 0 && std::string(qd_last_error()).find("lies in") != std::string::npos);
    d.ed.selectForTests({d.ed.clipIdAtForTests(0)});
    d.ed.command("Adjustment Layer");
    FCHECK(clips(outer) == std::vector<std::string>{"adjustment"} && qd_sequence_remove(p, d.seq) == 0);  // it can be itself again
    d.ed.command("Undo");
    FCHECK(sequences() == 2);
    // With the button off, its clips come instead.
    d.ed.command("Undo");
    const auto [nx, ny] = d.spot("tl:nest");
    d.ed.mouseDown(nx, ny, 0, false, 0);
    d.ed.mouseUp(nx, ny, 0);
    d.paint();
    drop();
    FCHECK(clips(outer).size() == 3 && clips(outer)[0] != "nested");

    // Its own menu: a new name, and out of the project; the open one gives its place to the other.
    FCHECK(qd_sequence_rename(p, outer, "") == 0 && qd_sequence_rename(p, outer, "Film") == 1);
    menu(empty, "Rename…");
    FCHECK(d.ed.dialogForTests() == "edit-text");
    const auto [cx, cy] = d.spot("et:cancel");
    d.ed.mouseDown(cx, cy, 0, false, 0);
    d.ed.mouseUp(cx, cy, 0);
    d.paint();
    d.ed.command("Clear");  // the panel has the keyboard: the sequence goes, not a clip
    FCHECK(sequences() == 1 && d.ed.sequenceForTests() == d.seq);
    FCHECK(qd_sequence_remove(p, d.seq) == 0);  // the last one stays
    d.ed.command("Undo");
    FCHECK(sequences() == 2);
    d.paint();
    menu(empty, "Open in Timeline");
    FCHECK(d.ed.sequenceForTests() == outer && d.ed.clipCountForTests() == 3);
    d.ed.command("Redo");  // the open one goes: the other takes its place
    FCHECK(sequences() == 1 && d.ed.sequenceForTests() == d.seq && d.ed.clipCountForTests() == 3);
    for (const auto& a : d.host.asks) std::printf("  asked: %s\n", a.c_str());
    FCHECK(d.host.asks.empty());
}

// Keyboard Shortcuts: a set of keys kept under a name, chosen again, copied out and deleted.
FTEST(filmdraft_sets_of_shortcuts_are_kept_under_names) {
    Desk d("qd-hands-key-sets");
    if (!d.ready) return;
    const auto press = [&](const char* id) { const auto [x, y] = d.spot(id); d.ed.mouseMove(x, y, 0, false); d.ed.mouseDown(x, y, 0, false, 0); d.ed.mouseUp(x, y, 0); d.paint(); };
    const auto preset = [&](const char* row) { d.host.answers = {row}; press("kb:preset"); };
    d.ed.command("Keyboard Shortcuts…");
    d.paint();
    const std::string own = d.ed.shortcutForTests("Undo");
    press("kb:cmd:Add Edit");
    press("kb:clear");  // this set has no key for it
    FCHECK(d.ed.shortcutForTests("Add Edit").empty());
    press("kb:saveas");
    for (const char ch : std::string("Mine")) d.ed.character(static_cast<unsigned char>(ch));
    d.paint();
    d.ed.key(fd::KeyEnter, 0);
    d.paint();
    preset("0");
    FCHECK(!d.ed.shortcutForTests("Add Edit").empty() && d.ed.shortcutForTests("Undo") == own);
    preset("1");
    FCHECK(d.ed.shortcutForTests("Add Edit").empty() && d.ed.shortcutForTests("Undo") == own);
    press("kb:copy");
    FCHECK(d.host.copied.find("Undo\tCtrl+Z\r\n") != std::string::npos);
    press("kb:ok");
    d.ed.command("Keyboard Shortcuts…");  // read back from the disk
    d.paint();
    d.host.answer = 0;  // yes
    press("kb:delete");
    FCHECK(d.host.asks.size() == 1 && d.host.asks[0].find("Mine") != std::string::npos);
    FCHECK(d.ed.shortcutForTests("Add Edit").empty());  // the keys stay as they are
    preset("0");
    FCHECK(!d.ed.shortcutForTests("Add Edit").empty());
    preset("1");  // gone from the list
    FCHECK(!d.ed.shortcutForTests("Add Edit").empty());
}

// A field is typed in as anywhere else: a selection, the clipboard, words, and Arabic with its arrows the right way.
FTEST(filmdraft_a_field_has_a_selection_and_the_clipboard) {
    Desk d("qd-hands-fields");
    if (!d.ready) return;
    const auto type = [&](const char32_t* s) { for (; *s; ++s) d.ed.character(std::uint32_t(*s)); };
    const auto field = [&] { return d.ed.searchForTests(); };
    const auto [x, y] = d.spot("prj:search");
    const auto click = [&](float px, bool dbl = false) {
        d.ed.mouseMove(px, y, 0, false);
        d.paint();
        d.ed.mouseDown(px, y, 0, dbl, 0);
        d.ed.mouseUp(px, y, 0);
        d.paint();
    };
    click(x);
    type(U"first second");
    d.ed.key(fd::KeyLeft, kCtrl | kShift);
    type(U"x");
    FCHECK(field() == "first x");  // typing takes the selection's place
    d.ed.key('A', kCtrl);
    FCHECK(field() == "first x");
    d.ed.key('C', kCtrl);
    d.ed.key(fd::KeyEnd, 0);
    d.ed.key('V', kCtrl);
    FCHECK(field() == "first xfirst x");
    d.ed.key('A', kCtrl);
    d.ed.key('X', kCtrl);
    FCHECK(field().empty() && d.host.copied == "first xfirst x");
    d.host.copied = "one\r\ntwo\r\n";
    d.ed.key('V', kCtrl);
    FCHECK(field() == "one two");
    d.paint();
    // The pointer: a double-click takes the word, a press puts the caret where it lands.
    float left = 0, top = 0;
    d.ed.controlPoint("prj:search", &left, &top);
    const float start = d.ed.fieldStartForTests();
    click(start + 6, true);
    d.ed.key(fd::KeyDelete, 0);
    FCHECK(field() == " two");
    click(start + 1);
    type(U"\u0623\u0628");
    FCHECK(field() == "\u0623\u0628 two");  // at the front
    // Arabic reads from the right: the left arrow goes on, the right one back.
    d.ed.key('A', kCtrl);
    type(U"\u0623\u0628\u062C");
    d.ed.key(fd::KeyRight, 0);
    type(U"-");
    FCHECK(field() == "\u0623\u0628-\u062C");
    d.ed.key(fd::KeyLeft, 0);
    type(U"!");
    FCHECK(field() == "\u0623\u0628-\u062C!");
}

// Extract Audio and Breakout to Mono: the sound alone as an item of the project, and each side of a stereo sound as one.
FTEST(filmdraft_the_sound_of_a_file_is_taken_apart) {
    const auto wav = fs::temp_directory_path() / "qd-hands-sides.wav";
    {   // two seconds: a tone on the left, nothing on the right
        constexpr std::uint32_t rate = 8000, n = rate * 2;
        std::ofstream out(wav, std::ios::binary);
        const auto number = [&out](std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) out.put(char(v >> (8 * i) & 0xFF)); };
        out << "RIFF"; number(36 + 4 * n, 4); out << "WAVEfmt "; number(16, 4); number(1, 2); number(2, 2); number(rate, 4); number(4 * rate, 4); number(4, 2); number(16, 2);
        out << "data"; number(4 * n, 4);
        for (std::uint32_t i = 0; i < n; ++i) number(std::uint32_t(std::int16_t(8000 * std::sin(double(i) * 0.3))) & 0xFFFF, 2), number(0, 2);
    }
    const std::string film = twoShots("qd-hands-apart.mp4", 160, 90);
    Desk d("fd_hand_apart");
    if (!d.ready || film.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const auto items = [&] {
        const auto panel = qd::Json::parse(qd_panel_json(p)).value();
        return std::vector<qd::Json>(panel.at("items").asArray().begin(), panel.at("items").asArray().end());
    };
    const auto place = [&](const std::string& name) {
        const auto all = items();
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].at("name").asString() == name) return int(i);
        return -1;
    };
    FCHECK(!d.ed.enabledForTests("Breakout to Mono") && !d.ed.enabledForTests("Extract Audio"));
    d.ed.importFilesForTests({wav.generic_string()});
    const std::string own = wav.filename().string(), stem = wav.stem().string();
    FCHECK(place(own) >= 0);
    d.ed.pickMediaForTests(place(own), 0);
    FCHECK(d.ed.enabledForTests("Breakout to Mono"));
    const std::size_t before = items().size();
    d.ed.command("Breakout to Mono");
    FCHECK(items().size() == before + 2 && place(stem + " Left") >= 0 && place(stem + " Right") >= 0 && d.ed.pickedCountForTests() == 2);
    FCHECK(!d.ed.enabledForTests("Breakout to Mono"));  // one side has no sides
    // What each is heard as: the left the tone, on both sides; the right nothing.
    const auto loudest = [&](const std::string& name) {
        d.ed.openInSourceForTests(place(name));
        d.ed.seekForTests(1);
        d.ed.command("Overwrite");
        d.paint();
        const auto heard = qd::Json::parse(qd_sequence_loudness_envelope_json(p, d.seq, 1.6, 2.6, 0.2)).value();
        double most = -200;
        for (const auto& v : heard.at("lufs").asArray())
            if (v.isNumber()) most = std::max(most, v.asNumber());
        return most;
    };
    const double left = loudest(stem + " Left"), right = loudest(stem + " Right"), both = loudest(own);
    FCHECK(left > -40 && right < -60);
    FCHECK(std::fabs(left - both - 3) < 0.3);  // the tone is on two sides now
    d.ed.key('Z', kCtrl), d.ed.key('Z', kCtrl), d.ed.key('Z', kCtrl);

    // The sound of a film: an item without a picture, that goes on a sound track alone; the film is as it was.
    d.ed.importFilesForTests({film});
    const std::string name = fs::path(film).filename().string();
    FCHECK(place(name) >= 0);
    const bool sound = place(name) >= 0 && items()[std::size_t(place(name))].at("hasAudio").asBool();
    d.ed.pickMediaForTests(place(name), 0);
    FCHECK(d.ed.enabledForTests("Extract Audio") == sound);
    d.ed.pickMediaForTests(place(stem + " Left"), 0);
    d.ed.command("Extract Audio");
    const int taken = place(stem + " Left Audio Extracted");
    FCHECK(taken >= 0);
    if (taken < 0) return;
    FCHECK(!items()[std::size_t(taken)].at("hasVideo").asBool() && items()[std::size_t(taken)].at("side").asInt() == 1);  // it is still the left
    // It is in the file of the project.
    const auto saved = fs::temp_directory_path() / "qd-hands-apart.fdproj";
    FCHECK(qd_project_save(p, saved.string().c_str(), 0, 0) == 1);
    qd_project* again = qd_project_open(saved.string().c_str());
    FCHECK(again && std::string(qd_panel_json(again)).find("\"soundOnly\":true") != std::string::npos);
    if (again) qd_project_free(again);
}

// Remove Pauses, from the button to the timeline: talk, room, talk, room, talk.
FTEST(filmdraft_pauses_are_taken_out_in_one_step) {
    const auto wav = fs::temp_directory_path() / "qd-hands-talk.wav";
    {
        constexpr std::uint32_t rate = 8000, n = rate * 5;
        std::ofstream out(wav, std::ios::binary);
        const auto number = [&out](std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) out.put(char(v >> (8 * i) & 0xFF)); };
        out << "RIFF"; number(36 + 2 * n, 4); out << "WAVEfmt "; number(16, 4); number(1, 2); number(1, 2); number(rate, 4); number(2 * rate, 4); number(2, 2); number(16, 2);
        out << "data"; number(2 * n, 4);
        for (std::uint32_t i = 0; i < n; ++i) {
            const double loud = (i / rate) % 2 == 0 ? 8000 : 60;
            number(std::uint32_t(std::int16_t(loud * std::sin(double(i) * 0.3))) & 0xFFFF, 2);
        }
    }
    Desk d("qd-hands-pauses");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    FCHECK(!d.ed.enabledForTests("Remove Pauses…"));
    qd_id ids[4];
    FCHECK(qd_clip_add_media_linked(p, d.seq, 0, d.ed.trackForTests("A1"), wav.string().c_str(), 0, 0, 0, ids, 4) >= 1);
    FCHECK(qd_clip_remove(p, d.seq, d.c) == 1);  // a picture with no sound under it would be a pause too
    d.ed.refreshForTests();
    const double before = qd_sequence_duration(p, d.seq);
    const auto run = [&](int then) {
        d.ed.command("Remove Pauses…");
        d.paint();
        FCHECK(d.ed.dialogForTests() == "pauses");
        if (then) {
            d.host.answers = {std::to_string(then)};
            const auto [x, y] = d.spot("dlg:then");
            d.ed.mouseDown(x, y, 0, false, 0);
            d.ed.mouseUp(x, y, 0);
            d.paint();
        }
        const auto [x, y] = d.spot("dlg:ok");
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        for (int i = 0; i < 500 && d.ed.workingForTests(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        d.paint();
    };
    run(0);
    // Two pauses of a second, 0.15 s kept on each side: 0.7 s each, on whole frames, out of the picture above too.
    const double gone = before - qd_sequence_duration(p, d.seq);
    FCHECK(gone > 1.2 && gone < 1.45);
    FCHECK(near(gone * 25, std::round(gone * 25)));
    d.ed.command("Undo");
    FCHECK(near(qd_sequence_duration(p, d.seq), before));
    run(1);  // the gaps stay
    FCHECK(near(qd_sequence_duration(p, d.seq), before));
    FCHECK(is(d.at(d.a), 0, d.at(d.a).length) && d.at(d.a).length < 1.3);
    d.ed.command("Undo");
    run(2);  // only marked
    FCHECK(qd::Json::parse(qd_markers_json(p, d.seq, 0)).value().size() == 2);
    FCHECK(near(qd_sequence_duration(p, d.seq), before));
    for (const auto& a : d.host.asks) std::printf("  asked: %s\n", a.c_str());
    FCHECK(d.host.asks.empty());
}

// Multi-camera: a press changes the shot, Ctrl cuts, and the record button is what makes a press while playing a cut.
FTEST(filmdraft_cameras_are_chosen_for_a_shot_or_cut_to) {
    Desk d("qd-hands-cameras");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const char* g = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";
    const qd_id v2 = d.ed.trackForTests("V2");
    for (const double at : {0.0, 2.0, 4.0}) FCHECK(qd_clip_add_generator(p, d.seq, v2, g, at, 2.0, "Second") != 0);
    d.ed.refreshForTests();
    FCHECK(!d.ed.enabledForTests("Multi-Camera Record On/Off") && !d.ed.enabledForTests("Cut to Camera 1"));
    d.ed.command("Multi-Camera View");
    d.paint();
    const auto n = d.ed.clipCountForTests();
    d.ed.seekForTests(3);
    FCHECK(d.ed.key('1', 0) && d.ed.activeAngleForTests() == 0);
    FCHECK(d.ed.clipCountForTests() == n);  // B, from 2 to 4, and no cut in it
    d.ed.key('2', kCtrl);
    FCHECK(d.ed.activeAngleForTests() == 1 && d.ed.clipCountForTests() == n + 2);  // both cameras cut at 3
    d.ed.command("Undo");
    FCHECK(d.ed.clipCountForTests() == n && d.ed.activeAngleForTests() == 0);
    const auto [x, y] = d.spot("mc:1");
    d.ed.mouseDown(x, y, 0, false, kCtrl);
    d.ed.mouseUp(x, y, 0);
    FCHECK(d.ed.activeAngleForTests() == 1 && d.ed.clipCountForTests() == n + 2);
    FCHECK(!d.ed.enabledForTests("Cut to Camera 3") && d.ed.checkedForTests("Multi-Camera Record On/Off"));
    d.ed.command("Multi-Camera Record On/Off");
    FCHECK(!d.ed.checkedForTests("Multi-Camera Record On/Off"));
    // A camera that runs on past the shot is cut at its end, so what comes after keeps its camera.
    for (const double at : {8.0, 10.0}) FCHECK(qd_clip_add_generator(p, d.seq, d.v, g, at, 2.0, "First") != 0);
    const qd_id whole = qd_clip_add_generator(p, d.seq, v2, g, 8.0, 4.0, "Second");
    d.ed.refreshForTests();
    d.ed.seekForTests(9);
    FCHECK(d.ed.key('1', 0) && d.ed.activeAngleForTests() == 0 && is(d.at(whole), 8, 2));
    d.ed.seekForTests(11);
    FCHECK(d.ed.activeAngleForTests() == 1);
}

// Every kind of setting an effect has is changed in Effect Controls, put back there and keyed there, and the places it
// names are pulled on the picture. A list, a tick, a colour and the second number of a place could only be read before.
FTEST(filmdraft_every_kind_of_setting_is_set_where_it_stands) {
    const std::string file = twoShots("qd-hands-settings.mp4", 640, 360);
    Desk d("fd_hand_settings");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id clip = qd_clip_add_media(p, d.seq, d.v, file.c_str(), 20, 0, 2);
    FCHECK(clip != 0);
    const auto got = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":21}}";
        return qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result");
    };
    const auto setting = [&](const std::string& key) {
        for (const auto& fx : got().at("effects").asArray())
            for (const auto& q : fx.at("params").asArray())
                if (q.at("key").asString() == key) return q;
        return qd::Json();
    };
    const auto number = [&](const std::string& key) { return setting(key).at("value").asNumber(); };
    const qd_id lens = qd_effect_add(p, d.seq, clip, "fx.distort.magnify");
    d.ed.selectForTests({clip});
    d.ed.refreshForTests();
    d.ed.seekForTests(21);
    d.ed.key('5', fd::ModShift);
    d.paint();
    for (const char* part : {"motion", "opacity", "timeremap"}) {
        FCHECK(d.ed.pressControl(std::string("ec:open:") + part));
        d.paint();
    }
    const std::string id = "fx" + std::to_string(lens), of = "ec:val:" + id;
    // Declared order, not the alphabet's; and what it was at first comes with it.
    const auto params = got().at("effects").asArray().at(0).at("params").asArray();
    FCHECK(params.front().at("key").asString() == "shape" && params.back().at("key").asString() == "color");
    FCHECK(near(setting("magnification").at("default").asArray().at(0).asNumber(), 200) && setting("magnification").at("unit").asString() == "%");

    // A list.
    d.host.answers = {"1"};
    FCHECK(d.ed.pressControl(of + "shape"));
    FCHECK(near(number("shape"), 1));
    d.paint();
    // A place is one row of two numbers, each pulled by itself.
    auto [x, y] = d.spot(of + "center_x:1");
    d.drag(x, y, x - 20, y);
    FCHECK(near(number("center_x"), 50) && near(number("center_y"), 30));
    std::tie(x, y) = d.spot(of + "center_x");
    d.drag(x, y, x + 10, y);
    FCHECK(near(number("center_x"), 60) && near(number("center_y"), 30));
    // The arrow beside it puts it back, both halves.
    FCHECK(d.ed.pressControl("ec:back:" + id + "center_x"));
    FCHECK(near(number("center_x"), 50) && near(number("center_y"), 50));
    d.paint();
    FCHECK(!d.ed.controlPoint("ec:back:" + id + "center_x", &x, &y));  // nothing left to put back
    // A number typed after a double click, with Enter; and one thought better of, with Escape.
    const auto typeIt = [&](const std::string& what, int key) {
        const auto [cx, cy] = d.spot(of + "magnification");
        d.ed.mouseDown(cx, cy, 0, true, 0);
        d.ed.mouseUp(cx, cy, 0);
        d.paint();
        for (const char c : what) d.ed.character(std::uint32_t(c));
        d.ed.key(key, 0);
        d.paint();
    };
    typeIt("350", fd::KeyEnter);
    FCHECK(near(number("magnification"), 350));
    typeIt("900", fd::KeyEscape);
    FCHECK(near(number("magnification"), 350));
    // The slider under it: its far end is the most it can be.
    FCHECK(d.ed.pressControl("ec:slide:" + id + "magnification"));
    d.paint();
    std::tie(x, y) = d.spot("ec:slider:" + id + "magnification");
    d.drag(x, y, x + 600, y);
    FCHECK(near(number("magnification"), 2000));
    // The stopwatch, another value elsewhere, and the two are keys.
    FCHECK(d.ed.pressControl("ec:watch:" + id + "magnification"));
    d.ed.seekForTests(21.5);
    d.ed.refreshForTests();
    d.paint();
    std::tie(x, y) = d.spot("ec:slider:" + id + "magnification");
    d.drag(x, y, x - 600, y);
    FCHECK(setting("magnification").at("keyframes").size() == 2);
    // A colour: the card, a colour typed, OK; and Cancel, which leaves nothing behind.
    d.ed.pressControl("ec:slide:" + id + "magnification");
    d.paint();
    {  // the rows further down, brought into sight
        const auto [lx, ly] = d.spot("ec:list");
        d.ed.wheel(lx, ly, -20, 0);
        d.paint();
    }
    const auto colour = [&] { std::vector<double> v; for (const auto& e : setting("color").at("value").asArray()) v.push_back(e.asNumber()); return v; };
    const auto open = [&](const char* hex) {
        FCHECK(d.ed.pressControl(of + "color"));
        d.paint();
        const auto [hx, hy] = d.spot("colour:hex");
        d.ed.mouseDown(hx, hy, 0, true, 0);
        d.ed.mouseUp(hx, hy, 0);
        d.ed.key('A', fd::ModCtrl);
        for (const char* c = hex; *c; ++c) d.ed.character(std::uint32_t(*c));
        d.paint();
    };
    open("#336699");
    FCHECK(near(colour()[0], 0.2) && near(colour()[1], 0.4) && near(colour()[2], 0.6));  // seen while it is looked for
    FCHECK(d.ed.pressControl("dlg:ok"));
    d.paint();
    FCHECK(near(colour()[2], 0.6));
    open("FF0000");
    FCHECK(near(colour()[0], 1) && near(colour()[2], 0));
    FCHECK(d.ed.pressControl("dlg:cancel"));
    FCHECK(near(colour()[0], 0.2) && near(colour()[2], 0.6));
    d.paint();
    open("00FF00");
    d.ed.key(fd::KeyEscape, 0);  // out of the field
    d.ed.key(fd::KeyEscape, 0);  // and out of the card
    d.paint();
    FCHECK(near(colour()[0], 0.2) && near(colour()[1], 0.4));
    // However it was found, one step undoes it.
    d.ed.command("Undo");
    FCHECK(near(colour()[0], 1) && near(colour()[1], 1) && near(colour()[2], 1));
    d.ed.refreshForTests();
    d.paint();
    // An effect that keeps its colour as light is given the light of the colour on the card.
    const qd_id strobe = qd_effect_add(p, d.seq, clip, "fx.stylize.strobe_light");
    d.ed.refreshForTests();
    {
        const auto [lx, ly] = d.spot("ec:list");
        d.ed.wheel(lx, ly, 20, 0);
        d.paint();
    }
    FCHECK(d.ed.pressControl("ec:open:" + id));
    d.paint();
    FCHECK(d.ed.pressControl("ec:val:fx" + std::to_string(strobe) + "color"));
    d.paint();
    {
        const auto [hx, hy] = d.spot("colour:hex");
        d.ed.mouseDown(hx, hy, 0, true, 0);
        d.ed.mouseUp(hx, hy, 0);
        d.ed.key('A', fd::ModCtrl);
        for (const char c : std::string("808080")) d.ed.character(std::uint32_t(c));
        d.paint();
    }
    FCHECK(d.ed.pressControl("dlg:ok"));
    const auto light = got().at("effects").asArray().at(1).at("params").asArray().at(0);
    FCHECK(light.at("key").asString() == "color" && near(light.at("value").asArray().at(0).asNumber(), 0.21586));
    FCHECK(qd_effect_remove(p, d.seq, clip, strobe) == 1);
    d.ed.refreshForTests();
    d.paint();
    FCHECK(d.ed.pressControl("ec:open:" + id));
    {
        const auto [lx, ly] = d.spot("ec:list");
        d.ed.wheel(lx, ly, 20, 0);
    }
    d.paint();
    // On the picture: the cross of the chosen effect goes where it is put, and the setting says where that is.
    FCHECK(d.ed.pressControl("ec:bar:" + id));
    d.ed.mouseUp(0, 0, 0);
    d.paint();
    std::tie(x, y) = d.spot("pgm:point:center_x");
    d.drag(x, y, x + 40, y - 30);
    FCHECK(number("center_x") > 52 && number("center_y") < 48);
    // Height and width apart, and together again.
    FCHECK(d.ed.pressControl("ec:open:motion"));
    d.paint();
    FCHECK(d.ed.pressControl("ec:uniform"));
    d.paint();
    std::tie(x, y) = d.spot("ec:val:scale:w");
    d.drag(x, y, x + 40, y);
    const auto scale = [&] { const auto m = got().at("motion").at("scale").asArray(); return std::pair{m[0].asNumber(), m[1].asNumber()}; };
    FCHECK(near(scale().first, 1.2) && near(scale().second, 1));
    FCHECK(d.ed.pressControl("ec:uniform"));
    FCHECK(near(scale().first, scale().second));
    // The second number of the position is a number of its own too.
    d.paint();
    std::tie(x, y) = d.spot("ec:val:position:1");
    d.drag(x, y, x + 25, y);
    FCHECK(near(got().at("motion").at("position").asArray().at(1).asNumber(), 25) && near(got().at("motion").at("position").asArray().at(0).asNumber(), 0));
}

// A monitor looks at its picture as near as its chip says, and is carried over it; the timeline's zoom is another thing.
FTEST(filmdraft_a_monitor_looks_nearer) {
    const std::string file = twoShots("qd-hands-near.mp4", 640, 360);
    Desk d("fd_hand_near");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    FCHECK(qd_clip_add_media(p, d.seq, d.v, file.c_str(), 20, 0, 2) != 0);
    d.ed.refreshForTests();
    d.ed.seekForTests(21);
    d.paint();
    (void)d.spot("pgm:pic");
    for (int i = 0; i < 100 && d.ed.pictureForTests().w < 10; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        d.paint();
    }
    const auto fit = d.ed.pictureForTests();
    const float second = d.ed.timeXForTests(1) - d.ed.timeXForTests(0);
    const auto [px, py] = d.spot("pgm:pic");
    float x = 0, y = 0;
    FCHECK(!d.ed.controlPoint("pgm:across", &x, &y));
    d.host.answers = {"400"};
    FCHECK(d.ed.pressControl("pgm:fit"));
    d.paint();
    const auto near4 = d.ed.pictureForTests();
    FCHECK(near4.w > fit.w * 2 && near(near4.w / near4.h, fit.w / fit.h));
    FCHECK(near(near4.x + near4.w / 2, fit.x + fit.w / 2) && near(d.ed.timeXForTests(1) - d.ed.timeXForTests(0), second));
    // Carried by its bar, and no further than its own edge.
    std::tie(x, y) = d.spot("pgm:across");
    d.drag(x, y, x + 2000, y);
    const auto end = d.ed.pictureForTests();
    FCHECK(end.x < near4.x && end.right() >= fit.right() - 1);
    // The Hand tool pulls the picture itself.
    d.ed.key('H', 0);
    d.drag(px, py, px + 60, py + 10);
    FCHECK(near(d.ed.pictureForTests().x, end.x + 60));
    // Ctrl and the wheel: nearer to what is under the pointer.
    d.host.answers = {"0"};
    FCHECK(d.ed.pressControl("pgm:fit"));
    d.paint();
    FCHECK(near(d.ed.pictureForTests().w, fit.w));
    d.ed.mouseMove(px, py, fd::ModCtrl, false);
    d.ed.wheel(px, py, 3, fd::ModCtrl);
    d.paint();
    FCHECK(d.ed.pictureForTests().w > fit.w * 1.5f);
}

// A panel in a window of its own: undocked, worked in, dragged from into the timeline, and put back.
FTEST(filmdraft_a_panel_floats_in_its_own_window) {
    const std::string file = twoShots();
    Desk d("qd-hands-floating");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const char* files[] = {file.c_str()};
    (void)qd_media_import(p, files, 1, 0);
    d.ed.refreshForTests();
    auto made = draftui::Canvas::create(500, 400, draftui::Scale(1.0f));
    if (!made) return;
    auto& window = *made.value();
    FCHECK(window.loadFonts(QD_DRAFTUI_FONTS).ok());
    const auto paintIt = [&](const std::string& panel) {
        window.begin();
        d.ed.paintFloating(window, panel, 500, 400);
        FCHECK(window.end().ok());
    };
    const auto docked = [&](const std::string& panel) { return !d.tabsOf(panel).empty(); };

    // From its menu; the workspace closes over the place it had, and the menu then offers the way back.
    const auto [tx, ty] = d.spot("tab:project");
    d.host.answers = {"Undock Panel"};
    d.ed.mouseDown(tx, ty, 1, false, 0);
    d.ed.mouseUp(tx, ty, 1);
    d.paint();
    FCHECK(!docked("project") && d.ed.floating().size() == 1 && d.ed.floating()[0].panel == "project" && !d.ed.floating()[0].onScreen);
    FCHECK(d.ed.checkedForTests("Project"));
    d.ed.floatMoved("project", 1500, 80, 500, 400);
    paintIt("project");
    d.paint();
    paintIt("project");
    FCHECK(!d.ed.controlPoint("media:0", nullptr, nullptr));  // not in the program's window
    d.ed.pointerOn("project");
    float mx = 0, my = 0;
    FCHECK(d.ed.controlPoint("media:0", &mx, &my) && mx < 500 && my < 400);

    // Dragged out of its window and let go on a track in the other one.
    const auto before = d.ed.clipCountForTests();
    d.ed.mouseMove(mx, my, 0, false);
    d.ed.mouseDown(mx, my, 0, false, 0);
    d.ed.mouseMove(mx + 40, my, 0, true);
    FCHECK(d.ed.dragsAcross());
    d.ed.pointerOn("");
    d.paint();
    const float trackY = d.spot("trk:target:V1").second, at = d.ed.timeXForTests(8);
    d.ed.mouseMove(at, trackY, 0, true);
    d.paint();
    paintIt("project");  // drawing one window leaves the hand where it is
    d.ed.mouseUp(at, trackY, 0);
    FCHECK(d.ed.clipCountForTests() == before + 2);
    const double end = qd_sequence_duration(p, d.seq);  // it was held by its middle
    FCHECK(end > 8 && end < 10);

    // Its shortcut brings its window to the front; a new start finds it where it stood.
    FCHECK(d.ed.key('1', kShift) && d.host.raised == std::vector<std::string>{"project"} && d.ed.floating().size() == 1);
    {
        fd::Editor again(d.host, paths());
        std::string err;
        FCHECK(again.load(err) && again.newProject());
        FCHECK(again.floating().size() == 1 && again.floating()[0].x == 1500 && again.floating()[0].onScreen);
    }
    // A double-click on its tab puts it back beside the panels it was with.
    d.ed.pointerOn("project");
    float bx = 0, by = 0;
    FCHECK(d.ed.controlPoint("tab:project", &bx, &by));
    d.ed.mouseDown(bx, by, 0, true, 0);
    d.ed.mouseUp(bx, by, 0);
    d.paint();
    FCHECK(docked("project") && d.ed.floating().empty() && d.tabsOf("project").size() > 1);

    // Its tab let go outside the window undocks it there, and carried back in it docks.
    const auto [px, py] = d.spot("tab:project");
    d.drag(px, py, 1600, 300);
    FCHECK(d.ed.floating().size() == 1 && near(d.ed.floating()[0].x, 1540));
    d.ed.floatMoved("project", 1540, 286, 500, 400);
    paintIt("project");
    d.ed.pointerOn("project");
    FCHECK(d.ed.controlPoint("tab:project", &bx, &by));
    d.ed.mouseDown(bx, by, 0, false, 0);
    d.ed.mouseMove(bx + 30, by + 30, 0, true);
    d.ed.pointerOn("");
    const auto home = d.group("properties");
    d.ed.mouseMove(home.x + 12, home.y + 12, 0, true);
    d.paint();
    d.ed.mouseUp(home.x + 12, home.y + 12, 0);
    d.paint();
    FCHECK(d.ed.floating().empty() && docked("project") && d.group("project").x == d.group("properties").x);

    // A workspace that holds it takes it back.
    FCHECK(d.ed.undockForTests("effects"));
    d.ed.command("workspace:Color");
    d.ed.command("workspace:Editing");
    d.paint();
    for (const auto& a : d.host.asks) std::printf("  asked: %s\n", a.c_str());
    FCHECK(d.host.asks.empty());
}

// Not run by itself: QD_TIMELINE_BENCH=1 times what the hand feels on a timeline cut many times.
FTEST(filmdraft_timeline_stays_quick_when_cut_many_times) {
    if (!std::getenv("QD_TIMELINE_BENCH")) return;
    const std::string file = std::getenv("QD_TIMELINE_BENCH");
    Desk d("qd-hands-bench");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    qd_id v = 0, a = 0;
    const auto tracks = qd::Json::parse(qd_sequence_tracks_json(p, d.seq)).value();
    for (const auto& t : tracks.asArray()) {
        const qd_id id = qd_id(std::stoull(t.at("id").asString()));
        if (t.at("kind").asString() == "video" && !v) v = id;
        if (t.at("kind").asString() == "audio" && !a) a = id;
    }
    qd_id ids[4];
    for (int i = 0; i < 200; ++i) FCHECK(v && a && qd_clip_add_media_linked(p, d.seq, v, a, file.c_str(), 10 + i * 0.2, (i * 7) % 40 * 0.1, 0.2, ids, 4) == 2);
    d.ed.refreshForTests();
    d.ed.command("Zoom to Sequence");
    for (int i = 0; i < 40; ++i) d.paint(), std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto time = [&](const char* what, int n, auto&& f) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) f(i);
        std::fprintf(stderr, "BENCH %-28s %7.2f ms\n", what, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n);
    };
    time("paint", std::getenv("QD_BENCH_LONG") ? 200 : 20, [&](int) { d.paint(); });
    time("tick", 20, [&](int) { d.ed.tick(); });
    time("refresh", 10, [&](int) { d.ed.refreshForTests(); });
    const auto group = d.group("timeline");
    const float y = d.ed.trackYForTests(v), x = d.ed.timeXForTests(20.1);
    time("hover move", 20, [&](int i) { d.ed.mouseMove(x + float(i), y, 0, false); });
    d.ed.mouseDown(x, y, 0, false, 0);
    time("drag move", 20, [&](int i) { d.ed.mouseMove(x + float(i) * 3, y, 0, true); });
    time("drag move + paint", 20, [&](int i) { d.ed.mouseMove(x + float(i) * 3, y, 0, true); d.paint(); });
    time("drop", 1, [&](int) { d.ed.mouseUp(x + 60, y, 0); });
    time("wheel + paint", 20, [&](int i) { d.ed.wheel(x, y, i % 2 ? 1.f : -1.f, 0); d.paint(); });
    time("wheel ctrl + paint", 20, [&](int i) { d.ed.wheel(x, y, i % 2 ? 1.f : -1.f, fd::ModAlt); d.paint(); });
    (void)group;
}

// Adobe Premiere Pro-style drag and drop: OS files dropped on Timeline or Source, multi-clip Project drag in one undo
// step, Project -> Source Monitor drop, Source Video-Only / Audio-Only drag handles, and auto new track on drag.
FTEST(filmdraft_adobe_drag_and_drop_works_across_panels) {
    const std::string a = twoShots("qd-dnd-a.mp4", 320, 180);
    const std::string b = twoShots("qd-dnd-b.mp4", 320, 180);
    Desk d("fd_hand_dnd");
    if (!d.ready || a.empty() || b.empty()) return;
    d.paint();
    if (!d.ed.controlPoint("src:pic", nullptr, nullptr)) {
        const auto [tx, ty] = d.spot("tab:source");
        d.ed.mouseDown(tx, ty, 0, false, 0);
        d.ed.mouseUp(tx, ty, 0);
        d.paint();
    }

    const auto waitDrop = [&] {
        for (int i = 0; i < 1000 && d.ed.sandboxBusyForTests(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            d.host.pump();
        }
        d.host.pump();
    };

    // 1. OS file dropped directly onto empty space on the timeline lands on the timeline as clips (not only in Project).
    const float tlX = d.ed.timeXForTests(8.0), v1Y = d.spot("trk:target:V1").second;
    const auto clips0 = d.ed.clipCountForTests();
    d.host.queued = true;
    d.ed.dropFiles({a}, tlX, v1Y);
    waitDrop();
    d.paint();
    FCHECK(d.ed.clipCountForTests() == clips0 + 2);  // linked video + audio

    // 2. OS file dropped onto Source Monitor imports it and opens it in Source Monitor.
    const auto [srcX, srcY] = d.spot("src:pic");
    d.ed.dropFiles({b}, srcX, srcY);
    waitDrop();
    d.host.queued = false;
    d.ed.settleForTests();
    d.paint();
    FCHECK(d.ed.mediaPathsForTests().size() == 2);

    // 3. Multi-select in Project panel and drag to Timeline places all selected clips sequentially in one undo step.
    d.ed.pickMediaForTests(0, 0);
    d.ed.pickMediaForTests(1, fd::ModCtrl);
    FCHECK(d.ed.pickedCountForTests() == 2);
    d.paint();
    const auto [m0x, m0y] = d.spot("media:0");
    const auto clipsBeforeMulti = d.ed.clipCountForTests();
    d.drag(m0x, m0y, d.ed.timeXForTests(12.0), v1Y);
    FCHECK(d.ed.clipCountForTests() == clipsBeforeMulti + 4);  // 2 clips x (video + audio)
    d.ed.command("Undo");
    d.paint();
    FCHECK(d.ed.clipCountForTests() == clipsBeforeMulti);  // one undo step

    // 4. Source Monitor Drag Video Only and Drag Audio Only handles place only the requested stream.
    d.ed.openInSourceForTests(0);
    d.ed.settleForTests();
    d.paint();
    const auto [dvX, dvY] = d.spot("src:drag-video");
    const auto [daX, daY] = d.spot("src:drag-audio");
    const float a1Y = d.spot("trk:target:A1").second;
    const auto clipsBeforeSrc = d.ed.clipCountForTests();
    d.drag(dvX, dvY, d.ed.timeXForTests(18.0), v1Y);
    FCHECK(d.ed.clipCountForTests() == clipsBeforeSrc + 1);  // video only
    d.drag(daX, daY, d.ed.timeXForTests(22.0), a1Y);
    FCHECK(d.ed.clipCountForTests() == clipsBeforeSrc + 2);  // audio only

    // 5. Dragging a Project clip above the top video track auto-creates a new video track (V4).
    // all of them on screen, and the room above them
    {
        const auto [lowX, lowY] = d.spot("trk:target:V1");
        d.host.answers = {"Minimize All Tracks"};
        d.ed.mouseDown(lowX, lowY, 1, false, 0);
        d.ed.mouseUp(lowX, lowY, 1);
    }
    d.paint();
    const qd_id hadV4 = d.ed.trackForTests("V4");
    FCHECK(hadV4 == 0);
    d.ed.pickMediaForTests(0, 0);
    d.paint();
    const auto [mx, my] = d.spot("media:0");
    const float aboveTopVideo = d.spot("tl:ruler").second + 27.0f - 6.0f;  // 7 px above top of video lanes (above V3)
    d.drag(mx, my, d.ed.timeXForTests(2.0), aboveTopVideo);
    FCHECK(d.ed.trackForTests("V4") != 0);

    for (const auto& ask : d.host.asks) std::printf("  asked: %s\n", ask.c_str());
    FCHECK(d.host.asks.empty());
}

// 25 December: Unlink seemed to do nothing. Clips were taken for linked by where they lie, and a press on one of several
// that are selected left them all selected.
FTEST(filmdraft_what_is_unlinked_is_picked_up_alone) {
    Desk d("fd_hand_link");
    if (!d.ready) return;
    const auto press = [&](qd_id id) {
        const auto [x, y] = d.ed.clipPointForTests(id);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    using Set = std::set<qd_id>;
    press(d.a);
    FCHECK(d.ed.selectedForTests() == Set{d.a});
    FCHECK(!d.ed.enabledForTests("Unlink"));  // alone and linked to nothing
    d.ed.selectForTests({d.a, d.c});
    FCHECK(d.ed.enabledForTests("Unlink"));  // it would join them
    d.ed.command("Unlink");
    press(d.b);
    press(d.a);
    FCHECK((d.ed.selectedForTests() == Set{d.a, d.c}));
    d.ed.command("Unlink");  // the same command takes them apart
    FCHECK((d.ed.selectedForTests() == Set{d.a, d.c}));
    press(d.c);  // one of the selected ones: now it alone
    FCHECK(d.ed.selectedForTests() == Set{d.c});
    // a group is picked up whole, and comes apart
    d.ed.selectForTests({d.a, d.b});
    d.ed.command("Group");
    press(d.c);
    press(d.b);
    FCHECK((d.ed.selectedForTests() == Set{d.a, d.b}));
    FCHECK(d.ed.enabledForTests("Ungroup"));
    d.ed.command("Ungroup");
    press(d.b);
    FCHECK(d.ed.selectedForTests() == Set{d.b});
}

// A track that is hidden or muted shows it on its clips, not only on its button.
FTEST(filmdraft_clips_of_a_hidden_track_are_faint) {
    Desk d("fd_hand_faint");
    if (!d.ready) return;
    d.ed.selectForTests({});
    d.paint();
    const auto [x, y] = d.ed.clipPointForTests(d.b);
    const auto colour = [&] { return d.canvas->pixel(int(x), int(y)); };
    const auto strength = [](draftui::Color c) { return std::max({c.r(), c.g(), c.b()}) - std::min({c.r(), c.g(), c.b()}); };
    const auto seen = colour();
    FCHECK(qd_track_set(d.ed.projectForTests(), d.seq, d.v, "muted", 1) == 1);
    d.ed.refreshForTests();
    d.paint();
    const auto hidden = colour();
    FCHECK(strength(hidden) < strength(seen) * 2 / 3);
    FCHECK(qd_track_set(d.ed.projectForTests(), d.seq, d.v, "muted", 0) == 1);
    d.ed.refreshForTests();
    d.paint();
    FCHECK(colour().rgba == seen.rgba);
}

// The strips without tabs are carried too: by the grip at their top, or by any place with nothing on it.
FTEST(filmdraft_the_tools_strip_is_carried_by_its_grip) {
    Desk d("fd_hand_strip");
    if (!d.ready) return;
    d.ed.command("workspace:Editing");
    d.paint();
    const auto from = d.group("tools"), prog = d.group("program");
    const auto [x, y] = d.spot("grip:tools");
    d.drag(x, y, prog.right() - 12, prog.y + prog.h / 2);
    const auto to = d.group("tools");
    FCHECK(to.x > from.x + 100 && std::fabs(to.y - d.group("program").y) < 1);
}

// Preferences stay in sight under the colour that is asked from them.
FTEST(filmdraft_a_colour_is_picked_over_the_preferences) {
    Desk d("fd_hand_over");
    if (!d.ready) return;
    d.ed.command("prefs:Labels");
    d.paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // it has come up
    d.paint();
    const auto [x, y] = d.spot("pref:page:General");
    const auto there = d.canvas->pixel(int(x), int(y) + 60);
    FCHECK(d.ed.pressControl("pref:label:0:colour"));
    d.paint();
    FCHECK(d.ed.dialogForTests() == "colour");
    FCHECK(std::abs(int(d.canvas->pixel(int(x), int(y) + 60).r()) - int(there.r())) <= 2);  // the list of pages, as bright as it was
    FCHECK(!d.ed.pressControl("pref:page:General"));                  // and it waits
    FCHECK(d.ed.pressControl("dlg:cancel"));
    d.paint();
    FCHECK(d.ed.dialogForTests() == "preferences");
    FCHECK(d.ed.pressControl("pref:cancel"));
}

// Clips carried together are not held by the places they leave.
FTEST(filmdraft_a_take_is_not_caught_by_its_own_place) {
    Desk d("fd_hand_own_place");
    if (!d.ready) return;
    double at = 0;
    const qd_id two[] = {d.a, d.b};
    FCHECK(qd_snap(d.ed.projectForTests(), d.seq, 2.02, 0.1, -1, d.a, &at) == 1);  // b's own start holds it
    FCHECK(qd_snap_moving(d.ed.projectForTests(), d.seq, 2.02, 0.1, -1, two, 2, &at) == 0);
    FCHECK(qd_snap_moving(d.ed.projectForTests(), d.seq, 4.02, 0.1, -1, two, 2, &at) == 1 && near(at, 4));
}

// The picture alone, over the monitor that was chosen for it, and gone when another program comes to the front.
FTEST(filmdraft_the_picture_is_sent_to_another_monitor) {
    Desk d("fd_hand_monitors");
    if (!d.ready) return;
    d.host.monitors = {{"one", "Monitor 1: 1920 x 1200", 1920, 1200, true}, {"two", "Monitor 2: 1920 x 1080", 1920, 1080, false}};
    FCHECK(d.ed.floating().empty());
    d.ed.command("prefs:Playback");
    d.paint();
    FCHECK(d.ed.pressControl("pref:screen:two"));
    d.paint();
    (void)d.ed.pressControl("pref:screen:one");  // where the program itself stands
    const auto sent = d.ed.floating();
    FCHECK(sent.size() == 1 && sent.front().panel == "output:two");
    auto screen = draftui::Canvas::create(192, 108, draftui::Scale(1.0f));
    FCHECK(screen.ok());
    if (screen.ok()) {
        screen.value()->begin();
        d.ed.paintFloating(*screen.value(), "output:two", 192, 108);
        FCHECK(bool(screen.value()->end()));
    }
    d.ed.setForeground(false);
    FCHECK(d.ed.floating().empty());
    d.ed.setForeground(true);
    FCHECK(d.ed.floating().size() == 1);
    d.paint();
    FCHECK(d.ed.pressControl("pref:cancel"));
    FCHECK(d.ed.floating().empty());
}

// A number under the hand: one press opens it for typing, a pull changes it by whole steps, once for each picture however
// often the mouse speaks, and the arrows step it while it is typed in.
FTEST(filmdraft_a_number_follows_the_hand) {
    Desk d("fd_hand_number");
    if (!d.ready) return;
    d.ed.selectForTests({d.a});
    d.ed.refreshForTests();
    d.paint();
    const auto scale = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        return qd::Json::parse(qd_bridge_call(d.ed.projectForTests(), q.c_str(), "project.read")).value().at("result").at("motion").at("scale").asArray()[0].asNumber() * 100;
    };
    const auto [x, y] = d.spot("prop:Scale");
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseMove(x + 1, y, 0, true);  // a hand is never quite still
    d.ed.mouseUp(x + 1, y, 0);
    FCHECK(d.ed.typingForTests() == "prop:Scale" && near(scale(), 100));
    d.ed.key(fd::KeyUp, 0);
    FCHECK(near(scale(), 101));
    d.ed.key(fd::KeyDown, fd::ModShift);
    FCHECK(near(scale(), 91));
    d.ed.key(fd::KeyEnter, 0);
    d.paint();
    FCHECK(d.ed.typingForTests().empty() && near(scale(), 91));
    d.ed.mouseDown(x, y, 0, false, 0);
    for (int i = 1; i <= 200; ++i) d.ed.mouseMove(x + float(i) * 0.33f, y, 0, true);
    FCHECK(near(scale(), 91));  // nothing is made for places no picture showed
    d.paint();
    FCHECK(near(scale(), 91 + 33));
    d.ed.mouseMove(x - 4000, y, 0, true);  // past its end...
    d.paint();
    FCHECK(near(scale(), 0));
    d.ed.mouseMove(x - 3980, y, 0, true);  // ...and back at once
    d.paint();
    FCHECK(near(scale(), 10));
    d.ed.mouseUp(x - 3980, y, 0);
    FCHECK(near(scale(), 10));
    d.ed.key('Z', kCtrl);
    FCHECK(near(scale(), 91));  // the whole pull is one step
}

// Comparison View: another moment beside the playhead's, the same frame before its effects, three ways to lay them out.
FTEST(filmdraft_two_pictures_are_compared) {
    Desk d("fd_hand_compare");
    if (!d.ready) return;
    d.ed.command("Comparison View");
    const auto settle = [&] {
        for (int i = 0; i < 100; ++i) {
            d.paint();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            d.ed.tick();
        }
    };
    settle();
    const double at = d.ed.positionForTests();
    const auto [x, y] = d.spot("cmp:time");
    d.drag(x, y, x + 30, y);
    FCHECK(near(d.ed.positionForTests(), at));  // the playhead stays: only the reference is chosen
    FCHECK(d.ed.pressControl("cmp:prev"));
    d.paint();
    FCHECK(d.ed.pressControl("cmp:layout:1"));
    d.paint();
    const auto [cx, cy] = d.spot("cmp:cut");
    d.drag(cx, cy, cx - 40, cy);
    const auto [nx, ny] = d.spot("cmp:cut");
    FCHECK(std::fabs(nx - (cx - 40)) < 2 && std::fabs(ny - cy) < 2);
    FCHECK(d.ed.pressControl("cmp:swap"));
    FCHECK(d.ed.pressControl("cmp:layout:2"));
    d.paint();
    FCHECK(d.ed.pressControl("cmp:what"));
    d.paint();
    bool picks = false;
    for (const auto& [id, r] : d.ed.hitPlacesForTests()) picks = picks || id == "cmp:time";
    FCHECK(!picks);  // the frame at the playhead against itself: there is nothing to choose
    d.ed.command("Comparison View");
    d.paint();
    FCHECK(!d.ed.pressControl("cmp:swap"));
}

// A time is typed as it is said: from the right, with or without what stands between the figures, or on from where it is.
FTEST(filmdraft_a_time_is_typed_and_pulled) {
    const auto at = [](const char* s, double from = 0) { return fd::Editor::typedTimeForTests(s, 25, from); };
    FCHECK(near(at("1000"), 10) && near(at("5"), 0.2) && near(at("10203"), 62.12) && near(at("1:00:00"), 60) && near(at("01:00:00:00"), 3600) && near(at("2."), 2));
    FCHECK(near(at("+100", 5), 6) && near(at("-10", 5), 4.6) && at("ten") == -1 && at("") == -1 && at("1:2:3:4:5") == -1);
    Desk d("fd_hand_time");
    if (!d.ready) return;
    d.paint();
    for (const char* id : {"tl:time", "pgm:time"}) {
        d.ed.seekForTests(0);
        d.paint();
        const auto [x, y] = d.spot(id);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.ed.key('A', kCtrl);
        for (const char c : {'2', '0', '0'}) d.ed.character(std::uint32_t(c));
        d.ed.key(fd::KeyEnter, 0);
        d.paint();
        FCHECK(near(d.ed.positionForTests(), 2));
        d.drag(x, y, x + 20, y);
        FCHECK(d.ed.positionForTests() > 2.3);
    }
}

// The Source clip's V1 is dragged beside another track, and Overwrite puts the picture there.
FTEST(filmdraft_the_source_is_patched_to_another_track) {
    const std::string shot = twoShots("qd-patch.mp4", 320, 180);
    Desk d("fd_hand_patch");
    if (!d.ready || shot.empty()) return;
    d.ed.importFilesForTests({shot});
    d.ed.openInSourceForTests(0);
    d.paint();
    const auto [x, y] = d.spot("trk:patch:V1");
    const auto [tx, ty] = d.spot("trk:target:V2");
    d.drag(x, y, x, ty);
    const auto [nx, ny] = d.spot("trk:patch:V1");
    FCHECK(std::fabs(ny - ty) < 2 && std::fabs(nx - x) < 1);
    FCHECK(d.ed.pressControl("meters:solo:L"));
    d.paint();
    FCHECK(d.ed.pressControl("hdr:speaker"));
    d.paint();
}

// The submenus that follow the project have their rows, and the rows do what they say.
FTEST(filmdraft_the_submenus_are_not_empty) {
    Desk d("fd_hand_submenus");
    if (!d.ready) return;
    for (const char* name : {"Get Properties for", "Video Options", "Modify", "Go to Gap", "Display Mode", "Magnification", "Guide Templates", "Panel Group Settings"})
        FCHECK(d.ed.submenuForTests(name).size() >= 2);
    d.ed.command("more:guides:thirds");
    FCHECK(d.ed.guidesForTests().size() == 4);
    d.ed.command("more:size:50");
    d.paint();
    bool half = false;
    for (const auto& row : d.ed.submenuForTests("Magnification")) half = half || (row.label == "50%" && row.checked);
    FCHECK(half);
    d.ed.seekForTests(0);
    const double from = d.ed.positionForTests();
    d.ed.command("more:gap:next");
    FCHECK(d.ed.positionForTests() >= from);
}

// A title is brought to the edges of the frame by its letters, and over and under what lies with it.
FTEST(filmdraft_a_title_is_aligned_and_arranged) {
    Desk d("fd_hand_align");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id made = d.ed.addTitleForTests("Hello");
    FCHECK(made != 0);
    d.ed.refreshForTests();
    d.ed.selectForTests({made});
    const auto box = [&] {
        std::array<double, 4> b{};
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(made) + "\",\"time\":0}}";
        const auto r = qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read"));
        for (const auto& n : r.value().at("result").at("generator").asArray())
            if (n.at("type").asString() == "fx.generate.text") qd_effect_box(p, d.seq, made, std::stoull(n.at("id").asString()), 0.1, b.data());
        return b;
    };
    d.ed.command("more:align:Left");
    FCHECK(std::fabs(box()[0]) < 1 && box()[2] > 50);
    d.ed.command("more:align:Bottom");
    const auto [w, h] = d.ed.sequenceSize();
    FCHECK(std::fabs(box()[3] - h) < 1);
    d.ed.command("more:align:Center Horizontally");
    FCHECK(std::fabs(box()[0] + box()[2] - w) < 2);
    d.ed.command("more:arrange:Bring to Front");  // nothing is in front of it: it stays
    FCHECK(!d.ed.submenuForTests("Arrange").empty() && d.ed.submenuForTests("Arrange")[0].enabled);
}

// Times are written, and read, as the project says: timecode, feet and frames, frames.
FTEST(filmdraft_times_are_written_as_the_project_says) {
    Desk d("fd_hand_times");
    if (!d.ready) return;
    const double fps = d.ed.fpsForTests();
    FCHECK(d.ed.shownTimeForTests(1.0) == "00:00:01:00");
    for (int i = 0; i < 3; ++i) d.ed.nextTimeShownForTests();
    FCHECK(d.ed.shownTimeForTests(2.0) == std::to_string(std::llround(2 * fps)));
    FCHECK(std::fabs(d.ed.readTimeForTests("48") - 48 / fps) < 1e-9);
    d.ed.nextTimeShownForTests();
    d.ed.nextTimeShownForTests();
    FCHECK(std::fabs(d.ed.readTimeForTests("2+08") - 88 / fps) < 1e-9);
    d.ed.command("more:project-settings");
    d.paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    d.paint();
    (void)d.spot("dlg:title");
    FCHECK(d.ed.pressControl("dlg:ok"));
    d.paint();
}

// Mark Split: the sound begins before the picture, and the two keep their places against each other.
FTEST(filmdraft_a_split_edit_leads_with_the_sound) {
    const std::string shot = twoShots("qd-split.mp4", 320, 180);
    Desk d("fd_hand_split");
    if (!d.ready || shot.empty()) return;
    d.ed.importFilesForTests({shot});
    d.ed.openInSourceForTests(0);
    d.paint();
    d.ed.sourceSeekForTests(1.0);
    d.ed.command("Mark Out");
    d.ed.sourceSeekForTests(0.4);
    d.ed.command("more:split:0");
    d.ed.sourceSeekForTests(0.2);
    d.ed.command("more:split:2");
    for (const char* way : {"Overwrite", "Insert"}) {
        const std::size_t before = d.ed.clipCountForTests();
        std::set<qd_id> old;
        for (const auto& c : d.ed.placedForTests()) old.insert(c.id);
        d.ed.seekForTests(10);
        d.ed.command(way);
        FCHECK(d.ed.clipCountForTests() == before + 2);
        double v = -1, a = -1, end[2] = {-1, -2};
        for (const auto& c : d.ed.placedForTests())
            if (!old.count(c.id)) {
                (c.picture ? v : a) = c.start;
                end[c.picture] = c.end;
            }
        if (std::fabs(v - a - 0.2) >= 0.05) std::printf("  %s: picture %.3f, sound %.3f, ends %.3f %.3f\n", way, v, a, end[1], end[0]);
        FCHECK(std::fabs(v - a - 0.2) < 0.05);
        FCHECK(std::fabs(end[0] - end[1]) < 0.05);
        d.ed.command("Undo");
        d.ed.command("Undo");
        d.ed.command("Undo");
    }
}

// Sequence tools: a cut that cuts nothing is joined, empty time is closed, a copy is simplified and the first one stays.
FTEST(filmdraft_a_sequence_is_tidied_and_simplified) {
    const std::string shot = twoShots("qd-tidy.mp4", 320, 180);
    Desk d("fd_hand_tidy");
    if (!d.ready || shot.empty()) return;
    qd_project* p = d.ed.projectForTests();
    d.ed.importFilesForTests({shot});
    FCHECK(qd_clip_remove(p, d.seq, d.b) == 1);
    d.b = qd_clip_add_media(p, d.seq, d.v, shot.c_str(), 2, 0, 2);
    FCHECK(d.b && qd_clip_split(p, d.seq, d.b, 3.0) != 0);
    d.ed.refreshForTests();
    FCHECK(d.ed.clipCountForTests() == 4);
    d.ed.command("Join Through Edits");
    FCHECK(d.ed.clipCountForTests() == 3 && is(d.at(d.b), 2, 2));
    d.ed.command("Undo");
    FCHECK(d.ed.clipCountForTests() == 4);
    d.ed.command("Redo");
    FCHECK(qd_clip_move(p, d.seq, d.c, 7.0, 0) == 1);
    d.ed.refreshForTests();
    d.ed.command("Close Gap");
    FCHECK(is(d.at(d.c), 4, 2));
    FCHECK(qd_clip_set_enabled(p, d.seq, d.b, 0) == 1);
    d.ed.refreshForTests();
    const qd_id first = d.ed.sequenceForTests();
    d.ed.command("Simplify Sequence…");
    d.paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    d.paint();
    for (const char* tick : {"sim:Disabled clips", "sim:Empty tracks"}) {
        const auto [x, y] = d.spot(tick);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    }
    FCHECK(d.ed.pressControl("dlg:ok"));
    d.paint();
    FCHECK(d.ed.sequenceForTests() != first && d.ed.clipCountForTests() == 2);
    FCHECK(qd::Json::parse(qd_sequence_tracks_json(p, d.ed.sequenceForTests())).value().size() == 2);
    d.ed.openSequenceForTests(first);
    FCHECK(d.ed.clipCountForTests() == 3);
}

// A transition's own settings, its easing and its look are changed in Effect Controls, kept through a change of length.
FTEST(filmdraft_a_transition_has_settings) {
    Desk d("fd_hand_mix");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    FCHECK(qd_clip_set_transition_at(p, d.seq, d.b, 0, "transition.whip", 1, 0.5) == 1);
    FCHECK(qd_transition_set(p, d.seq, d.b, 0, R"({"easeOut":30,"easeIn":60,"values":{"count":3}})") == 1);
    FCHECK(qd_transition_set(p, d.seq, d.b, 0, R"({"values":{"nothing":3}})") == 0);
    FCHECK(qd_clip_set_transition_at(p, d.seq, d.b, 0, "transition.whip", 0.8, 0.4) == 1);
    const auto look = qd::Json::parse(qd_transition_json(p, d.seq, d.b, 0, nullptr)).value();
    FCHECK(look.at("easeOut").asNumber() == 30 && look.at("easeIn").asNumber() == 60);
    double count = 0;
    for (const auto& one : look.at("params").asArray())
        if (one.at("key").asString() == "count") count = one.at("value").asArray()[0].asNumber();
    FCHECK(count == 3);
    d.ed.refreshForTests();
    d.ed.pickTransitionForTests(d.b, false);
    d.ed.command("Effect Controls");
    d.paint();
    (void)d.spot("tr:length");
    (void)d.spot("tr:from");
    const auto [x, y] = d.spot("tr:reverse");
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    FCHECK(qd::Json::parse(qd_transition_json(p, d.seq, d.b, 0, nullptr)).value().at("reverse").asBool());
}

// The Sequence Index lists the clips, finds them by name and by what they are, and picks them in the timeline.
FTEST(filmdraft_the_sequence_index_finds_clips) {
    Desk d("fd_hand_index");
    if (!d.ready) return;
    FCHECK(qd_clip_set_enabled(d.ed.projectForTests(), d.seq, d.b, 0) == 1);
    d.ed.refreshForTests();
    d.ed.command("Sequence Index");
    d.paint();
    const auto row = [&](qd_id clip) { float x, y; return d.ed.controlPoint("idx:row:" + std::to_string(clip), &x, &y); };
    FCHECK(row(d.a) && row(d.b) && row(d.c));
    d.host.answers = {"kind:Disabled Clips"};
    FCHECK(d.ed.pressControl("idx:filter"));
    d.paint();
    FCHECK(!row(d.a) && row(d.b) && !row(d.c));
    const auto [x, y] = d.spot("idx:row:" + std::to_string(d.b));
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    FCHECK(std::fabs(d.ed.positionForTests() - 2) < 0.05);
    FCHECK(d.ed.pressControl("idx:select"));
    d.host.saveTo = d.host.dir + "/index.csv";
    FCHECK(d.ed.pressControl("idx:csv"));
    std::ifstream in(d.host.saveTo);
    std::string all((std::istreambuf_iterator<char>(in)), {});
    FCHECK(all.find("Clip Name") != std::string::npos && std::ranges::count(all, '\n') == 2);
}

// The monitors' "+": the card stays in sight while the picture under it goes on being painted. It was painted over by the
// next step of the playhead, and what was left was a program that did not answer.
FTEST(filmdraft_the_button_editor_stays_in_sight) {
    Desk d("fd_hand_plus");
    if (!d.ready) return;
    for (int i = 0; i < 4; ++i) d.paint();
    FCHECK(d.ed.pressControl("pgm:buttons"));
    d.paint();
    d.ed.settleForTests();
    d.canvas->begin();
    d.ed.paint(*d.canvas, 1440, 900, true);  // only what moves
    FCHECK(d.canvas->end().ok());
    FCHECK(d.ed.controlPoint("be:ok", nullptr, nullptr));
    FCHECK(d.ed.pressControl("be:cancel"));
}

// A notch of the wheel is a way, not a leap: the list is on its way after it, and ends where the notch sends it.
FTEST(filmdraft_lists_glide_under_the_wheel) {
    std::vector<std::string> files;
    for (int i = 0; i < 14; ++i) files.push_back(twoShots(("qd-glide-" + std::to_string(i) + ".mp4").c_str(), 64, 36));
    Desk d("fd_hand_glide");
    if (!d.ready || files.front().empty()) return;
    d.ed.importFilesForTests(files);
    d.paint();
    const auto at = d.group("project");
    d.ed.wheel(at.x + at.w / 2, at.y + at.h / 2, -1, 0);
    const float first = d.ed.projectScrollForTests();
    FCHECK(d.ed.inMotion());
    FCHECK(first > 0 && first < 30);
    d.paint();
    FCHECK(std::fabs(d.ed.projectScrollForTests() - 60) < 0.01f);
}

// A list that is at its end stands still under the wheel: no picture of it is drawn past the end and taken back.
FTEST(filmdraft_a_list_never_goes_past_its_end) {
    std::vector<std::string> files;
    for (int i = 0; i < 24; ++i) files.push_back(twoShots(("qd-end-" + std::to_string(i) + ".mp4").c_str(), 64, 36));
    Desk d("fd_hand_listEnd");
    if (!d.ready || files.front().empty()) return;
    d.ed.importFilesForTests(files);
    d.paint();
    // As the window paints while the list is on its way: nothing is waited for.
    const auto lowest = [&](const std::string& what) {
        d.canvas->begin();
        d.ed.paint(*d.canvas, 1440, 900);
        FCHECK(d.canvas->end().ok());
        float y = -1e9f;
        for (const auto& [name, r] : d.ed.hitPlacesForTests())
            if (name.starts_with(what)) y = std::max(y, r.y);
        return y;
    };
    const auto stands = [&](const char* list, const std::string& what, float x, float y) {
        for (int i = 0; i < 12; ++i) d.ed.wheel(x, y, -20, 0), d.paint();
        d.paint();
        const float end = lowest(what);
        FCHECK(end > 0);
        bool still = true;
        for (int i = 0; i < 6; ++i) {
            d.ed.wheel(x, y, -3, 0);
            for (int k = 0; k < 3; ++k) still = still && std::fabs(lowest(what) - end) < 0.5f, d.ed.tick();
        }
        if (!still) std::printf("  %s goes past its end\n", list);
        FCHECK(still);
        d.paint();
    };
    const auto at = d.group("project");
    for (const char* view : {"prj:grid", "prj:list", "prj:freeform"}) {
        FCHECK(d.ed.pressControl(view));
        d.paint();
        stands(view, "media:", at.x + at.w / 2, at.y + at.h / 2);
    }
    // Search: more rows than the panel has room for.
    d.ed.command("Search");
    d.paint();
    if (const auto find = d.group("search"); find.w > 0) {
        d.ed.findForTests("qd-end");
        d.paint();
        stands("Search", "find:group:file:", find.x + find.w / 2, find.y + find.h / 2);
    } else FCHECK(!"the search panel is open");
    // The settings of the Export page, with a section open.
    d.ed.command("Media…");
    d.paint();
    FCHECK(d.ed.pressControl("exp:section:video"));
    d.paint();
    const auto [x, y] = d.spot("exp:list");
    stands("Export", "exp:section:", x, y);
}

// A render does not hold the program up: its card stands beside the work, goes down to the line at the bottom and comes back.
FTEST(filmdraft_one_works_on_beside_a_render) {
    Desk d("fd_hand_beside");
    if (!d.ready) return;
    d.host.queued = true;
    d.ed.renderForTests(0, 6);
    d.paint();
    d.paint();
    FCHECK(d.ed.controlPoint("work:cancel", nullptr, nullptr));
    FCHECK(!d.ed.controlPoint("dlg:modal", nullptr, nullptr));
    FCHECK(d.ed.pressControl("work:below"));
    d.paint();
    FCHECK(!d.ed.controlPoint("work:cancel", nullptr, nullptr));
    FCHECK(d.ed.pressControl("work:back"));
    d.paint();
    FCHECK(d.ed.pressControl("work:cancel"));
}

// A graphic by its layers: a shape over the words, chosen, turned off, sent below; a style kept and taken again.
FTEST(filmdraft_a_graphic_has_layers_and_styles) {
    Desk d("fd_hand_layers");
    if (!d.ready) return;
    d.ed.seekForTests(8);
    d.ed.command("newlayer:Text");
    const qd_id clip = d.ed.selectionForTests().empty() ? 0 : *d.ed.selectionForTests().begin();
    FCHECK(clip != 0);
    d.ed.command("newlayer:Ellipse");
    const auto graph = [&] { return qd::Json::parse(qd_clip_generator_json(d.ed.projectForTests(), d.seq, clip)).value(); };
    FCHECK(graph().at("nodes").size() == 2 && graph().at("connections").size() == 1);
    d.ed.command("Essential Graphics");
    d.paint();
    (void)d.spot("gl:fill_type");
    d.ed.command("more:arrange:Send to Back");
    std::string top;
    for (const auto& n : graph().at("nodes").asArray())
        if (n.at("id").asU64(0) == graph().at("output").asU64(0)) top = n.at("type").asString();
    FCHECK(top == "fx.generate.text");
    d.ed.command("more:select:up");
    d.paint();
    d.host.answers = {"create"};
    FCHECK(d.ed.pressControl("gl:style"));
    d.paint();
    FCHECK(d.ed.pressControl("et:ok"));
    d.paint();
    bool styled = false;
    for (const auto& n : graph().at("nodes").asArray()) styled = styled || (n.at("params").at("style").isString() && !n.at("params").at("style").asString().empty());
    FCHECK(styled);
    d.ed.command("Audio Track Effect Editor");
    d.paint();
    d.host.answers = {"afx.hard_limiter"};
    FCHECK(d.ed.pressControl("rack:0"));
    d.paint();
    (void)d.spot("rack:0:on");
}

// Another shape for a sequence, and the page's sizes and effects of an export.
FTEST(filmdraft_a_sequence_is_reframed) {
    const std::string shot = twoShots("qd-reframe.mp4", 320, 180);
    Desk d("fd_hand_reframe");
    if (!d.ready || shot.empty()) return;
    d.ed.importFilesForTests({shot});
    FCHECK(qd_clip_add_media(d.ed.projectForTests(), d.seq, d.v, shot.c_str(), 10, 0, 2) != 0);
    d.ed.refreshForTests();
    const qd_id first = d.ed.sequenceForTests();
    d.ed.command("Auto Reframe Sequence…");
    d.paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    d.paint();
    FCHECK(d.ed.pressControl("dlg:ok"));
    d.paint();
    const auto [w, h] = d.ed.sequenceSize();
    FCHECK(d.ed.sequenceForTests() != first && std::fabs(double(w) / h - 9.0 / 16) < 0.01);
}

// What the panels' own menus turn on: columns, the picture area, a bin in a tab of its own, the two monitors together.
FTEST(filmdraft_panels_have_their_own_options) {
    const std::string shot = twoShots("qd-options.mp4", 320, 180);
    Desk d("fd_hand_options");
    if (!d.ready || shot.empty()) return;
    d.ed.importFilesForTests({shot});
    d.ed.command("opt:Preview Area");
    d.ed.command("List");
    d.ed.command("opt:metadata");
    d.paint();
    FCHECK(d.ed.pressControl("md:File path"));
    d.paint();
    FCHECK(d.ed.pressControl("dlg:ok"));
    d.paint();
    (void)d.spot("prjsort:10");
    const qd_id bin = qd_bin_add(d.ed.projectForTests(), "Interviews", 0);
    d.ed.refreshForTests();
    d.ed.openBinForTests(bin, "Open in new tab");
    d.paint();
    d.paint();
    (void)d.spot("prj:search@bin:" + std::to_string(bin));
    
    for (const char* what : {"opt:Overlays", "opt:Time Ruler Numbers", "opt:Show Dropped Frame Indicator", "opt:channel:2", "opt:Show Transport Controls"}) {
        d.ed.command(what);
        d.paint();
    }
    d.ed.command("opt:Show Transport Controls");
    d.ed.command("trk+caption");
    d.ed.command("trk+submix");
    d.paint();
}

// Preferences > Trim: what a ripple trim does to a title that lies across it, how far the outer buttons go, and what the
// loop goes round.
FTEST(filmdraft_trim_preferences_do_what_they_say) {
    Desk d("fd_hand_trimPrefs");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const auto prefs = [&](const std::string& text) {
        std::ofstream(fs::path(d.host.settingsDir()) / "preferences.json") << "{\"General/First run\": \"done\"" << text << "}";
        d.ed.reloadPrefsForTests();
        d.paint();
    };
    const char* g = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";
    const qd_id over = qd_track_add(p, d.seq, QD_TRACK_VIDEO), title = qd_clip_add_generator(p, d.seq, over, g, 1.0, 2.0, "Title");
    FCHECK(over && title);
    prefs("");
    d.ed.refreshForTests();
    d.ed.seekForTests(2);
    d.ed.command("Trim Edit");
    d.paint();
    FCHECK(d.ed.trimModeOn());
    d.ed.trimForTests(-5, 0);  // nothing chosen: the trim would pull the title out of sync
    FCHECK(is(d.at(d.a), 0, 2) && is(d.at(title), 1, 2));
    prefs(R"(, "Trim/Shift clips that overlap the trim point during ripple trimming": true)");
    d.ed.trimForTests(-5, 0);
    FCHECK(is(d.at(d.a), 0, 1.8) && is(d.at(d.b), 1.8, 2) && is(d.at(title), 0.8, 2));
    d.ed.key('Z', kCtrl);
    prefs(R"(, "Trim/Ripple trim adds edits to keep both sides of the trim in sync": true)");
    d.ed.trimForTests(-5, 0);
    FCHECK(is(d.at(d.a), 0, 1.8) && is(d.at(d.b), 1.8, 2) && is(d.at(title), 1, 0.8));  // the rest of it is a clip of its own
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(is(d.at(d.a), 0, 2) && is(d.at(title), 1, 2));

    // the outer buttons go by the large trim offset
    prefs(R"(, "Trim/Large trim offset": "10", "Trim/Shift clips that overlap the trim point during ripple trimming": true)");
    const auto [x, y] = d.spot("trim:+10");
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    FCHECK(is(d.at(d.a), 0, 2.4) && is(d.at(title), 1.4, 2));
    d.ed.key('Z', kCtrl);
    d.paint();

    // the loop goes round the edit, or round the playhead
    d.ed.seekForTests(3.5);
    const std::string rolls = R"(, "Playback/Preroll": "1", "Playback/Postroll": "1")";
    prefs(rolls);
    FCHECK(near(d.ed.trimLoopForTests().first, 1) && near(d.ed.trimLoopForTests().second, 3));
    prefs(rolls + R"(, "Trim/Playhead position determines Trim Monitor loop playback": true)");
    FCHECK(near(d.ed.trimLoopForTests().first, 2.5) && near(d.ed.trimLoopForTests().second, 4.5));
}

// Shift on a track's lock, sync lock, eye or mute does it for every track of its kind, in one step.
FTEST(filmdraft_shift_sets_every_track_of_a_kind) {
    Desk d("fd_hand_allTracks");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    qd_track_add(p, d.seq, 0), qd_track_add(p, d.seq, 1);
    d.ed.refreshForTests();
    d.paint();
    const auto count = [&](const char* kind, const char* what) {
        const std::string ask = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\"}}";
        const auto all = qd::Json::parse(qd_bridge_call(p, ask.c_str(), "project.read")).value();
        const auto& tracks = all.at("result").at(std::string(kind) + "Tracks").asArray();
        const auto on = std::ranges::count_if(tracks, [what](const qd::Json& t) { return t.at(what).asBool(); });
        return std::pair{int(on), int(tracks.size())};
    };
    const auto press = [&](const std::string& what, unsigned mods) {
        const auto [x, y] = d.spot(what);
        d.ed.mouseDown(x, y, 0, false, mods);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    const int videos = count("video", "muted").second, audios = count("audio", "muted").second;
    FCHECK(videos > 1 && audios > 1);
    press("trk:eye:V1", 0);
    FCHECK(count("video", "muted").first == 1);  // one alone, without Shift
    press("trk:eye:V1", kShift);
    FCHECK(count("video", "muted").first == 0);  // all as V1 now is
    press("trk:eye:V1", kShift);
    FCHECK(count("video", "muted").first == videos && count("audio", "muted").first == 0);
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(count("video", "muted").first == 0);  // one step
    press("trk:mute:A1", kShift);
    FCHECK(count("audio", "muted").first == audios && count("video", "muted").first == 0);
    press("trk:lock:V1", kShift);
    FCHECK(count("video", "locked").first == videos && count("audio", "locked").first == 0);
    const int synced = count("audio", "syncLocked").first;
    press("trk:sync:A1", kShift);
    FCHECK(synced == audios && count("audio", "syncLocked").first == 0);
}

// The keys a person has in the hand for layers and captions.
FTEST(filmdraft_layers_and_captions_have_their_keys) {
    Desk d("fd_hand_layerKeys");
    if (!d.ready) return;
    const auto clips = [&] { return d.ed.clipCountForTests(); };
    d.ed.seekForTests(20);
    const std::size_t before = clips();
    FCHECK(d.ed.key('R', kCtrl | kAlt));  // what the menu says beside Rectangle
    d.paint();
    FCHECK(clips() == before + 1);
    FCHECK(d.ed.key('E', kCtrl | kAlt));
    d.paint();
    for (const char* row : {"Bring to Front", "Bring Forward", "Send Backward", "Send to Back", "Select Next Layer", "Select Previous Layer"}) FCHECK(!d.ed.shortcutForTests(row).empty());
    // From one caption to the next and back, wherever the other clips are.
    qd_project* p = d.ed.projectForTests();
    d.ed.command("trk+caption");
    d.paint();
    qd_id captions = 0;
    const auto all = qd::Json::parse(qd_sequence_tracks_json(p, d.seq)).value();
    for (const auto& t : all.asArray())
        if (t.at("name").asString() == "Captions") captions = t.at("id").asU64(0);
    FCHECK(captions != 0);
    const char* g = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";
    for (const double at : {31.0, 34.0, 38.0}) FCHECK(qd_clip_add_generator(p, d.seq, captions, g, at, 2.0, "C") != 0);
    d.ed.refreshForTests();
    d.ed.seekForTests(1);
    FCHECK(d.ed.key(fd::KeyDown, kCtrl | kAlt) && near(d.ed.positionForTests(), 31));
    FCHECK(d.ed.key(fd::KeyDown, kCtrl | kAlt) && near(d.ed.positionForTests(), 34));
    FCHECK(d.ed.key(fd::KeyUp, kCtrl | kAlt) && near(d.ed.positionForTests(), 31));
    FCHECK(d.ed.key(fd::KeyUp, kCtrl | kAlt) && near(d.ed.positionForTests(), 31));  // the first stays
}

// The same key does another thing in another panel.
FTEST(filmdraft_a_panel_has_keys_of_its_own) {
    Desk d("fd_hand_panelKeys");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    // The Program monitor: rulers on Ctrl+R there, Speed / Duration everywhere else.
    d.ed.selectForTests({d.a});
    d.ed.command("Nest…");  // Speed / Duration takes a file or a sequence, not a generated picture
    FCHECK(d.ed.acceptClipDialogForTests());
    const std::string ask = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\"}}";
    const auto line = qd::Json::parse(qd_bridge_call(p, ask.c_str(), "project.read")).value();
    for (const auto& t : line.at("result").at("videoTracks").asArray())
        for (const auto& c : t.at("clips").asArray())
            if (c.at("kind").asString() == "nested") d.ed.selectForTests({c.at("id").asU64(0) ? c.at("id").asU64(0) : qd_id(std::stoull(c.at("id").asString()))});
    d.paint();
    const bool rulers = d.ed.checkedForTests("Show Rulers");
    d.ed.focusForTests("program");
    FCHECK(d.ed.key('R', kCtrl) && d.ed.checkedForTests("Show Rulers") != rulers && d.ed.dialogOpen().empty());
    d.ed.focusForTests("timeline");
    FCHECK(d.ed.key('R', kCtrl) && d.ed.dialogOpen() == "speed");
    d.ed.key(fd::KeyEscape, 0);
    FCHECK(d.ed.dialogOpen().empty());

    // A layer on the picture goes by a pixel, or five with Shift, each press one step.
    d.ed.seekForTests(0.5);
    FCHECK(d.ed.key('R', kCtrl | kAlt));
    d.paint();
    (void)d.spot("pgm:hand");
    const auto place = [&] {
        const qd_id clip = d.ed.selectionForTests().empty() ? 0 : *d.ed.selectionForTests().begin();
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0}}";
        const auto got = qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value();
        std::pair<double, double> at{-1e9, -1e9};
        if (got.at("result").at("generator").isArray())
            for (const auto& n : got.at("result").at("generator").asArray())
                for (const auto& v : n.at("params").asArray())
                    if (v.at("key").asString() == "position") at = {v.at("value").asArray()[0].asNumber(), v.at("value").asArray()[1].asNumber()};
        return at;
    };
    const auto was = place();
    FCHECK(was.first > -1e8);
    d.ed.focusForTests("program");
    FCHECK(d.ed.key(fd::KeyRight, kCtrl));
    d.paint();
    FCHECK(std::fabs(place().first - was.first - 1) < 0.01 && std::fabs(place().second - was.second) < 0.01);
    FCHECK(d.ed.key(fd::KeyUp, kCtrl | kShift));
    d.paint();
    FCHECK(std::fabs(place().first - was.first - 1) < 0.01 && std::fabs(place().second - was.second + 5) < 0.01);
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK(std::fabs(place().first - was.first - 1) < 0.01 && std::fabs(place().second - was.second) < 0.01);

    // The Project panel: from item to item, several with Shift, and the size of the pictures.
    const std::string photos = std::string(QD_SOURCE_DIR) + "/draftui/boards/photos/";
    std::vector<std::string> files;
    for (const auto& e : fs::directory_iterator(photos))
        if (e.path().extension() == ".jpg" && files.size() < 3) files.push_back(e.path().generic_string());
    FCHECK(files.size() == 3);
    d.ed.importFilesForTests(files);
    d.paint();
    d.ed.pickMediaForTests(0, 0);
    d.ed.focusForTests("project");
    const double head = d.ed.positionForTests();
    FCHECK(d.ed.key(fd::KeyHome, 0));
    const std::string first = d.ed.pickedNameForTests();
    FCHECK(!first.empty() && d.ed.key(fd::KeyRight, 0));
    const std::string second = d.ed.pickedNameForTests();
    FCHECK(!second.empty() && second != first && near(d.ed.positionForTests(), head));  // the playhead stays
    FCHECK(d.ed.key(fd::KeyLeft, 0) && d.ed.pickedNameForTests() == first);
    FCHECK(d.ed.key(fd::KeyLeft, 0) && d.ed.pickedNameForTests() == first);  // the first stays
    d.ed.pickMediaForTests(0, 0);
    std::size_t most = d.ed.pickedCountForTests();
    for (int i = 0; i < 4; ++i) d.ed.key(fd::KeyRight, kShift), most = std::max(most, d.ed.pickedCountForTests());
    for (int i = 0; i < 4; ++i) d.ed.key(fd::KeyLeft, kShift), most = std::max(most, d.ed.pickedCountForTests());
    FCHECK(most > 1);
    const float zoom = d.ed.tileZoomForTests();
    FCHECK(d.ed.key(fd::KeyBracketR, kShift) && d.ed.tileZoomForTests() > zoom);
    FCHECK(d.ed.key(fd::KeyBracketL, kShift) && std::fabs(d.ed.tileZoomForTests() - zoom) < 0.001f);

    d.ed.focusForTests("audio_track_mixer");
    const bool loop = d.ed.checkedForTests("Loop");
    FCHECK(d.ed.key('L', kCtrl) && d.ed.checkedForTests("Loop") != loop);
    // A key the person gave to something else is theirs in every panel.
    d.ed.keyForTests("Show Guides", "Ctrl+L");
    const bool guides = d.ed.checkedForTests("Show Guides");
    FCHECK(d.ed.key('L', kCtrl) && d.ed.checkedForTests("Loop") != loop && d.ed.checkedForTests("Show Guides") != guides);
}

// Track Output Channel Assignments, from the menu of a track's header: which side of the mix each side is heard on.
FTEST(filmdraft_a_track_is_given_its_output_channels) {
    Desk d("fd_hand_outs");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const auto strip = [&] {
        const auto all = qd::Json::parse(qd_mixer_json(p, d.seq, 0)).value();
        return qd::Json(all.asArray().at(0));
    };
    const auto outs = [&] {
        const qd::Json one = strip();
        const auto pair = one.at("outs").asArray();
        return std::pair{int(pair.at(0).asInt()), int(pair.at(1).asInt())};
    };
    const auto press = [&](const std::string& what) {
        const auto [x, y] = d.spot(what);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    const auto open = [&] {
        const auto [x, y] = d.spot("trk:head:A1");
        d.host.answers = {"=Track Output Channel Assignments…"};
        d.ed.mouseDown(x, y, 1, false, 0);
        d.paint();
    };
    FCHECK((outs() == std::pair{1, 2}));
    open();
    FCHECK(d.ed.dialogForTests() == "track-outs");
    press("dlg:out:0:0");  // the left side leaves the left channel
    press("dlg:out:0:1");  // and goes to the right one
    FCHECK((outs() == std::pair{1, 2}));  // nothing before OK
    press("dlg:ok");
    FCHECK(d.ed.dialogForTests().empty() && (outs() == std::pair{2, 2}));
    d.ed.key('Z', kCtrl);
    d.paint();
    FCHECK((outs() == std::pair{1, 2}));  // one step
    open();
    press("dlg:out:1:1");
    press("dlg:cancel");
    FCHECK(d.ed.dialogForTests().empty() && (outs() == std::pair{1, 2}));
    // A track that plays into a submix: the submix has them, and the row of the track does nothing.
    FCHECK(qd_track_set_output(p, d.seq, strip().at("id").asU64(0), qd_submix_add(p, d.seq, nullptr)) == 1);
    d.ed.refreshForTests();
    d.paint();
    open();
    FCHECK(d.ed.dialogForTests().empty());
}

// An effect kept as a preset keeps its settings and keyframes, and goes to another clip.
FTEST(filmdraft_an_effect_is_kept_as_a_preset) {
    Desk d("fd_hand_fxpreset");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id one = qd_clip_add_adjustment(p, d.seq, d.v, 20, 4, "One"), two = qd_clip_add_adjustment(p, d.seq, d.v, 30, 8, "Two");
    const qd_id fx = qd_effect_add(p, d.seq, one, "fx.blur.focus");
    const double v0 = 5, v1 = 50;
    const std::string key = [&] {
        const auto all = qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(one) + "\",\"time\":0}}").c_str(), "project.read"));
        for (const auto& q : all.value().at("result").at("effects").asArray().at(0).at("params").asArray())
            if (q.at("type").asString() == "float") return q.at("key").asString();
        return std::string();
    }();
    FCHECK(qd_effect_set(p, d.seq, one, fx, key.c_str(), &v0, 1, 0) == 1 && qd_effect_set(p, d.seq, one, fx, key.c_str(), &v1, 1, 2) == 1);
    const std::string look = qd_clip_look_json(p, d.seq, one, fx, 4);
    FCHECK(!look.empty() && qd_clips_apply_look(p, d.seq, look.c_str(), &two, 1, 4 | 64) == 1);
    const auto got = qd::Json::parse(qd_clip_look_json(p, d.seq, two, 0, 4)).value().at("effects");
    FCHECK(got.size() == 1 && got.dump(0).find("\"" + key + "\"") != std::string::npos);
    d.ed.refreshForTests();
    d.ed.selectForTests({one});
    d.ed.command("opt:preset-all");
    d.paint();
    FCHECK(d.ed.dialogForTests() == "effect-preset");
}

// Copied transitions go on other cuts with their settings; masks stand on any effect and on the opacity; the pen draws a shape.
FTEST(filmdraft_masks_and_shapes_are_made_by_hand) {
    Desk d("fd_hand_masks");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    d.ed.seekForTests(20);
    d.ed.command("newlayer:Rectangle");
    const qd_id clip = d.ed.selectionForTests().empty() ? 0 : *d.ed.selectionForTests().begin();
    FCHECK(clip != 0);
    d.ed.command("Effect Controls");
    d.paint();
    d.paint();
    const auto ec = d.group("effect_controls");
    for (int i = 0; i < 12 && !d.ed.controlPoint("ec:mask:0:ellipse", nullptr, nullptr); ++i) {
        d.ed.wheel(ec.x + 40, ec.y + ec.h / 2, -1, 0);
        d.ed.settleForTests();
        d.paint();
    }
    FCHECK(d.ed.pressControl("ec:mask:0:ellipse"));
    d.paint();
    const auto pic = d.spot("cm:draw");
    (void)pic;
    const auto look = [&] { return qd::Json::parse(qd_clip_look_json(p, d.seq, clip, 0, 4)).value().at("effects"); };
    FCHECK(look().size() == 1 && look().asArray()[0].at("type").asString() == "fx.opacity.mask");
}

// Time Remapping on the timeline: the line shown from the clip's menu, a keyframe put on it, a part pulled slower, half of the
// keyframe pulled into a ramp; the sound goes along, and it is all taken back a step at a time.
FTEST(filmdraft_the_speed_of_a_clip_is_pulled_on_it) {
    Desk d("fd_hand_speed");
    if (!d.ready) return;
    const std::string file = twoShots();
    if (file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    d.ed.importFilesForTests({file});
    d.ed.refreshForTests();
    d.paint();
    FCHECK(d.ed.selectMediaForTests(file));
    d.ed.command("New Sequence From Clip");
    d.paint();
    const qd_id seq = d.ed.sequenceForTests();
    for (int i = 0; i < 6 && d.ed.timeXForTests(1) - d.ed.timeXForTests(0) < 150; ++i) d.ed.key(fd::KeyPlus, 0);
    d.paint();
    const auto [hx, hy] = d.spot("trk:target:V1");
    d.host.answers = {"height:Large"};
    d.ed.mouseDown(hx, hy, 1, false, 0);
    d.ed.mouseUp(hx, hy, 1);
    d.paint();
    const auto clipOf = [&](const char* kind) {
        const auto t = qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}").c_str(), "project.read")).value();
        return t.at("result").at(kind).asArray().at(0).at("clips").asArray().at(0);
    };
    const qd_id clip = std::stoull(clipOf("videoTracks").at("id").asString());
    FCHECK(near(clipOf("videoTracks").at("duration").asNumber(), 2));
    const auto area = d.ed.clipLineAreaForTests(clip);
    FCHECK(area.w > 100 && area.h > 40);
    if (area.w <= 100) return;
    d.host.answers = {"speed:line"};
    d.ed.mouseMove(area.x + area.w * 0.7f, area.y + area.h * 0.8f, 0, false);
    d.ed.mouseDown(area.x + area.w * 0.7f, area.y + area.h * 0.8f, 1, false, 0);
    d.ed.mouseUp(area.x + area.w * 0.7f, area.y + area.h * 0.8f, 1);
    d.paint();
    const float middle = area.y + 15 + (area.h - 19) / 2;
    d.drag(area.x + area.w / 2, middle, area.x + area.w / 2, middle, fd::ModCtrl);
    const auto keys = [&] { return qd::Json::parse(qd_clip_speed_keys_json(p, seq, clip)).value(); };
    FCHECK(keys().size() == 2 && near(keys().asArray()[1].at("at").asNumber(), 1));
    d.drag(area.x + area.w * 0.75f, middle, area.x + area.w * 0.75f, middle + 12);
    const double slow = keys().size() == 2 ? keys().asArray()[1].at("speed").asNumber() : 0, longer = clipOf("videoTracks").at("duration").asNumber();
    FCHECK(slow < 95 && slow > 20 && std::fabs(longer - (1 + 100 / slow)) < 0.06);
    FCHECK(near(clipOf("audioTracks").at("duration").asNumber(), longer));
    const auto now = d.ed.clipLineAreaForTests(clip);
    const float x = now.x + now.w * float(1 / longer);
    d.drag(x + 3, now.y + 6, x + 3 + now.w * 0.15f, now.y + 6);
    FCHECK(keys().size() == 3 && keys().asArray()[1].at("ramp").asBool());
    d.ed.command("Undo");
    FCHECK(keys().size() == 2 && near(clipOf("videoTracks").at("duration").asNumber(), longer));
    d.ed.command("Undo");
    d.ed.command("Undo");
    FCHECK(keys().size() == 0 && near(clipOf("videoTracks").at("duration").asNumber(), 2));
}

// 26 December, four things that did not feel alive: the list of files stopped while it was scrolled, a window could not be
// moved, a number pushed the one beside it, and a file jumped to the pointer's side instead of staying where it was held.
FTEST(filmdraft_what_is_moved_goes_with_the_hand) {
    Desk d("fd_hand_alive");
    if (!d.ready) return;
    const auto at = [&](const std::string& id) {
        for (const auto& [name, r] : d.ed.hitPlacesForTests())
            if (name.starts_with(id)) return r;
        return draftui::Rect{};
    };
    // A window goes where its title is pulled to, and stays in reach.
    d.ed.newProjectForTests();
    d.ed.settleForTests();
    d.paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    d.paint();
    const auto before = at("dlg:move");
    FCHECK(before.w > 100);
    d.drag(before.x + 40, before.y + 15, before.x + 160, before.y + 75);
    d.paint();
    const auto after = at("dlg:move");
    FCHECK(near(after.x - before.x, 120) && near(after.y - before.y, 60));
    d.drag(after.x + 40, after.y + 15, after.x - 5000, after.y - 5000);
    d.paint();
    FCHECK(at("dlg:move").y >= 0 && at("dlg:move").right() > 60);
    d.ed.key(fd::KeyEscape, 0);
    d.paint();

    // Position: X grows by three figures and Y stays in its place.
    const auto [cx, cy] = d.ed.clipPointForTests(d.a);
    d.ed.mouseDown(cx, cy, 0, false, 0);
    d.ed.mouseUp(cx, cy, 0);
    d.ed.command("Effect Controls");
    d.paint();
    d.ed.settleForTests();
    d.paint();
    std::string first;
    for (const auto& [name, r] : d.ed.hitPlacesForTests())
        if (first.empty() && name.starts_with("ec:val:") && at(name + ":1").w > 0) first = name;
    FCHECK(!first.empty());
    if (first.empty()) return;
    const auto x = at(first), y = at(first + ":1");
    d.drag(x.x + 10, x.y + 10, x.x + 700, x.y + 10);
    d.paint();
    FCHECK(at(first).w > x.w - 0.5f && near(at(first + ":1").x, y.x));

    // The file is held by the spot it was taken by.
    const std::string file = twoShots();
    if (file.empty()) return;
    const std::filesystem::path dir = std::filesystem::path(file).parent_path() / "qd-hands-many";
    std::filesystem::create_directories(dir);
    std::vector<std::string> many;
    for (int i = 0; i < 40; ++i) {
        many.push_back((dir / ("shot " + std::to_string(i) + ".mp4")).string());
        std::error_code ec;
        std::filesystem::create_hard_link(file, many.back(), ec);
    }
    d.ed.importFilesForTests(many);
    d.ed.refreshForTests();
    d.ed.settleForTests();
    d.paint();
    const auto area = at("prj:area");
    FCHECK(area.w > 50);

    // Half a turn of the wheel's worth of rows goes out of sight on the way: it still goes all the way.
    const float from = d.ed.projectScrollForTests();
    const auto began = std::chrono::steady_clock::now();
    int paints = 0;
    double painting = 0;
    for (int i = 0; i < 6; ++i) d.ed.wheel(area.x + 30, area.y + area.h / 2, -1, 0);
    float last = from;
    bool back = false;
    while (d.ed.inMotion() && std::chrono::steady_clock::now() - began < std::chrono::seconds(4)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        d.ed.tick();
        const auto one = std::chrono::steady_clock::now();
        d.canvas->begin();
        d.ed.paint(*d.canvas, 1440, 900, true);
        (void)d.canvas->end();
        painting += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - one).count();
        ++paints;
        back |= d.ed.projectScrollForTests() < last;
        last = d.ed.projectScrollForTests();
    }
    std::printf("  scrolled %.0f in %d paints, %.1f ms each\n", last - from, paints, painting / std::max(1, paints));
    FCHECK(!back && paints > 3 && near(last - from, 360));
    // What still reads one of them on Windows keeps it: the folder is the test's own and is made again next time.
    std::error_code left;
    std::filesystem::remove_all(dir, left);
}

// The same day: the line under a tab ran to its place, back and there again, and a tab that was moved showed a label with
// its name. The line goes one way; the tab itself goes with the hand and the others make room.
FTEST(filmdraft_a_tab_is_played_with) {
    Desk d("fd_hand_tabplay");
    if (!d.ready) return;
    const auto [px, py] = d.spot("tab:project");
    const auto [mx, my] = d.spot("tab:media_browser");
    d.ed.settleForTests();
    d.paint();
    // the line, in the pictures of the way from one tab to the next: never back
    d.ed.mouseDown(mx, my, 0, false, 0);
    d.ed.mouseUp(mx, my, 0);
    float last = -1;
    int back = 0;
    for (int i = 0; i < 12; ++i) {
        d.ed.tick();
        d.canvas->begin();
        d.ed.paint(*d.canvas, 1440, 900, true);
        (void)d.canvas->end();
        const float x = d.ed.tabLineForTests("media_browser");
        back += x < last - 0.01f;
        last = x;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    FCHECK(back == 0 && last > 10);
    // held and pulled to the right, a little off its row: it changes places on the way, before it is let go
    const auto before = d.tabsOf("project");
    const auto [qx, qy] = d.spot("tab:project");
    const auto [nx, ny] = d.spot("tab:media_browser");
    d.ed.mouseDown(qx, qy, 0, false, 0);
    d.ed.mouseMove(qx + 8, qy, 0, true);
    d.paint();
    d.ed.mouseMove(nx, qy + 30, 0, true);
    d.paint();
    FCHECK(d.tabsOf("project")[0] == "media_browser" && d.tabsOf("project")[1] == "project");
    d.ed.mouseMove(qx, qy, 0, true);
    d.paint();
    FCHECK(joined(d.tabsOf("project")) == joined(before));
    d.ed.mouseUp(qx, qy, 0);
    d.paint();
    FCHECK(joined(d.tabsOf("project")) == joined(before));
}

// Several keyframes at once in Effect Controls: a frame around them, Shift for one more, pulled together, copied to where
// the playhead is, and deleted.
FTEST(filmdraft_keyframes_are_taken_several_at_a_time) {
    Desk d("fd_hand_keys");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const auto [cx, cy] = d.ed.clipPointForTests(d.a);
    d.ed.mouseDown(cx, cy, 0, false, 0);
    d.ed.mouseUp(cx, cy, 0);
    for (const double t : {0.2, 0.6, 1.0}) {
        FCHECK(qd_clip_set_motion(p, d.seq, d.a, "position", t * 100, 0, t, 0) == 1);
        FCHECK(qd_clip_set_motion(p, d.seq, d.a, "rotation", t * 10, 0, t, 0) == 1);
    }
    d.ed.command("Effect Controls");
    d.ed.refreshForTests();
    d.paint();
    d.paint();
    const auto spots = [&] {
        std::vector<draftui::Rect> out;
        for (const auto& [name, r] : d.ed.hitPlacesForTests())
            if (name.starts_with("ec:key:")) out.push_back(r);
        std::ranges::sort(out, [](const auto& a, const auto& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
        return out;
    };
    const auto times = [&](const char* prop) {
        std::vector<double> out;
        const auto r = qd::Json::parse(qd_clip_curve_json(p, d.seq, d.a, 0, prop));
        for (const auto& k : r.value().asArray()) out.push_back(k.at("time").asNumber());
        return out;
    };
    auto at = spots();
    FCHECK(at.size() == 6);
    if (at.size() != 6) return;
    const float per = (at[2].x - at[0].x) / 0.8f;  // of a second
    // around the last two of both rows, then pulled by the last of the first row
    const auto mid = [](const draftui::Rect& r) { return std::pair{r.x + r.w / 2, r.y + r.h / 2}; };
    d.drag(mid(at[1]).first - 9, at[0].y - 1, mid(at[2]).first + 9, at[5].bottom() - 2);
    d.drag(mid(at[2]).first, mid(at[2]).second, mid(at[2]).first + per * 0.2f, mid(at[2]).second);
    const auto pos = times("position"), rot = times("rotation");
    FCHECK(pos.size() == 3 && std::fabs(pos[0] - 0.2) < 1e-3 && std::fabs(pos[1] - 0.8) < 0.05 && std::fabs(pos[2] - 1.2) < 0.05);
    FCHECK(rot == pos);
    // copied, they land at the playhead with the same time between them
    d.ed.command("Copy");
    d.ed.seekForTests(1.5);
    d.ed.command("Paste");
    d.paint();
    FCHECK(times("position").size() == 5 && std::fabs(times("position")[4] - times("position")[3] - (pos[2] - pos[1])) < 1e-3);
    // what was pasted is chosen: Delete takes it away again
    d.ed.command("Clear");
    d.paint();
    FCHECK(times("position") == pos && times("rotation") == rot);
}

// The fx badge of a clip says what the line on it is of: Scale goes on it, is pulled, gets two keyframes and loses one.
FTEST(filmdraft_any_setting_is_a_line_on_the_clip) {
    Desk d("fd_hand_keyline");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const auto press = [&](const std::string& id, const std::string& answer, int button = 0) {
        const auto [x, y] = d.spot(id.c_str());
        d.host.answers = {answer};
        d.ed.mouseDown(x, y, button, false, 0);
        d.ed.mouseUp(x, y, button);
        d.paint();
    };
    press("trk:target:V1", "height:Large", 1);
    press("tl:fx:" + std::to_string(d.a), "way:0");
    const auto area = d.ed.clipLineAreaForTests(d.a);
    const auto scale = [&] { return qd::Json::parse(qd_clip_curve_json(p, d.seq, d.a, 0, "scale")).value(); };
    const auto still = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(d.a) + "\",\"time\":0}}";
        return qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result").at("motion").at("scale").asArray()[0].asNumber();
    };
    FCHECK(near(still(), 1));
    const float mid = area.y + area.h / 2, x = area.x + area.w / 2;  // 100 % of 200
    d.drag(x, mid, x, mid + area.h * 0.2f);
    FCHECK(still() < 0.75 && still() > 0.4);
    const double low = still();
    const float at = area.y + 4 + float(1 - low / 2) * (area.h - 8);
    d.drag(area.x + area.w * 0.3f, at, area.x + area.w * 0.3f, at, fd::ModCtrl);
    d.drag(area.x + area.w * 0.7f, at, area.x + area.w * 0.7f, at, fd::ModCtrl);
    FCHECK(scale().size() == 2);
    if (scale().size() != 2) return;
    d.drag(area.x + area.w * 0.7f, at, area.x + area.w * 0.8f, at - area.h * 0.3f);
    FCHECK(near(scale().asArray()[0].at("values").asArray()[0].asNumber(), low));
    FCHECK(scale().asArray()[1].at("values").asArray()[0].asNumber() > low + 0.4);
    const auto clips = d.ed.clipCountForTests();
    d.ed.command("Clear");  // the point that was held, not the clip
    d.paint();
    FCHECK(scale().size() == 1 && d.ed.clipCountForTests() == clips);
}

// Words are written on the picture where the Type tool was pressed, go to it with every letter, and are one step to undo.
FTEST(filmdraft_words_are_written_on_the_picture) {
    Desk d("fd_hand_words");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const auto titles = [&] {
        std::vector<std::pair<qd_id, qd::Json>> out;
        const std::string q = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\"}}";
        const auto line = qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value();
        for (const auto& t : line.at("result").at("videoTracks").asArray())
            for (const auto& c : t.at("clips").asArray()) {
                const qd_id id = c.at("id").isString() ? std::stoull(c.at("id").asString()) : c.at("id").asU64(0);
                const auto g = qd::Json::parse(qd_clip_generator_json(p, d.seq, id));
                if (g && g.value().at("nodes").isArray())
                    for (const auto& n : g.value().at("nodes").asArray())
                        if (n.at("type").asString() == "fx.generate.text") out.emplace_back(id, n);
            }
        return out;
    };
    const auto say = [&](const char* s) { for (; *s; ++s) d.ed.character(static_cast<unsigned char>(*s)); };
    const auto press = [&](float x, float y, bool twice = false) {
        d.ed.mouseMove(x, y, 0, false);
        d.ed.mouseDown(x, y, 0, false, 0);
        d.ed.mouseUp(x, y, 0);
        if (twice) d.ed.mouseDown(x, y, 0, true, 0), d.ed.mouseUp(x, y, 0);
        d.paint();
    };
    d.ed.key('T', 0);
    d.paint();
    auto [mx, my] = d.spot("pgm:draw");
    press(mx, my);
    FCHECK(titles().size() == 1);
    if (titles().empty()) {
        for (const auto& a : d.host.asks) std::printf("  asked: %s\n", a.c_str());
        std::printf("  chosen %zu, dialog '%s', error %s\n", d.ed.selectionForTests().size(), d.ed.dialogOpen().c_str(), qd_last_error());
        for (const qd_id id : d.ed.selectionForTests()) std::printf("  %s\n", qd_clip_generator_json(p, d.seq, id));
        return;
    }
    say("Hallo");
    FCHECK(titles().size() == 1 && titles()[0].second.at("params").at("text").asString() == "Hallo");
    d.ed.key(fd::KeyEnter, 0);
    say("AV");
    d.paint();
    FCHECK(titles()[0].second.at("params").at("text").asString() == "Hallo\nAV");
    // between A and V: nearer
    d.ed.key(fd::KeyLeft, 0);
    d.ed.key(fd::KeyLeft, fd::ModAlt);
    d.ed.key(fd::KeyLeft, fd::ModAlt);
    FCHECK(titles()[0].second.at("params").at("kerning").asString() == "6:-40");
    // a letter written before them takes the kerning along
    d.ed.key(fd::KeyUp, 0);
    d.ed.key(fd::KeyHome, 0);
    say("O");
    FCHECK(titles()[0].second.at("params").at("text").asString() == "OHallo\nAV" && titles()[0].second.at("params").at("kerning").asString() == "7:-40");
    d.ed.key('Z', fd::ModCtrl);
    FCHECK(titles()[0].second.at("params").at("text").asString() == "Hallo\nAV");
    d.ed.key(fd::KeyEscape, 0);
    d.paint();
    // the whole of it, the clip too, is one step
    d.ed.command("Undo");
    FCHECK(titles().empty());
    d.ed.command("Redo");
    FCHECK(titles().size() == 1 && titles()[0].second.at("params").at("text").asString() == "Hallo\nAV");
    d.paint();
    // pressed twice it is written in again, there
    std::tie(mx, my) = d.spot("pgm:hand");
    press(mx, my, true);
    d.ed.key('A', fd::ModCtrl);
    say("Neu");
    press(mx - 150, my - 90);  // beside the words: done
    FCHECK(titles()[0].second.at("params").at("text").asString() == "Neu");
    // nothing written, nothing left
    d.ed.key('T', 0);
    d.paint();
    d.ed.command("Undo");
    d.ed.command("Undo");
    d.paint();
    const std::size_t had = titles().size();
    d.ed.key('T', 0);
    d.paint();
    std::tie(mx, my) = d.spot("pgm:draw");
    press(mx - 60, my - 60);
    FCHECK(titles().size() == had + 1);
    d.ed.key(fd::KeyEscape, 0);
    d.paint();
    FCHECK(titles().size() == had);
}

// A clip is taken on the picture: moved, sized by a corner, turned beside it, and one lying over another is chosen there.

FTEST(filmdraft_a_clip_is_taken_on_the_picture) {
    Desk d("fd_hand_picture");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id over = qd_track_add(p, d.seq, 0);
    const char* g = R"({"nodes":[{"type":"source.solid","id":"9"}],"connections":[],"output":"9"})";
    const qd_id small = qd_clip_add_generator(p, d.seq, over, g, 0.0, 2.0, "Small");
    FCHECK(small && qd_clip_set_motion(p, d.seq, small, "scale", 0.25, 0.25, -1, 0) == 1);
    d.ed.refreshForTests();
    d.ed.seekForTests(0.5);
    d.paint();
    const auto motion = [&](qd_id clip, const char* what, std::size_t i) {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0.5}}";
        const auto v = qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result").at("motion").at(what);
        return v.isArray() ? v.asArray()[i].asNumber() : v.asNumber();
    };
    (void)d.spot("pgm:hand");  // the first picture is made beside the interface
    draftui::Rect pic{};
    for (const auto& [name, r] : d.ed.hitPlacesForTests())
        if (name == "pgm:hand") pic = r;
    FCHECK(pic.w > 100);
    const float mx = pic.x + pic.w / 2, my = pic.y + pic.h / 2, k = 1920 / pic.w;
    d.drag(mx + 5, my + 5, mx + 5 + 60, my + 5 + 40, fd::ModCtrl);  // Ctrl: past the lines of the frame
    FCHECK(std::fabs(motion(small, "position", 0) - 60 * k) < 1.5 * k && std::fabs(motion(small, "position", 1) - 40 * k) < 1.5 * k);
    FCHECK(near(motion(d.a, "position", 0), 0));
    d.paint();
    const auto [cx, cy] = d.spot("pgm:side2");
    const float ax = mx + 60, ay = my + 40;
    d.drag(cx, cy, ax + (cx - ax) * 2, ay + (cy - ay) * 2);
    FCHECK(std::fabs(motion(small, "scale", 0) - 0.5) < 0.03 && near(motion(small, "scale", 0), motion(small, "scale", 1)));
    d.paint();
    // round its corner, a quarter of a turn; Shift keeps it on whole eighths
    const auto [tx, ty] = d.spot("pgm:side1");
    const float rx = tx + 13, ry = ty - 13, ox = rx - ax, oy = ry - ay;
    d.ed.mouseMove(rx, ry, 0, false);
    d.ed.mouseDown(rx, ry, 0, false, 0);
    for (int i = 1; i <= 8; ++i) {
        const float t = float(i) / 8 * 1.5f;
        d.ed.mouseMove(ax + ox * std::cos(t) - oy * std::sin(t), ay + ox * std::sin(t) + oy * std::cos(t), fd::ModShift, true);
    }
    d.ed.mouseUp(ax - oy, ay + ox, 0);
    d.paint();
    FCHECK(near(motion(small, "rotation", 0), 90));
    // beside it lies the other one
    d.ed.mouseDown(pic.x + 12, pic.y + 12, 0, false, 0);
    d.ed.mouseUp(pic.x + 12, pic.y + 12, 0);
    d.paint();
    FCHECK(d.ed.selectionForTests().count(d.a) == 1 && d.ed.selectionForTests().count(small) == 0);
}

// Some of the words are chosen on the picture and get a size of their own in the panel; writing goes on after it, and what is
// written before them moves it along.
FTEST(filmdraft_one_word_looks_different) {
    Desk d("fd_hand_looks");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    d.ed.seekForTests(8);
    d.ed.command("Essential Graphics");
    d.ed.key('T', 0);
    d.paint();
    const auto [mx, my] = d.spot("pgm:draw");
    d.ed.mouseMove(mx, my, 0, false);
    d.ed.mouseDown(mx, my, 0, false, 0);
    d.ed.mouseUp(mx, my, 0);
    const auto say = [&](const char* s) { for (; *s; ++s) d.ed.character(static_cast<unsigned char>(*s)); };
    say("One two");
    FCHECK(d.ed.selectionForTests().size() == 1);
    if (d.ed.selectionForTests().size() != 1) return;
    const qd_id clip = *d.ed.selectionForTests().begin();
    const auto of = [&](const char* key) { return qd::Json::parse(qd_clip_generator_json(p, d.seq, clip)).value().at("nodes").asArray()[0].at("params").at(key); };
    for (int i = 0; i < 3; ++i) d.ed.key(fd::KeyLeft, fd::ModShift);
    d.paint();
    const double before = of("size").at("value").asNumber();
    const auto shown = [&] {  // the panel is rolled until the row is in it
        const auto panel = d.group("essential_graphics");
        for (int i = 0; i < 30; ++i) {
            const auto [sx, sy] = d.spot("gl:size");
            if (sy < panel.bottom() - 20) break;
            d.ed.wheel(panel.x + panel.w / 2, panel.y + panel.h / 2, -1, 0);
            d.paint();
        }
        return d.spot("gl:size");
    };
    const auto [x, y] = shown();
    d.drag(x, y, x + 60, y);
    d.paint();
    FCHECK(near(of("size").at("value").asNumber(), before));
    const std::string looks = of("looks").asString();
    FCHECK(looks.find("\"from\":4") != std::string::npos && looks.find("\"to\":7") != std::string::npos && looks.find("\"size\"") != std::string::npos);
    // copied and pasted, the word brings its look along; the words beside it keep theirs
    d.ed.key('C', kCtrl);
    d.ed.key(fd::KeyHome, 0);
    d.ed.key('V', kCtrl);
    FCHECK(of("text").asString() == "twoOne two" && of("looks").asString().find("\"from\":0") != std::string::npos && of("looks").asString().find("\"to\":3") != std::string::npos);
    for (int i = 0; i < 3; ++i) d.ed.key(fd::KeyBack, 0);
    FCHECK(of("text").asString() == "One two");
    d.ed.key(fd::KeyHome, 0);
    say("A ");
    FCHECK(of("text").asString() == "A One two" && of("looks").asString().find("\"from\":6") != std::string::npos);
    d.ed.key(fd::KeyEscape, 0);
    d.paint();
    // set for the whole text it is the same everywhere again
    const auto [x2, y2] = shown();
    d.drag(x2, y2, x2 + 30, y2);
    FCHECK(of("looks").asString().empty() && of("size").at("value").asNumber() > before);
}

// Restrict Trims to Subclip: a clip made of such a subclip is pulled no further than its ends; one of a free subclip is.
FTEST(filmdraft_a_clip_stays_in_its_subclip) {
    const std::string file = twoShots("qd-hands-sub.mp4", 160, 90);
    Desk d("fd_hand_sub");
    if (!d.ready || file.empty()) return;
    qd_project* p = d.ed.projectForTests();
    const qd_id item = qd_subclip_add(p, file.c_str(), "Part", 0.5, 1.0);
    FCHECK(item != 0 && qd_subclip_hold(p, item, 1) == 1);
    FCHECK(std::string(qd_panel_json(p)).find("\"held\":true") != std::string::npos);
    qd_id ids[8];
    const int n = qd_edit_overwrite(p, d.seq, file.c_str(), 0.5, 1.0, 20, d.v, 0, ids, 8);
    FCHECK(n >= 1);
    if (n < 1) return;
    FCHECK(qd_clips_keep_within(p, d.seq, ids, n, 0.5, 1.0) == 1);
    FCHECK(qd_clip_trim(p, d.seq, ids[0], 20, 0.8) == 0);
    FCHECK(qd_clip_trim(p, d.seq, ids[0], 20.1, 0.3) == 1);
    FCHECK(qd_clips_keep_within(p, d.seq, ids, n, 0, 0) == 1);
    FCHECK(qd_clip_trim(p, d.seq, ids[0], 20.1, 0.8) == 1);
}

// The way of a clip that moves lies on the picture: its keyframes are pulled there, and one of them is made smooth.
FTEST(filmdraft_the_way_of_a_clip_is_on_the_picture) {
    Desk d("fd_hand_way");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    FCHECK(qd_clip_set_motion(p, d.seq, d.a, "scale", 0.2, 0.2, -1, 0) == 1);
    FCHECK(qd_clip_set_motion(p, d.seq, d.a, "position", -500, -200, 0, 0) == 1);
    FCHECK(qd_clip_set_motion(p, d.seq, d.a, "position", 0, 200, 1, 1) == 1);
    FCHECK(qd_clip_set_motion(p, d.seq, d.a, "position", 500, -200, 1.9, 0) == 1);
    d.ed.refreshForTests();
    d.ed.selectForTests({d.a});
    d.ed.seekForTests(0.2);
    d.paint();
    d.paint();
    const auto keys = [&] { return qd::Json::parse(qd_clip_curve_json(p, d.seq, d.a, 0, "position")).value(); };
    const auto [x, y] = d.spot("pgm:way1");
    d.drag(x, y, x + 40, y);
    FCHECK(keys().size() == 3 && keys().asArray()[1].at("values").asArray()[0].asNumber() > 100 && near(keys().asArray()[1].at("values").asArray()[1].asNumber(), 200));
    FCHECK(keys().asArray()[1].at("kind").asNumber() == 1);  // it keeps its ease
    d.paint();
    d.host.answers = {"way:2"};
    const auto [x2, y2] = d.spot("pgm:way1");
    d.ed.mouseDown(x2, y2, 1, false, 0);
    d.ed.mouseUp(x2, y2, 1);
    FCHECK(keys().asArray()[1].contains("pathOut") && keys().asArray()[1].at("pathOut").asArray()[0].asNumber() > 0);
    d.paint();
    const auto [x3, y3] = d.spot("pgm:way-out");
    d.drag(x3, y3, x3, y3 + 30);
    const auto k = keys().asArray()[1];
    FCHECK(k.at("pathOut").asArray()[1].asNumber() > 50 && k.at("pathIn").asArray()[1].asNumber() < 0);  // one line through it
}

// Hours are hours at 29.97 too: the numbers of dropped-frame timecode, written and read back.
FTEST(filmdraft_dropped_frames_keep_the_hour) {
    constexpr double tv = 30000.0 / 1001, fast = 60000.0 / 1001;
    FCHECK(fd::timeCode(1799LL, tv, true) == "00;00;59;29" && fd::timeCode(1800LL, tv, true) == "00;01;00;02");
    FCHECK(fd::timeCode(17982LL, tv, true) == "00;10;00;00" && fd::timeCode(107892LL, tv, true) == "01;00;00;00");
    FCHECK(fd::timeCode(3600LL, fast, true) == "00;01;00;04" && fd::timeCode(1800LL, tv, false) == "00:01:00:00" && fd::timeCode(1500LL, 25, true) == "00:01:00:00");
    bool all = true;
    for (long long n = 0; n < 40000; n += 7) {
        long long h = 0, m = 0, s = 0, f = 0;
        std::sscanf(fd::timeCode(n, tv, true).c_str(), "%lld;%lld;%lld;%lld", &h, &m, &s, &f);
        all = all && fd::frameOfTimeCode(h, m, s, f, tv, true) == n;
    }
    FCHECK(all);
    FCHECK(near(fd::Editor::typedTimeForTests("01;00;00;00", tv, 0), 107892 / tv) && near(fd::Editor::typedTimeForTests("10000", 25, 0), 60));
}

// One track is made taller by the line under its header, the others stay; how it all stands is kept under a name.
FTEST(filmdraft_a_track_has_a_height_of_its_own) {
    Desk d("fd_hand_height");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    qd_track_add(p, d.seq, QD_TRACK_VIDEO);
    d.ed.refreshForTests();
    d.paint();
    d.paint();
    const auto [x, y1] = d.spot("trk:pull:V1");
    const float under = d.spot("tl:line").second, high = under - y1;
    d.drag(x, y1, x, y1 - 30);
    const float after = d.spot("tl:line").second - d.spot("trk:pull:V1").second;
    FCHECK(std::fabs(after - high - 30) < 4);
    d.host.answers = {"heights:save"};
    d.ed.timelineViewMenuForTests(300, 600);
    d.paint();
    d.ed.key(13, 0);  // the name it offers
    d.paint();
    d.host.answers = {"Minimize All Tracks"};
    d.ed.timelineViewMenuForTests(300, 600);
    d.paint();
    d.paint();
    FCHECK(d.spot("tl:line").second - d.spot("trk:pull:V1").second < after - 10);
    d.host.answers = {"heights:use:Timeline 1"};
    d.ed.timelineViewMenuForTests(300, 600);
    d.paint();
    d.paint();
    FCHECK(std::fabs(d.spot("tl:line").second - d.spot("trk:pull:V1").second - after) < 2);
}

// The Timecode panel says what it is asked to say, on as many lines as it is given.
FTEST(filmdraft_the_timecode_panel_has_lines_of_its_own) {
    Desk d("fd_hand_tc");
    if (!d.ready) return;
    d.ed.command("Timecode");
    d.paint();
    const auto pressed = [&](const char* where, const char* what) {
        d.paint();
        const auto [x, y] = d.spot(where);
        d.host.answers = {what};
        d.ed.mouseDown(x, y, 1, false, 0);
        d.ed.mouseUp(x, y, 1);
        d.paint();
    };
    float x = 0, y = 0;
    FCHECK(d.ed.controlPoint("tc:line:3", &x, &y) && !d.ed.controlPoint("tc:line:4", &x, &y));
    pressed("tc:line:0", "=Add Line");
    FCHECK(d.ed.controlPoint("tc:line:4", &x, &y));
    pressed("tc:line:1", "is:Remaining");
    pressed("tc:line:4", "=Remove Line");
    FCHECK(!d.ed.controlPoint("tc:line:4", &x, &y));
    const float full = d.spot("tc:line:1").second - d.spot("tc:line:0").second;
    pressed("tc:line:0", "=Compact");
    FCHECK(d.spot("tc:line:1").second - d.spot("tc:line:0").second < full);
}

// A file on its way in is copied beside the project, or written again to be light to edit.
static bool smallFile(qd_project* p, qd_id seq, const std::string& to) {
    qd_export_options o{};
    o.path = to.c_str(), o.format = "h264-mp4", o.crf = 12, o.allow_gpl = 1, o.width = 320, o.from = 0, o.to = 4;
    return qd_export_run(p, seq, &o, nullptr, 0, nullptr, nullptr) == 1;
}

FTEST(filmdraft_what_comes_in_can_be_copied_or_transcoded) {
    Desk d("fd_hand_ingest");
    if (!d.ready) return;
    const auto from = fs::temp_directory_path() / "qd-hands-ingest";
    std::error_code ec;
    fs::remove_all(from, ec);
    fs::create_directories(from, ec);
    const std::string file = (from / "shot.mp4").string();
    FCHECK(smallFile(d.ed.projectForTests(), d.seq, file));
    const auto ways = std::vector<std::pair<std::string, std::string>>{{"Copy", "shot.mp4"}, {"Transcode", "shot.mov"}};
    for (const auto& [way, name] : ways) {
        d.ed.preferForTests("Project", "Ingest", way);
        const std::size_t before = d.ed.mediaPathsForTests().size();
        d.ed.importThroughCheckerForTests({file});
        const auto now = d.ed.mediaPathsForTests();
        FCHECK(now.size() == before + 1);
        if (now.size() != before + 1) continue;
        const fs::path in = now.back();
        if (in.filename() != name) std::printf("  %s\n", now.back().c_str());
        FCHECK(in.filename() == name && in.parent_path().filename() == "Media" && fs::exists(in, ec) && fs::exists(file, ec));
        qd_media_info info{};
        FCHECK(qd_media_probe(now.back().c_str(), &info) == 1 && (way == "Copy" || std::string(info.video_codec).find("prores") != std::string::npos));
    }
    fs::remove_all(from, ec);
}

// An effect put on the file, on the Source tab of Effect Controls, is seen on every clip of that file and kept by the project.
FTEST(filmdraft_a_file_has_effects_of_its_own) {
    Desk d("fd_hand_file_fx");
    if (!d.ready) return;
    qd_project* p = d.ed.projectForTests();
    const std::string file = (fs::temp_directory_path() / "qd-hands-file.mp4").string();
    FCHECK(smallFile(p, d.seq, file));
    const qd_id one = qd_clip_add_media(p, d.seq, d.v, file.c_str(), 10, 0, 1), two = qd_clip_add_media(p, d.seq, d.v, file.c_str(), 12, 0.5, 1);
    FCHECK(one && two);
    const char* paths[] = {file.c_str()};
    (void)qd_media_import(p, paths, 1, 0);
    d.ed.refreshForTests();
    const auto grey = [&](double t) {
        int w = 0, h = 0;
        std::vector<std::uint8_t> px(1920 * 1080 * 4);
        FCHECK(qd_render_frame(p, d.seq, t, 0.25f, px.data(), 480 * 4, &w, &h) == 1);
        return int(px[(std::size_t(h / 2) * 480 + std::size_t(w / 2)) * 4]);
    };
    const int was = grey(10.5), plain = grey(1);
    d.ed.selectForTests({one});
    d.ed.refreshForTests();
    d.ed.seekForTests(10.5);
    d.ed.command("Effect Controls");
    d.paint();
    const auto [x, y] = d.spot("ec:tab:source");
    d.ed.mouseDown(x, y, 0, false, 0);
    d.ed.mouseUp(x, y, 0);
    d.paint();
    FCHECK(d.ed.putOnFileForTests("filter.color"));
    const qd_id held = qd_media_source_effects(p, file.c_str());
    const auto fx = qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(d.seq) + "\",\"clip\":\"" + std::to_string(held) + "\",\"time\":0}}").c_str(), "project.read")).value().at("result").at("effects");
    FCHECK(fx.size() == 1);
    if (fx.size() != 1) return;
    const double stops = -2;
    FCHECK(qd_effect_set(p, d.seq, held, qd_id(std::stoull(fx.asArray()[0].at("id").asString())), "exposure", &stops, 1, -1) == 1);
    const int now = grey(10.5), other = grey(12.5);
    if (!(now < was - 20)) std::printf("  %d, then %d and %d\n", was, now, other);
    FCHECK(now < was - 20 && std::abs(now - other) < 4 && grey(1) == plain);
    d.ed.refreshForTests();
    d.paint();
    float hx = 0, hy = 0;
    FCHECK(!d.ed.controlPoint("ec:bar:motion", &hx, &hy) && d.ed.controlPoint("ec:bar:fx" + fx.asArray()[0].at("id").asString(), &hx, &hy));
    const std::string saved = (fs::temp_directory_path() / "qd-hands-file.fdproj").string();
    FCHECK(qd_project_save(p, saved.c_str(), 0, 0) == 1);
    qd_project* again = qd_project_open(saved.c_str());
    FCHECK(again != nullptr);
    if (again) {
        int w = 0, h = 0;
        std::vector<std::uint8_t> px(1920 * 1080 * 4);
        FCHECK(qd_render_frame(again, d.seq, 12.5, 0.25f, px.data(), 480 * 4, &w, &h) == 1 && std::abs(int(px[(std::size_t(h / 2) * 480 + std::size_t(w / 2)) * 4]) - now) < 4);
        qd_project_free(again);
    }
    FCHECK(qd_undo(p) == 1 && qd_undo(p) == 1);
    FCHECK(std::abs(grey(12.5) - was) < 4);
}

// Music pulled to another length with the Remix tool, its settings in Essential Sound, and the way back.
FTEST(filmdraft_music_is_made_to_fit) {
    Desk d("fd_hand_remix");
    if (!d.ready || !qd::mediaBackendAvailable()) return;
    qd_project* p = d.ed.projectForTests();
    const std::string file = (fs::temp_directory_path() / "qd-hands-song.wav").string();
    {
        qd::EncodeSettings es;
        es.audioOnly = true;
        es.audioCodec = "pcm_s16le";
        es.audioFormat = qd::AudioFormat{44100, 1};
        auto w = qd::createMediaWriter(file, es);
        FCHECK(w.ok());
        if (!w) return;
        qd::AudioBuffer a(44100 * 24, 1);  // a click twice a second, over a note that changes every two seconds
        for (std::size_t i = 0; i < a.frames(); ++i) {
            const double t = double(i) / 44100, in = std::fmod(t, 0.5);
            const int bar = int(t / 2) % 4;
            a.data()[i] = float(0.2 * std::sin(6.2831853 * (bar == 0 ? 220 : bar == 1 ? 262 : bar == 2 ? 330 : 294) * t) + 0.6 * std::exp(-in * 60) * std::sin(6.2831853 * 1800 * in));
        }
        FCHECK(w.value()->writeAudio(a).ok() && w.value()->finish().ok());
    }
    qd_id track = 0;
    const auto tracks = qd::Json::parse(qd_sequence_tracks_json(p, d.seq)).value();
    for (const auto& t : tracks.asArray())
        if (!track && t.at("kind").asString() == "audio") track = qd_id(std::stoull(t.at("id").asString()));
    const qd_id clip = qd_clip_add_media(p, d.seq, track, file.c_str(), 0, 0, 24);
    FCHECK(clip != 0);
    d.ed.selectForTests({clip});
    d.ed.refreshForTests();
    d.ed.key(fd::KeyBackslash, 0);
    d.paint();
    d.ed.command("Remix Tool");
    FCHECK(d.ed.toolForTests() == "remix");
    FCHECK(!d.ed.enabledForTests("Revert Remix") && d.ed.enabledForTests("Remix Properties…"));
    d.host.queued = true;  // the listening is done beside the window, and what follows it on the window's own thread
    const auto settle = [&] {
        for (int i = 0; i < 400 && (d.ed.workingForTests() || i < 3); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20)), d.host.pump();
        d.paint();
    };
    d.ed.remixForTests(clip, 14);
    settle();
    FCHECK(std::fabs(d.at(clip).length - 14) < 3 && d.ed.enabledForTests("Revert Remix"));
    d.ed.command("Remix Properties…");
    d.paint();
    float x = 0, y = 0;
    FCHECK(d.ed.controlPoint("es:remix:target", &x, &y) && d.ed.controlPoint("es:remix:segments", &x, &y) && d.ed.controlPoint("es:remix:revert", &x, &y));
    const double was = d.at(clip).length;
    const auto [sx, sy] = d.spot("es:remix:segments");
    d.drag(sx, sy, sx + 30, sy);
    settle();
    FCHECK(std::fabs(d.at(clip).length - was) < 3);
    d.ed.command("Revert Remix");
    FCHECK(is(d.at(clip), 0, 24));
}

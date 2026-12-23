// FilmDraft Pro 2027's keyboard: every key in the default set does its edit, or says why it cannot. An editor who
// moves to FilmDraft brings their hands with them, so a key that is listed and does nothing is a defect.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "Editor.h"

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
    std::string popupMenu(const std::vector<draftui::MenuItem>&, float, float, int) override {
        if (answers.empty()) return {};
        std::string a = answers.front();
        answers.erase(answers.begin());
        return a;
    }
    void setCursor(fd::Cursor) override {}
    void capture(bool) override {}
    std::vector<std::string> openFiles(const std::string&, const std::vector<fd::FileType>&, bool) override { return {}; }
    std::string saveFile(const std::string&, const std::vector<fd::FileType>&, const std::string&, const std::string&) override { return {}; }
    std::vector<std::string> asks;  // every dialog the interface put in front of the person, in order
    int ask(const std::string& title, const std::string& message, int, const std::vector<std::string>&) override {
        asks.push_back(title + ": " + message);
        return 1;
    }
    void about() override {}
    void post(std::function<void()> fn) override { fn(); }
    void quit() override {}
    void reveal(const std::string&) override {}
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

// The key and modifiers a name such as "Ctrl+Alt+Left" stands for.
bool parseKey(const std::string& name, int& vk, unsigned& mods) {
    static const std::vector<std::pair<std::string, int>> named = {
        {"Space", fd::KeySpace}, {"Enter", fd::KeyEnter}, {"Backspace", fd::KeyBack}, {"Delete", fd::KeyDelete}, {"Home", fd::KeyHome},
        {"End", fd::KeyEnd}, {"Page Up", 0x21}, {"Page Down", 0x22}, {"Left", fd::KeyLeft}, {"Right", fd::KeyRight}, {"Up", fd::KeyUp},
        {"Down", fd::KeyDown}, {"=", fd::KeyPlus}, {"-", fd::KeyMinus}, {",", fd::KeyComma}, {".", fd::KeyPeriod}, {"/", fd::KeySlash},
        {"`", fd::KeyBacktick}, {";", fd::KeySemicolon}, {"'", fd::KeyQuote}, {"\\", fd::KeyBackslash}, {"[", fd::KeyBracketL},
        {"]", fd::KeyBracketR}};
    std::string rest = name;
    mods = 0;
    for (const auto& [word, bit] : {std::pair<std::string, unsigned>{"Ctrl+", kCtrl}, {"Alt+", kAlt}, {"Shift+", kShift}})
        if (rest.rfind(word, 0) == 0) { mods |= bit; rest = rest.substr(word.size()); }
    for (const auto& [n, k] : named)
        if (n == rest) { vk = k; return true; }
    if (rest.size() == 1 && std::isalnum(static_cast<unsigned char>(rest[0]))) { vk = rest[0]; return true; }
    if (rest.size() == 2 && rest[0] == 'F') { vk = fd::KeyF1 + (rest[1] - '1'); return true; }
    return false;
}
}  // namespace

// Every key of the set is a key the program can read, and pressing it either acts or leaves a reason in Events. A
// command nobody handles used to be swallowed in silence: Q, W, E, N and R were in the list and did nothing.
FTEST(filmdraft_every_listed_key_acts_or_says_why) {
    const auto keys = fd::premiereDefaultKeys();
    std::set<std::string> commands;
    for (const auto& [cmd, key] : keys) commands.insert(cmd);
    FCHECK(commands.size() >= 150);
    auto t = std::make_unique<Cut>("fd_keys_all");
    for (const auto& [cmd, key] : keys) {
        if (cmd.rfind("Select Camera ", 0) == 0) continue;  // the digits are camera keys only inside Multi-Camera View
        int vk = 0;
        unsigned mods = 0;
        const bool readable = parseKey(key, vk, mods);
        FCHECK(readable);
        if (!readable) continue;
        const bool answered = t->ed.key(vk, mods);
        if (!answered) std::printf("no answer: %s (%s)\n", cmd.c_str(), key.c_str());
        FCHECK(answered);
        // back to a plain editing state for the next key
        if (!t->ed.dialogOpen().empty()) t->ed.key(fd::KeyEscape, 0);
        if (t->ed.trimModeOn()) t->ed.key(fd::KeyEscape, 0);
        if (t->ed.home() || !t->ed.dialogOpen().empty() || !t->ed.projectForTests()) t = std::make_unique<Cut>("fd_keys_all");
    }
}

FTEST(filmdraft_menus_show_the_keys_the_keyboard_has) {
    Cut t("fd_keys_menus");
    auto shown = [&](int bar, const char* label) {
        for (const auto& it : t.ed.barItems(bar))
            if (it.label == label) return it.shortcut;
        return std::string("no row");
    };
    FCHECK(shown(7, "Effect Controls") == "Shift+5");
    FCHECK(shown(7, "Effects") == "Shift+7");
    FCHECK(shown(7, "Maximize Frame") == "Shift+`");
    FCHECK(shown(2, "Speed/Duration…") == "Ctrl+R");
    FCHECK(shown(3, "Extend Selected Edit to Playhead") == "E");
}

FTEST(filmdraft_q_and_w_trim_to_the_playhead_and_close_the_gap) {
    Cut t("fd_keys_qw");
    t.ed.seekForTests(2.5);
    FCHECK(t.ed.key('Q', 0));
    FCHECK(is(t.at(t.a), 0, 2) && is(t.at(t.b), 2, 1.5) && is(t.at(t.c), 3.5, 2));
    FCHECK(near(t.ed.positionForTests(), 2.0));  // the playhead goes with the cut
    t.ed.key('Z', kCtrl);
    FCHECK(is(t.at(t.b), 2, 2) && is(t.at(t.c), 4, 2));
    t.ed.seekForTests(2.5);
    FCHECK(t.ed.key('W', 0));
    FCHECK(is(t.at(t.b), 2, 0.5) && is(t.at(t.c), 2.5, 2));
}

FTEST(filmdraft_ctrl_alt_q_and_w_leave_the_gap) {
    Cut t("fd_keys_trim");
    t.ed.seekForTests(2.5);
    FCHECK(t.ed.key('Q', kCtrl | kAlt));
    FCHECK(is(t.at(t.b), 2.5, 1.5) && is(t.at(t.c), 4, 2));
    t.ed.key('Z', kCtrl);
    t.ed.seekForTests(2.5);
    FCHECK(t.ed.key('W', kCtrl | kAlt));
    FCHECK(is(t.at(t.b), 2, 0.5) && is(t.at(t.c), 4, 2));
}

FTEST(filmdraft_nudge_moves_by_the_frame) {
    Cut t("fd_keys_nudge");
    t.ed.selectForTests({t.c});
    FCHECK(t.ed.key(fd::KeyRight, kAlt));
    const double one = t.at(t.c).start - 4.0;
    FCHECK(one > 0.0 && one < 0.05);
    FCHECK(t.ed.key(fd::KeyRight, kAlt | kShift));
    FCHECK(near(t.at(t.c).start, 4 + 6 * one));
    // two clips side by side keep their lengths: the one in front moves first
    t.ed.selectForTests({t.b, t.c});
    FCHECK(t.ed.key(fd::KeyRight, kAlt));
    FCHECK(is(t.at(t.b), 2 + one, 2) && is(t.at(t.c), 4 + 7 * one, 2));
    // nothing goes before the start
    t.ed.selectForTests({t.a});
    FCHECK(t.ed.key(fd::KeyLeft, kAlt));
    FCHECK(is(t.at(t.a), 0, 2));
}

FTEST(filmdraft_slide_keeps_the_clip_and_moves_its_neighbours_edges) {
    Cut t("fd_keys_slide");
    t.ed.selectForTests({t.b});
    FCHECK(t.ed.key(fd::KeyComma, kAlt | kShift));
    const Span b = t.at(t.b);
    FCHECK(b.start < 2.0 && b.start > 1.7 && near(b.length, 2));
    FCHECK(near(t.at(t.a).length, b.start) && near(t.at(t.c).start, b.start + 2));
}

FTEST(filmdraft_selection_and_edit_points_from_the_keyboard) {
    Cut t("fd_keys_select");
    t.ed.selectForTests({t.a});
    FCHECK(t.ed.key(fd::KeyDown, kCtrl));  // Select Next Clip
    FCHECK(t.ed.key(fd::KeyHome, kShift));
    FCHECK(near(t.ed.positionForTests(), 2));
    FCHECK(t.ed.key(fd::KeyEnd, kShift));
    FCHECK(near(t.ed.positionForTests(), 4));
    FCHECK(t.ed.key(fd::KeyUp, kCtrl));
    FCHECK(t.ed.key(fd::KeyHome, kShift));
    FCHECK(near(t.ed.positionForTests(), 0));
    // Down stops at edits on the target tracks; Shift+Down at edits on any track
    qd_project* p = t.ed.projectForTests();
    const qd_id v2 = qd_track_add(p, t.seq, QD_TRACK_VIDEO);
    const char* g = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";
    FCHECK(qd_clip_add_generator(p, t.seq, v2, g, 1.0, 0.5, "D") != 0);
    t.ed.refreshForTests();
    t.ed.seekForTests(0);
    FCHECK(t.ed.key(fd::KeyDown, 0) && near(t.ed.positionForTests(), 2));
    t.ed.seekForTests(0);
    FCHECK(t.ed.key(fd::KeyDown, kShift) && near(t.ed.positionForTests(), 1));
}

// Ctrl+T makes a title and opens it in the Title tool, ready to type. One Escape closes the tool and keeps the title.
FTEST(filmdraft_ctrl_t_makes_a_title_and_opens_the_title_tool) {
    Cut t("fd_keys_title");
    FCHECK(t.ed.dialogOpen().empty());
    FCHECK(t.ed.key('T', kCtrl));
    FCHECK(t.ed.dialogOpen() == "title-edit");
    const qd_id title = t.ed.titleClipForTests();
    FCHECK(title != 0 && title != t.a && title != t.b && title != t.c);
    FCHECK(t.at(title).length > 0);
    t.ed.key(fd::KeyEscape, 0);
    FCHECK(t.ed.dialogOpen().empty());
    FCHECK(t.at(title).length > 0);
    FCHECK(is(t.at(t.a), 0, 2) && is(t.at(t.b), 2, 2) && is(t.at(t.c), 4, 2));  // the cut under it is as it was
}

// A key a person set for themselves stays theirs when a later version gives that key a command of its own.
FTEST(filmdraft_a_persons_own_key_is_not_taken_by_a_new_default) {
    const std::string dir = freshDir("fd_keys_mine");
    fs::create_directories(fs::path(dir) / "Keyboard Shortcuts");
    std::ofstream(fs::path(dir) / "Keyboard Shortcuts" / "Custom.fdkeys")
        << R"({"format":"fdkeys","version":1,"keys":{"Snap in Timeline":["Alt+Right"]}})";
    FakeHost host(dir);
    fd::Editor ed(host, paths());
    std::string err;
    FCHECK(ed.load(err));
    FCHECK(ed.newProject());
    auto snap = [&] {
        for (const auto& it : ed.barItems(3))
            if (it.label == "Snap in Timeline") return it.checked;
        return false;
    };
    FCHECK(snap());
    FCHECK(ed.key(fd::KeyRight, kAlt));
    FCHECK(!snap());
}

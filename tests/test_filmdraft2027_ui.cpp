// FilmDraft Pro 2027's interface (apps/filmdraft-2027/ui): the menus come from the boards, the workspace is the
// engine's (board "Main" / "Docking"), and on Windows the frame is drawn at the board's own sizes: no logo in the
// menu bar, the panel groups where the board has them, panels docked by dragging a tab.
#include <cstdio>
#include <filesystem>
#include <functional>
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
    void invalidate() override { ++invalidations; }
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
    int ask(const std::string&, const std::string&, int) override { return 1; }
    void about() override {}
    void post(std::function<void()> fn) override { fn(); }
    void quit() override {}
    void reveal(const std::string&) override {}
    std::string settingsDir() override { return dir; }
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

const draftui::MenuItem* row(const std::vector<draftui::MenuItem>& items, const std::string& label) {
    for (const auto& it : items)
        if (it.label == label) return &it;
    return nullptr;
}
}  // namespace

FTEST(filmdraft2027_menus_are_the_boards_bound_to_commands) {
    FakeHost host(freshDir("fd2027_menus"));
    fd::Editor ed(host, paths());
    std::string err;
    FCHECK(ed.load(err));
    // File: the board's rows and shortcuts; without a project only what can work is enabled.
    auto file = ed.barItems(0);
    FCHECK(row(file, "Open Project…") && row(file, "Open Project…")->shortcut == "Ctrl+O" && row(file, "Open Project…")->enabled);
    FCHECK(row(file, "Save") && !row(file, "Save")->enabled);
    FCHECK(row(file, "New") && row(file, "New")->submenu && !row(file, "New")->items.empty());
    FCHECK(ed.newProject());
    file = ed.barItems(0);
    FCHECK(row(file, "Save")->enabled && row(file, "Import…")->enabled);
    // Sequence: Snap in Timeline is a real toggle (checked from the program, not from the board's picture).
    auto seq = ed.barItems(3);
    FCHECK(row(seq, "Snap in Timeline") && row(seq, "Snap in Timeline")->checked);
    ed.command("Snap in Timeline");
    seq = ed.barItems(3);
    FCHECK(!row(seq, "Snap in Timeline")->checked);
    // Window: a panel row is checked when the panel is in the workspace; choosing it closes or opens it.
    auto win = ed.barItems(7);
    FCHECK(row(win, "Effect Controls") && row(win, "Effect Controls")->checked);
    FCHECK(row(win, "Info") && !row(win, "Info")->checked);
    FCHECK(row(win, "Workspaces") && row(win, "Workspaces")->items.size() >= 5);
    // Help ends with About, as on the board.
    auto help = ed.barItems(8);
    FCHECK(!help.empty() && help.back().label == "About FilmDraft Pro…" && help.back().enabled);
}

#ifdef _WIN32
#include "draftui/Canvas.h"

FTEST(filmdraft2027_frame_is_drawn_at_the_boards_sizes) {
    FakeHost host(freshDir("fd2027_frame"));
    fd::Editor ed(host, paths());
    std::string err;
    FCHECK(ed.load(err));
    FCHECK(ed.newProject());
    auto c = draftui::Canvas::create(1440, 900, draftui::Scale(1.0f));
    FCHECK(c.ok());
    if (!c) return;
    auto& canvas = *c.value();
    FCHECK(canvas.loadFonts(QD_DRAFTUI_FONTS).ok());
    canvas.begin();
    ed.paint(canvas, 1440, 900);
    FCHECK(canvas.end().ok());
    // No logo in the menu bar: where the board had it (8,6 16x16) there is no amber (the logo's colour), only the
    // bar and the first title's text.
    bool amber = false;
    for (int y = 6; y < 22; ++y)
        for (int x = 8; x < 24; ++x) {
            const auto p = canvas.pixel(x, y);
            if (p.r() > 200 && p.g() > 120 && p.g() < 190 && p.b() < 110) amber = true;
        }
    FCHECK(!amber);
    FCHECK(canvas.pixel(4, 14) == draftui::rgb(0x1B1B1B));
    // The groups of the board "Main": Source 4..566, Program 570..1132, Properties 1136..1436 (y 74..466);
    // Project 4..364, Tools 368..404, Timeline 408..1388, Audio Meters 1392..1436 (y 470..896).
    auto at = [&](const std::string& panel) {
        for (const auto& g : ed.groups())
            for (const auto& p : g.panels)
                if (p == panel) return g.r;
        return draftui::Rect{};
    };
    const auto src = at("source"), prog = at("program"), props = at("properties"), tl = at("timeline"), proj = at("project");
    FCHECK(src.x == 4 && src.y == 74 && std::abs(src.w - 562) <= 1 && std::abs(src.h - 392) <= 1);
    FCHECK(std::abs(prog.x - 570) <= 1 && std::abs(props.x - 1136) <= 1 && std::abs(props.right() - 1436) <= 1);
    FCHECK(std::abs(tl.x - 408) <= 1 && std::abs(tl.w - 980) <= 1 && std::abs(proj.w - 360) <= 1 && std::abs(tl.bottom() - 896) <= 1);
    // A panel's fill (#1E1E1E) inside Program's tab row, and the 4 px gap (#111111) between Source and Program.
    FCHECK(canvas.pixel(900, 80) == draftui::rgb(0x1E1E1E));
    FCHECK(canvas.pixel(568, 200) == draftui::rgb(0x111111));
    // Dragging the Info-less History tab... : drag the Effects tab onto Program's left edge docks it there.
    canvas.begin();
    ed.paint(canvas, 1440, 900);
    (void)canvas.end();
    const auto projTabs = at("project");
    (void)projTabs;
    // Press on the Project group's first tab, move onto Program's left edge, release.
    ed.mouseDown(20, 482, 0, false, 0);
    ed.mouseMove(40, 482, 0, true);
    ed.mouseMove(prog.x + 30, prog.y + prog.h / 2, 0, true);
    ed.mouseUp(prog.x + 30, prog.y + prog.h / 2, 0);
    canvas.begin();
    ed.paint(canvas, 1440, 900);
    (void)canvas.end();
    const auto moved = at("project"), prog2 = at("program");
    FCHECK(moved.y == prog2.y && moved.right() <= prog2.x);  // now beside Program, on its left
}
#endif

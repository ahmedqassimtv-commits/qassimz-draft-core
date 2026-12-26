// qd-ui-pictures: FilmDraft Pro's interface drawn into pictures on a developer's Linux machine.
//
//   qd-ui-pictures <folder> <width> <height> <scale> <dark|light[:accent]> <steps.json>
//
// The steps are the ones the picture checks use (ui/AcceptanceScript.cpp); every {"ui.shot"} writes <folder>/<path>.png and
// prints the texts of that screen that are cut by an edge or run into one another. Width and height are device pixels.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "Canvas_pictures.h"
#include "Editor.h"

namespace {
namespace fs = std::filesystem;
using draftui::DrawnText;
using draftui::PixelRect;

int common(int a0, int a1, int b0, int b1) { return std::min(a1, b1) - std::max(a0, b0); }

void report(const std::string& screen, const draftui::TextLog& log) {
    const auto say = [&](const char* what, const DrawnText& t, const std::string& more = {}) {
        std::string shown = t.text.substr(0, 70);
        std::replace(shown.begin(), shown.end(), '\n', ' ');
        std::printf("%s | %s | %d,%d %dx%d | %s%s\n", screen.c_str(), what, t.ink.x, t.ink.y, t.ink.w, t.ink.h, shown.c_str(), more.c_str());
    };
    for (std::size_t i = 0; i < log.texts.size(); ++i) {
        const auto& t = log.texts[i];
        const PixelRect &k = t.ink, &c = t.clip;
        const bool seen = common(k.x, k.x + k.w, c.x, c.x + c.w) > 2 && common(k.y, k.y + k.h, c.y, c.y + c.h) > 2;
        if (!seen) continue;
        // QD_UI_LATIN=1: what an Arabic interface still says in Latin letters.
        static const bool latin = std::getenv("QD_UI_LATIN") != nullptr;
        if (latin && !std::any_of(t.text.begin(), t.text.end(), [](char ch) { return (static_cast<unsigned char>(ch) & 0xF8) == 0xD8; }) &&
            std::count_if(t.text.begin(), t.text.end(), [](unsigned char ch) { return std::isalpha(ch) != 0; }) > 2)
            say("NOT ARABIC", t);
        if (k.x < c.x - 1 || k.x + k.w > c.x + c.w + 1) say("CUT SIDE", t);
        if (t.shortened) say("SHORTENED", t);
        else if (!t.wrap && k.w > t.box.w + 2) say("WIDER THAN ITS BOX", t, " (box " + std::to_string(t.box.w) + ")");
        if (t.wrap && k.y + k.h > t.box.y + t.box.h + 3) say("TALLER THAN ITS BOX", t, " (box " + std::to_string(t.box.h) + ")");
        for (std::size_t j = i + 1; j < log.texts.size(); ++j) {
            const auto& o = log.texts[j];
            const int w = common(std::max(k.x, c.x), std::min(k.x + k.w, c.x + c.w), std::max(o.ink.x, o.clip.x), std::min(o.ink.x + o.ink.w, o.clip.x + o.clip.w));
            const int h = common(std::max(k.y, c.y), std::min(k.y + k.h, c.y + c.h), std::max(o.ink.y, o.clip.y), std::min(o.ink.y + o.ink.h, o.clip.y + o.clip.h));
            if (w > 1 && h > 2) say("RUNS INTO", t, "  <->  " + o.text.substr(0, 60));
        }
    }
}

struct PictureHost final : fd::Host {
    std::vector<Screen> screens() override {
        return {{"one", "Monitor 1: 1920 x 1200", 1920, 1200, true}, {"two", "Monitor 2: 1920 x 1080", 1920, 1080, false}};
    }
    fs::path folder, home;
    int w = 0, h = 0;
    draftui::Scale scale;
    fd::Editor* editor = nullptr;
    std::unique_ptr<draftui::Canvas> canvas;
    std::mutex mutex;
    std::vector<std::function<void()>> posted;

    void paint() {
        canvas->begin();
        editor->paint(*canvas, float(w) / scale.factor(), float(h) / scale.factor());
        (void)canvas->end();
    }
    void invalidate() override {}
    bool paintNow() override { paint(); return true; }
    bool shot(const std::string& path) override {
        paint();
        paint();  // what the first one measured is in its place in the second
        const std::string name = fs::path(path).stem().string();
        report(name, draftui::Pictures::log(*canvas));
        // Panels in windows of their own: a picture each, beside that of the program's window.
        int n = 0;
        for (const auto& f : editor->floating()) {
            auto own = draftui::Canvas::create(int(f.w * scale.factor()), int(f.h * scale.factor()), scale);
            if (!own || !own.value()->loadFonts(QD_APP_FONTS)) return false;
            for (int i = 0; i < 2; ++i) {
                own.value()->begin();
                editor->paintFloating(*own.value(), f.panel, f.w, f.h);
                (void)own.value()->end();
            }
            if (!draftui::Pictures::save(*own.value(), (folder / (name + "-window" + std::to_string(++n) + ".png")).string())) return false;
        }
        return draftui::Pictures::save(*canvas, (folder / (name + ".png")).string());
    }
    void settle(int ms) override {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        do {
            std::vector<std::function<void()>> now;
            { std::lock_guard lock(mutex); now.swap(posted); }
            for (auto& fn : now) fn();
            editor->tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        } while (std::chrono::steady_clock::now() < until);
    }
    std::string popupMenu(const std::vector<draftui::MenuItem>&, float, float, int) override { return {}; }
    void setCursor(fd::Cursor) override {}
    void capture(bool) override {}
    std::vector<std::string> openFiles(const std::string&, const std::vector<fd::FileType>&, bool) override { return {}; }
    std::string saveFile(const std::string&, const std::vector<fd::FileType>&, const std::string&, const std::string&) override { return {}; }
    int ask(const std::string& title, const std::string& text, int, const std::vector<std::string>&) override {
        std::printf("asked: %s: %s\n", title.c_str(), text.c_str());
        return 1;
    }
    void about() override {}
    void post(std::function<void()> fn) override { std::lock_guard lock(mutex); posted.push_back(std::move(fn)); }
    void quit() override {}
    void reveal(const std::string&) override {}
    std::string settingsDir() override { return home.string(); }
    std::string chooseFolder(const std::string&, const std::string&) override { return {}; }
    std::string documentsDir() override { return home.string(); }
};

}  // namespace

int main(int argc, char** argv) {
    if (argc != 7) return std::fprintf(stderr, "qd-ui-pictures <folder> <width> <height> <scale> <dark|light[:accent]> <steps.json>\n"), 2;
    PictureHost host;
    host.folder = argv[1];
    host.home = host.folder / "home";
    std::error_code ec;
    fs::remove_all(host.home, ec);
    fs::create_directories(host.home);
    host.w = std::atoi(argv[2]), host.h = std::atoi(argv[3]);
    host.scale = draftui::Scale(float(std::atof(argv[4])));
    auto canvas = draftui::Canvas::create(host.w, host.h, host.scale);
    if (!canvas) return std::fprintf(stderr, "%s\n", canvas.error().message.c_str()), 1;
    host.canvas = std::move(canvas.value());
    const std::string root = QD_SOURCE_DIR;
    fd::Paths p;
    p.fonts = QD_APP_FONTS;
    p.menus = root + "/draftui/menus/menus.json";
    p.tokens = root + "/draftui/tokens/md_tokens.json";
    p.icons = root + "/draftui/icons";
    p.boards = root + "/draftui/boards";
    if (auto f = host.canvas->loadFonts(p.fonts); !f) return std::fprintf(stderr, "%s\n", f.error().message.c_str()), 1;
    fd::Editor editor(host, p);
    host.editor = &editor;
    std::string error;
    if (!editor.load(error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    {  // "light", or "light:Blue" for another accent than the design's
        const std::string look = argv[5];
        const auto colon = look.find(':');
        editor.setTheme(look.substr(0, colon));
        if (colon != std::string::npos) editor.setAccentForTests(look.substr(colon + 1));
    }
    std::ifstream in(argv[6]);
    std::stringstream steps;
    steps << in.rdbuf();
    host.paint();
    const std::string wrong = editor.runCheckScript(steps.str());
    if (!wrong.empty()) std::printf("STOPPED: %s\n", wrong.c_str());
    return wrong.empty() ? 0 : 1;
}

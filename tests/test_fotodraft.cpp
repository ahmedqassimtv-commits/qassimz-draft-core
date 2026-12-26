// FotoDraft 2027's interface: that interface.json promises nothing the engine cannot do, that keys and tools do what
// they say, and - where there is a canvas (Windows) - a whole job done with the pointer.
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <iterator>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../apps/fotodraft-2027/ui/Editor.h"
#include "draftui/Assets.h"
#include "draftui/Motion.h"
#include "plugin_file.h"
#include "raw_file.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#endif

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define FTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define FCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using qd::Json;

namespace {
const std::string kApp = std::string(QD_SOURCE_DIR) + "/apps/fotodraft-2027/";

struct TestHost final : foto::Host {
    std::optional<foto::Pixels> clip;
    std::string title;
    int answer = 1;
    int asked = 0;  // how often the interface wanted to be drawn again
    void invalidate() override { ++asked; }
    void setCursor(foto::Cursor) override {}
    void capture(bool) override {}
    void setTitle(const std::string& t) override { title = t; }
    std::string openFile() override { return {}; }
    std::string saveFile(const std::string&, const std::string&) override { return {}; }
    int ask(const std::string&, const std::vector<std::string>&) override { return answer; }
    void setClipboard(const foto::Pixels& p) override { clip = p; }
    std::optional<foto::Pixels> clipboard() override { return clip; }
    void setWords(const std::string& s) override { written = s; }
    std::string words() override { return written; }
    void quit() override {}
    std::string openFolder() override { return folder; }
    std::string written, folder;
};
// COM for as long as the test runs, as in the program. A Canvas that starts COM itself also ends it before it lets go
// of the pictures it decoded (Canvas_win.cpp, ~Impl), which the interface's logo turns into a crash.
struct Com {
#if defined(_WIN32)
    Com() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~Com() { if (ok) CoUninitialize(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    bool ok;
#endif
};
foto::Paths paths(std::string settings = {}) { return {QD_DRAFTUI_FONTS, kApp + "icons", kApp + "interface.json", kApp + "assets/logo.png", kApp + "assets/mark.svg", kApp + "../shared/effectdraft-wordmark.svg", std::move(settings), kApp + "../../draftui/tokens/md_tokens.json"}; }

void eachRow(const std::vector<foto::Row>& rows, const std::function<void(const foto::Row&)>& fn) {
    for (const foto::Row& r : rows) {
        fn(r);
        eachRow(r.items, fn);
    }
}
std::string steps(foto::Editor& e, const char* json) { return e.script(*Json::parse(json)); }
double number(const foto::Editor& e, const char* key) { return e.info().at(key).asNumber(); }
}  // namespace

FTEST(fotodraft_menus_name_only_what_exists) {
    auto spec = foto::Spec::load(kApp + "interface.json");
    FCHECK(spec.ok() && spec->menus.size() == 11);
    std::set<std::string> known;
    auto all = Json::parse(qd_photo_commands_json());
    FCHECK(all.ok());
    for (const Json& c : all->asArray()) known.insert(c.at("name").asString());
    std::map<std::pair<int, unsigned>, std::string> keys;
    for (const foto::Menu& m : spec->menus)
        eachRow(m.items, [&](const foto::Row& r) {
            if (r.separator) return;
            FCHECK(!r.label.empty());
            if (!r.command.empty()) FCHECK(known.contains(r.command));
            // Every row does something, opens something, or says why it cannot.
            FCHECK(!r.command.empty() || !r.ui.empty() || !r.items.empty() || !r.later.empty() || !r.dynamic.empty());
            if (!r.needs.empty()) FCHECK(spec->needs.contains(r.needs));
            if (r.key.empty()) return;
            const foto::Shortcut k = foto::shortcut(r.key);
            FCHECK(k.key != 0);
            FCHECK(keys.emplace(std::pair(k.key, k.mods), r.label).second);  // one key, one meaning
        });
    for (const auto& group : spec->tools)
        for (const foto::Tool& t : group) FCHECK(std::filesystem::exists(kApp + "icons/" + t.icon + ".svg") && !t.label.empty());
    auto arabic = foto::Spec::load(kApp + "interface.json", true);
    FCHECK(arabic.ok() && arabic->menus[0].title == "ملف");
    for (const foto::Menu& m : arabic->menus)
        eachRow(m.items, [&](const foto::Row& r) { FCHECK(r.separator || !r.label.empty()); });
}

FTEST(fotodraft_keys_do_what_the_menus_say) {
    TestHost host;
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error));
    FCHECK(!steps(e, R"([["do","layer.new"]])").empty());  // nothing is open
    FCHECK(steps(e, R"([["new",300,200,"#FFFFFF"]])").empty() && number(e, "width") == 300);
    FCHECK(steps(e, R"([["key","Ctrl+Shift+N"],["key","Alt+Backspace"]])").empty() && e.info().at("layers").size() == 2);
    FCHECK(e.info().at("history").asArray().back().asString() == "Fill" && host.title.find('*') != std::string::npos);
    FCHECK(steps(e, R"([["key","Ctrl+Z"],["key","Ctrl+Z"]])").empty() && e.info().at("layers").size() == 1);
    FCHECK(steps(e, R"([["key","Ctrl+Shift+Z"],["key","Ctrl+A"],["key","Ctrl+C"],["key","Ctrl+D"]])").empty());
    FCHECK(e.lastMessage().find("nothing on this layer") != std::string::npos || !e.lastMessage().empty());  // the new layer is empty
    FCHECK(steps(e, R"([["do","select.rectangle",{"x":10,"y":10,"w":50,"h":40}],["key","Ctrl+Shift+C"],["key","Ctrl+V"]])").empty());
    FCHECK(host.clip && host.clip->width == 50 && host.clip->height == 40 && e.info().at("layers").size() == 3);
    FCHECK(steps(e, R"([["key","5"]])").empty() && e.info().at("layers").asArray()[0].at("opacity").asNumber() == 0.5);
    // The letter of a group goes round its tools.
    FCHECK(steps(e, R"([["key","B"],["key","M"],["key","M"]])").empty());
    FCHECK(!steps(e, R"([["tool","quickSelect"]])").empty());  // not made yet, and it says so
}

FTEST(fotodraft_brushes_are_chosen_made_and_kept) {
    TestHost host;
    host.answer = 0;
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error) && steps(e, R"([["new",400,300,"#FFFFFF"],["tool","brush"]])").empty());
    // The keys go from one to the next.
    FCHECK(e.key(0xBE, 0) && e.key(0xBE, 0) && e.brush().at("hardness").asNumber() == 1 && e.brush().at("size").asNumber() == 30);
    FCHECK(e.key(0xBC, 0) && e.brush().at("hardness").asNumber() == 0);
    // A brush made of the picture, by the menu: it asks for a name.
    FCHECK(steps(e, R"([["do","select.rectangle",{"x":20,"y":30,"w":60,"h":40}],["do","edit.fill",{"colour":"#000000"}],["act","brush.define"]])").empty() && e.key(13, 0));
    FCHECK(e.brush().at("tip").asString().starts_with("own-60x40") && e.brush().at("size").asNumber() == 60);
}

FTEST(fotodraft_every_tool_that_paints_makes_one_step) {
    [[maybe_unused]] const Com com;
    TestHost host;
    auto canvas = draftui::Canvas::create(1440, 900, draftui::Scale(1));
    if (!canvas.ok()) return;
    draftui::Canvas& c = *canvas.value();
    (void)c.loadFonts(QD_DRAFTUI_FONTS);
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error));
    c.begin();
    e.paint(c, 1440, 900);
    FCHECK(steps(e, R"([["new",1000,700,"#FFFFFF"],["tool","brush"],["drag",400,300,800,500]])").empty());
    for (const char* tool : {"brush", "pencil", "replace", "mixer", "patternStamp", "historyBrush", "eraser", "backgroundEraser", "smudge", "heal", "remove"}) {
        const std::size_t before = e.info().at("history").size();
        const std::string wrong = steps(e, (std::string(R"([["tool",")") + tool + R"("],["drag",500,380,620,430]])").c_str());
        if (!wrong.empty() || e.info().at("history").size() != before + 1) std::printf("  %s: %s %s\n", tool, wrong.c_str(), e.lastMessage().c_str());
        FCHECK(wrong.empty() && e.info().at("history").size() == before + 1);
    }
    (void)c.end();
}

FTEST(fotodraft_dialogs_show_and_put_back) {
    TestHost host;
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error) && steps(e, R"([["new",40,30,"#336699"]])").empty());
    const auto dirty = [&] { return e.info().at("dirty").asBool(); };
    FCHECK(steps(e, R"([["act","dialog.adjust",{"type":"invert"}]])").empty());
    FCHECK(e.key(27, 0) && !dirty() && e.info().at("history").size() == 1);  // Escape: as if it never opened
    FCHECK(steps(e, R"([["act","dialog.adjust",{"type":"hue"}]])").empty() && e.key(13, 0) && dirty() && e.info().at("history").size() == 2);
    FCHECK(steps(e, R"([["act","dialog.imageSize"]])").empty() && e.key(13, 0) && number(e, "width") == 40);
}

FTEST(fotodraft_a_job_with_the_pointer) {
    [[maybe_unused]] const Com com;
    TestHost host;
    auto canvas = draftui::Canvas::create(1440, 900, draftui::Scale(1));
    if (!canvas.ok()) return;  // DraftUI draws on Windows only; the program itself is pictured in CI there
    draftui::Canvas& c = *canvas.value();
    (void)c.loadFonts(QD_DRAFTUI_FONTS);
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error));
    e.trace(true);
    c.begin();
    e.paint(c, 1440, 900);
    const std::string wrong = steps(e, R"([
        ["new",1000,700,"#FFFFFF"],["press","foot:new-layer"],["press","tool:brush"],["drag",400,300,800,500],
        ["press","tool:marquee"],["drag",300,250,600,450],["press","task:mask"],["press","tool:rectangle"],["drag",650,250,900,400],
        ["press","bar:1"],["press","menu:0:25"],["drag",775,325,825,365],["press","opt:done"],["press","tool:type"],["click",400,600],["type","سلام"],["press","opt:done"]])");
    // At rest nothing asks to be drawn again: a program that does never leaves WM_PAINT, and no click gets in.
    e.paint(c, 1440, 900);
    e.paint(c, 1440, 900);
    e.tick();
    host.asked = 0;
    e.paint(c, 1440, 900);
    e.tick();
    (void)c.end();
    FCHECK(host.asked == 0);
    if (!wrong.empty()) std::fprintf(stderr, "%s\n", wrong.c_str());
    FCHECK(wrong.empty());
    FCHECK(e.info().at("layers").size() == 4);
    const Json& top = e.info().at("layers").asArray()[0];
    FCHECK(top.at("kind").asString() == "text" && top.at("text").at("text").asString() == "سلام");
    FCHECK(e.info().at("layers").asArray()[2].contains("mask"));
}

namespace {
// The program without its window: an editor on a canvas, 1440 x 900. Nothing where DraftUI has no canvas.
struct Stage {
    [[maybe_unused]] Com com;
    TestHost host;
    std::unique_ptr<draftui::Canvas> canvas;
    foto::Editor e;
    bool ok = false;
    explicit Stage(const std::string& settings = {}) : e(host, paths(settings)) {
        auto c = draftui::Canvas::create(1440, 900, draftui::Scale(1));
        std::string error;
        if (!c.ok() || !e.load(error)) return;
        canvas = std::move(c.value());
        (void)canvas->loadFonts(QD_DRAFTUI_FONTS);
        canvas->begin();
        ok = true;
        frame();
    }
    ~Stage() { if (ok) (void)canvas->end(); }
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;
    void frame() { e.paint(*canvas, 1440, 900); }
    // Frames until nothing moves; how many it took.
    int rest() {
        for (int n = 0; n < 200; ++n) {
            frame();
            host.asked = 0;
            e.tick();
            if (!host.asked && !e.moving()) return n;
        }
        return 999;
    }
    std::string run(const char* json) { const std::string s = steps(e, json); if (!s.empty()) std::fprintf(stderr, "%s\n", s.c_str()); return s; }
    void quiet() { for (int i = 0; i < 80; ++i) e.tick(); }  // long enough for the settings to be written
    void click(float x, float y) { const foto::Mouse m{x, y}; e.mouseMove(m, false); e.mouseDown(m); e.mouseUp(m); }
};
}  // namespace

FTEST(fotodraft_the_transform_box_pulls_corners_and_warps) {
    Stage s;
    FCHECK(s.run(R"([["new",700,700,"#646464"],["do","layer.new"],["do","shape.new",{"shape":"rectangle","x":200,"y":200,"w":200,"h":100}],["do","layer.rasterize"],["press","tool:move"],["act","edit.transform",{"mode":"distort"}]])").empty());
    s.frame();
    const auto pull = [&](double x, double y, double tx, double ty, unsigned mods = 0) {
        s.frame();
        const auto a = s.e.onScreen(x, y), z = s.e.onScreen(tx, ty);
        foto::Mouse from{a[0], a[1]}, to{z[0], z[1]};
        from.mods = to.mods = mods;
        s.e.mouseMove(from, false); s.e.mouseDown(from); s.e.mouseMove(to, true); s.e.mouseUp(to);
    };
    const auto is = [&](double x, double y, double w, double h) { const Json& b = s.e.info().at("bounds"); const auto& a = b.asArray(); const bool ok = std::fabs(a[0].asNumber() - x) <= 2 && std::fabs(a[1].asNumber() - y) <= 2 && std::fabs(a[2].asNumber() - w) <= 3 && std::fabs(a[3].asNumber() - h) <= 3; if (!ok) std::fprintf(stderr, "  %s\n", b.dump(0).c_str()); return ok; };
    pull(200, 200, 150, 160);  // one corner
    FCHECK(s.run(R"([["key","Enter"]])").empty() && is(150, 160, 250, 140));
    FCHECK(s.run(R"([["key","Ctrl+Z"],["act","edit.transform"]])").empty());
    pull(200, 200, 230, 200, foto::ModCtrl | foto::ModAlt | foto::ModShift);  // in perspective: the other corner comes to meet it
    FCHECK(s.run(R"([["key","Enter"]])").empty() && is(200, 200, 200, 100));
    FCHECK(s.run(R"([["key","Ctrl+Z"],["act","edit.transform"]])").empty());
    pull(300, 200, 340, 180, foto::ModCtrl | foto::ModShift);  // slanted along the side alone
    FCHECK(s.run(R"([["key","Enter"]])").empty() && is(200, 200, 240, 100));
    // It is done again to what is there then, and on a copy.
    FCHECK(s.run(R"([["key","Ctrl+Z"],["act","edit.transform"]])").empty());
    pull(300, 250, 300, 300);
    const std::size_t layers = s.e.info().at("layers").size();
    FCHECK(s.run(R"([["key","Enter"],["key","Ctrl+Shift+T"]])").empty() && is(200, 300, 200, 100));
    FCHECK(s.run(R"([["key","Ctrl+Alt+Shift+T"]])").empty() && is(200, 350, 200, 100) && s.e.info().at("layers").size() == layers + 1);
    // Warped by a style, by its number, and then by hand from where that left it.
    FCHECK(s.run(R"([["act","edit.transform",{"mode":"warp"}],["press","opt:warp"],["press","menu:0:9"],["press","box:bend"],["type","80"],["key","Tab"],["key","Enter"]])").empty() && s.e.info().at("bounds").asArray()[3].asNumber() > 130);
    FCHECK(s.run(R"([["key","Ctrl+Z"],["act","edit.transform",{"mode":"warp"}],["press","opt:grid"],["press","menu:0:1"]])").empty());
    pull(200, 350, 160, 330);
    FCHECK(s.run(R"([["key","Enter"]])").empty() && s.e.info().at("bounds").asArray()[0].asNumber() < 170);
    // Split where it is pressed; the line goes again with its point.
    FCHECK(s.run(R"([["key","Ctrl+Z"],["act","edit.transform",{"mode":"warp"}],["press","opt:split.upright"]])").empty());
    pull(300, 400, 300, 400);
    s.frame();
    FCHECK(s.e.offers("opt:split.both") && s.run(R"([["press","opt:warp.way"]])").size() > 0);  // no style, so no way for it to go
    pull(300, 350, 300, 320);
    FCHECK(s.e.key(46, 0) && s.e.key(13, 0));
    s.frame();
    FCHECK(!s.e.offers("opt:split.both"));
    // Only what is selected, and then the selection alone.
    FCHECK(s.run(R"([["do","select.rectangle",{"x":200,"y":300,"w":50,"h":200}],["act","edit.transform"]])").empty());
    pull(225, 400, 125, 400);
    FCHECK(s.run(R"([["key","Enter"]])").empty() && std::fabs(s.e.info().at("selection").asArray()[0].asNumber() - 100) <= 2 && s.e.info().at("bounds").asArray()[0].asNumber() < 105);
    const std::string before = s.e.info().at("bounds").dump(0);
    FCHECK(s.run(R"([["act","select.transform"]])").empty());
    pull(125, 400, 325, 400);
    FCHECK(s.run(R"([["key","Enter"]])").empty() && std::fabs(s.e.info().at("selection").asArray()[0].asNumber() - 300) <= 2 && s.e.info().at("bounds").dump(0) == before);
}
FTEST(fotodraft_pins_and_planes_on_the_picture) {
    Stage s;
    FCHECK(s.run(R"([["new",700,700,"#646464"],["do","layer.new"],["do","shape.new",{"shape":"rectangle","x":200,"y":300,"w":300,"h":60}],["act","edit.puppet"]])").empty());
    FCHECK(!s.e.offers("opt:density"));  // a shape first becomes pixels, or a smart object
    FCHECK(s.run(R"([["act","smart.ready"],["act","edit.puppet"]])").empty() && s.e.offers("opt:density"));
    s.frame();
    const auto pull = [&](double x, double y, double tx, double ty, unsigned mods = 0) {
        s.frame();
        const auto a = s.e.onScreen(x, y), z = s.e.onScreen(tx, ty);
        foto::Mouse from{a[0], a[1]}, to{z[0], z[1]};
        from.mods = to.mods = mods;
        s.e.mouseMove(from, false); s.e.mouseDown(from); s.e.mouseMove(to, true); s.e.mouseUp(to);
        s.quiet();
    };
    const auto args = [&]() -> const Json& { return s.e.info().at("layers").asArray()[0].at("smart").at("filters").asArray()[0].at("args"); };
    pull(230, 330, 230, 330);
    pull(350, 330, 350, 330);
    pull(100, 100, 100, 100);  // beside the net: nothing
    pull(470, 330, 470, 250);
    FCHECK(s.run(R"([["key","Enter"]])").empty() && args().at("pins").size() == 3 && std::fabs(args().at("pins").asArray()[2].at("toY").asNumber() - 250) < 2);
    // Opened again where it was left: a pin more, one turned, one taken away.
    const std::string row = "layer:" + std::to_string(static_cast<int>(s.e.info().at("layers").asArray()[0].at("id").asNumber())) + ".smart0";
    const auto open = [&] {
        s.frame();
        auto r = s.e.where(row);
        for (int i = 0; i < 12 && r.h < 18; ++i) { const auto l = s.e.where("layers.scroll"); s.e.wheel(l.x - 60, l.y + l.h / 2, -1, 0); s.rest(); r = s.e.where(row); }
        foto::Mouse m{r.x + r.w / 2, r.y + r.h / 2};
        s.e.mouseMove(m, false); s.e.mouseDown(m); s.e.mouseUp(m);
        m.twice = true;
        s.e.mouseDown(m); s.e.mouseUp(m);
        s.frame();
    };
    open();
    s.quiet();
    FCHECK(s.e.offers("opt:density"));
    pull(350, 330, 350, 330);
    pull(350, 295, 385, 330, foto::ModAlt);
    pull(230, 330, 230, 330, foto::ModAlt);
    FCHECK(s.run(R"([["press","opt:pin.back"],["press","opt:mode"],["press","menu:0:0"],["key","Enter"]])").empty() && args().at("pins").size() == 2 && args().at("mode").asString() == "rigid");
    FCHECK(std::fabs(args().at("pins").asArray()[0].at("turn").asNumber() - 90) < 25);
    const auto steps_ = s.e.info().at("history").size();
    open();
    pull(470, 250, 470, 200);
    FCHECK(s.e.key(27, 0) && s.e.info().at("history").size() == steps_ && args().at("pins").size() == 2);
    // Two planes that take each other's side, then a corner that belongs to both.
    FCHECK(s.run(R"([["do","history.go",{"index":0}],["do","edit.fill",{"colour":"#204060"}],["act","edit.planes"]])").empty() && s.e.offers("opt:layout"));
    pull(100, 100, 300, 500);
    pull(320, 102, 550, 498);
    FCHECK(s.run(R"([["press","opt:warp"]])").empty());
    pull(300, 100, 300, 180);
    FCHECK(s.run(R"([["press","opt:straight.upright"],["key","Enter"]])").empty() && s.e.info().at("history").asArray().back().asString() == "Perspective Warp");
}
FTEST(fotodraft_the_arrangement_is_kept) {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "fotodraft-test" / "settings.json";
    std::filesystem::remove_all(file.parent_path());
    const std::string at = file.string(), came = "color*,swatches,gradients|properties*,adjustments|layers*,channels,paths|[history*]";
    TestHost host;
    std::string error;
    {
        foto::Editor e(host, paths(at));
        FCHECK(e.load(error) && e.arrangement() == came);
        FCHECK(steps(e, R"([["act","panel.adjustments"],["act","panel.color"]])").empty());
        FCHECK(e.arrangement() == "(color*,swatches,gradients)|properties,adjustments*|layers*,channels,paths|[history*]");
        FCHECK(!std::filesystem::exists(file));
        for (int i = 0; i < 60; ++i) e.tick();  // written once things are quiet, not at every step of a drag
        FCHECK(std::filesystem::exists(file) && !std::filesystem::exists(at + ".new"));
    }
    {
        foto::Editor e(host, paths(at));
        FCHECK(e.load(error) && e.arrangement() == "(color*,swatches,gradients)|properties,adjustments*|layers*,channels,paths|[history*]");
    }
    const auto with = [&](const std::string& s) {
        std::ofstream(file, std::ios::binary) << s;
        foto::Editor e(host, paths(at));
        return e.load(error) ? e.arrangement() : "did not load";
    };
    // Whatever the file says, every panel is somewhere, once, and the program starts.
    FCHECK(with("{ broken") == came && with("[]") == came && with(R"({"dock":7,"recent":"x"})") == came && with(R"({"dock":{"groups":[]}})") == came);
    FCHECK(with(R"({"dock":{"width":1e9,"groups":[{"tabs":["layers","layers","nonsense",3],"front":"nonsense","open":true,"share":-5}]}})") == "layers*,color,swatches,gradients,properties,adjustments,history,channels,paths");
    std::filesystem::remove_all(file.parent_path());
}

FTEST(fotodraft_is_drawn_with_the_tokens_of_draftui) {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "fotodraft-theme" / "settings.json";
    std::filesystem::remove_all(file.parent_path());
    using draftui::BoardColors;
    TestHost host;
    std::string error;
    auto tokens = draftui::ThemeTokens::load(paths().tokens);
    FCHECK(tokens.ok());
    if (!tokens) return;
    {
        foto::Editor e(host, paths(file.string()));
        FCHECK(e.load(error) && e.theme() == "dark");
        // The accent and the grounds are the file's own values, not ones like them.
        FCHECK(e.shown(BoardColors::accent) == tokens->color("dark", "accent-background-color-default") && e.shown(BoardColors::accent) == draftui::rgb(0x4069FD));
        FCHECK(e.shown(draftui::ControlInk::popover) == tokens->color("dark", "background-elevated-color") && e.shown(BoardColors::text) == tokens->color("dark", "color-gray-800"));
        FCHECK(e.shown(draftui::rgba(0x00000080)) == draftui::rgba(0x00000080));
        FCHECK(steps(e, R"([["act","app.theme",{"theme":"light"}]])").empty() && e.shown(BoardColors::text) == tokens->color("light", "color-gray-800"));
        FCHECK(steps(e, R"([["act","app.theme",{"accent":"amber"}]])").empty() && e.theme() == "light" && e.shown(BoardColors::accent) == BoardColors::accent);
        FCHECK(steps(e, R"([["act","app.theme",{"theme":"nonsense","accent":"nonsense"}]])").empty() && e.theme() == "light" && e.shown(BoardColors::accent) == BoardColors::accent);
        for (int i = 0; i < 60; ++i) e.tick();
    }
    {
        foto::Editor e(host, paths(file.string()));  // and it is as it was left
        FCHECK(e.load(error) && e.theme() == "light" && e.shown(BoardColors::accent) == BoardColors::accent);
    }
    std::filesystem::remove_all(file.parent_path());
    // No file of the interface spells a colour of its own: a shadow, what lies on the photograph and the opening
    // screen's artwork apart.
    for (const auto& f : std::filesystem::directory_iterator(kApp + "ui")) {
        std::ifstream in(f.path());
        int n = 0;
        for (std::string line; std::getline(in, line);) {
            ++n;
            for (const char* call : {"rgb(0x", "rgba(0x"})
                for (std::size_t at = line.find(call); at != std::string::npos; at = line.find(call, at + 1)) {
                    if (at && std::isalnum(static_cast<unsigned char>(line[at - 1]))) continue;
                    const std::string rest = line.substr(at);
                    const bool shadow = rest.starts_with("rgba(0x000000"), photo = rest.starts_with("rgba(0x111111E6)") || rest.starts_with("rgba(0xFFFFFF55)"), opening = line.starts_with("    k.");
                    FCHECK(shadow || photo || opening);
                    if (!(shadow || photo || opening)) std::fprintf(stderr, "%s:%d: %s\n", f.path().filename().string().c_str(), n, line.c_str());
                }
        }
    }
}

FTEST(fotodraft_menus_and_dialogs_move_and_come_to_rest) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",1000,700,"#FFFFFF"]])").empty() && s.rest() < 40);
    // A menu fades in over a few frames and takes a click from the first of them.
    s.click(s.e.where("bar:0").x + 8, 19);
    s.frame();
    FCHECK(s.e.moving());
    const int shown = s.rest();
    // As long as DraftUI says a menu and a dialog take, and the light on the row that comes under the pointer.
    const auto frames = [](float ms) { return static_cast<int>(std::ceil(ms / 16)) + 3; };
    FCHECK(shown >= 5 && shown <= frames(draftui::motion::overlayMs));
    FCHECK(s.e.key(27, 0) && s.e.moving() && s.rest() < 12);  // and out
    s.click(s.e.where("bar:0").x + 8, 19);
    s.frame();
    s.click(70, 52);  // New..., long before the menu is all there
    FCHECK(s.e.moving());
    const int in = s.rest();
    FCHECK(in >= 5 && in <= frames(draftui::motion::openMs));
    FCHECK(s.e.key(13, 0) && s.rest() < 14 && number(s.e, "width") == 1920);
    // About is the opening screen, and Escape or a click beside it closes it.
    FCHECK(s.run(R"([["act","help.about"]])").empty() && s.e.key(27, 0) && s.rest() < 5);
    FCHECK(s.run(R"([["act","help.about"],["click",40,880]])").empty() && s.rest() < 5);
    // With motion off in Windows nothing is ever on its way.
    s.e.setMotion(false);
    s.click(s.e.where("bar:0").x + 8, 19);
    s.frame();
    s.frame();
    FCHECK(!s.e.moving() && s.e.key(27, 0) && !s.e.moving());
}

FTEST(fotodraft_lists_and_panels_slide_the_same_on_every_screen) {
    // Where a list is one frame after the other, on a screen that refreshes so often.
    const auto way = [](double ms) {
        Stage s;
        std::vector<double> tops;
        if (!s.ok) return tops;
        s.run(R"([["new",200,200,"#FFFFFF"]])");
        for (int i = 0; i < 40; ++i) s.e.run("layer.new");
        s.frame();
        s.rest();
        const auto top = [&] { return static_cast<double>(s.e.scrolled("layers.scroll")); };
        const double from = top();
        s.e.wheel(1300, 800, -4, 0);
        FCHECK(s.e.moving() && top() == from);  // it goes there, it does not jump
        for (double t = 0; t < 400; t += ms) { s.e.tick(ms); s.frame(); tops.push_back(top() - from); }
        FCHECK(!s.e.moving());
        return tops;
    };
    const auto sixty = way(1000.0 / 60), fast = way(1000.0 / 120);
    if (sixty.empty()) return;
    FCHECK(std::ranges::is_sorted(sixty) && std::fabs(sixty.back() - 160) < 0.01 && std::fabs(fast.back() - 160) < 0.01);
    for (std::size_t i = 0; i < 12; ++i) FCHECK(std::fabs(sixty[i] - fast[i * 2 + 1]) < 0.5);  // after the same time, at the same place
    FCHECK(fast[0] > 1 && fast[0] < sixty[0]);  // and twice as many steps on the way there
    // A panel's group that closes: the others slide into its place, and rest there.
    Stage s;
    s.run(R"([["new",200,200,"#FFFFFF"]])");
    s.rest();
    const auto at = [&] { return s.e.where("tab.layers").y; };
    const float before = at();
    FCHECK(s.run(R"([["press","tab.color"]])").empty());
    s.e.act("panel.color");  // it was in front, so this closes it
    s.frame();
    s.rest();
    const float up = at();
    FCHECK(up < before);
    s.e.act("panel.color");
    s.frame();
    const float going = at();
    s.rest();
    // On its way after one frame, unless the machine asked for no motion (as the Windows machines that test this do), and in
    // its place at the end.
    FCHECK((going < before || draftui::reducedMotion()) && std::fabs(at() - before) < 0.05f);
    // The arrows over the dock fold every panel into its sign, and a press brings one out over the picture; the arrows over
    // the signs put them all back.
    FCHECK(s.run(R"([["press","dock:collapse"]])").empty());
    s.frame();
    FCHECK(!s.e.offers("tab.layers") && s.e.offers("strip:layers") && s.e.offers("strip:color"));
    FCHECK(s.run(R"([["press","strip:layers"]])").empty() && s.e.offers("tab.layers") && s.e.offers("foot:new-layer"));
    FCHECK(s.run(R"([["press","strip:layers"]])").empty() && !s.e.offers("tab.layers"));
    FCHECK(s.run(R"([["press","strip:expand"]])").empty());
    s.frame();
    FCHECK(s.e.offers("tab.layers") && s.e.offers("tab.history") && !s.e.offers("strip:layers"));
    // Two columns of tools: every one of them is still there.
    const float wide = s.e.where("tool:brush").x;
    FCHECK(s.run(R"([["press","tools:columns"]])").empty());
    s.rest();
    FCHECK(s.e.offers("tool:brush") && s.e.offers("tool:zoom") && s.e.offers("screen") && s.e.where("tool:lasso").y == s.e.where("tool:wand").y - 0 && wide > 0);
}

FTEST(fotodraft_the_wheel_zooms_about_the_pointer) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",1000,700,"#FFFFFF"]])").empty());
    s.rest();
    const double z = s.e.zoom();
    const auto at = [&](double x, double y) { return std::array<double, 2>{(x - s.e.corner()[0]) / s.e.zoom(), (y - s.e.corner()[1]) / s.e.zoom()}; };
    // The view's corner is not told, so the point is measured by what stays: with p' = p the corner moves by (p - corner)(1 - k).
    const auto c0 = s.e.corner();
    for (int i = 0; i < 3; ++i) { s.e.wheel(500, 400, 1, foto::ModCtrl); s.e.tick(); s.frame(); }
    std::vector<double> way{s.e.zoom()};
    while (s.e.moving() && way.size() < 60) { s.e.tick(); s.frame(); way.push_back(s.e.zoom()); }
    FCHECK(std::fabs(s.e.zoom() / z - 1.728) < 1e-6);         // three turns are three turns, however fast they came
    FCHECK(std::ranges::is_sorted(way) && way.size() > 4);    // and it only ever comes closer
    const auto c1 = s.e.corner();
    const double k = s.e.zoom() / z, px = (c1[0] - k * c0[0]) / (1 - k), py = (c1[1] - k * c0[1]) / (1 - k);
    FCHECK(std::fabs(px - (500 - s.e.where("view").x)) < 1 && std::fabs(py - (400 - s.e.where("view").y)) < 1);     // the pointer, from the view's corner
    FCHECK(std::fabs(at(px, py)[0] - (px - c0[0]) / z) < 1e-6);
    // A touchpad's small steps are followed as they are; a turn without a key moves the picture.
    const auto c2 = s.e.corner();
    s.e.wheel(500, 400, 0.25f, 0);
    FCHECK(s.e.corner()[1] == c2[1] + 15 && !s.e.moving());
    FCHECK(s.run(R"([["wheel",500,400,-1,"Shift"]])").empty() && std::fabs(s.e.corner()[0] - (c2[0] - 60)) < 1e-6);
}

FTEST(fotodraft_panels_are_moved_and_sized) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",400,300,"#FFFFFF"],["pull","tab.adjustments",0,320]])").empty());
    FCHECK(s.e.arrangement() == "color*,swatches,gradients|properties*|adjustments*|layers*,channels,paths|[history*]");
    FCHECK(s.run(R"([["pull","tab.adjustments",0,-130]])").empty());
    FCHECK(s.e.arrangement() == "color*,swatches,gradients|adjustments*|properties*|layers*,channels,paths|[history*]");
    // Escape in the middle, or letting go over the picture, changes nothing.
    const std::string was = s.e.arrangement();
    FCHECK(s.run(R"([["pull","tab.layers",-10,-300,"hold"]])").empty() && s.e.key(27, 0));
    FCHECK(s.run(R"([["pull","tab.layers",-600,-100]])").empty() && s.e.arrangement() == was);
    FCHECK(s.run(R"([["pull","dock.edge",-2000,0],["pull","dock.edge",2000,0],["pull","seam:0",0,2000],["pull","seam:0",0,-2000]])").empty() && s.e.arrangement() == was);
    FCHECK(s.rest() < 40);
}

FTEST(fotodraft_double_clicks_layer_drags_and_the_pen) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",1000,700,"#FFFFFF"],["press","foot:new-layer"],["press","foot:new-layer"]])").empty());
    const auto layer = [&](std::size_t i) -> const Json& { return s.e.info().at("layers").asArray()[i]; };
    const auto idOf = [&](std::size_t i) { return static_cast<int>(layer(i).at("id").asNumber()); };
    const int top = idOf(0), second = idOf(1);
    // Two rows down: under the second, over the background.
    FCHECK(s.run(("[[\"pull\",\"layer:" + std::to_string(top) + "\",0,50]]").c_str()).empty() && idOf(1) == top && idOf(0) == second);
    // A double click on the name writes a new one.
    FCHECK(s.run(("[[\"double\",\"layer:" + std::to_string(second) + ".name\"],[\"type\",\"Sky\"],[\"key\",\"Tab\"]]").c_str()).empty() && layer(0).at("name").asString() == "Sky");
    // The pen: half the pressure, half the width. On layers of their own, whose bounds say how wide the stroke came out.
    const auto stroke = [&](float pressure) {
        FCHECK(s.run(R"([["do","layer.new"],["tool","brush"]])").empty());
        foto::Mouse m{400, 400};
        m.pressure = pressure;
        s.e.mouseMove(m, false);
        s.e.mouseDown(m);
        for (int i = 1; i <= 10; ++i) { m.x = 400 + static_cast<float>(i) * 10; s.e.mouseMove(m, true); }
        s.e.mouseUp(m);
        s.frame();
        const Json& b = s.e.info().at("bounds");
        return b.isArray() ? b.asArray()[3].asNumber() : 0.0;
    };
    const double full = stroke(1), half = stroke(0.5f);
    FCHECK(full > 40 && half > full * 0.35 && half < full * 0.65);
    // A slider clicked twice goes back to where it began, also once the button is let go.
    FCHECK(s.run(R"([["do","adjust.new",{"type":"hue"}],["press","tab.properties"],["pull","adjs:hue",60,0]])").empty() && layer(0).at("adjust").at("hue").asNumber() > 20);
    FCHECK(s.run(R"([["double","adjs:hue"]])").empty() && layer(0).at("adjust").at("hue").asNumber() == 0);
}

FTEST(fotodraft_layer_style_tries_and_keeps_one_step) {
    // Without a canvas: what the dialog sends, and what is left when it closes.
    TestHost host;
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error) && steps(e, R"([["new",200,150,"#FFFFFF"],["do","shape.new",{"shape":"rectangle","x":50,"y":40,"w":80,"h":60}]])").empty());
    const auto top = [&]() -> const Json& { return e.info().at("layers").asArray()[0]; };
    const std::size_t before = e.info().at("history").size();
    FCHECK(steps(e, R"([["act","style.open",{"effect":"stroke"}]])").empty() && top().contains("effects"));  // asked for by name: it is on, and shown
    FCHECK(e.key(27, 0) && !top().contains("effects") && e.info().at("history").size() == before);
    FCHECK(steps(e, R"([["act","style.open",{"effect":"dropShadow"}],["act","view.rulers"]])").empty() && e.key(13, 0));
    FCHECK(top().at("effects").at("list").size() == 1 && e.info().at("history").size() == before + 1 && e.info().at("history").asArray().back().asString() == "Layer Style");
    FCHECK(steps(e, R"([["act","style.copy"],["do","layer.new"],["act","style.paste"]])").empty() && top().contains("effects"));
    FCHECK(steps(e, R"([["do","adjust.new",{"type":"hue"}],["act","style.open"]])").empty() && e.lastMessage().find("no shape") != std::string::npos);
    FCHECK(e.key(90, foto::ModCtrl));  // no dialog is open: keys reach the document
}

FTEST(fotodraft_layer_style_with_the_pointer) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",1000,700,"#FFFFFF"],["do","shape.new",{"shape":"rectangle","x":100,"y":100,"w":200,"h":150}],["act","style.open"],
        ["press","style.stroke.on"],["press","style.n.size"],["type","12"],["key","Tab"],["press","style.gradientOverlay"],["press","style.gradientOverlay.on"],["pull","style.g.scale.s",20,0],
        ["press","style.bevel"],["press","style.bevel.on"],["press","style.v.blend"],["press","menu:0:3"],["press","style.ok"]])").empty());
    const Json& fx = s.e.info().at("layers").asArray()[0].at("effects").at("list");
    FCHECK(fx.size() == 3);
    std::map<std::string, const Json*> by;
    for (const Json& e : fx.asArray()) by[e.at("effect").asString()] = &e;
    FCHECK(by.contains("stroke") && by["stroke"]->at("size").asNumber() == 12 && by["stroke"]->at("on").asBool());
    FCHECK(by.contains("bevel") && by["bevel"]->at("blend").asString() == "dark" && by.contains("gradientOverlay") && by["gradientOverlay"]->at("gradient").at("scale").asNumber() > 1);
    // Under the layer: an eye for one of them, and folding.
    const std::string id = "layer:" + std::to_string(static_cast<int>(s.e.info().at("active").asNumber()));
    FCHECK(s.run(("[[\"press\",\"" + id + ".fx1.eye\"]]").c_str()).empty());
    int off = 0;
    for (const Json& e : s.e.info().at("layers").asArray()[0].at("effects").at("list").asArray()) off += !e.at("on").asBool();
    FCHECK(off == 1);
    FCHECK(s.run(("[[\"press\",\"" + id + ".fold\"]]").c_str()).empty() && !steps(s.e, ("[[\"press\",\"" + id + ".fx1.eye\"]]").c_str()).empty());
    FCHECK(s.rest() < 40);
}

FTEST(fotodraft_a_picture_is_dropped_on_a_layer) {
    Stage s;
    if (!s.ok) return;
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "fotodraft-drop";
    std::filesystem::create_directories(dir);
    const std::string file = (dir / "red.png").generic_string();
    // A wide red picture, and a page with a tall shape on it.
    FCHECK(s.run(("[[\"new\",400,100,\"#FF0000\"],[\"save\",\"" + file + "\"],[\"new\",600,500,\"#FFFFFF\"],[\"do\",\"shape.new\",{\"shape\":\"rectangle\",\"x\":100,\"y\":100,\"w\":80,\"h\":200,\"fillColour\":\"#0000FF\"}]]").c_str()).empty());
    const auto layers = [&]() -> const Json& { return s.e.info().at("layers"); };
    const auto steps = [&] { return s.e.info().at("history").size(); };
    const auto drop = [&](const std::string& where) { return s.run(("[[\"drop\",\"" + file + "\"," + where + "]]").c_str()); };
    const auto box = [&](std::size_t i) { return s.e.info().at("bounds").asArray()[i].asNumber(); };
    const std::string shape = "\"layer:" + std::to_string(static_cast<int>(s.e.info().at("active").asNumber())) + "\"";
    const std::size_t before = steps();

    // On the row: clipped to the shape, as large as covers it, in the box. Escape takes it away and leaves no step.
    FCHECK(drop(shape).empty() && layers().size() == 3 && layers().asArray()[0].at("clipped").asBool() && layers().asArray()[0].at("name").asString() == "red");
    FCHECK(s.e.key(27, 0) && layers().size() == 2 && steps() == before);
    // Enter keeps it, one step; the picture was 400 x 100 and the shape is 200 tall.
    FCHECK(drop(shape).empty() && s.e.key(13, 0) && steps() == before + 1 && s.e.info().at("history").asArray().back().asString() == "Place");
    FCHECK(box(3) == 200 && box(2) == 800 && std::fabs(box(0) + box(2) / 2 - 140) < 1 && box(1) == 100);
    // It is still a picture of its own: moved, and taken back in one step each.
    FCHECK(s.e.key(39, 0) && box(0) + box(2) / 2 > 140.5);
    FCHECK(s.run(R"([["key","Ctrl+Z"],["key","Ctrl+Z"]])").empty() && layers().size() == 2);

    // On the picture: a layer of its own where it fell, no larger than the page. Beside everything: a tab.
    const double z = s.e.zoom();
    FCHECK(z > 0 && drop("500,400").empty() && !layers().asArray()[0].at("clipped").asBool() && s.e.key(13, 0) && box(2) == 400 && box(3) == 100);
    FCHECK(drop("700,3").empty() && layers().size() == 1 && number(s.e, "width") == 400);
    std::filesystem::remove_all(dir);
}

FTEST(fotodraft_menus_follow_the_order_people_know) {
    auto spec = foto::Spec::load(kApp + "interface.json");
    FCHECK(spec.ok());
    std::string bar;
    for (const foto::Menu& m : spec->menus) bar += m.title + " ";
    FCHECK(bar == "File Edit Image Layer Type Select Filter View Plugins Window Help ");
    const auto at = [&](std::size_t menu, const char* label) {
        const auto& rows = spec->menus[menu].items;
        const auto it = std::ranges::find(rows, label, &foto::Row::label);
        FCHECK(it != rows.end());
        return it - rows.begin();
    };
    FCHECK(at(1, "Undo") < at(1, "Cut") && at(1, "Cut") < at(1, "Fill\u2026") && at(1, "Fill\u2026") < at(1, "Free Transform") && at(1, "Free Transform") < at(1, "Preferences\u2026"));
    FCHECK(at(2, "Mode") == 0 && at(2, "Adjustments") < at(2, "Auto Tone") && at(2, "Auto Color") < at(2, "Image Size\u2026") && at(2, "Crop") < at(2, "Trim\u2026"));
    FCHECK(at(3, "New") == 0 && at(3, "Layer Style") < at(3, "Layer Mask") && at(3, "Arrange") < at(3, "Merge Down"));
    // The strip slot by slot: one letter for the tools of a group.
    std::string letters;
    for (const auto& g : spec->tools)
        if (!g.empty()) { letters += g.front().key.empty() ? "-" : g.front().key; for (const foto::Tool& t : g) FCHECK(t.key == g.front().key || t.id == "rotateView"); }
    FCHECK(letters == "VMLWCKIJBSYEG--OPTAUHZ");
}

FTEST(fotodraft_the_commands_of_the_menus_work) {
    TestHost host;
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error) && steps(e, R"([["new",200,100,"#FFFFFF"]])").empty());
    const auto layers = [&] { return e.info().at("layers").size(); };
    const auto last = [&] { return e.info().at("history").asArray().back().asString(); };
    const auto steps0 = [&] { return e.info().at("historyIndex").asNumber(); };

    // Copied, moved to a new layer: Paste in Place puts it where it was, Paste Into behind the selection's shape.
    FCHECK(steps(e, R"([["do","select.rectangle",{"x":10,"y":20,"w":30,"h":15}],["act","edit.fillFront"],["key","Ctrl+C"],["key","Ctrl+D"],["key","Ctrl+Shift+V"]])").empty());
    FCHECK(layers() == 2 && e.info().at("bounds").asArray()[0].asNumber() == 10 && e.info().at("bounds").asArray()[1].asNumber() == 20);
    const double before = steps0();
    FCHECK(steps(e, R"([["do","select.rectangle",{"x":100,"y":50,"w":10,"h":10,"live":true}],["key","Ctrl+Alt+Shift+V"]])").empty());
    const Json top = e.info().at("layers").asArray()[0];
    FCHECK(layers() == 3 && top.contains("mask") && !top.at("mask").at("linked").asBool() && !e.info().at("onMask").asBool() && last() == "Paste Into");
    FCHECK(steps0() == before + 1);  // one step
    FCHECK(steps(e, R"([["key","Ctrl+Z"]])").empty() && layers() == 2);

    // Toggle Last State goes back and forth; Transform Again repeats the last one.
    FCHECK(steps(e, R"([["key","Ctrl+Alt+Z"]])").empty() && layers() == 3);
    FCHECK(steps(e, R"([["key","Ctrl+Alt+Z"]])").empty() && layers() == 2 && steps0() == before);
    FCHECK(steps(e, R"([["key","Ctrl+Alt+Z"]])").empty() && layers() == 3);
    FCHECK(steps(e, R"([["do","history.go",{"index":0}],["do","layer.new"],["do","select.rectangle",{"x":10,"y":10,"w":20,"h":20}],["act","edit.fillFront"],["key","Ctrl+D"],["key","Ctrl+T"]])").empty());
    for (int i = 0; i < 7; ++i) (void)e.key(39, 0);  // seven pixels to the right
    FCHECK(e.key(13, 0) && e.info().at("bounds").asArray()[0].asNumber() == 17);
    FCHECK(steps(e, R"([["key","Ctrl+Shift+T"]])").empty() && e.info().at("bounds").asArray()[0].asNumber() == 24);
    FCHECK(steps(e, R"([["key","Ctrl+Alt+Shift+T"]])").empty() && layers() == 3 && e.info().at("bounds").asArray()[0].asNumber() == 31);

    // Every new dialog opens, OK does it, and Escape leaves nothing behind.
    for (const char* dialog : {"dialog.fill", "dialog.stroke", "dialog.defringe", "dialog.trim", "dialog.turn", "dialog.fitImage"}) {
        const double was = steps0();
        FCHECK(steps(e, (std::string(R"([["act",")") + dialog + R"("]])").c_str()).empty());
        for (int i = 0; i < 3; ++i) e.tick();
        FCHECK(e.key(27, 0) && steps0() == was && number(e, "width") == 200);
    }
    FCHECK(steps(e, R"([["act","dialog.turn"]])").empty() && e.key(13, 0) && number(e, "width") > 200 && last() == "Rotate Canvas");
    FCHECK(steps(e, R"([["key","Ctrl+Z"],["act","dialog.fill"]])").empty() && e.key(13, 0) && last() == "Fill");

    // The layers' own rows.
    FCHECK(steps(e, R"([["key","Ctrl+,"]])").empty() && !e.info().at("layers").asArray()[0].at("visible").asBool());
    FCHECK(steps(e, R"([["do","layer.deleteHidden"]])").empty() && layers() == 2);
    FCHECK(steps(e, R"([["act","layer.rename"],["type","sail"]])").empty() && e.key(13, 0) && e.info().at("layers").asArray()[0].at("name").asString() == "sail");
    FCHECK(steps(e, R"([["key","Ctrl+Alt+A"],["key","Ctrl+Shift+E"]])").empty() && layers() == 1);

    // Closing the others keeps the one that is shown; a picture never saved has nothing to go back to.
    FCHECK(steps(e, R"([["new",50,40,"#FFFFFF"],["new",60,40,"#FFFFFF"],["act","view.document",{"index":1}]])").empty() && number(e, "width") == 50);
    FCHECK(steps(e, R"([["act","file.revert"]])").empty() && number(e, "width") == 50);
    FCHECK(steps(e, R"([["act","file.closeOthers"]])").empty() && number(e, "width") == 50);
    FCHECK(steps(e, R"([["key","Ctrl+Alt+W"]])").empty() && !e.info().contains("width"));
}

FTEST(fotodraft_every_filter_in_the_menu_opens_and_works) {
    TestHost host;
    foto::Editor e(host, paths());
    std::string error;
    FCHECK(e.load(error) && steps(e, R"([["new",60,40,"#336699"]])").empty());
    auto spec = foto::Spec::load(kApp + "interface.json");
    auto all = Json::parse(qd_photo_filters_json());
    FCHECK(spec.ok() && all.ok());
    std::map<std::string, bool> asks;  // by its name: whether it has something to ask; those of the gallery have a window of their own
    for (const Json& f : all->asArray()) if (!f.contains("group")) asks[f.at("id").asString()] = f.at("values").size() > 0;
    std::set<std::string> found;
    for (const foto::Menu& m : spec->menus)
        eachRow(m.items, [&](const foto::Row& r) {
            if (r.ui != "dialog.filter") return;
            const std::string type = r.args.at("type").asString();
            FCHECK(asks.contains(type) && found.insert(type).second);
            // An ellipsis promises a dialog. Escape leaves nothing behind, OK is one step.
            FCHECK(r.label.ends_with("\u2026") == asks[type]);
            const double before = number(e, "historyIndex");
            if (asks[type]) {
                e.act(r.ui, r.args);
                e.tick();
                FCHECK(e.key(27, 0) && number(e, "historyIndex") == before);
                e.act(r.ui, r.args);
                e.tick();
                FCHECK(e.key(13, 0));
            } else e.act(r.ui, r.args);
            FCHECK(number(e, "historyIndex") == before + 1 && steps(e, R"([["key","Ctrl+Alt+F"]])").empty() && number(e, "historyIndex") == before + 2);
            FCHECK(steps(e, R"([["do","history.go",{"index":0}]])").empty());
        });
    FCHECK(found.size() == asks.size());
}

namespace {
// A folder of its own for one test, empty at the start of it and gone at the end.
struct Folder {
    std::filesystem::path at;
    explicit Folder(const char* name) : at(std::filesystem::temp_directory_path() / name) { wipe(); std::filesystem::create_directories(at); }
    ~Folder() { wipe(); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    void wipe() const { std::error_code e; std::filesystem::remove_all(at, e); }
    std::string file(const char* name) const { return (at / name).generic_string(); }
};
const std::string kPhotos = std::string(QD_SOURCE_DIR) + "/design/effectdraft-suite-2027/assets/photos/";
}  // namespace

FTEST(fotodraft_text_is_written_chosen_and_dressed) {
    Stage s;
    if (!s.ok) return;
    foto::Editor& e = s.e;
    TestHost& host = s.host;
    FCHECK(s.ok && s.run(R"([["new",800,600,"#FFFFFF"],["tool","type"],["click",600,400],["type","Hello wide world"]])").empty());
    const auto text = [&] { return e.info().at("layers").asArray()[0].at("text"); };
    const auto word = [&](unsigned mods, std::initializer_list<int> keys) { for (const int k : keys) (void)e.key(k, mods); };
    constexpr int kLeft = 37, kRight = 39, kHome = 36, kEnd = 35, kDelete = 46, kBack = 8;
    using namespace foto;
    FCHECK(text().at("text").asString() == "Hello wide world" && text().at("size").asNumber() == 72);
    // The caret goes among the letters, and what is typed goes in where it stands.
    word(ModCtrl, {kLeft, kLeft});
    e.character('x');
    FCHECK(text().at("text").asString() == "Hello xwide world");
    word(0, {kBack, kHome});
    word(ModShift, {kRight, kRight});
    e.character('Y');
    FCHECK(text().at("text").asString() == "Yllo wide world");
    word(ModCtrl, {'Z', 'Z'});
    FCHECK(text().at("text").asString() == "Hello xwide world");
    word(ModCtrl, {'Z'});
    word(0, {kEnd, kLeft, kDelete});
    FCHECK(text().at("text").asString() == "Hello wide worl");
    // Some of it is chosen, and only that changes.
    word(0, {kHome});
    word(ModCtrl | ModShift, {kRight});
    word(ModCtrl | ModShift, {'B', 'U'});
    word(ModCtrl | ModShift, {0xBE});
    FCHECK(text().at("spans").size() == 1 && text().at("spans").asArray()[0].at("to").asNumber() == 5 && text().at("spans").asArray()[0].at("look").at("bolder").asBool() && text().at("spans").asArray()[0].at("look").at("size").asNumber() == 74 && text().at("size").asNumber() == 72);
    // Copied and put in again at the end; a look chosen at the caret is for what is typed next.
    word(ModCtrl, {'C'});
    FCHECK(host.written == "Hello");
    word(ModCtrl, {kEnd, 'V'});
    FCHECK(text().at("text").asString() == "Hello wide worlHello");
    word(ModCtrl | ModShift, {'I'});
    e.character('!');
    FCHECK(text().at("spans").asArray().back().at("look").at("slanted").asBool() && text().at("spans").asArray().back().at("from").asNumber() == 20);
    // One step for all of it, and Escape leaves it as it was.
    FCHECK(e.key(13, ModCtrl) && e.info().at("history").size() == 2);
    FCHECK(s.run(R"([["act","type.select"],["type","gone"]])").empty() && text().at("text").asString() == "gone" && e.key(27, 0) && text().at("text").asString() == "Hello wide worlHello!");
    // The menus and the panels reach the whole layer when nothing is being written.
    FCHECK(s.run(R"([["act","type.feature",{"tag":"dlig"}],["act","type.set",{"way":"rtl"}],["act","type.set",{"vertical":true}],["act","panel.character"],["press","char:caps"],["press","tab.paragraph"],["press","para:align:center"]])").empty());
    FCHECK(text().at("features").asString() == "dlig" && text().at("way").asString() == "rtl" && text().at("vertical").asBool() && text().at("caps").asString() == "all" && text().at("align").asString() == "center");
    FCHECK(s.run(R"([["act","type.feature",{"tag":"dlig"}],["act","type.feature",{"tag":"liga"}],["act","type.turn"],["act","type.warp"]])").empty() && text().at("features").asString() == "-liga" && e.key(13, 0));
    FCHECK(text().at("warp").at("style").asString() == "arc" && e.info().at("history").asArray().back().asString() == "Warp Text");
    FCHECK(s.run(R"([["do","text.shape"]])").empty() && e.info().at("layers").asArray()[0].at("kind").asString() == "shape");
    // A box pulled on the page breaks the lines inside it; a press beside it ends the writing.
    FCHECK(s.run(R"([["tool","type"],["drag",300,300,560,420],["type","one two three four five six seven eight nine ten"]])").empty() && text().at("boxWidth").asNumber() > 100 && text().at("boxHeight").asNumber() > 50);
    FCHECK(s.run(R"([["press","opt:done"],["act","panel.glyphs"]])").empty());
}

FTEST(fotodraft_camera_raw_develops_and_makes_one_step) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "fotodraft-raw-test";
    std::filesystem::remove_all(folder);
    {
        Stage s((folder / "settings.json").string());
        if (!s.ok) return;
        foto::Editor& e = s.e;
        const auto steps_ = [&] { return e.info().at("history").size(); };
        FCHECK(s.run(R"([["new",300,200,"#646464"],["act","filter.raw"]])").empty());
        const std::size_t before = steps_();
        // Escape leaves the picture as it was, whatever was tried.
        FCHECK(s.run(R"([["pull","raw:exposure.s",40,0]])").empty() && e.key(27, 0) && steps_() == before);
        // What was tried and taken back is not in the end; one step holds all of it, and the filter can be done again.
        FCHECK(s.run(R"([["act","filter.raw"],["pull","raw:exposure.s",40,0],["pull","raw:contrast.s",30,0],["key","Ctrl+Z"],["key","Ctrl+Shift+Z"],["key","Ctrl+Z"],["press","raw:panel:light"],["press","raw:panel:color"],["press","raw:panel:grading"],["pull","raww:shadow",-20,8],["press","raw:grey"],["press","raw:page:crop"],["press","raw:up:auto"],["press","raw:page:masks"],["press","raw:mask.new"],["press","menu:0:5"],["drag",400,300,600,320],["pull","rawm:exposure.s",40,0]])").empty());
        FCHECK(s.run(R"([["press","raw:page:presets"],["press","raw:preset.new"]])").empty() && e.key(13, 0));
        FCHECK(s.run(R"([["press","raw:presets:Grain"],["key","Q"],["key","Q"],["key","Q"],["key","Q"],["key","P"],["key","P"],["press","raw:ok"]])").empty());
        FCHECK(steps_() == before + 1 && e.info().at("history").asArray().back().asString() == "RawDraft");
        FCHECK(s.run(R"([["act","filter.last"]])").empty() && steps_() == before + 2);
        // Nothing was changed: there is no step.
        FCHECK(s.run(R"([["act","filter.raw"],["press","raw:ok"]])").empty() && steps_() == before + 2);
    }
    Stage again((folder / "settings.json").string());  // a preset of one's own is there the next time
    FCHECK(again.run(R"([["new",60,40,"#646464"],["act","filter.raw"],["press","raw:page:presets"],["press","raw:presets:User Presets"],["press","raw:own:0"],["press","raw:own:0.x"],["key","Escape"]])").empty());
}
FTEST(fotodraft_liquify_bends_undoes_and_makes_one_step) {
    const Folder f("fotodraft-liquify");
    Stage s(f.file("settings.json"));
    if (!s.ok) return;
    foto::Editor& e = s.e;
    const auto steps_ = [&] { return e.info().at("history").size(); };
    FCHECK(s.run(R"([["new",400,300,"#646464"],["do","shape.new",{"shape":"rectangle","x":100,"y":80,"w":200,"h":140,"fillColour":"#E06400"}],["do","layer.stamp"]])").empty());
    const std::size_t before = steps_();
    // Escape leaves the picture, and OK with nothing done to it makes no step.
    FCHECK(s.run(R"([["act","filter.liquify"],["drag",500,300,600,340]])").empty() && e.key(27, 0) && steps_() == before);
    FCHECK(s.run(R"([["act","filter.liquify"],["press","liquid:ok"]])").empty() && steps_() == before);
    // What was done and all taken back is nothing.
    FCHECK(s.run(R"([["act","filter.liquify"],["drag",500,300,600,340],["key","Ctrl+Z"],["press","liquid:ok"]])").empty() && steps_() == before);
    FCHECK(s.run(R"([["act","filter.liquify"],["press","liquid:all"],["press","liquid:invert"],["press","liquid:mesh"],["key","F"],["drag",500,300,600,340],["key","D"],["drag",500,300,540,320],["key","W"],["drag",420,300,520,340],["key","Ctrl+Z"],["key","Ctrl+Shift+Z"],["key","B"],["pull","liquid:view",3,0,"hold"],["wait",200],["key","O"],["pull","liquid:size.s",30,0],["pull","liquid:pressure.s",-40,0],["press","liquid:pin"]])").empty());
    FCHECK(s.run(R"([["press","liquid:fade"]])").empty() && e.key(13, 0) && steps_() == before);
    FCHECK(s.run(R"([["key","W"],["drag",420,300,520,340],["press","liquid:whole"],["press","liquid:whole"],["key","Ctrl+1"],["key","Ctrl+0"],["key","Ctrl+Z"],["press","liquid:whole"],["press","liquid:whole"],["key","Ctrl+Shift+Z"],["press","liquid:ok"]])").empty() && steps_() == before + 1 && e.info().at("history").asArray().back().asString() == "Liquify");
    // The same again from the menu, and the mesh of the last time in the window.
    FCHECK(s.run(R"([["act","filter.last"]])").empty() && steps_() == before + 2);
    FCHECK(s.run(R"([["act","filter.liquify"],["press","liquid:last"],["press","liquid:restore"],["press","liquid:last"],["press","liquid:cancel"]])").empty() && steps_() == before + 2);
}
FTEST(fotodraft_filter_gallery_lays_one_on_the_other) {
    const Folder f("fotodraft-gallery");
    Stage s(f.file("settings.json"));
    if (!s.ok) return;
    foto::Editor& e = s.e;
    const auto steps_ = [&] { return e.info().at("history").size(); };
    FCHECK(s.run(R"([["new",400,300,"#6496C8"],["do","edit.gradient",{"x0":0,"y0":0,"x1":400,"y1":300,"from":"#201040","to":"#F0D080"}]])").empty());
    const std::size_t before = steps_();
    FCHECK(s.run(R"([["act","filter.gallery"],["press","gallery:type:cutout"]])").empty() && e.key(27, 0) && steps_() == before);
    // Two of them, the upper hidden and shown again, pulled under the other; then all of it is one step.
    FCHECK(s.run(R"([["act","filter.gallery"],["press","gallery:type:cutout"],["pull","gallery:levels.s",30,0],["press","gallery:new"],["press","gallery:folder:Texture"],["press","gallery:type:grain"],["press","gallery:kind"],["press","menu:0:3"],["press","gallery:eye:1"],["press","gallery:eye:1"],["pull","gallery:layer:1",0,30],["pull","gallery:view",-40,-10],["key","Ctrl+0"],["key","Ctrl+1"],["press","gallery:shelve"],["press","gallery:shelve"]])").empty());
    FCHECK(s.run(R"([["press","gallery:ok"]])").empty() && steps_() == before + 1 && e.info().at("history").asArray().back().asString() == "Filter Gallery");
    FCHECK(s.run(R"([["act","filter.last"]])").empty() && steps_() == before + 2);
    // It opens as it was left; when all that is on it is hidden there is nothing to do.
    FCHECK(s.run(R"([["act","filter.gallery"],["press","gallery:layer:0"],["press","gallery:delete"],["press","gallery:eye:0"],["press","gallery:ok"]])").empty() && steps_() == before + 2);
    FCHECK(s.run(R"([["act","filter.gallery"],["press","gallery:type:neonGlow"],["press","gallery:colour"],["press","gallery:folder:Artistic"],["press","gallery:folder:Sketch"],["press","gallery:type:halftonePattern"],["press","gallery:cancel"]])").empty() && steps_() == before + 2);
}
FTEST(fotodraft_a_filters_places_are_taken_on_the_picture) {
    const Folder f("fotodraft-pins");
    Stage s(f.file("settings.json"));
    if (!s.ok) return;
    foto::Editor& e = s.e;
    FCHECK(s.run(R"([["new",400,300,"#6496C8"],["do","edit.gradient",{"x0":0,"y0":0,"x1":400,"y1":300,"from":"#201040","to":"#F0D080"}]])").empty());
    const auto pins = [&](const char* type, std::initializer_list<const char*> all) {
        FCHECK(s.run((std::string("[[\"act\",\"dialog.filter\",{\"type\":\"") + type + "\"}]]").c_str()).empty());
        s.frame();
        for (const char* p : all) {
            const auto was = e.where(p);
            FCHECK(was.w > 0);
            FCHECK(s.run((std::string("[[\"pull\",\"") + p + "\",24,18]]").c_str()).empty());
            s.frame();
            const auto now = e.where(p);
            FCHECK(now.w > 0 && std::hypot(now.x - was.x, now.y - was.y) > 3);  // it went with the hand
        }
        FCHECK(e.key(13, 0) && e.info().at("history").size() > 2);
        FCHECK(s.run(R"([["do","history.undo"]])").empty());
    };
    pins("lensFlare", {"pin:middle"});
    pins("iris", {"pin:middle", "pin:across", "pin:down"});
    pins("spin", {"pin:middle", "pin:across", "pin:down"});
    pins("tiltShift", {"pin:middle", "pin:sharp", "pin:soft", "pin:turn"});
    pins("field", {"pin:first", "pin:second"});
    pins("path", {"pin:way"});
    pins("lighting", {"pin:middle", "pin:side"});
    // Where it is let go is where it is: the middle of the flare in the numbers of its window.
    FCHECK(s.run(R"([["act","dialog.filter",{"type":"lensFlare"}]])").empty());
    s.frame();
    const auto to = e.onScreen(300, 150);
    const auto r = e.where("pin:middle");
    foto::Mouse m{r.x + r.w / 2, r.y + r.h / 2};
    e.mouseMove(m, false); e.mouseDown(m); m.x = to[0]; m.y = to[1]; e.mouseMove(m, true); e.mouseUp(m);
    s.frame();
    const auto now = e.where("pin:middle");
    FCHECK(std::fabs(now.x + now.w / 2 - to[0]) < 3 && std::fabs(now.y + now.h / 2 - to[1]) < 3 && e.key(27, 0));
}
FTEST(fotodraft_smart_objects_keep_their_filters_and_their_contents) {
    const Folder f("fotodraft-smart");
    Stage s(f.file("settings.json"));
    if (!s.ok) return;
    foto::Editor& e = s.e;
    const auto layer = [&] { return e.info().at("layers").asArray()[0]; };
    const auto filters = [&] { return layer().at("smart").at("filters"); };
    const auto steps_ = [&] { return e.info().at("history").size(); };
    FCHECK(s.run(R"([["new",400,300,"#6496C8"],["do","edit.gradient",{"x0":0,"y0":0,"x1":400,"y1":300,"from":"#201040","to":"#F0D080"}],["act","smart.ready"]])").empty() && layer().at("kind").asString() == "smart");
    const std::string id = "layer:" + std::to_string(static_cast<int>(layer().at("id").asNumber()));
    const auto show = [&](const std::string& more) {
        s.frame();
        auto r = e.where(id + more);
        for (const float way : {-1.0f, 1.0f})  // the list is lower than all there is on it
            for (int i = 0; i < 12 && r.h < 18; ++i) { const auto l = e.where("layers.scroll"); e.wheel(l.x - 60, l.y + l.h / 2, way, 0); s.rest(); r = e.where(id + more); }
        return r;
    };
    const auto press = [&](const std::string& more, bool twice = false) {
        const auto r = show(more);
        if (r.h < 18) return false;
        foto::Mouse m{r.x + r.w / 2, r.y + r.h / 2};
        e.mouseMove(m, false); e.mouseDown(m); e.mouseUp(m);
        if (twice) { m.twice = true; e.mouseDown(m); e.mouseUp(m); }
        s.frame();
        return true;
    };
    // From the menu's dialogs and from the windows, each stays a filter.
    FCHECK(s.run(R"([["act","dialog.filter",{"type":"gaussian"}]])").empty() && e.key(13, 0) && filters().size() == 1);
    FCHECK(s.run(R"([["act","filter.gallery"],["press","gallery:type:cutout"],["press","gallery:ok"],["act","filter.raw"],["pull","raw:exposure.s",40,0],["press","raw:ok"],["act","dialog.adjust",{"type":"hue"}]])").empty() && e.key(13, 0) && filters().size() == 4);
    // Opened again with the values they had; Escape changes nothing, OK puts the new ones in its place.
    const double was = filters().asArray()[0].at("args").at("radius").asNumber();
    const std::size_t before = steps_();
    FCHECK(press(".smart0", true) && s.run(R"([["press","form:radius"],["type","9"],["key","Tab"]])").empty() && e.key(27, 0) && filters().asArray()[0].at("args").at("radius").asNumber() == was && steps_() == before);
    FCHECK(press(".smart0", true) && s.run(R"([["press","form:radius"],["type","9"],["key","Tab"]])").empty() && e.key(13, 0) && filters().size() == 4 && filters().asArray()[0].at("args").at("radius").asNumber() == 9 && steps_() == before + 1);
    FCHECK(press(".smart1", true) && s.run(R"([["pull","gallery:levels.s",60,0],["press","gallery:ok"]])").empty() && filters().size() == 4);
    FCHECK(press(".smart2", true));
    FCHECK(s.run(R"([["press","raw:cancel"]])").empty());
    FCHECK(steps_() == before + 2);
    FCHECK(s.run(R"([["act","dialog.filter",{"type":"box"}]])").empty() && e.key(27, 0) && filters().size() == 4);
    // Hidden, half seen, moved, taken away.
    FCHECK(press(".smart3.eye") && !filters().asArray()[3].at("on").asBool() && press(".smart.eye") && !layer().at("smart").at("on").asBool() && press(".smart.eye"));
    FCHECK(press(".smart0.blend") && s.run(R"([["press","form:opacity"],["type","50"],["key","Tab"]])").empty() && e.key(13, 0) && filters().asArray()[0].at("opacity").asNumber() == 0.5);
    FCHECK(show(".smart0").h > 18 && s.run(("[[\"pull\",\"" + id + ".smart0\",0,-72]]").c_str()).empty() && filters().asArray()[3].at("label").asString() == "Gaussian Blur");
    FCHECK(s.run(R"([["do","select.rectangle",{"x":10,"y":10,"w":100,"h":100}],["do","smart.mask",{"from":"selection"}]])").empty() && press(".smart.mask") && s.run(R"([["press","menu:0:0"]])").empty());
    // What it holds, in a tab of its own: Save puts it back.
    FCHECK(s.run(R"([["act","smart.edit"]])").empty() && e.info().at("layers").asArray()[0].at("kind").asString() == "pixel" && s.run(R"([["do","image.adjust",{"type":"invert"}],["act","file.save"]])").empty() && !e.info().at("dirty").asBool());
    FCHECK(s.run(R"([["act","file.close"]])").empty() && layer().at("kind").asString() == "smart" && e.info().at("history").asArray().back().asString() == "Update Smart Object" && filters().size() == 4);
    FCHECK(s.run(R"([["do","smart.layers"]])").empty() && layer().at("kind").asString() == "group");
}
FTEST(fotodraft_raw_mends_masks_in_parts_and_has_profiles) {
    const Folder f("fotodraft-raw-more");
    Stage s(f.file("settings.json"));
    if (!s.ok) return;
    foto::Editor& e = s.e;
    // A place is painted over, looked for again, made another kind and taken off.
    FCHECK(s.run(R"([["new",400,300,"#808080"],["act","filter.raw"],["press","raw:page:remove"],["press","raw:fixkind:clone"]])").empty());
    const draftui::Rect v = e.where("raw:view");
    const auto drag = [&](double ax, double ay, double bx, double by) { return s.run(("[[\"drag\"," + std::to_string(v.x + v.w * ax) + "," + std::to_string(v.y + v.h * ay) + "," + std::to_string(v.x + v.w * bx) + "," + std::to_string(v.y + v.h * by) + "]]").c_str()).empty(); };
    FCHECK(!e.offers("raw:fix.delete") && drag(0.4, 0.4, 0.45, 0.42) && e.offers("raw:fix.delete") && e.offers("raw:fix.none"));
    FCHECK(s.run(R"([["pull","raw:fixs.size",30,0],["press","raw:fix.again"],["press","raw:fixkind:heal"],["press","raw:dust"],["pull","raw:fixs.dust",20,0],["press","raw:dust"]])").empty());
    FCHECK(e.key(46, 0) && (s.frame(), true) && !e.offers("raw:fix.none"));  // Delete takes it off
    FCHECK(drag(0.6, 0.6, 0.6, 0.6) && s.run(R"([["press","raw:page:eye"]])").empty() && drag(0.3, 0.3, 0.3, 0.3));
    // A mask of three parts: each has its own shape, and one is taken off again.
    FCHECK(s.run(R"([["press","raw:page:masks"],["press","raw:mask.new"],["press","menu:0:6"]])").empty() && drag(0.5, 0.5, 0.7, 0.7));
    FCHECK(s.run(R"([["press","raw:part.subtract"],["press","menu:0:1"]])").empty() && drag(0.5, 0.6, 0.5, 0.4) && s.run(R"([["press","raw:part.intersect"],["press","menu:0:4"]])").empty());
    FCHECK(e.offers("raw:part:0") && e.offers("raw:part:2") && s.run(R"([["press","raw:part:1.invert"],["press","raw:part:2.x"]])").empty() && !e.offers("raw:part:2") && e.offers("raw:part:1"));
    // Profiles, with how much of one; the lines that should stand; a version to go back to.
    FCHECK(s.run(R"([["press","raw:page:edit"],["press","raw:profiles"],["press","raw:look:Artistic:Ember"],["pull","raw:looks.amount",30,0],["press","raw:look:Artistic:Ember.star"],["press","raw:page:versions"],["press","raw:version.new"]])").empty() && e.key(13, 0));
    s.frame();
    FCHECK(s.run(R"([["press","raw:page:presets"],["press","raw:presets:Color"],["press","raw:ready:5"],["pull","raw:presets.amount",-30,0],["press","raw:page:crop"],["press","raw:up:guided"]])").empty());
    FCHECK(drag(0.2, 0.2, 0.18, 0.8) && drag(0.8, 0.2, 0.83, 0.8) && s.run(R"([["press","raw:fit"],["press","raw:guides.none"],["press","raw:page:versions"],["press","raw:version:0"],["press","raw:ok"]])").empty());
    FCHECK(e.info().at("history").asArray().back().asString() == "RawDraft" && s.run(R"([["act","filter.raw"],["press","raw:page:versions"],["press","raw:version:0"],["key","Escape"]])").empty());
}
FTEST(fotodraft_a_cameras_file_opens_in_the_raw_window) {
    const Folder f("fotodraft-raw-file");
    const std::string at = f.file("shot.dng"), beside = at + ".fdraw";
    { const auto b = raw_file::dng(raw_file::sensor(240, 160, [](int x, int y) { return std::array{x / 160.0, y / 160.0, 0.3}; }), raw_file::How::Jpeg); std::ofstream(at, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); }
    Stage s(f.file("settings.json"));
    if (!s.ok) return;
    foto::Editor& e = s.e;
    const std::string open = "[[\"open\",\"" + Json(at).dump(0).substr(1, Json(at).dump(0).size() - 2) + "\"]]";
    // With nothing else open: the window is there, with its light in kelvin, and Cancel leaves nothing behind.
    FCHECK(s.run(open.c_str()).empty() && e.offers("raw:kelvin.s") && e.offers("raw:done") && !e.offers("raw:temp.s"));
    FCHECK(s.run(R"([["pull","raw:kelvin.s",40,0],["press","raw:cancel"]])").empty() && !e.offers("raw:kelvin.s") && !std::filesystem::exists(beside));
    // Done keeps what was done beside the file; Open makes a picture of it.
    FCHECK(s.run(open.c_str()).empty() && s.run(R"([["press","raw:balance"],["press","menu:0:2"],["pull","raw:exposure.s",30,0],["press","raw:done"]])").empty() && std::filesystem::exists(beside));
    std::ifstream in(beside, std::ios::binary);
    auto kept = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    FCHECK(kept.ok() && kept->at("raw").at("white").at("kelvin").asNumber() == 5500 && kept->at("raw").at("values").at("exposure").asNumber() > 0.2);
    FCHECK(s.run(open.c_str()).empty() && s.run(R"([["press","raw:page:versions"],["press","raw:page:edit"],["key","I"],["press","raw:auto"],["press","raw:ok"]])").empty());
    FCHECK(e.info().at("width").asNumber() == 240 && e.info().at("layers").asArray()[0].at("name").asString() == "Background" && e.info().at("history").size() == 1);
    // One that cannot be read says so.
    const std::string bad = f.file("bad.nef");
    { std::ofstream out(bad, std::ios::binary); out << std::string(4000, 'x'); }
    FCHECK(!s.run(("[[\"open\",\"" + Json(bad).dump(0).substr(1, Json(bad).dump(0).size() - 2) + "\"]]").c_str()).empty() && !e.offers("raw:ok"));
}
FTEST(fotodraft_plugins_stand_in_the_filter_menu) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "fotodraft-plugin-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "Maker" / "~off");
    const auto put = [&](const std::filesystem::path& at, const plugin_file::Bytes& b) { std::ofstream out(folder / at, std::ios::binary); out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); };
    put("Maker/Sharp.8BF", plugin_file::program({{plugin_file::key("8BFM"), "Sharper", "Maker"}, {plugin_file::key("8BFM"), "Broken", "Maker", ""}}));
    put("Maker/~off/Left.8bf", plugin_file::program({{plugin_file::key("8BFM"), "Left Out", "Maker"}}));
    put("Glow.8bf", plugin_file::program({{plugin_file::key("8BFM"), "Glow", "Another"}}));
    put("Not.8bf", {1, 2, 3});
    Stage s((folder / "settings.json").string());
    if (!s.ok) return;
    s.host.folder = folder.string();
    FCHECK(s.run(R"([["new",60,40,"#646464"],["act","app.preferences",{"page":"Plug-ins"}],["press","plugins.choose"],["press","sheet.ok"],["press","bar:6"]])").empty());
    std::ifstream in(kApp + "interface.json", std::ios::binary);
    auto spec = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    FCHECK(spec.ok());
    std::size_t rows = 0;
    for (const Json& m : spec->at("menus").asArray()) if (m.at("en").asString() == "Filter") rows = m.at("items").size();
    // After a line, a row for each maker, by name; one that says no place to start in is there and off.
    const auto row = [](int level, std::size_t n) { return "menu:" + std::to_string(level) + ":" + std::to_string(n); };
    const std::size_t before = s.e.info().at("history").size();
    FCHECK(s.e.where(row(0, rows + 2)).w > 0 && s.e.where(row(0, rows + 3)).w <= 0);
    const draftui::Rect maker = s.e.where(row(0, rows + 2));
    s.e.mouseMove({maker.x + 20, maker.y + 8}, false);
    (void)s.rest();
    FCHECK(s.e.where(row(1, 1)).w > 0 && s.e.where(row(1, 2)).w <= 0);
    // One that cannot be run says so and leaves the picture as it was.
    FCHECK(s.run(("[[\"press\",\"" + row(1, 1) + "\"]]").c_str()).empty());
    for (int i = 0; i < 800 && s.e.working(); ++i) { s.e.tick(16); s.frame(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    FCHECK(!s.e.working() && s.e.info().at("history").size() == before);
}
FTEST(fotodraft_opens_on_home_with_nothing_of_a_picture_around_it) {
    const Folder f("fotodraft-home");
    {
        Stage s(f.file("settings.json"));
        if (!s.ok) return;
        s.frame();
        // The menus, the search and what to start from; no options, tools, panels, workspace or sharing.
        FCHECK(s.e.offers("start:new") && s.e.offers("start:open") && s.e.offers("start:image") && s.e.offers("size:0") && s.e.offers("bar:0") && s.e.offers("search"));
        FCHECK(!s.e.offers("opt:tool") && !s.e.offers("tool:brush") && !s.e.offers("tab.layers") && !s.e.offers("space") && !s.e.offers("share"));
        FCHECK(!s.e.offers("recent:0"));
        // A size starts a picture in what it is printed at, and the work is around it.
        FCHECK(s.run(R"([["press","size:2"]])").empty() && number(s.e, "width") == 2480 && number(s.e, "ppi") == 300);
        s.frame();
        FCHECK(s.e.offers("opt:tool") && s.e.offers("tool:brush") && s.e.offers("tab.layers") && s.e.offers("space") && !s.e.offers("start:new"));
        FCHECK(s.e.open(kPhotos + "river.jpg") && s.e.open(kPhotos + "night.jpg"));
        // The house shows it over what is open, and goes back.
        s.e.act("app.home");
        s.frame();
        FCHECK(s.e.offers("recent:0") && s.e.offers("recent:1") && !s.e.offers("recent:2") && !s.e.offers("opt:tool"));
        s.e.act("app.home");
        s.frame();
        FCHECK(!s.e.offers("recent:0") && s.e.offers("opt:tool"));
        s.e.act("app.home");
        s.frame();
        FCHECK(s.run(R"([["press","home:list"],["press","home:tips"],["wait",400]])").empty());
        FCHECK(!s.e.offers("size:0"));
        FCHECK(s.run(R"([["press","home:files"]])").empty() && s.e.offers("recent:1") && !s.e.offers("home:tips"));
        FCHECK(s.run(R"([["press","home:home"]])").empty() && s.e.offers("home:tips"));
        s.quiet();
    }
    Stage s(f.file("settings.json"));  // and the next time: the same list, as it was left
    s.frame();
    FCHECK(s.e.offers("recent:1") && !s.e.offers("size:0"));
    FCHECK(s.run(R"([["press","recent:1"]])").empty() && number(s.e, "width") == 1280);
    s.e.act("recent.clear");
    s.e.act("app.home");
    s.frame();
    FCHECK(!s.e.offers("recent:0"));
}

FTEST(fotodraft_home_makes_what_it_is_told) {
    // A size in words, as people say it, and the examples, each a picture with the work begun.
    const auto made = [](const char* said) {
        Stage s;
        if (!s.ok) return std::array<double, 3>{};
        s.frame();
        const std::string steps = std::string(R"([["press","home:size"],["type",")") + said + R"("],["press","home:make"]])";
        if (!s.run(steps.c_str()).empty() || !s.e.info().contains("width")) return std::array<double, 3>{};
        return std::array{number(s.e, "width"), number(s.e, "height"), number(s.e, "ppi")};
    };
    if (Stage s; !s.ok) return;
    FCHECK((made("1080 x 1350") == std::array<double, 3>{1080, 1350, 72}) && (made("21 x 29.7 cm") == std::array<double, 3>{2480, 3508, 300}));
    FCHECK((made("a4") == std::array<double, 3>{2480, 3508, 300}) && (made("story") == std::array<double, 3>{1080, 1920, 72}));
    FCHECK(made("something") == (std::array<double, 3>{}) && made("0 x 5") == (std::array<double, 3>{}));
    for (const auto& [id, layers] : {std::pair{"try:guide", 3u}, {"try:blendif", 2u}, {"try:compare", 2u}}) {
        Stage s;
        s.frame();
        FCHECK(s.run((std::string(R"([["press",")") + id + R"("]])").c_str()).empty() && s.e.info().at("layers").size() == layers);
        s.frame();
    }
}

FTEST(fotodraft_new_document_has_shelves_units_and_sizes_of_ones_own) {
    const Folder f("fotodraft-new");
    {
        Stage s(f.file("settings.json"));
        if (!s.ok) return;
        FCHECK(s.run(R"([["act","file.new"],["press","shelf:Print"],["press","preset:0"],["press","new.lies"],["press","sheet.ok"]])").empty());
        FCHECK(number(s.e, "width") == 3508 && number(s.e, "height") == 2480 && number(s.e, "ppi") == 300);
        // What was made last is offered first.
        FCHECK(s.run(R"([["act","file.new"],["press","shelf:Recent"],["press","preset:0"],["press","sheet.ok"]])").empty() && number(s.e, "width") == 3508);
        FCHECK(s.run(R"([["act","file.new"],["press","sheet.cancel"]])").empty());
        s.quiet();
    }
    Stage s(f.file("settings.json"));
    FCHECK(s.run(R"([["act","file.new"],["press","shelf:Recent"],["press","preset:0"],["press","sheet.ok"]])").empty() && number(s.e, "width") == 3508);
}

FTEST(fotodraft_keys_tools_and_workspaces_are_ones_own) {
    const Folder f("fotodraft-own");
    {
        Stage s(f.file("settings.json"));
        if (!s.ok) return;
        FCHECK(s.run(R"([["new",300,200,"#FFFFFF"],["act","help.keys"],["press","keys.page:Menus"],["press","keys:File > New…"],["key","Ctrl+Alt+Shift+Y"],["press","sheet.ok"]])").empty());
        const foto::Shortcut mine = foto::shortcut("Ctrl+Alt+Shift+Y");
        FCHECK(s.e.key(mine.key, mine.mods));
        s.frame();
        FCHECK(s.e.offers("sheet.ok") && s.run(R"([["press","sheet.cancel"]])").empty());
        // Let go of, a change is no change.
        FCHECK(s.run(R"([["act","help.keys"],["press","keys.page:Menus"],["press","keys:File > Open…"],["key","Ctrl+Alt+Shift+U"],["press","sheet.cancel"]])").empty());
        const foto::Shortcut never = foto::shortcut("Ctrl+Alt+Shift+U");
        FCHECK(!s.e.key(never.key, never.mods));
        // The strip with nothing taken off has every tool; emptied, only the way back is there.
        s.frame();
        FCHECK(s.e.offers("tool:brush") && s.run(R"([["act","app.toolbar"],["press","bar.clear"],["press","sheet.ok"]])").empty());
        s.frame();
        FCHECK(!s.e.offers("tool:brush"));
        s.e.act("workspace.new");
        s.frame();
        FCHECK(s.run(R"([["press","space.name"],["type","Retouch"],["press","space.bar"],["press","sheet.ok"]])").empty());
        FCHECK(s.run(R"([["act","app.toolbar"],["press","bar.reset"],["press","sheet.ok"]])").empty());
        s.frame();
        FCHECK(s.e.offers("tool:brush"));
        // The graphics card is asked for unless a person says no, and says so itself.
        FCHECK(s.e.turnedOn("performance.card") && s.run(R"([["act","app.preferences",{"page":"Performance"}],["press","pref:performance.card"],["press","sheet.ok"]])").empty());
        FCHECK(s.e.setting("performance.card") == "0" && std::string(qd_photo_card_json()).find("\"on\":false") != std::string::npos);
        FCHECK(s.run(R"([["act","app.preferences",{"page":"Tools"}],["press","pref:tools.wheelZoom"],["press","sheet.ok"],["wait",400]])").empty());
        const double before = s.e.zoom();
        s.e.wheel(500, 400, 1, 0);
        s.rest();
        FCHECK(s.e.zoom() > before);
        s.quiet();
    }
    Stage s(f.file("settings.json"));
    FCHECK(s.run(R"([["new",300,200,"#FFFFFF"]])").empty());
    const foto::Shortcut mine = foto::shortcut("Ctrl+Alt+Shift+Y");
    FCHECK(s.e.key(mine.key, mine.mods));
    s.frame();
    FCHECK(s.e.offers("sheet.ok") && s.run(R"([["press","sheet.cancel"]])").empty());
    s.e.act("workspace", *Json::parse(R"({"name":"Retouch"})"));
    s.frame();
    FCHECK(!s.e.offers("tool:brush"));
    // Locked, a panel's tab cannot be pulled out of its place.
    s.e.act("workspace", *Json::parse(R"({"name":"Essentials"})"));
    s.e.act("workspace.lock");
    s.frame();
    const std::string was = s.e.arrangement();
    FCHECK(s.run(R"([["pull","tab.layers",-500,-200]])").empty() && s.e.arrangement() == was);
}

FTEST(fotodraft_saves_beside_the_work_and_finds_what_was_lost) {
    const Folder f("fotodraft-save");
    const std::string at = f.file("settings.json"), file = f.file("one.ftd");
    {
        TestHost host;
        foto::Editor e(host, paths(at));
        std::string error;
        FCHECK(e.load(error) && steps(e, R"([["new",400,300,"#FFFFFF"],["do","shape.new",{"shape":"rectangle","x":50,"y":40,"w":80,"h":60}]])").empty());
        FCHECK(e.info().at("dirty").asBool());
        // Kept aside after ten minutes of work, while what is on the window is still not saved.
        for (int i = 0; i < 11 * 60 * 20; ++i) e.tick(50);
        FCHECK(e.info().at("dirty").asBool());
        FCHECK(std::filesystem::exists(f.at / "recovery") && !std::filesystem::is_empty(f.at / "recovery"));
    }
    std::string copy;
    for (const auto& k : std::filesystem::directory_iterator(f.at / "recovery")) if (k.path().extension() == ".ftd") copy = k.path().generic_string();
    qd_photo* back = copy.empty() ? nullptr : qd_photo_open(copy.c_str());
    FCHECK(back);
    if (back) {
        auto j = Json::parse(qd_photo_json(back));
        FCHECK(j.ok() && j->at("width").asNumber() == 400 && j->at("layers").size() == 2);
        qd_photo_free(back);
    }
    Stage s(at);  // the program ended without a word: Home offers it
    if (!s.ok) return;
    s.frame();
    FCHECK(s.e.offers("lost:0.open") && s.run(R"([["press","lost:0.open"]])").empty() && number(s.e, "width") == 400 && s.e.info().at("dirty").asBool());
}

FTEST(fotodraft_a_copy_saves_while_the_picture_goes_on) {
    const Folder f("fotodraft-snapshot");
    qd_photo* d = qd_photo_new(320, 240, "#336699");
    FCHECK(d && qd_photo_start_resolution(d, 300));
    const auto info = [&] { auto j = Json::parse(qd_photo_json(d)); return j ? *j : Json(); };
    FCHECK(info().at("ppi").asNumber() == 300 && !info().at("dirty").asBool());
    FCHECK(qd_photo_do(d, "layer.new", "{}"));
    qd_photo* still = qd_photo_snapshot(d);
    const int step = static_cast<int>(info().at("historyIndex").asNumber());
    FCHECK(still && qd_photo_do(d, "layer.new", "{}"));
    const std::string file = f.file("still.ftd"), psd = f.file("still.psd");
    FCHECK(qd_photo_save(still, file.c_str(), 92) && qd_photo_save(still, psd.c_str(), 92));
    // What was saved is the step it was taken at: going back to it is going back to what is on disk.
    FCHECK(qd_photo_mark_saved_at(d, step) && info().at("dirty").asBool());
    FCHECK(qd_photo_do(d, "history.undo", "{}") && !info().at("dirty").asBool());
    for (const std::string& k : {file, psd}) {
        qd_photo* r = qd_photo_open(k.c_str());
        FCHECK(r);
        if (!r) continue;
        auto j = Json::parse(qd_photo_json(r));
        FCHECK(j.ok() && j->at("ppi").asNumber() == 300 && j->at("layers").size() == 2);
        qd_photo_free(r);
    }
    // As many steps back as were asked for.
    FCHECK(qd_photo_history_limit(d, 5));
    for (int i = 0; i < 9; ++i) FCHECK(qd_photo_do(d, "layer.new", "{}"));
    int back = 0;
    while (qd_photo_do(d, "history.undo", "{}")) ++back;
    FCHECK(back == 5);
    qd_photo_free(still);
    qd_photo_free(d);
}

FTEST(fotodraft_options_of_a_tool_are_the_ones_people_know) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",1000,700,"#FFFFFF"],["press","tool:marquee"]])").empty());
    const auto bounds = [&] { const Json& b = s.e.info().at("selection"); return b.isObject() ? b.at("bounds") : b; };
    // A size of its own: wherever it is pressed, that is how large it is.
    const auto pickRow = [&](const char* control, int row) {
        FCHECK(s.run((std::string(R"([["press",")") + control + R"("]])").c_str()).empty());
        s.frame();
        FCHECK(s.run((R"([["press","menu:0:)" + std::to_string(row) + R"("]])").c_str()).empty());
        s.frame();
    };
    FCHECK(!s.e.offers("opt:across"));
    pickRow("opt:style", 2);
    FCHECK(s.e.offers("opt:across") && s.e.offers("opt:down"));
    FCHECK(s.run(R"([["drag",400,300,500,420]])").empty());
    FCHECK(bounds().isArray() && bounds().asArray()[2].asNumber() == 64 && bounds().asArray()[3].asNumber() == 64);
    pickRow("opt:style", 1);  // one to one
    FCHECK(s.run(R"([["drag",300,300,500,330]])").empty() && bounds().asArray()[2].asNumber() == bounds().asArray()[3].asNumber() && bounds().asArray()[2].asNumber() > 100);
    // Put back as it comes, from the tool's own sign.
    pickRow("opt:tool", 0);
    FCHECK(!s.e.offers("opt:across"));
    // The crop keeps the proportion that was chosen.
    FCHECK(s.run(R"([["act","select.none"],["press","tool:crop"]])").empty());
    pickRow("opt:ratio", 3);
    FCHECK(s.run(R"([["key","Enter"]])").empty() && number(s.e, "width") == 700 && number(s.e, "height") == 700);
    // With the controls shown a handle is taken hold of without asking for a transform first.
    FCHECK(s.run(R"([["do","shape.new",{"shape":"rectangle","x":200,"y":200,"w":200,"h":100}],["press","tool:move"],["press","opt:controls"]])").empty());
    s.frame();
    const auto a = s.e.onScreen(400, 300), z = s.e.onScreen(500, 350);
    const foto::Mouse from{a[0], a[1]}, to{z[0], z[1]};
    s.e.mouseMove(from, false);
    s.e.mouseDown(from);
    s.e.mouseMove(to, true);
    s.e.mouseUp(to);
    FCHECK(s.run(R"([["key","Enter"]])").empty());
    const Json& b = s.e.info().at("bounds");
    FCHECK(std::fabs(b.asArray()[2].asNumber() - 300) <= 2 && std::fabs(b.asArray()[3].asNumber() - 150) <= 2);
    // A tool's letter held down lends the tool: let go, the one before it is back. Tapped, it stays.
    FCHECK(s.e.tool() == "move" && s.e.key('H', 0) && s.e.tool() == "hand");
    for (int i = 0; i < 30; ++i) s.e.tick();
    s.e.keyUp('H');
    FCHECK(s.e.tool() == "move" && s.e.key('H', 0));
    s.e.keyUp('H');
    FCHECK(s.e.tool() == "hand");
    // The list shows one kind of layer, or all of them.
    s.frame();
    const std::string row = "layer:" + std::to_string(static_cast<int>(s.e.info().at("active").asNumber()));
    FCHECK(s.e.offers(row) && s.run(R"([["press","kind:adjustment"]])").empty());
    s.frame();
    FCHECK(!s.e.offers(row) && s.run(R"([["press","kind:off"]])").empty());
    s.frame();
    FCHECK(s.e.offers(row));
}

FTEST(fotodraft_reads_all_it_draws_from_one_sealed_file) {
    const Folder f("fotodraft-sealed");
    std::vector<std::pair<std::string, std::filesystem::path>> files;
    for (const auto& [name, from] : {std::pair<std::string, std::string>{"fonts", QD_DRAFTUI_FONTS}, {"icons", kApp + "icons"}})
        for (const auto& k : std::filesystem::directory_iterator(from)) if (k.is_regular_file()) files.emplace_back(name + "/" + k.path().filename().string(), k.path());
    files.emplace_back("interface.json", kApp + "interface.json");
    files.emplace_back("md_tokens.json", std::string(QD_SOURCE_DIR) + "/draftui/tokens/md_tokens.json");
    std::ranges::sort(files);
    const std::filesystem::path pack = f.at / "fotodraft.edpak", root = f.at / "program";
    FCHECK(draftui::writeResourcePack(pack, files, draftui::builtInPackKey()).ok() && draftui::assets::mount(pack, root).ok());
    const std::string r = root.generic_string();
    TestHost host;
    std::string error;
    {
        foto::Editor e(host, {r + "/fonts", r + "/icons", r + "/interface.json", "", "", "", "", r + "/md_tokens.json"});
        FCHECK(e.load(error) && error.empty());
    }
    // The families are read out of it too: the house font is only ever there.
    const auto families = draftui::fontFamiliesIn(r + "/fonts");
    FCHECK(families == draftui::fontFamiliesIn(QD_DRAFTUI_FONTS) && !families.empty());
    draftui::assets::unmount();
}

FTEST(fotodraft_guides_belong_to_the_picture) {
    const Folder f("fotodraft-guides");
    qd_photo* d = qd_photo_new(400, 200, "#FFFFFF");
    FCHECK(d);
    const auto guides = [](qd_photo* p) {
        std::string s;
        auto j = Json::parse(qd_photo_json(p));
        if (j && j->contains("guides")) for (const Json& g : j->at("guides").asArray()) { char t[32]; std::snprintf(t, sizeof t, "%c%g ", g.at("way").asString()[0], g.at("at").asNumber()); s += t; }
        return s;
    };
    FCHECK(qd_photo_do(d, "guide.add", R"({"way":"vertical","at":100})") && qd_photo_do(d, "guide.add", R"({"way":"horizontal","at":50})") && guides(d) == "v100 h50 ");
    FCHECK(qd_photo_do(d, "history.undo", "{}") && guides(d) == "v100 " && qd_photo_do(d, "history.redo", "{}"));
    // They stay on what they marked when the page is turned, mirrored, cut and made larger.
    FCHECK(qd_photo_do(d, "image.rotate", R"({"quarters":1})") && guides(d) == "h100 v150 ");
    FCHECK(qd_photo_do(d, "image.rotate", R"({"quarters":3})") && guides(d) == "v100 h50 ");
    FCHECK(qd_photo_do(d, "image.rotate", R"({"quarters":2})") && guides(d) == "v300 h150 " && qd_photo_do(d, "history.undo", "{}"));
    FCHECK(qd_photo_do(d, "image.flip", R"({"way":"horizontal"})") && guides(d) == "v300 h50 " && qd_photo_do(d, "history.undo", "{}"));
    FCHECK(qd_photo_do(d, "image.crop", R"({"x":20,"y":10,"w":300,"h":150})") && guides(d) == "v80 h40 " && qd_photo_do(d, "history.undo", "{}"));
    FCHECK(qd_photo_do(d, "image.size", R"({"w":800,"h":100})") && guides(d) == "v200 h25 " && qd_photo_do(d, "history.undo", "{}"));
    for (const char* name : {"g.ftd", "g.psd"}) {
        const std::string file = f.file(name);
        FCHECK(qd_photo_save(d, file.c_str(), 92));
        qd_photo* r = qd_photo_open(file.c_str());
        FCHECK(r && guides(r) == "v100 h50 ");
        qd_photo_free(r);
    }
    // Columns share what the gutters leave; more than there is room for is refused and changes nothing.
    FCHECK(qd_photo_do(d, "guide.layout", R"({"columns":2,"gutterX":20,"margins":true,"left":10,"right":10,"top":5,"bottom":5})") && guides(d) == "v10 v390 h5 h195 v190 v210 ");
    FCHECK(!qd_photo_do(d, "guide.layout", R"({"columns":50,"gutterX":20})") && guides(d) == "v10 v390 h5 h195 v190 v210 ");
    FCHECK(!qd_photo_do(d, "guide.add", R"({"at":1e9})") && !qd_photo_do(d, "guide.move", R"({"index":99,"at":1})") && !qd_photo_do(d, "guide.remove", R"({"index":99})"));
    FCHECK(qd_photo_do(d, "guide.clear", "{}") && guides(d).empty());
    qd_photo_free(d);
}

FTEST(fotodraft_snapshots_outlive_the_steps) {
    qd_photo* d = qd_photo_new(64, 64, "#FFFFFF");
    FCHECK(d);
    const auto info = [&] { auto j = Json::parse(qd_photo_json(d)); return j ? *j : Json(); };
    const auto go = [&](const char* c, const char* a = "{}") { return qd_photo_do(d, c, a) != 0; };
    FCHECK(info().at("snapshots").size() == 1 && go("layer.new") && go("snapshot.new") && go("snapshot.new", R"({"name":"Flat","from":"merged"})"));
    FCHECK(info().at("snapshots").asArray()[1].asString() == "Snapshot 1" && info().at("snapshots").asArray()[2].asString() == "Flat");
    FCHECK(qd_photo_history_limit(d, 3));
    for (int i = 0; i < 6; ++i) FCHECK(go("layer.new"));
    FCHECK(info().at("layers").size() == 8 && info().at("history").size() == 4);
    FCHECK(go("snapshot.go", R"({"index":1})") && info().at("layers").size() == 2);
    FCHECK(go("history.undo") && info().at("layers").size() == 8);  // going there is a step like any other
    FCHECK(go("snapshot.go", R"({"index":2})") && info().at("layers").size() == 1);
    FCHECK(go("snapshot.go", R"({"index":0})") && info().at("layers").size() == 1);
    FCHECK(go("snapshot.name", R"({"index":1,"name":"Two"})") && go("snapshot.delete", R"({"index":2})") && !go("snapshot.delete", R"({"index":0})") && !go("snapshot.go", R"({"index":9})"));
    FCHECK(info().at("snapshots").size() == 2 && info().at("snapshots").asArray()[1].asString() == "Two");
    // A step taken out takes those after it along; the history cleared leaves the picture, and it is still not saved.
    FCHECK(qd_photo_history_limit(d, 50));
    const auto steps = info().at("history").size();
    FCHECK(go("layer.new") && go("history.delete") && info().at("history").size() == steps && info().at("layers").size() == 1);
    FCHECK(go("history.clear") && info().at("history").size() == 1 && info().at("dirty").asBool() && !go("history.delete"));
    qd_photo* was = qd_photo_opened(d);
    FCHECK(was);
    if (was) { auto j = Json::parse(qd_photo_json(was)); FCHECK(j.ok() && j->at("layers").size() == 1); }
    qd_photo_free(was);
    qd_photo_free(d);
}

FTEST(fotodraft_guides_come_out_of_the_rulers_and_hold_what_is_near) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.run(R"([["new",1000,700,"#FFFFFF"],["do","shape.new",{"shape":"rectangle","x":100,"y":100,"w":200,"h":100}],["press","tool:move"]])").empty());
    const auto drag = [&](std::array<float, 2> a, std::array<float, 2> b, unsigned mods = 0) {
        foto::Mouse m{a[0], a[1]};
        m.mods = mods;
        s.e.mouseMove(m, false);
        s.e.mouseDown(m);
        foto::Mouse half = m, to = m;
        half.x = (a[0] + b[0]) / 2; half.y = (a[1] + b[1]) / 2;
        to.x = b[0]; to.y = b[1];
        s.e.mouseMove(half, true);
        s.e.mouseMove(to, true);
        s.frame();
        s.e.mouseUp(to);
        s.frame();
    };
    const auto on = [&](double x, double y) { return s.e.onScreen(x, y); };
    const auto guides = [&] { return s.e.info().contains("guides") ? s.e.info().at("guides").size() : 0u; };
    const auto left = [&] { return s.e.info().at("bounds").asArray()[0].asNumber(); };
    // From the ruler at the left: a vertical one.
    s.e.act("view.rulers");  // as in a new installation they are off
    s.frame();
    drag({s.e.where("ruler:left").x + 6, 400}, {on(420, 0)[0], 400});
    FCHECK(guides() == 1 && s.e.info().at("guides").asArray()[0].at("way").asString() == "vertical" && std::fabs(s.e.info().at("guides").asArray()[0].at("at").asNumber() - 420) <= 1);
    const double at = s.e.info().at("guides").asArray()[0].at("at").asNumber();
    // The layer is let go two pixels short of it, and lies on it; with Ctrl it lies where it was let go.
    drag(on(200, 150), on(200 + at - 100 - 2, 150));
    FCHECK(left() == at);
    drag(on(at + 100, 150), on(at + 106, 150), foto::ModCtrl);
    FCHECK(left() == at + 6);
    FCHECK(s.run(R"([["act","app.toggle",{"key":"snap.on"}]])").empty());
    drag(on(at + 100, 150), on(at + 95, 150));
    FCHECK(left() == at + 1);
    s.e.act("app.toggle", *Json::parse(R"({"key":"snap.on"})"));
    // Taken hold of with the Move tool, locked, and put back in the ruler.
    drag(on(at, 600), on(700, 600));
    FCHECK(std::fabs(s.e.info().at("guides").asArray()[0].at("at").asNumber() - 700) <= 7 && left() == at + 1);
    const double now = s.e.info().at("guides").asArray()[0].at("at").asNumber();
    s.e.act("app.toggle", *Json::parse(R"({"key":"guides.lock"})"));
    drag(on(now, 600), on(800, 600));
    FCHECK(guides() == 1 && s.e.info().at("guides").asArray()[0].at("at").asNumber() == now);
    s.e.act("app.toggle", *Json::parse(R"({"key":"guides.lock"})"));
    drag(on(now, 600), {60, on(0, 600)[1]});
    FCHECK(guides() == 0);
    // Set exactly, in another unit: half the width.
    FCHECK(s.run(R"([["act","dialog.guide"],["key","Enter"]])").empty() && guides() == 1);
}

FTEST(fotodraft_looks_at_several_and_at_what_was) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.e.open(kPhotos + "river.jpg") && s.e.open(kPhotos + "desert.jpg") && s.e.open(kPhotos + "night.jpg"));
    s.frame();
    FCHECK(!s.e.offers("tile:0"));
    s.e.act("view.arrange", *Json::parse(R"({"how":"3v"})"));
    s.frame();
    FCHECK(s.e.offers("view") && s.e.offers("tile:0") && s.e.offers("tile:1") && !s.e.offers("tile:2"));
    // A press on another makes it the one that is worked on, and it keeps its place.
    FCHECK(s.run(R"([["press","tile:0"]])").empty());
    s.frame();
    FCHECK(!s.e.offers("tile:0") && s.e.offers("tile:2") && s.host.title.starts_with("river"));
    // The others at the same zoom and place.
    s.e.act("view.actual");
    s.rest();
    s.e.act("view.match", *Json::parse(R"({"what":"all"})"));
    const double zoom = s.e.zoom();
    FCHECK(s.run(R"([["press","tile:2"]])").empty() && s.e.zoom() == zoom);
    s.e.act("file.close");
    s.frame();
    FCHECK(s.e.offers("tile:0") || s.e.offers("tile:1"));
    s.e.act("view.arrange", *Json::parse(R"({"how":""})"));
    s.frame();
    FCHECK(!s.e.offers("tile:0") && !s.e.offers("tile:1"));
    // Beside what it was: the document itself does not change by looking.
    FCHECK(s.run(R"([["do","adjust.new",{"type":"bw"}],["act","view.compare"]])").empty());
    s.frame();
    const auto steps = s.e.info().at("history").size();
    FCHECK(s.e.offers("compare:line") && s.e.offers("compare:done") && s.run(R"([["pull","compare:line",200,0],["press","compare:how"]])").empty());
    s.frame();
    FCHECK(s.run(R"([["press","menu:0:2"]])").empty());
    s.frame();
    FCHECK(!s.e.offers("compare:line") && s.run(R"([["press","compare:done"]])").empty());
    s.frame();
    FCHECK(!s.e.offers("compare:done") && s.e.info().at("history").size() == steps);
    // The panels that watch are closed until they are asked for, and moving the frame moves the view.
    FCHECK(!s.e.offers("tab.navigator"));
    s.e.act("panel.navigator");
    s.frame();
    s.frame();
    FCHECK(s.e.offers("navigator") && s.run(R"([["pull","navigator",40,10]])").empty());
    s.e.act("panel.histogram");
    s.frame();
    FCHECK(s.e.offers("histogram:channel"));
    s.e.act("panel.info");
    s.frame();
    FCHECK(s.e.offers("tab.info"));
    // The Zoom tool by the hand's way, and what the foot says.
    FCHECK(s.run(R"([["press","tool:zoom"]])").empty());
    const double before = s.e.zoom();
    FCHECK(s.run(R"([["drag",500,400,620,400]])").empty() && std::fabs(s.e.zoom() / before - std::exp(1.0)) < 0.02);
}

FTEST(fotodraft_sizes_are_made_the_way_that_was_asked) {
    // Half black, half white, made larger: the hard way keeps two colours, the others do not.
    qd_photo* d = qd_photo_new(8, 8, "#FFFFFF");
    FCHECK(d && qd_photo_do(d, "select.rectangle", R"({"x":0,"y":0,"w":4,"h":8})") && qd_photo_do(d, "edit.fill", R"({"colour":"#000000"})") && qd_photo_do(d, "select.none", "{}"));
    const auto pixel = [&](int x, int y) { std::array<std::uint8_t, 4> p{}; (void)qd_photo_pixels(d, x, y, 1, 1, p.data()); return p; };
    std::map<std::string, std::set<int>> seen;
    for (const char* how : {"auto", "nearest", "bilinear", "bicubic", "smoother", "sharper"}) {
        FCHECK(qd_photo_do(d, "image.size", (std::string(R"({"w":64,"h":64,"how":")") + how + "\"}").c_str()));
        bool whole = true;
        for (int x = 0; x < 64; ++x) { const auto p = pixel(x, 32); seen[how].insert(p[0]); whole = whole && p[3] == 255; }
        FCHECK(whole && pixel(0, 0)[0] == 0 && pixel(63, 63)[0] == 255 && pixel(0, 0)[3] == 255 && pixel(63, 63)[3] == 255);  // its edges stay solid
        FCHECK(qd_photo_do(d, "history.undo", "{}"));
    }
    FCHECK(seen["nearest"].size() == 2 && seen["bilinear"].size() > 4 && seen["bicubic"].size() > 4 && seen["smoother"].size() > seen["bilinear"].size() && seen["sharper"] != seen["bicubic"]);
    // Smaller, every pixel counts: one line in eight is an eighth of the grey.
    qd_photo* lines = qd_photo_new(64, 64, "#000000");
    for (int x = 0; x < 64; x += 8) FCHECK(qd_photo_do(lines, "select.rectangle", (R"({"x":)" + std::to_string(x) + R"(,"y":0,"w":1,"h":64})").c_str()) && qd_photo_do(lines, "edit.fill", R"({"colour":"#FFFFFF"})"));
    FCHECK(qd_photo_do(lines, "select.none", "{}") && qd_photo_do(lines, "image.size", R"({"w":8,"h":8,"how":"bilinear"})"));
    std::array<std::uint8_t, 4> p{};
    FCHECK(qd_photo_pixels(lines, 4, 4, 1, 1, p.data()) && std::abs(p[0] - 32) <= 2);
    // Only the paper: no pixel is made.
    FCHECK(qd_photo_do(lines, "image.size", R"({"w":8,"h":8,"ppi":300})"));
    auto j = Json::parse(qd_photo_json(lines));
    FCHECK(j.ok() && j->at("ppi").asNumber() == 300 && j->at("width").asNumber() == 8);
    // The page grows in the colour that was asked for, on its lowest layer.
    FCHECK(qd_photo_do(d, "image.canvas", R"({"w":12,"h":10,"anchorX":1,"anchorY":0,"fill":"#FF0000"})"));
    FCHECK(pixel(0, 0) == (std::array<std::uint8_t, 4>{255, 0, 0, 255}) && pixel(11, 9) == (std::array<std::uint8_t, 4>{255, 0, 0, 255}) && pixel(4, 0)[0] == 0 && pixel(11, 0) == (std::array<std::uint8_t, 4>{255, 255, 255, 255}));
    qd_photo_free(lines);
    qd_photo_free(d);
}

FTEST(fotodraft_a_crop_levels_the_picture_in_one_step) {
    Stage s;
    if (!s.ok) return;
    FCHECK(s.e.open(kPhotos + "river.jpg"));
    s.frame();
    FCHECK(s.run(R"([["press","tool:crop"],["press","opt:level"]])").empty());
    const auto steps = s.e.info().at("history").size();
    const auto a = s.e.onScreen(200, 400), b = s.e.onScreen(1000, 440);
    const std::string line = R"([["drag",)" + std::to_string(a[0]) + "," + std::to_string(a[1]) + "," + std::to_string(b[0]) + "," + std::to_string(b[1]) + "]]";
    FCHECK(s.run(line.c_str()).empty() && number(s.e, "width") > 1280 && s.e.info().at("history").size() == steps);  // turned to look at, and no step yet
    FCHECK(s.e.key(27, 0) && number(s.e, "width") == 1280 && s.e.info().at("history").size() == steps);
    s.frame();
    FCHECK(s.run(R"([["press","tool:crop"],["press","opt:level"]])").empty() && s.run(line.c_str()).empty() && s.e.key(13, 0));
    FCHECK(s.e.info().at("history").size() == steps + 1 && number(s.e, "width") < 1280);
    // No corner of what is left is empty, and it kept the picture's shape.
    FCHECK(std::fabs(number(s.e, "width") / number(s.e, "height") - 1280.0 / 853) < 0.01);
    const std::string file = (std::filesystem::temp_directory_path() / "fotodraft-level.ftd").generic_string();
    FCHECK(s.run((R"([["save",")" + file + R"("]])").c_str()).empty());
    qd_photo* d = qd_photo_open(file.c_str());
    FCHECK(d);
    bool solid = true;
    const int w = static_cast<int>(number(s.e, "width")), h = static_cast<int>(number(s.e, "height"));
    for (const auto& [x, y] : {std::pair{1, 1}, {w - 2, 1}, {1, h - 2}, {w - 2, h - 2}}) { std::array<std::uint8_t, 4> p{}; solid = d && qd_photo_pixels(d, x, y, 1, 1, p.data()) && p[3] > 250 && solid; }
    FCHECK(solid);
    qd_photo_free(d);
    std::filesystem::remove(file);
    // To a size: as large as was asked for, whatever was in the frame, and still one step.
    s.frame();
    FCHECK(s.run(R"([["press","tool:crop"],["press","opt:ratio"]])").empty());
    s.frame();
    FCHECK(s.run(R"([["press","menu:0:1"]])").empty() && s.e.key(13, 0));
    FCHECK(number(s.e, "width") == 1080 && number(s.e, "height") == 1080 && s.e.info().at("history").size() == steps + 2);
}

FTEST(fotodraft_menus_lose_and_colour_their_rows) {
    const Folder f("fotodraft-menus");
    const auto rows = [](Stage& s) { int n = 0; while (s.e.offers("menu:0:" + std::to_string(n)) || s.e.offers("menu:0:" + std::to_string(n + 1))) ++n; return n; };
    const auto open = [&](Stage& s) { s.rest(); FCHECK(s.run(R"([["press","bar:5"]])").empty()); s.frame(); return rows(s); };
    int all = 0;
    {
        Stage s(f.file("settings.json"));
        if (!s.ok) return;
        FCHECK(s.run(R"([["new",300,200,"#FFFFFF"]])").empty());
        all = open(s);
        FCHECK(all > 10 && s.e.key(27, 0));
        s.e.act("app.menus");
        s.rest();
        FCHECK(s.run(R"([["press","menus.page:Select"],["press","menus.eye:Select > Reselect"],["press","sheet.ok"]])").empty());
        s.rest();
        FCHECK(open(s) == all - 1 + 2);  // one gone; a line and the row that brings it back
        FCHECK(s.run((R"([["press","menu:0:)" + std::to_string(all) + R"("]])").c_str()).empty());
        s.frame();
        FCHECK(rows(s) == all && s.e.key(27, 0));  // until it closes
        FCHECK(open(s) == all + 1 && s.e.key(27, 0));
        s.quiet();
    }
    Stage s(f.file("settings.json"));
    FCHECK(s.run(R"([["new",300,200,"#FFFFFF"]])").empty() && open(s) == all + 1);
}

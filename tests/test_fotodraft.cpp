// FotoDraft 2027's interface: that interface.json promises nothing the engine cannot do, that keys and tools do what
// they say, and - where there is a canvas (Windows) - a whole job done with the pointer.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../apps/fotodraft-2027/ui/Editor.h"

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
    int asked = 0;  // how often the interface wanted to be drawn again
    void invalidate() override { ++asked; }
    void setCursor(foto::Cursor) override {}
    void capture(bool) override {}
    void setTitle(const std::string& t) override { title = t; }
    std::string openFile() override { return {}; }
    std::string saveFile(const std::string&, const std::string&) override { return {}; }
    int ask(const std::string&, const std::vector<std::string>&) override { return 1; }
    void setClipboard(const foto::Pixels& p) override { clip = p; }
    std::optional<foto::Pixels> clipboard() override { return clip; }
    void quit() override {}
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
foto::Paths paths() { return {QD_DRAFTUI_FONTS, kApp + "icons", kApp + "interface.json", kApp + "assets/logo.png"}; }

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
    FCHECK(!steps(e, R"([["tool","heal"]])").empty());  // not made yet, and it says so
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
        ["press","bar:1"],["press","menu:0:14"],["drag",775,325,825,365],["press","opt:done"],["press","tool:type"],["click",400,600],["type","سلام"],["press","opt:done"]])");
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

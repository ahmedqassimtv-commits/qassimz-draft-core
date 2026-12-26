// Filter plug-ins made for Photoshop. What a file says is read on every machine, from one made here; running them is for
// Windows, with the filters of tests/plugin8bf in the host that ships.
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "plugin_file.h"
#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Plugins.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

using namespace plugin_file;

PTEST(photo_plugins_a_file_says_what_filters_it_has) {
    const std::string whole = std::string("\1\1\0\0", 4) + std::string("\1\1\0\0", 4) + std::string(4, '\0') + std::string("\1\1\0\0", 4) + std::string("\1\1\0\0", 4) + std::string("\1\1\0\0", 4) + std::string("\1\1\0\0", 4);
    const auto r = readFilterPlugins(program({{}, {key("8BIF"), "A file kind"}, {key("8BFM"), "Second", "", "Two", whole}, {key("8BFM"), "Secret", "**Hidden**"}, {key("8BFM"), "Lost", "Maker", ""}}), "a.8bf");
    PCHECK(r.ok());
    if (!r) return;
    const auto& all = r.value();
    PCHECK(all.size() == 3);
    if (all.size() != 3) return;
    PCHECK(all[0].name == "Glow\u2122" && all[0].category == "Maker" && all[0].entry == "Main" && all[0].why.empty() && !all[0].told && all[0].path == "a.8bf");
    PCHECK(all[1].name == "Second" && all[1].category == "Other" && all[1].told);
    PCHECK(!all[2].why.empty());
    const auto old = readFilterPlugins(program({{}}, 0x14C), "b.8bf");
    PCHECK(old.ok() && old.value().size() == 1 && old.value()[0].why.find("32-bit") != std::string::npos);
    PCHECK(!readFilterPlugins(Bytes{1, 2, 3}, "c").ok() && !readFilterPlugins({}, "d").ok());
    // Which kind of picture it is given.
    PCHECK(pluginCase(all[1], true, false) == 4 && pluginCase(all[1], false, true) == 5);
    PCHECK(pluginCase(all[0], false, false) == 1 && pluginCase(all[0], true, true) == 7);  // from before layers: what is clear stays
    FilterPlugin flat = all[1];
    std::fill(flat.takes.begin() + 4, flat.takes.end(), std::uint8_t{0});
    PCHECK(pluginCase(flat, true, true) == 1);  // it knows neither layers nor selections: both are kept to here
    std::ranges::fill(flat.takes, std::uint8_t{0});
    PCHECK(pluginCase(flat, true, true) == 0);
}
PTEST(photo_plugins_a_broken_file_does_no_harm) {
    const Bytes good = program({{}, {key("8BFM"), "Second", "Maker", "Two", std::string("/x1/x1/x0/x0", 12)}});
    for (std::size_t n = 0; n < good.size(); n += n < 0x700 ? 7 : 97) (void)readFilterPlugins(std::span(good).first(n), "cut");
    std::uint32_t seed = 1;
    std::size_t most = 0;
    for (int i = 0; i < 4000; ++i) {
        Bytes b = good;
        for (int k = 0; k < 4; ++k) { seed = seed * 1664525 + 1013904223; b[(seed >> 8) % 0xD00] = static_cast<std::uint8_t>(seed >> 24); }
        if (const auto r = readFilterPlugins(b, "bent")) most = std::max(most, r.value().size());
    }
    PCHECK(most >= 2);
}
#ifndef _WIN32
PTEST(photo_plugins_run_on_windows_only) {
    FilterPlugin p;
    p.path = "a.8bf";
    PluginAsk a;
    a.w = a.h = 1;
    a.rgba.resize(4);
    const auto r = PluginRun::start(p, a);
    PCHECK(!r.ok() && r.error().message.find("Windows only") != std::string::npos);
}
#endif

#if defined(QD_TEST_8BF_HOST) && defined(QD_TEST_8BF_DIR)
namespace {
PluginAsk picture(int w, int h) {
    PluginAsk a;
    a.w = w;
    a.h = h;
    a.filter = {0, 0, w, h};
    a.title = "Test";
    a.fore = {10, 20, 30};
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (const int v : {x % 256, y % 256, (x + y) % 256, x < w / 2 ? 255 : 128}) a.rgba.push_back(static_cast<std::uint8_t>(v));
    return a;
}
PluginRun::State ended(PluginRun& r, int seconds = 60) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    PluginRun::State s = r.state();
    while (s == PluginRun::State::Running && std::chrono::steady_clock::now() < until) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); s = r.state(); }
    if (s == PluginRun::State::Failed) std::printf("  %s: %s\n", r.plugin().name.c_str(), r.why().c_str());
    return s;
}
FilterPlugin named(const std::string& name) {
    static const auto all = findFilterPlugins({QD_TEST_8BF_DIR});
    for (const FilterPlugin& p : all) if (p.name == name) return p;
    return {};
}
}  // namespace
PTEST(photo_plugins_turn_a_picture_and_are_asked_again) {
    PCHECK(findFilterPlugins({QD_TEST_8BF_DIR}).size() == 6);
    const PluginAsk whole = picture(200, 150);
    PluginAsk a = whole;
    auto r = PluginRun::start(named("Turn Over"), a, QD_TEST_8BF_HOST);
    PCHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    PluginRun& run = **r;
    PCHECK(ended(run) == PluginRun::State::Done && run.progress() == 100 && run.alive());
    const Bytes out = run.take();
    bool right = out.size() == whole.rgba.size();
    for (std::size_t i = 0; right && i < out.size(); ++i) right = out[i] == (i % 4 == 3 ? whole.rgba[i] : 255 - whole.rgba[i]);
    PCHECK(right);
    // Again, without its window, in one part, with what it had; the third time it goes by what it changed itself.
    a = whole;
    a.silent = true;
    a.filter = {20, 30, 50, 40};
    a.selection.assign(200 * 150, 255);
    PCHECK(run.again(a).ok() && ended(run) == PluginRun::State::Done);
    const Bytes part = run.take();
    right = part.size() == whole.rgba.size();
    for (int y = 0; right && y < 150; ++y) for (int x = 0; x < 200; ++x) { const std::size_t i = (static_cast<std::size_t>(y) * 200 + static_cast<std::size_t>(x)) * 4; const bool in = x >= 20 && x < 70 && y >= 30 && y < 70; right = right && part[i] == (in ? 255 - whole.rgba[i] : whole.rgba[i]) && part[i + 3] == whole.rgba[i + 3]; }
    PCHECK(right);
    a = whole;
    a.silent = true;
    PCHECK(run.again(a).ok() && ended(run) == PluginRun::State::Done && run.again(a).ok() && ended(run) == PluginRun::State::Done);
    const Bytes last = run.take();
    PCHECK(last.size() == whole.rgba.size() && last[0] == 100 && last[4] == 99);
}
PTEST(photo_plugins_find_every_function_they_ask_for) {
    auto r = PluginRun::start(named("Questions"), picture(64, 48), QD_TEST_8BF_HOST);
    PCHECK(r.ok() && ended(**r) == PluginRun::State::Done);
}
PTEST(photo_plugins_that_fall_or_hang_take_nothing_with_them) {
    auto falls = PluginRun::start(named("Falls"), picture(32, 32), QD_TEST_8BF_HOST);
    PCHECK(falls.ok() && ended(**falls) == PluginRun::State::Failed && (*falls)->why().find("stopped by itself") != std::string::npos && !(*falls)->alive() && !(*falls)->again(picture(8, 8)).ok());
    auto refuses = PluginRun::start(named("Refuses"), picture(32, 32), QD_TEST_8BF_HOST);
    PCHECK(refuses.ok() && ended(**refuses) == PluginRun::State::Failed && (*refuses)->alive());
    for (const char* name : {"Endless", "Deaf"}) {
        auto r = PluginRun::start(named(name), picture(32, 32), QD_TEST_8BF_HOST);
        PCHECK(r.ok());
        if (!r) continue;
        while ((*r)->progress() == 0 && (*r)->state() == PluginRun::State::Running) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        (*r)->cancel();
        PCHECK(ended(**r, 20) == PluginRun::State::Cancelled);
        PCHECK((*r)->alive() == (std::string(name) == "Endless"));  // one heard, the other was ended
    }
    auto left = PluginRun::start(named("Endless"), picture(32, 32), QD_TEST_8BF_HOST);  // let go of while it works
    PCHECK(left.ok());
}
#ifdef QD_TEST_8BF_WHOLE  // the way the program goes, with the host beside it
PTEST(photo_plugins_change_a_layer_in_one_step) {
    qd_photo* d = qd_photo_new(40, 30, "#0A1428");
    PCHECK(d != nullptr);
    if (!d) return;
    auto list = Json::parse(qd_photo_plugins_json(Json(Json::Array{Json(QD_TEST_8BF_DIR)}).dump(0).c_str()));
    std::string one;
    if (list) for (const Json& p : list->asArray()) if (p.at("name").asString() == "Turn Over") one = p.dump(0);
    PCHECK(!one.empty() && qd_photo_do(d, "select.rectangle", R"({"x":10,"y":10,"w":20,"h":10})"));
    const auto wait = [](qd_photo_plugin* r) { int s = 0; for (int i = 0; i < 6000 && (s = qd_photo_plugin_state(r, nullptr)) == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10)); return s; };
    const auto at = [&](std::size_t x, std::size_t y) { qd_photo_view v{}; v.zoom = 1; v.width = 40; v.height = 30; v.ants = -1; v.ants_scale = 1; Bytes px(40 * 30 * 4); (void)qd_photo_draw(d, &v, px.data()); return static_cast<int>(px[(y * 40 + x) * 4]); };
    qd_photo_plugin* run = qd_photo_plugin_start(d, one.c_str(), "{}");
    if (!run) std::printf("  %s\n", qd_photo_last_error());
    PCHECK(run && wait(run) == 1 && at(15, 15) == 10 && qd_photo_plugin_apply(run, d) && at(15, 15) == 245 && at(5, 15) == 10);
    auto now = Json::parse(qd_photo_json(d));
    PCHECK(now.ok() && now->at("history").asArray().back().asString() == "Turn Over");
    PCHECK(run && qd_photo_plugin_again(run, d, R"({"silent":true})") && wait(run) == 1 && qd_photo_plugin_apply(run, d) && at(15, 15) == 10 && !qd_photo_plugin_apply(run, d));
    qd_photo_plugin_close(run);
    qd_photo_free(d);
}
#endif
#endif

// The start-up bar stands for work that is done: never full before the program is ready, never moved by time alone.
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "draftui/Opening.h"
#include "draftui/StartProgress.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define TEST(name) \
    static void name(); \
    static const int name##_r = (qdTestRegister(#name, name), 0); \
    static void name()
#define CHECK(x) qdTestCheck(bool(x), #x, __FILE__, __LINE__)

using start::Progress;
using namespace std::chrono_literals;
static const std::vector<Progress::Stage> kStages{{"core", 1}, {"plugins", 2}, {"project", 5}, {"workspace", 2}};
static bool near(double a, double b) { return a > b - 1e-9 && a < b + 1e-9; }

TEST(start_progress_counts_only_what_is_over) {
    Progress p(kStages, {});
    const auto t = Progress::Clock::time_point{} + 1h;
    p.begin("core", "Starting", t);
    CHECK(p.now(t).done == 0);
    CHECK(p.now(t + 30s).done == 0);  // time alone moves nothing
    p.begin("plugins", "Loading plug-ins", t + 1s);
    CHECK(near(p.now(t + 1s).done, 0.1));
    CHECK(p.now(t + 1s).text == "Loading plug-ins");
    p.begin("workspace", "Preparing", t + 2s);  // no project this time: passed over
    CHECK(near(p.now(t + 2s).done, 0.8));
    CHECK(!p.now(t + 2s).ready);
    CHECK(p.now(t + 900s).done < 1);
    p.ready("Ready", t + 3s);
    CHECK(p.now(t + 3s).done == 1);
    CHECK(p.now(t + 3s).ready);
    CHECK(p.took().size() == 3);  // the stage that did not run has no time
    CHECK(near(p.took().at("plugins"), 1));
}

TEST(start_progress_takes_its_shares_from_the_last_start) {
    Progress p(kStages, {{"core", 6}, {"plugins", 1}, {"project", 1}, {"workspace", 2}, {"gone", 50}});
    p.begin("core", "");
    p.begin("plugins", "");
    CHECK(near(p.now().done, 0.6));
    Progress bad(kStages, {{"core", -1}, {"plugins", 1e9}});  // a damaged file changes nothing
    bad.begin("core", "");
    bad.begin("plugins", "");
    CHECK(near(bad.now().done, 0.1));
}

TEST(start_progress_says_when_a_stage_is_slow) {
    Progress p(kStages, {});
    const auto t = Progress::Clock::time_point{} + 1h;
    p.begin("core", "", t);
    p.begin("plugins", "", t);
    CHECK(!p.now(t + 5s).slow);
    CHECK(p.now(t + 7s).slow);
    CHECK(near(p.now(t + 7s).running, 7));
    CHECK(near(p.now(t + 7s).done, 0.1));
}

TEST(start_progress_goes_on_past_a_part_that_failed) {
    Progress p(kStages, {});
    p.begin("plugins", "");
    p.note("Plug-ins: broken.dll");
    p.begin("project", "");
    CHECK(p.notes().size() == 1);
    CHECK(near(p.now().done, 0.3));
    p.begin("core", "");  // never back
    CHECK(p.now().done >= 0.3);
}

TEST(start_progress_is_read_while_it_is_set) {
    Progress p(kStages, {});
    std::atomic<bool> stop{false}, back{false};
    std::thread reader([&] {
        double last = 0;
        while (!stop) {
            const auto n = p.now();
            if (n.done < last || (n.done >= 1 && !n.ready)) back = true;
            last = n.done;
        }
    });
    for (const auto& s : kStages) {
        p.begin(s.id, s.id);
        std::this_thread::sleep_for(3ms);
    }
    p.ready("Ready");
    stop = true;
    reader.join();
    CHECK(!back);
}

TEST(start_times_are_kept_from_one_start_to_the_next) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "draftui-start-times", file = folder / "start-times.json";
    std::filesystem::remove_all(folder);
    CHECK(start::readTimes(file).empty());  // the first start on this computer
    start::writeTimes(file, {{"core", 0.25}, {"project", 3}});
    const auto back = start::readTimes(file);
    CHECK(back.size() == 2 && near(back.at("core"), 0.25) && near(back.at("project"), 3));
    std::ofstream(file) << "not { a file";
    CHECK(start::readTimes(file).empty());
    std::filesystem::remove_all(folder);
}

// The opening as a start window draws it: every program gives its colours and has it.
TEST(start_opening_is_drawn_in_the_colours_of_the_program) {
    opening::Look look;
    look.name = "Test";
    look.accent = look.light = look.deep = draftui::rgb(0x39C9D6);
    look.back = draftui::rgb(0x090C0E);
    look.heart = draftui::rgb(0x124C54);
    look.mid = draftui::rgb(0x0B2025);
    look.mark = {{{0, 0}, {240, 0}, {240, 240}, {0, 240}}};
    auto c = draftui::Canvas::create(720, 440, draftui::Scale(1));
    if (!c.ok()) return;  // no canvas on this platform
    const start::Paint paint = opening::painted(look);
    Progress p(kStages, {});
    const auto t = Progress::Clock::time_point{} + 1h;
    p.begin("plugins", "Loading plug-ins", t);
    paint(*c.value(), p.now(t), 0.5, 1.0, true);
    const auto lit = [&](int x) { const draftui::Color at = c.value()->pixel(x, 340); return (at.rgba >> 8 & 0xFF) > 0x80; };  // on the bar, by its blue
    const bool drawn = c.value()->pixel(500, 200).rgba != 0;
    CHECK(!drawn || (lit(100) && !lit(300)));  // half of it and no more
}

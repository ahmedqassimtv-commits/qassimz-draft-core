// Stills: the picture that comes back is the one at that time, it never waits, and what is kept stays inside its budget.
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "qassimz/draft.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STILLTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define STCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
struct Got { int state = 0, w = 0, h = 0; std::vector<std::uint8_t> px; };
Got ask(qd_stills* s, const std::string& path, double t, double within, int high, bool wait = true) {
    Got g;
    const std::uint8_t* px = nullptr;
    for (int i = 0; i < 1000; ++i) {
        g.state = qd_stills_get(s, path.c_str(), t, within, high, &px, &g.w, &g.h);
        if (!wait || g.state == 1 || g.state == -1) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (px) g.px.assign(px, px + std::size_t(g.w) * std::size_t(g.h) * 4);
    return g;
}
const std::string kClip = QD_SOURCE_DIR "/tests/media/acceptance/clip-b.mp4";
}  // namespace

STILLTEST(stills_are_the_files_own_frames) {
    qd_stills* s = qd_stills_new(8);
    STCHECK(ask(s, kClip, 1.0, 0, 48, false).state == 0);  // it does not wait
    const unsigned before = qd_stills_revision(s);
    const Got a = ask(s, kClip, 1.0, 0, 48);
    STCHECK(a.state == 1 && a.h == 48 && a.w > a.h && qd_stills_revision(s) > before);
    std::vector<std::uint8_t> same(std::size_t(a.w) * 48 * 4);
    int w = 0, h = 0;
    STCHECK(qd_media_thumbnail(kClip.c_str(), 1.0, a.w, 48, same.data(), a.w * 4, &w, &h) == 1 && w == a.w && h == 48 && same == a.px);
    STCHECK(ask(s, kClip, 2.0, 0, 48).px != a.px);
    // near enough stands in, too far does not
    STCHECK(ask(s, kClip, 1.1, 0.2, 48, false).state == 2);
    STCHECK(ask(s, kClip, 0.5, 0.2, 48, false).state == 0);
    STCHECK(ask(s, "no such file.mp4", 0, 0, 48).state == -1);
    const std::uint8_t* px = nullptr;
    STCHECK(qd_stills_get(s, nullptr, 0, 0, 48, &px, &w, &h) == 0 && qd_stills_get(nullptr, kClip.c_str(), 0, 0, 48, &px, &w, &h) == 0 && !px);
    qd_stills_free(s);
}

STILLTEST(stills_keep_to_their_budget) {
    qd_stills* s = qd_stills_new(1);  // a megabyte: about five pictures 180 high
    for (int i = 0; i < 12; ++i) STCHECK(ask(s, kClip, i * 0.2, 0, 180).state == 1);
    STCHECK(ask(s, kClip, 2.2, 0, 180, false).state == 1);
    STCHECK(ask(s, kClip, 0, 0, 180, false).state == 0);  // the oldest has gone
    qd_stills_free(s);                                     // with a request still open
}

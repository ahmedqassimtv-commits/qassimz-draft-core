// Several clips moved as one edit (qd_clips_place): sound stays with its picture, clips that travel together do not
// cover each other, and one undo puts everything back.
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "qassimz/draft.h"
#include "qd/core/Json.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
struct Where { double start = -1, length = -1; };
Where at(qd_project* p, qd_id seq, qd_id clip) {
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0}}";
    const auto r = qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read"));
    if (!r || !r.value().at("result").isObject()) return {};
    return {r.value().at("result").at("start").asNumber(), r.value().at("result").at("duration").asNumber()};
}
bool is(const Where& w, double s, double l) { return std::fabs(w.start - s) < 1e-3 && std::fabs(w.length - l) < 1e-3; }
const char* kSolid = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";
}  // namespace

PTEST(place_clips_moves_a_run_and_its_links_as_one_edit) {
    qd_project* p = qd_project_new("Place");
    const qd_id seq = qd_sequence_add(p, "S", 1920, 1080, 25, 1);
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO), v2 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id a = qd_clip_add_generator(p, seq, v1, kSolid, 0, 2, "A"), b = qd_clip_add_generator(p, seq, v1, kSolid, 2, 2, "B");
    const qd_id c = qd_clip_add_generator(p, seq, v1, kSolid, 6, 2, "C"), t = qd_clip_add_generator(p, seq, v2, kSolid, 0, 2, "Title");
    PCHECK(a && b && c && t);
    const qd_id pair[] = {a, t};
    PCHECK(qd_clips_link(p, seq, pair, 2) == 1);
    qd_set_linked_selection(p, 1);
    const qd_id ids[] = {a, b};
    const double starts[] = {3, 5};
    qd_id now[4] = {};
    PCHECK(qd_clips_place(p, seq, ids, starts, nullptr, 2, 0, now, 4) == 3);
    PCHECK(is(at(p, seq, a), 3, 2) && is(at(p, seq, b), 5, 2) && is(at(p, seq, t), 3, 2));
    PCHECK(is(at(p, seq, c), 7, 1));  // B covers the first second of C
    PCHECK(qd_undo(p) == 1);
    PCHECK(is(at(p, seq, a), 0, 2) && is(at(p, seq, b), 2, 2) && is(at(p, seq, t), 0, 2) && is(at(p, seq, c), 6, 2));
    // to another track, and a copy that is linked to its own copy of the title
    const double later[] = {10};
    const qd_id onto[] = {v2};
    PCHECK(qd_clips_place(p, seq, &b, later, onto, 1, 0, nullptr, 0) == 1 && is(at(p, seq, b), 10, 2));
    PCHECK(qd_clips_place(p, seq, &a, later, nullptr, 1, 1, now, 4) == 2);
    PCHECK(is(at(p, seq, a), 0, 2) && is(at(p, seq, now[0]), 10, 2) && is(at(p, seq, now[1]), 10, 2));
    const double again[] = {12};
    PCHECK(qd_clips_place(p, seq, &now[0], again, nullptr, 1, 0, nullptr, 0) == 2);
    PCHECK(is(at(p, seq, now[1]), 12, 2) && is(at(p, seq, t), 0, 2));
    // refused whole: nothing before zero
    const double bad[] = {-1};
    PCHECK(qd_clips_place(p, seq, &a, bad, nullptr, 1, 0, nullptr, 0) == 0 && is(at(p, seq, a), 0, 2));
    qd_project_free(p);
}

PTEST(place_clips_insert_close_and_swap) {
    qd_project* p = qd_project_new("How");
    const qd_id seq = qd_sequence_add(p, "S", 1920, 1080, 25, 1);
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO), v2 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id a = qd_clip_add_generator(p, seq, v1, kSolid, 0, 2, "A"), b = qd_clip_add_generator(p, seq, v1, kSolid, 2, 3, "B");
    const qd_id c = qd_clip_add_generator(p, seq, v1, kSolid, 5, 2, "C"), t = qd_clip_add_generator(p, seq, v2, kSolid, 5, 2, "Title");
    const auto all = [&](double sa, double sb, double sc, double st) {
        return is(at(p, seq, a), sa, 2) && is(at(p, seq, b), sb, 3) && is(at(p, seq, c), sc, 2) && is(at(p, seq, t), st, 2);
    };
    const auto place = [&](qd_id clip, double to, int how) { return qd_clips_place_how(p, seq, &clip, &to, nullptr, 1, how, nullptr, 0); };
    // insert: C goes to the start, everything makes room, the hole it left stays
    PCHECK(place(c, 0, 2) == 1 && all(2, 4, 0, 7));
    PCHECK(qd_undo(p) == 1 && all(0, 2, 5, 5));
    // A and B change places: nothing on the other track moves, and nothing is covered
    PCHECK(place(a, 5, 2 | 4 | 8) == 1 && all(3, 0, 5, 5));
    PCHECK(qd_undo(p) == 1 && all(0, 2, 5, 5));
    PCHECK(place(b, 0, 2 | 4 | 8) == 1 && all(3, 0, 5, 5));
    PCHECK(qd_undo(p) == 1 && all(0, 2, 5, 5));
    // picked up with the hole closing and put after the end: the title follows, because nothing of it is in the hole
    PCHECK(place(a, 9, 4) == 1 && all(7, 0, 3, 3));
    PCHECK(qd_undo(p) == 1 && all(0, 2, 5, 5));
    // the title lies over C: closing C's hole must not run over it, so it stays
    PCHECK(place(c, 9, 4) == 1 && is(at(p, seq, t), 5, 2) && is(at(p, seq, c), 7, 2));
    PCHECK(qd_undo(p) == 1);
    // dropped where it was: nothing changes; inserted in the middle of B: B is cut there
    PCHECK(place(b, 2.5, 2 | 4 | 8) == 1 && all(0, 2, 5, 5));
    PCHECK(qd_undo(p) == 1);
    PCHECK(place(a, 3, 2) == 1 && is(at(p, seq, a), 3, 2) && is(at(p, seq, b), 2, 1) && is(at(p, seq, c), 7, 2));
    qd_project_free(p);
}

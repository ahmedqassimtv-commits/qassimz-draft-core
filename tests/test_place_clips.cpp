// Several clips moved as one edit (qd_clips_place): sound stays with its picture, clips that travel together do not
// cover each other, and one undo puts everything back.
#include <cmath>
#include <filesystem>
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

PTEST(clips_are_cut_pasted_grouped_and_tracks_deleted_each_in_one_step) {
    qd_project* p = qd_project_new("Clipboard");
    const qd_id seq = qd_sequence_add(p, "S", 1920, 1080, 25, 1);
    const qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO), v2 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id a1 = qd_track_add(p, seq, QD_TRACK_AUDIO);
    const qd_id a = qd_clip_add_generator(p, seq, v1, kSolid, 0, 2, "A"), b = qd_clip_add_generator(p, seq, v2, kSolid, 1, 2, "B");
    const qd_id c = qd_clip_add_generator(p, seq, v1, kSolid, 4, 4, "C");
    PCHECK(a && b && c && a1);
    qd_history_clear(p);
    const auto count = [&] {
        int n = 0;
        const auto r = qd::Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}").c_str(), "project.read"));
        const qd::Json tl = r.value().at("result");
        for (const auto& t : tl.at("videoTracks").asArray()) n += int(t.at("clips").size());
        return std::pair<int, int>{n, int(tl.at("videoTracks").size())};
    };
    // cut A and B, and put them back at 5 s: C makes room, and they keep their distance and their rows
    const qd_id both[] = {a, b};
    const std::string board = qd_clips_copy_json(p, seq, both, 2);
    PCHECK(qd_clips_remove(p, seq, both, 2) == 1 && count().first == 1);
    PCHECK(qd_undo(p) == 1 && count().first == 3 && qd_undo(p) == 0);
    PCHECK(qd_redo(p) == 1 && count().first == 1);
    qd_id now[4] = {};
    PCHECK(qd_clips_paste(p, seq, board.c_str(), 5, 0, 0, 1, now, 4) == 2);
    PCHECK(is(at(p, seq, now[0]), 5, 2) && is(at(p, seq, now[1]), 6, 2) && is(at(p, seq, c), 4, 1) && now[0] != a);
    PCHECK(count().first == 4);  // C in two pieces
    // onto V2: B needs a third track, and undo takes the paste and the track away together
    PCHECK(qd_undo(p) == 1 && count() == std::make_pair(1, 2));
    PCHECK(qd_clips_paste(p, seq, board.c_str(), 10, v2, 0, 0, now, 4) == 2 && count() == std::make_pair(3, 3));
    PCHECK(qd_undo(p) == 1 && count() == std::make_pair(1, 2));
    // refused whole: a locked track, and text that is not a clipboard
    qd_track_set(p, seq, v2, "locked", 1);
    PCHECK(qd_clips_paste(p, seq, board.c_str(), 10, v2, 0, 0, now, 4) == 0 && count() == std::make_pair(1, 2));
    qd_track_set(p, seq, v2, "locked", 0);
    PCHECK(qd_clips_paste(p, seq, "{}", 0, 0, 0, 0, nullptr, 0) == 0 && qd_clips_paste(p, seq, "x", 0, 0, 0, 0, nullptr, 0) == 0);
    PCHECK(qd_undo(p) == 1 && count().first == 3);  // the cut itself: nothing refused left a step behind
    // a group, a name, a track with what is on it
    PCHECK(qd_clips_group(p, seq, &a, 1, 1) == 0 && qd_clips_group(p, seq, both, 2, 1) == 1 && qd_clips_group(p, seq, &a, 1, 0) == 1);
    PCHECK(qd_clip_rename(p, seq, a, "Opening") == 1 && qd_clip_rename(p, seq, a, "") == 0);
    PCHECK(qd_tracks_remove(p, seq, &v2, 1) == 1 && count() == std::make_pair(2, 1));
    PCHECK(qd_tracks_remove(p, seq, &v1, 1) == 0 && qd_tracks_remove(p, seq, &a1, 1) == 0);
    PCHECK(qd_undo(p) == 1 && count() == std::make_pair(3, 2) && is(at(p, seq, b), 1, 2));
    // a drag of the program: many edits, one step, nested groups and an undo inside do not break it
    qd_history_group(p, 1, nullptr);
    for (int i = 1; i <= 5; ++i) PCHECK(qd_clip_move(p, seq, c, 4 + i, 0) == 1);
    qd_history_group(p, 1, nullptr);
    PCHECK(qd_clip_move(p, seq, c, 12, 0) == 1);
    qd_history_group(p, 0, "inner");
    PCHECK(qd_undo(p) == 1 && is(at(p, seq, c), 9, 4));
    qd_history_group(p, 0, "Drag");
    PCHECK(std::string(qd_undo_name(p)) == "Drag" && qd_undo(p) == 1 && is(at(p, seq, c), 4, 4));
    PCHECK(qd_redo(p) == 1 && is(at(p, seq, c), 9, 4));
    // Cancel: what the open group did is undone and forgotten, and what was there before it is still one undo away
    qd_history_group(p, 1, nullptr);
    for (int i = 1; i <= 3; ++i) PCHECK(qd_clip_move(p, seq, c, 9 + i, 0) == 1);
    qd_history_drop(p);
    PCHECK(is(at(p, seq, c), 9, 4) && qd_redo(p) == 0);
    qd_history_group(p, 0, "Dropped");
    PCHECK(std::string(qd_undo_name(p)) == "Drag");
    qd_history_drop(p);  // no group is open: nothing to drop
    PCHECK(is(at(p, seq, c), 9, 4));
    qd_history_group(p, 0, "nobody opened this");
    PCHECK(qd_undo(p) == 1 && is(at(p, seq, c), 4, 4));
    qd_project_free(p);
}

PTEST(clips_and_tracks_have_colours_that_are_undone_and_saved) {
    qd_project* p = qd_project_new("Colours");
    const qd_id seq = qd_sequence_add(p, "S", 1920, 1080, 25, 1), v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id a = qd_clip_add_generator(p, seq, v1, kSolid, 0, 2, "A"), b = qd_clip_add_generator(p, seq, v1, kSolid, 2, 2, "B");
    struct Seen { double track = 0, a = 0, b = 0; };
    const auto look = [&](qd_project* q) {
        Seen s;
        const std::string ask = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\"}}";
        const auto t = qd::Json::parse(qd_bridge_call(q, ask.c_str(), "project.read")).value().at("result").at("videoTracks").asArray().at(0);
        s.track = t.at("label").asNumber(0);
        for (const auto& c : t.at("clips").asArray()) (c.at("name").asString() == "A" ? s.a : s.b) = c.at("label").asNumber(0);
        return s;
    };
    const auto same = [](const Seen& s, double t, double x, double y) { return s.track == t && s.a == x && s.b == y; };
    const qd_id both[] = {a, b};
    PCHECK(qd_clips_set_label(p, seq, both, 2, 7) == 1 && same(look(p), 0, 7, 7));
    PCHECK(qd_clips_set_label(p, seq, &b, 1, 0) == 1 && same(look(p), 0, 7, 0));
    PCHECK(qd_track_set_label(p, seq, v1, 12) == 1 && same(look(p), 12, 7, 0));
    PCHECK(qd_undo(p) == 1 && same(look(p), 0, 7, 0));
    PCHECK(qd_redo(p) == 1 && same(look(p), 12, 7, 0));
    PCHECK(qd_clips_set_label(p, seq, &a, 1, 17) == 0 && qd_track_set_label(p, seq, v1, -1) == 0 && qd_track_set_label(p, seq, 999, 1) == 0);
    PCHECK(qd_clip_split(p, seq, a, 1) != 0 && look(p).a == 7);  // both halves keep it
    const std::string file = (std::filesystem::temp_directory_path() / "qd_colours.fdproj").string();
    PCHECK(qd_project_save(p, file.c_str(), 0, 0) == 1);
    qd_project* again = qd_project_open(file.c_str());
    PCHECK(again && same(look(again), 12, 7, 0));
    qd_project_free(again);
    qd_project_free(p);
}

// What moves in a clip stays on the frame it was put on when the clip is cut or its start is trimmed.
PTEST(keyframes_stay_on_their_frames_when_a_clip_is_cut_or_trimmed) {
    qd_project* p = qd_project_new("Keys");
    const qd_id seq = qd_sequence_add(p, "S", 1920, 1080, 25, 1), v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    const qd_id a = qd_clip_add_generator(p, seq, v1, kSolid, 0, 4, "A");
    // opacity 0 at 1 s to 1 at 3 s; the volume the same way; an effect too
    PCHECK(qd_clip_set_motion(p, seq, a, "opacity", 0, 0, 1, 0) == 1 && qd_clip_set_motion(p, seq, a, "opacity", 1, 0, 3, 0) == 1);
    PCHECK(qd_clip_set_volume(p, seq, a, -40, 1) == 1 && qd_clip_set_volume(p, seq, a, 0, 3) == 1);
    const qd_id crop = qd_effect_add(p, seq, a, "fx.transform.crop");
    double v = 0;
    PCHECK(qd_effect_set(p, seq, a, crop, "left", &v, 1, 1) == 1);
    v = 100;
    PCHECK(qd_effect_set(p, seq, a, crop, "left", &v, 1, 3) == 1);
    struct Now { double opacity, volume, left; };
    const auto when = [&](qd_id clip, double time) {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":" + std::to_string(time) + "}}";
        const auto r = qd::Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result");
        Now n{r.at("motion").at("opacity").asNumber(), r.at("volumeDb").asNumber(), -1};
        for (const auto& k : r.at("effects").asArray().at(0).at("params").asArray())
            if (k.at("key").asString() == "left") n.left = k.at("value").asNumber();
        return n;
    };
    const auto is = [](const Now& n, double part) { return std::fabs(n.opacity - part) < 1e-3 && std::fabs(n.volume - (part * 40 - 40)) < 1e-2 && std::fabs(n.left - part * 100) < 1e-2; };
    PCHECK(is(when(a, 2.5), 0.75));
    const qd_id right = qd_clip_split(p, seq, a, 2);
    PCHECK(right && is(when(a, 1.5), 0.25) && is(when(right, 2.5), 0.75) && is(when(right, 3.5), 1));
    PCHECK(qd_clip_trim(p, seq, right, 2.5, 1.5) == 1 && is(when(right, 2.75), 0.875));
    PCHECK(qd_clip_trim(p, seq, right, 2, 2) == 1 && is(when(right, 2.25), 0.625));  // pulled back: what was hidden is there
    PCHECK(qd_undo(p) == 1 && qd_undo(p) == 1 && qd_undo(p) == 1 && is(when(a, 2.5), 0.75));
    qd_project_free(p);
}

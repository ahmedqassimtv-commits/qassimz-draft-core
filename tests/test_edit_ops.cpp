// Premiere-style editing: linked clips, ripple / roll / slip / slide, ripple delete, gaps, insert / overwrite,
// lift / extract; every edit is checked and undoable as one step.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <vector>

#include "qd/audio/Pauses.h"
#include "qd/image/ImageOps.h"
#include "qd/project/Project.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ETEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ECHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

Time T(int64_t n, int64_t d = 1) { return Rational(n, d); }

// 8 s of video + audio at 25 fps (small, fast).
std::string media() {
    static const std::string path = [] {
        const auto p = fs::temp_directory_path() / "qd_edit_ops_media.avi";
        if (fs::exists(p)) return p.string();
        EncodeSettings es;
        es.width = 64;
        es.height = 36;
        es.frameRate = FrameRate{Rational(25)};
        es.videoCodec = "mpeg4";
        es.hardware = HardwareMode::Off;
        es.withAudio = true;
        es.audioFormat = AudioFormat{48000, 2};
        auto wr = createMediaWriter(p.string(), es);
        if (!wr) return std::string();
        for (int i = 0; i < 200; ++i) {
            if (!wr.value()->writeVideo(ops::solid(64, 36, Color(float(i) / 200.0f, 0.2f, 0.3f, 1)))) return std::string();
            if (!wr.value()->writeAudio(AudioBuffer(1920, 2))) return std::string();
        }
        if (!wr.value()->finish()) return std::string();
        return p.string();
    }();
    return path;
}

struct TL {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    TrackPtr v1, v2, a1, a2;
    TL() {
        seq = project->addSequence("S", 64, 36, FrameRate{Rational(25)});
        v1 = ed.addTrack(*seq, TrackType::Video).value();
        v2 = ed.addTrack(*seq, TrackType::Video).value();
        a1 = ed.addTrack(*seq, TrackType::Audio).value();
        a2 = ed.addTrack(*seq, TrackType::Audio).value();
    }
    // A linked V1/A1 pair of `len` seconds at `at`, from source time `in`.
    std::vector<ClipPtr> pair(Time at, Time in, Time len) {
        auto r = ed.addMediaClipLinked(*seq, v1->id, a1->id, media(), at, in, len);
        return r ? r.value() : std::vector<ClipPtr>{};
    }
    ClipPtr on(const TrackPtr& t, size_t i) const { return i < t->clips.size() ? t->clips[i] : nullptr; }
    std::string dump() const { return seq->toJson().dump(0); }
};

} // namespace

ETEST(edit_move_onto_a_neighbour_overwrites_exactly_what_it_covers) {
    if (media().empty()) return;
    TL tl;
    // V1 holds one clip from 0 to 2 s; V2 holds the clip that will be dropped into the middle of it; A1 holds a
    // witness that must not move.
    auto a = tl.ed.addMediaClip(*tl.seq, tl.v1->id, media(), T(0), T(0), T(2));
    auto b = tl.ed.addMediaClip(*tl.seq, tl.v2->id, media(), T(3), T(1), T(1));
    auto witness = tl.ed.addMediaClip(*tl.seq, tl.a1->id, media(), T(0), T(0), T(4));
    ECHECK(a.ok() && b.ok() && witness.ok());
    if (!a || !b || !witness) return;
    const ObjectId aid = a.value()->id, bid = b.value()->id, wid = witness.value()->id;
    const Time movedIn = b.value()->sourceIn, movedLen = b.value()->duration;

    ECHECK(tl.ed.moveOverwrite(*tl.seq, bid, T(1, 2), tl.v1->id).ok());  // 0 means "the track it is on"; V1 is the target

    // The moved clip: the start that was asked for, and its own in-point and length untouched.
    auto moved = tl.seq->findClip(bid).second;
    ECHECK(moved && moved->start == T(1, 2));
    ECHECK(moved && moved->sourceIn == movedIn && moved->duration == movedLen);
    // The clip it landed on is two pieces covering its original span, and nothing of it is left underneath.
    ECHECK(tl.v1->clips.size() == 3);
    std::vector<std::pair<Time, Time>> spans;
    for (const auto& c : tl.v1->clips) spans.emplace_back(c->start, c->start + c->duration);
    std::sort(spans.begin(), spans.end());
    const std::vector<std::pair<Time, Time>> want{{T(0), T(1, 2)}, {T(1, 2), T(3, 2)}, {T(3, 2), T(2)}};
    ECHECK(spans == want);
    // The first piece is the clip that was split, so it keeps the clip's identity and its in-point.
    auto first = tl.v1->clips.front();
    ECHECK(first->id == aid && first->sourceIn == T(0));
    // Nothing else moved: the witness is where it was, and the clip left its old track.
    ECHECK(tl.seq->findClip(wid).second->start == T(0) && tl.a1->clips.size() == 1);
    ECHECK(tl.v2->clips.empty());

    // One undo puts the whole thing back: one clip on V1 from 0 to 2, the moved clip on V2 at 3.
    ECHECK(tl.ed.undo());
    ECHECK(tl.v1->clips.size() == 1);
    auto whole = tl.seq->findClip(aid).second;
    ECHECK(whole && whole->start == T(0) && whole->duration == T(2));
    auto back = tl.seq->findClip(bid).second;
    ECHECK(back && back->start == T(3) && back->sourceIn == movedIn && back->duration == movedLen);
    ECHECK(tl.v2->clips.size() == 1 && tl.a1->clips.size() == 1);
}

ETEST(edit_linked_clips_move_trim_split_delete_together) {
    if (media().empty()) return;
    TL tl;
    auto p = tl.pair(T(1), T(0), T(3));
    ECHECK(p.size() == 2 && p[0]->linkGroup != 0 && p[0]->linkGroup == p[1]->linkGroup);
    ECHECK(p.size() == 2 && p[0]->useVideo && !p[0]->useAudio && !p[1]->useVideo && p[1]->useAudio);
    if (p.size() != 2) return;
    const ObjectId v = p[0]->id, a = p[1]->id;
    ECHECK(tl.ed.moveClip(*tl.seq, v, T(2)).ok());
    ECHECK(tl.seq->findClip(a).second->start == T(2));
    ECHECK(tl.ed.trimClip(*tl.seq, a, T(2) + T(1, 2), T(2)).ok());  // trim through the audio
    auto vc = tl.seq->findClip(v).second;
    ECHECK(vc->start == T(5, 2) && vc->duration == T(2) && vc->sourceIn == T(1, 2));
    auto right = tl.ed.splitClip(*tl.seq, v, T(3));
    ECHECK(right.ok() && tl.v1->clips.size() == 2 && tl.a1->clips.size() == 2);
    if (right) {
        ECHECK(right.value()->linkGroup != vc->linkGroup && tl.on(tl.a1, 1)->linkGroup == right.value()->linkGroup);
        ECHECK(tl.on(tl.a1, 1)->start == T(3) && tl.on(tl.a1, 1)->sourceIn == T(1));
    }
    ECHECK(tl.ed.removeClip(*tl.seq, v).ok());
    ECHECK(tl.v1->clips.size() == 1 && tl.a1->clips.size() == 1);
    // Linked selection off (Alt in Premiere): one side alone, which pulls the pair out of sync.
    tl.ed.setLinkedSelection(false);
    ECHECK(tl.ed.moveClip(*tl.seq, tl.on(tl.v1, 0)->id, T(6)).ok());
    ECHECK(tl.on(tl.a1, 0)->start == T(3));
    tl.ed.setLinkedSelection(true);
    ECHECK(tl.ed.unlinkClips(*tl.seq, {tl.on(tl.v1, 0)->id}).ok());
    ECHECK(tl.on(tl.v1, 0)->linkGroup == 0 && tl.on(tl.a1, 0)->linkGroup == 0);
    ECHECK(tl.ed.linkClips(*tl.seq, {tl.on(tl.v1, 0)->id, tl.on(tl.a1, 0)->id}).ok());
    ECHECK(tl.on(tl.v1, 0)->linkGroup != 0 && tl.on(tl.v1, 0)->linkGroup == tl.on(tl.a1, 0)->linkGroup);
    // Links and sync lock are saved with the project.
    tl.a2->syncLocked = false;
    auto back = Project::fromJson(tl.project->toJson());
    ECHECK(back.ok());
    if (back) {
        auto s = back.value()->sequences[0];
        ECHECK(s->videoTracks[0]->clips[0]->linkGroup == tl.on(tl.v1, 0)->linkGroup);
        ECHECK(!s->audioTracks[1]->syncLocked && s->audioTracks[0]->syncLocked);
    }
}

ETEST(edit_ripple_trim_moves_later_clips_on_sync_locked_tracks) {
    if (media().empty()) return;
    TL tl;
    auto a = tl.pair(T(0), T(0), T(2));
    auto b = tl.pair(T(2), T(3), T(2));
    // V2 is sync-locked and has a clip after the edit; A2 is not sync-locked.
    tl.ed.setLinkedSelection(false);
    auto top = tl.ed.addMediaClip(*tl.seq, tl.v2->id, media(), T(3), T(0), T(1));
    auto free_ = tl.ed.addMediaClip(*tl.seq, tl.a2->id, media(), T(3), T(0), T(1));
    tl.ed.setLinkedSelection(true);
    tl.a2->syncLocked = false;
    ECHECK(top.ok() && free_.ok());
    ECHECK(tl.ed.rippleTrim(*tl.seq, a[0]->id, Editor::Edge::Out, T(-1, 2)).ok());
    ECHECK(a[0]->duration == T(3, 2) && tl.seq->findClip(a[1]->id).second->duration == T(3, 2));
    ECHECK(tl.on(tl.v1, 1)->start == T(3, 2) && tl.on(tl.a1, 1)->start == T(3, 2));
    ECHECK(tl.on(tl.v2, 0)->start == T(5, 2));  // sync-locked: followed
    ECHECK(tl.on(tl.a2, 0)->start == T(3));     // not sync-locked: stayed
    // Ripple the in point: the clip keeps its place, its head is cut, later clips come back by the same.
    const Time bStart = tl.on(tl.v1, 1)->start;
    ECHECK(tl.ed.rippleTrim(*tl.seq, tl.on(tl.v1, 1)->id, Editor::Edge::In, T(1, 2)).ok());
    ECHECK(tl.on(tl.v1, 1)->start == bStart && tl.on(tl.v1, 1)->sourceIn == T(7, 2) && tl.on(tl.v1, 1)->duration == T(3, 2));
    ECHECK(tl.on(tl.v2, 0)->start == T(2));
    // Too far: past the end of the media - refused, nothing changed.
    const std::string before = tl.dump();
    ECHECK(!tl.ed.rippleTrim(*tl.seq, tl.on(tl.v1, 1)->id, Editor::Edge::Out, T(10)).ok());
    ECHECK(tl.dump() == before);
    ECHECK(tl.ed.undo() && tl.ed.undo());
    ECHECK(tl.on(tl.v1, 1)->start == T(2) && tl.on(tl.v2, 0)->start == T(3) && tl.on(tl.v1, 0)->duration == T(2));  // undo rebuilds the clips
}

// A title and its sound lie across the cut that is trimmed, on tracks that only follow for sync.
ETEST(edit_ripple_trim_moves_or_cuts_what_lies_across_it) {
    if (media().empty()) return;
    using Edge = Editor::Edge;
    using How = Editor::RippleOverlap;
    struct Piece {
        Time start, in, length;
        bool operator==(const Piece&) const = default;
    };
    struct Case {
        How how;
        Edge edge;
        Time by;
        std::vector<Piece> left;  // what is on V2 afterwards; nothing: the trim is refused
    };
    const Case cases[] = {
        {How::Keep, Edge::Out, T(-1, 2), {}},
        {How::Shift, Edge::Out, T(-1, 2), {{T(1, 2), T(0), T(3)}}},
        {How::Shift, Edge::Out, T(1, 2), {{T(3, 2), T(0), T(3)}}},
        {How::Shift, Edge::In, T(1, 2), {{T(1, 2), T(0), T(3)}}},
        {How::Cut, Edge::Out, T(-1, 2), {{T(1), T(0), T(1, 2)}, {T(3, 2), T(1), T(2)}}},
        {How::Cut, Edge::Out, T(1, 2), {{T(1), T(0), T(3, 2)}, {T(5, 2), T(1), T(2)}}},
        {How::Cut, Edge::In, T(1, 2), {{T(1), T(0), T(1)}, {T(2), T(3, 2), T(3, 2)}}},
        {How::Cut, Edge::In, T(-1, 2), {{T(1), T(0), T(1)}, {T(2), T(1, 2), T(5, 2)}}},
    };
    for (const Case& k : cases) {
        TL tl;
        auto a = tl.pair(T(0), T(0), T(2));
        auto b = tl.pair(T(2), T(3), T(2));
        ECHECK(tl.ed.addMediaClipLinked(*tl.seq, tl.v2->id, tl.a2->id, media(), T(1), T(0), T(3)).ok());
        ECHECK(a.size() == 2 && b.size() == 2);
        if (a.size() != 2 || b.size() != 2) return;
        const std::string before = tl.dump();
        tl.ed.setRippleOverlap(k.how);
        const bool ok = tl.ed.rippleTrim(*tl.seq, k.edge == Edge::Out ? a[0]->id : b[0]->id, k.edge, k.by).ok();
        ECHECK(ok == !k.left.empty());
        if (!ok) {
            ECHECK(tl.dump() == before);
            continue;
        }
        for (const auto& track : {tl.v2, tl.a2}) {
            std::vector<Piece> now;
            for (const auto& c : track->clips) now.push_back({c->start, c->sourceIn, c->duration});
            ECHECK(now == k.left);
        }
        if (tl.v2->clips.size() == 2 && tl.a2->clips.size() == 2) {  // each half stays with its own sound
            ECHECK(tl.on(tl.v2, 0)->linkGroup == tl.on(tl.a2, 0)->linkGroup && tl.on(tl.v2, 1)->linkGroup == tl.on(tl.a2, 1)->linkGroup);
            ECHECK(tl.on(tl.v2, 1)->linkGroup != 0 && tl.on(tl.v2, 0)->linkGroup != tl.on(tl.v2, 1)->linkGroup);
        }
        ECHECK(tl.ed.undo() && tl.v2->clips.size() == 1 && tl.on(tl.v2, 0)->start == T(1) && tl.on(tl.v2, 0)->duration == T(3));
    }
    // A whole move that would run into the clip before it is refused, and nothing is changed.
    TL tl;
    auto a = tl.pair(T(0), T(0), T(2));
    tl.pair(T(2), T(3), T(2));
    ECHECK(tl.ed.addMediaClip(*tl.seq, tl.v2->id, media(), T(0), T(0), T(1)).ok());
    ECHECK(tl.ed.addMediaClip(*tl.seq, tl.v2->id, media(), T(1), T(0), T(3)).ok());
    const std::string before = tl.dump();
    tl.ed.setRippleOverlap(How::Shift);
    ECHECK(a.size() == 2 && !tl.ed.rippleTrim(*tl.seq, a[0]->id, Edge::Out, T(-1, 2)).ok());
    ECHECK(tl.dump() == before);
}

ETEST(edit_roll_slip_slide_keep_everything_else_in_place) {
    if (media().empty()) return;
    TL tl;
    tl.pair(T(0), T(0), T(2));
    tl.pair(T(2), T(2), T(2));
    tl.pair(T(4), T(4), T(2));
    auto A = tl.on(tl.v1, 0), B = tl.on(tl.v1, 1), C = tl.on(tl.v1, 2);
    // Roll the A|B cut half a second later.
    ECHECK(tl.ed.rollEdit(*tl.seq, A->id, Editor::Edge::Out, T(1, 2)).ok());
    A = tl.on(tl.v1, 0), B = tl.on(tl.v1, 1);
    ECHECK(A->end() == T(5, 2) && B->start == T(5, 2) && B->end() == T(4) && B->sourceIn == T(5, 2));
    ECHECK(tl.on(tl.a1, 1)->start == T(5, 2));  // the linked audio cut rolled too
    // Slip B: same place, source moves.
    ECHECK(tl.ed.slipClip(*tl.seq, B->id, T(1)).ok());
    B = tl.on(tl.v1, 1);
    ECHECK(B->start == T(5, 2) && B->duration == T(3, 2) && B->sourceIn == T(7, 2));
    // Slide B left by 1/2: A shortens, C's head grows, C's end stays.
    const Time cEnd = tl.on(tl.v1, 2)->end();
    ECHECK(tl.ed.slideClip(*tl.seq, B->id, T(-1, 2)).ok());
    A = tl.on(tl.v1, 0), B = tl.on(tl.v1, 1), C = tl.on(tl.v1, 2);
    ECHECK(A->end() == T(2) && B->start == T(2) && B->sourceIn == T(7, 2) && C->start == T(7, 2) && C->end() == cEnd);
    ECHECK(C->sourceIn == T(7, 2));
    // Slip past the media start: refused whole.
    const std::string before = tl.dump();
    ECHECK(!tl.ed.slipClip(*tl.seq, A->id, T(-1)).ok());
    ECHECK(tl.dump() == before);
}

ETEST(edit_ripple_delete_gaps_and_sync_lock) {
    if (media().empty()) return;
    TL tl;
    tl.pair(T(0), T(0), T(2));
    tl.pair(T(2), T(2), T(2));
    tl.pair(T(5), T(4), T(1));
    {
        auto r = tl.ed.rippleDelete(*tl.seq, {tl.on(tl.v1, 1)->id});
        if (!r) std::printf("  ripple delete: %s\n", r.error().message.c_str());
        ECHECK(r.ok());
    }
    ECHECK(tl.v1->clips.size() == 2 && tl.a1->clips.size() == 2);
    if (tl.v1->clips.size() != 2 || tl.a1->clips.size() != 2) return;
    ECHECK(tl.on(tl.v1, 1)->start == T(3) && tl.on(tl.a1, 1)->start == T(3));
    // The 1 s gap at 2..3 closes.
    ECHECK(tl.ed.closeGap(*tl.seq, tl.v1->id, T(5, 2)).ok());
    ECHECK(tl.on(tl.v1, 1)->start == T(2) && tl.on(tl.a1, 1)->start == T(2));
    ECHECK(!tl.ed.closeGap(*tl.seq, tl.v1->id, T(1)).ok());  // not a gap
    // A sync-locked track with a clip across the range blocks the ripple (it would overlap): refused whole.
    tl.ed.setLinkedSelection(false);
    ECHECK(tl.ed.addMediaClip(*tl.seq, tl.v2->id, media(), T(1), T(0), T(3)).ok());
    tl.ed.setLinkedSelection(true);
    const std::string before = tl.dump();
    ECHECK(!tl.ed.rippleDelete(*tl.seq, {tl.on(tl.v1, 0)->id}).ok());
    ECHECK(tl.dump() == before);
    tl.v2->syncLocked = false;  // unlock it from sync: now the ripple goes through
    ECHECK(tl.ed.rippleDelete(*tl.seq, {tl.on(tl.v1, 0)->id}).ok());
    ECHECK(tl.on(tl.v1, 0)->start == T(0) && tl.on(tl.v2, 0)->start == T(1));
}

ETEST(edit_insert_overwrite_lift_extract) {
    if (media().empty()) return;
    TL tl;
    tl.pair(T(0), T(0), T(4));
    // Insert 1 s of source at 2 s: the clip is cut, its tail moves right by 1 s, the new pair goes in.
    auto ins = tl.ed.insertEdit(*tl.seq, {media(), T(6), T(7)}, T(2), tl.v1->id, tl.a1->id);
    ECHECK(ins.ok() && ins.value().size() == 2);
    ECHECK(tl.v1->clips.size() == 3 && tl.a1->clips.size() == 3);
    ECHECK(tl.on(tl.v1, 0)->end() == T(2) && tl.on(tl.v1, 1)->start == T(2) && tl.on(tl.v1, 1)->sourceIn == T(6));
    ECHECK(tl.on(tl.v1, 2)->start == T(3) && tl.on(tl.v1, 2)->sourceIn == T(2) && tl.on(tl.v1, 2)->end() == T(5));
    ECHECK(tl.on(tl.v1, 2)->linkGroup == tl.on(tl.a1, 2)->linkGroup && tl.on(tl.v1, 2)->linkGroup != tl.on(tl.v1, 0)->linkGroup);
    // Overwrite 1/2 s at 4.5 s: the tail clip is cut around it; total length unchanged.
    auto ow = tl.ed.overwriteEdit(*tl.seq, {media(), T(0), T(1, 2)}, T(9, 2), tl.v1->id, 0);
    ECHECK(ow.ok() && ow.value().size() == 1);
    ECHECK(tl.v1->clips.size() == 4 && tl.on(tl.v1, 3)->start == T(9, 2) && tl.on(tl.v1, 3)->end() == T(5));
    ECHECK(tl.a1->clips.size() == 3 && tl.on(tl.a1, 2)->end() == T(5));  // audio not targeted: untouched
    // Lift 1..2 on V1: a gap stays.
    ECHECK(tl.ed.liftRange(*tl.seq, T(1), T(2), {tl.v1->id}).ok());
    ECHECK(tl.on(tl.v1, 0)->end() == T(1) && tl.on(tl.v1, 1)->start == T(2));
    // Extract 2..3 on V1 and A1: the gap closes and everything after comes back 1 s.
    ECHECK(tl.ed.extractRange(*tl.seq, T(2), T(3), {tl.v1->id, tl.a1->id}).ok());
    ECHECK(tl.on(tl.v1, 1)->start == T(2) && tl.on(tl.a1, 1)->start == T(2));
    ECHECK(tl.seq->duration() == T(4));
    // Every step undoes back to the single 4 s pair.
    for (int i = 0; i < 4; ++i) ECHECK(tl.ed.undo());
    ECHECK(tl.v1->clips.size() == 1 && tl.a1->clips.size() == 1 && tl.on(tl.v1, 0)->duration == T(4));
}

// What is taken out of the sequence takes its markers with it, whatever Ripple Sequence Markers says.
ETEST(edit_extract_takes_the_markers_of_its_range) {
    if (media().empty()) return;
    for (const bool ripple : {false, true}) {
        TL tl;
        tl.pair(T(0), T(0), T(6));
        for (const Time at : {T(1), T(2), T(5, 2), T(3), T(5)}) {
            Marker m;
            m.time = at;
            ECHECK(tl.ed.addMarker(*tl.seq, 0, m).ok());
        }
        tl.ed.setRippleMarkers(ripple);
        ECHECK(tl.ed.extractRange(*tl.seq, T(2), T(3), {tl.v1->id, tl.a1->id}).ok());
        std::vector<Time> left;
        for (const Marker& m : tl.seq->markers) left.push_back(m.time);
        ECHECK((left == (ripple ? std::vector<Time>{T(1), T(2), T(4)} : std::vector<Time>{T(1), T(3), T(5)})));
        ECHECK(tl.ed.undo() && tl.seq->markers.size() == 5);
    }
}

ETEST(edit_ripple_markers_follow_the_clips_when_they_are_asked_to) {
    if (media().empty()) return;
    for (const bool on : {false, true}) {
        TL tl;
        tl.pair(T(0), T(0), T(2));
        auto second = tl.pair(T(2), T(2), T(2));
        ECHECK(second.size() == 2);
        if (second.size() != 2) return;
        tl.pair(T(4), T(4), T(2));
        for (const Time at : {T(1), T(3), T(5)}) {
            Marker m;
            m.time = at;
            ECHECK(tl.ed.addMarker(*tl.seq, 0, m).ok());
        }
        tl.ed.setRippleMarkers(on);
        const std::string before = tl.dump();
        ECHECK(tl.ed.rippleDelete(*tl.seq, {second[0]->id}).ok());
        const auto& m = tl.seq->markers;
        ECHECK(m.size() == 3 && m[0].time == T(1) && m[1].time == (on ? T(2) : T(3)) && m[2].time == (on ? T(3) : T(5)));
        ECHECK(tl.ed.undo() && tl.dump() == before);
        ECHECK(tl.ed.insertEdit(*tl.seq, {media(), T(0), T(1)}, T(2), tl.v1->id, tl.a1->id).ok());
        ECHECK(tl.seq->markers[2].time == (on ? T(6) : T(5)) && tl.seq->markers[0].time == T(1));
    }
}

ETEST(edit_merge_clips_is_one_step_and_one_clip_after_it) {
    if (media().empty()) return;
    TL tl;
    const auto shot = tl.pair(T(1), T(0), T(3));
    const auto sound = tl.ed.addMediaClip(*tl.seq, tl.a2->id, media(), T(4), T(0), T(3));
    ECHECK(shot.size() == 2 && sound.ok());
    if (shot.size() != 2 || !sound) return;
    const std::string before = tl.dump();
    const auto r = tl.ed.mergeClips(*tl.seq, {sound.value()->id, shot[0]->id}, Editor::SyncPoint::ClipStart, true);
    ECHECK(r.ok() && r.value().size() == 2);
    ECHECK(tl.a1->clips.empty());  // the camera's own sound went
    ECHECK(tl.on(tl.a2, 0)->start == T(1) && tl.on(tl.a2, 0)->linkGroup == tl.on(tl.v1, 0)->linkGroup && tl.on(tl.a2, 0)->linkGroup != 0);
    ECHECK(tl.ed.undo() && tl.dump() == before);
    ECHECK(!tl.ed.mergeClips(*tl.seq, {shot[0]->id, shot[1]->id}, Editor::SyncPoint::ClipStart, false).ok());
}

ETEST(edit_a_clip_is_cut_at_many_places_in_one_step) {
    if (media().empty()) return;
    TL tl;
    const auto pair = tl.pair(T(1), T(0), T(4));
    ECHECK(pair.size() == 2);
    if (pair.size() != 2) return;
    const std::string before = tl.dump();
    const auto r = tl.ed.cutClipAt(*tl.seq, pair[0]->id, {T(3), T(2), T(3), T(9), T(1)});
    ECHECK(r.ok() && r.value() == 2);
    ECHECK(tl.v1->clips.size() == 3 && tl.a1->clips.size() == 3);
    ECHECK(tl.on(tl.v1, 1)->start == T(2) && tl.on(tl.v1, 1)->sourceIn == T(1) && tl.on(tl.v1, 0)->id == pair[0]->id);
    ECHECK(tl.on(tl.v1, 2)->linkGroup == tl.on(tl.a1, 2)->linkGroup && tl.on(tl.v1, 2)->linkGroup != tl.on(tl.v1, 0)->linkGroup);
    ECHECK(tl.ed.undo() && tl.dump() == before);
}

ETEST(edit_sequence_settings_change_and_come_back) {
    if (media().empty()) return;
    TL tl;
    const auto c = tl.pair(T(1), T(0), T(2));
    ECHECK(c.size() == 2);
    if (c.size() != 2) return;
    ECHECK(tl.ed.modifyClip(*tl.seq, c[0]->id, "Move", [](Clip& k) {
        k.motion.position.setKeyframe(T(0), Vec2{8, 4});
        k.motion.position.setKeyframe(T(1), Vec2{16, 2});
    }).ok());
    const std::string before = tl.dump();
    ECHECK(!tl.ed.setSequenceFormat(*tl.seq, {63, 36, FrameRate{Rational(25)}, 48000}, false).ok());
    ECHECK(tl.ed.setSequenceFormat(*tl.seq, {128, 144, FrameRate{Rational(30000, 1001)}, 44100}, true).ok());
    ECHECK(tl.seq->width == 128 && tl.seq->height == 144 && tl.seq->frameRate.fps == Rational(30000, 1001) && tl.seq->audioFormat.sampleRate == 44100);
    const Vec2 p = tl.on(tl.v1, 0)->motion.position.valueAt(T(1));
    ECHECK(p.x == 32 && p.y == 8 && tl.on(tl.v1, 0)->start == T(1));
    ECHECK(tl.ed.undo() && tl.dump() == before);
    ECHECK(tl.ed.redo() && tl.on(tl.v1, 0)->motion.position.valueAt(T(0)).x == 16);
}

ETEST(edit_subclips_and_media_made_offline) {
    if (media().empty()) return;
    TL tl;
    ECHECK(tl.ed.importMedia({media()}).ok());
    const std::string path = tl.project->panel.items.front().path;
    const auto id = tl.ed.addSubclip(path, "Part", T(1), T(3));
    ECHECK(id.ok() && !tl.ed.addSubclip(path, "Too long", T(1), T(30)).ok() && !tl.ed.addSubclip(path, "", T(1), T(2)).ok());
    if (!id) return;
    ECHECK(tl.project->panel.findPath(path)->isSubclip() == false);
    ECHECK(tl.ed.editSubclip(id.value(), "Part 2", T(2), T(4), false).ok());
    const auto read = Project::fromJson(tl.project->toJson());
    ECHECK(read.ok());
    const MediaItem* back = read ? read.value()->panel.findItem(id.value()) : nullptr;
    ECHECK(back && back->in == T(2) && back->out == T(4) && back->name == "Part 2");
    ECHECK(!tl.ed.editSubclip(id.value(), "Whole", T(0), T(1), true).ok());  // the whole file is there already

    tl.pair(T(0), T(0), T(2));
    ECHECK(tl.project->media.probe(path).ok());
    ECHECK(tl.ed.setMediaOffline({path}, true).ok());
    ECHECK(!tl.project->media.probe(path).ok() && tl.seq->findClip(tl.on(tl.v1, 0)->id).second);
    ECHECK(!Project::fromJson(tl.project->toJson()).value()->media.probe(path).ok());  // it stays offline in the file
    ECHECK(tl.ed.undo() && tl.project->media.probe(path).ok());
    ECHECK(tl.ed.redo() && !tl.project->media.probe(path).ok());
    ECHECK(tl.ed.relinkMedia(path, path).ok() && tl.project->media.probe(path).ok());
}

// The sound of a film as an item of its own, whole or each side apart, in one step; no file is written.
ETEST(edit_sound_items_are_parts_of_the_same_file) {
    if (media().empty()) return;
    TL tl;
    ECHECK(tl.ed.importMedia({media()}).ok());
    auto& items = tl.project->panel.items;
    const ObjectId film = items.front().id;
    const std::string path = items.front().path;
    const auto one = tl.ed.soundItems({film}, false);
    ECHECK(one.ok() && one.value().size() == 1 && items.size() == 2);
    if (!one) return;
    const MediaItem* taken = tl.project->panel.findItem(one.value()[0]);
    ECHECK(taken && taken->soundOnly && taken->channels == 0 && taken->path == path && taken->in == T(0) && taken->out > T(7));
    ECHECK(tl.project->panel.findPath(path) && tl.project->panel.findPath(path)->id == film);  // the film is the film
    const auto two = tl.ed.soundItems({film}, true);
    ECHECK(two.ok() && two.value().size() == 2 && items.size() == 4);
    if (!two) return;
    ECHECK(tl.project->panel.findItem(two.value()[0])->channels == 1 && tl.project->panel.findItem(two.value()[1])->channels == 2);
    ECHECK(!tl.ed.soundItems({two.value()[0]}, true).ok());  // one side has no sides
    ECHECK(!tl.ed.soundItems({}, true).ok() && !tl.ed.soundItems({999}, false).ok() && items.size() == 4);
    const auto read = Project::fromJson(tl.project->toJson());
    ECHECK(read.ok());
    const MediaItem* back = read ? read.value()->panel.findItem(two.value()[1]) : nullptr;
    ECHECK(back && back->soundOnly && back->channels == 2);
    ECHECK(tl.ed.undo() && items.size() == 2 && tl.ed.undo() && items.size() == 1);
}

// Remove Pauses: the pauses are told from the room by the sound itself, and all of them go in one step.
ETEST(pauses_are_found_between_the_words) {
    const auto speech = [](float room, float voice) {  // one second of talk, one of the room, three times over; a click in the second pause
        std::vector<float> v;
        for (int i = 0; i < 600; ++i) v.push_back((i / 100) % 2 == 0 ? voice : room);
        v[350] = voice;
        return v;
    };
    PauseOptions o;
    for (const float room : {0.0f, 0.001f, 0.01f}) {  // silence, a quiet room, a noisy one
        const auto p = pausesIn(speech(room, 0.1f), 0.01, o);
        ECHECK(p.size() == 3);
        if (p.size() != 3) continue;
        ECHECK(std::fabs(p[0].first - 1.15) < 1e-6 && std::fabs(p[0].second - 1.85) < 1e-6);
        ECHECK(std::fabs(p[1].first - 3.15) < 1e-6 && std::fabs(p[1].second - 3.85) < 1e-6);  // the click did not end it
        ECHECK(std::fabs(p[2].second - 6.0) < 1e-6);  // nothing to lead into at the end
    }
    ECHECK(pausesIn(std::vector<float>(500, 0.1f), 0.01, o).empty());  // one level throughout
    ECHECK(pausesIn({}, 0.01, o).empty());
    o.shortest = 1.5;
    ECHECK(pausesIn(speech(0.001f, 0.1f), 0.01, o).empty());
    o.shortest = 0.5;
    o.below = -10;  // quieter than this is all of it
    ECHECK(pausesIn(speech(0.001f, 0.1f), 0.01, o).size() == 1);
}

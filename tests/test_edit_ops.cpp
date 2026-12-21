// Premiere-style editing: linked clips, ripple / roll / slip / slide, ripple delete, gaps, insert / overwrite,
// lift / extract; every edit is checked and undoable as one step.
#include <cstdio>
#include <filesystem>
#include <functional>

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

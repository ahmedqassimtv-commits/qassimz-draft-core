// Markers, Paste / Remove Attributes, Replace, relink, snapping, Match Frame.
#include <cstdio>
#include <filesystem>
#include <functional>

#include "qd/image/ImageOps.h"
#include "qd/project/Project.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
Time T(int64_t n, int64_t d = 1) { return Rational(n, d); }

std::string clipFile(const std::string& name, int frames) {
    const auto p = fs::temp_directory_path() / name;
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
    if (!wr) return {};
    for (int i = 0; i < frames; ++i) {
        if (!wr.value()->writeVideo(ops::solid(64, 36, Color(0.5f, 0.2f, float(i) / float(frames), 1)))) return {};
        if (!wr.value()->writeAudio(AudioBuffer(1920, 2))) return {};
    }
    if (!wr.value()->finish()) return {};
    return p.string();
}

struct TL {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    TrackPtr v1, v2, a1;
    TL() {
        seq = project->addSequence("S", 64, 36, FrameRate{Rational(25)});
        v1 = ed.addTrack(*seq, TrackType::Video).value();
        v2 = ed.addTrack(*seq, TrackType::Video).value();
        a1 = ed.addTrack(*seq, TrackType::Audio).value();
    }
};
} // namespace

MTEST(edit_markers_on_sequence_and_clips) {
    TL tl;
    Marker m;
    m.time = T(2);
    m.name = "Opening";
    m.color = "red";
    m.type = Marker::Type::Chapter;
    auto id = tl.ed.addMarker(*tl.seq, 0, m);
    MCHECK(id.ok() && tl.seq->markers.size() == 1 && tl.seq->markers[0].name == "Opening");
    Marker early;
    early.time = T(1);
    early.duration = T(1, 2);
    early.comment = "تعليق بالعربي";
    MCHECK(tl.ed.addMarker(*tl.seq, 0, early).ok());
    MCHECK(tl.seq->markers.size() == 2 && tl.seq->markers[0].time == T(1));  // kept in time order
    Marker bad = m;
    bad.color = "pink";
    MCHECK(!tl.ed.addMarker(*tl.seq, 0, bad).ok());
    Marker moved = tl.seq->markers[1];
    moved.time = T(1, 2);
    MCHECK(tl.ed.updateMarker(*tl.seq, 0, moved).ok() && tl.seq->markers[0].name == "Opening");
    // Saved and loaded with the project, Arabic included.
    auto back = Project::fromJson(tl.project->toJson());
    MCHECK(back.ok() && back.value()->sequences[0]->markers.size() == 2);
    if (back) {
        const auto& ms = back.value()->sequences[0]->markers;
        MCHECK(ms[0].type == Marker::Type::Chapter && ms[0].color == "red" && ms[1].comment == "تعليق بالعربي" && ms[1].duration == T(1, 2));
    }
    MCHECK(tl.ed.removeMarker(*tl.seq, 0, id.value()).ok() && tl.seq->markers.size() == 1);
    MCHECK(tl.ed.undo() && tl.seq->markers.size() == 2);  // marker edits undo like any edit
    MCHECK(tl.ed.undo() && tl.seq->markers[0].time == T(1));

    // Clip markers live in source time: a slip moves the clip's picture and its markers together.
    const std::string src = clipFile("qd_markers_media.avi", 200);
    if (src.empty()) return;
    auto c = tl.ed.addMediaClipLinked(*tl.seq, tl.v1->id, tl.a1->id, src, T(0), T(1), T(2));
    MCHECK(c.ok());
    if (!c) return;
    Marker cm;
    cm.time = T(2);  // source second 2 = timeline second 1
    MCHECK(tl.ed.addMarker(*tl.seq, c.value()[0]->id, cm).ok());
    MCHECK(tl.ed.slipClip(*tl.seq, c.value()[0]->id, T(1, 2)).ok());
    auto clip = tl.seq->findClip(c.value()[0]->id).second;
    MCHECK(clip->markers.size() == 1 && clip->markers[0].time == T(2));
}

MTEST(edit_paste_and_remove_attributes) {
    const std::string src = clipFile("qd_markers_media.avi", 200);
    if (src.empty()) return;
    TL tl;
    tl.ed.setLinkedSelection(false);
    auto a = tl.ed.addMediaClip(*tl.seq, tl.v1->id, src, T(0), T(0), T(2)).value();
    auto b = tl.ed.addMediaClip(*tl.seq, tl.v1->id, src, T(2), T(2), T(2)).value();
    auto c = tl.ed.addMediaClip(*tl.seq, tl.v1->id, src, T(4), T(4), T(2)).value();
    MCHECK(tl.ed.modifyClip(*tl.seq, a->id, "look", [](Clip& x) {
        x.motion.scale.set(Vec2{0.5f, 0.5f});
        x.motion.opacity.set(0.4f);
        x.volumeDb.set(-6.0f);
    }).ok());
    auto fx = tl.ed.addEffect(*tl.seq, a->id, "filter.blur");
    MCHECK(fx.ok());
    MCHECK(tl.ed.pasteAttributes(*tl.seq, a->id, {b->id, c->id}, Editor::AttrMotion | Editor::AttrEffects).ok());
    auto B = tl.seq->findClip(b->id).second, C = tl.seq->findClip(c->id).second, A = tl.seq->findClip(a->id).second;
    MCHECK(B->motion.scale.valueAt(T(0)).x == 0.5f && B->effects.size() == 1);
    MCHECK(B->motion.opacity.valueAt(T(0)) == 1.0f && B->volumeDb.valueAt(T(0)) == 0.0f);  // not asked for
    // Each target has its own effect (changing one leaves the others alone).
    MCHECK(B->effects[0] != A->effects[0] && B->effects[0] != C->effects[0] && B->effects[0]->id() != C->effects[0]->id());
    MCHECK(tl.ed.pasteAttributes(*tl.seq, a->id, {b->id}, Editor::AttrEffects).ok());
    B = tl.seq->findClip(b->id).second;
    MCHECK(B->effects.size() == 2 && B->effects[0]->id() != B->effects[1]->id());
    MCHECK(tl.ed.removeAttributes(*tl.seq, {b->id}, Editor::AttrEffects | Editor::AttrMotion).ok());
    B = tl.seq->findClip(b->id).second;
    MCHECK(B->effects.empty() && B->motion.scale.valueAt(T(0)).x == 1.0f);
}

MTEST(edit_replace_relink_snap_match_frame) {
    const std::string src = clipFile("qd_markers_media.avi", 200);   // 8 s
    const std::string other = clipFile("qd_markers_other.avi", 75);  // 3 s
    if (src.empty() || other.empty()) return;
    TL tl;
    auto pair = tl.ed.addMediaClipLinked(*tl.seq, tl.v1->id, tl.a1->id, src, T(1), T(2), T(2));
    MCHECK(pair.ok());
    if (!pair) return;
    const ObjectId v = pair.value()[0]->id;
    // Match Frame: timeline frame 38 (1.52 s) shows source 2.52 s of src.
    auto mf = matchFrame(*tl.seq, T(38, 25));
    MCHECK(mf && mf->clip == v && mf->path == src && mf->sourceTime == T(63, 25));
    MCHECK(!matchFrame(*tl.seq, T(5)));  // nothing there
    // Another clip above it: the one on top, or the one on the highest of the tracks that are asked for.
    const TrackPtr above = tl.ed.addTrack(*tl.seq, TrackType::Video).value();
    auto over = tl.ed.addMediaClip(*tl.seq, above->id, other, T(1), T(0), T(2));
    MCHECK(over.ok());
    MCHECK(matchFrame(*tl.seq, T(38, 25)) && matchFrame(*tl.seq, T(38, 25))->path == other);
    MCHECK(matchFrame(*tl.seq, T(38, 25), {tl.v1->id}) && matchFrame(*tl.seq, T(38, 25), {tl.v1->id})->clip == v);
    MCHECK(matchFrame(*tl.seq, T(38, 25), {tl.v1->id, above->id}) && matchFrame(*tl.seq, T(38, 25), {tl.v1->id, above->id})->path == other);
    MCHECK(!matchFrame(*tl.seq, T(5), {tl.v1->id}));
    MCHECK(matchFrame(*tl.seq, T(38, 25), {tl.a1->id}) && matchFrame(*tl.seq, T(38, 25), {tl.a1->id})->clip == pair.value()[1]->id);
    MCHECK(tl.ed.undo() && tl.ed.undo());
    auto rev = reverseMatchFrame(*tl.seq, src, T(63, 25));
    MCHECK(rev.size() == 2 && rev[0].second == T(38, 25));  // video and audio both show it
    // Snapping: clip edges, markers and the playhead.
    Marker m;
    m.time = T(5, 2);
    MCHECK(tl.ed.addMarker(*tl.seq, 0, m).ok());
    SnapOptions so;
    so.playhead = T(4);
    MCHECK(snapTime(*tl.seq, T(26, 10), T(1, 5), so) == T(5, 2));    // the marker
    MCHECK(snapTime(*tl.seq, T(31, 10), T(1, 5), so) == T(3));       // the clip's end
    MCHECK(snapTime(*tl.seq, T(39, 10), T(1, 5), so) == T(4));       // the playhead
    MCHECK(!snapTime(*tl.seq, T(35, 10), T(1, 5), so));              // nothing close
    so.exclude = v;
    so.markers = false;
    auto pts = snapPoints(*tl.seq, so);
    MCHECK(std::count(pts.begin(), pts.end(), T(3)) == 1);           // the audio clip's end still counts once
    // Replace With Clip: same place and length, another source; too short a source is refused.
    MCHECK(tl.ed.replaceClipSource(*tl.seq, v, other, T(1)).ok());
    auto rc = tl.seq->findClip(v).second;
    MCHECK(rc->mediaPath == other && rc->start == T(1) && rc->duration == T(2) && rc->sourceIn == T(1));
    MCHECK(!tl.ed.replaceClipSource(*tl.seq, v, other, T(2)).ok());  // 2 + 2 > 3 s
    // Relink to a file too short for what the audio clip uses (source 2..4 s of a 3 s file): refused whole.
    auto shortRelink = tl.ed.relinkMedia(src, other);
    MCHECK(!shortRelink.ok() && tl.seq->findClip(pair.value()[1]->id).second->mediaPath == src);
    // Relink the video back to the long file: every clip reading `other` now reads src.
    auto n = tl.ed.relinkMedia(other, src);
    MCHECK(n.ok() && n.value() == 1 && tl.seq->findClip(v).second->mediaPath == src);
}

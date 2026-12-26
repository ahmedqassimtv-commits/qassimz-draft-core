#pragma once
// Draft Core engine (EffectDraft Suite) - project, media pool, undo/redo and the Editor facade.
// The UI never mutates the model directly: every edit goes through Editor, which records
// an undoable Command. This is what makes unlimited undo/redo and autosave reliable.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <vector>

#include "qd/media/MadeMedia.h"
#include "qd/media/Interpretation.h"
#include "qd/core/Signal.h"
#include "qd/project/ProjectPanel.h"
#include "qd/timeline/Timeline.h"

namespace qd {

// Shared, thread-safe cache of open media readers (one per file). Whoever asks for one holds it: an undo, a changed file
// or clear() may let go of it here while playback still reads from it.
class MediaPool {
public:
    // Reader for `path`, or for its proxy when proxies are switched on and one exists.
    Result<std::shared_ptr<MediaReader>> reader(const std::string& path);
    // Always the original file (export, probing real duration/format).
    Result<std::shared_ptr<MediaReader>> originalReader(const std::string& path);
    Result<MediaInfo> probe(const std::string& path);
    // A reader of its own for work beside the project (a scan, a measurement), giving the file as the project reads it.
    Result<std::unique_ptr<MediaReader>> openOwn(const std::string& path) const;
    void clear();

    // Proxies: small, edit-friendly copies used for playback (like Premiere's "Toggle Proxies").
    void setProxy(const std::string& original, const std::string& proxy);
    void removeProxy(const std::string& original);
    std::string proxyFor(const std::string& original) const;
    std::map<std::string, std::string> proxies() const;
    // Files that are not to be read although they may be there (Make Offline).
    void setOffline(std::set<std::string> paths);
    bool isOffline(const std::string& path) const;
    // Files read as something else than they say (Interpret Footage). Opens every file again: call it as refresh().
    void setInterpretations(std::map<std::string, Interpretation> how);
    // Opens again, when next asked for, every file that changed on disk since it was opened, and every one that could
    // not be opened. Nothing may be reading: call it with the project's lock held for writing. Returns how many.
    size_t refresh();

    void setUseProxies(bool on) { m_useProxies = on; }
    bool useProxies() const { return m_useProxies; }

private:
    Result<std::shared_ptr<MediaReader>> open(const std::string& path, const std::string& standsFor = {});  // standsFor: a proxy's original
    mutable std::mutex m_mutex;
    struct Open {
        std::shared_ptr<MediaReader> reader;
        std::filesystem::file_time_type changed;
        std::uintmax_t bytes = 0;
        std::string path;
    };
    std::map<std::string, Open> m_readers;
    std::set<std::string> m_offline;
    std::map<std::string, Interpretation> m_interpret;
    std::map<std::string, std::string> m_proxies;
    std::atomic<bool> m_useProxies{false};
};

// ---- proxies (small edit-friendly copies of heavy media; export always reads the originals)
// What a proxy is encoded as:
//   "h264"   H.264 .mp4, short GOP (keyframe every half second); on the GPU encoder when there is one. Smallest.
//   "prores" ProRes 422 Proxy .mov (all intra frames): bigger files, the lightest to decode and scrub.
//   "dnxhr"  DNxHR LB .mov (all intra frames): like ProRes Proxy, common in Avid/Resolve workflows.
//   "hevc"   H.265 .mp4: the same size as H.264 at half the bitrate, for a machine that decodes it. Offered only
//            where this build can actually encode H.265 here - a hardware encoder that opened, or the separate GPL
//            encoder process - because its software encoder (libx265) is GPL and a closed build may not carry it.
struct ProxyFormat {
    int height = 540;            // frame height; the width keeps the source's aspect ratio
    std::string codec = "h264";
    bool operator==(const ProxyFormat&) const = default;
};
// The choices offered to the user (Premiere's ingest presets): every codec at 540p, 720p and 1080p.
struct ProxyPreset {
    std::string id;     // "h264-720", "prores-540", ...
    std::string name;   // "H.264 720p"
    ProxyFormat format;
};
const std::vector<ProxyPreset>& proxyPresets();
const ProxyPreset* findProxyPreset(const std::string& id);
bool validProxyCodec(const std::string& codec);
// Why this machine cannot write a proxy in `codec` ("" when it can), and whether it would use a hardware encoder.
// The same sentence the export matrix gives for that coding: one function answers for both.
std::string proxyCodecUnavailable(const std::string& codec, bool* hardware);

// Transcodes `source` to a proxy in `outDir`. Returns the proxy path.
// Written as <name>.part.<ext> and renamed when complete, so a cancelled or crashed job never leaves a
// file that looks finished. `cancel` (optional) stops it between frames.
Result<std::string> createProxy(const std::string& source, const std::string& outDir, const ProxyFormat& format,
                                std::function<void(double)> onProgress = {}, const std::atomic<bool>* cancel = nullptr);
inline Result<std::string> createProxy(const std::string& source, const std::string& outDir, int height = 540,
                                       std::function<void(double)> onProgress = {}, const std::atomic<bool>* cancel = nullptr) {
    return createProxy(source, outDir, ProxyFormat{height, "h264"}, std::move(onProgress), cancel);
}
// The same, written to exactly `outPath` (its extension must suit the codec: .mp4 for H.264, .mov otherwise).
Result<std::string> createProxyFile(const std::string& source, const std::string& outPath, const ProxyFormat& format,
                                    std::function<void(double)> onProgress = {}, const std::atomic<bool>* cancel = nullptr);
// Where createProxy puts the proxy of `source` in `outDir`: <stem>_<hash of the full path>_proxy_<h>p[_codec].<ext>,
// so files with the same name in different folders never share a proxy, and each format has its own file.
std::string proxyPathFor(const std::string& source, const std::string& outDir, const ProxyFormat& format = {});
// proxyPathFor, or the first free numbered name beside it (_2, _3...) when that file exists: a new proxy never
// replaces a file that may be open (Windows cannot replace an open file; playback may be reading it).
std::string freshProxyPathFor(const std::string& source, const std::string& outDir, const ProxyFormat& format);

// Can `proxy` stand in for `original` (a proxy made outside Draft, Premiere's "Attach Proxies")? Like Premiere:
// the same frame rate, the same length (within one frame), the same picture shape (within 1%), and audio when
// the original has audio. Size and codec may differ.
Result<void> checkProxyMatches(const MediaInfo& original, const MediaInfo& proxy);
// Checks the pair, then attaches it in the pool. Use MediaPool::removeProxy to detach.
Result<void> attachProxy(MediaPool& pool, const std::string& original, const std::string& proxy);

class Project;
class Renderer;
class RenderCache;
class AudioPreview;
class Sequence;

// ---- snapping and match frame (queries; they change nothing)
struct SnapOptions {
    std::optional<Time> playhead;  // snap to the playhead too
    ObjectId exclude = 0;          // the clip being dragged (its own edges do not count)
    std::set<ObjectId> moving{};   // or all of them, when several go together
    bool clipEdges = true;
    bool markers = true;           // sequence markers (start and end of ranged ones)
};
// Every snap point of the sequence, sorted, without repeats.
std::vector<Time> snapPoints(const Sequence& seq, const SnapOptions& opts = {});
// The snap point nearest to t within tolerance, if any.
std::optional<Time> snapTime(const Sequence& seq, Time t, Time tolerance, const SnapOptions& opts = {});
// Match Frame: the topmost visible media clip at t and the source frame it shows.
struct MatchedFrame {
    ObjectId track = 0, clip = 0;
    std::string path;
    Time sourceTime;
};
std::optional<MatchedFrame> matchFrame(const Sequence& seq, Time t);
// Reverse Match Frame: where the sequence shows this source frame (clip id and timeline time), earliest first.
std::vector<std::pair<ObjectId, Time>> reverseMatchFrame(const Sequence& seq, const std::string& path, Time sourceTime);

// Opens other Draft documents on demand for linked clips. Reloads a document automatically
// when its file changes on disk (the other app saved), so links are always live.
// Live Link (stage 7): every document save through this engine bumps that document's revision, a number that
// only goes up. A linked document is reloaded when its revision or its modification time moved, so two saves
// inside the file system's timestamp resolution are both seen (the time alone covers saves by other processes).
// `generation` counts reloads; frame caches key on it, so a reload never serves a frame of the old version.
class LinkedDocuments {
public:
    struct Doc {
        std::shared_ptr<Project> project;
        std::shared_ptr<Renderer> renderer;
        int64_t mtime = 0;
        uint64_t revision = 0;    // the saved revision this copy was loaded at
        uint64_t generation = 0;  // 1 on first load, +1 on every reload
    };
    Result<Doc*> open(const std::string& path);
    void clear();
    // Called after a document is written (Project::save, savePackage). Returns the new revision.
    static uint64_t noteSaved(const std::string& path);
    static uint64_t savedRevision(const std::string& path);  // 0 = never saved by this process
private:
    std::mutex m_mutex;
    std::map<std::string, Doc> m_docs;
};

class Project {
public:
    std::string name = "Untitled";
    std::vector<SequencePtr> sequences;
    MediaPool media;
    ProjectPanel panel;  // the Project panel: imported media and bins (edit through Editor)
    // Edits take this exclusively (through the undo stack); renders and playback take it shared,
    // so the timeline never changes under a frame that is being drawn.
    mutable std::shared_mutex lock;
    LinkedDocuments linked;
    int linkDepth = 0; // guards against A links B links A
    // The sequence the person was last working in, saved with the file so it opens where they left it. 0 means
    // nothing was recorded: a file written before this was saved, or a project nobody has switched in yet.
    ObjectId activeSequence = 0;
    // Effects that belong to a file and are seen wherever it is used (Sequence::sources).
    TrackPtr sources = std::make_shared<Track>();
    ClipPtr sourceClip(const std::string& path);  // the one that holds them for a file, made when there is none
    // Disk render cache (preview files): renderers read green frames from it. Not saved with the project;
    // null = off. Usually one RenderCache shared by every open project.
    std::shared_ptr<RenderCache> renderCache;
    // Sound mixed ahead of time (Render Audio); null until something is. Not saved with the project.
    std::shared_ptr<AudioPreview> audioPreview;

    SequencePtr addSequence(const std::string& name, int width, int height, FrameRate rate);
    SequencePtr findSequence(ObjectId id) const;
    // Index of the sequence to open: the recorded one when the file still has it, else the first sequence that
    // holds a clip, else the first. -1 for a project with no sequence at all.
    int sequenceToOpen() const;
    // True if `outer` shows `target` through nested clips (directly or deeper). Used to refuse cycles.
    bool sequenceUses(const Sequence& outer, ObjectId target) const;

    Json toJson() const;
    Result<void> save(const std::string& path) const;
    static Result<std::shared_ptr<Project>> load(const std::string& path);
    static Result<std::shared_ptr<Project>> fromJson(const Json& j);
};

using ProjectPtr = std::shared_ptr<Project>;

// ---------------------------------------------------------------- undo / redo
class Command {
public:
    virtual ~Command() = default;
    virtual std::string name() const = 0;
    virtual Result<void> redo() = 0; // apply
    virtual void undo() = 0;
};

class UndoStack {
public:
    Result<void> push(std::unique_ptr<Command> cmd); // executes then records
    bool canUndo() const { return m_index > 0; }
    bool canRedo() const { return m_index < m_commands.size(); }
    bool undo();
    bool redo();
    std::string undoName() const { return canUndo() ? m_commands[m_index - 1]->name() : ""; }
    std::string redoName() const { return canRedo() ? m_commands[m_index]->name() : ""; }
    void clear() { m_commands.clear(); m_index = 0; m_grouped = 0; }
    // Everything pushed between open and close becomes one step with one name ("" keeps the first step's own). Groups
    // may lie inside each other; the outermost makes the step. A group in which nothing was pushed leaves nothing.
    void openGroup() { if (m_depth++ == 0) m_grouped = 0; }
    void closeGroup(const std::string& label = {});
    void dropGroup();  // what the open group holds is undone and forgotten: Cancel
    void setLock(std::shared_mutex* l) { m_lock = l; }
    size_t size() const { return m_commands.size(); }
    // History panel: every step's name, oldest first, and how many of them are done (the rest can be redone).
    std::vector<std::string> names() const {
        std::vector<std::string> out;
        out.reserve(m_commands.size());
        for (const auto& c : m_commands) out.push_back(c->name());
        return out;
    }
    size_t index() const { return m_index; }
    Signal<> changed;

private:
    std::vector<std::unique_ptr<Command>> m_commands;
    size_t m_index = 0;
    size_t m_limit = 1000;
    size_t m_grouped = 0;  // steps made since the group was opened
    int m_depth = 0;
    std::shared_mutex* m_lock = nullptr;
};

// What an import did: new items, files already in the project (their existing items), files it refused.
struct ImportReport {
    std::vector<ObjectId> imported;
    std::vector<ObjectId> existing;
    struct Failure { std::string path, reason; };
    std::vector<Failure> failed;
};

// ---------------------------------------------------------------- Editor facade
class Editor {
public:
    explicit Editor(ProjectPtr project);

    Project& project() { return *m_project; }
    UndoStack& history() { return m_history; }

    // Tracks
    Result<TrackPtr> addTrack(Sequence& seq, TrackType type, const std::string& name = {});
    Result<void> removeTrack(Sequence& seq, ObjectId trackId);  // refuses a track that still holds clips
    // Audio Track Mixer: `apply` changes what the strips are set to (levels, effects, outputs, sends, the submixes
    // themselves), never a clip. One undo step.
    Result<void> editMixer(Sequence& seq, const std::string& label, std::function<Result<void>()> apply);
    Result<TrackPtr> addSubmix(Sequence& seq, const std::string& name = {});
    Result<void> removeSubmix(Sequence& seq, ObjectId submix);  // what played into it plays into the mix
    Result<void> routeStrip(Sequence& seq, ObjectId strip, ObjectId to);  // to a submix, or 0: the mix; refuses a ring
    // The strip's send number `index`: another one in its place, a new one at the end, or none (to = 0).
    Result<void> setSend(Sequence& seq, ObjectId strip, std::size_t index, const Send& send);
    // Clips
    Result<ClipPtr> addMediaClip(Sequence& seq, ObjectId trackId, const std::string& path, Time start,
                                 Time sourceIn = {}, std::optional<Time> duration = std::nullopt);
    Result<ClipPtr> addGeneratorClip(Sequence& seq, ObjectId trackId, std::shared_ptr<NodeGraph> graph,
                                     Time start, Time duration, const std::string& name = "Generator");
    // Adjustment layer: no picture of its own. Its effect chain is applied to the composite of the video tracks
    // below it, inside its own time range, so one clip grades everything underneath it.
    Result<ClipPtr> addAdjustmentClip(Sequence& seq, ObjectId trackId, Time start, Time duration,
                                      const std::string& name = "Adjustment Layer");
    // Essential Graphics template clip: instantiates a GraphicsTemplate with editable slots (undoable).
    Result<ClipPtr> addTemplateClip(Sequence& seq, ObjectId trackId, const std::string& templateIdOrJson,
                                    const Json& overrides, Time start, double duration = 0.0);
    // Updates one or more editable slots on an existing template clip (undoable; refuses overlap on grow).
    Result<void> updateTemplateClipSlots(Sequence& seq, ObjectId clipId, const Json& overrides);
    // A copy of a clip onto another sequence's track: the same clip, its source, its effects and its speed, so a
    // multicam angle is the clip the user cut and not a re-import of the file it came from.
    Result<ClipPtr> addClipCopy(Sequence& seq, ObjectId trackId, const Clip& source, Time start,
                                std::optional<Time> duration = std::nullopt);
    // Draft Link: place a live sequence/composition from another document on a track.
    Result<ClipPtr> addLinkedClip(Sequence& seq, ObjectId trackId, const std::string& documentPath,
                                  ObjectId linkedSequence, Time start, std::optional<Time> duration = std::nullopt);
    // Nested sequence: place another sequence of this project on a track (refuses cycles).
    Result<ClipPtr> addNestedClip(Sequence& seq, ObjectId trackId, ObjectId nestedSequence, Time start,
                                  std::optional<Time> duration = std::nullopt);
    // A second sequence with everything the first holds and ids of its own; undo takes it out again.
    Result<SequencePtr> duplicateSequence(const Sequence& seq, const std::string& name = {});
    // Premiere's "Nest": move the clips into a new sequence (same format, transparent background)
    // and put one nested clip in their place, on the lowest of their tracks. One undo step.
    Result<ClipPtr> nestClips(Sequence& seq, const std::vector<ObjectId>& clipIds, const std::string& name = {});
    // Speed/Duration: keeps the source range, so the duration becomes sourceSpan / speed.
    // ripple: shift the later clips on the same track by the change instead of refusing an overlap.
    Result<void> setClipSpeed(Sequence& seq, ObjectId clipId, Rational speed, bool reverse = false,
                              bool maintainPitch = true, bool ripple = false);
    // Time remapping (keyframed speed); an empty curve removes it. The clip's duration is unchanged.
    // The same with the length the clip then has, for it and the sound that came with it: up to the next clip, or moving
    // everything after it along (ripple).
    Result<void> setSpeedKeys(Sequence& seq, ObjectId clip, TimeRemapCurve curve, Time duration, bool ripple);
    Result<void> setTimeRemap(Sequence& seq, ObjectId clipId, TimeRemapCurve curve);
    // Premiere's "Insert Frame Hold Segment": freeze the frame at `at` for `length`; the clip gets longer.
    Result<void> insertFrameHold(Sequence& seq, ObjectId clipId, Time at, Time length, bool ripple = false);
    // Rate Stretch tool: new duration for the same source range (speed follows).
    Result<void> rateStretchClip(Sequence& seq, ObjectId clipId, Time newDuration);
    Result<void> removeClip(Sequence& seq, ObjectId clipId);
    Result<void> moveClip(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrack = 0);
    // A move that lands on what is already there: the covered span of the destination is overwritten, split where the
    // moved clip starts and ends inside it, and nothing else moves. One undo step, like every other edit here.
    Result<void> moveOverwrite(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrack = 0);
    // The same for several clips at once, as one edit and one undo step: they all leave their places first, so clips
    // that travel together never cover each other, and clips linked to them come along. `copy` leaves the clips where
    // they are and puts copies there. Returns the clips now standing in the new places, in the order asked for.
    struct Placement {
        ObjectId clip = 0;
        Time start;
        ObjectId track = 0;  // 0 = the track it is on
    };
    // How they leave and how they land. `insert`: what is there from the first new start on makes room instead of being
    // covered. `close`: the hole they leave closes, on their own tracks and on every sync-locked track that has nothing
    // in it. `ownTracks`: both of those touch only the tracks the clips leave and land on (swapping clips about).
    struct PlaceHow {
        bool insert = false, close = false, ownTracks = false;
    };
    Result<std::vector<ObjectId>> placeClips(Sequence& seq, std::vector<Placement> places, bool copy, PlaceHow how);
    Result<std::vector<ObjectId>> placeClips(Sequence& seq, std::vector<Placement> places, bool copy) {
        return placeClips(seq, std::move(places), copy, PlaceHow{});
    }
    // Trim: change in/out by moving edges (ripple not applied).
    Result<void> trimClip(Sequence& seq, ObjectId clipId, Time newStart, Time newDuration);
    // Razor: split clip at timeline time t; returns new right-hand clip.
    Result<ClipPtr> splitClip(Sequence& seq, ObjectId clipId, Time t);
    // Effects
    Result<NodePtr> addEffect(Sequence& seq, ObjectId clipId, const std::string& effectType);
    Result<void> removeEffect(Sequence& seq, ObjectId clipId, ObjectId effectId);
    // Generic edit of any clip state (motion, volume, keyframes, transition...).
    Result<void> modifyClip(Sequence& seq, ObjectId clipId, const std::string& label,
                            const std::function<void(Clip&)>& change);

    // ---- Premiere-style editing (EditOps.cpp)
    // Every edit below is one undo step; it is applied and then checked (no overlaps, no clip past its media,
    // nothing before 0) and refused whole if anything breaks. Ripple edits also shift sync-locked tracks.
    // Ripple Sequence Markers: with it on, an edit that moves what comes after it moves the sequence markers too. A
    // marker inside a stretch that is taken out stands at the cut.
    // What a picture put on the timeline starts at: fitted to the frame, or in its own size.
    void setNativeSize(bool on) { m_nativeSize = on; }
    void setRippleMarkers(bool on) { m_rippleMarkers = on; }
    bool rippleMarkers() const { return m_rippleMarkers; }
    // Linked selection (Premiere's toggle, on by default): linked clips move, trim, split and delete together.
    void setLinkedSelection(bool on) { m_linkedSelection = on; }
    bool linkedSelection() const { return m_linkedSelection; }
    // A file as Premiere places it: video on `videoTrack`, audio on `audioTrack`, linked. Either track may be
    // 0 to leave that part out; a file without video or audio gives one clip.
    Result<std::vector<ClipPtr>> addMediaClipLinked(Sequence& seq, ObjectId videoTrack, ObjectId audioTrack,
                                                    const std::string& path, Time start, Time sourceIn = {},
                                                    std::optional<Time> duration = std::nullopt);
    Result<void> linkClips(Sequence& seq, const std::vector<ObjectId>& clipIds);
    Result<void> unlinkClips(Sequence& seq, const std::vector<ObjectId>& clipIds);

    enum class Edge { In, Out };
    // Ripple Edit tool: move one edge by delta; the clip keeps its start and everything after follows.
    Result<void> rippleTrim(Sequence& seq, ObjectId clipId, Edge edge, Time delta);
    // Rolling Edit tool: move the cut between this clip and its neighbour on that edge (total length unchanged).
    Result<void> rollEdit(Sequence& seq, ObjectId clipId, Edge edge, Time delta);
    // Slip tool: same place and length, the source window moves by delta (timeline time).
    Result<void> slipClip(Sequence& seq, ObjectId clipId, Time delta);
    // Slide tool: the clip moves by delta; its neighbours' cuts follow so nothing else moves.
    Result<void> slideClip(Sequence& seq, ObjectId clipId, Time delta);
    // Ripple Delete: remove the clips and close their gaps.
    // Several clips (and what is linked to them) removed as one step; the places they had stay empty.
    Result<void> removeClips(Sequence& seq, const std::vector<ObjectId>& clipIds);
    // A clipboard's content: the clips with everything they carry, where they lie to one another, and nothing that
    // depends on the project still holding them - so what was cut, or copied from another sequence, can be put back.
    Json copyClips(const Sequence& seq, const std::vector<ObjectId>& clipIds) const;
    // Puts it at `at`, its lowest video row on `videoTrack` and its first audio row on `audioTrack` (0 = the rows it came
    // from), with tracks added where it needs more. `insert`: what is there makes room instead of being covered.
    Result<std::vector<ObjectId>> pasteClips(Sequence& seq, const Json& clips, Time at, ObjectId videoTrack, ObjectId audioTrack, bool insert);
    // Clips of one group are picked up together. Unlike a link it says nothing about their times: each is trimmed alone.
    Result<void> groupClips(Sequence& seq, const std::vector<ObjectId>& clipIds, bool on);
    // A colour, 1..16, or 0 for none: on clips, or on a track.
    Result<void> labelClips(Sequence& seq, const std::vector<ObjectId>& clipIds, int label);
    // Clips used as adjustment layers, or as themselves again. One made as an adjustment layer has nothing to go back to.
    Result<void> setClipsAdjust(Sequence& seq, const std::vector<ObjectId>& clipIds, bool on);
    Result<void> renameTrack(Sequence& seq, ObjectId trackId, const std::string& name);
    Result<void> labelTrack(Sequence& seq, ObjectId trackId, int label);
    Result<void> renameClip(Sequence& seq, ObjectId clipId, const std::string& name);
    // Tracks with whatever is on them, as one step. One track of each kind always stays.
    Result<void> removeTracks(Sequence& seq, const std::vector<ObjectId>& trackIds);
    Result<void> rippleDelete(Sequence& seq, const std::vector<ObjectId>& clipIds);
    // Ripple Delete on a gap: the gap on `track` at time `at` closes.
    Result<void> closeGap(Sequence& seq, ObjectId trackId, Time at);
    // Multi-camera (board Multicam): the angles are video tracks stacked over the same time. Switching to the
    // angle on `active` at `at` cuts every angle track there and, until the next cut on any angle track (or the
    // end), shows only that angle: its clips are enabled, the other angles' clips disabled. One undo step.
    // cut false: the shot under `at` changes its angle as a whole.
    Result<void> switchAngle(Sequence& seq, const std::vector<ObjectId>& angleTracks, ObjectId active, Time at, bool cut = true);
    // Synchronize (Premiere's Clip > Synchronize): the clips move so they line up with the first one (the
    // reference) by their starts, their ends, their first clip markers, or their sound (cross-correlation of the
    // audio envelopes; the clips must play at normal speed). Linked clips move along. One undo step.
    enum class SyncPoint { ClipStart, ClipEnd, ClipMarker, Audio };
    Result<void> setSoundHabit(Sequence& seq, bool Sequence::* habit, bool on);  // Sequence::softCuts, automationFollows
    // By sound in two steps, so the listening can be done on a thread of its own: where each clip belongs, and the edit
    // that puts them there. The first clip stays; the others may be found by way of each other. drift: a recorder whose
    // clock ran faster or slower is brought to the first one's (a clip with a picture is only moved). Clips that share no
    // sound with any other have found = false and stay where they are; an error when that is all of them.
    struct SoundPlace {
        ObjectId clip = 0;
        Time start;
        double rate = 1;  // how much longer it has to last
        bool found = false;
    };
    Result<std::vector<SoundPlace>> listenTogether(const Sequence& seq, const std::vector<ObjectId>& clipIds, bool drift, const std::function<bool(double)>& tell = {}) const;
    Result<void> placeSounds(Sequence& seq, std::vector<SoundPlace> places);
    Result<void> synchronize(Sequence& seq, const std::vector<ObjectId>& clipIds, SyncPoint by);
    // Frame Hold Options: hold the clip's picture on the frame it shows at timeline time `at` (or release it
    // when `on` is false); holdFilters also stops its effects and motion there. One undo step.
    Result<void> setFrameHold(Sequence& seq, ObjectId clipId, bool on, Time at, bool holdFilters);

    // Merge Clips: one picture and up to sixteen sounds line up with the picture's clip, as in synchronize, and are
    // linked, so they are one clip to the hand from then on. dropOwnSound: the sound that came with the picture goes.
    // Returns the clips that are linked. One undo step.
    Result<std::vector<ObjectId>> mergeClips(Sequence& seq, const std::vector<ObjectId>& clipIds, SyncPoint by, bool dropOwnSound);
    // Cuts a clip, and what is linked to it, at every one of these timeline times that lies inside it. One undo step.
    Result<size_t> cutClipAt(Sequence& seq, ObjectId clipId, std::vector<Time> times);
    // Sequence Settings: the size of the frame, its rate and the sound's. Clips keep their times. scaleMotion: positions
    // and anchor points keep their place in the frame, in proportion, instead of their distance in pixels.
    struct Format {
        int width = 0, height = 0;
        FrameRate frameRate;
        int sampleRate = 48000;
    };
    Result<void> setSequenceFormat(Sequence& seq, const Format& to, bool scaleMotion);
    Result<void> renameSequence(Sequence& seq, const std::string& name);
    // Refused for the last sequence of the project and for one that lies in another.
    Result<void> removeSequence(ObjectId seq);

    // ---- three-point editing: a source range [in, out) placed at `at`
    struct EditSource {
        std::string path;
        Time in, out;
        ObjectId nested = 0;  // another sequence of the project instead of a file; out 0: to its end
    };
    // Insert: everything at `at` on sync-locked tracks moves right (clips there are cut); the source goes in.
    Result<std::vector<ClipPtr>> insertEdit(Sequence& seq, const EditSource& src, Time at, ObjectId videoTrack,
                                            ObjectId audioTrack);
    // Overwrite: the source replaces whatever is on the target tracks in its range.
    Result<std::vector<ClipPtr>> overwriteEdit(Sequence& seq, const EditSource& src, Time at, ObjectId videoTrack,
                                               ObjectId audioTrack);
    // Lift: empty [in, out) on these tracks (a gap stays). Extract: the same, and the gap closes (ripple).
    Result<void> liftRange(Sequence& seq, Time in, Time out, const std::vector<ObjectId>& trackIds);
    Result<void> extractRange(Sequence& seq, Time in, Time out, const std::vector<ObjectId>& trackIds);
    // Many ranges at once on every track that is not locked, taken to whole frames inside them; `close`: the gaps go too.
    // One undo step. How many were taken out.
    Result<int> removeRanges(Sequence& seq, std::vector<std::pair<Time, Time>> ranges, bool close);

    // ---- markers: sequence markers when clipId is 0, else that clip's markers (in its source time)
    Result<ObjectId> addMarker(Sequence& seq, ObjectId clipId, Marker marker);
    Result<void> updateMarker(Sequence& seq, ObjectId clipId, const Marker& marker);  // matched by marker.id
    Result<void> removeMarker(Sequence& seq, ObjectId clipId, ObjectId markerId);

    // ---- Paste Attributes / Remove Attributes (Premiere's dialogs)
    enum Attr : unsigned {
        AttrMotion = 1,        // position, scale, rotation, anchor
        AttrOpacity = 2,       // opacity and blend mode
        AttrEffects = 4,       // video effects
        AttrTimeRemap = 8,
        AttrVolume = 16,       // volume and pan
        AttrAudioEffects = 32,
        AttrAll = 63,
        AttrScaleTimes = 64,   // with the others, when pasting: the keyframes fill the clip as they filled the first one
    };
    // From a clip that was written down (Clip::toJson): an effect preset, kept in a file.
    enum : unsigned { AttrFromEnd = 128 };  // the keyframes stand as far from the clip's end as they stood from the first one's
    Result<void> applyLook(Sequence& seq, const Json& from, const std::vector<ObjectId>& toClips, unsigned what);
    Result<void> pasteAttributes(Sequence& seq, ObjectId fromClip, const std::vector<ObjectId>& toClips, unsigned what);
    Result<void> removeAttributes(Sequence& seq, const std::vector<ObjectId>& clips, unsigned what);

    // ---- Replace
    // Replace With Clip: same place, length, effects and keyframes; another source from sourceIn.
    Result<void> replaceClipSource(Sequence& seq, ObjectId clipId, const std::string& path, Time sourceIn);
    // Replace Footage / relink: every clip of every sequence using oldPath now reads newPath (one undo step per
    // sequence). Returns how many clips changed.
    Result<size_t> relinkMedia(const std::string& oldPath, const std::string& newPath);

    // ---- Project panel (one undo step each)
    // Imports files into `bin` (0 = top level). Each file is probed first; files that cannot be read are
    // reported in `failed` and the rest still import. A file already in the project is not added twice.
    Result<ImportReport> importMedia(const std::vector<std::string>& paths, ObjectId bin = 0);
    // A part [in, out) of a file as an item of its own; the file's whole item gives the bin.
    Result<ObjectId> addMade(MadeItem item, ObjectId bin = 0);  // bars, a matte, a leader...: an item no file holds
    Result<ObjectId> addSubclip(const std::string& path, const std::string& name, Time in, Time out);
    // Its ends and its name. `whole`: it is the whole file again.
    Result<void> editSubclip(ObjectId id, const std::string& name, Time in, Time out, bool whole);
    Result<void> holdSubclip(ObjectId id, bool on);  // Restrict Trims to Subclip
    // Make Offline, and back: the clips stay with everything done to them and show "Media Offline".
    Result<void> setMediaOffline(const std::vector<std::string>& paths, bool offline);
    // Interpret Footage. Clips keep their place and length and begin on the same frame of the file; subclips keep their
    // frames. Refused when a clip would need more of the file than there is at the new rate.
    Result<void> interpretMedia(const std::string& path, const Interpretation& how);
    // New bin; an empty name gives Premiere's "Bin", "Bin 01", "Bin 02"...
    Result<ObjectId> addBin(const std::string& name = {}, ObjectId parent = 0);
    // A bin that shows whatever in the project matches `words`.
    Result<ObjectId> addSearchBin(const std::string& words, ObjectId parent = 0);
    // Where items lie in the freeform view.
    Result<void> placePanelItems(const std::vector<std::pair<ObjectId, std::pair<float, float>>>& places);
    Result<void> renamePanelEntry(ObjectId id, const std::string& name);       // a bin or an item
    Result<void> setPanelLabel(const std::vector<ObjectId>& items, int label);  // 0 = none, 1..16
    Result<void> movePanelEntries(const std::vector<ObjectId>& ids, ObjectId bin);
    // Removes items and bins (a bin with everything in it). Clips already on timelines stay.
    Result<void> removePanelEntries(const std::vector<ObjectId>& ids);

    bool undo() { return m_history.undo(); }
    bool redo() { return m_history.redo(); }

private:
    Result<void> editPanel(const std::string& label, const std::function<Result<void>(ProjectPanel&)>& apply);
    // One undo step over every track of seq: apply, then check the whole timeline; refused whole on error.
    Result<void> edit(Sequence& seq, const std::string& label, std::function<Result<void>()> apply);
    // Linked versions of move / trim / delete / razor (used while linked selection is on).
    Result<void> moveLinked(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrack);
    Result<void> trimLinked(Sequence& seq, ObjectId clipId, Time newStart, Time newDuration);
    Result<void> removeLinked(Sequence& seq, ObjectId clipId);
    Result<ClipPtr> splitLinked(Sequence& seq, ObjectId clipId, Time t);
    Result<std::vector<ClipPtr>> placeSource(Sequence& seq, const EditSource& src, Time at, ObjectId videoTrack,
                                             ObjectId audioTrack, bool insert);

    ProjectPtr m_project;
    UndoStack m_history;
    bool m_linkedSelection = true;
    bool m_rippleMarkers = false;
    bool m_nativeSize = false;
    void sizeNew(const Sequence& seq, Clip& clip);
};

} // namespace qd

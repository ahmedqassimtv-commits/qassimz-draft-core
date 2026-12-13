#pragma once
#include <atomic>
#include <functional>
#include <shared_mutex>
// Draft Core engine (Qassimz Draft) - project, media pool, undo/redo and the Editor facade.
// The UI never mutates the model directly: every edit goes through Editor, which records
// an undoable Command. This is what makes unlimited undo/redo and autosave reliable.
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "qd/core/Signal.h"
#include "qd/timeline/Timeline.h"

namespace qd {

// Shared, thread-safe cache of open media readers (one per file).
class MediaPool {
public:
    // Reader for `path`, or for its proxy when proxies are switched on and one exists.
    Result<MediaReader*> reader(const std::string& path);
    // Always the original file (export, probing real duration/format).
    Result<MediaReader*> originalReader(const std::string& path);
    Result<MediaInfo> probe(const std::string& path);
    void clear();

    // Proxies: small, edit-friendly copies used for playback (like Premiere's "Toggle Proxies").
    void setProxy(const std::string& original, const std::string& proxy);
    void removeProxy(const std::string& original);
    std::string proxyFor(const std::string& original) const;
    std::map<std::string, std::string> proxies() const;
    void setUseProxies(bool on) { m_useProxies = on; }
    bool useProxies() const { return m_useProxies; }

private:
    Result<MediaReader*> open(const std::string& path);
    mutable std::mutex m_mutex;
    std::map<std::string, std::unique_ptr<MediaReader>> m_readers;
    std::map<std::string, std::string> m_proxies;
    std::atomic<bool> m_useProxies{false};
};

// Transcodes `source` to a small H.264 proxy (short GOP, for fast scrubbing) in `outDir`.
// height: proxy frame height (540 = quarter of 4K). Returns the proxy path.
// Written as <name>_proxy.part.mp4 and renamed when complete, so a cancelled or crashed job never leaves a
// file that looks finished. `cancel` (optional) stops it between frames.
Result<std::string> createProxy(const std::string& source, const std::string& outDir, int height = 540,
                                std::function<void(double)> onProgress = {}, const std::atomic<bool>* cancel = nullptr);
// Where createProxy puts the proxy of `source` in `outDir`.
std::string proxyPathFor(const std::string& source, const std::string& outDir);

class Project;
class Renderer;

// Opens other Draft documents on demand for linked clips. Reloads a document automatically
// when its file changes on disk (the other app saved), so links are always live.
class LinkedDocuments {
public:
    struct Doc { std::shared_ptr<Project> project; std::shared_ptr<Renderer> renderer; int64_t mtime = 0; };
    Result<Doc*> open(const std::string& path);
    void clear();
private:
    std::mutex m_mutex;
    std::map<std::string, Doc> m_docs;
};

class Project {
public:
    std::string name = "Untitled";
    std::vector<SequencePtr> sequences;
    MediaPool media;
    // Edits take this exclusively (through the undo stack); renders and playback take it shared,
    // so the timeline never changes under a frame that is being drawn.
    mutable std::shared_mutex lock;
    LinkedDocuments linked;
    int linkDepth = 0; // guards against A links B links A

    SequencePtr addSequence(const std::string& name, int width, int height, FrameRate rate);
    SequencePtr findSequence(ObjectId id) const;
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
    void clear() { m_commands.clear(); m_index = 0; }
    void setLock(std::shared_mutex* l) { m_lock = l; }
    size_t size() const { return m_commands.size(); }
    Signal<> changed;

private:
    std::vector<std::unique_ptr<Command>> m_commands;
    size_t m_index = 0;
    size_t m_limit = 1000;
    std::shared_mutex* m_lock = nullptr;
};

// ---------------------------------------------------------------- Editor facade
class Editor {
public:
    explicit Editor(ProjectPtr project);

    Project& project() { return *m_project; }
    UndoStack& history() { return m_history; }

    // Tracks
    Result<TrackPtr> addTrack(Sequence& seq, TrackType type, const std::string& name = {});
    // Clips
    Result<ClipPtr> addMediaClip(Sequence& seq, ObjectId trackId, const std::string& path, Time start,
                                 Time sourceIn = {}, std::optional<Time> duration = std::nullopt);
    Result<ClipPtr> addGeneratorClip(Sequence& seq, ObjectId trackId, std::shared_ptr<NodeGraph> graph,
                                     Time start, Time duration, const std::string& name = "Generator");
    // Draft Link: place a live sequence/composition from another document on a track.
    Result<ClipPtr> addLinkedClip(Sequence& seq, ObjectId trackId, const std::string& documentPath,
                                  ObjectId linkedSequence, Time start, std::optional<Time> duration = std::nullopt);
    // Nested sequence: place another sequence of this project on a track (refuses cycles).
    Result<ClipPtr> addNestedClip(Sequence& seq, ObjectId trackId, ObjectId nestedSequence, Time start,
                                  std::optional<Time> duration = std::nullopt);
    // Premiere's "Nest": move the clips into a new sequence (same format, transparent background)
    // and put one nested clip in their place, on the lowest of their tracks. One undo step.
    Result<ClipPtr> nestClips(Sequence& seq, const std::vector<ObjectId>& clipIds, const std::string& name = {});
    // Speed/Duration: keeps the source range, so the duration becomes sourceSpan / speed.
    // ripple: shift the later clips on the same track by the change instead of refusing an overlap.
    Result<void> setClipSpeed(Sequence& seq, ObjectId clipId, Rational speed, bool reverse = false,
                              bool maintainPitch = true, bool ripple = false);
    // Time remapping (keyframed speed); an empty curve removes it. The clip's duration is unchanged.
    Result<void> setTimeRemap(Sequence& seq, ObjectId clipId, TimeRemapCurve curve);
    // Premiere's "Insert Frame Hold Segment": freeze the frame at `at` for `length`; the clip gets longer.
    Result<void> insertFrameHold(Sequence& seq, ObjectId clipId, Time at, Time length, bool ripple = false);
    // Rate Stretch tool: new duration for the same source range (speed follows).
    Result<void> rateStretchClip(Sequence& seq, ObjectId clipId, Time newDuration);
    Result<void> removeClip(Sequence& seq, ObjectId clipId);
    Result<void> moveClip(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrack = 0);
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

    bool undo() { return m_history.undo(); }
    bool redo() { return m_history.redo(); }

private:
    ProjectPtr m_project;
    UndoStack m_history;
};

} // namespace qd

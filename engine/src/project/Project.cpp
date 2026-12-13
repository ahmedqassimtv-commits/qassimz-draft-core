#include "qd/project/Project.h"

#include <fstream>
#include <sstream>

#include "qd/core/Log.h"
#include "qd/project/Package.h"
#include "qd/render/Renderer.h"

#include <filesystem>

namespace qd {

// ---------------------------------------------------------------- MediaPool
Result<MediaReader*> MediaPool::reader(const std::string& path) {
    if (m_useProxies) {
        std::string proxy;
        {
            std::lock_guard lock(m_mutex);
            auto p = m_proxies.find(path);
            if (p != m_proxies.end()) proxy = p->second;
        }
        if (!proxy.empty()) {
            auto r = open(proxy);
            if (r) return r;
            QD_WARN("proxy unavailable ({}), using original", proxy);
        }
    }
    return open(path);
}

Result<MediaReader*> MediaPool::originalReader(const std::string& path) { return open(path); }

void MediaPool::setProxy(const std::string& original, const std::string& proxy) {
    std::lock_guard lock(m_mutex);
    m_proxies[original] = proxy;
}
void MediaPool::removeProxy(const std::string& original) {
    std::lock_guard lock(m_mutex);
    m_proxies.erase(original);
}
std::string MediaPool::proxyFor(const std::string& original) const {
    std::lock_guard lock(m_mutex);
    auto it = m_proxies.find(original);
    return it == m_proxies.end() ? std::string() : it->second;
}
std::map<std::string, std::string> MediaPool::proxies() const {
    std::lock_guard lock(m_mutex);
    return m_proxies;
}

Result<MediaReader*> MediaPool::open(const std::string& path) {
    std::lock_guard lock(m_mutex);
    auto it = m_readers.find(path);
    if (it != m_readers.end()) return it->second.get();
    auto r = openMediaReader(path);
    if (!r) return r.error();
    MediaReader* raw = r.value().get();
    m_readers[path] = std::move(r.value());
    return raw;
}

Result<MediaInfo> MediaPool::probe(const std::string& path) {
    auto r = originalReader(path);
    if (!r) return r.error();
    return r.value()->info();
}

void MediaPool::clear() {
    std::lock_guard lock(m_mutex);
    m_readers.clear();
}

// ---------------------------------------------------------------- LinkedDocuments
Result<LinkedDocuments::Doc*> LinkedDocuments::open(const std::string& path) {
    std::lock_guard lock(m_mutex);
    std::error_code ec;
    auto ft = std::filesystem::last_write_time(path, ec);
    if (ec) return makeError("linked document not found: " + path);
    const int64_t mtime = static_cast<int64_t>(ft.time_since_epoch().count());
    auto it = m_docs.find(path);
    if (it != m_docs.end() && it->second.mtime == mtime) return &it->second;
    auto r = (std::filesystem::path(path).extension() == ".json") ? Project::load(path) : loadPackage(path);
    if (!r) return r.error();
    Doc d;
    d.project = r.value();
    d.renderer = std::make_shared<Renderer>(*d.project);
    d.mtime = mtime;
    if (it != m_docs.end()) QD_INFO("linked document changed on disk, reloaded: {}", path);
    m_docs[path] = std::move(d);
    return &m_docs[path];
}

void LinkedDocuments::clear() {
    std::lock_guard lock(m_mutex);
    m_docs.clear();
}

// ---------------------------------------------------------------- Project
SequencePtr Project::addSequence(const std::string& seqName, int width, int height, FrameRate rate) {
    auto s = std::make_shared<Sequence>();
    s->name = seqName;
    s->width = width;
    s->height = height;
    s->frameRate = rate;
    sequences.push_back(s);
    return s;
}

SequencePtr Project::findSequence(ObjectId id) const {
    for (const auto& s : sequences) if (s->id == id) return s;
    return nullptr;
}

Json Project::toJson() const {
    Json j = Json::object();
    j["format"] = "qassimz-draft-project";
    j["version"] = 1;
    j["name"] = name;
    Json seqs = Json::array();
    for (const auto& s : sequences) seqs.push(s->toJson());
    j["sequences"] = std::move(seqs);
    const auto px = media.proxies();
    if (!px.empty()) {
        Json pj = Json::object();
        for (const auto& [o, p] : px) pj[o] = p;
        j["proxies"] = std::move(pj);
        j["use_proxies"] = media.useProxies();
    }
    return j;
}

Result<void> Project::save(const std::string& path) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) return makeError("cannot write project file " + path);
    f << toJson().dump(2);
    return f.good() ? Result<void>{} : Result<void>{makeError("write failed: " + path)};
}

Result<std::shared_ptr<Project>> Project::fromJson(const Json& j) {
    if (j.at("format").asString() != "qassimz-draft-project") return makeError("not a Qassimz Draft project");
    auto p = std::make_shared<Project>();
    p->name = j.at("name").asString();
    for (const auto& sj : j.at("sequences").asArray()) {
        auto s = Sequence::fromJson(sj);
        if (!s) return s.error();
        p->sequences.push_back(s.value());
    }
    if (j.contains("proxies"))
        for (const auto& [o, pv] : j.at("proxies").asObject()) p->media.setProxy(o, pv.asString());
    p->media.setUseProxies(j.at("use_proxies").asBool(false));
    return p;
}

Result<std::shared_ptr<Project>> Project::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return makeError("cannot open project file " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    auto j = Json::parse(ss.str());
    if (!j) return j.error();
    return fromJson(j.value());
}

// ---------------------------------------------------------------- UndoStack
Result<void> UndoStack::push(std::unique_ptr<Command> cmd) {
    {
        std::unique_lock<std::shared_mutex> guard;
        if (m_lock) guard = std::unique_lock(*m_lock);
        if (auto r = cmd->redo(); !r) return r;
    }
    m_commands.erase(m_commands.begin() + static_cast<ptrdiff_t>(m_index), m_commands.end());
    m_commands.push_back(std::move(cmd));
    if (m_commands.size() > m_limit) m_commands.erase(m_commands.begin());
    m_index = m_commands.size();
    changed.emit();
    return {};
}

bool UndoStack::undo() {
    if (!canUndo()) return false;
    {
        std::unique_lock<std::shared_mutex> guard;
        if (m_lock) guard = std::unique_lock(*m_lock);
        m_commands[--m_index]->undo();
    }
    changed.emit();
    return true;
}

bool UndoStack::redo() {
    if (!canRedo()) return false;
    {
        std::unique_lock<std::shared_mutex> guard;
        if (m_lock) guard = std::unique_lock(*m_lock);
        if (!m_commands[m_index]->redo()) return false;
    }
    ++m_index;
    changed.emit();
    return true;
}

// ---------------------------------------------------------------- Editor
namespace {

// Snapshot-based command: stores the sequence state before/after as JSON-free deep copies
// of only the affected tracks. Simple, robust, and correct for every kind of edit.
class TrackSnapshotCommand final : public Command {
public:
    TrackSnapshotCommand(std::string label, Sequence& seq, std::vector<TrackPtr> tracks,
                         std::function<Result<void>()> apply)
        : m_label(std::move(label)), m_seq(seq), m_tracks(std::move(tracks)), m_apply(std::move(apply)) {}

    std::string name() const override { return m_label; }

    Result<void> redo() override {
        if (!m_after.empty()) { restore(m_after); return {}; }
        m_before = capture();
        if (auto r = m_apply(); !r) { restore(m_before); return r; }
        m_after = capture();
        return {};
    }

    void undo() override { restore(m_before); }

private:
    using Snapshot = std::vector<std::vector<ClipPtr>>;

    Snapshot capture() const {
        Snapshot s;
        for (const auto& t : m_tracks) {
            std::vector<ClipPtr> copy;
            for (const auto& c : t->clips) {
                auto r = Clip::fromJson(c->toJson()); // deep copy, same ids
                if (r) copy.push_back(r.value());
            }
            s.push_back(std::move(copy));
        }
        return s;
    }

    void restore(const Snapshot& s) {
        for (size_t i = 0; i < m_tracks.size(); ++i) {
            m_tracks[i]->clips.clear();
            for (const auto& c : s[i]) {
                auto r = Clip::fromJson(c->toJson());
                if (r) m_tracks[i]->clips.push_back(r.value());
            }
            m_tracks[i]->sortClips();
        }
        m_seq.touch();
    }

    std::string m_label;
    Sequence& m_seq;
    std::vector<TrackPtr> m_tracks;
    std::function<Result<void>()> m_apply;
    Snapshot m_before, m_after;
};

class AddTrackCommand final : public Command {
public:
    AddTrackCommand(Sequence& seq, TrackPtr t) : m_seq(seq), m_track(std::move(t)) {}
    std::string name() const override { return "Add Track"; }
    Result<void> redo() override {
        (m_track->type == TrackType::Video ? m_seq.videoTracks : m_seq.audioTracks).push_back(m_track);
        m_seq.touch();
        return {};
    }
    void undo() override {
        auto& list = m_track->type == TrackType::Video ? m_seq.videoTracks : m_seq.audioTracks;
        std::erase(list, m_track);
        m_seq.touch();
    }

private:
    Sequence& m_seq;
    TrackPtr m_track;
};

} // namespace

Editor::Editor(ProjectPtr project) : m_project(std::move(project)) { m_history.setLock(&m_project->lock); }

Result<TrackPtr> Editor::addTrack(Sequence& seq, TrackType type, const std::string& trackName) {
    auto t = std::make_shared<Track>();
    t->type = type;
    size_t n = (type == TrackType::Video ? seq.videoTracks.size() : seq.audioTracks.size()) + 1;
    t->name = trackName.empty() ? (type == TrackType::Video ? "V" : "A") + std::to_string(n) : trackName;
    if (auto r = m_history.push(std::make_unique<AddTrackCommand>(seq, t)); !r) return r.error();
    return t;
}

Result<ClipPtr> Editor::addMediaClip(Sequence& seq, ObjectId trackId, const std::string& path, Time start,
                                     Time sourceIn, std::optional<Time> duration) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    if (track->locked) return makeError("track is locked");
    auto info = m_project->media.probe(path);
    if (!info) return info.error();
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Media;
    clip->mediaPath = path;
    clip->name = path.substr(path.find_last_of("/\\") + 1);
    clip->start = start;
    clip->sourceIn = sourceIn;
    // Stills (photos, PSD, EXR...) have no length of their own: 5 s by default, any length when trimmed.
    const Time defaultLen = info.value().isStill ? Time(Rational(5, 1)) : info.value().duration - sourceIn;
    clip->duration = duration.value_or(defaultLen);
    if (clip->duration <= Time{}) return makeError("clip has no duration");
    if (track->type == TrackType::Audio) clip->useVideo = false;
    if (track->overlaps(clip->start, clip->end())) return makeError("clip overlaps an existing clip");
    auto cmd = std::make_unique<TrackSnapshotCommand>("Add Clip", seq, std::vector<TrackPtr>{track}, [=, &seq]() -> Result<void> {
        auto copy = Clip::fromJson(clip->toJson());
        track->clips.push_back(copy.value());
        track->sortClips();
        seq.touch();
        return {};
    });
    if (auto r = m_history.push(std::move(cmd)); !r) return r.error();
    return track->findClip(clip->id);
}

Result<ClipPtr> Editor::addGeneratorClip(Sequence& seq, ObjectId trackId, std::shared_ptr<NodeGraph> graph,
                                         Time start, Time duration, const std::string& clipName) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track || track->type != TrackType::Video) return makeError("video track not found");
    if (track->overlaps(start, start + duration)) return makeError("clip overlaps an existing clip");
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Generator;
    clip->name = clipName;
    clip->generator = std::move(graph);
    clip->start = start;
    clip->duration = duration;
    clip->useAudio = false;
    auto cmd = std::make_unique<TrackSnapshotCommand>("Add Generator", seq, std::vector<TrackPtr>{track}, [=, &seq]() -> Result<void> {
        auto copy = Clip::fromJson(clip->toJson());
        if (!copy) return copy.error();
        track->clips.push_back(copy.value());
        track->sortClips();
        seq.touch();
        return {};
    });
    if (auto r = m_history.push(std::move(cmd)); !r) return r.error();
    return track->findClip(clip->id);
}

Result<ClipPtr> Editor::addLinkedClip(Sequence& seq, ObjectId trackId, const std::string& path, ObjectId linkedSeq,
                                      Time start, std::optional<Time> duration) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    auto doc = m_project->linked.open(path);
    if (!doc) return doc.error();
    auto& lp = *doc.value()->project;
    if (lp.sequences.empty()) return makeError("linked document has no sequences");
    SequencePtr target = linkedSeq ? lp.findSequence(linkedSeq) : lp.sequences.front();
    if (!target) return makeError("linked sequence not found");
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Linked;
    clip->linkedPath = path;
    clip->linkedSequence = target->id;
    clip->name = target->name + " (" + std::filesystem::path(path).filename().string() + ")";
    clip->start = start;
    clip->duration = duration.value_or(target->duration());
    if (track->type == TrackType::Audio) clip->useVideo = false;
    if (clip->duration <= Time{}) return makeError("linked sequence is empty");
    if (track->overlaps(clip->start, clip->end())) return makeError("clip overlaps an existing clip");
    auto r = m_history.push(std::make_unique<TrackSnapshotCommand>("Add Linked Clip", seq, std::vector<TrackPtr>{track},
        [=, &seq]() -> Result<void> {
            track->clips.push_back(Clip::fromJson(clip->toJson()).value());
            track->sortClips();
            seq.touch();
            return {};
        }));
    if (!r) return r.error();
    return track->findClip(clip->id);
}

Result<void> Editor::removeClip(Sequence& seq, ObjectId clipId) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Delete Clip", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, &seq]() -> Result<void> {
            std::erase_if(track->clips, [&](const ClipPtr& c) { return c->id == clipId; });
            seq.touch();
            return {};
        }));
}

Result<void> Editor::moveClip(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrackId) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    TrackPtr dest = newTrackId ? seq.findTrack(newTrackId) : track;
    if (!dest || dest->type != track->type) return makeError("invalid destination track");
    if (dest->locked || track->locked) return makeError("track is locked");
    if (newStart < Time{}) return makeError("cannot move before 0");
    if (dest->overlaps(newStart, newStart + clip->duration, clipId)) return makeError("destination overlaps a clip");
    std::vector<TrackPtr> affected{track};
    if (dest != track) affected.push_back(dest);
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Move Clip", seq, affected,
        [src = track, dest, clipId, newStart, &seq]() -> Result<void> {
            ClipPtr c = src->findClip(clipId);
            if (!c) return makeError("clip vanished");
            c->start = newStart;
            if (dest != src) {
                std::erase(src->clips, c);
                dest->clips.push_back(c);
            }
            dest->sortClips();
            seq.touch();
            return {};
        }));
}

Result<void> Editor::trimClip(Sequence& seq, ObjectId clipId, Time newStart, Time newDuration) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (newDuration <= Time{}) return makeError("duration must be positive");
    const Time newSourceIn = clip->sourceIn + (newStart - clip->start);
    if (clip->kind == Clip::Kind::Media && newSourceIn < Time{}) return makeError("not enough media before in-point");
    if (clip->kind == Clip::Kind::Media) {
        auto info = m_project->media.probe(clip->mediaPath);
        if (info && !info.value().isStill && newSourceIn + newDuration > info.value().duration + Rational(1, 1000))
            return makeError("not enough media after out-point");
    }
    if (track->overlaps(newStart, newStart + newDuration, clipId)) return makeError("trim overlaps a clip");
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Trim Clip", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, newStart, newDuration, newSourceIn, &seq]() -> Result<void> {
            ClipPtr c = track->findClip(clipId);
            c->sourceIn = newSourceIn;
            c->start = newStart;
            c->duration = newDuration;
            track->sortClips();
            seq.touch();
            return {};
        }));
}

Result<ClipPtr> Editor::splitClip(Sequence& seq, ObjectId clipId, Time t) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (t <= clip->start || t >= clip->end()) return makeError("split point outside clip");
    ObjectId rightId = generateId();
    auto r = m_history.push(std::make_unique<TrackSnapshotCommand>("Razor", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, t, rightId, &seq]() -> Result<void> {
            ClipPtr left = track->findClip(clipId);
            auto right = left->clone();
            right->id = rightId;
            right->start = t;
            right->duration = left->end() - t;
            right->sourceIn = left->sourceIn + (t - left->start);
            right->transitionIn.reset();
            left->duration = t - left->start;
            track->clips.push_back(right);
            track->sortClips();
            seq.touch();
            return {};
        }));
    if (!r) return r.error();
    return track->findClip(rightId);
}

Result<NodePtr> Editor::addEffect(Sequence& seq, ObjectId clipId, const std::string& effectType) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    NodePtr fx = NodeRegistry::instance().create(effectType);
    if (!fx) return makeError("unknown effect " + effectType);
    if (fx->inputCount() != 1) return makeError("clip effects must have exactly one input");
    ObjectId fxId = fx->id();
    Json fxJson = fx->toJson();
    auto r = m_history.push(std::make_unique<TrackSnapshotCommand>("Add Effect", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, fxJson, &seq]() -> Result<void> {
            track->findClip(clipId)->effects.push_back(nodeFromJson(fxJson));
            seq.touch();
            return {};
        }));
    if (!r) return r.error();
    for (auto& e : track->findClip(clipId)->effects) if (e->id() == fxId) return e;
    return makeError("effect not found after add");
}

Result<void> Editor::removeEffect(Sequence& seq, ObjectId clipId, ObjectId effectId) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Remove Effect", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, effectId, &seq]() -> Result<void> {
            std::erase_if(track->findClip(clipId)->effects, [&](const NodePtr& n) { return n->id() == effectId; });
            seq.touch();
            return {};
        }));
}

Result<void> Editor::modifyClip(Sequence& seq, ObjectId clipId, const std::string& label,
                                const std::function<void(Clip&)>& change) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    return m_history.push(std::make_unique<TrackSnapshotCommand>(label, seq, std::vector<TrackPtr>{track},
        [track = track, clipId, change, &seq]() -> Result<void> {
            change(*track->findClip(clipId));
            track->sortClips();
            seq.touch();
            return {};
        }));
}

} // namespace qd

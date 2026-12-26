#include "qd/media/MadeMedia.h"
#include "qd/project/Project.h"
#include "qd/core/SafeFile.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "qd/core/Log.h"
#include "qd/project/Package.h"
#include "qd/render/Renderer.h"
#include "qd/text/GraphicsTemplate.h"

#include <filesystem>

namespace qd {

// ---------------------------------------------------------------- MediaPool
Result<std::shared_ptr<MediaReader>> MediaPool::reader(const std::string& path) {
    if (m_useProxies) {
        std::string proxy;
        {
            std::lock_guard lock(m_mutex);
            auto p = m_proxies.find(path);
            if (p != m_proxies.end()) proxy = p->second;
        }
        if (!proxy.empty()) {
            auto r = open(proxy, path);
            if (r) return r;
            QD_WARN("proxy unavailable ({}), using original", proxy);
        }
    }
    return open(path);
}

Result<std::shared_ptr<MediaReader>> MediaPool::originalReader(const std::string& path) { return open(path); }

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

Result<std::shared_ptr<MediaReader>> MediaPool::open(const std::string& path, const std::string& standsFor) {
    std::lock_guard lock(m_mutex);
    const auto how = m_interpret.find(standsFor.empty() ? path : standsFor);  // a proxy is read as its original is
    const std::string key = how == m_interpret.end() ? path : path + "|" + how->second.tag();
    auto it = m_readers.find(key);
    if (m_offline.contains(path)) return makeError("this file was made offline");
    if (it != m_readers.end()) return it->second.reader;
    auto r = openMediaReader(path);
    if (!r) return r.error();
    if (how != m_interpret.end()) r.value() = interpreted(std::move(r.value()), how->second);
    const std::shared_ptr<MediaReader> opened = std::move(r.value());
    std::error_code ec;
    const auto file = std::filesystem::u8path(path);
    Open& o = m_readers[key];
    o.path = path;
    o.reader = opened;
    o.changed = std::filesystem::last_write_time(file, ec);
    o.bytes = std::filesystem::file_size(file, ec);
    return opened;
}

Result<std::unique_ptr<MediaReader>> MediaPool::openOwn(const std::string& path) const {
    Interpretation how;
    {
        std::lock_guard lock(m_mutex);
        if (const auto it = m_interpret.find(path); it != m_interpret.end()) how = it->second;
    }
    auto r = openMediaReader(path);
    if (!r) return r.error();
    return interpreted(std::move(r.value()), how);
}

Result<MediaInfo> MediaPool::probe(const std::string& path) {
    auto r = originalReader(path);
    if (!r) return r.error();
    return r.value()->info();
}

void MediaPool::setOffline(std::set<std::string> paths) {
    std::lock_guard lock(m_mutex);
    m_offline = std::move(paths);
}
bool MediaPool::isOffline(const std::string& path) const {
    std::lock_guard lock(m_mutex);
    return m_offline.contains(path);
}

void MediaPool::setInterpretations(std::map<std::string, Interpretation> how) {
    std::lock_guard lock(m_mutex);
    m_interpret = std::move(how);
    m_readers.clear();
}

size_t MediaPool::refresh() {
    std::lock_guard lock(m_mutex);
    return std::erase_if(m_readers, [](const auto& one) {
        if (isMade(one.second.path)) return false;
        std::error_code a, b;
        const auto file = std::filesystem::u8path(one.second.path);
        const auto changed = std::filesystem::last_write_time(file, a);
        const auto bytes = std::filesystem::file_size(file, b);
        return a || b || changed != one.second.changed || bytes != one.second.bytes;
    });
}

void MediaPool::clear() {
    std::lock_guard lock(m_mutex);
    m_readers.clear();
}

// ---------------------------------------------------------------- LinkedDocuments
namespace {
std::string revisionKey(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path p(std::u8string(path.begin(), path.end()));
    const auto c = std::filesystem::weakly_canonical(p, ec);
    const auto s = (ec ? p : c).generic_u8string();
    return std::string(s.begin(), s.end());
}
std::mutex& revisionMutex() {
    static std::mutex m;
    return m;
}
std::map<std::string, uint64_t>& revisions() {
    static std::map<std::string, uint64_t> r;
    return r;
}
} // namespace

uint64_t LinkedDocuments::noteSaved(const std::string& path) {
    std::lock_guard lock(revisionMutex());
    return ++revisions()[revisionKey(path)];
}

uint64_t LinkedDocuments::savedRevision(const std::string& path) {
    std::lock_guard lock(revisionMutex());
    const auto it = revisions().find(revisionKey(path));
    return it == revisions().end() ? 0 : it->second;
}

Result<LinkedDocuments::Doc*> LinkedDocuments::open(const std::string& path) {
    std::lock_guard lock(m_mutex);
    std::error_code ec;
    auto ft = std::filesystem::last_write_time(path, ec);
    if (ec) return makeError("linked document not found: " + path);
    const int64_t mtime = static_cast<int64_t>(ft.time_since_epoch().count());
    const uint64_t revision = savedRevision(path);
    auto it = m_docs.find(path);
    if (it != m_docs.end() && it->second.mtime == mtime && it->second.revision == revision) return &it->second;
    auto r = (std::filesystem::path(path).extension() == ".json") ? Project::load(path) : loadPackage(path);
    if (!r) return r.error();
    Doc d;
    d.project = r.value();
    d.renderer = std::make_shared<Renderer>(*d.project);
    d.mtime = mtime;
    d.revision = revision;
    d.generation = it != m_docs.end() ? it->second.generation + 1 : 1;
    if (it != m_docs.end()) QD_INFO("linked document changed, reloaded (revision {}): {}", revision, path);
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
    s->sources = sources;
    sequences.push_back(s);
    return s;
}

ClipPtr Project::sourceClip(const std::string& path) {
    for (const ClipPtr& c : sources->clips)
        if (c->mediaPath == path) return c;
    auto c = std::make_shared<Clip>();
    c->kind = Clip::Kind::Media;
    c->mediaPath = path;
    const auto name = std::filesystem::path(std::u8string(path.begin(), path.end())).filename().u8string();
    c->name.assign(name.begin(), name.end());
    const auto info = media.probe(path);
    c->duration = info && !info.value().isStill && info.value().duration > Time{} ? info.value().duration : Time(1000000);
    c->useAudio = false;
    sources->clips.push_back(c);
    return c;
}

SequencePtr Project::findSequence(ObjectId id) const {
    for (const auto& s : sequences) if (s->id == id) return s;
    return nullptr;
}

int Project::sequenceToOpen() const {
    if (sequences.empty()) return -1;
    // The sequence the file recorded, when it is still there.
    if (activeSequence)
        for (std::size_t i = 0; i < sequences.size(); ++i)
            if (sequences[i]->id == activeSequence) return static_cast<int>(i);
    // A file that recorded nothing - one written before this was saved - opens on the work rather than on the empty
    // default sequence that usually sits first in the list.
    for (std::size_t i = 0; i < sequences.size(); ++i) {
        const auto& s = *sequences[i];
        for (const auto* list : {&s.videoTracks, &s.audioTracks})
            for (const auto& t : *list)
                if (!t->clips.empty()) return static_cast<int>(i);
    }
    return 0;
}

bool Project::sequenceUses(const Sequence& outer, ObjectId target) const {
    std::vector<const Sequence*> stack{&outer};
    std::vector<ObjectId> seen;
    while (!stack.empty()) {
        const Sequence* s = stack.back();
        stack.pop_back();
        if (s->id == target) return true;
        if (std::find(seen.begin(), seen.end(), s->id) != seen.end()) continue;
        seen.push_back(s->id);
        for (const auto* list : {&s->videoTracks, &s->audioTracks})
            for (const auto& t : *list)
                for (const auto& c : t->clips)
                    if (c->nestedSequence)  // of any kind: one used as an adjustment layer can be itself again
                        if (SequencePtr ns = findSequence(c->nestedSequence)) stack.push_back(ns.get());
    }
    return false;
}

Json Project::toJson() const {
    Json j = Json::object();
    j["format"] = "qassimz-draft-project";
    j["version"] = 1;
    j["name"] = name;
    if (activeSequence) j["active_sequence"] = Json(activeSequence);
    Json seqs = Json::array();
    for (const auto& s : sequences) seqs.push(s->toJson());
    j["sequences"] = std::move(seqs);
    if (std::ranges::any_of(sources->clips, [](const ClipPtr& c) { return !c->effects.empty(); })) {
        Json held = Json::array();
        for (const ClipPtr& c : sources->clips)
            if (!c->effects.empty()) held.push(c->toJson());
        j["sourceEffects"] = std::move(held);
    }
    if (!panel.bins.empty() || !panel.items.empty()) j["panel"] = panel.toJson();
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
    // Crash-safe: the old file stays intact until the new one is fully on disk.
    auto r = writeFileAtomic(path, toJson().dump(2));
    if (r) LinkedDocuments::noteSaved(path);
    return r;
}

Result<std::shared_ptr<Project>> Project::fromJson(const Json& j) {
    if (j.at("format").asString() != "qassimz-draft-project") return makeError("not a Draft Core project");
    auto p = std::make_shared<Project>();
    p->name = j.at("name").asString();
    p->activeSequence = j.at("active_sequence").asU64(0);
    for (const auto& sj : j.at("sequences").asArray()) {
        auto s = Sequence::fromJson(sj);
        if (!s) return s.error();
        s.value()->sources = p->sources;
        p->sequences.push_back(s.value());
    }
    for (const auto& cj : j.at("sourceEffects").asArray()) {
        auto c = Clip::fromJson(cj);
        if (!c) return c.error();
        if (c.value()->kind == Clip::Kind::Media) p->sources->clips.push_back(c.value());
    }
    if (j.contains("panel")) {
        auto panel = ProjectPanel::fromJson(j.at("panel"));
        if (!panel) return panel.error();
        p->panel = std::move(panel.value());
        p->media.setOffline(p->panel.offline);
        p->media.setInterpretations(p->panel.interpret);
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
    if (m_depth > 0) m_grouped = std::min(m_grouped + 1, m_index);
    changed.emit();
    return {};
}

namespace {
class GroupCommand final : public Command {
public:
    GroupCommand(std::string label, std::vector<std::unique_ptr<Command>> steps) : m_label(std::move(label)), m_steps(std::move(steps)) {}
    std::string name() const override { return m_label; }
    Result<void> redo() override {
        for (std::size_t i = 0; i < m_steps.size(); ++i)
            if (auto r = m_steps[i]->redo(); !r) {
                while (i > 0) m_steps[--i]->undo();
                return r;
            }
        return {};
    }
    void undo() override {
        for (auto it = m_steps.rbegin(); it != m_steps.rend(); ++it) (*it)->undo();
    }

private:
    std::string m_label;
    std::vector<std::unique_ptr<Command>> m_steps;
};
}  // namespace

void UndoStack::closeGroup(const std::string& label) {
    if (m_depth == 0 || --m_depth > 0) return;
    const std::size_t n = std::min(std::exchange(m_grouped, 0), m_index);
    if (n == 0 || (n == 1 && label.empty())) return;
    m_commands.resize(m_index);  // a push had already dropped anything after it
    std::vector<std::unique_ptr<Command>> steps(std::make_move_iterator(m_commands.end() - std::ptrdiff_t(n)), std::make_move_iterator(m_commands.end()));
    m_commands.resize(m_index - n);
    std::string name = label.empty() ? steps.front()->name() : label;
    m_commands.push_back(std::make_unique<GroupCommand>(std::move(name), std::move(steps)));
    m_index = m_commands.size();
    changed.emit();
}

void UndoStack::dropGroup() {
    if (m_depth == 0 || m_grouped == 0) return;
    while (m_grouped > 0 && undo()) {}
    m_commands.resize(m_index);
    changed.emit();
}

bool UndoStack::undo() {
    if (!canUndo()) return false;
    if (m_grouped > 0) --m_grouped;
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
        respond();
        if (m_seq.automationFollows) carry();
        m_after = capture();
        return {};
    }

    void undo() override { restore(m_before); }

private:
    // A clip whose start or end keep their time (Clip::intro, outro) and whose length is another now: its keyframes as they
    // were before, put where they belong in the new length.
    void respond() {
        for (std::size_t i = 0; i < m_before.tracks.size(); ++i)
            for (const ClipPtr& was : m_before.tracks[i]) {
                if (was->intro <= 0 && was->outro <= 0) continue;
                for (const auto& t : m_tracks)
                    for (const ClipPtr& now : t->clips) {
                        if (now->id != was->id || now->duration == was->duration || now->speed != was->speed) continue;
                        const auto again = Clip::fromJson(was->toJson());
                        if (!again) continue;
                        Clip& c = *again.value();
                        c.start = now->start;
                        c.duration = now->duration;
                        c.transitionIn = now->transitionIn, c.transitionOut = now->transitionOut;
                        c.linkGroup = now->linkGroup, c.group = now->group;
                        c.respond(was->duration, now->duration);
                        *now = c;
                    }
            }
    }

    // What the mixer wrote over a clip goes where the clip's sound went; what it wrote where no clip was stays, and what lay
    // over a sound that is gone goes with it.
    void carry() {
        struct Went { std::size_t from; Time a, z, by; };  // [a, z) of an old track, `by` later on the new one
        std::set<ObjectId> known;
        for (const auto& t : m_before.tracks)
            for (const ClipPtr& c : t) known.insert(c->id);
        std::vector<std::vector<Went>> went(m_tracks.size());
        std::vector<bool> changed(m_tracks.size(), false);
        for (std::size_t to = 0; to < m_tracks.size(); ++to) {
            if (m_tracks[to]->type != TrackType::Audio) continue;
            for (const ClipPtr& now : m_tracks[to]->clips)
                for (std::size_t from = 0; from < m_tracks.size(); ++from)
                    for (const ClipPtr& was : m_before.tracks[from]) {
                        if (was->id != now->id && (known.count(now->id) || was->mediaPath != now->mediaPath || was->kind != now->kind)) continue;
                        // The moment of the sequence at which each plays the same moment of the sound.
                        const bool plain = was->timeRemap.empty() && now->timeRemap.empty() && was->speed == now->speed && !was->reverse && !now->reverse;
                        const Time by = plain ? (now->start - now->sourceIn / now->speed) - (was->start - was->sourceIn / was->speed) : now->start - was->start;
                        const Time a = std::max(was->start, now->start - by), z = std::min(was->end(), now->end() - by);
                        if (z > a) went[to].push_back({from, a, z, by});
                    }
            changed[to] = m_before.tracks[to].size() != m_tracks[to]->clips.size() || std::ranges::any_of(went[to], [to](const Went& w) { return w.from != to || w.by != Time{}; });
        }
        const auto over = [](const std::vector<ClipPtr>& clips, Time t) { return std::ranges::any_of(clips, [t](const ClipPtr& c) { return c->start <= t && t < c->end(); }); };
        for (std::size_t to = 0; to < m_tracks.size(); ++to) {
            if (!changed[to]) continue;
            for (const auto line : {&Levels::volume, &Levels::pan}) {
                const auto &old = m_before.levels[to].*line;
                if (!old.isAnimated() && std::ranges::none_of(went[to], [&](const Went& w) { return (m_before.levels[w.from].*line).isAnimated(); })) continue;
                AnimatedProperty<float> made(old.staticValue());
                for (const auto& k : old.keyframes())
                    if (!over(m_before.tracks[to], k.time) && !over(m_tracks[to]->clips, k.time)) made.setKeyframe(k.time, k.value, k.interp, k.easing);
                for (const Went& w : went[to]) {
                    const auto& source = m_before.levels[w.from].*line;
                    if (!source.isAnimated() && !old.isAnimated()) continue;
                    made.setKeyframe(w.a + w.by, source.valueAt(w.a));  // as it was at both ends, whatever comes beside it now
                    for (const auto& k : source.keyframes())
                        if (k.time >= w.a && k.time < w.z) made.setKeyframe(k.time + w.by, k.value, k.interp, k.easing);
                    const Time last = w.z - Time(1, 1000);
                    if (last > w.a) made.setKeyframe(last + w.by, source.valueAt(last));
                }
                (line == &Levels::volume ? m_tracks[to]->volumeDb : m_tracks[to]->pan) = std::move(made);
            }
        }
    }

    struct Levels { AnimatedProperty<float> volume, pan; };  // as the mixer wrote them

    // Clips of the tracks, plus the sequence markers (edits of either undo together).
    struct Snapshot {
        std::vector<std::vector<ClipPtr>> tracks;
        std::vector<Marker> markers;
        std::vector<int> labels;  // the tracks' colours
        std::vector<Levels> levels;
        bool empty() const { return tracks.empty() && markers.empty(); }
        void push_back(std::vector<ClipPtr> v) { tracks.push_back(std::move(v)); }
        const std::vector<ClipPtr>& operator[](size_t i) const { return tracks[i]; }
    };

    Snapshot capture() const {
        Snapshot s;
        s.markers = m_seq.markers;
        for (const auto& t : m_tracks) {
            s.labels.push_back(t->label);
            s.levels.push_back({t->volumeDb, t->pan});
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
            m_tracks[i]->label = s.labels[i];
            if (m_seq.automationFollows) m_tracks[i]->volumeDb = s.levels[i].volume, m_tracks[i]->pan = s.levels[i].pan;
            m_tracks[i]->clips.clear();
            for (const auto& c : s[i]) {
                auto r = Clip::fromJson(c->toJson());
                if (r) m_tracks[i]->clips.push_back(r.value());
            }
            m_tracks[i]->sortClips();
        }
        m_seq.markers = s.markers;
        m_seq.touch();
    }

    std::string m_label;
    Sequence& m_seq;
    std::vector<TrackPtr> m_tracks;
    std::function<Result<void>()> m_apply;
    Snapshot m_before, m_after;
};

// What the Audio Track Mixer sets, before and after: every strip's levels, effects and routes, and which submixes there are.
class MixerCommand final : public Command {
public:
    MixerCommand(std::string label, Sequence& seq, std::function<Result<void>()> apply)
        : m_label(std::move(label)), m_seq(seq), m_apply(std::move(apply)) {}
    std::string name() const override { return m_label; }
    Result<void> redo() override {
        if (m_after) {
            restore(*m_after);
            return {};
        }
        m_before = capture();
        if (auto r = m_apply(); !r) {
            restore(*m_before);
            return r;
        }
        m_after = capture();
        m_apply = nullptr;
        m_seq.touch();
        return {};
    }
    void undo() override { restore(*m_before); }

private:
    struct State {
        std::vector<TrackPtr> submixes;
        std::vector<std::pair<TrackPtr, Json>> strips;
        std::vector<std::string> names;  // of the strips
    };
    State capture() const {
        State s;
        s.submixes = m_seq.submixes;
        const auto keep = [&s](const TrackPtr& t) {
            Json j = Json::object();
            t->mixerToJson(j);
            s.strips.emplace_back(t, std::move(j));
            s.names.push_back(t->name);
        };
        for (const auto* list : {&m_seq.videoTracks, &m_seq.audioTracks, &m_seq.submixes})
            for (const auto& t : *list) keep(t);
        keep(m_seq.mix);
        return s;
    }
    void restore(const State& s) {
        m_seq.submixes = s.submixes;
        for (std::size_t i = 0; i < s.strips.size(); ++i) {
            const auto& [t, j] = s.strips[i];
            t->name = s.names[i];
            Json now = Json::object();
            t->mixerToJson(now);
            if (now.dump(0) != j.dump(0)) t->mixerFromJson(j);  // an effect that did not change keeps sounding
        }
        m_seq.touch();
    }

    std::string m_label;
    Sequence& m_seq;
    std::function<Result<void>()> m_apply;
    std::optional<State> m_before, m_after;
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

// Removing a track is AddTrackCommand's mirror: undo puts the same track back where it was, so the clips on it (if
// any survived the emptiness rule) come back with it.
class RemoveTrackCommand final : public Command {
public:
    RemoveTrackCommand(Sequence& seq, TrackPtr t, std::size_t index) : m_seq(seq), m_track(std::move(t)), m_index(index) {}
    std::string name() const override { return "Remove Track"; }
    Result<void> redo() override {
        auto& list = m_track->type == TrackType::Video ? m_seq.videoTracks : m_seq.audioTracks;
        if (m_index < list.size() && list[m_index] == m_track) list.erase(list.begin() + std::ptrdiff_t(m_index));
        else std::erase(list, m_track);
        m_seq.touch();
        return {};
    }
    void undo() override {
        auto& list = m_track->type == TrackType::Video ? m_seq.videoTracks : m_seq.audioTracks;
        list.insert(list.begin() + std::ptrdiff_t(std::min(m_index, list.size())), m_track);
        m_seq.touch();
    }

private:
    Sequence& m_seq;
    TrackPtr m_track;
    std::size_t m_index;
};

// A track edit that also adds a sequence to the project (Nest). Undo removes both.
class AddSequenceCommand final : public Command {
public:
    AddSequenceCommand(Project& p, SequencePtr s, std::unique_ptr<Command> edit)
        : m_project(p), m_seq(std::move(s)), m_edit(std::move(edit)) {}
    std::string name() const override { return m_edit ? m_edit->name() : "Duplicate Sequence"; }
    Result<void> redo() override {
        m_seq->sources = m_project.sources;
        m_project.sequences.push_back(m_seq);
        if (!m_edit) return {};
        if (auto r = m_edit->redo(); !r) {
            std::erase(m_project.sequences, m_seq);
            return r;
        }
        return {};
    }
    void undo() override {
        if (m_edit) m_edit->undo();
        std::erase(m_project.sequences, m_seq);
    }

private:
    Project& m_project;
    SequencePtr m_seq;
    std::unique_ptr<Command> m_edit;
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

Result<void> Editor::removeTrack(Sequence& seq, ObjectId trackId) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    // A track that still holds clips is not removed: the caller moves or deletes them first. This is what keeps a
    // multicam sequence from silently losing an angle that has already been cut.
    if (!track->clips.empty()) return makeError("track is not empty");
    const auto& same = track->type == TrackType::Video ? seq.videoTracks : seq.audioTracks;
    const auto it = std::find(same.begin(), same.end(), track);
    const std::size_t index = std::size_t(it - same.begin());
    if (auto r = m_history.push(std::make_unique<RemoveTrackCommand>(seq, track, index)); !r) return r.error();
    return {};
}

Result<void> Editor::removeTracks(Sequence& seq, const std::vector<ObjectId>& trackIds) {
    std::size_t video = seq.videoTracks.size(), audio = seq.audioTracks.size();
    std::vector<std::pair<TrackPtr, std::size_t>> gone;
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (std::size_t i = list->size(); i-- > 0;) {  // from the end, so each index is still right when it goes
            const TrackPtr& t = (*list)[i];
            if (std::find(trackIds.begin(), trackIds.end(), t->id) == trackIds.end()) continue;
            if (t->locked) return makeError("track is locked");
            --(t->type == TrackType::Video ? video : audio);
            gone.emplace_back(t, i);
        }
    if (gone.empty()) return makeError("track not found");
    if (video == 0 || audio == 0) return makeError("a sequence keeps one video track and one audio track");
    m_history.openGroup();
    for (const auto& [t, i] : gone) (void)m_history.push(std::make_unique<RemoveTrackCommand>(seq, t, i));
    m_history.closeGroup(gone.size() > 1 ? "Delete Tracks" : "Delete Track");
    return {};
}

void Editor::sizeNew(const Sequence& seq, Clip& clip) {
    if (!m_nativeSize || clip.kind != Clip::Kind::Media || !clip.useVideo) return;
    const auto info = m_project->media.probe(clip.mediaPath);
    if (!info || !info.value().hasVideo || info.value().width <= 0 || info.value().height <= 0) return;
    // At 1 the whole picture is in the frame; its own pixels are this much larger or smaller than that.
    const float own = std::max(float(info.value().width) / float(seq.width), float(info.value().height) / float(seq.height));
    clip.motion.scale = Vec2{own, own};
}

Result<ClipPtr> Editor::addMediaClip(Sequence& seq, ObjectId trackId, const std::string& path, Time start,
                                     Time sourceIn, std::optional<Time> duration) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    if (track->locked) return makeError("track is locked");
    if (const auto made = readMade(path); made && made.value().kind == Made::Adjustment) return addAdjustmentClip(seq, trackId, start, duration.value_or(Time(5)));
    auto info = m_project->media.probe(path);
    if (!info) return info.error();
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Media;
    clip->mediaPath = path;
    clip->name = sourceTitle(path);
    clip->start = start;
    clip->sourceIn = sourceIn;
    // Stills (photos, PSD, EXR...) have no length of their own: 5 s by default, any length when trimmed.
    const Time defaultLen = info.value().isStill ? Time(Rational(5, 1)) : info.value().duration - sourceIn;
    clip->duration = duration.value_or(defaultLen);
    if (clip->duration <= Time{}) return makeError("clip has no duration");
    if (track->type == TrackType::Audio) clip->useVideo = false;
    sizeNew(seq, *clip);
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

Result<ClipPtr> Editor::addTemplateClip(Sequence& seq, ObjectId trackId, const std::string& templateIdOrJson,
                                        const Json& overrides, Time start, double duration) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track || track->type != TrackType::Video) return makeError("video track not found");
    if (track->locked) return makeError("track is locked");
    auto tpl = resolveGraphicsTemplate(templateIdOrJson);
    if (!tpl) return tpl.error();
    auto inst = tpl.value().instantiate(overrides, duration, seq.width, seq.height);
    if (!inst) return inst.error();
    const Time dur(static_cast<int64_t>(std::llround(inst.value().duration * 1000000.0)), 1000000);
    if (dur <= Time{}) return makeError("template clip has no duration");
    if (track->overlaps(start, start + dur)) return makeError("clip overlaps an existing clip");
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Generator;
    clip->name = tpl.value().name;
    clip->generator = std::move(inst.value().graph);
    clip->templateId = tpl.value().id;
    clip->templateState = std::move(inst.value().state);
    clip->start = start;
    clip->duration = dur;
    clip->useAudio = false;
    auto cmd = std::make_unique<TrackSnapshotCommand>("Add Graphics Template", seq, std::vector<TrackPtr>{track},
                                                      [=, &seq]() -> Result<void> {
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

Result<void> Editor::updateTemplateClipSlots(Sequence& seq, ObjectId clipId, const Json& overrides) {
    auto [track, existing] = seq.findClip(clipId);
    if (!track || !existing) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    if (existing->kind != Clip::Kind::Generator || !existing->generator || !existing->templateState.isObject())
        return makeError("clip is not a graphics template");

    // Dry-run on a deep copy so a bad override or overlap leaves the timeline untouched.
    auto probe = Clip::fromJson(existing->toJson());
    if (!probe) return probe.error();
    Time newDur = probe.value()->duration;
    if (auto r = applyTemplateSlots(*probe.value()->generator, probe.value()->templateState, overrides, &newDur); !r)
        return r.error();
    if (newDur != probe.value()->duration) {
        if (track->overlaps(probe.value()->start, probe.value()->start + newDur, clipId))
            return makeError("new template duration overlaps an existing clip");
        probe.value()->duration = newDur;
    }
    const Json updatedJson = probe.value()->toJson();
    auto cmd = std::make_unique<TrackSnapshotCommand>("Edit Graphics Template", seq, std::vector<TrackPtr>{track},
                                                      [=, &seq]() -> Result<void> {
                                                          auto c = track->findClip(clipId);
                                                          if (!c) return makeError("clip not found");
                                                          auto next = Clip::fromJson(updatedJson);
                                                          if (!next) return next.error();
                                                          *c = *next.value();
                                                          track->sortClips();
                                                          seq.touch();
                                                          return {};
                                                      });
    return m_history.push(std::move(cmd));
}

Result<ClipPtr> Editor::addAdjustmentClip(Sequence& seq, ObjectId trackId, Time start, Time duration,
                                         const std::string& clipName) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track || track->type != TrackType::Video) return makeError("video track not found");
    if (track->locked) return makeError("track is locked");
    if (duration <= Time{}) return makeError("clip has no duration");
    if (track->overlaps(start, start + duration)) return makeError("clip overlaps an existing clip");
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Adjustment;
    clip->name = clipName.empty() ? "Adjustment Layer" : clipName;
    clip->start = start;
    clip->duration = duration;
    clip->useAudio = false;  // it has nothing of its own to play; its effects are picture only
    auto cmd = std::make_unique<TrackSnapshotCommand>("Add Adjustment Layer", seq, std::vector<TrackPtr>{track}, [=, &seq]() -> Result<void> {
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

Result<ClipPtr> Editor::addClipCopy(Sequence& seq, ObjectId trackId, const Clip& source, Time start,
                                   std::optional<Time> duration) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    if (track->locked) return makeError("track is locked");
    auto copied = Clip::fromJson(source.toJson());
    if (!copied) return copied.error();
    ClipPtr clip = copied.value();
    clip->id = generateId();
    clip->linkGroup = 0;  // a link group is the clips of one sequence: the copy is not part of that group
    clip->start = start;
    if (duration) clip->duration = *duration;
    if (clip->duration <= Time{}) return makeError("clip has no duration");
    // A track carries one medium: the copy keeps the half the target track can play.
    if (track->type == TrackType::Audio) clip->useVideo = false;
    if (track->type == TrackType::Video) clip->useAudio = false;
    if (track->overlaps(clip->start, clip->end())) return makeError("clip overlaps an existing clip");
    auto cmd = std::make_unique<TrackSnapshotCommand>("Copy Clip", seq, std::vector<TrackPtr>{track}, [=, &seq]() -> Result<void> {
        auto again = Clip::fromJson(clip->toJson());
        if (!again) return again.error();
        track->clips.push_back(again.value());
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

Result<ClipPtr> Editor::addNestedClip(Sequence& seq, ObjectId trackId, ObjectId nestedSeq, Time start,
                                      std::optional<Time> duration) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    if (track->locked) return makeError("track is locked");
    SequencePtr ns = m_project->findSequence(nestedSeq);
    if (!ns) return makeError("sequence not found");
    if (ns.get() == &seq || m_project->sequenceUses(*ns, seq.id)) return makeError("a sequence cannot contain itself");
    auto clip = std::make_shared<Clip>();
    clip->kind = Clip::Kind::Nested;
    clip->nestedSequence = ns->id;
    clip->name = ns->name;
    clip->start = start;
    clip->duration = duration.value_or(ns->duration());
    if (track->type == TrackType::Audio) clip->useVideo = false;
    if (clip->duration <= Time{}) return makeError("nested sequence is empty");
    if (track->overlaps(clip->start, clip->end())) return makeError("clip overlaps an existing clip");
    auto r = m_history.push(std::make_unique<TrackSnapshotCommand>("Add Nested Sequence", seq, std::vector<TrackPtr>{track},
        [=, &seq]() -> Result<void> {
            track->clips.push_back(Clip::fromJson(clip->toJson()).value());
            track->sortClips();
            seq.touch();
            return {};
        }));
    if (!r) return r.error();
    return track->findClip(clip->id);
}

Result<ClipPtr> Editor::nestClips(Sequence& seq, const std::vector<ObjectId>& clipIds, const std::string& nestName) {
    if (clipIds.empty()) return makeError("no clips to nest");
    // Which clips, on which tracks (by index, so the nested sequence keeps their vertical order).
    struct Pick { TrackPtr track; ClipPtr clip; size_t index; };
    std::vector<Pick> picks;
    Time t0, t1;
    for (ObjectId id : clipIds) {
        auto [track, clip] = seq.findClip(id);
        if (!clip) return makeError("clip not found");
        if (track->locked) return makeError("track is locked");
        const auto& list = track->type == TrackType::Video ? seq.videoTracks : seq.audioTracks;
        const size_t index = static_cast<size_t>(std::find(list.begin(), list.end(), track) - list.begin());
        if (picks.empty() || clip->start < t0) t0 = clip->start;
        if (picks.empty() || clip->end() > t1) t1 = clip->end();
        picks.push_back({track, clip, index});
    }
    std::vector<size_t> vIdx, aIdx;
    for (const auto& p : picks) {
        auto& idx = p.track->type == TrackType::Video ? vIdx : aIdx;
        if (std::find(idx.begin(), idx.end(), p.index) == idx.end()) idx.push_back(p.index);
    }
    std::sort(vIdx.begin(), vIdx.end());
    std::sort(aIdx.begin(), aIdx.end());

    // Where the nested clip goes: lowest video track of the selection, else lowest audio track.
    TrackPtr target = !vIdx.empty() ? seq.videoTracks[vIdx.front()] : seq.audioTracks[aIdx.front()];
    for (const auto& c : target->clips) {
        const bool picked = std::any_of(picks.begin(), picks.end(), [&](const Pick& p) { return p.clip == c; });
        if (!picked && c->start < t1 && t0 < c->end()) return makeError("another clip on the target track is in the nest range");
    }

    // The new sequence: same format, transparent where nothing is drawn (lower tracks show through).
    auto ns = std::make_shared<Sequence>();
    ns->name = nestName.empty() ? "Nested Sequence " + std::to_string(m_project->sequences.size()) : nestName;
    ns->width = seq.width;
    ns->height = seq.height;
    ns->frameRate = seq.frameRate;
    ns->audioFormat = seq.audioFormat;
    ns->background = Color(0, 0, 0, 0);
    auto addTracks = [&](const std::vector<size_t>& idx, const std::vector<TrackPtr>& from, std::vector<TrackPtr>& to) {
        for (size_t k = 0; k < idx.size(); ++k) {
            auto t = std::make_shared<Track>();
            const Track& src = *from[idx[k]];
            t->type = src.type;
            t->name = (src.type == TrackType::Video ? "V" : "A") + std::to_string(k + 1);
            to.push_back(t);
        }
    };
    addTracks(vIdx, seq.videoTracks, ns->videoTracks);
    addTracks(aIdx, seq.audioTracks, ns->audioTracks);
    for (const auto& p : picks) {
        const bool video = p.track->type == TrackType::Video;
        const auto& idx = video ? vIdx : aIdx;
        const size_t k = static_cast<size_t>(std::find(idx.begin(), idx.end(), p.index) - idx.begin());
        auto copy = Clip::fromJson(p.clip->toJson());
        if (!copy) return copy.error();
        copy.value()->start = p.clip->start - t0;
        (video ? ns->videoTracks : ns->audioTracks)[k]->clips.push_back(copy.value());
    }
    for (auto* list : {&ns->videoTracks, &ns->audioTracks})
        for (auto& t : *list) t->sortClips();

    auto nested = std::make_shared<Clip>();
    nested->kind = Clip::Kind::Nested;
    nested->nestedSequence = ns->id;
    nested->name = ns->name;
    nested->start = t0;
    nested->duration = t1 - t0;
    if (target->type == TrackType::Audio) nested->useVideo = false;

    std::vector<TrackPtr> affected;
    for (const auto& p : picks)
        if (std::find(affected.begin(), affected.end(), p.track) == affected.end()) affected.push_back(p.track);
    std::vector<ObjectId> ids = clipIds;
    const Json nestedJson = nested->toJson();
    auto edit = std::make_unique<TrackSnapshotCommand>("Nest", seq, affected, [affected, ids, target, nestedJson, &seq]() -> Result<void> {
        for (const auto& t : affected)
            std::erase_if(t->clips, [&](const ClipPtr& c) { return std::find(ids.begin(), ids.end(), c->id) != ids.end(); });
        target->clips.push_back(Clip::fromJson(nestedJson).value());
        target->sortClips();
        seq.touch();
        return {};
    });
    if (auto r = m_history.push(std::make_unique<AddSequenceCommand>(*m_project, ns, std::move(edit))); !r) return r.error();
    return target->findClip(nested->id);
}

Result<SequencePtr> Editor::duplicateSequence(const Sequence& seq, const std::string& name) {
    Result<SequencePtr> made = [&] {
        std::shared_lock lock(m_project->lock);
        return Sequence::fromJson(seq.toJson());
    }();
    if (!made) return made.error();
    const SequencePtr& copy = made.value();
    // Nothing of the copy may answer to an id of the first one. What pointed at a track, a link or a group of it points
    // at the copy's own.
    std::map<ObjectId, ObjectId> now;
    const auto renew = [&now](ObjectId& id) {
        if (!id) return;
        const auto [it, fresh] = now.try_emplace(id, 0);
        if (fresh) it->second = generateId();
        id = it->second;
    };
    renew(copy->id);
    for (Marker& m : copy->markers) m.id = generateId();
    for (const auto* list : {&copy->videoTracks, &copy->audioTracks, &copy->submixes})
        for (const TrackPtr& t : *list) renew(t->id);
    renew(copy->mix->id);
    const auto strip = [&](Track& t) {
        if (const auto it = now.find(t.output); it != now.end()) t.output = it->second;
        for (Send& s : t.sends)
            if (const auto it = now.find(s.to); it != now.end()) s.to = it->second;
    };
    for (const auto* list : {&copy->videoTracks, &copy->audioTracks, &copy->submixes})
        for (const TrackPtr& t : *list) {
            strip(*t);
            for (const ClipPtr& c : t->clips) {
                c->id = generateId();
                renew(c->linkGroup);
                renew(c->group);
                for (Marker& m : c->markers) m.id = generateId();
            }
        }
    copy->name = name.empty() ? seq.name + " Copy" : name;
    if (auto r = m_history.push(std::make_unique<AddSequenceCommand>(*m_project, copy, nullptr)); !r) return r.error();
    return copy;
}

Result<void> Editor::setClipSpeed(Sequence& seq, ObjectId clipId, Rational speed, bool reverse, bool maintainPitch, bool ripple) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    if (clip->kind == Clip::Kind::Generator) return makeError("speed applies to media, linked and nested clips");
    if (!clip->timeRemap.empty()) return makeError("the clip has time remapping (clear it first)");
    if (speed < Rational(1, 100) || speed > Rational(100)) return makeError("speed must be between 1% and 10000%");
    const Time newDuration = clip->sourceSpan() / speed;
    const Time delta = newDuration - clip->duration;
    const Time oldEnd = clip->end();
    if (!ripple && delta > Time{} && track->overlaps(clip->start, clip->start + newDuration, clipId))
        return makeError("the new duration overlaps the next clip (use ripple)");
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Speed/Duration", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, speed, reverse, maintainPitch, ripple, newDuration, delta, oldEnd, &seq]() -> Result<void> {
            if (ripple)
                for (auto& c : track->clips)
                    if (c->id != clipId && c->start >= oldEnd) c->start += delta;
            ClipPtr c = track->findClip(clipId);
            c->speed = speed;
            c->reverse = reverse;
            c->maintainPitch = maintainPitch;
            c->duration = newDuration;
            track->sortClips();
            seq.touch();
            return {};
        }));
}

Result<void> Editor::setTimeRemap(Sequence& seq, ObjectId clipId, TimeRemapCurve curve) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    if (clip->kind == Clip::Kind::Generator) return makeError("time remapping applies to media, linked and nested clips");
    curve.normalize();
    for (const auto& k : curve.keys)
        if (k.speed < Rational(-100) || k.speed > Rational(100)) return makeError("speed keys must be within -10000% .. 10000%");
    return m_history.push(std::make_unique<TrackSnapshotCommand>(curve.empty() ? "Remove Time Remapping" : "Time Remapping", seq,
        std::vector<TrackPtr>{track}, [track = track, clipId, curve, &seq]() -> Result<void> {
            ClipPtr c = track->findClip(clipId);
            c->timeRemap = curve;
            if (!curve.empty()) { c->speed = Rational(1); c->reverse = false; } // the curve replaces constant speed
            seq.touch();
            return {};
        }));
}

Result<void> Editor::insertFrameHold(Sequence& seq, ObjectId clipId, Time at, Time length, bool ripple) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    if (clip->kind == Clip::Kind::Generator) return makeError("frame holds apply to media, linked and nested clips");
    const Time l = at - clip->start;
    if (l <= Time{} || l >= clip->duration || length <= Time{}) return makeError("hold must start inside the clip");
    if (!ripple && track->overlaps(clip->end(), clip->end() + length, clipId))
        return makeError("the longer clip overlaps the next clip (use ripple)");
    // Current mapping as a curve (constant speed / reverse included), then 0 for `length` at l.
    TimeRemapCurve c = clip->timeRemap;
    if (c.empty()) {
        if (clip->reverse) return makeError("frame hold on a reversed clip: use time remapping keys");
        c.keys.push_back(SpeedKey{Time{}, clip->speed, false});
    }
    const Rational after = c.speedAt(l);
    TimeRemapCurve head = c.slice(Time{}, l), tail = c.slice(l, clip->duration);
    TimeRemapCurve out = head;
    out.keys.push_back(SpeedKey{l, Rational(0), false});
    for (auto k : tail.keys) { k.at = k.at + l + length; out.keys.push_back(k); }
    if (tail.keys.empty()) out.keys.push_back(SpeedKey{l + length, after, false});
    out.normalize();
    const Time oldEnd = clip->end();
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Frame Hold", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, out, length, ripple, oldEnd, &seq]() -> Result<void> {
            if (ripple)
                for (auto& o : track->clips)
                    if (o->id != clipId && o->start >= oldEnd) o->start += length;
            ClipPtr x = track->findClip(clipId);
            x->timeRemap = out;
            x->speed = Rational(1);
            x->duration += length;
            track->sortClips();
            seq.touch();
            return {};
        }));
}

Result<void> Editor::rateStretchClip(Sequence& seq, ObjectId clipId, Time newDuration) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (newDuration <= Time{}) return makeError("duration must be positive");
    return setClipSpeed(seq, clipId, clip->sourceSpan() / newDuration, clip->reverse, clip->maintainPitch, false);
}

Result<void> Editor::edit(Sequence& seq, const std::string& label, std::function<Result<void>()> apply) {
    std::vector<TrackPtr> all;
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (const auto& t : *list) all.push_back(t);
    return m_history.push(std::make_unique<TrackSnapshotCommand>(label, seq, all, [apply = std::move(apply), &seq]() -> Result<void> {
        if (auto r = apply(); !r) return r;
        seq.touch();
        return {};
    }));
}

Result<void> Editor::editMixer(Sequence& seq, const std::string& label, std::function<Result<void>()> apply) {
    return m_history.push(std::make_unique<MixerCommand>(label, seq, std::move(apply)));
}

Result<TrackPtr> Editor::addSubmix(Sequence& seq, const std::string& name) {
    auto t = std::make_shared<Track>();
    t->type = TrackType::Audio;
    t->name = name;
    for (std::size_t n = seq.submixes.size() + 1; t->name.empty(); ++n) {
        const std::string next = "Submix " + std::to_string(n);
        if (std::none_of(seq.submixes.begin(), seq.submixes.end(), [&](const TrackPtr& s) { return s->name == next; })) t->name = next;
    }
    if (auto r = editMixer(seq, "Add Submix", [&seq, t]() -> Result<void> {
            seq.submixes.push_back(t);
            return {};
        }); !r)
        return r.error();
    return t;
}

Result<void> Editor::removeSubmix(Sequence& seq, ObjectId submix) {
    if (!seq.findSubmix(submix)) return makeError("submix not found");
    return editMixer(seq, "Delete Submix", [&seq, submix]() -> Result<void> {
        for (const auto* list : {&seq.videoTracks, &seq.audioTracks, &seq.submixes})
            for (const auto& t : *list) {
                if (t->output == submix) t->output = 0;
                std::erase_if(t->sends, [&](const Send& s) { return s.to == submix; });
            }
        std::erase_if(seq.submixes, [&](const TrackPtr& t) { return t->id == submix; });
        return {};
    });
}

Result<void> Editor::routeStrip(Sequence& seq, ObjectId strip, ObjectId to) {
    const TrackPtr t = seq.findStrip(strip);
    if (!t || t == seq.mix) return makeError("track not found");
    if (to && !seq.findSubmix(to)) return makeError("submix not found");
    if (to && seq.reaches(to, strip)) return makeError("this submix already plays into that track");
    return editMixer(seq, "Track Output", [t, to]() -> Result<void> {
        t->output = to;
        return {};
    });
}

Result<void> Editor::setSend(Sequence& seq, ObjectId strip, std::size_t index, const Send& send) {
    const TrackPtr t = seq.findStrip(strip);
    if (!t || t == seq.mix) return makeError("track not found");
    if (index > t->sends.size() || index >= Sequence::kMaxSends) return makeError("send not found");
    if (send.to && !seq.findSubmix(send.to)) return makeError("submix not found");
    if (send.to && seq.reaches(send.to, strip)) return makeError("this submix already plays into that track");
    return editMixer(seq, send.to ? "Send" : "Remove Send", [t, index, send]() -> Result<void> {
        if (!send.to) {
            if (index < t->sends.size()) t->sends.erase(t->sends.begin() + std::ptrdiff_t(index));
        } else if (index == t->sends.size()) {
            t->sends.push_back(send);
        } else {
            t->sends[index] = send;
        }
        return {};
    });
}

Result<void> Editor::removeClip(Sequence& seq, ObjectId clipId) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (m_linkedSelection && clip->linkGroup) return removeLinked(seq, clipId);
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
    if (m_linkedSelection && clip->linkGroup) return moveLinked(seq, clipId, newStart, newTrackId);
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
    if (m_linkedSelection && clip->linkGroup) return trimLinked(seq, clipId, newStart, newDuration);
    if (newDuration <= Time{}) return makeError("duration must be positive");
    // Source range of the trimmed clip (speed and reverse aware).
    const Time l0 = newStart - clip->start;
    const Time newSourceIn = clip->sourceInFor(l0, l0 + newDuration);
    if (clip->kind == Clip::Kind::Media && clip->timeRemap.empty() && newSourceIn < Time{})
        return makeError("not enough media before in-point");
    if (clip->kind == Clip::Kind::Media && clip->timeRemap.empty()) {
        auto info = m_project->media.probe(clip->mediaPath);
        if (info && !info.value().isStill && !clip->remix && newSourceIn + newDuration * clip->speed > info.value().duration + Rational(1, 1000))
            return makeError("not enough media after out-point");
        if (clip->keepOut > Time{} && (newSourceIn < clip->keepIn - Rational(1, 1000) || newSourceIn + newDuration * clip->speed > clip->keepOut + Rational(1, 1000)))
            return makeError(clip->name + " stays inside its subclip");
    }
    if (track->overlaps(newStart, newStart + newDuration, clipId)) return makeError("trim overlaps a clip");
    return m_history.push(std::make_unique<TrackSnapshotCommand>("Trim Clip", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, newStart, newDuration, newSourceIn, l0, &seq]() -> Result<void> {
            ClipPtr c = track->findClip(clipId);
            if (!c->timeRemap.empty()) c->timeRemap = c->timeRemap.slice(l0, l0 + newDuration);
            c->sourceIn = newSourceIn;
            c->start = newStart;
            c->duration = newDuration;
            c->shiftKeyframes(Time{} - l0);
            track->sortClips();
            seq.touch();
            return {};
        }));
}

Result<ClipPtr> Editor::splitClip(Sequence& seq, ObjectId clipId, Time t) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (m_linkedSelection && clip->linkGroup) return splitLinked(seq, clipId, t);
    if (t <= clip->start || t >= clip->end()) return makeError("split point outside clip");
    ObjectId rightId = generateId();
    auto r = m_history.push(std::make_unique<TrackSnapshotCommand>("Razor", seq, std::vector<TrackPtr>{track},
        [track = track, clipId, t, rightId, &seq]() -> Result<void> {
            ClipPtr left = track->findClip(clipId);
            auto right = left->clone();
            right->id = rightId;
            right->start = t;
            right->duration = left->end() - t;
            const Time cut = t - left->start;
            right->sourceIn = left->sourceInFor(cut, left->duration);
            right->transitionIn.reset();
            left->transitionOut.reset();
            right->fadeIn = left->fadeOut = Time{};
            right->shiftKeyframes(Time{} - cut);
            if (!left->timeRemap.empty()) {
                right->timeRemap = left->timeRemap.slice(cut, left->duration);
                left->timeRemap = left->timeRemap.slice(Time{}, cut);
            }
            left->sourceIn = left->sourceInFor(Time{}, cut);
            left->duration = cut;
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
            auto& all = track->findClip(clipId)->effects;
            all.insert(all.end() - (!all.empty() && all.back()->typeName() == kOpacityMask ? 1 : 0), nodeFromJson(fxJson));  // the opacity stays the last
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

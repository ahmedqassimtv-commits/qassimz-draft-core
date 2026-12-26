// Draft Core engine (EffectDraft Suite) - Project panel: imported media and bins, their JSON, and the Editor
// operations on them. Each operation is one undo step (a before/after copy of the panel, which is small:
// names and paths, never media data).
#include <algorithm>
#include <filesystem>
#include <set>

#include "qd/media/Media.h"
#include "qd/project/Project.h"

namespace qd {

const Bin* ProjectPanel::findBin(ObjectId id) const {
    for (const auto& b : bins)
        if (b.id == id) return &b;
    return nullptr;
}

const MediaItem* ProjectPanel::findItem(ObjectId id) const {
    for (const auto& m : items)
        if (m.id == id) return &m;
    return nullptr;
}

const MediaItem* ProjectPanel::findPath(const std::string& path) const {
    for (const auto& m : items)
        if (m.path == path && !m.isSubclip()) return &m;
    return nullptr;
}

bool ProjectPanel::binInside(ObjectId bin, ObjectId ancestor) const {
    for (int guard = 0; bin && guard < 1000; ++guard) {
        if (bin == ancestor) return true;
        const Bin* b = findBin(bin);
        if (!b) return false;
        bin = b->parent;
    }
    return false;
}

Json ProjectPanel::toJson() const {
    Json j = Json::object();
    Json bj = Json::array();
    for (const auto& b : bins) {
        Json o = Json::object();
        o["id"] = Json(b.id);
        o["name"] = b.name;
        if (b.parent) o["parent"] = Json(b.parent);
        if (!b.search.empty()) o["search"] = b.search;
        bj.push(std::move(o));
    }
    Json ij = Json::array();
    for (const auto& m : items) {
        Json o = Json::object();
        o["id"] = Json(m.id);
        o["path"] = m.path;
        o["name"] = m.name;
        if (m.bin) o["bin"] = Json(m.bin);
        if (m.label) o["label"] = static_cast<int64_t>(m.label);
        if (m.x >= 0 && m.y >= 0) {
            o["x"] = double(m.x);
            o["y"] = double(m.y);
        }
        if (m.isSubclip()) {
            o["in"] = timeToJson(m.in);
            o["out"] = timeToJson(m.out);
            if (m.held) o["held"] = true;
            if (m.soundOnly) o["soundOnly"] = true;
            if (m.channels) o["channels"] = static_cast<int64_t>(m.channels);
        }
        ij.push(std::move(o));
    }
    j["bins"] = std::move(bj);
    j["items"] = std::move(ij);
    if (!offline.empty()) {
        Json oj = Json::array();
        for (const auto& path : offline) oj.push(path);
        j["offline"] = std::move(oj);
    }
    if (!interpret.empty()) {
        Json ij2 = Json::array();
        for (const auto& [path, how] : interpret) {
            Json o = Json::object();
            o["path"] = path;
            if (how.fps > Rational(0)) o["fps"] = timeToJson(how.fps);
            if (how.ignoreAlpha) o["ignoreAlpha"] = true;
            if (how.invertAlpha) o["invertAlpha"] = true;
            ij2.push(std::move(o));
        }
        j["interpret"] = std::move(ij2);
    }
    return j;
}

Result<ProjectPanel> ProjectPanel::fromJson(const Json& j) {
    ProjectPanel p;
    if (j.contains("bins"))
        for (const auto& o : j.at("bins").asArray())
            p.bins.push_back({o.at("id").asU64(generateId()), o.at("name").asString(), o.at("parent").asU64(0), o.contains("search") ? o.at("search").asString() : std::string()});
    if (j.contains("items"))
        for (const auto& o : j.at("items").asArray()) {
            MediaItem m;
            m.id = o.at("id").asU64(generateId());
            m.path = o.at("path").asString();
            m.name = o.at("name").asString();
            m.bin = o.at("bin").asU64(0);
            m.label = static_cast<int>(std::clamp<int64_t>(o.at("label").asInt(0), 0, kLabelCount));
            if (m.path.empty()) return makeError("project panel item without a file path");
            if (o.contains("x") && o.contains("y")) {
                m.x = float(std::clamp(o.at("x").asNumber(-1), -1.0, 10000.0));
                m.y = float(std::clamp(o.at("y").asNumber(-1), -1.0, 10000.0));
            }
            if (o.contains("out")) {
                m.in = timeFromJson(o.at("in"));
                m.out = timeFromJson(o.at("out"));
                m.held = o.at("held").asBool(false);
                m.soundOnly = o.at("soundOnly").asBool(false);
                m.channels = static_cast<int>(std::clamp<int64_t>(o.at("channels").asInt(0), 0, 4));
                if (m.in < Time{} || m.out <= m.in) return makeError("a subclip without a length");
            }
            p.items.push_back(std::move(m));
        }
    if (j.contains("offline"))
        for (const auto& o : j.at("offline").asArray()) p.offline.insert(o.asString());
    if (j.contains("interpret"))
        for (const auto& o : j.at("interpret").asArray()) {
            Interpretation how;
            if (o.contains("fps")) how.fps = timeFromJson(o.at("fps"));
            if (how.fps < Rational(0) || how.fps > Rational(1000)) return makeError("a file read at an impossible rate");
            how.ignoreAlpha = o.at("ignoreAlpha").asBool(false);
            how.invertAlpha = o.at("invertAlpha").asBool(false);
            if (!how.plain()) p.interpret[o.at("path").asString()] = how;
        }
    // A bin or item pointing at a bin that is not there goes to the top level rather than vanishing.
    for (auto& b : p.bins)
        if (b.parent && (!p.findBin(b.parent) || b.parent == b.id)) b.parent = 0;
    for (auto& m : p.items)
        if (m.bin && !p.findBin(m.bin)) m.bin = 0;
    return p;
}

// ---------------------------------------------------------------- Editor operations
namespace {

class PanelCommand : public Command {
public:
    PanelCommand(Project& project, std::string label, ProjectPanel after)
        : m_project(project), m_label(std::move(label)), m_before(project.panel), m_after(std::move(after)) {}
    std::string name() const override { return m_label; }
    Result<void> redo() override { show(m_after); return {}; }
    void undo() override { show(m_before); }

private:
    void show(const ProjectPanel& panel) {
        if (m_project.panel.offline != panel.offline) {
            m_project.media.setOffline(panel.offline);
            for (const auto& s : m_project.sequences) s->touch();  // what they show changes with it
        }
        if (m_project.panel.interpret != panel.interpret) {
            m_project.media.setInterpretations(panel.interpret);
            for (const auto& s : m_project.sequences) s->touch();
        }
        m_project.panel = panel;
    }
    Project& m_project;
    std::string m_label;
    ProjectPanel m_before, m_after;
};

} // namespace

Result<void> Editor::editPanel(const std::string& label, const std::function<Result<void>(ProjectPanel&)>& apply) {
    ProjectPanel next;
    {
        std::shared_lock read(m_project->lock);
        next = m_project->panel;
    }
    if (auto r = apply(next); !r) return r;
    return m_history.push(std::make_unique<PanelCommand>(*m_project, label, std::move(next)));
}

Result<ImportReport> Editor::importMedia(const std::vector<std::string>& paths, ObjectId bin) {
    ImportReport report;
    std::vector<MediaItem> added;
    {
        std::shared_lock read(m_project->lock);
        if (bin && !m_project->panel.findBin(bin)) return makeError("that bin is not in the project");
        std::set<std::string> seen;
        for (const auto& raw : paths) {
            std::error_code ec;
            std::filesystem::path fp(raw);
            const std::string path = std::filesystem::absolute(fp, ec).lexically_normal().string();
            if (const MediaItem* have = m_project->panel.findPath(path)) {  // already imported: point at it
                report.existing.push_back(have->id);
                continue;
            }
            if (!seen.insert(path).second) continue;
            auto info = m_project->media.probe(path);
            if (!info) { report.failed.push_back({raw, info.error().message}); continue; }
            if (!info.value().hasVideo && !info.value().hasAudio) {
                report.failed.push_back({raw, "no video or audio in this file"});
                continue;
            }
            MediaItem m;
            m.id = generateId();
            m.path = path;
            m.name = fp.filename().string();
            m.bin = bin;
            added.push_back(m);
        }
    }
    if (added.empty()) return report;
    for (const auto& m : added) report.imported.push_back(m.id);
    const std::string label = added.size() == 1 ? "Import " + added.front().name
                                                 : "Import " + std::to_string(added.size()) + " files";
    auto r = editPanel(label, [&](ProjectPanel& p) -> Result<void> {
        p.items.insert(p.items.end(), added.begin(), added.end());
        return {};
    });
    if (!r) return r.error();
    return report;
}

namespace {
Result<void> checkPart(const Result<MediaInfo>& info, Time in, Time out) {
    if (!info) return info.error();
    if (info.value().isStill) return makeError("a still picture has no parts");
    if (in < Time{} || out <= in) return makeError("a subclip's end must come after its start");
    if (out > info.value().duration + Rational(1, 1000)) return makeError("a subclip cannot be longer than its file");
    return {};
}
}  // namespace

Result<ObjectId> Editor::addSubclip(const std::string& path, const std::string& name, Time in, Time out) {
    if (name.empty()) return makeError("a name cannot be empty");
    if (auto r = checkPart(m_project->media.probe(path), in, out); !r) return r.error();
    MediaItem m;
    m.id = generateId();
    m.path = path;
    m.name = name;
    m.in = in;
    m.out = out;
    auto r = editPanel("Make Subclip", [&](ProjectPanel& p) -> Result<void> {
        if (const MediaItem* whole = p.findPath(path)) m.bin = whole->bin;
        p.items.push_back(m);
        return {};
    });
    if (!r) return r.error();
    return m.id;
}

Result<void> Editor::editSubclip(ObjectId id, const std::string& name, Time in, Time out, bool whole) {
    if (name.empty()) return makeError("a name cannot be empty");
    std::string path;
    {
        std::shared_lock read(m_project->lock);
        const MediaItem* m = m_project->panel.findItem(id);
        if (!m || !m->isSubclip()) return makeError("this is not a subclip");
        path = m->path;
        if (whole && m_project->panel.findPath(path)) return makeError("the whole file is in the project already");
    }
    if (!whole)
        if (auto r = checkPart(m_project->media.probe(path), in, out); !r) return r;
    return editPanel("Edit Subclip", [&](ProjectPanel& p) -> Result<void> {
        for (auto& m : p.items)
            if (m.id == id) {
                m.name = name;
                m.in = whole ? Time{} : in;
                m.out = whole ? Time{} : out;
                if (whole) m.soundOnly = false, m.channels = 0;
            }
        return {};
    });
}

Result<void> Editor::holdSubclip(ObjectId id, bool on) {
    return editPanel("Edit Subclip", [&](ProjectPanel& p) -> Result<void> {
        for (auto& m : p.items)
            if (m.id == id && m.isSubclip()) return m.held = on, Result<void>{};
        return makeError("this is not a subclip");
    });
}

Result<std::vector<ObjectId>> Editor::soundItems(const std::vector<ObjectId>& items, bool apart) {
    std::vector<MediaItem> made;
    for (const ObjectId id : items) {
        MediaItem from;
        {
            std::shared_lock read(m_project->lock);
            const MediaItem* m = m_project->panel.findItem(id);
            if (!m) return makeError("the item is not in the project");
            from = *m;
        }
        const auto info = m_project->media.probe(from.path);
        if (!info) return info.error();
        if (!info.value().hasAudio) return makeError(from.name + " has no sound");
        if (apart && from.channels) return makeError(from.name + " is one side already");
        if (apart && info.value().channels != 2) return makeError(from.name + " is not stereo: its sound has " + std::to_string(info.value().channels) + " channel(s)");
        if (!from.isSubclip()) from.in = Time{}, from.out = info.value().duration;
        from.soundOnly = true;
        from.x = from.y = -1;
        // "Zoom.wav" gives "Zoom Left": the ending is the file's, and the narrow tiles need the room.
        const std::string ending = std::filesystem::path(from.path).extension().string();
        const std::string name = !ending.empty() && from.name.size() > ending.size() && from.name.ends_with(ending) ? from.name.substr(0, from.name.size() - ending.size()) : from.name;
        for (int side = apart ? 1 : 0; side <= (apart ? 2 : 0); ++side) {
            from.id = generateId();
            from.name = name + (side == 1 ? " Left" : side == 2 ? " Right" : " Audio Extracted");
            if (apart) from.channels = side;
            made.push_back(from);
        }
    }
    if (made.empty()) return makeError("no clip was chosen");
    std::vector<ObjectId> ids;
    for (const MediaItem& m : made) ids.push_back(m.id);
    auto r = editPanel(apart ? "Breakout to Mono" : "Extract Audio", [&](ProjectPanel& p) -> Result<void> {
        p.items.insert(p.items.end(), made.begin(), made.end());
        return {};
    });
    if (!r) return r.error();
    return ids;
}

Result<void> Editor::setMediaOffline(const std::vector<std::string>& paths, bool offline) {
    if (paths.empty()) return makeError("no media selected");
    return editPanel(offline ? "Make Offline" : "Link Media", [&](ProjectPanel& p) -> Result<void> {
        for (const auto& path : paths) {
            if (offline) p.offline.insert(path);
            else p.offline.erase(path);
        }
        return {};
    });
}

Result<ObjectId> Editor::addSearchBin(const std::string& words, ObjectId parent) {
    if (words.empty()) return makeError("a search bin needs something to search for");
    const ObjectId id = generateId();
    auto r = editPanel("New Search Bin", [&](ProjectPanel& p) -> Result<void> {
        if (parent && !p.findBin(parent)) return makeError("parent bin is not in the project");
        p.bins.push_back({id, words, parent, words});
        return {};
    });
    if (!r) return r.error();
    return id;
}

Result<void> Editor::placePanelItems(const std::vector<std::pair<ObjectId, std::pair<float, float>>>& places) {
    return editPanel("Arrange", [&](ProjectPanel& p) -> Result<void> {
        for (const auto& [id, at] : places)
            for (auto& m : p.items)
                if (m.id == id) {
                    m.x = std::max(0.f, at.first);
                    m.y = std::max(0.f, at.second);
                }
        return {};
    });
}

Result<ObjectId> Editor::addBin(const std::string& name, ObjectId parent) {
    const ObjectId id = generateId();
    auto r = editPanel("New Bin", [&](ProjectPanel& p) -> Result<void> {
        if (parent && !p.findBin(parent)) return makeError("parent bin is not in the project");
        std::string n = name;
        if (n.empty()) {  // Premiere: "Bin", "Bin 01", "Bin 02"...
            auto taken = [&](const std::string& s) {
                return std::any_of(p.bins.begin(), p.bins.end(), [&](const Bin& b) { return b.parent == parent && b.name == s; });
            };
            n = "Bin";
            for (int i = 1; taken(n); ++i) n = std::string("Bin ") + (i < 10 ? "0" : "") + std::to_string(i);
        }
        p.bins.push_back({id, n, parent, {}});
        return {};
    });
    if (!r) return r.error();
    return id;
}

Result<void> Editor::renamePanelEntry(ObjectId id, const std::string& name) {
    if (name.empty()) return makeError("a name cannot be empty");
    return editPanel("Rename", [&](ProjectPanel& p) -> Result<void> {
        for (auto& b : p.bins)
            if (b.id == id) { b.name = name; return {}; }
        for (auto& m : p.items)
            if (m.id == id) { m.name = name; return {}; }
        return makeError("nothing with that id in the project panel");
    });
}

Result<void> Editor::setPanelLabel(const std::vector<ObjectId>& ids, int label) {
    if (label < 0 || label > kLabelCount) return makeError("label must be 0 to 16");
    return editPanel("Label", [&](ProjectPanel& p) -> Result<void> {
        int n = 0;
        for (auto& m : p.items)
            if (std::find(ids.begin(), ids.end(), m.id) != ids.end()) { m.label = label; ++n; }
        if (!n) return makeError("no project items selected");
        return {};
    });
}

Result<void> Editor::movePanelEntries(const std::vector<ObjectId>& ids, ObjectId bin) {
    return editPanel("Move to Bin", [&](ProjectPanel& p) -> Result<void> {
        if (bin && !p.findBin(bin)) return makeError("that bin is not in the project");
        if (bin && !p.findBin(bin)->search.empty()) return makeError("a search bin fills itself; nothing is put into it");
        int n = 0;
        for (auto& b : p.bins)
            if (std::find(ids.begin(), ids.end(), b.id) != ids.end()) {
                if (p.binInside(bin, b.id)) return makeError("a bin cannot go inside itself");
                b.parent = bin;
                ++n;
            }
        for (auto& m : p.items)
            if (std::find(ids.begin(), ids.end(), m.id) != ids.end()) { m.bin = bin; ++n; }
        if (!n) return makeError("nothing selected to move");
        return {};
    });
}

Result<void> Editor::removePanelEntries(const std::vector<ObjectId>& ids) {
    return editPanel("Clear", [&](ProjectPanel& p) -> Result<void> {
        // A removed bin takes everything inside it (Premiere asks first; the interface does that).
        std::set<ObjectId> goneBins;
        for (const auto& b : p.bins)
            for (ObjectId id : ids)
                if (p.binInside(b.id, id)) goneBins.insert(b.id);
        const size_t before = p.bins.size() + p.items.size();
        std::erase_if(p.bins, [&](const Bin& b) { return goneBins.count(b.id) > 0; });
        std::erase_if(p.items, [&](const MediaItem& m) {
            return goneBins.count(m.bin) > 0 || std::find(ids.begin(), ids.end(), m.id) != ids.end();
        });
        if (p.bins.size() + p.items.size() == before) return makeError("nothing selected to clear");
        return {};
    });
}

} // namespace qd

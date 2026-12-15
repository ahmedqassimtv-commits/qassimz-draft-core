#include "qd/project/Recovery.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "qcore/storage/recovery_journal.hpp"
#include "qd/core/Json.h"
#include "qd/core/SafeFile.h"

namespace fs = std::filesystem;

namespace qd {
namespace {

constexpr const char* kFormat = "qassimz-draft-recovery";

std::string hashKey(const std::string& key) {
    std::uint64_t h = 1469598103934665603ULL;  // FNV-1a 64
    for (unsigned char c : key) { h ^= c; h *= 1099511628211ULL; }
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

std::string opFor(const std::string& key) { return "edit-" + hashKey(key); }

std::int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::string toUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

Result<Json> readJson(const std::string& path) {
    std::ifstream f(pathFromUtf8(path), std::ios::binary);
    if (!f) return makeError("cannot open " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    return Json::parse(ss.str());
}

Result<std::unique_ptr<qcore::storage::recovery_journal>> openJournal(const fs::path& file) {
    auto r = qcore::storage::recovery_journal::open(file);
    // A corrupt journal is quarantined beside the path by qcore and open() fails once; the next open starts
    // clean. Unsaved work is then still found through the snapshot files themselves (see open()).
    if (!r.has_value()) r = qcore::storage::recovery_journal::open(file);
    if (!r.has_value()) return makeError("recovery journal: " + r.error().message);
    return std::make_unique<qcore::storage::recovery_journal>(std::move(r).take_value());
}

} // namespace

Recovery::~Recovery() = default;

std::string Recovery::snapshotFile(const std::string& key) const {
    return toUtf8(pathFromUtf8(m_dir) / (hashKey(key) + ".qdrecover"));
}

Result<std::unique_ptr<Recovery>> Recovery::open(const std::string& directory) {
    std::error_code ec;
    const fs::path dir = pathFromUtf8(directory);
    fs::create_directories(dir, ec);
    if (!fs::is_directory(dir, ec)) return makeError("cannot create the recovery folder " + directory);
    cleanupInterruptedWrites(directory);

    auto j = openJournal(dir / "recovery.journal");
    if (!j) return j.error();
    std::unique_ptr<Recovery> rec(new Recovery());
    rec->m_dir = directory;
    rec->m_journal = std::move(j.value());

    // Every open record (begin without complete) whose snapshot is readable is unsaved work from before.
    std::map<std::string, RecoveryEntry> found;  // by op
    for (const auto& op : rec->m_journal->pending()) {
        auto d = Json::parse(op.detail);
        if (!d || !d.value().isObject() || !d.value().contains("key")) continue;
        const std::string key = d.value().at("key").asString();
        if (opFor(key) != op.op) continue;
        rec->m_open.insert(key);
        RecoveryEntry e;
        e.key = key;
        e.snapshotPath = rec->snapshotFile(key);
        auto s = readJson(e.snapshotPath);
        if (!s || !s.value().isObject() || !s.value().contains("format") ||
            s.value().at("format").asString() != kFormat)
            continue;  // began but the first snapshot never landed: nothing to restore
        e.projectPath = s.value().at("project_path").asString();
        e.name = s.value().at("name").asString();
        e.timeMs = static_cast<std::int64_t>(s.value().at("time").asNumber());
        found[op.op] = std::move(e);
    }
    for (auto& [op, e] : found) rec->m_previous.push_back(std::move(e));
    std::sort(rec->m_previous.begin(), rec->m_previous.end(),
              [](const RecoveryEntry& a, const RecoveryEntry& b) { return a.timeMs > b.timeMs; });
    // Open records with nothing to restore are closed now, then the journal is rewritten without history.
    for (const auto& key : std::set<std::string>(rec->m_open)) {
        if (std::none_of(rec->m_previous.begin(), rec->m_previous.end(),
                         [&](const RecoveryEntry& e) { return e.key == key; }))
            (void)rec->close(key);
    }
    (void)rec->m_journal->compact();
    return rec;
}

Result<void> Recovery::snapshot(const Project& project, const std::string& key, const std::string& projectPath) {
    if (key.empty()) return makeError("recovery: empty project key");
    std::lock_guard lock(m_mutex);
    if (!m_open.count(key)) {
        // Record the intent first (durable), then the copy: a crash in between leaves a record with no copy,
        // which open() closes. The other order could leave a copy nobody knows about.
        Json d = Json::object();
        d["key"] = key;
        auto r = m_journal->begin(opFor(key), d.dump(0));
        if (!r.has_value()) return makeError("recovery journal: " + r.error().message);
        m_open.insert(key);
    }
    Json s = Json::object();
    s["format"] = kFormat;
    s["key"] = key;
    s["project_path"] = projectPath;
    s["name"] = project.name;
    s["time"] = nowMs();
    s["project"] = project.toJson();
    return writeFileAtomic(snapshotFile(key), s.dump(0));
}

Result<void> Recovery::close(const std::string& key) {
    std::lock_guard lock(m_mutex);
    std::error_code ec;
    fs::remove(pathFromUtf8(snapshotFile(key)), ec);
    m_previous.erase(std::remove_if(m_previous.begin(), m_previous.end(),
                                    [&](const RecoveryEntry& e) { return e.key == key; }),
                     m_previous.end());
    if (!m_open.count(key)) return {};
    // complete() closes the oldest open record for the op; close all of them (a key can be open twice when
    // two sessions crashed on the same project).
    const std::string op = opFor(key);
    for (;;) {
        const auto& pending = m_journal->pending();
        if (std::none_of(pending.begin(), pending.end(), [&](const auto& p) { return p.op == op; })) break;
        auto r = m_journal->complete(op);
        if (!r.has_value()) return makeError("recovery journal: " + r.error().message);
    }
    m_open.erase(key);
    return {};
}

std::vector<RecoveryEntry> Recovery::previousSession() const {
    std::lock_guard lock(m_mutex);
    return m_previous;
}

Result<std::shared_ptr<Project>> Recovery::restore(const std::string& key) const {
    std::string file;
    {
        std::lock_guard lock(m_mutex);
        file = snapshotFile(key);
    }
    auto s = readJson(file);
    if (!s) return makeError("no recovery copy for this project");
    if (!s.value().isObject() || !s.value().contains("project")) return makeError("damaged recovery copy");
    return Project::fromJson(s.value().at("project"));
}

} // namespace qd

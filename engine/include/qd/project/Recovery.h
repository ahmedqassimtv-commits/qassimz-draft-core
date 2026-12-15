#pragma once
// Draft Core engine - crash recovery for unsaved work (Premiere's "Auto Save" + recovery on next launch).
//
// While a project has unsaved edits, the app calls snapshot() (debounced, a couple of seconds after each
// edit). The project is written crash-safely to the recovery folder and an intent record is added to the
// recovery journal (qcore::storage::recovery_journal, merged from qassimz-core): one durable "begin" line per
// project. When the user saves or discards their edits, saved()/discard() writes the "complete" line and
// deletes the snapshot. If the app crashes, is killed or the machine loses power, the begin line has no
// complete: the next launch lists it in previousSession() and offers restore().
//
// Keys: the app gives each open project a key that is stable while it is open (its file path, or a unique
// id for an untitled project). The journal never stores more than one open record per key.
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/project/Project.h"

namespace qcore::storage { class recovery_journal; }

namespace qd {

struct RecoveryEntry {
    std::string key;           // the key the app used for this project
    std::string projectPath;   // where the project was saved before (empty: untitled)
    std::string name;          // project name, for the restore dialog
    std::string snapshotPath;  // the recovery copy
    std::int64_t timeMs = 0;   // when the last snapshot was written (Unix ms)
};

class Recovery {
public:
    // Opens (creating if needed) the recovery folder and its journal. A torn last journal line from a crash
    // is repaired; a corrupt journal is set aside by qcore and a fresh one started.
    static Result<std::unique_ptr<Recovery>> open(const std::string& directory);
    ~Recovery();
    Recovery(const Recovery&) = delete;
    Recovery& operator=(const Recovery&) = delete;

    // Writes a crash-safe copy of the project's unsaved state; records it in the journal the first time.
    Result<void> snapshot(const Project& project, const std::string& key, const std::string& projectPath);
    // The user saved (or closed without keeping changes): closes the record and deletes the copy.
    Result<void> saved(const std::string& key) { return close(key); }
    Result<void> discard(const std::string& key) { return close(key); }

    // Unsaved work left by a session that ended without saving (crash, kill, power cut), newest first.
    // Fixed when open() ran: snapshots taken in this session are not listed.
    std::vector<RecoveryEntry> previousSession() const;
    // Loads the recovery copy as a project. The record stays open until saved()/discard().
    Result<std::shared_ptr<Project>> restore(const std::string& key) const;

    const std::string& directory() const { return m_dir; }

private:
    Recovery() = default;
    Result<void> close(const std::string& key);
    std::string snapshotFile(const std::string& key) const;

    std::string m_dir;
    std::unique_ptr<qcore::storage::recovery_journal> m_journal;
    std::set<std::string> m_open;                 // keys with a begin record and no complete
    std::vector<RecoveryEntry> m_previous;        // listed at open()
    mutable std::mutex m_mutex;
};

} // namespace qd

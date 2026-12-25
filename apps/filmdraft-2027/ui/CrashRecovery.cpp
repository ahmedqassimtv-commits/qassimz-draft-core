// FilmDraft Pro 2027 - crash recovery (board CrashRecovery), on the engine's recovery service (qd_recovery_*):
// while the open project has unsaved edits, a snapshot is taken a few seconds after the last edit; saving it or
// giving the changes up closes the record. A run that ends any other way leaves its snapshot, and the next start
// offers it in the board's dialog together with the newest auto-save of that project and its last saved file.
// The version opened becomes the project; a recovered snapshot not chosen is kept in the Auto-Save folder
// ("the others stay in the Auto-Save folder"). Sending crash reports needs the account server, and safe mode a
// switch for third-party effects that the engine does not have yet, so those two choices are shown off.
#include "qd/perf/Probe.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
std::filesystem::path fsPath(const std::string& s) { return std::filesystem::u8path(s); }
std::string fsStr(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}
std::time_t fileTime(const std::filesystem::path& p) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(p, ec);
    if (ec) return 0;
    return std::chrono::system_clock::to_time_t(std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now()));
}
// "Today 13:11", "Yesterday 09:02" or "18 Dec 13:11"
std::string when(std::time_t t) {
    if (!t) return "";
    std::tm tm = *std::localtime(&t);
    const std::time_t now = std::time(nullptr);
    std::tm today = *std::localtime(&now);
    char hm[16];
    std::strftime(hm, sizeof hm, "%H:%M", &tm);
    if (tm.tm_year == today.tm_year && tm.tm_yday == today.tm_yday) return std::string("Today ") + hm;
    if (tm.tm_year == today.tm_year && tm.tm_yday == today.tm_yday - 1) return std::string("Yesterday ") + hm;
    char d[32];
    std::strftime(d, sizeof d, "%d %b %H:%M", &tm);
    return d;
}
}  // namespace

std::string Editor::autoSaveFolder() const {
    return prefString("Auto Save", "Location", fsStr(fsPath(m_host.documentsDir()) / "FilmDraft Pro" / "Auto Save"));
}

// At start: the recovery folder of this user; snapshots an earlier run left are offered.
void Editor::openRecovery() {
    const std::string dir = m_host.recoveryDir();
    std::error_code ec;
    std::filesystem::create_directories(fsPath(dir), ec);
    m_recoveryOn = qd_recovery_open(dir.c_str()) == 1;  // once per process (a second window shares it)
    if (!m_recoveryOn) return;
    const char* pending = qd_recovery_pending_json();
    if (auto j = Json::parse(pending ? pending : "[]"); j && j.value().isArray() && j.value().size() > 0)
        openCrashRecovery(j.value().asArray().front());
}

void Editor::startRecovery(const std::string& key) {
    static unsigned serial = 0;
    char id[64];
    std::snprintf(id, sizeof id, "untitled-%lld-%u", static_cast<long long>(std::time(nullptr)), ++serial);
    m_recoveryKey = !key.empty() ? key : !m_projectPath.empty() ? m_projectPath : std::string(id);
    m_changesSinceSave = m_changesInSnapshot = 0;
    m_snapshotDue = {};
}

void Editor::endRecovery() {
    if (m_recoveryOn && !m_recoveryKey.empty()) qd_recovery_done(m_recoveryKey.c_str());
    m_recoveryKey.clear();
    m_snapshotDue = {};
}

void Editor::savedForRecovery() {
    endRecovery();
    startRecovery(m_projectPath);
}

// Debounced: 3 s after the last edit, while there are edits the snapshot does not hold.
void Editor::keepRecoveryCopy() {
    if (!m_recoveryOn || !m_project || !m_dirty || m_recoveryKey.empty() || m_changesSinceSave == m_changesInSnapshot) return;
    if (m_snapshotDue.time_since_epoch().count() == 0 || std::chrono::steady_clock::now() - m_snapshotDue < std::chrono::seconds(3)) return;
    qd::perf::Probe probe("ui.recovery_snapshot");
    if (qd_recovery_snapshot(m_project, m_recoveryKey.c_str(), m_projectPath.c_str()) == 1) m_changesInSnapshot = m_changesSinceSave;
}

void Editor::openCrashRecovery(const Json& left) {
    m_recover.clear();
    m_crashKey = left.at("key").asString();
    const std::string name = left.at("name").asString(), project = left.at("project").asString();
    const double ms = left.at("time").asNumber(0);
    m_recover.push_back({"Recovered state", when(std::time_t(ms / 1000)) + " · just before it closed", "Your unsaved changes", ""});
    std::error_code ec;
    const std::string base = name.empty() ? "Untitled" : name;
    std::filesystem::path newest;
    for (const auto& e : std::filesystem::directory_iterator(fsPath(autoSaveFolder()), ec)) {
        const std::string f = fsStr(e.path().filename());
        if (f.rfind(base + "-auto-", 0) == 0 && e.path().extension() == ".fdproj" && (newest.empty() || e.path() > newest)) newest = e.path();
    }
    if (!newest.empty())
        m_recover.push_back({"Auto-save", when(fileTime(newest)), "Auto-save every " + prefString("Auto Save", "Save every", "10") + " minutes",
                             fsStr(newest)});
    if (!project.empty() && std::filesystem::exists(fsPath(project), ec))
        m_recover.push_back({"Last saved", when(fileTime(fsPath(project))) + " · by you", "Saved with Ctrl + S", project});
    Dialog d;
    d.kind = "crash";
    d.w = 620;
    d.h = 473;
    d.title = base;
    d.choice["pick"] = 0;
    d.flag["report"] = false;
    d.flag["safe"] = false;
    m_dialog = d;
    m_host.invalidate();
}

void Editor::paintCrashRecovery(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "FilmDraft Pro closed unexpectedly");
    icon("warn", {card.x + 16, card.y + 54, 22, 22}, C::accent);
    text(d.title + " can be recovered.", {card.x + 50, card.y + 56, card.w - 66, 14}, 12, C::textStrong);
    text("Pick the version to open. The others stay in the Auto-Save folder.", {card.x + 50, card.y + 76, card.w - 66, 14}, 11.5f, C::textMuted);
    const Rect list{card.x + 16, card.y + 104, card.w - 32, 225};
    m_c->fillRoundRect(list, 4, rgb(0x161616));
    m_c->strokeRoundRect(list, 4, 1, T(C::fieldRing));
    for (std::size_t i = 0; i < m_recover.size() && i < 3; ++i) {
        const auto& v = m_recover[i];
        const Rect row{list.x, list.y + float(i) * 75, list.w, 75};
        const bool on = d.choice["pick"] == int(i);
        if (on) m_c->fillRect(row, rgba(0xF0A34A1F));
        radio("cr:pick" + std::to_string(i), row.x + 12, row.y + 30, on, "", [this, i] { m_dialog->choice["pick"] = int(i); });
        const Rect thumb{row.x + 38, row.y + 10, 96, 54};
        m_c->fillRoundRect(thumb, 2, rgb(0x111111));
        icon("film", {thumb.x + 40, thumb.y + 19, 16, 16}, C::textFaint);
        text(v.title, {row.x + 146, row.y + 12, 400, 14}, 12, C::textStrong, 600);
        text(v.when, {row.x + 146, row.y + 30, 400, 14}, 12, C::textMuted);
        text(v.note, {row.x + 146, row.y + 50, 400, 14}, 11.5f, C::textFaint);
        auto& h = hit(row, "cr:row" + std::to_string(i));
        h.down = [this, i](const Mouse&) { m_dialog->choice["pick"] = int(i); m_host.invalidate(); };
        h.dbl = [this, i](const Mouse&) { m_dialog->choice["pick"] = int(i); acceptCrashRecovery(); };
    }
    checkBox("cr:report", card.x + 16, card.y + 346, d.flag["report"], "Send a crash report to EffectDraft (no media or project files)", false);
    checkBox("cr:safe", card.x + 16, card.y + 372, d.flag["safe"], "Open in safe mode, with third-party effects turned off", false);
    const std::string link = "Show Auto-Save folder";
    text(link, {card.x + 16, card.y + 394, measure(link, 12) + 2, 14}, 12, C::accent);
    hit({card.x + 16, card.y + 392, measure(link, 12) + 2, 18}, "cr:folder", Cursor::Hand).down = [this](const Mouse&) {
        m_host.openUrl(autoSaveFolder());
    };
    const float by = card.bottom() - 37;
    dialogButton("cr:new", {card.x + 16, by, 114, 24}, "Start new project", false, [this] {
        keepRecoveredInAutoSave();
        m_dialog.reset();
        m_recover.clear();
        openDialog("new-project");
    });
    d.primary = [this] { acceptCrashRecovery(); };
    dialogButton("cr:open", {card.right() - 67, by, 51, 24}, "Open", true, [this] { acceptCrashRecovery(); });
}

// The recovered snapshot, when it is not the version opened, goes to the Auto-Save folder; then its record closes.
void Editor::keepRecoveredInAutoSave() {
    if (m_crashKey.empty()) return;
    if (qd_project* p = qd_recovery_restore(m_crashKey.c_str())) {
        std::error_code ec;
        std::filesystem::create_directories(fsPath(autoSaveFolder()), ec);
        const std::time_t t = std::time(nullptr);
        char stamp[32];
        std::strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", std::localtime(&t));
        const std::string base = m_dialog ? m_dialog->title : std::string("Untitled");
        const std::string path =
            fsStr(fsPath(autoSaveFolder()) / (base + "-recovered-" + stamp + ".fdproj"));
        const int saved = qd_project_save(p, path.c_str(), QD_DOC_MOVIE, 0);
        qd_project_free(p);
        if (saved != 1) {
            // The snapshot is the only copy left: it stays, so the next start offers it again, and the person hears it
            // now instead of finding out when it is gone.
            m_host.ask("Recover", "The recovered project could not be saved to the Auto-Save folder:\n" +
                                      std::string(qd_last_error()) +
                                      "\n\nIt stays in the recovery folder and will be offered again the next time "
                                      "the program starts.",
                       1);
            return;
        }
    }
    qd_recovery_done(m_crashKey.c_str());
    m_crashKey.clear();
}

void Editor::acceptCrashRecovery() {
    if (!m_dialog) return;
    const int pick = m_dialog->choice["pick"];
    if (pick < 0 || std::size_t(pick) >= m_recover.size()) return;
    const auto v = m_recover[std::size_t(pick)];
    if (v.path.empty()) {  // the recovered state: the snapshot becomes the project, unsaved, under its old name
        const std::string key = m_crashKey;
        m_crashKey.clear();
        const std::string name = m_dialog->title;
        m_dialog.reset();
        m_recover.clear();
        qd_project* p = qd_recovery_restore(key.c_str());
        if (!p) {
            m_host.ask("Recover", "The recovered state could not be opened.", 1);
            return;
        }
        // the record goes on as this project's own (it closes when the project is saved or given up)
        adoptProject(p, {}, name, true, key);
        return;
    }
    keepRecoveredInAutoSave();
    m_dialog.reset();
    m_recover.clear();
    if (openProject(v.path) && v.title == "Auto-save") {  // an auto-save is a copy: Save asks where
        m_projectPath.clear();
        m_dirty = true;
    }
    m_host.invalidate();
}

}  // namespace fd

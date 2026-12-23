// Crash-safe saving and recovery of unsaved work (stage 2 of the qassimz-core merge: qcore-storage's atomic
// file protocol and recovery journal wired into Draft Core). Each test works in its own fresh folder.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>

#include "qassimz/draft.h"
#include "qd/core/SafeFile.h"
#include "qd/project/Package.h"
#include "qd/project/Project.h"
#include "qd/project/Recovery.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define RTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define RCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path freshDir(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("qd_recovery_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}

std::string u8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int tempLeftovers(const fs::path& dir) {
    int n = 0;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().filename().string().find(".qtmp-") != std::string::npos) ++n;
    return n;
}

std::shared_ptr<Project> sampleProject(const std::string& name) {
    auto p = std::make_shared<Project>();
    p->name = name;
    p->addSequence("Sequence 01", 1920, 1080, FrameRate{Rational(25)});
    return p;
}

} // namespace

RTEST(safe_save_replaces_project_and_leaves_no_temp_files) {
    const auto dir = freshDir("save");
    const auto file = u8(dir / "film.json");
    auto p = sampleProject("First");
    RCHECK(p->save(file).ok());
    p->name = "Second";
    RCHECK(p->save(file).ok());
    auto back = Project::load(file);
    RCHECK(back.ok() && back.value()->name == "Second");
    RCHECK(tempLeftovers(dir) == 0);
}

RTEST(safe_save_into_missing_folder_fails_and_writes_nothing) {
    const auto dir = freshDir("missing");
    const auto file = u8(dir / "no-such-folder" / "film.json");
    auto r = sampleProject("X")->save(file);
    RCHECK(!r.ok());
    RCHECK(!fs::exists(dir / "no-such-folder"));
}

RTEST(safe_save_package_replaces_document_and_refuses_folders) {
    const auto dir = freshDir("package");
    const auto file = u8(dir / "film.qdmovie");
    auto p = sampleProject("First");
    RCHECK(savePackage(*p, file).ok());
    p->name = "Second";
    RCHECK(savePackage(*p, file).ok());
    auto back = loadPackage(file);
    RCHECK(back.ok() && back.value()->name == "Second");
    RCHECK(tempLeftovers(dir) == 0);
    // A folder in the way is never replaced by a file.
    fs::create_directories(dir / "sub");
    { std::ofstream(dir / "sub" / "mine.txt") << "mine"; }
    RCHECK(!writeFileAtomic(u8(dir / "sub"), "not a file").ok());
    RCHECK(fs::is_directory(dir / "sub") && readAll(dir / "sub" / "mine.txt") == "mine");
    RCHECK(tempLeftovers(dir) == 0);
}

RTEST(safe_save_that_throws_half_way_keeps_the_document_and_leaves_no_temp_files) {
    const auto dir = freshDir("throws");
    const auto file = u8(dir / "film.fdproj");
    RCHECK(writeFileAtomic(file, "mine").ok());
    auto r = writeFileAtomic(file, [](const FileSink& sink) -> Result<void> {
        (void)sink("half", 4);
        throw std::runtime_error("no more memory");
    });
    RCHECK(!r.ok());
    if (!r) RCHECK(r.error().message.find("no more memory") != std::string::npos);
    RCHECK(readAll(dir / "film.fdproj") == "mine");
    RCHECK(tempLeftovers(dir) == 0);
}

RTEST(cleanup_removes_temp_files_left_by_an_interrupted_write) {
    const auto dir = freshDir("orphans");
    { std::ofstream(dir / "film.qdmovie.qtmp-1234-7") << "half"; }  // <target>.qtmp-<pid>-<counter>
    { std::ofstream(dir / "keep.txt") << "mine"; }
    { std::ofstream(dir / "notes.qtmp-final.txt") << "mine too"; }   // a user's file that only looks similar
    cleanupInterruptedWrites(u8(dir));
    RCHECK(!fs::exists(dir / "film.qdmovie.qtmp-1234-7"));
    RCHECK(fs::exists(dir / "keep.txt"));
    RCHECK(fs::exists(dir / "notes.qtmp-final.txt"));
}

RTEST(recovery_restores_unsaved_work_after_a_crash) {
    const auto dir = freshDir("crash");
    {
        auto rec = Recovery::open(u8(dir));
        RCHECK(rec.ok());
        if (!rec.ok()) return;
        RCHECK(rec.value()->previousSession().empty());
        auto p = sampleProject("Unsaved film");
        p->addSequence("Sequence 02", 1280, 720, FrameRate{Rational(30)});
        RCHECK(rec.value()->snapshot(*p, "D:/work/film.qdmovie", "D:/work/film.qdmovie").ok());
        // The session's own snapshots are not offered back to it.
        RCHECK(rec.value()->previousSession().empty());
    }  // "crash": the app goes away without saved()/discard()
    auto rec = Recovery::open(u8(dir));
    RCHECK(rec.ok());
    if (!rec.ok()) return;
    const auto left = rec.value()->previousSession();
    RCHECK(left.size() == 1);
    if (left.size() != 1) return;
    RCHECK(left[0].name == "Unsaved film");
    RCHECK(left[0].projectPath == "D:/work/film.qdmovie");
    RCHECK(left[0].timeMs > 0);
    auto back = rec.value()->restore(left[0].key);
    RCHECK(back.ok() && back.value()->sequences.size() == 2);
    RCHECK(rec.value()->discard(left[0].key).ok());
    RCHECK(rec.value()->previousSession().empty());
    auto again = Recovery::open(u8(dir));
    RCHECK(again.ok() && again.value()->previousSession().empty());
}

RTEST(recovery_forgets_projects_that_were_saved) {
    const auto dir = freshDir("saved");
    {
        auto rec = Recovery::open(u8(dir));
        if (!rec.ok()) { RCHECK(false); return; }
        auto p = sampleProject("Saved film");
        RCHECK(rec.value()->snapshot(*p, "k-saved", "").ok());
        RCHECK(rec.value()->snapshot(*p, "k-saved", "").ok());  // later edits overwrite the same copy
        RCHECK(rec.value()->saved("k-saved").ok());
    }
    auto rec = Recovery::open(u8(dir));
    RCHECK(rec.ok() && rec.value()->previousSession().empty());
    int copies = 0;
    for (const auto& e : fs::directory_iterator(dir)) copies += e.path().extension() == ".qdrecover";
    RCHECK(copies == 0);
}

RTEST(recovery_keeps_two_projects_apart_newest_first) {
    const auto dir = freshDir("two");
    {
        auto rec = Recovery::open(u8(dir));
        if (!rec.ok()) { RCHECK(false); return; }
        RCHECK(rec.value()->snapshot(*sampleProject("Older"), "untitled-1", "").ok());
        RCHECK(rec.value()->snapshot(*sampleProject("Newer"), "untitled-2", "").ok());
        // Make the second strictly newer even on a coarse clock.
        RCHECK(rec.value()->snapshot(*sampleProject("Newer"), "untitled-2", "").ok());
        RCHECK(rec.value()->saved("untitled-3").ok());  // closing a key that was never open is harmless
    }
    auto rec = Recovery::open(u8(dir));
    if (!rec.ok()) { RCHECK(false); return; }
    const auto left = rec.value()->previousSession();
    RCHECK(left.size() == 2);
    if (left.size() == 2) {
        RCHECK(left[0].timeMs >= left[1].timeMs);
        RCHECK((left[0].name == "Newer" && left[1].name == "Older") || left[0].timeMs == left[1].timeMs);
    }
    RCHECK(rec.value()->discard("untitled-1").ok());
    const auto one = rec.value()->previousSession();
    RCHECK(one.size() == 1 && one[0].key == "untitled-2");
}

RTEST(recovery_survives_a_torn_journal_line) {
    const auto dir = freshDir("torn");
    {
        auto rec = Recovery::open(u8(dir));
        if (!rec.ok()) { RCHECK(false); return; }
        RCHECK(rec.value()->snapshot(*sampleProject("Torn"), "k-torn", "").ok());
    }
    // Power cut in the middle of the next journal append: a partial line with no newline.
    { std::ofstream(dir / "recovery.journal", std::ios::app | std::ios::binary) << "v2|B|edit-12"; }
    auto rec = Recovery::open(u8(dir));
    RCHECK(rec.ok());
    if (!rec.ok()) return;
    const auto left = rec.value()->previousSession();
    RCHECK(left.size() == 1 && left[0].name == "Torn");
}

RTEST(recovery_drops_a_record_whose_copy_never_landed) {
    const auto dir = freshDir("nocopy");
    {
        auto rec = Recovery::open(u8(dir));
        if (!rec.ok()) { RCHECK(false); return; }
        RCHECK(rec.value()->snapshot(*sampleProject("Lost"), "k-lost", "").ok());
    }
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".qdrecover") fs::remove(e.path());
    {
        auto rec = Recovery::open(u8(dir));
        RCHECK(rec.ok() && rec.value()->previousSession().empty());
    }
    // The dangling record was closed, so it does not come back either.
    auto rec = Recovery::open(u8(dir));
    RCHECK(rec.ok() && rec.value()->previousSession().empty());
    RCHECK(readAll(dir / "recovery.journal").find("edit-") == std::string::npos);
}

RTEST(recovery_works_in_an_arabic_folder) {
    const auto dir = freshDir("arabic") / fs::path(u8"الاسترجاع");
    const auto project = u8(fs::temp_directory_path() / fs::path(u8"مشروع") / fs::path(u8"فيلم.qdmovie"));
    {
        auto rec = Recovery::open(u8(dir));
        if (!rec.ok()) { RCHECK(false); return; }
        RCHECK(rec.value()->snapshot(*sampleProject("فيلم عربي"), project, project).ok());
    }
    auto rec = Recovery::open(u8(dir));
    if (!rec.ok()) { RCHECK(false); return; }
    const auto left = rec.value()->previousSession();
    RCHECK(left.size() == 1 && left[0].name == "فيلم عربي" && left[0].projectPath == project);
}

RTEST(recovery_c_api_round_trip) {
    const auto dir = freshDir("capi");
    // The C API keeps one recovery folder per process; a second folder is refused, the same one accepted.
    RCHECK(qd_recovery_open(u8(dir).c_str()) == 1);
    RCHECK(qd_recovery_open(u8(dir).c_str()) == 1);
    RCHECK(qd_recovery_open(u8(freshDir("capi-other")).c_str()) == 0);
    RCHECK(std::string(qd_recovery_pending_json()) == "[]");
    qd_project* p = qd_project_new("API film");
    RCHECK(qd_sequence_add(p, "Seq", 1280, 720, 25, 1) != 0);
    RCHECK(qd_recovery_snapshot(p, "api-key", "") == 1);
    RCHECK(qd_recovery_snapshot(nullptr, "api-key", "") == 0);
    RCHECK(qd_recovery_snapshot(p, "", "") == 0);
    qd_project_free(p);
    // Same process: the snapshot belongs to this session, so it is not "pending from before"...
    RCHECK(std::string(qd_recovery_pending_json()) == "[]");
    // ...but its copy can be restored, and done() closes it.
    qd_project* back = qd_recovery_restore("api-key");
    RCHECK(back != nullptr);
    if (back) {
        RCHECK(std::string(qd_project_name(back)) == "API film");
        qd_project_free(back);
    }
    RCHECK(qd_recovery_done("api-key") == 1);
    RCHECK(qd_recovery_restore("api-key") == nullptr);
}

RTEST(crash_reports_enable_on_windows_only) {
    const auto dir = freshDir("crashes") / fs::path(u8"تقارير");
#ifdef _WIN32
    RCHECK(qd_crash_reports_enable(u8(dir).c_str(), "qd-tests", 3) == 1);
    RCHECK(fs::is_directory(dir));
    qd_crash_reports_disable();
    RCHECK(qd_crash_reports_enable(u8(dir).c_str(), "qd-tests", 3) == 1);  // can be enabled again
    qd_crash_reports_disable();
#else
    RCHECK(qd_crash_reports_enable(u8(dir).c_str(), "qd-tests", 3) == 0);
    RCHECK(std::string(qd_last_error()).find("crash reports") != std::string::npos);
#endif
    RCHECK(qd_crash_reports_enable("", "x", 1) == 0);
}

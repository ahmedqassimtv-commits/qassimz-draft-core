// Opening a project: which sequence it opens on.
//
// A project records the sequence the person was working in, and opens there. A file written before that was
// recorded has no such record - every project saved by an older build, which is everybody's existing work - and
// opens on the first sequence that holds a clip rather than on the empty default sequence that usually sits first
// in the list. That second case is the one that matters: before this, reopening a project landed on "Sequence 01",
// and an export "to the end" wrote no frames at all.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "qassimz/draft.h"
#include "qd/media/Media.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define POTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define POCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

// A solid colour, so the frame export needs no media file and no decoder.
const char* kSolid = R"({"nodes":[{"type":"source.solid","id":"7"}],"connections":[],"output":"7"})";

fs::path workDir(const char* name) {
    const fs::path d = fs::temp_directory_path() / "qd_project_open" / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}

} // namespace

// A project file saved by the build before this was recorded: two sequences, the first empty and the work in the
// second. Opening it must land on the work (tests/media/project/README.md says where the file comes from).
POTEST(project_open_lands_on_the_sequence_that_has_the_work) {
    const fs::path file = fs::path(QD_SOURCE_DIR) / "tests" / "media" / "project" / "two-sequences.fdproj";
    qd_project* p = qd_project_open(file.string().c_str());
    POCHECK(p != nullptr);
    if (!p) {
        std::printf("  %s\n", qd_last_error());
        return;
    }
    const qd_id first = qd_sequence_at(p, 0);
    const qd_id active = qd_project_active_sequence(p);
    POCHECK(first != 0);
    POCHECK(active != 0);
    // The first sequence really is empty, so opening on it would show an empty timeline...
    POCHECK(qd_sequence_duration(p, first) == 0.0);
    // ...and the one that opens is not it: it is the sequence that holds the clips.
    POCHECK(active != first);
    POCHECK(qd_sequence_duration(p, active) > 0.0);
    qd_project_free(p);
}

// The other half: a project this build saves keeps the sequence it was working in, and reopening it lands there.
// The export at the end is what makes the reopen worth something - it is the acceptance run's shape, where a
// project is saved, closed, opened and exported "to the end", and the empty sequence wrote no frames.
POTEST(project_saves_the_sequence_it_was_working_in_and_opens_on_it) {
    if (!mediaBackendAvailable()) return;
    const fs::path dir = workDir("round-trip");
    const fs::path file = dir / "Active.fdproj";
    qd_project* p = qd_project_new("Active");
    POCHECK(p != nullptr);
    if (!p) return;
    const qd_id first = qd_sequence_add(p, "Sequence 01", 320, 180, 25, 1);
    const qd_id work = qd_sequence_add(p, "The work", 320, 180, 25, 1);
    const qd_id track = qd_track_add(p, work, QD_TRACK_VIDEO);
    POCHECK(first != 0 && work != 0 && track != 0);
    POCHECK(qd_clip_add_generator(p, work, track, kSolid, 0.0, 2.0, "Solid") != 0);
    POCHECK(qd_project_set_active_sequence(p, work) == 1);
    POCHECK(qd_project_save(p, file.string().c_str(), QD_DOC_MOVIE, 0) == 1);
    qd_project_free(p);

    qd_project* q = qd_project_open(file.string().c_str());
    POCHECK(q != nullptr);
    if (!q) {
        std::printf("  %s\n", qd_last_error());
        return;
    }
    const qd_id reopened = qd_project_active_sequence(q);
    POCHECK(reopened == work);                       // the sequence survives the file
    POCHECK(reopened != qd_sequence_at(q, 0));       // and it is not the empty default
    POCHECK(qd_sequence_duration(q, reopened) > 1.9);

    const fs::path frames = dir / "frames";
    std::error_code ec;
    fs::create_directories(frames, ec);
    const std::string folder = frames.string();
    qd_export_options o{};
    o.path = folder.c_str();
    o.name = "frame";
    o.format = "png";
    o.from = 0.0;
    o.to = 0.0;                                      // to <= from: to the end of the sequence
    char encoder[32] = {0};
    POCHECK(qd_export_run(q, reopened, &o, encoder, sizeof encoder, nullptr, nullptr) == 1);
    int written = 0;
    for (const auto& e : fs::directory_iterator(frames, ec))
        if (e.path().extension() == ".png") ++written;
    // Two seconds at 25 fps. The frame at the end may or may not be written, so one either side is the frame count
    // and not a loosened check.
    POCHECK(written >= 49 && written <= 51);
    qd_project_free(q);
}

// An id from another project is refused rather than stored: the file would name a sequence it does not have.
POTEST(project_refuses_to_record_a_sequence_it_does_not_have) {
    qd_project* a = qd_project_new("A");
    qd_project* b = qd_project_new("B");
    POCHECK(a != nullptr && b != nullptr);
    if (!a || !b) return;
    const qd_id mine = qd_sequence_add(a, "Mine", 320, 180, 25, 1);
    const qd_id other = qd_sequence_add(b, "Other", 320, 180, 25, 1);
    POCHECK(mine != 0 && other != 0);
    POCHECK(qd_project_set_active_sequence(a, other) == 0);
    POCHECK(qd_project_set_active_sequence(a, mine) == 1);
    // Nothing recorded and nothing that holds a clip: the first sequence, not a failure.
    POCHECK(qd_project_active_sequence(b) == other);
    qd_project_free(a);
    qd_project_free(b);
}

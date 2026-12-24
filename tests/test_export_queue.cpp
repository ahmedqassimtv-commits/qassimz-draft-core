// Background Export Queue tests (foundation for DraftEncoder):
// 3 jobs queued, cancel 1, strict FIFO order, verified output files, mid-flight cancel cleanup,
// pause/resume, retry/clear, live editing isolation, and validation errors.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "qassimz/draft.h"
#include "qd/core/Json.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/Media.h"
#include "qd/media/StillImage.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define EQTEST(name) \
    static void name(); \
    static int reg_##name = (qdTestRegister(#name, name), 0); \
    static void name()
#define EQCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path queueTestDir(const std::string& sub) {
    fs::path d = fs::temp_directory_path() / ("qd_export_queue_" + sub);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}

std::string solidGraph(const char* rgba) {
    return std::string(R"({"nodes":[{"type":"source.solid","id":"7","params":{"color":{"value":)") + rgba +
           R"(}}}],"connections":[],"output":"7"})";
}

const Json* findJob(const Json& list, qd_id id) {
    for (const auto& j : list.at("jobs").asArray()) {
        if (j.at("id").asU64() == id) return &j;
    }
    return nullptr;
}

qd_export_options makeOpts(const char* path, const char* format, double from = 0.0, double to = 0.0) {
    qd_export_options o{};
    o.path = path;
    o.format = format;
    o.hardware = 0; // deterministic CPU encoders across every CI runner
    o.from = from;
    o.to = to;
    return o;
}

} // namespace

EQTEST(export_queue_three_jobs_cancel_one_order_and_outputs) {
    const fs::path dir = queueTestDir("three_jobs");

    qd_project* p = qd_project_new("Queue Test");
    EQCHECK(p != nullptr);
    if (!p) return;

    qd_id seq = qd_sequence_add(p, "Main", 160, 90, 24, 1);
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    EQCHECK(qd_clip_add_generator(p, seq, v1, solidGraph("[0.9,0.2,0.1,1]").c_str(), 0.0, 0.5, "Red") != 0);

    const std::string out1 = (dir / "job1_video.avi").string();
    const std::string out2 = (dir / "job2_canceled.mov").string();
    const std::string out3 = (dir / "job3_still.png").string();

    qd_export_options o1 = makeOpts(out1.c_str(), "mpeg4-avi");
    qd_export_options o2 = makeOpts(out2.c_str(), "prores-mov");
    qd_export_options o3 = makeOpts(out3.c_str(), "still-png");

    // Enqueue 3 jobs before starting the worker.
    qd_id j1 = qd_export_queue_add(p, seq, &o1);
    qd_id j2 = qd_export_queue_add(p, seq, &o2);
    qd_id j3 = qd_export_queue_add(p, seq, &o3);
    EQCHECK(j1 != 0 && j2 != 0 && j3 != 0);
    EQCHECK(j1 != j2 && j2 != j3 && j1 != j3);

    // Cancel job 2 before starting.
    EQCHECK(qd_export_queue_cancel(p, j2) == 1);

    // Start background worker and edit the live project concurrently while jobs run!
    EQCHECK(qd_export_queue_start(p) == 1);
    qd_id liveClip = qd_clip_add_generator(p, seq, v1, solidGraph("[0.1,0.8,0.2,1]").c_str(), 0.5, 0.5, "Green");
    EQCHECK(liveClip != 0);
    EQCHECK(qd_undo(p) == 1);

    // Wait for completion.
    EQCHECK(qd_export_queue_wait(p, 30000) == 1);

    auto listR = Json::parse(qd_export_queue_list_json(p));
    EQCHECK(static_cast<bool>(listR));
    if (listR) {
        const Json& root = listR.value();
        EQCHECK(root.at("counts").at("done").asInt() == 2);
        EQCHECK(root.at("counts").at("canceled").asInt() == 1);
        EQCHECK(root.at("counts").at("failed").asInt() == 0);
        EQCHECK(root.at("counts").at("waiting").asInt() == 0);

        const Json* r1 = findJob(root, j1);
        const Json* r2 = findJob(root, j2);
        const Json* r3 = findJob(root, j3);
        EQCHECK(r1 && r2 && r3);
        if (r1 && r2 && r3) {
            EQCHECK(r1->at("state").asString() == "done");
            EQCHECK(r1->at("progress").asNumber() == 1.0);
            EQCHECK(r1->at("outputBytes").asU64() > 0);
            EQCHECK(r2->at("state").asString() == "canceled");
            EQCHECK(r3->at("state").asString() == "done");
            EQCHECK(r3->at("progress").asNumber() == 1.0);
            EQCHECK(r3->at("outputBytes").asU64() > 0);
            // Strict FIFO order: job 1 finishes strictly before job 3.
            EQCHECK(r1->at("completionOrder").asInt() == 1);
            EQCHECK(r3->at("completionOrder").asInt() == 2);
        }
    }

    // Verify outputs on disk: job 1 & 3 are readable valid media; canceled job 2 wrote nothing.
    EQCHECK(fs::exists(out1));
    EQCHECK(!fs::exists(out2));
    EQCHECK(fs::exists(out3));
    {
        auto rd = openMediaReader(out1);
        EQCHECK(static_cast<bool>(rd));
        if (rd) {
            EQCHECK(rd.value()->info().hasVideo);
            EQCHECK(rd.value()->info().width == 160 && rd.value()->info().height == 90);
        }
        auto rd3 = openMediaReader(out3);
        EQCHECK(static_cast<bool>(rd3));
        if (rd3) {
            EQCHECK(rd3.value()->info().width == 160 && rd3.value()->info().height == 90);
        }
    }

    // Retry canceled job 2: it must now run and produce a valid ProRes MOV.
    EQCHECK(qd_export_queue_retry(p, j2) == 1);
    EQCHECK(qd_export_queue_wait(p, 30000) == 1);
    EQCHECK(fs::exists(out2));
    {
        auto rd2 = openMediaReader(out2);
        EQCHECK(static_cast<bool>(rd2));
        if (rd2) EQCHECK(rd2.value()->info().hasVideo);
    }

    // Clear finished jobs.
    EQCHECK(qd_export_queue_clear_finished(p) == 3);
    auto emptyR = Json::parse(qd_export_queue_list_json(p));
    EQCHECK(static_cast<bool>(emptyR) && emptyR.value().at("jobs").asArray().empty());

    qd_project_free(p);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

EQTEST(export_queue_pause_resume_and_validation) {
    const fs::path dir = queueTestDir("pause_val");

    qd_project* p = qd_project_new("Queue Validation");
    EQCHECK(p != nullptr);
    if (!p) return;

    qd_id seq = qd_sequence_add(p, "S", 128, 72, 24, 1);
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    EQCHECK(qd_clip_add_generator(p, seq, v1, solidGraph("[0.2,0.4,0.9,1]").c_str(), 0.0, 0.25, "Blue") != 0);

    // Validation errors fail immediately with 0 and never enqueue broken jobs.
    {
        const std::string pFmt = (dir / "x.mp4").string();
        const std::string pExt = (dir / "wrong.jpg").string();
        const std::string pOk = (dir / "ok.png").string();
        qd_export_options badPath = makeOpts("", "mpeg4-avi");
        EQCHECK(qd_export_queue_add(p, seq, &badPath) == 0);
        qd_export_options badFmt = makeOpts(pFmt.c_str(), "nonexistent-format");
        EQCHECK(qd_export_queue_add(p, seq, &badFmt) == 0);
        qd_export_options badStillExt = makeOpts(pExt.c_str(), "still-png");
        EQCHECK(qd_export_queue_add(p, seq, &badStillExt) == 0);
        qd_export_options badSeq = makeOpts(pOk.c_str(), "still-png");
        EQCHECK(qd_export_queue_add(p, 999999, &badSeq) == 0);
        qd_export_options badRate = makeOpts(pFmt.c_str(), "mpeg4-avi");
        badRate.rate_control = 1;  // and no rate
        EQCHECK(qd_export_queue_add(p, seq, &badRate) == 0);
    }

    // Pause keeps queued jobs in waiting state until start() resumes.
    EQCHECK(qd_export_queue_pause(p) == 1);
    const std::string outWav = (dir / "mix.wav").string();
    qd_export_options ow = makeOpts(outWav.c_str(), "wav");
    qd_id jw = qd_export_queue_add(p, seq, &ow);
    EQCHECK(jw != 0);
    EQCHECK(qd_export_queue_wait(p, 5000) == 1);
    {
        auto r = Json::parse(qd_export_queue_list_json(p));
        EQCHECK(static_cast<bool>(r));
        if (r) {
            EQCHECK(r.value().at("paused").asBool());
            const Json* j = findJob(r.value(), jw);
            EQCHECK(j && j->at("state").asString() == "waiting");
        }
    }
    EQCHECK(!fs::exists(outWav));

    // Resume via start(): WAV exports cleanly.
    EQCHECK(qd_export_queue_start(p) == 1);
    EQCHECK(qd_export_queue_wait(p, 30000) == 1);
    EQCHECK(fs::exists(outWav));
    {
        auto rd = openMediaReader(outWav);
        EQCHECK(static_cast<bool>(rd) && rd.value()->info().hasAudio);
    }

    qd_project_free(p);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

EQTEST(export_queue_active_job_cancellation_cleans_partial_output) {
    const fs::path dir = queueTestDir("cancel_active");

    qd_project* p = qd_project_new("Queue Cancel Active");
    EQCHECK(p != nullptr);
    if (!p) return;

    // 4 seconds at 24fps (96 frames) so cancellation can interrupt mid-export cleanly,
    // and even if it finishes super fast, we verify deterministic final state.
    qd_id seq = qd_sequence_add(p, "Long", 320, 180, 24, 1);
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    EQCHECK(qd_clip_add_generator(p, seq, v1, solidGraph("[0.7,0.5,0.2,1]").c_str(), 0.0, 4.0, "Amber") != 0);

    const std::string out1 = (dir / "long_job.mov").string();
    const std::string out2 = (dir / "second_job.png").string();
    qd_export_options o1 = makeOpts(out1.c_str(), "prores-mov");
    qd_export_options o2 = makeOpts(out2.c_str(), "still-png");

    qd_id j1 = qd_export_queue_add(p, seq, &o1);
    qd_id j2 = qd_export_queue_add(p, seq, &o2);
    EQCHECK(j1 != 0 && j2 != 0);

    EQCHECK(qd_export_queue_start(p) == 1);
    // Cancel job 1 immediately (either while waiting or mid-export); job 2 must still run and finish!
    (void)qd_export_queue_cancel(p, j1);
    EQCHECK(qd_export_queue_wait(p, 30000) == 1);

    auto r = Json::parse(qd_export_queue_list_json(p));
    EQCHECK(static_cast<bool>(r));
    if (r) {
        const Json* r1 = findJob(r.value(), j1);
        const Json* r2 = findJob(r.value(), j2);
        EQCHECK(r1 && r2);
        if (r1 && r2) {
            const std::string s1 = r1->at("state").asString();
            EQCHECK(s1 == "canceled" || s1 == "done");
            if (s1 == "canceled") EQCHECK(!fs::exists(out1));
            EQCHECK(r2->at("state").asString() == "done");
        }
    }
    EQCHECK(fs::exists(out2));

    qd_project_free(p);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// What the page sets beyond the format reaches a queued job as it reaches an export run at once.
EQTEST(export_queue_writes_the_size_the_page_asks_for) {
    const fs::path dir = queueTestDir("page_settings");
    qd_project* p = qd_project_new("Queue Page Settings");
    EQCHECK(p != nullptr);
    if (!p) return;
    qd_id seq = qd_sequence_add(p, "Main", 320, 180, 24, 1);
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    EQCHECK(qd_clip_add_generator(p, seq, v1, solidGraph("[0.2,0.5,0.9,1]").c_str(), 0.0, 0.5, "Blue") != 0);
    const std::string out = (dir / "small.avi").string();
    qd_export_options o = makeOpts(out.c_str(), "mpeg4-avi");
    o.width = 160;
    o.rate_control = 2;
    o.target_mbps = 1;
    o.audio_channels = 1;
    EQCHECK(qd_export_queue_add(p, seq, &o) != 0);
    EQCHECK(qd_export_queue_start(p) == 1);
    EQCHECK(qd_export_queue_wait(p, 30000) == 1);
    qd_media_info info{};
    EQCHECK(qd_media_probe(out.c_str(), &info) == 1);
    EQCHECK(info.width == 160 && info.height == 90 && info.channels == 1);
    qd_project_free(p);
}

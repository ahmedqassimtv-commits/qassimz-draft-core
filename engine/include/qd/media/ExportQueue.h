#pragma once
// Draft Core engine (Qassimz Draft) - background export queue (foundation for DraftEncoder and
// FilmDraft Pro's Export Queue panel).
//
// Each queued job captures a deep JSON snapshot of the Project at enqueue time, so editing can
// continue safely on the live Project while jobs render sequentially in FIFO order on a background
// worker thread with per-job progress, cancellation, pause/resume, retry, and cleanup.
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "qd/core/Id.h"
#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/project/Project.h"

namespace qd {

struct ExportJobRequest {
    ObjectId sequenceId = 0;
    std::string path;               // output file, or output folder for image sequence
    std::string name;               // image sequence base name ("" -> "frame")
    std::string format = "h264-mp4";// id from exportFormats()
    std::string profile;            // ProRes / DNxHR profile ("" -> format default)
    int crf = 0;                    // 0 = 20
    bool hardware = true;
    bool allowGpl = false;
    double from = 0.0;              // seconds
    double to = 0.0;                // <= from means to end of sequence
    int startNumber = 1;            // image sequence
    int digits = 4;                 // image sequence
    int bitDepth = 8;               // 8 or 16 for PNG/TIFF
    std::string audioCodec;         // "" -> format default
    int audioBitrate = 0;           // 0 -> 192000
    // The rest of what an export page sets; 0 or "" = as if it were not there.
    int rateControl = 0;            // 0 by quality (crf), 1 constant, 2 variable
    double targetMbps = 0, maxMbps = 0;
    int keyFrameDistance = 0;
    std::string videoProfile;       // H.264: baseline, main or high
    int width = 0;                  // smaller than the sequence's; the height follows
    int audioSampleRate = 0, audioChannels = 0;
    bool usePreviews = false;
    bool noAudio = false;  // the picture alone
    bool smartRender = true;
    // What the page puts over, under and around the sequence for this file alone; nothing in it = the sequence as it is.
    // "width", "height", "scaling" ("fit", "fill", "stretch"), "fps" [num, den], "interpolation" 0 | 1 | 2, "level" (H.264:
    // 41 = 4.1), "depth" (10), "hdr" (HEVC: "hlg" or "pq"), "useProxies", "metadata" {key: text}, "onlyTrack" (id of one audio track), "noCaptions", "reframe",
    // "look" {"path", "amount"}, "sdr" {"brightness", "contrast", "knee"}, "limiter" {"least", "most"}, "image" {"path",
    // "size" of the frame's height or, "absolute", of its own points, "opacity", "place", "x", "y"}, "text" {"text", "suffix", "format" 0 words | 1 the file seen | 2 without its
    // ending | 3 the file made, "font", "size", "opacity", "place", "x", "y"}, "timecode" {"source" "sequence" | "media", "offset"
    // in frames, "format" 0..3, "size", "opacity", "place", "x", "y"}, "tuner" {"seconds"}, "loudness" {"target", "peak"}. place: 0..8, by rows.
    Json extras;
};

// Makes the sequence the file is of, in `project` (a copy that is thrown away): the one asked for as one clip of another,
// with the extras round it. Returns its id; `whole` says that it holds the asked range and nothing else.
class Renderer;
Result<ObjectId> dressForExport(Project& project, const ExportJobRequest& req, bool* whole);

struct EncodeSettings;
struct ExportFormat;
// Puts the page's rate, key frames, H.264 profile and sound into `e`, or says which of them cannot be. One place for
// an export run at once and one that waits in the queue, so both write the same file. After e.profile is set.
Result<void> applyPageSettings(const ExportJobRequest& req, const ExportFormat& f, EncodeSettings& e);

enum class ExportJobState { Waiting, Exporting, Done, Failed, Canceled };

const char* exportJobStateName(ExportJobState s);

struct ExportJobInfo {
    ObjectId id = 0;
    ObjectId sequenceId = 0;
    std::string sequenceName;
    std::string path;
    std::string formatId;
    std::string formatLabel;
    std::string encoder;
    int width = 0;
    int height = 0;
    ExportJobState state = ExportJobState::Waiting;
    double progress = 0.0;          // 0..1
    double elapsedSeconds = 0.0;
    double etaSeconds = -1.0;       // < 0 when unknown
    uint64_t outputBytes = 0;
    int completionOrder = 0;        // 1, 2, 3... as jobs complete
    std::string error;
};

class ExportQueue {
public:
    ExportQueue();
    ~ExportQueue(); // cancels any running job and joins the background worker thread
    ExportQueue(const ExportQueue&) = delete;
    ExportQueue& operator=(const ExportQueue&) = delete;

    // Validate request and enqueue a snapshot of `project` (acquires a shared lock on project.lock).
    // If the queue has been started and is not paused, the worker begins processing automatically.
    Result<ObjectId> add(const Project& project, const ExportJobRequest& req);

    // Start (or resume from pause) the background worker thread.
    void start();
    // Pause dispatching subsequent waiting jobs (an active job finishes or can be canceled).
    void pause();
    // Cancel a waiting or currently exporting job. Partial output of a canceled single-file job is removed.
    bool cancel(ObjectId jobId);
    // Re-queue a Failed or Canceled job back to Waiting.
    bool retry(ObjectId jobId);
    // Remove all Done, Failed, and Canceled jobs from the list. Returns count removed.
    size_t clearFinished();

    std::vector<ExportJobInfo> list() const;
    Json listJson() const;

    // Blocks until no job is Exporting and (queue is paused/stopped or no job is Waiting).
    // Returns true if idle before timeoutMs elapsed.
    bool waitIdle(int timeoutMs);

private:
    struct Entry {
        ExportJobInfo info;
        ExportJobRequest req;
        Json projectSnapshot;
        std::shared_ptr<RenderCache> renderCache;
        std::shared_ptr<std::atomic<bool>> cancelFlag = std::make_shared<std::atomic<bool>>(false);
    };

    void workerLoop();
    void runJob(size_t index, const Entry& snap);

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::condition_variable m_idleCv;
    std::vector<Entry> m_entries;
    bool m_started = false;
    bool m_paused = false;
    bool m_stopping = false;
    ObjectId m_activeJob = 0;
    int m_completionSeq = 0;
    std::thread m_worker;
};

} // namespace qd

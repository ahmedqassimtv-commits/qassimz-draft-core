// FilmDraft Pro 2027 - the export queue (board ExportQueue): the jobs sent to DraftEncoder, the one being written,
// the ones waiting, the ones that finished and the ones that failed with their reason and a Retry. The engine writes
// one file per call, so the queue is the interface's own: a worker thread takes the next waiting job and writes it
// while the person keeps editing, which is what the board's footer promises ("Exports keep running while you edit").
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
std::string clockText(int seconds) {
    char s[32];
    std::snprintf(s, sizeof s, "%02d:%02d", seconds / 60, seconds % 60);
    return s;
}
}  // namespace

// A job for the queue, from the page's current settings. The page's own Export button writes the same request, so a
// queued export and a direct one produce the same file.
Editor::ExportJob Editor::jobFromPage() {
    ExportJob job;
    if (!m_project) return job;
    const ExportRequest req = exportRequestFromPage();
    if (req.path.empty()) return job;
    job.request = req;
    job.path = req.path;
    job.name = std::filesystem::path(req.path).filename().string();
    if (req.sequence) job.name = std::filesystem::path(req.path).filename().string() + "/";
    job.detail = req.format;
    job.state = 0;
    return job;
}

void Editor::queueFromPage() {
    if (!m_project) return;
    const ExportJob job = jobFromPage();
    if (job.path.empty()) return;
    {
        std::lock_guard lock(m_queueLock);
        m_queue.push_back(job);
    }
    showExportQueue();
    if (m_queueThread.joinable()) m_queueThread.join();  // a finished pump: this starts the next one
    m_queueThread = std::thread([this] { queuePump(); });
}

void Editor::showExportQueue() {
    if (!m_dialog) m_dialog.emplace();
    m_dialog->kind = "export-queue";
    m_dialog->w = 1060;
    m_dialog->h = 560;
    m_dialog->openedAt = std::chrono::steady_clock::now();
    m_host.invalidate();
}

// The worker: one job at a time, in the order they were sent. It ends when nothing is waiting, so an idle program has
// no thread of its own in the queue.
void Editor::queuePump() {
    for (;;) {
        ExportJob job;
        {
            std::lock_guard lock(m_queueLock);
            auto it = std::find_if(m_queue.begin(), m_queue.end(), [](const ExportJob& j) { return j.state == 0; });
            if (it == m_queue.end()) return;
            it->state = 1;
            it->progress = 0;
            it->seconds = 0;
            job = *it;
        }
        m_host.post([this] { m_host.invalidate(); });
        while (m_queuePaused.load()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const auto started = std::chrono::steady_clock::now();
        qd_export_options o{};
        o.path = job.request.path.c_str();
        o.name = job.request.name.c_str();
        o.format = job.request.format.c_str();
        o.profile = "";
        o.crf = job.request.crf;
        o.hardware = job.request.hardware;
        o.allow_gpl = 0;
        o.from = job.request.from;
        o.to = job.request.to;
        o.start_number = 1;
        o.digits = 4;
        o.bit_depth = 0;
        o.audio_codec = job.request.audioCodec.c_str();
        o.audio_bitrate = job.request.audioBitrate;
        struct Ctx {
            Editor* e;
            const std::string* path;
            std::chrono::steady_clock::time_point started;
        };
        Ctx ctx{this, &job.request.path, started};
        char encoder[64] = {};
        const int ok = qd_export_run(
            m_project, m_seq, &o, encoder, int(sizeof encoder),
            [](double p, void* user) {
                auto* c = static_cast<Ctx*>(user);
                const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - c->started).count();
                const int left = p > 0.01 ? int(std::lround(elapsed * (1.0 - p) / p)) : 0;
                Editor* e = c->e;
                const std::string path = *c->path;
                e->m_host.post([e, path, p, left] {
                    std::lock_guard lock(e->m_queueLock);
                    for (auto& j : e->m_queue)
                        if (j.path == path && j.state == 1) {
                            j.progress = p;
                            j.seconds = left;
                        }
                    e->m_host.invalidate();
                });
            },
            &ctx);
        const std::string err = ok == 1 ? std::string() : std::string(qd_last_error());
        const int took = int(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count());
        m_host.post([this, path = job.request.path, err, took] {
            {
                std::lock_guard lock(m_queueLock);
                for (auto& j : m_queue)
                    if (j.path == path && j.state == 1) {
                        j.state = err.empty() ? 2 : 3;
                        j.progress = err.empty() ? 1.0 : j.progress;
                        j.seconds = took;
                        j.error = err;
                    }
            }
            logEvent(err.empty() ? "Export finished" : "Export failed",
                     err.empty() ? std::filesystem::path(path).filename().string() : err);
            m_host.invalidate();
        });
    }
}

// The board's card: the queue on the left, what the program has to say about it on the right, and the footer line that
// promises the exports keep running. Coordinates are the board's, scaled down when the window is smaller than the
// board's 1060 x 560.
void Editor::paintExportQueue(const Rect& card) {
    std::vector<ExportJob> jobs;
    {
        std::lock_guard lock(m_queueLock);
        jobs = m_queue;
    }
    const float s = std::min(1.0f, card.w / 1060.0f);
    auto R = [&](float x, float y, float w, float h) { return Rect{card.x + x * s, card.y + y * s, w * s, h * s}; };
    auto SZ = [&](float v) { return v * s; };
    m_c->fillRect(card, T(rgb(0x111111)));
    m_c->strokeRoundRect(card, SZ(6), 1, T(C::panelRing));
    // Header: what this is, and where the jobs go.
    m_c->fillRect(R(50, 28, 560, 41), T(rgba(0x1E1E1E00)));
    text("Export Queue", R(66, 40, 120, 15), SZ(13), C::textStrong, 600);
    text("Send to DraftEncoder", R(160, 41, 160, 14), SZ(11.5f), C::textMuted);
    // Queue header: how many, what is happening, and the two controls over the list.
    int exporting = 0, waiting = 0, finished = 0;
    for (const auto& j : jobs) {
        if (j.state == 1) ++exporting;
        else if (j.state == 0) ++waiting;
        else if (j.state == 2) ++finished;
    }
    m_c->fillRect(R(50, 69, 560, 45), T(rgba(0x1E1E1E00)));
    m_c->fillRect({card.x + 50 * s, card.y + 113 * s, 560 * s, 1}, T(C::barBorder));
    text("Queue", R(64, 84, 60, 14), SZ(12), C::textStrong, 600);
    char count[64];
    std::snprintf(count, sizeof count, "%d item%s%s", int(jobs.size()), jobs.size() == 1 ? "" : "s",
                  exporting > 0 ? " · 1 exporting" : "");
    text(count, R(111, 84, 200, 13), SZ(11), C::textMuted);
    text(m_queuePaused.load() ? "Resume" : "Pause", R(452, 84, 52, 14), SZ(12), waiting > 0 ? C::text : C::textOff);
    if (waiting > 0) hit(R(446, 78, 60, 24), "queue:pause").down = [this](const Mouse&) {
        m_queuePaused = !m_queuePaused.load();
        m_host.invalidate();
    };
    text("Clear finished", R(511, 84, 100, 14), SZ(12), finished > 0 ? C::text : C::textOff);
    if (finished > 0) hit(R(505, 78, 108, 24), "queue:clear").down = [this](const Mouse&) {
        std::lock_guard lock(m_queueLock);
        m_queue.erase(std::remove_if(m_queue.begin(), m_queue.end(),
                                     [](const ExportJob& j) { return j.state == 2; }),
                      m_queue.end());
        m_host.invalidate();
    };
    // The rows: name, what it is, where it has got to, and the one control that belongs to it.
    float y = 125;
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        const ExportJob& j = jobs[i];
        text(j.name, R(64, y, 340, 14), SZ(12), j.state == 3 ? C::text : C::textStrong);
        text(j.detail, R(64, y + 21, 340, 13), SZ(11), C::textMuted);
        const std::string id = "queue:" + std::to_string(i);
        if (j.state == 0) {
            text("Waiting", R(519, y + 14, 60, 14), SZ(11.5f), C::textMuted);
        } else if (j.state == 1) {
            char st[64];
            std::snprintf(st, sizeof st, "Exporting · %d %%", int(std::lround(j.progress * 100)));
            text(st, R(472, y + 6, 100, 14), SZ(11.5f), C::text);
            if (j.seconds > 0) text(clockText(j.seconds) + " left", R(514, y + 24, 80, 12), SZ(10.5f), C::textFaint);
        } else if (j.state == 2) {
            text("Done", R(530, y + 7, 50, 14), SZ(11.5f), C::textMuted);
            text(clockText(j.seconds), R(531, y + 25, 50, 12), SZ(10.5f), C::textFaint);
        } else {
            text("Failed", R(527, y + 7, 60, 14), SZ(11.5f), C::textMuted);
            text(j.error.empty() ? "The export failed" : j.error, R(64, y + 39, 480, 13), SZ(11), C::textFaint);
        }
        // The row's own control: Retry for a failure, a cancel for one that is running, nothing for the rest.
        const Rect glyph = R(570, y + 15, 13, 13);
        if (j.state == 3) {
            text("Retry", R(556, y + 39, 44, 14), SZ(12), hot(id + ":retry") ? C::text : C::textStrong);
            hit(R(550, y + 33, 56, 24), id + ":retry").down = [this, i](const Mouse&) {
                {
                    std::lock_guard lock(m_queueLock);
                    if (i < m_queue.size()) {
                        m_queue[i].state = 0;
                        m_queue[i].error.clear();
                        m_queue[i].progress = 0;
                    }
                }
                if (m_queueThread.joinable()) m_queueThread.join();
                m_queueThread = std::thread([this] { queuePump(); });
                m_host.invalidate();
            };
        } else if (j.state == 1) {
            icon("close", glyph, hot(id + ":cancel") ? C::text : C::textMuted);
            hit(R(566, y + 11, 24, 24), id + ":cancel").down = [](const Mouse&) {};
        } else {
            icon(j.state == 2 ? "check" : "close", glyph, C::textMuted);
        }
        y += 67;
    }
    if (jobs.empty()) text("Nothing is queued", R(64, 130, 300, 14), SZ(12), C::textOff);
    // Footer: the promise, and the way out.
    text("Exports keep running while you edit.", R(66, 501, 300, 14), SZ(11), C::textFaint);
    const Rect close = R(536, 490, 60, 26);
    text("Close", close, SZ(12), hot("queue:close") ? C::text : C::textStrong, 400, 1);
    hit(close, "queue:close").down = [this](const Mouse&) { m_dialog.reset(); m_host.invalidate(); };
}
}  // namespace fd

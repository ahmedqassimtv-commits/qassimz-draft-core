// FilmDraft Pro 2027 - the panels of the board MorePanels: Audio Clip Mixer (the clip under the playhead on each
// audio track: pan, mute, solo, level), Timecode (the playhead large, the sequence's duration, In to Out, source
// timecode, frame), Progress (what is running: the export, proxies being made) and Events (what happened: imports
// that failed, frame rate mismatches, exports).
#include "Events.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
std::string tcOf(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps)));
    const long long frames = std::llround(std::max(0.0, seconds) * fps);
    char b[64];
    std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld:%02lld", frames / (3600LL * f), frames / (60LL * f) % 60, frames / f % 60, frames % f);
    return b;
}

std::string fileName(const std::string& path) {
    const auto at = path.find_last_of("/\\");
    return at == std::string::npos ? path : path.substr(at + 1);
}

}  // namespace

void Editor::logEvent(const std::string& title, const std::string& detail) {
    const std::time_t t = std::time(nullptr);
    char hm[8];
    std::strftime(hm, sizeof hm, "%H:%M", std::localtime(&t));
    m_events.insert(m_events.begin(), EventItem{title, detail, hm});
    if (m_events.size() > 200) m_events.pop_back();
    // The panel is a window on the last 200 things that happened; a message that only exists there is gone once it
    // scrolls away or the program closes. Every event also goes to the file, through the same writer a command-line
    // run uses, so there is one format and one place to look.
    appendEventLine(m_host.settingsDir(), title, detail);
    m_host.invalidate();
}

// ---------------------------------------------------------------- Timecode
void Editor::paintTimecode(const Rect& b) {
    text(tcOf(m_position, m_fps), {b.x + 14, b.y + 28, b.w - 28, 52}, 44, C::accent, 400, 0, true);
    const double inOut = m_in >= 0 && m_out > m_in ? m_out - m_in : m_duration;
    // the source timecode of the clip under the playhead on the topmost video track
    std::string source = "—";
    for (auto it = m_tracks.rbegin(); it != m_tracks.rend() && source == "—"; ++it) {
        if (!it->video) continue;
        const std::size_t ti = std::size_t(m_tracks.rend() - it - 1);
        for (const auto& c : m_clips)
            if (c.track == ti && m_position >= c.start && m_position < c.start + c.duration) source = tcOf(c.sourceIn + (m_position - c.start), m_fps);
    }
    const std::pair<const char*, std::string> rows[] = {{"Duration", tcOf(m_duration, m_fps)},
                                                        {"In to Out", tcOf(inOut, m_fps)},
                                                        {"Source", source},
                                                        {"Frame", std::to_string(std::llround(m_position * m_fps))}};
    float y = b.y + 111;
    for (const auto& [label, value] : rows) {
        text(label, {b.x + 14, y, 180, 14}, 11.5f, C::textFaint);
        text(value, {b.x + 209, y, S::fit(b.w - 223), 14}, 12, C::text, 400, 0, true);
        y += 22;
    }
}

// ---------------------------------------------------------------- Progress
void Editor::paintProgress(const Rect& b) {
    struct Job {
        std::string title, detail;
        double progress;
    };
    std::vector<Job> jobs;
    if (m_exporting) jobs.push_back({"Exporting", projectName(), m_exportProgress});
    // The isolated media checker (issue #75): the files are opened in the worker before the import, one at a time.
    // The row names the file it is on, so a slow file is visibly slow instead of a window that stopped answering.
    const std::size_t checking = m_sandboxTotal;
    if (m_sandboxBusy && checking > 0) {
        const std::size_t done = std::min(m_sandboxFinished.load(), checking);
        const std::string name = m_sandboxCurrent.empty() ? std::string() : fileName(m_sandboxCurrent);
        jobs.push_back({"Checking media · " + std::to_string(checking) + " file" + (checking == 1 ? "" : "s"),
                        (name.empty() ? std::string() : name + " · ") + std::to_string(std::min(done + 1, checking)) +
                            " of " + std::to_string(checking),
                        double(done) / double(checking)});
    }
    if (m_project) {
        auto j = Json::parse(qd_proxies_status_json(m_project));
        if (j && j.value().isArray()) {
            int total = 0, done = 0;
            double sum = 0;
            std::string working;
            for (const auto& p : j.value().asArray()) {
                ++total;
                const std::string st = p.at("state").asString();
                if (st == "done") ++done;
                if (st == "working") working = p.at("source").asString();
                sum += st == "done" ? 1.0 : p.at("progress").isNumber() ? p.at("progress").asNumber() : 0;
            }
            if (total > 0 && done < total) {
                const std::string name = working.empty() ? "" : fileName(working);
                jobs.push_back({"Making proxies · " + std::to_string(total) + " clips",
                                (name.empty() ? std::string() : name + " · ") + std::to_string(done + 1) + " of " + std::to_string(total), sum / total});
            }
        }
    }
    float y = b.y;
    for (const auto& j : jobs) {
        char pc[16];
        std::snprintf(pc, sizeof pc, "%d %%", int(std::lround(j.progress * 100)));
        text(j.title, {b.x + 12, y + 11, b.w - 80, 14}, 12, C::text);
        text(pc, {b.right() - 60, y + 11, 48, 14}, 12, C::textFaint, 400, 2);
        m_c->fillRoundRect({b.x + 12, y + 31, b.w - 24, 4}, 2, T(C::control));
        m_c->fillRoundRect({b.x + 12, y + 31, float((b.w - 24) * std::clamp(j.progress, 0.0, 1.0)), 4}, 2, T(C::accent));
        text(j.detail, {b.x + 12, y + 41, b.w - 24, 13}, 11, C::textFaint);
        y += 67;
    }
    if (jobs.empty()) text("Nothing is running", {b.x, b.y + 40, b.w, 14}, 12, C::textOff, 400, 1);
}

// ---------------------------------------------------------------- Export Queue
namespace {
std::string minutesLeft(double seconds) {
    if (seconds < 0) return "";
    const int s = int(seconds + 0.5);
    if (s < 60) return std::to_string(s) + " s left";
    const int m = (s + 59) / 60;
    return std::to_string(m) + " min left";
}
}  // namespace

std::vector<ExportQueueRow> exportQueueRows(const std::string& queueJson, bool* paused) {
    std::vector<ExportQueueRow> rows;
    if (paused) *paused = false;
    auto parsed = Json::parse(queueJson);
    if (!parsed || !parsed.value().isObject()) return rows;
    const Json& q = parsed.value();
    if (paused) *paused = q.at("paused").asBool(false);
    const Json& jobs = q.at("jobs");
    if (!jobs.isArray()) return rows;
    for (const Json& job : jobs.asArray()) {
        ExportQueueRow row;
        row.id = job.at("id").asU64(0);
        const std::string sequence = job.at("sequenceName").asString();
        const std::string format = job.at("formatLabel").asString();
        row.title = sequence.empty() ? format : (format.empty() ? sequence : sequence + " · " + format);
        row.state = job.at("state").asString();
        row.reason = job.at("error").asString();
        row.progress = job.at("progress").asNumber(0);
        // The file being written, then how far along it is - a done job says what it wrote instead of a time.
        std::string file = job.at("path").asString();
        const std::size_t slash = file.find_last_of("/\\");
        if (slash != std::string::npos) file = file.substr(slash + 1);
        row.detail = file;
        if (row.state == "exporting" || row.state == "waiting") {
            char pc[16];
            std::snprintf(pc, sizeof pc, "%d %%", int(std::lround(row.progress * 100)));
            if (!row.detail.empty()) row.detail += " · ";
            row.detail += pc;
            const std::string eta = minutesLeft(job.at("etaSeconds").asNumber(-1));
            if (!eta.empty()) row.detail += " · " + eta;
        } else if (row.state == "failed" && !row.reason.empty()) {
            row.detail = row.reason;
        }
        row.canPause = row.state == "exporting";
        row.canCancel = row.state == "waiting" || row.state == "exporting";
        row.canRetry = row.state == "failed" || row.state == "canceled";
        rows.push_back(std::move(row));
    }
    return rows;
}

void Editor::paintExportQueue(const Rect& b) {
    if (!m_project) {
        text("No project is open", {b.x, b.y + 40, b.w, 14}, 12, C::textOff, 400, 1);
        return;
    }
    bool paused = false;
    const std::vector<ExportQueueRow> rows = exportQueueRows(qd_export_queue_list_json(m_project), &paused);
    const float rowH = 58;
    float y = b.y;
    m_c->pushClip({b.x, b.y, b.w, b.h - 31});
    for (const ExportQueueRow& row : rows) {
        text(row.title, {b.x + 12, y + 8, b.w - 24, 14}, 12, C::textStrong);
        text(row.detail, {b.x + 12, y + 25, b.w - 24, 13}, 11, row.state == "failed" ? C::peak : C::textMuted);
        if (row.state != "done") {
            m_c->fillRoundRect({b.x + 12, y + 42, b.w - 24, 3}, 1.5f, T(C::control));
            m_c->fillRoundRect({b.x + 12, y + 42, float((b.w - 24) * std::clamp(row.progress, 0.0, 1.0)), 3}, 1.5f,
                               T(row.state == "failed" ? C::peak : C::accent));
        }
        // The actions that fit this job: a running job can be canceled, a finished one can be retried, and the queue
        // itself can be paused. A done job offers nothing - Clear Finished takes those away.
        if (row.canCancel) {
            dialogButton("eq:cancel:" + std::to_string(row.id), {b.right() - 70, y + 6, 58, 22}, "Cancel", true,
                         [this, id = row.id] { qd_export_queue_cancel(m_project, id); });
        } else if (row.canRetry) {
            dialogButton("eq:retry:" + std::to_string(row.id), {b.right() - 70, y + 6, 58, 22}, "Retry", true,
                         [this, id = row.id] { if (qd_export_queue_retry(m_project, id) == 1) m_queueOpen.insert(id); });
        }
        y += rowH;
        if (y > b.bottom()) break;
    }
    m_c->popClip();
    if (rows.empty()) text("The queue is empty", {b.x, b.y + 40, b.w, 14}, 12, C::textOff, 400, 1);
    const float footer = b.bottom() - 27;
    dialogButton("eq:pause", {b.x + 12, footer, 80, 24}, paused ? "Resume" : "Pause", !rows.empty(), [this, paused] {
        if (paused) qd_export_queue_start(m_project);
        else qd_export_queue_pause(m_project);
    });
    dialogButton("eq:clear", {b.x + 98, footer, 95, 24}, "Clear Finished", !rows.empty(), [this] {
        qd_export_queue_clear_finished(m_project);
    });
}

// ---------------------------------------------------------------- Events
void Editor::paintEvents(const Rect& b) {
    const float room = b.h - 31;
    m_eventsScroll = std::clamp(m_eventsScroll, 0.f, std::max(0.f, float(m_events.size()) * 50 - room));
    float y = b.y - m_eventsScroll;
    m_c->pushClip({b.x, b.y, b.w, room});
    hit({b.x, b.y, b.w, room}, "ev:list").wheel = [this](float notches, unsigned) { m_eventsScroll -= notches * 50; };
    for (std::size_t i = 0; i < m_events.size(); ++i, y += 50) {
        if (y + 50 < b.y) continue;
        if (y > b.y + room) break;
        const auto& e = m_events[i];
        const bool bad = e.title.find("fail") != std::string::npos || e.title.find("not") != std::string::npos ||
                         e.title.find("mismatch") != std::string::npos || e.title.find("offline") != std::string::npos;
        icon(bad ? "warn" : "info", {b.x + 12, y + 10, 16, 16}, bad ? C::peak : C::textMuted);
        text(e.title, {b.x + 36, y + 9, b.w - 100, 14}, 12, C::textStrong);
        text(e.detail, {b.x + 36, y + 27, b.w - 48, 13}, 11, C::textMuted);
        text(e.time, {b.right() - 50, y + 9, 40, 13}, 10.5f, C::textFaint, 400, 2);
        if (measure(e.detail, 11) > b.w - 48) {  // more to say than the row has room for: all of it under the pointer
            const float from = std::max(y, b.y), to = std::min(y + 50, b.y + room);
            auto& h = hit({b.x, from, b.w, to - from}, "ev:" + std::to_string(i));
            h.tip = shownText(e.title);
            h.tipBody = e.detail;
            h.wheel = [this](float notches, unsigned) { m_eventsScroll -= notches * 50; };
        }
    }
    m_c->popClip();
    if (m_events.empty()) text("No events", {b.x, b.y + 40, b.w, 14}, 12, C::textOff, 400, 1);
    dialogButton("ev:clear", {b.right() - 75, b.bottom() - 27, 65, 24}, "Clear All", false, [this] { m_events.clear(); });
}

}  // namespace fd

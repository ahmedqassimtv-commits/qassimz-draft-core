#pragma once
// Draft Core engine (EffectDraft Suite) - automatic proxies.
//
// Media heavier than the machine plays comfortably (the performance profile decides: e.g. above 1440p on a
// mid machine) gets a small H.264 proxy made in the background, one file at a time, on the GPU encoder when
// there is one. When a proxy is ready it is attached to the project's media pool and proxies are switched on
// for playback. Export always reads the originals (Renderer::exportSequence).
//
//   media added ──► needsProxy? ──► queue ──► worker: createProxy (cancellable) ──► MediaPool::setProxy
//                                                    └─ existing, up-to-date proxy on disk: reused at once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "qd/media/Media.h"
#include "qd/project/Project.h"

namespace qd::perf { struct Profile; }

namespace qd {

struct ProxyPolicy {
    bool enabled = false;    // automatic proxies (scan / request without force); manual requests work either way
    int aboveHeight = 0;     // media taller than this gets a proxy
    int proxyHeight = 720;
    std::string codec = "h264";  // see ProxyFormat
    std::string directory;   // where proxies are written
    bool switchOn = true;    // switch the project's proxies on when the first one is ready
};
ProxyPolicy proxyPolicyFrom(const perf::Profile& profile, const std::string& directory);
// Pure: video (not stills) taller than the threshold, with automatic proxies enabled.
bool needsProxy(const MediaInfo& info, const ProxyPolicy& policy);

class ProxyService {
public:
    struct Job {
        std::string source;
        std::string proxy;   // set when done
        double progress = 0; // 0..1
        enum class State { Queued, Working, Done, Failed } state = State::Queued;
        std::string error;
        bool forced = false;  // asked for by the user (request(path, true))
    };

    ProxyService(ProjectPtr project, ProxyPolicy policy);
    ~ProxyService();  // cancels the running job (its partial file is removed) and stops
    ProxyService(const ProxyService&) = delete;
    ProxyService& operator=(const ProxyService&) = delete;

    // Queue every media file used in the project's sequences that needs a proxy and has none.
    // Returns how many were queued. Call after imports / edits (cheap: files are probed once).
    size_t scan();
    // Queue one file (if it needs a proxy). Returns false when it doesn't or is already known.
    // force (Premiere's "Create Proxies" on selected clips): any video file, whatever its size and whether
    // automatic proxies are on; a file that already has a proxy gets a new one in the current format.
    bool request(const std::string& path, bool force = false);
    // Format for jobs that have not started yet (the user picked another preset).
    void setFormat(const ProxyFormat& format);
    ProxyFormat format() const;
    // Automatic proxies on/off (manual requests keep working).
    void setAutomatic(bool on);
    // Drops queued jobs and stops the running one (its partial file is removed). The service keeps working.
    void cancelAll();
    std::vector<Job> jobs() const;
    // Blocks until nothing is queued or working (tests, "make proxies now" before export).
    bool waitIdle(int timeoutMs);
    ProxyPolicy policy() const;

private:
    void run();

    ProjectPtr m_project;
    ProxyPolicy m_policy;
    mutable std::mutex m_mutex;
    std::condition_variable m_cv, m_idle;
    std::vector<Job> m_jobs;
    std::deque<size_t> m_queue;
    bool m_busy = false;
    std::atomic<bool> m_cancel{false};   // the service is stopping
    std::atomic<bool> m_cancelJob{false}; // stop the running job only
    std::thread m_thread;
};

} // namespace qd

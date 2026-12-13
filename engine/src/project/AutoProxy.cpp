// Draft Core engine (Qassimz Draft) - automatic proxies.
#include "qd/project/AutoProxy.h"

#include <chrono>
#include <filesystem>
#include <set>
#include <shared_mutex>

#include "qd/core/Log.h"
#include "qd/perf/Profile.h"

namespace qd {

namespace fs = std::filesystem;

ProxyPolicy proxyPolicyFrom(const perf::Profile& profile, const std::string& directory) {
    ProxyPolicy p;
    p.enabled = profile.autoProxies && profile.proxyAboveHeight > 0;
    p.aboveHeight = profile.proxyAboveHeight;
    p.proxyHeight = profile.proxyHeight;
    p.directory = directory;
    return p;
}

bool needsProxy(const MediaInfo& info, const ProxyPolicy& policy) {
    return policy.enabled && info.hasVideo && !info.isStill && info.height > policy.aboveHeight &&
           info.height > policy.proxyHeight;
}

ProxyService::ProxyService(ProjectPtr project, ProxyPolicy policy) : m_project(std::move(project)), m_policy(std::move(policy)) {
    m_thread = std::thread([this] { run(); });
}

ProxyService::~ProxyService() {
    {
        std::lock_guard lk(m_mutex);
        m_cancel = true;
        m_queue.clear();
    }
    m_cv.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

bool ProxyService::request(const std::string& path) {
    if (!m_policy.enabled || path.empty()) return false;
    {
        std::lock_guard lk(m_mutex);
        for (const auto& j : m_jobs)
            if (j.source == path) return false;
    }
    if (!m_project->media.proxyFor(path).empty()) return false;
    auto info = m_project->media.probe(path);
    if (!info || !needsProxy(info.value(), m_policy)) return false;
    {
        std::lock_guard lk(m_mutex);
        for (const auto& j : m_jobs)
            if (j.source == path) return false;  // queued meanwhile by another caller
        Job j;
        j.source = path;
        m_jobs.push_back(std::move(j));
        m_queue.push_back(m_jobs.size() - 1);
    }
    m_cv.notify_all();
    return true;
}

size_t ProxyService::scan() {
    std::set<std::string> paths;
    {
        std::shared_lock pl(m_project->lock);
        for (const auto& seq : m_project->sequences)
            for (const auto* tracks : {&seq->videoTracks, &seq->audioTracks})
                for (const auto& track : *tracks)
                    for (const auto& clip : track->clips)
                        if (clip->kind == Clip::Kind::Media && !clip->mediaPath.empty()) paths.insert(clip->mediaPath);
    }
    size_t n = 0;
    for (const auto& p : paths) n += request(p) ? 1 : 0;
    return n;
}

std::vector<ProxyService::Job> ProxyService::jobs() const {
    std::lock_guard lk(m_mutex);
    return m_jobs;
}

bool ProxyService::waitIdle(int timeoutMs) {
    std::unique_lock lk(m_mutex);
    return m_idle.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return m_queue.empty() && !m_busy; });
}

void ProxyService::run() {
    for (;;) {
        size_t index;
        std::string source;
        {
            std::unique_lock lk(m_mutex);
            m_cv.wait(lk, [&] { return m_cancel || !m_queue.empty(); });
            if (m_cancel) {
                m_busy = false;
                m_idle.notify_all();
                return;
            }
            index = m_queue.front();
            m_queue.pop_front();
            m_busy = true;
            m_jobs[index].state = Job::State::Working;
            source = m_jobs[index].source;
        }

        Result<std::string> made = makeError("not made");
        // A proxy already on disk and newer than its source (an earlier session) is reused as it is.
        const std::string existing = proxyPathFor(source, m_policy.directory);
        std::error_code ec;
        if (fs::exists(existing, ec) && fs::last_write_time(existing, ec) >= fs::last_write_time(source, ec) && !ec) {
            made = existing;
            QD_INFO("proxy reused: {}", existing);
        } else {
            QD_INFO("making proxy ({}p) for {}", m_policy.proxyHeight, source);
            made = createProxy(
                source, m_policy.directory, m_policy.proxyHeight,
                [&](double p) {
                    std::lock_guard lk(m_mutex);
                    m_jobs[index].progress = p;
                },
                &m_cancel);
        }

        std::lock_guard lk(m_mutex);
        Job& job = m_jobs[index];
        if (made) {
            m_project->media.setProxy(source, made.value());
            if (m_policy.switchOn) m_project->media.setUseProxies(true);
            job.proxy = made.value();
            job.progress = 1;
            job.state = Job::State::Done;
            QD_INFO("proxy ready: {}", job.proxy);
        } else {
            job.state = Job::State::Failed;
            job.error = made.error().message;
            if (!m_cancel) QD_WARN("proxy for {} failed: {}", source, job.error);
        }
        m_busy = false;
        if (m_queue.empty()) m_idle.notify_all();
    }
}

} // namespace qd

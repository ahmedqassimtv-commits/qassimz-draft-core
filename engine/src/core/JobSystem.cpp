#include "qd/core/JobSystem.h"

#include <algorithm>
#include <exception>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace qd {

void setThreadUrgency([[maybe_unused]] int urgency) {
#ifdef _WIN32
    ::SetThreadPriority(::GetCurrentThread(), urgency > 0   ? THREAD_PRIORITY_ABOVE_NORMAL
                                              : urgency < 0 ? THREAD_PRIORITY_BELOW_NORMAL
                                                            : THREAD_PRIORITY_NORMAL);
#endif
}

JobSystem::JobSystem(unsigned threadCount) {
    if (threadCount == 0) {
        threadCount = std::max(1u, std::thread::hardware_concurrency());
    }
    m_workers.reserve(threadCount);
    for (unsigned i = 0; i < threadCount; ++i) {
        m_workers.emplace_back([this] { workerLoop(); });
    }
}

JobSystem::~JobSystem() {
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_cv.notify_all();
    for (auto& t : m_workers) t.join();
}

JobSystem& JobSystem::instance() {
    static JobSystem pool;
    return pool;
}

void JobSystem::enqueue(std::function<void()> job) {
    {
        std::lock_guard lock(m_mutex);
        m_queue.push(std::move(job));
    }
    m_cv.notify_one();
}

void JobSystem::workerLoop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock lock(m_mutex);
            m_cv.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_stop && m_queue.empty()) return;
            job = std::move(m_queue.front());
            m_queue.pop();
        }
        // A job that throws must not end the process: an exception leaving a pool thread calls std::terminate, and
        // the caller would never learn what happened. submit() already carries its exception in the future; this is
        // the last resort for everything else, parallelFor's chunks included.
        try {
            job();
        } catch (...) {
            std::lock_guard lock(m_mutex);
            if (!m_workerError) m_workerError = std::current_exception();
        }
    }
}

void JobSystem::parallelFor(size_t begin, size_t end, size_t minChunk,
                            const std::function<void(size_t, size_t)>& body) {
    if (end <= begin) return;
    const size_t count = end - begin;
    minChunk = std::max<size_t>(1, minChunk);
    const size_t maxChunks = (threadCount() + 1) * 4;
    size_t chunks = std::min(maxChunks, (count + minChunk - 1) / minChunk);
    if (chunks <= 1) {
        body(begin, end);
        return;
    }

    // Shared counter: both workers and the caller pull chunks until exhausted.
    // This avoids deadlock when parallelFor is called from within a worker.
    struct State {
        std::atomic<size_t> next{0};
        std::atomic<size_t> done{0};
        std::mutex m;
        std::condition_variable cv;
        std::exception_ptr first;
    };
    auto state = std::make_shared<State>();
    const size_t chunkSize = (count + chunks - 1) / chunks;
    chunks = (count + chunkSize - 1) / chunkSize;

    auto runChunks = [state, begin, end, chunkSize, chunks, &body] {
        for (;;) {
            size_t c = state->next.fetch_add(1);
            if (c >= chunks) return;
            size_t b = begin + c * chunkSize;
            size_t e = std::min(end, b + chunkSize);
            // The first throw is kept and the rest of the chunks still run: the caller gets the exception on its own
            // thread when every chunk is done, which is where a caller can act on it.
            try {
                body(b, e);
            } catch (...) {
                std::lock_guard lock(state->m);
                if (!state->first) state->first = std::current_exception();
            }
            if (state->done.fetch_add(1) + 1 == chunks) {
                std::lock_guard lock(state->m);
                state->cv.notify_all();
            }
        }
    };

    const size_t helpers = std::min<size_t>(threadCount(), chunks - 1);
    for (size_t i = 0; i < helpers; ++i) enqueue(runChunks);
    runChunks();

    std::unique_lock lock(state->m);
    state->cv.wait(lock, [&] { return state->done.load() == chunks; });
    if (state->first) std::rethrow_exception(state->first);
}

} // namespace qd

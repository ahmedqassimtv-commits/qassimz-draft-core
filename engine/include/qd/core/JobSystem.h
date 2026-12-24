#pragma once
// Draft Core engine (EffectDraft Suite) - work-stealing-free but simple and robust thread pool.
// Used for parallel pixel processing, background decoding and rendering.
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace qd {

// The calling thread is given the processor before the others when there is not enough of it: for sound, where a gap is
// heard. On Windows only; elsewhere it needs rights a program does not have, and does nothing.
void putThreadFirst();

class JobSystem {
public:
    explicit JobSystem(unsigned threadCount = 0);
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Global shared pool (lazily created).
    static JobSystem& instance();

    unsigned threadCount() const { return static_cast<unsigned>(m_workers.size()); }

    template <typename F>
    auto submit(F&& fn) -> std::future<std::invoke_result_t<F>> {
        using R = std::invoke_result_t<F>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(fn));
        auto fut = task->get_future();
        enqueue([task] { (*task)(); });
        return fut;
    }

    // Splits [begin, end) into chunks and runs body(chunkBegin, chunkEnd) in parallel.
    // The calling thread participates, so this is safe to call from inside a job.
    void parallelFor(size_t begin, size_t end, size_t minChunk,
                     const std::function<void(size_t, size_t)>& body);

private:
    void enqueue(std::function<void()> job);
    void workerLoop();

    std::vector<std::thread> m_workers;
    std::queue<std::function<void()>> m_queue;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_stop = false;
    // The first exception a job threw on a pool thread, kept so it is not lost. submit() carries its own in the
    // future; this is for everything enqueued as a plain function.
    std::exception_ptr m_workerError;
};

} // namespace qd

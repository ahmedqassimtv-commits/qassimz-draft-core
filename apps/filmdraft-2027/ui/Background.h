#pragma once
// Work the window must not wait for (reading a folder, opening a file, making its small picture) on a few threads that
// stay. One thread for each file made a folder of five hundred clips start five hundred of them, and they took the
// processor from the thread that draws. What was asked last is done first: it is what the person is looking at.
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace fd {

class Background {
public:
    explicit Background(unsigned threads = 2) : m_most(threads) {}
    ~Background() { stop(); }
    Background(const Background&) = delete;
    Background& operator=(const Background&) = delete;

    void run(std::function<void()> job) {
        {
            std::lock_guard lock(m_lock);
            if (m_stopping) return;
            m_jobs.push_back(std::move(job));
            if (m_jobs.size() > m_idle && m_threads.size() < m_most) m_threads.emplace_back([this] { work(); });
        }
        m_wake.notify_one();
    }
    // What has begun is finished; what has not is dropped.
    void stop() {
        {
            std::lock_guard lock(m_lock);
            m_stopping = true;
            m_jobs.clear();
        }
        m_wake.notify_all();
        for (std::thread& t : m_threads)
            if (t.joinable()) t.join();
        m_threads.clear();
    }

private:
    void work() {
        std::unique_lock lock(m_lock);
        for (;;) {
            ++m_idle;
            m_wake.wait(lock, [this] { return m_stopping || !m_jobs.empty(); });
            --m_idle;
            if (m_stopping) return;
            const std::function<void()> job = std::move(m_jobs.back());
            m_jobs.pop_back();
            lock.unlock();
            job();
            lock.lock();
        }
    }

    std::mutex m_lock;
    std::condition_variable m_wake;
    std::deque<std::function<void()>> m_jobs;
    std::vector<std::thread> m_threads;
    std::size_t m_most, m_idle = 0;
    bool m_stopping = false;
};

}  // namespace fd

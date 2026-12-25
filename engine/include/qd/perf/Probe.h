#pragma once
// Where time goes, thread by thread, for a profiling run. Off unless QD_PROFILE names a folder: then every probed scope
// is a line "thread,name,start_us,length_us,value" in probe-<module>.csv there. Times are of the steady clock, which the
// program and the engine's library read alike, so their files are laid over each other.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace qd::perf {

class Probes {
public:
    static Probes& get() {
        static Probes p;
        return p;
    }
    bool on() const { return m_file != nullptr; }
    static std::int64_t now() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void add(const char* name, std::int64_t start, std::int64_t length, std::int64_t value) {
        if (!m_file) return;
        thread_local const int thread = m_threads.fetch_add(1);
        std::lock_guard lock(m_mutex);
        std::fprintf(m_file, "%d,%s,%lld,%lld,%lld\n", thread, name, static_cast<long long>(start), static_cast<long long>(length), static_cast<long long>(value));
        if (start - m_flushed > 500000) {
            std::fflush(m_file);
            m_flushed = start;
        }
    }

private:
    Probes() {
        const char* folder = std::getenv("QD_PROFILE");
        if (!folder || !*folder) return;
        // each module has its own copy of this object: its address tells their files apart
        m_file = std::fopen((std::string(folder) + "/probe-" + std::to_string(reinterpret_cast<std::uintptr_t>(this) % 1000003) + ".csv").c_str(), "wb");
        if (m_file) std::setvbuf(m_file, nullptr, _IOFBF, 1 << 20);
    }
    ~Probes() {
        if (m_file) std::fclose(m_file);
    }
    std::FILE* m_file = nullptr;
    std::mutex m_mutex;
    std::atomic<int> m_threads{0};
    std::int64_t m_flushed = 0;
};

class Probe {
public:
    explicit Probe(const char* name, std::int64_t value = 0) : m_name(name), m_value(value) {
        if (Probes::get().on()) m_start = Probes::now();
    }
    ~Probe() { stop(); }
    void stop() {
        if (m_start) Probes::get().add(m_name, m_start, Probes::now() - m_start, m_value);
        m_start = 0;
    }
    void value(std::int64_t v) { m_value = v; }
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;

private:
    const char* m_name;
    std::int64_t m_value, m_start = 0;
};

}  // namespace qd::perf

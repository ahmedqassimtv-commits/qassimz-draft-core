#pragma once
// DraftUI - how far a program is with starting. The bar stands for work that is done and for nothing else: a stage moves it when it
// ends, by the share of the time it took when the program last started on this computer. What it is doing now is said in
// words; how much of that is left is not known, so it is not shown. Set by the thread that loads, read by the one that
// draws. Portable, so it is tested without a window.
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace draftui {
class Canvas;
}

namespace start {

class Progress {
public:
    using Clock = std::chrono::steady_clock;
    struct Stage {
        std::string id;
        double seconds;  // what it takes when nothing is known of this computer yet
    };
    struct Now {
        std::string text;
        double done = 0;      // 0..1; 1 only once it is ready
        double running = 0;   // how long the present stage has been going on
        bool slow = false;    // much longer than it takes here
        bool ready = false;
    };

    // `known`: the seconds each stage took last time.
    Progress(std::vector<Stage> stages, const std::map<std::string, double>& known) : m_stages(std::move(stages)) {
        for (Stage& s : m_stages)
            if (const auto it = known.find(s.id); it != known.end() && it->second >= 0 && it->second < 600) s.seconds = it->second;
        for (Stage& s : m_stages) s.seconds = s.seconds < 0.01 ? 0.01 : s.seconds;
    }

    // A stage starts; the one before it is over. Those passed over were not needed this time and count as done.
    void begin(const std::string& id, std::string text, Clock::time_point at = Clock::now()) {
        std::lock_guard lock(m_mutex);
        close(at);
        for (std::size_t i = 0; i < m_stages.size(); ++i)
            if (m_stages[i].id == id && i >= m_at) m_at = i;
        m_open = true;
        m_since = at;
        m_text = std::move(text);
    }
    // Everything is there: only now is the bar full.
    void ready(std::string text, Clock::time_point at = Clock::now()) {
        std::lock_guard lock(m_mutex);
        close(at);
        m_ready = true;
        m_text = std::move(text);
    }
    // Something that can be done without did not load; the start goes on and this is told afterwards.
    void note(std::string what) {
        std::lock_guard lock(m_mutex);
        m_notes.push_back(std::move(what));
    }
    Now now(Clock::time_point at = Clock::now()) const {
        std::lock_guard lock(m_mutex);
        Now n;
        n.text = m_text;
        n.ready = m_ready;
        double all = 0, over = 0;
        for (std::size_t i = 0; i < m_stages.size(); ++i) {
            all += m_stages[i].seconds;
            if (i < m_at) over += m_stages[i].seconds;
        }
        n.done = m_ready ? 1.0 : all > 0 ? over / all : 0;
        if (m_open) {
            n.running = std::chrono::duration<double>(at - m_since).count();
            n.slow = n.running > 6 && n.running > 3 * m_stages[m_at].seconds;
        }
        return n;
    }
    std::map<std::string, double> took() const { std::lock_guard lock(m_mutex); return m_took; }
    std::vector<std::string> notes() const { std::lock_guard lock(m_mutex); return m_notes; }

private:
    void close(Clock::time_point at) {
        if (m_open && m_at < m_stages.size()) {
            m_took[m_stages[m_at].id] = std::chrono::duration<double>(at - m_since).count();
            ++m_at;
        }
        m_open = false;
    }

    mutable std::mutex m_mutex;
    std::vector<Stage> m_stages;
    std::size_t m_at = 0;
    bool m_open = false, m_ready = false;
    Clock::time_point m_since{};
    std::string m_text;
    std::map<std::string, double> m_took;
    std::vector<std::string> m_notes;
};

using Paint = std::function<void(draftui::Canvas&, const Progress::Now&, double shown, double seconds, bool still)>;

// What each stage took, kept beside the program's settings so that the next bar has this computer's own shares. A file that is
// not there or cannot be read is no times.
std::map<std::string, double> readTimes(const std::filesystem::path& file);
void writeTimes(const std::filesystem::path& file, const std::map<std::string, double>& took);

}  // namespace start

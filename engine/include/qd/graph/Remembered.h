#pragma once
// Draft Core engine (EffectDraft Suite) - what a node worked out last, kept while the question stays the same.
//
// Playback renders several frames of one clip at once, each on its own thread and all through the same node. So the
// answer is handed out by shared pointer - a thread keeps the one it asked for while another replaces it - and it is
// made outside the lock: two threads may both make it once, and neither waits on the other's work.
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace qd {

template <typename T>
class Remembered {
public:
    // make() -> std::shared_ptr<const T>; an empty answer is handed back and not kept.
    template <typename Make>
    std::shared_ptr<const T> get(const std::string& key, Make&& make) {
        {
            std::lock_guard lock(m_mutex);
            if (m_value && key == m_key) return m_value;
        }
        std::shared_ptr<const T> made = std::forward<Make>(make)();
        if (!made) return made;
        std::lock_guard lock(m_mutex);
        m_key = key;
        m_value = made;
        return made;
    }

private:
    std::mutex m_mutex;
    std::string m_key;
    std::shared_ptr<const T> m_value;
};

} // namespace qd

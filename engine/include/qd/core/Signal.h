#pragma once
// Draft Core engine (EffectDraft Space) - type-safe signals (observer pattern) for model -> UI notifications.
#include <cstdint>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace qd {

template <typename... Args>
class Signal {
public:
    using Slot = std::function<void(Args...)>;
    using Connection = uint64_t;

    Connection connect(Slot slot) {
        std::lock_guard lock(m_mutex);
        Connection id = ++m_nextId;
        m_slots.emplace_back(id, std::move(slot));
        return id;
    }

    void disconnect(Connection id) {
        std::lock_guard lock(m_mutex);
        std::erase_if(m_slots, [id](const auto& s) { return s.first == id; });
    }

    void emit(Args... args) const {
        std::vector<std::pair<Connection, Slot>> copy;
        {
            std::lock_guard lock(m_mutex);
            copy = m_slots; // allow slots to (dis)connect while emitting
        }
        for (auto& [id, slot] : copy) slot(args...);
    }

    size_t size() const {
        std::lock_guard lock(m_mutex);
        return m_slots.size();
    }

private:
    mutable std::mutex m_mutex;
    std::vector<std::pair<Connection, Slot>> m_slots;
    Connection m_nextId = 0;
};

} // namespace qd

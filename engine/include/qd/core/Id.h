#pragma once
// Draft Core engine (EffectDraft Suite) - stable object identifiers (survive save/load, used by undo commands).
#include <atomic>
#include <cstdint>
#include <random>
#include <string>

namespace qd {

using ObjectId = uint64_t;

inline ObjectId generateId() {
    // Random high bits + counter: unique within a process and practically unique across sessions.
    static const uint64_t seed = [] {
        std::random_device rd;
        return (static_cast<uint64_t>(rd()) << 32) ^ rd();
    }();
    static std::atomic<uint64_t> counter{1};
    return (seed & 0xFFFFFFFF00000000ull) | (counter.fetch_add(1) & 0xFFFFFFFFull);
}

} // namespace qd

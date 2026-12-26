// Draft Core engine (EffectDraft Suite) - memory for pictures: see MemoryBudget.h.
#include "qd/core/MemoryBudget.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>

#include "qd/core/SystemInfo.h"

namespace qd::memory {

namespace {
constexpr uint64_t MiB = uint64_t(1) << 20, GiB = uint64_t(1) << 30;
std::atomic<uint64_t> g_set{0}, g_share{0};

uint64_t installed() {
    static const uint64_t bytes = [] {
        const uint64_t ram = sys::systemInfo().ramBytes;
        return ram ? ram : 4 * GiB;  // not known: as if there were little
    }();
    return bytes;
}

uint64_t available() {
    static std::mutex m;
    static std::chrono::steady_clock::time_point asked;
    static uint64_t bytes = 0;
    std::lock_guard lock(m);
    const auto now = std::chrono::steady_clock::now();
    if (bytes == 0 || now - asked > std::chrono::milliseconds(250)) {
        const uint64_t free = sys::systemInfo().ramAvailableBytes;
        bytes = free ? free : installed();  // not known: no reason to hold back
        asked = now;
    }
    return bytes;
}
} // namespace

uint64_t pictureBudgetFor(uint64_t installedBytes) { return std::clamp<uint64_t>(installedBytes / 32, 192 * MiB, 2 * GiB); }

uint64_t pictureLimitFor(uint64_t installedBytes, uint64_t availableBytes, uint64_t keptBytes) {
    const uint64_t budget = pictureBudgetFor(installedBytes), leave = std::max<uint64_t>(installedBytes / 10, 512 * MiB);
    if (availableBytes >= leave) return std::min(budget, keptBytes + (availableBytes - leave));
    const uint64_t give = leave - availableBytes;
    return std::min(budget, keptBytes > give ? keptBytes - give : 0);
}

uint64_t recycledLimitFor(uint64_t installedBytes) { return std::clamp<uint64_t>(installedBytes / 32, 64 * MiB, 512 * MiB); }

void setShare(uint64_t bytes) { g_share.store(bytes, std::memory_order_relaxed); }

uint64_t machineBytes() {
    const uint64_t share = g_share.load(std::memory_order_relaxed);
    return share ? std::min(share, installed()) / 11 * 16 : installed();
}

uint64_t pictureBudget() {
    const uint64_t set = g_set.load(std::memory_order_relaxed);
    return set ? set : pictureBudgetFor(machineBytes());
}

uint64_t pictureLimit(uint64_t keptBytes) {
    if (const uint64_t set = g_set.load(std::memory_order_relaxed)) return set;
    return pictureLimitFor(machineBytes(), available(), keptBytes);
}

void setPictureBudget(uint64_t bytes) { g_set.store(bytes, std::memory_order_relaxed); }

size_t picturesThatFit(uint64_t bytesEach, size_t wanted, size_t least) {
    if (bytesEach == 0) return std::max(wanted, least);
    return std::max(least, std::min(wanted, static_cast<size_t>(2 * pictureBudget() / bytesEach)));
}

} // namespace qd::memory

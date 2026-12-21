#pragma once
// The job system as the web module sees it: one thread. A page may only share memory between threads when the whole
// site is cross-origin isolated, so the module splits work by asking for smaller areas instead (one worker per area).
// This header stands in for engine/include/qd/core/JobSystem.h by coming first on the include path; the interface the
// engine's pixel code uses is the same.
#include <cstddef>
#include <functional>

namespace qd {
class JobSystem {
public:
    static JobSystem& instance() {
        static JobSystem jobs;
        return jobs;
    }
    unsigned threadCount() const { return 1; }
    void parallelFor(size_t begin, size_t end, size_t, const std::function<void(size_t, size_t)>& body) {
        if (end > begin) body(begin, end);
    }
};
} // namespace qd

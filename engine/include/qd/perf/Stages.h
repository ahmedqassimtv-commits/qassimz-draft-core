#pragma once
// Draft Core engine (EffectDraft Suite) - where frame time goes (decode, conversion, GPU transfers, GPU work).
// Off by default (one relaxed atomic load per stage); qd-bench turns it on to report a breakdown.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace qd::perf {

enum class Stage : int { Decode, Convert, Upload, GpuWait, Download, Count };
const char* stageName(Stage s);

void enableStageTiming(bool on);
bool stageTimingEnabled();
void addStageTime(Stage s, int64_t micros);
std::array<double, size_t(Stage::Count)> stageMillis();  // totals since the last reset
void resetStageTimes();  // the counts below as well

// What the readers have done, counted while the timing is on: pictures a decoder gave out, packets it was let off (no
// other picture needs them), jumps to a key frame, key frames decoded only to have something to show at once, and
// readings given up because nobody waited for them any more.
enum class Work : int { Decoded, Passed, Sought, Glimpsed, GivenUp, Count };
void addWork(Work w, int64_t n = 1);
int64_t workDone(Work w);

class ScopedStage {
public:
    explicit ScopedStage(Stage s) : m_stage(s), m_on(stageTimingEnabled()) {
        if (m_on) m_t0 = std::chrono::steady_clock::now();
    }
    ~ScopedStage() {
        if (m_on)
            addStageTime(m_stage, std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - m_t0).count());
    }
    ScopedStage(const ScopedStage&) = delete;
    ScopedStage& operator=(const ScopedStage&) = delete;

private:
    Stage m_stage;
    bool m_on;
    std::chrono::steady_clock::time_point m_t0;
};

} // namespace qd::perf

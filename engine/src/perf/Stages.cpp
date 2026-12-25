// Draft Core engine (EffectDraft Suite) - stage timing (see Stages.h).
#include "qd/perf/Probe.h"
#include "qd/perf/Stages.h"

namespace qd::perf {

namespace {
std::atomic<bool> g_on{std::getenv("QD_PROFILE") != nullptr};
std::array<std::atomic<int64_t>, size_t(Stage::Count)> g_micros{};
} // namespace

const char* stageName(Stage s) {
    switch (s) {
    case Stage::Decode: return "decode";
    case Stage::Convert: return "convert";
    case Stage::Upload: return "upload";
    case Stage::GpuWait: return "gpu";
    case Stage::Download: return "download";
    default: return "?";
    }
}

void enableStageTiming(bool on) { g_on.store(on, std::memory_order_relaxed); }
bool stageTimingEnabled() { return g_on.load(std::memory_order_relaxed); }
void addStageTime(Stage s, int64_t micros) {
    if (s >= Stage::Count) return;
    g_micros[size_t(s)].fetch_add(micros, std::memory_order_relaxed);
    static constexpr const char* kNames[] = {"stage.decode", "stage.convert", "stage.upload", "stage.gpu_wait", "stage.download"};
    Probes::get().add(kNames[size_t(s)], Probes::now() - micros, micros, 0);
}

std::array<double, size_t(Stage::Count)> stageMillis() {
    std::array<double, size_t(Stage::Count)> out{};
    for (size_t i = 0; i < out.size(); ++i) out[i] = double(g_micros[i].load(std::memory_order_relaxed)) / 1000.0;
    return out;
}

void resetStageTimes() {
    for (auto& v : g_micros) v.store(0, std::memory_order_relaxed);
}

} // namespace qd::perf

// Adaptive performance profile: system info sanity + the rules on made-up machines.
#include <functional>
#include <string>

#include "qd/core/SystemInfo.h"
#include "qd/perf/Profile.h"

using namespace qd;
using namespace qd::perf;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define FTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define FCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
constexpr uint64_t GB = uint64_t(1) << 30;

Machine machine(unsigned cores, uint64_t ramGb, bool gpu, bool discrete, uint64_t vramGb) {
    Machine m;
    m.physicalCores = cores;
    m.logicalCores = cores * 2;
    m.ramBytes = ramGb * GB;
    m.hasGpu = gpu;
    m.gpuDiscrete = discrete;
    m.gpuMemoryBytes = vramGb * GB;
    m.gpuName = gpu ? "Test GPU" : "";
    return m;
}
} // namespace

FTEST(perf_system_info_is_sane) {
    const auto s = sys::systemInfo();
    FCHECK(s.logicalCores >= 1);
    FCHECK(s.physicalCores >= 1 && s.physicalCores <= s.logicalCores);
    FCHECK(s.ramBytes > 256ull * 1024 * 1024);  // any machine that runs the tests has more than this
    FCHECK(s.ramAvailableBytes <= s.ramBytes);
    FCHECK(!s.os.empty());
    const auto& m = currentMachine();
    FCHECK(m.physicalCores == s.physicalCores && m.ramBytes == s.ramBytes);
    const auto& p = currentProfile();
    FCHECK(p.renderWorkers >= 1 && p.framesAhead >= 12 && !p.notes.empty());
    FCHECK(p.toJson().dump().find("\"tier\"") != std::string::npos);
}

FTEST(perf_profile_tiers) {
    // The weakest resource decides the tier.
    FCHECK(profileFor(machine(2, 4, false, false, 0)).tier == Tier::Low);
    FCHECK(profileFor(machine(4, 8, true, true, 8)).tier == Tier::Low);           // too little RAM for Mid
    FCHECK(profileFor(machine(4, 16, false, false, 0)).tier == Tier::Mid);
    FCHECK(profileFor(machine(8, 32, true, false, 2)).tier == Tier::Mid);         // integrated GPU
    FCHECK(profileFor(machine(8, 32, true, true, 4)).tier == Tier::High);         // 4 GB discrete
    FCHECK(profileFor(machine(8, 16, true, true, 8)).tier == Tier::Mid);          // RAM holds it back
    FCHECK(profileFor(machine(16, 64, true, true, 8)).tier == Tier::Workstation);
    FCHECK(profileFor(machine(16, 64, true, true, 6)).tier == Tier::High);        // 6 GB VRAM: not workstation
    // RX 580 8 GB, 6 cores, 16 GB: Mid.
    FCHECK(profileFor(machine(6, 16, true, true, 8)).tier == Tier::Mid);
}

FTEST(perf_profile_playback_resolution) {
    const auto low = profileFor(machine(2, 8, false, false, 0));
    FCHECK(low.playbackQuality(1920, 1080) == 0.5f);
    FCHECK(low.playbackQuality(3840, 2160) == 0.25f);
    FCHECK(low.playbackQuality(1280, 720) == 0.5f);
    FCHECK(low.playbackQuality(640, 360) == 1.0f);
    const auto mid = profileFor(machine(6, 16, true, true, 8));
    FCHECK(mid.playbackQuality(1920, 1080) == 1.0f);
    FCHECK(mid.playbackQuality(3840, 2160) == 0.5f);
    const auto ws = profileFor(machine(16, 64, true, true, 16));
    FCHECK(ws.playbackQuality(3840, 2160) == 1.0f);
    FCHECK(ws.playbackQuality(7680, 4320) == 0.5f);
    FCHECK(ws.playbackQuality(0, 0) == 1.0f);  // degenerate sizes don't crash
}

FTEST(perf_profile_workers_cache_proxies_codecs) {
    auto cpuOnly = profileFor(machine(8, 32, false, false, 0));
    FCHECK(!cpuOnly.preferGpuRender && cpuOnly.renderWorkers == 4);
    FCHECK(profileFor(machine(1, 2, false, false, 0)).renderWorkers == 1);
    FCHECK(profileFor(machine(32, 128, false, false, 0)).renderWorkers == 6);
    auto gpu = profileFor(machine(6, 16, true, true, 8));
    FCHECK(gpu.preferGpuRender && gpu.renderWorkers == 2);
    FCHECK(profileFor(machine(12, 64, true, true, 12)).renderWorkers == 3);
    // Cache: RAM / 8, clamped to 256 MB .. 8 GB.
    FCHECK(gpu.frameCacheBytes == GB / 2);
    FCHECK(profileFor(machine(2, 1, false, false, 0)).frameCacheBytes == 192ull << 20);
    FCHECK(profileFor(machine(32, 256, true, true, 24)).frameCacheBytes == 2 * GB);
    // Proxies follow the tier.
    FCHECK(gpu.autoProxies && gpu.proxyAboveHeight == 1440 && gpu.proxyHeight == 720);
    const auto low = profileFor(machine(2, 8, false, false, 0));
    FCHECK(low.autoProxies && low.proxyAboveHeight == 720 && low.proxyHeight == 540);
    FCHECK(!profileFor(machine(16, 64, true, true, 16)).autoProxies);
    // Hardware codecs only when the machine has them.
    FCHECK(!gpu.hardwareDecode && !gpu.hardwareEncode);
    Machine m = machine(6, 16, true, true, 8);
    m.hardwareDecode = {"d3d11va"};
    m.hardwareEncode = {"h264_amf"};
    const auto hw = profileFor(m);
    FCHECK(hw.hardwareDecode && hw.hardwareEncode);
    const std::string js = hw.toJson().dump();
    FCHECK(js.find("\"playbackQualityUhd\"") != std::string::npos && js.find("\"notes\"") != std::string::npos);
    FCHECK(toJson(m).dump().find("d3d11va") != std::string::npos);
}

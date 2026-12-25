// Draft Core engine (EffectDraft Suite) - adaptive performance profile.
#include "qd/perf/Profile.h"

#include <algorithm>
#include <mutex>

#include "qd/core/MemoryBudget.h"
#include "qd/core/SystemInfo.h"
#include "qd/gpu/Gpu.h"
#include "qd/media/Media.h"

namespace qd::perf {

namespace {
constexpr uint64_t GiB = uint64_t(1) << 30;
constexpr uint64_t MiB = uint64_t(1) << 20;

std::string gib(uint64_t b) { return std::to_string((b + GiB / 2) / GiB) + " GB"; }
} // namespace

const char* tierName(Tier t) {
    switch (t) {
    case Tier::Low: return "low";
    case Tier::Mid: return "mid";
    case Tier::High: return "high";
    case Tier::Workstation: return "workstation";
    }
    return "low";
}

float Profile::playbackQuality(int width, int height) const {
    const int64_t px = int64_t(std::max(1, width)) * int64_t(std::max(1, height));
    for (float q : {1.0f, 0.5f}) {
        if (int64_t(double(px) * q * q) <= playbackPixelBudget) return q;
    }
    return 0.25f;
}

Profile profileFor(const Machine& m) {
    Profile p;
    const unsigned cores = std::max(1u, m.physicalCores);
    const bool strongGpu = m.hasGpu && m.gpuDiscrete && m.gpuMemoryBytes >= 4 * GiB;
    const bool bigGpu = m.hasGpu && m.gpuDiscrete && m.gpuMemoryBytes >= 8 * GiB;

    // Tier: every resource has to be there; the weakest one decides.
    if (cores >= 12 && m.ramBytes >= 48 * GiB && bigGpu) p.tier = Tier::Workstation;
    else if (cores >= 8 && m.ramBytes >= 24 * GiB && strongGpu) p.tier = Tier::High;
    else if (cores >= 4 && m.ramBytes >= 12 * GiB) p.tier = Tier::Mid;
    else p.tier = Tier::Low;
    p.notes.push_back(std::string("tier ") + tierName(p.tier) + ": " + std::to_string(cores) + " cores, " + gib(m.ramBytes) +
                      " RAM, " + (m.hasGpu ? m.gpuName + " (" + gib(m.gpuMemoryBytes) + ")" : std::string("no GPU")));

    // Pixel budget per playback frame: 1080p is 2.07 MP, UHD 8.29 MP.
    switch (p.tier) {
    case Tier::Low: p.playbackPixelBudget = 960 * 540; break;           // 1080p plays at Half
    case Tier::Mid: p.playbackPixelBudget = 1920 * 1080; break;         // 1080p Full, UHD Half
    case Tier::High: p.playbackPixelBudget = 2560 * 1440; break;        // up to 1440p Full, UHD Half
    case Tier::Workstation: p.playbackPixelBudget = 4096 * 2160; break; // UHD / DCI 4K Full
    }

    // Rendering: the GPU when it is a real one; the integrated ones still beat the CPU on effects.
    p.preferGpuRender = m.hasGpu;
    if (p.preferGpuRender) {
        // GPU frames: one in flight on the device plus one decoding/uploading keeps it busy.
        p.renderWorkers = cores >= 8 ? 3 : 2;
    } else {
        // CPU frames: each frame already uses a parallel loop, so a few frames at once is enough.
        p.renderWorkers = std::clamp(int(cores) / 2, 1, 6);
    }
    p.notes.push_back(std::string("render on ") + (p.preferGpuRender ? "GPU" : "CPU") + ", " +
                      std::to_string(p.renderWorkers) + " frames in parallel");

    p.framesAhead = p.tier == Tier::Low ? 12 : p.tier == Tier::Mid ? 24 : p.tier == Tier::High ? 36 : 48;

    p.frameCacheBytes = memory::pictureBudgetFor(m.ramBytes);  // for the whole program: see MemoryBudget.h

    // Proxies: only for media heavier than this machine plays back comfortably.
    switch (p.tier) {
    case Tier::Low: p.autoProxies = true; p.proxyAboveHeight = 720; p.proxyHeight = 540; break;
    case Tier::Mid: p.autoProxies = true; p.proxyAboveHeight = 1440; p.proxyHeight = 720; break;
    case Tier::High: p.autoProxies = true; p.proxyAboveHeight = 2160; p.proxyHeight = 1080; break;
    case Tier::Workstation: p.autoProxies = false; p.proxyAboveHeight = 0; p.proxyHeight = 1080; break;
    }
    p.notes.push_back(p.autoProxies ? "automatic proxies for media taller than " + std::to_string(p.proxyAboveHeight) + "p (" +
                                          std::to_string(p.proxyHeight) + "p proxies)"
                                    : std::string("no automatic proxies"));

    p.hardwareDecode = !m.hardwareDecode.empty();
    p.hardwareEncode = !m.hardwareEncode.empty();
    p.notes.push_back(std::string("hardware decode ") + (p.hardwareDecode ? "available" : "not available") +
                      ", hardware encode " + (p.hardwareEncode ? "available" : "not available"));
    return p;
}

Json Profile::toJson() const {
    Json j = Json::object();
    j["tier"] = tierName(tier);
    j["playbackPixelBudget"] = int64_t(playbackPixelBudget);
    j["playbackQuality1080p"] = double(playbackQuality(1920, 1080));
    j["playbackQualityUhd"] = double(playbackQuality(3840, 2160));
    j["preferGpuRender"] = preferGpuRender;
    j["renderWorkers"] = renderWorkers;
    j["framesAhead"] = framesAhead;
    j["frameCacheMB"] = int64_t(frameCacheBytes / MiB);
    j["autoProxies"] = autoProxies;
    j["proxyAboveHeight"] = proxyAboveHeight;
    j["proxyHeight"] = proxyHeight;
    j["hardwareDecode"] = hardwareDecode;
    j["hardwareEncode"] = hardwareEncode;
    Json n = Json::array();
    for (const auto& s : notes) n.push(s);
    j["notes"] = std::move(n);
    return j;
}

Json toJson(const Machine& m) {
    Json j = Json::object();
    j["os"] = m.os;
    j["cpu"] = m.cpu;
    j["physicalCores"] = int(m.physicalCores);
    j["logicalCores"] = int(m.logicalCores);
    j["ramGB"] = double(m.ramBytes) / double(GiB);
    Json g = Json::object();
    g["available"] = m.hasGpu;
    g["name"] = m.gpuName;
    g["vendor"] = m.gpuVendor;
    g["discrete"] = m.gpuDiscrete;
    g["memoryGB"] = double(m.gpuMemoryBytes) / double(GiB);
    j["gpu"] = std::move(g);
    Json d = Json::array(), e = Json::array();
    for (const auto& s : m.hardwareDecode) d.push(s);
    for (const auto& s : m.hardwareEncode) e.push(s);
    j["hardwareDecode"] = std::move(d);
    j["hardwareEncode"] = std::move(e);
    return j;
}

const Machine& currentMachine() {
    static Machine m;
    static std::once_flag once;
    std::call_once(once, [] {
        const auto s = sys::systemInfo();
        m.os = s.os;
        m.cpu = s.cpu;
        m.physicalCores = s.physicalCores;
        m.logicalCores = s.logicalCores;
        m.ramBytes = s.ramBytes;
        if (auto dev = gpu::defaultDevice()) {
            const auto& a = dev->info();
            m.hasGpu = !a.software;
            m.gpuName = a.name;
            m.gpuVendor = a.vendor;
            m.gpuDiscrete = a.discrete;
            m.gpuMemoryBytes = a.memoryBytes;
        }
    });
    return m;
}

const Machine& measuredMachine() {
    static const Machine all = [] {
        Machine m = currentMachine();
        const auto caps = hardwareCapabilities();
        m.hardwareDecode = caps.decodeDevices;
        m.hardwareEncode = caps.encoders;
        return m;
    }();
    return all;
}

const Profile& currentProfile() {
    static const Profile p = profileFor(currentMachine());
    return p;
}

} // namespace qd::perf

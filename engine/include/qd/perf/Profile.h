#pragma once
// Draft Core engine (EffectDraft Suite) - adaptive performance profile.
//
// The engine looks at the machine (cores, memory, GPU, hardware codecs) once and picks settings
// that keep playback real-time on it, like an NLE choosing playback resolution and proxies for you:
//
//   Machine ──► tier (Low / Mid / High / Workstation) ──► Profile
//                                                         ├─ playback pixel budget → Full / Half / Quarter
//                                                         ├─ frames rendered in parallel, prefetch depth
//                                                         ├─ frame cache size (share of RAM)
//                                                         ├─ automatic proxies (which media heights)
//                                                         └─ GPU render / hardware decode / encode on or off
//
// profileFor() is a pure function of Machine, so every rule is unit-tested on made-up machines.
#include <cstdint>
#include <string>
#include <vector>

#include "qd/core/Json.h"

namespace qd::perf {

enum class Tier { Low, Mid, High, Workstation };
const char* tierName(Tier t);

struct Machine {
    std::string os, cpu;
    unsigned physicalCores = 1, logicalCores = 1;
    uint64_t ramBytes = 0;
    bool hasGpu = false;           // a usable (non-software) Vulkan device
    std::string gpuName, gpuVendor;
    bool gpuDiscrete = false;
    uint64_t gpuMemoryBytes = 0;   // dedicated VRAM (shared memory for integrated GPUs)
    std::vector<std::string> hardwareDecode;  // "d3d11va", "cuda", "videotoolbox"...
    std::vector<std::string> hardwareEncode;  // "h264_amf", "hevc_nvenc"...
};

struct Profile {
    Tier tier = Tier::Low;
    // Most pixels per playback frame that stay real-time with a typical effect stack. Playback picks the
    // largest of Full / Half / Quarter resolution that fits (see playbackQuality()).
    int64_t playbackPixelBudget = 0;
    bool preferGpuRender = false;
    int renderWorkers = 1;            // playback frames rendered at the same time
    int framesAhead = 12;             // playback prefetch
    uint64_t frameCacheBytes = 0;     // renderer frame cache
    bool autoProxies = true;          // make proxies for heavy media in the background
    int proxyAboveHeight = 0;         // media taller than this gets a proxy (0 = never)
    int proxyHeight = 540;
    bool hardwareDecode = false;
    bool hardwareEncode = false;
    std::vector<std::string> notes;   // why: one line per decision, for the UI and the benchmark report

    // Playback resolution (1, 0.5 or 0.25) for a sequence of this size.
    float playbackQuality(int width, int height) const;
    Json toJson() const;
};

Profile profileFor(const Machine& m);
// This computer (system info + default GPU). Probed once, then cached.
const Machine& currentMachine();
// The same with the hardware decoders and encoders that open here. Finding out opens every one of them, which takes seconds on
// some drivers: for a report, never on the way to a picture or on an interface's thread.
const Machine& measuredMachine();
const Profile& currentProfile();
Json toJson(const Machine& m);

} // namespace qd::perf

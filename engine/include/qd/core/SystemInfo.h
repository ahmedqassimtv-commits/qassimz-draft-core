#pragma once
// Draft Core engine (EffectDraft Space) - what this computer has: CPU cores, memory, OS.
// The GPU side comes from qd::gpu (Vulkan) and the media side from hardwareCapabilities().
#include <cstdint>
#include <string>

namespace qd::sys {

struct SystemInfo {
    std::string os;               // "Windows 10.0.22631", "Linux 6.8.0", "macOS 14.5"
    std::string cpu;              // "AMD Ryzen 7 5800X 8-Core Processor"
    unsigned logicalCores = 1;    // hardware threads
    unsigned physicalCores = 1;   // real cores (SMT siblings counted once)
    uint64_t ramBytes = 0;        // installed memory
    uint64_t ramAvailableBytes = 0;
};

// Read once per call (cheap: a few system calls). Never fails: unknown fields keep their defaults.
SystemInfo systemInfo();

} // namespace qd::sys

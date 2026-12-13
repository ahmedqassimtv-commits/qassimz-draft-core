// Compiled only when the Vulkan SDK is not available at build time: GPU is reported
// as unavailable and the engine renders on the CPU.
#include "qd/gpu/Gpu.h"

namespace qd::gpu {
std::vector<AdapterInfo> enumerateAdapters() { return {}; }
DevicePtr createDevice(int) { return nullptr; }
} // namespace qd::gpu

#pragma once

#include "vfx/image.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vfx {
namespace gpu {

enum class GpuBackend {
    Auto,
    DirectX12,
    CUDA,
    OpenCL,
    CpuFallback
};

struct GpuDeviceInfo {
    // Always CpuFallback today: no kernel in this library is dispatched through a
    // GPU API. A detected device is named in deviceName and its VRAM is reported,
    // but the compute work runs on the CPU.
    GpuBackend activeBackend = GpuBackend::CpuFallback;
    std::string deviceName = "CPU Fallback Engine";
    uint64_t dedicatedVramBytes = 0;
    uint32_t maxThreadsPerGroup = 256;
    bool supportsFp32Compute = true;
};

struct GpuKernelConfig {
    uint32_t groupSizeX = 16;
    uint32_t groupSizeY = 16;
    uint32_t groupSizeZ = 1;
    uint32_t sharedMemoryBytes = 4096;
};

// Represents a 2D RGBA32F GPU texture (with host staging mirror for fallback/transfer)
class GpuTexture2D {
public:
    GpuTexture2D() = default;
    GpuTexture2D(int width, int height);

    int width() const { return width_; }
    int height() const { return height_; }
    bool valid() const { return width_ > 0 && height_ > 0; }

    void uploadFrom(const ImageRGBAF& hostImg);
    ImageRGBAF downloadToHost() const;

    // Raw staging access (used by CpuFallback or backend uploaders)
    const ImageRGBAF& hostMirror() const { return hostMirror_; }
    ImageRGBAF& hostMirror() { return hostMirror_; }

    void* nativeResource() const { return nativeHandle_; }
    void setNativeResource(void* handle) { nativeHandle_ = handle; }

private:
    int width_ = 0;
    int height_ = 0;
    ImageRGBAF hostMirror_;
    void* nativeHandle_ = nullptr; // ID3D12Resource* / CUdeviceptr / cl_mem
};

// Unified GPU Foundation Context
class GpuContext {
public:
    explicit GpuContext(GpuBackend preferredBackend = GpuBackend::Auto);
    ~GpuContext();

    GpuContext(const GpuContext&) = delete;
    GpuContext& operator=(const GpuContext&) = delete;

    bool initialize(GpuBackend preferredBackend = GpuBackend::Auto);
    void shutdown();

    const GpuDeviceInfo& deviceInfo() const { return info_; }
    GpuBackend activeBackend() const { return info_.activeBackend; }

    // Loads shader source/bytecode path for a given kernel name
    bool registerShaderSource(const std::string& kernelName, const std::string& shaderPath);
    std::string getShaderPath(const std::string& kernelName) const;

    // Dispatches a 2D kernel. There is no native compute path in this build: the
    // provided CPU lambda always performs the work, tile-parallel across cores,
    // whatever device is detected. deviceInfo().activeBackend reports CpuFallback
    // so callers can tell a detected GPU from a GPU that actually executed.
    using CpuFallbackFn = std::function<void(int x, int y)>;
    bool dispatch2D(
        const std::string& kernelName,
        int width,
        int height,
        const GpuKernelConfig& cfg,
        const CpuFallbackFn& cpuFallback);

private:
    bool tryInitD3D12();
    bool tryInitCUDA();
    bool tryInitOpenCL();

    GpuDeviceInfo info_;
    bool initialized_ = false;
    void* nativeDevice_ = nullptr;
    void* nativeQueue_ = nullptr;
    std::vector<std::pair<std::string, std::string>> shaderRegistry_;
};

} // namespace gpu
} // namespace vfx

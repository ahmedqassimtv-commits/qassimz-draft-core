#include "vfx/gpu/gpu_foundation.hpp"

#include <algorithm>
#include <thread>

#ifdef VFX_ENABLE_D3D12
#include <d3d12.h>
#include <dxgi1_6.h>
#endif

#ifdef VFX_ENABLE_CUDA
#include <cuda_runtime.h>
#endif

#ifdef VFX_ENABLE_OPENCL
#include <CL/cl.h>
#endif

namespace vfx {
namespace gpu {

GpuTexture2D::GpuTexture2D(int width, int height)
    : width_(width), height_(height), hostMirror_(width, height) {}

void GpuTexture2D::uploadFrom(const ImageRGBAF& hostImg) {
    width_ = hostImg.width();
    height_ = hostImg.height();
    hostMirror_ = hostImg;
    // The mirror is the only storage this build writes; never keep a handle that
    // belongs to a previous (and possibly released) upload.
    nativeHandle_ = nullptr;
}

ImageRGBAF GpuTexture2D::downloadToHost() const {
    return hostMirror_;
}

GpuContext::GpuContext(GpuBackend preferredBackend) {
    initialize(preferredBackend);
}

GpuContext::~GpuContext() {
    shutdown();
}

#ifdef VFX_ENABLE_D3D12
// DXGI reports adapter names as UTF-16; the rest of this library speaks UTF-8.
static std::string narrowAdapterName(const WCHAR* wide) {
    if (!wide || !*wide) return "unknown adapter";
    const int need = ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1) return "unknown adapter";
    std::vector<char> buf(static_cast<size_t>(need));
    ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf.data(), need, nullptr, nullptr);
    return std::string(buf.data());
}
#endif

bool GpuContext::tryInitD3D12() {
#ifdef VFX_ENABLE_D3D12
    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) return false;

    bool found = false;
    for (UINT i = 0;; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        const HRESULT hr = factory->EnumAdapters1(i, &adapter);
        // DXGI_ERROR_NOT_FOUND is the documented end of the list. Any other failure
        // leaves adapter null, so it has to stop the loop instead of being dereferenced.
        if (hr == DXGI_ERROR_NOT_FOUND || FAILED(hr) || !adapter) break;

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            adapter->Release();
            continue;
        }
        ID3D12Device* dev = nullptr;
        if (SUCCEEDED(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev))) && dev) {
            // Detection only: no kernel in this library is dispatched through this
            // device, so it is released here rather than held open for the lifetime of
            // the context. An idle device is not a compute path, and holding one would
            // make the context look like it owned a backend it never uses.
            dev->Release();
            info_.dedicatedVramBytes = static_cast<uint64_t>(desc.DedicatedVideoMemory);
            info_.deviceName = "DirectX 12: " + narrowAdapterName(desc.Description);
            info_.activeBackend = GpuBackend::DirectX12;
            found = true;
            adapter->Release();
            break;
        }
        adapter->Release();
    }
    factory->Release();
    return found;
#else
    return false;
#endif
}

bool GpuContext::tryInitCUDA() {
#ifdef VFX_ENABLE_CUDA
    int count = 0;
    if (cudaGetDeviceCount(&count) == cudaSuccess && count > 0) {
        cudaDeviceProp prop{};
        if (cudaGetDeviceProperties(&prop, 0) == cudaSuccess) {
            cudaSetDevice(0);
            info_.activeBackend = GpuBackend::CUDA;
            info_.deviceName = std::string("CUDA: ") + prop.name;
            info_.dedicatedVramBytes = static_cast<uint64_t>(prop.totalGlobalMem);
            info_.maxThreadsPerGroup = static_cast<uint32_t>(prop.maxThreadsPerBlock);
            return true;
        }
    }
#endif
    return false;
}

bool GpuContext::tryInitOpenCL() {
#ifdef VFX_ENABLE_OPENCL
    cl_uint numPlatforms = 0;
    if (clGetPlatformIDs(0, nullptr, &numPlatforms) == CL_SUCCESS && numPlatforms > 0) {
        std::vector<cl_platform_id> platforms(numPlatforms);
        clGetPlatformIDs(numPlatforms, platforms.data(), nullptr);
        for (auto plat : platforms) {
            cl_device_id dev = nullptr;
            if (clGetDeviceIDs(plat, CL_DEVICE_TYPE_GPU, 1, &dev, nullptr) == CL_SUCCESS && dev) {
                char nameBuf[256] = {};
                clGetDeviceInfo(dev, CL_DEVICE_NAME, sizeof(nameBuf), nameBuf, nullptr);
                cl_ulong vram = 0;
                clGetDeviceInfo(dev, CL_DEVICE_GLOBAL_MEM_SIZE, sizeof(vram), &vram, nullptr);
                // nativeDevice_ is reserved for the DirectX 12 device object that
                // shutdown() releases; the OpenCL device id is not owned here.
                info_.activeBackend = GpuBackend::OpenCL;
                info_.deviceName = std::string("OpenCL: ") + nameBuf;
                info_.dedicatedVramBytes = static_cast<uint64_t>(vram);
                return true;
            }
        }
    }
#endif
    return false;
}

bool GpuContext::initialize(GpuBackend preferredBackend) {
    shutdown();
    bool ok = false;
    if (preferredBackend == GpuBackend::Auto) {
        ok = tryInitCUDA() || tryInitD3D12() || tryInitOpenCL();
    } else if (preferredBackend == GpuBackend::DirectX12) {
        ok = tryInitD3D12();
    } else if (preferredBackend == GpuBackend::CUDA) {
        ok = tryInitCUDA();
    } else if (preferredBackend == GpuBackend::OpenCL) {
        ok = tryInitOpenCL();
    }

    if (ok) {
        // A device was found, but no kernel in this library is dispatched through
        // it: dispatch2D() only ever runs the CPU fallback. Report the detected
        // device without claiming it is the active compute backend.
        const std::string detected = info_.deviceName;
        const uint64_t detectedVram = info_.dedicatedVramBytes;
        info_.activeBackend = GpuBackend::CpuFallback;
        info_.deviceName = detected + " (device detected, no native kernel path; CPU fallback executes)";
        info_.dedicatedVramBytes = detectedVram;
    } else {
        info_.activeBackend = GpuBackend::CpuFallback;
        info_.deviceName = "Multi-Threaded CPU Fallback (GPUFoundation)";
        info_.dedicatedVramBytes = 0;
        info_.maxThreadsPerGroup = 256;
    }
    initialized_ = true;
    return true;
}

void GpuContext::shutdown() {
    // Nothing sets nativeDevice_ today: D3D12 detection releases its device straight
    // away, and no dispatch path owns one. The release stays here so a future native
    // path cannot leak a device by forgetting it.
#ifdef VFX_ENABLE_D3D12
    if (nativeDevice_) {
        static_cast<ID3D12Device*>(nativeDevice_)->Release();
    }
#endif
    nativeDevice_ = nullptr;
    nativeQueue_ = nullptr;
    initialized_ = false;
}

bool GpuContext::registerShaderSource(const std::string& kernelName, const std::string& shaderPath) {
    for (auto& kv : shaderRegistry_) {
        if (kv.first == kernelName) {
            kv.second = shaderPath;
            return true;
        }
    }
    shaderRegistry_.push_back({kernelName, shaderPath});
    return true;
}

std::string GpuContext::getShaderPath(const std::string& kernelName) const {
    for (const auto& kv : shaderRegistry_) {
        if (kv.first == kernelName) return kv.second;
    }
    return "";
}

bool GpuContext::dispatch2D(
    const std::string& /*kernelName*/,
    int width,
    int height,
    const GpuKernelConfig& /*cfg*/,
    const CpuFallbackFn& cpuFallback) {
    if (width <= 0 || height <= 0 || !cpuFallback) return false;

    // This build has no native compute dispatch: the lambda is the implementation.
    // Multi-threaded tile dispatch across available CPU cores.
    unsigned int numThreads = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    if (height < 32 || numThreads <= 1) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                cpuFallback(x, y);
        return true;
    }

    std::vector<std::thread> workers;
    workers.reserve(numThreads);
    int rowsPerThread = (height + static_cast<int>(numThreads) - 1) / static_cast<int>(numThreads);
    for (unsigned int t = 0; t < numThreads; ++t) {
        int yStart = static_cast<int>(t) * rowsPerThread;
        int yEnd = std::min(height, yStart + rowsPerThread);
        if (yStart >= yEnd) break;
        workers.emplace_back([&, yStart, yEnd]() {
            for (int y = yStart; y < yEnd; ++y)
                for (int x = 0; x < width; ++x)
                    cpuFallback(x, y);
        });
    }
    for (auto& w : workers) w.join();
    return true;
}

} // namespace gpu
} // namespace vfx

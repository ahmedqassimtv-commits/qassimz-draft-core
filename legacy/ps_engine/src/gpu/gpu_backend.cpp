#include "gpu/gpu_backend.hpp"

#include <algorithm>
#include <thread>
#include <vector>

#ifdef PS_ENABLE_D3D12
#include <d3d12.h>
#include <dxgi1_6.h>
#endif

namespace ps {

GpuBackend::GpuBackend() {
#ifdef PS_ENABLE_D3D12
    IDXGIFactory4* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        IDXGIAdapter1* adapter = nullptr;
        if (factory->EnumAdapters1(0, &adapter) != DXGI_ERROR_NOT_FOUND) {
            ID3D12Device* dev = nullptr;
            if (SUCCEEDED(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)))) {
                mode_ = GpuExecutionMode::Direct3D12;
                adapterName_ = "Direct3D 12 Hardware Adapter";
                dev->Release();
            }
            adapter->Release();
        }
        factory->Release();
    }
#endif
}

GpuBackend::~GpuBackend() = default;

void GpuBackend::dispatch2D(int width, int height, const std::function<void(int x, int y)>& fn) const {
    if (width <= 0 || height <= 0 || !fn) return;
    unsigned int threads = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    if (height < 32 || threads <= 1) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) fn(x, y);
        return;
    }
    int rows = (height + static_cast<int>(threads) - 1) / static_cast<int>(threads);
    std::vector<std::thread> pool;
    for (unsigned int t = 0; t < threads; ++t) {
        int y0 = static_cast<int>(t) * rows;
        int y1 = std::min(height, y0 + rows);
        if (y0 >= y1) break;
        pool.emplace_back([&, y0, y1]() {
            for (int y = y0; y < y1; ++y)
                for (int x = 0; x < width; ++x) fn(x, y);
        });
    }
    for (auto& w : pool) w.join();
}

} // namespace ps

#pragma once

#include <functional>
#include <string>

namespace ps {

enum class GpuExecutionMode {
    Direct3D12,
    CpuMultiThreadedFallback
};

class GpuBackend {
public:
    GpuBackend();
    ~GpuBackend();

    GpuExecutionMode mode() const { return mode_; }
    std::string adapterName() const { return adapterName_; }

    // Dispatches 2D tile/pixel compute workload
    void dispatch2D(int width, int height, const std::function<void(int x, int y)>& fn) const;

private:
    GpuExecutionMode mode_ = GpuExecutionMode::CpuMultiThreadedFallback;
    std::string adapterName_ = "Multi-Threaded CPU Compute Fallback";
};

} // namespace ps

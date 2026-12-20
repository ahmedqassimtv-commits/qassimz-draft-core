#pragma once

#include "vfx/image.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace vfx {

// Thread-safe LRU frame cache for Multi-Frame Rendering
class FrameCache {
public:
    explicit FrameCache(size_t maxFrames = 64);

    bool get(int frameIndex, ImageRGBAF& outFrame);
    void put(int frameIndex, const ImageRGBAF& frame);
    void clear();
    size_t size() const;

private:
    size_t maxFrames_;
    mutable std::mutex mutex_;
    std::list<int> lruOrder_;
    std::unordered_map<int, std::pair<ImageRGBAF, std::list<int>::iterator>> map_;
};

// Parallel Multi-Frame Rendering (MFR) scheduler
class MultiFrameRenderer {
public:
    using RenderFrameFn = std::function<ImageRGBAF(int frameIndex)>;
    using ProgressFn = std::function<void(int completed, int total)>;

    explicit MultiFrameRenderer(unsigned int workerThreads = 0, size_t cacheCapacity = 64);

    // Renders frames [startFrame..endFrame] concurrently and returns them in order
    std::vector<ImageRGBAF> renderRange(
        int startFrame,
        int endFrame,
        const RenderFrameFn& renderFn,
        const ProgressFn& onProgress = nullptr,
        std::atomic<bool>* cancelFlag = nullptr);

    FrameCache& cache() { return cache_; }

private:
    unsigned int workerCount_;
    FrameCache cache_;
};

} // namespace vfx

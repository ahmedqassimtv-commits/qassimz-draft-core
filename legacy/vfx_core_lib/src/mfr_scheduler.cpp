#include "vfx/mfr_scheduler.hpp"

#include <algorithm>
#include <thread>

namespace vfx {

FrameCache::FrameCache(size_t maxFrames) : maxFrames_(std::max<size_t>(1, maxFrames)) {}

bool FrameCache::get(int frameIndex, ImageRGBAF& outFrame) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(frameIndex);
    if (it == map_.end()) return false;
    lruOrder_.splice(lruOrder_.begin(), lruOrder_, it->second.second);
    outFrame = it->second.first;
    return true;
}

void FrameCache::put(int frameIndex, const ImageRGBAF& frame) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = map_.find(frameIndex);
    if (it != map_.end()) {
        it->second.first = frame;
        lruOrder_.splice(lruOrder_.begin(), lruOrder_, it->second.second);
        return;
    }
    if (map_.size() >= maxFrames_) {
        int evict = lruOrder_.back();
        lruOrder_.pop_back();
        map_.erase(evict);
    }
    lruOrder_.push_front(frameIndex);
    map_[frameIndex] = {frame, lruOrder_.begin()};
}

void FrameCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    map_.clear();
    lruOrder_.clear();
}

size_t FrameCache::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return map_.size();
}

MultiFrameRenderer::MultiFrameRenderer(unsigned int workerThreads, size_t cacheCapacity)
    : cache_(cacheCapacity) {
    unsigned int hw = std::thread::hardware_concurrency();
    workerCount_ = (workerThreads > 0) ? workerThreads : std::max(1u, std::min(8u, hw ? hw : 4u));
}

std::vector<ImageRGBAF> MultiFrameRenderer::renderRange(
    int startFrame,
    int endFrame,
    const RenderFrameFn& renderFn,
    const ProgressFn& onProgress,
    std::atomic<bool>* cancelFlag) {
    if (endFrame < startFrame || !renderFn) return {};
    const int total = endFrame - startFrame + 1;
    std::vector<ImageRGBAF> results(static_cast<size_t>(total));

    std::atomic<int> nextOffset{0};
    std::atomic<int> completed{0};
    std::mutex progMtx;

    unsigned int threadsToLaunch = std::min(workerCount_, static_cast<unsigned int>(total));
    std::vector<std::thread> workers;
    workers.reserve(threadsToLaunch);

    for (unsigned int t = 0; t < threadsToLaunch; ++t) {
        workers.emplace_back([&]() {
            while (true) {
                if (cancelFlag && cancelFlag->load()) break;
                int offset = nextOffset.fetch_add(1);
                if (offset >= total) break;
                int frameIdx = startFrame + offset;

                ImageRGBAF frame;
                if (!cache_.get(frameIdx, frame)) {
                    frame = renderFn(frameIdx);
                    cache_.put(frameIdx, frame);
                }
                results[static_cast<size_t>(offset)] = std::move(frame);

                int done = completed.fetch_add(1) + 1;
                if (onProgress) {
                    std::lock_guard<std::mutex> lk(progMtx);
                    onProgress(done, total);
                }
            }
        });
    }

    for (auto& w : workers) w.join();
    return results;
}

} // namespace vfx

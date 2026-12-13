#pragma once
// Draft Core engine (Qassimz Draft) - sequence renderer (video + audio) and exporter.
//
// Render pipeline per frame:
//   for each video track (V1 bottom -> Vn top):
//     clip = track.clipAt(t)
//     src  = decode(media, clip.sourceTime(t))  | evaluate(generator graph)
//     src  = effects chain (clip-local time)
//     src  = transition-in mix with previous clip (if inside transition)
//     canvas = composite(canvas, src, motion transform, opacity, blend mode)
#include <atomic>
#include <functional>
#include <list>
#include <mutex>
#include <unordered_map>

#include "qd/gpu/Gpu.h"
#include "qd/project/Project.h"

namespace qd {

enum class RenderBackend { Auto, Cpu, Gpu };

struct RenderSettings {
    float quality = 1.0f; // 1.0 full res, 0.5 half (preview), 0.25 quarter
    RenderBackend backend = RenderBackend::Auto; // Auto = GPU when a device exists, else CPU
};

class FrameCache {
public:
    explicit FrameCache(size_t maxBytes = size_t(1) << 30) : m_maxBytes(maxBytes) {}
    ConstImagePtr get(uint64_t key);
    void put(uint64_t key, ConstImagePtr img);
    void clear();
    size_t bytes() const { return m_bytes; }

private:
    std::mutex m_mutex;
    std::list<std::pair<uint64_t, ConstImagePtr>> m_lru;
    std::unordered_map<uint64_t, decltype(m_lru)::iterator> m_map;
    size_t m_bytes = 0, m_maxBytes;
};

class Renderer {
public:
    explicit Renderer(Project& project) : m_project(project) {}

    // Composite the sequence at time t. Output size = sequence size * quality.
    Result<ConstImagePtr> renderFrame(const Sequence& seq, Time t, const RenderSettings& rs = {});
    // Mix all audible audio at [start, start + frames).
    Result<AudioBuffer> renderAudio(const Sequence& seq, Time start, size_t frames);

    struct ExportOptions {
        EncodeSettings encode;
        Time rangeStart{};
        std::optional<Time> rangeEnd; // default: sequence end
        std::function<void(double progress)> onProgress;
        const std::atomic<bool>* cancel = nullptr;
    };
    Result<void> exportSequence(const Sequence& seq, const std::string& path, ExportOptions opts);

    FrameCache& cache() { return m_cache; }

    // One clip's layer (effects + motion + transition), without other tracks. Used for thumbnails.
    Result<ConstImagePtr> clipImage(const Sequence& seq, const Track& track, const Clip& clip, Time t, float quality);

    // Which backend the last renderFrame() used ("GPU: <name>" or "CPU").
    const std::string& lastBackend() const { return m_lastBackend; }
    void setGpuDevice(gpu::DevicePtr dev) { m_gpu = std::move(dev); m_gpuChosen = true; }
    gpu::DevicePtr gpuDevice();

private:
    Result<ConstImagePtr> renderFrameGpu(gpu::Device& dev, const Sequence& seq, Time t, const RenderSettings& rs);
    Result<gpu::TexturePtr> clipLayerGpu(gpu::Device& dev, const Sequence& seq, const Track& track, const Clip& clip, Time t, float quality);
    // Source picture at preview scale (quality), plus its authoring size (what effect parameters are written for).
    Result<ConstImagePtr> clipSource(const Sequence& seq, const Clip& clip, Time t, float quality, int* authorW = nullptr,
                                     int* authorH = nullptr);

    Project& m_project;
    FrameCache m_cache{size_t(512) << 20};
    gpu::DevicePtr m_gpu;
    bool m_gpuChosen = false;
    std::string m_lastBackend = "CPU";
};

} // namespace qd

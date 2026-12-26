#pragma once
// Draft Core engine (EffectDraft Suite) - sequence renderer (video + audio) and exporter.
//
// Render pipeline per frame:
//   for each video track (V1 bottom -> Vn top):
//     clip = track.clipAt(t)
//     src  = decode(media, clip.sourceFrameTime(t))  | evaluate(generator graph)
//            | render(nested sequence) | render(Draft Link)
//     src  = effects chain (clip-local time)
//     src  = transition-in mix with previous clip (if inside transition)
//     canvas = composite(canvas, src, motion transform, opacity, blend mode)
#include <atomic>
#include <functional>
#include <list>
#include <mutex>
#include <unordered_map>

#include "qd/audio/MixMeters.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/FrameInterp.h"
#include "qd/media/ImageSequence.h"
#include "qd/project/Project.h"
#include "qd/render/RenderCache.h"

namespace qd {

enum class RenderBackend { Auto, Cpu, Gpu };

struct RenderSettings {
    float quality = 1.0f; // 1.0 full res, 0.5 half (preview), 0.25 quarter
    RenderBackend backend = RenderBackend::Auto; // Auto = GPU when a device exists, else CPU
    bool forDisplay = false;  // only going to a window: it comes back in 8 bits, quicker to fetch and a quarter of the memory
    bool onCard = false;      // with forDisplay: the window can draw it from the graphics card (Image::onCard)
    bool eightBit = false;    // for a file of 8-bit pictures: at full quality, and fetched as forDisplay is
    bool muteEffects = false;  // the clips without their effects (Global FX Mute): to look at, never to export
    bool keepAlpha = false;   // nothing where nothing covers the frame, instead of the background: for a file that can hold it
    bool transparencyGrid = false;  // a chequered floor where nothing covers the frame, instead of the background; the same
};

// Where EncodeSettings::separateChannels puts one channel: name_L.wav, name_R.wav; _L _R _C _LFE _Ls _Rs for 5.1.
std::string channelPath(const std::string& path, int channel, int channels);

// Rendered frames kept for the next time they are asked for. Every render thread has a cache of its own, and all of them
// share one figure for the whole program (memory::pictureLimit): the frame that has waited longest goes first, whichever
// cache it is in, and a cache nobody uses any more gives its frames up to the ones in use.
class FrameCache {
public:
    FrameCache();
    ~FrameCache();
    FrameCache(const FrameCache&) = delete;
    FrameCache& operator=(const FrameCache&) = delete;
    ConstImagePtr get(uint64_t key);
    void put(uint64_t key, ConstImagePtr img);
    void clear();
    static size_t bytesInAll();  // kept by every cache of the program

private:
    struct Entry {
        uint64_t key = 0;
        ConstImagePtr image;
        size_t bytes = 0;    // counted when it was put in
        uint64_t used = 0;   // when it was last asked for, on one clock for every cache
    };
    static constexpr std::size_t kKeptOnCard = 12;
    static void makeRoom();
    uint64_t oldest();       // UINT64_MAX when there is nothing
    void dropOldest();
    void drop(std::list<Entry>::iterator it);

    std::mutex m_mutex;
    std::list<Entry> m_lru;
    std::unordered_map<uint64_t, std::list<Entry>::iterator> m_map;
};

class Renderer {
public:
    explicit Renderer(Project& project) : m_project(project) {}

    // Composite the sequence at time t. Output size = sequence size * quality.
    // Never throws: a computer or a graphics card that runs out of memory is an error to report, on whatever thread.
    Result<ConstImagePtr> renderFrame(const Sequence& seq, Time t, const RenderSettings& rs = {});
    // Mix all audible audio at [start, start + frames).
    Result<AudioBuffer> renderAudio(const Sequence& seq, Time start, size_t frames);
    // Same, in a given format (nested and linked sequences mix in the parent's format). master = false
    // skips the master-bus soft clipper (a nested mix is clipped once, by its parent).
    Result<AudioBuffer> renderAudio(const Sequence& seq, Time start, size_t frames, const AudioFormat& fmt,
                                    bool master = true);

    struct ExportOptions {
        EncodeSettings encode;
        Time rangeStart{};
        std::optional<Time> rangeEnd; // default: sequence end
        std::function<void(double progress)> onProgress;
        std::function<void(const std::string& encoder)> onEncoder; // which encoder was picked (GPU or CPU)
        const std::atomic<bool>* cancel = nullptr;
        int width = 0;  // the file's width when it is less than the sequence's; the height follows. 0 = the sequence's size
        // Frames rendered at the same time while the encoder writes (0 = the performance profile's choice).
        int renderWorkers = 0;
        // Premiere's "Use Previews": green frames come from the render cache instead of being rendered again.
        // Faster; the stored frames are ProRes, so off by default (an export renders everything at full quality).
        bool usePreviews = false;
        // Smart rendering (on by default, like Premiere): frames that show one untouched clip whose coding
        // matches the export's are copied from the source, not decoded and encoded again. Only for codecs
        // whose frames stand alone (ProRes, DNxHR) with the same profile, size, alpha, scan and colour tags.
        bool smartRender = true;
        bool useProxies = false;  // the small copies instead of the originals: quick, and only as good as they are
    };
    struct ExportStats {
        int64_t frames = 0;
        int64_t copied = 0;  // smart-rendered (copied from sources)
    };
    const ExportStats& lastExportStats() const { return m_exportStats; }
    Result<void> exportSequence(const Sequence& seq, const std::string& path, ExportOptions opts);
    // The sound of the sequence and nothing else: no picture is rendered, and the file has one audio stream
    // (settings.audioOnly and settings.audioCodec say which coding). Writes in blocks of a tenth of a second.
    Result<void> exportAudioOnly(const Sequence& seq, const std::string& path, ExportOptions opts);
    // An image sequence instead of a video file: one still per frame of the range, numbered from settings.
    Result<void> exportImageSequence(const Sequence& seq, const ImageSequenceSettings& settings, ExportOptions opts);

    FrameCache& cache() { return m_cache; }
    // Gives back what is only kept to be quick (textures and blocks waiting to be used again); the next frame asks anew.
    void releaseIdleMemory();

    // One clip's layer (effects + motion + transition), without other tracks. Used for thumbnails.
    Result<ConstImagePtr> clipImage(const Sequence& seq, const Track& track, const Clip& clip, Time t, float quality);

    // The picture an effect of the clip is given at t: the source with the effects before it. author: its full size.
    Result<ConstImagePtr> effectInput(const Sequence& seq, const Clip& clip, ObjectId effect, Time t, float quality, int* authorW, int* authorH);
    ConstImagePtr frameBefore(const Sequence& seq, const Clip& clip, const Node& effect, Time t, float quality);
    // What the masks of an effect choose (one of them, or all with 0), laid out as the frame at t shows the clip.
    Result<ConstImagePtr> maskView(const Sequence& seq, const Clip& clip, ObjectId effect, ObjectId mask, Time t, float quality);

    // Proxies follow the project's toggle (MediaPool::useProxies) unless this is off: export reads originals.
    void setUseProxies(bool on) { m_useProxies = on; }
    bool usesProxies() const { return m_useProxies && m_project.media.useProxies(); }

    // ---- disk render cache (RenderCache.h)
    // Content signature of what frame `frame` of `seq` shows (0 = not cacheable: a Draft Link is visible).
    // Independent of where clips sit on the timeline and of the proxy toggle. Call with the project lock held.
    uint64_t frameSignature(const Sequence& seq, int64_t frame);
    // Render bar colour of one frame, and the bar over [from, to) as runs of one colour.
    RenderState frameState(const Sequence& seq, int64_t frame);
    std::vector<RenderBarSegment> renderBar(const Sequence& seq, Time from, Time to);
    // Signatures of the frames in [from, to) (for deleting their render files).
    std::vector<uint64_t> frameSignatures(const Sequence& seq, Time from, Time to);
    // Read green frames from the project's render cache (on by default; export turns it off).
    void setUseDiskCache(bool on) { m_useDiskCache = on; }
    // Play sound that was mixed ahead of time (AudioPreview.h); off while it is being mixed, and for an export.
    // A clip's own sound at its speed, before its effects and level; silence where it has none.
    Result<AudioBuffer> clipAudio(const Clip& clip, Time from, size_t frames, const AudioFormat& fmt);
    void setUseAudioPreview(bool on) { m_useAudioPreview = on; }
    void setMeters(MixMeters* m) { m_meters = m; }  // every mix tells it how loud each strip was; it outlives the renderer
    // Bump when the render math changes: frames stored by older engines then no longer match (back to red).
    static constexpr uint64_t kSignatureVersion = 2;

    // Which backend the last renderFrame() used ("GPU: <name>", "CPU" or "render cache").
    const std::string& lastBackend() const { return m_lastBackend; }
    void setGpuDevice(gpu::DevicePtr dev) { m_gpu = std::move(dev); m_gpuChosen = true; }
    gpu::DevicePtr gpuDevice();

private:
    Result<ConstImagePtr> renderFrameNow(const Sequence& seq, Time t, const RenderSettings& rs);
    Result<ConstImagePtr> renderFrameGpu(gpu::Device& dev, const Sequence& seq, Time t, const RenderSettings& rs);
    // Two clips under a transition, each with its own opacity.
    Result<ConstImagePtr> jointImage(const Sequence& seq, const Track& track, const Track::Joint& joint, Time t, float quality);
    Result<gpu::TexturePtr> jointGpu(gpu::Device& dev, const Sequence& seq, const Track& track, const Track::Joint& joint, Time t, float quality, bool forDisplay);
    Result<gpu::TexturePtr> clipLayerGpu(gpu::Device& dev, const Sequence& seq, const Track& track, const Clip& clip, Time t, float quality,
                                         bool forDisplay = false);
    // Source picture at preview scale (quality), plus its authoring size (what effect parameters are written for).
    Result<ConstImagePtr> clipSource(const Sequence& seq, const Clip& clip, Time t, float quality, int* authorW = nullptr,
                                     int* authorH = nullptr, bool forDisplay = false);
    // Source picture at source time ts, with Frame Blending / Optical Flow between source frames.
    Result<ConstImagePtr> interpolatedSource(const Clip& clip, Time ts, const FrameRate& srcRate, const std::string& cacheKey,
                                             const std::function<Result<ConstImagePtr>(Time)>& fetch);
    // One clip's audio for timeline [from, from + frames), speed/reverse applied, before effects and gain.
    // Revision of seq combined with every sequence nested in it (render caches key on this).
    uint64_t deepRevision(const Sequence& seq, int depth = 0) const;
    uint64_t sourcesRevision(const Sequence& seq) const;  // 0: no file has effects of its own
    // True if the frame at t shows a Draft Link anywhere (directly or inside a nested sequence).
    bool showsLink(const Sequence& seq, Time t, int depth = 0) const;

    Result<std::shared_ptr<MediaReader>> mediaReader(const std::string& path) {
        return m_useProxies ? m_project.media.reader(path) : m_project.media.originalReader(path);
    }

    Project& m_project;
    bool m_useProxies = true;
    FrameCache m_cache;
    // Source frames around an in-between (Frame Blending / Optical Flow): last few, any clip.
    struct InterpEntry { std::string key; int64_t index; ConstImagePtr image; };
    std::mutex m_interpMutex;
    std::vector<InterpEntry> m_interpCache;
    struct FlowEntry { std::string key; int64_t index; std::shared_ptr<const interp::FlowPair> flow; };
    std::vector<FlowEntry> m_flowCache;   // the flows of the last source pairs (slow motion reuses them)
    bool m_interpOnGpu = false;            // this frame renders on the GPU: in-betweens warp there too
    bool m_useDiskCache = true;
    bool m_useAudioPreview = true;
    // What was made for the repaired places of a file's sound; the least used go when they take too much room.
    Result<std::shared_ptr<const audio::RepairPatch>> repairOf(const std::string& path, const audio::RepairSpot& spot, const AudioFormat& fmt, const audio::SourceSamples& source);
    struct Repaired {
        std::string path;
        std::uint64_t file = 0;
        audio::RepairSpot spot;
        int rate = 0, channels = 0;
        std::uint64_t used = 0;
        std::shared_ptr<const audio::RepairPatch> patch;
    };
    std::mutex m_repairMutex;
    std::vector<Repaired> m_repaired;
    std::uint64_t m_repairUse = 0;
    MixMeters* m_meters = nullptr;
    ExportStats m_exportStats;
    // Smart rendering: the source file and media time when frame `frame` shows exactly one untouched media
    // clip (no effects, motion, opacity, blend, transition or speed change; source size and rate = sequence's).
    bool passThroughSource(const Sequence& seq, int64_t frame, std::string* path, Time* sourceTime);
    // Signature parts: per-clip content hash (per sequence revision), source file identity, measured times.
    uint64_t clipHash(const Clip& clip, const Sequence& seq, uint64_t also = 0);
    uint64_t fileIdentity(const std::string& path);
    uint64_t signatureAt(const Sequence& seq, Time t, int depth, int* weight, bool* cacheable);
    struct ClipHash { uint64_t revision; uint64_t hash; };
    struct FileId { int64_t checkedMs; uint64_t id; };
    std::mutex m_sigMutex;
    std::unordered_map<uint64_t, ClipHash> m_clipHashes;
    std::unordered_map<std::string, FileId> m_fileIds;
    std::unordered_map<uint64_t, float> m_renderMs;  // signature -> how long it took here (full size)
    gpu::DevicePtr m_gpu;
    bool m_gpuChosen = false;
    std::string m_lastBackend = "CPU";
};

} // namespace qd

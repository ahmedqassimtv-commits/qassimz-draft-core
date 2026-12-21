#pragma once
// Draft Core engine (EffectDraft Suite) - disk render cache (Premiere's preview files and render bar).
//
// Frames are stored by content: the key of a frame is a signature of exactly what it shows (Renderer::
// frameSignature: the visible clips, their effects and parameters, the time inside each clip, the source
// files and when they changed, the sequence's size and background). Not the position on the timeline, so
// moving clips or a ripple keeps their renders; only what an edit really changes goes back to red.
// Two sequences that show the same frame share one file, and renders survive closing the project.
//
//   render bar   none    plays without rendering (one plain layer)
//                yellow  has effects or several layers, should play in real time on this machine
//                red     probably will not play in real time: render it (measured times win over guesses)
//                green   rendered: playback reads the stored frame
//
// Storage: <directory>/<2 hex>/<16 hex>.qdf, one ProRes frame each (FrameCodec.h). The oldest frames are
// removed past the size limit, and nothing is written when the disk is nearly full.
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "qd/core/Result.h"
#include "qd/core/Time.h"
#include "qd/image/Image.h"

namespace qd {

class Project;
class Sequence;

class RenderCache {
public:
    // Scans `directory` (created if needed) for frames stored by earlier sessions.
    explicit RenderCache(std::string directory, uint64_t limitBytes = defaultLimit());
    // <user cache folder>/QassimzDraft/render-cache (LOCALAPPDATA on Windows, ~/Library/Caches, ~/.cache).
    static std::string defaultDirectory();
    static uint64_t defaultLimit() { return uint64_t(20) << 30; }  // 20 GB, like Premiere's media cache
    static constexpr uint64_t kKeepFree = uint64_t(2) << 30;        // never fill the disk past 2 GB free

    const std::string& directory() const { return m_dir; }
    void setLimit(uint64_t bytes);
    uint64_t limit() const;

    bool contains(uint64_t signature) const;
    Result<Image> load(uint64_t signature);
    // Encodes and writes the frame (atomic: a crash never leaves half a file), then trims to the limit.
    Result<void> store(uint64_t signature, const Image& frame);
    // Deletes every stored frame (Premiere's "Delete Render Files").
    void clear();
    // Deletes these frames (Premiere's "Delete Render Files In to Out").
    size_t erase(const std::vector<uint64_t>& signatures);

    struct Stats {
        size_t frames = 0;
        uint64_t bytes = 0, limit = 0;
        uint64_t hits = 0, misses = 0, writes = 0;
    };
    Stats stats() const;

private:
    struct Entry { uint64_t bytes; uint64_t lastUse; };
    std::string pathOf(uint64_t sig) const;
    void trimLocked();
    void removeLocked(uint64_t sig);

    std::string m_dir;
    mutable std::mutex m_mutex;
    std::unordered_map<uint64_t, Entry> m_entries;
    uint64_t m_bytes = 0, m_limit, m_clock = 0;
    mutable std::atomic<uint64_t> m_hits{0}, m_misses{0};
    uint64_t m_writes = 0;
};

// ---- render bar
enum class RenderState { None, Yellow, Red, Green };
const char* renderStateName(RenderState s);  // "none" | "yellow" | "red" | "green"
struct RenderBarSegment {
    Time start, end;  // [start, end) on the sequence
    RenderState state;
};

// ---- render previews (Premiere's "Render In to Out")
struct PreviewOptions {
    bool includeYellow = true;  // false: red segments only ("Render Effects In to Out" is closer to true)
    bool everything = false;    // also frames with no colour ("Render Entire In to Out")
    int workers = 0;            // frames rendered at once (0 = the performance profile's choice)
    std::function<void(double)> onProgress;
    const std::atomic<bool>* cancel = nullptr;
};
struct PreviewResult {
    int64_t rendered = 0;  // frames written
    int64_t skipped = 0;   // already green, or not to be rendered
    int64_t failed = 0;    // could not be stored (HDR values, disk full)
};
// Renders the frames of [from, to) that need it, from the original media at full size, and stores them in
// project.renderCache (which must be set). Takes the project lock shared per frame, so editing stays possible.
Result<PreviewResult> renderPreviews(Project& project, const Sequence& seq, Time from, Time to, const PreviewOptions& opts = {});

} // namespace qd

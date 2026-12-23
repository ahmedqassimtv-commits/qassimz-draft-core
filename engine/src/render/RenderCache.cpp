// Draft Core engine (EffectDraft Suite) - disk render cache and preview rendering.
#include "qd/render/RenderCache.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <shared_mutex>
#include <thread>

#include "qd/core/MemoryBudget.h"
#include "qd/core/Log.h"
#include "qd/media/FrameCodec.h"
#include "qd/perf/Profile.h"
#include "qd/render/Renderer.h"

namespace qd {

namespace fs = std::filesystem;

namespace {
bool parseHex(const std::string& s, uint64_t& out) {
    if (s.size() != 16) return false;
    out = 0;
    for (char c : s) {
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        out = out << 4 | uint64_t(v);
    }
    return true;
}
} // namespace

std::string RenderCache::defaultDirectory() {
    fs::path base;
#if defined(_WIN32)
    if (const char* d = std::getenv("LOCALAPPDATA")) base = fs::path(d) / "QassimzDraft";
#elif defined(__APPLE__)
    if (const char* d = std::getenv("HOME")) base = fs::path(d) / "Library" / "Caches" / "QassimzDraft";
#else
    if (const char* d = std::getenv("XDG_CACHE_HOME"); d && *d) base = fs::path(d) / "qassimz-draft";
    else if (const char* home = std::getenv("HOME")) base = fs::path(home) / ".cache" / "qassimz-draft";
#endif
    if (base.empty()) base = fs::temp_directory_path() / "qassimz-draft";
    return (base / "render-cache").string();
}

RenderCache::RenderCache(std::string directory, uint64_t limitBytes) : m_dir(std::move(directory)), m_limit(limitBytes) {
    std::error_code ec;
    fs::create_directories(m_dir, ec);
    // Index what earlier sessions stored; the oldest file is used first by the trim.
    std::vector<std::pair<fs::file_time_type, uint64_t>> byAge;
    for (auto it = fs::recursive_directory_iterator(m_dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path& p = it->path();
        if (p.extension() == ".part") { fs::remove(p, ec); continue; }  // a crash during a write
        uint64_t sig;
        if (p.extension() != ".qdf" || !parseHex(p.stem().string(), sig)) continue;
        const uint64_t size = it->file_size(ec);
        byAge.push_back({it->last_write_time(ec), sig});
        m_entries[sig] = Entry{size, 0};
        m_bytes += size;
    }
    std::sort(byAge.begin(), byAge.end());
    for (const auto& [t, sig] : byAge) m_entries[sig].lastUse = ++m_clock;
    std::lock_guard lk(m_mutex);
    trimLocked();
}

std::string RenderCache::pathOf(uint64_t sig) const {
    char name[24];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(sig));
    return (fs::path(m_dir) / std::string(name, 2) / (std::string(name) + ".qdf")).string();
}

void RenderCache::setLimit(uint64_t bytes) {
    std::lock_guard lk(m_mutex);
    m_limit = bytes;
    trimLocked();
}

uint64_t RenderCache::limit() const {
    std::lock_guard lk(m_mutex);
    return m_limit;
}

bool RenderCache::contains(uint64_t sig) const {
    if (!sig) return false;
    std::lock_guard lk(m_mutex);
    return m_entries.count(sig) != 0;
}

Result<Image> RenderCache::load(uint64_t sig) {
    const std::string path = pathOf(sig);
    {
        std::lock_guard lk(m_mutex);
        auto it = m_entries.find(sig);
        if (it == m_entries.end()) {
            ++m_misses;
            return makeError("not rendered");
        }
        it->second.lastUse = ++m_clock;
    }
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    std::vector<uint8_t> bytes;
    if (f) {
        bytes.resize(size_t(f.tellg()));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
    }
    auto img = f ? framecodec::decode(bytes) : Result<Image>(makeError("cannot read " + path));
    if (!img) {  // deleted or damaged behind our back: forget it, the frame renders live
        std::lock_guard lk(m_mutex);
        removeLocked(sig);
        ++m_misses;
        return img.error();
    }
    ++m_hits;
    return img;
}

Result<void> RenderCache::store(uint64_t sig, const Image& frame) {
    if (!sig) return makeError("frame cannot be cached");
    std::error_code ec;
    const auto space = fs::space(m_dir, ec);
    if (!ec && space.available < kKeepFree) return makeError("disk nearly full: render not stored");
    auto bytes = framecodec::encode(frame);
    if (!bytes) return bytes.error();
    const fs::path path = pathOf(sig);
    fs::create_directories(path.parent_path(), ec);
    // A unique temp name per writer: two workers storing the same frame never share a file.
    const fs::path part = path.string() + "." + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + ".part";
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(bytes.value().data()), std::streamsize(bytes.value().size()));
        if (!f) {
            f.close();
            fs::remove(part, ec);
            return makeError("cannot write " + part.string());
        }
    }
    fs::rename(part, path, ec);
    if (ec) {
        fs::remove(part, ec);
        return makeError("cannot store render: " + ec.message());
    }
    std::lock_guard lk(m_mutex);
    auto it = m_entries.find(sig);
    if (it != m_entries.end()) m_bytes -= it->second.bytes;
    m_entries[sig] = Entry{uint64_t(bytes.value().size()), ++m_clock};
    m_bytes += bytes.value().size();
    ++m_writes;
    trimLocked();
    return {};
}

void RenderCache::removeLocked(uint64_t sig) {
    auto it = m_entries.find(sig);
    if (it == m_entries.end()) return;
    m_bytes -= it->second.bytes;
    m_entries.erase(it);
    std::error_code ec;
    fs::remove(pathOf(sig), ec);
}

void RenderCache::trimLocked() {
    if (m_bytes <= m_limit) return;
    // Oldest first, down to 90% of the limit so the next renders do not trim again at once.
    std::vector<std::pair<uint64_t, uint64_t>> byUse;
    byUse.reserve(m_entries.size());
    for (const auto& [sig, e] : m_entries) byUse.push_back({e.lastUse, sig});
    std::sort(byUse.begin(), byUse.end());
    const uint64_t target = m_limit / 10 * 9;
    for (const auto& [use, sig] : byUse) {
        if (m_bytes <= target) break;
        removeLocked(sig);
    }
}

void RenderCache::clear() {
    std::lock_guard lk(m_mutex);
    std::vector<uint64_t> all;
    for (const auto& [sig, e] : m_entries) all.push_back(sig);
    for (uint64_t s : all) removeLocked(s);
}

size_t RenderCache::erase(const std::vector<uint64_t>& sigs) {
    std::lock_guard lk(m_mutex);
    size_t n = 0;
    for (uint64_t s : sigs)
        if (m_entries.count(s)) { removeLocked(s); ++n; }
    return n;
}

RenderCache::Stats RenderCache::stats() const {
    std::lock_guard lk(m_mutex);
    Stats s;
    s.frames = m_entries.size();
    s.bytes = m_bytes;
    s.limit = m_limit;
    s.hits = m_hits;
    s.misses = m_misses;
    s.writes = m_writes;
    return s;
}

const char* renderStateName(RenderState s) {
    switch (s) {
    case RenderState::None: return "none";
    case RenderState::Yellow: return "yellow";
    case RenderState::Red: return "red";
    case RenderState::Green: return "green";
    }
    return "none";
}

Result<PreviewResult> renderPreviews(Project& project, const Sequence& seq, Time from, Time to, const PreviewOptions& opts) {
    if (!project.renderCache) return makeError("no render cache set for the project");
    if (!framecodec::available()) return makeError("render cache needs FFmpeg (ProRes)");
    RenderCache& cache = *project.renderCache;
    const int64_t f0 = std::max<int64_t>(0, seq.frameRate.frameAt(from));
    const int64_t f1 = seq.frameRate.frameAt(to);
    if (f1 <= f0) return PreviewResult{};

    // Which frames to render, decided once at the start (the bar a user sees when pressing Render).
    std::vector<int64_t> todo;
    PreviewResult result;
    {
        Renderer probe(project);
        std::shared_lock pl(project.lock);
        for (int64_t f = f0; f < f1; ++f) {
            const RenderState st = probe.frameState(seq, f);
            const bool want = st == RenderState::Red || (st == RenderState::Yellow && opts.includeYellow) ||
                              (st == RenderState::None && opts.everything);
            if (want && probe.frameSignature(seq, f) != 0) todo.push_back(f);
            else ++result.skipped;
        }
    }
    if (todo.empty()) {
        if (opts.onProgress) opts.onProgress(1.0);
        return result;
    }

    // Two stages, like export: render workers (GPU) hand frames to encoder threads (ProRes on every CPU core),
    // so the GPU never waits for an encode. At most a few rendered frames wait in between (memory bound).
    const auto& prof = perf::currentProfile();
    int workers = opts.workers > 0 ? opts.workers : prof.renderWorkers;
    workers = int(std::clamp<int64_t>(workers, 1, std::min<int64_t>(8, int64_t(todo.size()))));
    const int encoders = int(std::clamp<unsigned>(perf::currentMachine().physicalCores, 1u, 16u));
    struct Pending { uint64_t sig; ConstImagePtr image; };
    std::mutex qm;
    std::condition_variable qcv;
    std::deque<Pending> queue;
    const size_t maxQueued = memory::picturesThatFit(uint64_t(seq.width) * uint64_t(seq.height) * 4 * sizeof(float), size_t(encoders) + 2, 2);
    int renderersLeft = workers;
    std::atomic<size_t> next{0}, done{0};
    std::atomic<int64_t> rendered{0}, failed{0};
    std::mutex progressMutex;
    std::string firstError;
    auto noteError = [&](const std::string& e) {
        ++failed;
        std::lock_guard lk(progressMutex);
        if (firstError.empty()) firstError = e;
    };
    auto step = [&] {
        const size_t d = ++done;
        if (opts.onProgress) {
            std::lock_guard lk(progressMutex);
            opts.onProgress(double(d) / double(todo.size()));
        }
    };
    auto renderWork = [&] {
        Renderer r(project);
        r.setUseProxies(false);   // previews are full quality, from the original media
        r.setUseDiskCache(false); // these frames are not stored yet
        for (;;) {
            if (opts.cancel && opts.cancel->load()) break;
            const size_t i = next++;
            if (i >= todo.size()) break;
            const int64_t f = todo[i];
            uint64_t sig = 0;
            Result<ConstImagePtr> img = makeError("not rendered");
            {
                std::shared_lock pl(project.lock);
                sig = r.frameSignature(seq, f);
                if (sig && !cache.contains(sig)) img = r.renderFrame(seq, seq.frameRate.timeOfFrame(f), {1.0f, RenderBackend::Auto});
            }
            if (!sig || cache.contains(sig)) {  // edited meanwhile, or another sequence stored the same frame
                step();
                continue;
            }
            if (!img) {
                noteError(img.error().message);
                step();
                continue;
            }
            std::unique_lock lk(qm);
            qcv.wait(lk, [&] { return queue.size() < maxQueued || (opts.cancel && opts.cancel->load()); });
            queue.push_back({sig, img.value()});
            qcv.notify_all();
        }
        std::lock_guard lk(qm);
        --renderersLeft;
        qcv.notify_all();
    };
    auto encodeWork = [&] {
        for (;;) {
            Pending p;
            {
                std::unique_lock lk(qm);
                qcv.wait(lk, [&] { return !queue.empty() || renderersLeft == 0; });
                if (queue.empty()) return;
                p = std::move(queue.front());
                queue.pop_front();
                qcv.notify_all();
            }
            if (!(opts.cancel && opts.cancel->load())) {
                if (auto s = cache.store(p.sig, *p.image); !s) noteError(s.error().message);
                else ++rendered;
            }
            step();
        }
    };
    std::vector<std::thread> pool;
    for (int i = 0; i < encoders; ++i) pool.emplace_back(encodeWork);
    for (int i = 1; i < workers; ++i) pool.emplace_back(renderWork);
    renderWork();
    for (auto& t : pool) t.join();
    result.rendered = rendered;
    result.failed = failed;
    result.skipped += int64_t(todo.size()) - rendered - failed;
    if (!firstError.empty()) QD_WARN("render previews: {} frame(s) not stored: {}", int64_t(failed), firstError);
    if (opts.cancel && opts.cancel->load()) return makeError("render cancelled");
    return result;
}

} // namespace qd

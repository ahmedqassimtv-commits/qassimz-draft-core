#include "qd/render/AudioPreview.h"
#include "qd/render/Renderer.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <new>
#include <thread>

#include "qd/audio/Remix.h"
#include "qd/media/ExportFormats.h"
#include "qd/audio/TimeRemap.h"
#include "qd/image/BitmapFont.h"
#include "qd/image/FrameInterp.h"
#include "qd/core/Log.h"
#include "qd/core/MemoryBudget.h"
#include "qd/perf/Profile.h"
#include "qd/perf/Stages.h"

namespace qd {

// ---------------------------------------------------------------- FrameCache
namespace {
// Lock order: the list of caches, then one cache. Both are held for as long as it takes to unlink a frame.
struct Caches {
    std::mutex mutex;
    std::vector<FrameCache*> all;
};
Caches& caches() {
    static Caches* c = new Caches;  // never destroyed: a renderer may outlive static destruction
    return *c;
}
std::atomic<size_t> g_cachedBytes{0};
std::atomic<uint64_t> g_cacheClock{0};
} // namespace

FrameCache::FrameCache() {
    std::lock_guard lock(caches().mutex);
    caches().all.push_back(this);
}

FrameCache::~FrameCache() {
    {
        std::lock_guard lock(caches().mutex);
        std::erase(caches().all, this);
    }
    clear();
}

size_t FrameCache::bytesInAll() { return g_cachedBytes.load(std::memory_order_relaxed); }

ConstImagePtr FrameCache::get(uint64_t key) {
    std::lock_guard lock(m_mutex);
    const auto it = m_map.find(key);
    if (it == m_map.end()) return nullptr;
    it->second->used = ++g_cacheClock;
    m_lru.splice(m_lru.begin(), m_lru, it->second);
    return it->second->image;
}

void FrameCache::put(uint64_t key, ConstImagePtr img) {
    if (!img) return;
    {
        std::lock_guard lock(m_mutex);
        if (const auto it = m_map.find(key); it != m_map.end()) drop(it->second);
        const size_t bytes = img->memoryBytes();
        m_lru.push_front({key, std::move(img), bytes, ++g_cacheClock});
        m_map[key] = m_lru.begin();
        g_cachedBytes += bytes;
        // Pictures left on the graphics card take the room the next ones need there: the last few are kept, not all that
        // memory would hold.
        std::size_t onCard = 0;
        for (auto it = m_lru.begin(); it != m_lru.end();) {
            const auto here = it++;
            if (here->image->onCard() && ++onCard > kKeptOnCard) drop(here);
        }
    }
    makeRoom();
}

void FrameCache::makeRoom() {
    if (bytesInAll() <= memory::pictureLimit(bytesInAll())) return;
    std::lock_guard lock(caches().mutex);
    const uint64_t limit = memory::pictureLimit(bytesInAll());
    while (bytesInAll() > limit) {
        FrameCache* from = nullptr;
        uint64_t longest = UINT64_MAX;
        for (FrameCache* c : caches().all)
            if (const uint64_t used = c->oldest(); used < longest) longest = used, from = c;
        if (!from) return;
        from->dropOldest();
    }
}

uint64_t FrameCache::oldest() {
    std::lock_guard lock(m_mutex);
    return m_lru.empty() ? UINT64_MAX : m_lru.back().used;
}

void FrameCache::dropOldest() {
    std::lock_guard lock(m_mutex);
    if (!m_lru.empty()) drop(std::prev(m_lru.end()));
}

void FrameCache::drop(std::list<Entry>::iterator it) {
    g_cachedBytes -= it->bytes;
    m_map.erase(it->key);
    m_lru.erase(it);
}

void FrameCache::clear() {
    std::lock_guard lock(m_mutex);
    while (!m_lru.empty()) drop(m_lru.begin());
}

// ---------------------------------------------------------------- Renderer
namespace {

// How far a clip effect may still grow the clip's picture past each edge: in all, up to the clip's longer side
// (three times its size), less what earlier effects in the chain already added.
int growAllowance(int baseW, int baseH, int curW, int curH) {
    const int used = std::max(std::max(0, curW - baseW) / 2, std::max(0, curH - baseH) / 2);
    return std::max(0, std::max(baseW, baseH) - used);
}
// Nested sequences render through the same Renderer, recursively. Per-thread state: depth guards
// against a sequence nested inside itself (the Editor refuses that, a hand-edited file might not),
// and the backend of the outermost frame is kept so a CPU-only render stays CPU all the way down.
constexpr int kMaxNestDepth = 16;
thread_local int t_nestDepth = 0;
thread_local bool t_muteEffects = false;  // this frame, and the sequences inside it, without effects
struct MuteScope {
    bool before = t_muteEffects;
    explicit MuteScope(bool on) { t_muteEffects = before || on; }
    ~MuteScope() { t_muteEffects = before; }
};
thread_local RenderBackend t_backend = RenderBackend::Auto;
struct NestScope {
    NestScope() { ++t_nestDepth; }
    ~NestScope() { --t_nestDepth; }
};

constexpr int kMaxMatteDepth = 4;
thread_local int t_matteDepth = 0;
struct MatteScope {
    MatteScope() { ++t_matteDepth; }
    ~MatteScope() { --t_matteDepth; }
};

// The effects a clip is seen with: those of its file first (Sequence::sources), then its own.
struct Chain {
    std::vector<NodePtr> all;
    std::size_t ofFile = 0;  // so many at the front belong to the file: their time is the file's
};
Chain chainOf(const Sequence& seq, const Clip& clip) {
    Chain out;
    if (const Clip* held = seq.sourceOf(clip)) out.all = held->effects, out.ofFile = held->effects.size();
    out.all.insert(out.all.end(), clip.effects.begin(), clip.effects.end());
    return out;
}

// If the clip has an enabled Posterize Time effect, snap timeline time `t` onto the requested frame-rate grid
// using exact Rational arithmetic so the clip holds each frame cleanly with no floating-point drift.
Time posterizedTimelineTime(const Sequence& seq, const Clip& clip, Time t) {
    Time lt = clip.localTime(t);
    bool changed = false;
    for (const auto& fx : clip.effects) {
        if (t_muteEffects || !fx || !fx->enabled() || fx->typeName() != "fx.time.posterize_time") continue;
        const float fps = std::clamp(fx->getFloat("frame_rate", lt), 0.1f, 120.0f);
        const int64_t fpsMilli = std::max<int64_t>(100, std::llround(static_cast<double>(fps) * 1000.0));
        const Rational stepDur(1000, fpsMilli);
        const Rational idxR = lt / stepDur;
        const int64_t idx = idxR.num >= 0 ? (idxR.num / idxR.den) : ((idxR.num - idxR.den + 1) / idxR.den);
        lt = stepDur * Rational(idx);
        changed = true;
    }
    if (!changed) return t;
    const Time maxT = std::max(clip.start, clip.end() - seq.frameRate.frameDuration());
    return std::clamp(clip.start + lt, clip.start, maxT);
}

uint64_t hashKey(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    uint64_t h = 1469598103934665603ull;
    for (uint64_t v : {a, b, c, d}) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); }
    return h;
}
} // namespace

uint64_t Renderer::sourcesRevision(const Sequence& seq) const {
    if (!seq.sources || seq.sources->clips.empty()) return 0;
    uint64_t h = 1;  // a file's effects may be changed from any sequence
    for (const SequencePtr& s : m_project.sequences) h += s->revision;
    return h;
}

uint64_t Renderer::deepRevision(const Sequence& seq, int depth) const {
    uint64_t h = seq.revision;
    if (const uint64_t files = sourcesRevision(seq)) h = hashKey(h, files, 0x66696c65, 0);
    if (depth > kMaxNestDepth) return h;
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (const auto& tr : *list)
            for (const auto& c : tr->clips)
                if (c->kind == Clip::Kind::Nested)
                    if (SequencePtr ns = m_project.findSequence(c->nestedSequence))
                        h = hashKey(h, ns->id, deepRevision(*ns, depth + 1), 0);
    return h;
}

bool Renderer::showsLink(const Sequence& seq, Time t, int depth) const {
    if (depth > kMaxNestDepth) return false;
    for (const auto& tr : seq.videoTracks) {
        ClipPtr c = tr->clipAt(t);
        if (!c) continue;
        if (c->kind == Clip::Kind::Linked) return true;
        if (c->kind == Clip::Kind::Nested)
            if (SequencePtr ns = m_project.findSequence(c->nestedSequence))
                if (showsLink(*ns, c->sourceFrameTime(t, seq.frameRate.frameDuration()), depth + 1)) return true;
    }
    return false;
}

Result<ConstImagePtr> Renderer::interpolatedSource(const Clip& clip, Time ts, const FrameRate& srcRate,
                                                   const std::string& cacheKey,
                                                   const std::function<Result<ConstImagePtr>(Time)>& fetch) {
    if (clip.frameInterpolation == FrameInterpolation::Sampling || srcRate.fps <= Rational(0)) return fetch(ts);
    const int64_t idx = srcRate.frameAt(ts);
    const Time t0 = srcRate.timeOfFrame(idx);
    const double alpha = ((ts - t0) / srcRate.frameDuration()).toDouble();
    if (alpha < 1e-3) return fetch(t0);
    // The two neighbours, through a small cache so slow motion walks forward through the source.
    auto cached = [&](int64_t i) -> Result<ConstImagePtr> {
        {
            std::lock_guard lock(m_interpMutex);
            for (const auto& e : m_interpCache)
                if (e.key == cacheKey && e.index == i) return e.image;
        }
        auto r = fetch(srcRate.timeOfFrame(i));
        if (!r || !r.value()) return r;
        std::lock_guard lock(m_interpMutex);
        m_interpCache.push_back({cacheKey, i, r.value()});
        if (m_interpCache.size() > 8) m_interpCache.erase(m_interpCache.begin());
        return r;
    };
    auto a = cached(idx);
    if (!a || !a.value()) return a;
    auto b = cached(idx + 1);
    if (!b || !b.value() || b.value()->width() != a.value()->width() || b.value()->height() != a.value()->height()) return a;
    const float t = static_cast<float>(alpha);
    if (clip.frameInterpolation == FrameInterpolation::Blending)
        return ConstImagePtr(std::make_shared<Image>(interp::blend(*a.value(), *b.value(), t)));
    // Optical flow: the two flows of this source pair are computed once and reused for every in-between.
    std::shared_ptr<const interp::FlowPair> flow;
    {
        std::lock_guard lock(m_interpMutex);
        for (const auto& e : m_flowCache)
            if (e.key == cacheKey && e.index == idx) flow = e.flow;
    }
    if (!flow) {
        flow = std::make_shared<interp::FlowPair>(interp::computeFlowPair(*a.value(), *b.value()));
        std::lock_guard lock(m_interpMutex);
        m_flowCache.push_back({cacheKey, idx, flow});
        if (m_flowCache.size() > 4) m_flowCache.erase(m_flowCache.begin());
    }
    if (m_interpOnGpu) {
        if (auto dev = gpuDevice()) return ConstImagePtr(std::make_shared<Image>(interp::warpInBetweenGpu(*dev, *a.value(), *b.value(), *flow, t)));
    }
    return ConstImagePtr(std::make_shared<Image>(interp::warpInBetween(*a.value(), *b.value(), *flow, t)));
}

namespace {
// The frame a media clip shows when its file is not on this computer. Drawn by the renderer itself, so the preview,
// the reference monitor and the export all show the same thing, and a project with one missing file still renders
// and still exports. The words and the clip's own name are there so nobody has to guess which file is missing.
ConstImagePtr offlineFrame(int w, int h, const std::string& name) {
    const int width = std::max(1, w), height = std::max(1, h);
    auto img = std::make_shared<Image>(width, height, Color(0.09f, 0.09f, 0.11f, 1.0f));
    const Color text(0.86f, 0.55f, 0.29f, 1.0f);  // the amber the program uses for something the user must look at
    const int scale = std::max(1, std::min(width, height) / 160);
    const int titleY = height / 2 - 10 * scale;
    font::drawText(*img, std::max(4, width / 2 - int(13 * 6.5 * scale)), titleY, "Media Offline", scale, text);
    if (!name.empty())
        font::drawText(*img, std::max(4, width / 2 - int(name.size() * 3.5 * scale)), titleY + 22 * scale, name,
                       std::max(1, scale - 1), Color(0.78f, 0.78f, 0.82f, 1.0f));
    return img;
}
}  // namespace

Result<ConstImagePtr> Renderer::clipSource(const Sequence& seq, const Clip& clip, Time t, float quality, int* authorW,
                                           int* authorH, bool forDisplay) {
    const int w = std::max(1, static_cast<int>(seq.width * quality));
    const int h = std::max(1, static_cast<int>(seq.height * quality));
    auto setAuthor = [&](int aw, int ah) {
        if (authorW) *authorW = aw;
        if (authorH) *authorH = ah;
    };
    if (clip.kind == Clip::Kind::Adjustment) return ConstImagePtr{};  // no picture: the compositor applies its effects
    if (clip.kind == Clip::Kind::Generator) {
        if (!clip.generator) return ConstImagePtr{};
        RenderContext ctx;
        ctx.time = clip.frameHold ? clip.frameHoldLocal : clip.localTime(t);  // a held generator stays on its frame
        ctx.clipLength = clip.duration;
        ctx.rate = seq.frameRate;
        ctx.width = seq.width;  // generators author in sequence pixel space
        ctx.height = seq.height;
        ctx.quality = quality;  // and render directly at preview size (every node scales its pixel params)
        setAuthor(seq.width, seq.height);
        ConstImagePtr img = clip.generator->evaluate(ctx);
        if (img && (img->width() != w || img->height() != h)) img = std::make_shared<Image>(ops::resize(*img, w, h));
        return img;
    }
    if (clip.kind == Clip::Kind::Linked) {
        if (m_project.linkDepth > 4) return makeError("Draft Link nesting too deep (circular link?)");
        auto doc = m_project.linked.open(clip.linkedPath);
        if (!doc) return doc.error();
        SequencePtr ls = doc.value()->project->findSequence(clip.linkedSequence);
        if (!ls) return makeError("linked sequence missing in " + clip.linkedPath);
        setAuthor(ls->width, ls->height);
        auto* d = doc.value();
        const int depth = m_project.linkDepth + 1;
        return interpolatedSource(clip, clip.sourceFrameTime(t, seq.frameRate.frameDuration()), ls->frameRate,
                                  "link:" + clip.linkedPath + ":" + std::to_string(d->generation) + ":" + std::to_string(ls->id) + ":" +
                                      std::to_string(quality),
                                  [&](Time at) {
                                      d->project->linkDepth = depth;
                                      auto r = d->renderer->renderFrame(*ls, at, {quality});
                                      d->project->linkDepth = 0;
                                      return r;
                                  });
    }
    if (clip.kind == Clip::Kind::Nested) {
        SequencePtr ns = m_project.findSequence(clip.nestedSequence);
        if (!ns) return makeError("nested sequence missing");
        if (ns.get() == &seq || t_nestDepth >= kMaxNestDepth) return makeError("sequence nested inside itself");
        setAuthor(ns->width, ns->height);
        NestScope scope;
        RenderSettings nrs;
        nrs.quality = quality;
        nrs.backend = t_backend;
        return interpolatedSource(clip, clip.sourceFrameTime(t, seq.frameRate.frameDuration()), ns->frameRate,
                                  "nest:" + std::to_string(ns->id) + ":" + std::to_string(deepRevision(*ns)) + ":" +
                                      std::to_string(quality) + ":" + std::to_string(int(nrs.backend)),
                                  [&](Time at) { return renderFrame(*ns, at, nrs); });
    }
    auto reader = mediaReader(clip.mediaPath);
    if (!reader) {
        std::error_code ec;
        const bool missing = m_project.media.isOffline(clip.mediaPath) ||
                             (!clip.mediaPath.empty() && !std::filesystem::exists(std::filesystem::u8path(clip.mediaPath), ec));
        if (!missing) return reader.error();  // a file that is there and cannot be read is a real error, not offline
        setAuthor(seq.width, seq.height);
        return offlineFrame(w, h, clip.name);
    }
    if (!reader.value()->info().hasVideo) return ConstImagePtr{};
    const std::shared_ptr<MediaReader> rd = reader.value();
    const MediaInfo& info = rd->info();
    // Authoring space is the original media size, even when a smaller proxy is playing.
    const bool proxy = usesProxies() && !m_project.media.proxyFor(clip.mediaPath).empty();
    int aw = info.width, ah = info.height;
    if (proxy)
        if (auto orig = m_project.media.probe(clip.mediaPath)) { aw = orig.value().width; ah = orig.value().height; }
    // Preview resolution: shrink *before* effects (and in-betweens), so they run on fewer pixels.
    auto fetch = [&](Time at) -> Result<ConstImagePtr> {
        const bool sized = forDisplay && quality < 1 && aw > 0 && ah > 0;
        auto frame = sized ? rd->videoFrameAt(at, std::max(1, int(float(aw) * quality + 0.5f)), std::max(1, int(float(ah) * quality + 0.5f))) : rd->videoFrame(at);
        if (!frame || !frame.value()) return frame;
        ConstImagePtr img = frame.value();
        if (aw <= 0 || ah <= 0) { aw = img->width(); ah = img->height(); }
        const int pw = std::max(1, static_cast<int>(aw * quality + 0.5f)), ph = std::max(1, static_cast<int>(ah * quality + 0.5f));
        if (img->width() != pw || img->height() != ph) img = std::make_shared<Image>(ops::resize(*img, pw, ph));
        return img;
    };
    const Time ts = std::max(Time{}, clip.sourceFrameTime(t, seq.frameRate.frameDuration()));
    auto img = info.isStill ? fetch(ts)
                            : interpolatedSource(clip, ts, info.frameRate,
                                                 "media:" + clip.mediaPath + info.interpretation + (proxy ? ":proxy:" : ":") + std::to_string(quality) + (forDisplay ? ":shown" : ""), fetch);
    setAuthor(aw, ah);
    return img;
}

Result<ConstImagePtr> Renderer::effectInput(const Sequence& seq, const Clip& clip, ObjectId effect, Time t, float quality, int* authorW, int* authorH) {
    int aw = seq.width, ah = seq.height;
    ConstImagePtr img;
    if (clip.kind == Clip::Kind::Adjustment) {  // what it covers: the frame without it and what lies over it
        auto below = std::make_shared<Sequence>(seq);
        below->id = generateId();  // another picture than the sequence's own in every cache
        below->grade = Sequence().grade;
        for (std::size_t i = 0; i < seq.videoTracks.size(); ++i)
            if (std::any_of(seq.videoTracks[i]->clips.begin(), seq.videoTracks[i]->clips.end(), [&](const ClipPtr& c) { return c->id == clip.id; })) below->videoTracks.resize(i);
        auto r = renderFrame(*below, t, {quality});
        if (!r) return r;
        img = r.value();
    } else {
        auto r = clipSource(seq, clip, t, quality, &aw, &ah);
        if (!r) return r;
        img = r.value();
    }
    if (!img) return ConstImagePtr{};
    if (authorW) *authorW = aw;
    if (authorH) *authorH = ah;
    RenderContext ctx;
    ctx.time = clip.localTime(t);
    ctx.rate = seq.frameRate;
    ctx.width = aw, ctx.height = ah, ctx.quality = quality;
    for (const auto& fx : clip.effects) {
        if (fx->id() == effect) return img;
        if (!plays(*fx)) continue;
        if (ImagePtr out = runMasked(*fx, ctx, img)) img = out;
    }
    return img;
}

Result<ConstImagePtr> Renderer::maskView(const Sequence& seq, const Clip& clip, ObjectId effect, ObjectId mask, Time t, float quality) {
    const auto fx = std::find_if(clip.effects.begin(), clip.effects.end(), [&](const NodePtr& e) { return e->id() == effect; });
    if (fx == clip.effects.end()) return makeError("effect not found");
    int aw = 0, ah = 0;
    auto in = effectInput(seq, clip, effect, t, quality, &aw, &ah);
    if (!in) return in;
    if (!in.value()) return makeError("this clip shows no picture here");
    std::vector<mask::Mask> masks = (*fx)->masks();
    if (mask) std::erase_if(masks, [&](const mask::Mask& m) { return m.id != mask; });
    if (mask && !masks.empty()) masks[0].blend = mask::Blend::Add, masks[0].enabled = true;
    const Image& pic = *in.value();
    const Vec2 grown{(float(pic.width()) - float(aw) * quality) / 2, (float(pic.height()) - float(ah) * quality) / 2};
    const auto k = mask::choice(masks, clip.localTime(t), quality, pic, grown);
    Image white = Image::uninitialized(pic.width(), pic.height());
    float* o = white.data();
    for (std::size_t i = 0; i < k.size(); ++i) o[i * 4] = o[i * 4 + 1] = o[i * 4 + 2] = o[i * 4 + 3] = k[i];
    const int cw = std::max(1, int(float(seq.width) * quality)), ch = std::max(1, int(float(seq.height) * quality));
    auto out = std::make_shared<Image>(cw, ch);
    if (clip.kind == Clip::Kind::Adjustment) {
        ops::composite(*out, white, Mat3{}, 1.0f, BlendMode::Normal);
        return ConstImagePtr(out);
    }
    const Time lt = clip.localTime(t);
    const float baseW = float(aw) * quality, baseH = float(ah) * quality;
    const float fit = clip.kind == Clip::Kind::Generator ? float(cw) / baseW : std::min(float(cw) / baseW, float(ch) / baseH);
    Transform2D tr;
    const Vec2 scale = clip.motion.scale.valueAt(lt);
    tr.scale = {scale.x * fit, scale.y * fit};
    tr.rotationDeg = clip.motion.rotation.valueAt(lt);
    tr.anchor = Vec2{float(pic.width()) * 0.5f, float(pic.height()) * 0.5f} + clip.motion.anchor.valueAt(lt) * quality;
    tr.position = Vec2{float(cw) * 0.5f, float(ch) * 0.5f} + clip.motion.position.valueAt(lt) * quality;
    ops::composite(*out, white, tr.matrix(), 1.0f, BlendMode::Normal);
    return ConstImagePtr(out);
}

// The Crop effect, set to what Motion takes off the clip. The sides are measured on the clip's own picture, which an effect
// may have grown: what grew outside a side that is cut goes with it, and stays at a side that is not.
static NodePtr cropOf(const Clip& clip, Time at, float width, float height, float baseW, float baseH) {
    NodePtr node = NodeRegistry::instance().create("fx.transform.crop");
    const float grownX = (width - baseW) / 2, grownY = (height - baseH) / 2;
    const auto side = [&](std::size_t i, const char* name, float grown, float base, float whole) {
        const float off = std::clamp(clip.motion.crop[i].valueAt(at), 0.0f, 100.0f);
        node->setFloat(name, off > 0 ? 100 * (grown + off / 100 * base) / whole : 0);
    };
    side(0, "left", grownX, baseW, width), side(1, "top", grownY, baseH, height);
    side(2, "right", grownX, baseW, width), side(3, "bottom", grownY, baseH, height);
    return node;
}

// An adjustment layer carries no picture of its own: its effect chain runs over the composite of the video tracks
// below it, and its output becomes that composite for the tracks above. Both renderers share this rule.
static void applyAdjustmentCpu(const Sequence& seq, const Clip& clip, ImagePtr& canvas, Time t, float quality) {
    if (clip.effects.empty()) return;
    const int w = canvas->width(), h = canvas->height();
    ConstImagePtr src = canvas;
    RenderContext ctx;
    ctx.time = clip.localTime(t);
    ctx.rate = seq.frameRate;
    ctx.width = std::max(1, static_cast<int>(seq.width * quality));
    ctx.height = std::max(1, static_cast<int>(seq.height * quality));
    ctx.quality = quality;
    ctx.clipName = clip.name;
    ctx.sequenceName = seq.name;
    ctx.sequenceTime = t;
    ctx.mediaTime = clip.localTime(t);
    for (const auto& fx : clip.effects) {
        if (t_muteEffects || !plays(*fx)) continue;
        ctx.maxGrow = growAllowance(w, h, src->width(), src->height());
        if (ImagePtr out = runMasked(*fx, ctx, src)) src = out;
    }
    if (src == canvas) return;
    // An effect that grew the image (a glow spilling past the edge) must not shift the layers above it.
    canvas = src->width() == w && src->height() == h ? std::const_pointer_cast<Image>(src)
                                                     : std::make_shared<Image>(ops::resize(*src, w, h));
}

static void applyAdjustmentGpu(gpu::Device& dev, const Sequence& seq, const Clip& clip, gpu::TexturePtr& canvas, Time t,
                               float quality) {
    if (clip.effects.empty()) return;
    const int w = canvas->width(), h = canvas->height();
    gpu::TexturePtr cur = canvas;
    RenderContext ctx;
    ctx.time = clip.localTime(t);
    ctx.rate = seq.frameRate;
    ctx.width = std::max(1, static_cast<int>(seq.width * quality));
    ctx.height = std::max(1, static_cast<int>(seq.height * quality));
    ctx.quality = quality;
    ctx.clipName = clip.name;
    ctx.sequenceName = seq.name;
    ctx.sequenceTime = t;
    ctx.mediaTime = clip.localTime(t);
    for (const auto& fx : clip.effects) {
        if (t_muteEffects || !plays(*fx)) continue;
        ctx.maxGrow = growAllowance(w, h, cur->width(), cur->height());
        gpu::TexturePtr next = runMaskedGpu(dev, *fx, ctx, *cur);
        if (!next) {  // no GPU kernel: the same CPU fallback the per-clip chain uses
            if (ImagePtr out = runMasked(*fx, ctx, std::make_shared<Image>(dev.download(*cur)))) next = dev.upload(*out);
        }
        if (next) cur = next;
    }
    if (cur == canvas) return;
    canvas = cur->width() == w && cur->height() == h ? cur : dev.upload(ops::resize(dev.download(*cur), w, h));
}

// What an effect of the clip is given a frame earlier (at the clip's first frame, a frame later): what "Linear Overlay"
// compares its own picture with. The effects before it have run on it, or a graded clip would seem to move everywhere.
ConstImagePtr Renderer::frameBefore(const Sequence& seq, const Clip& clip, const Node& effect, Time t, float quality) {
    const Time frame = seq.frameRate.frameDuration();
    const Time at = std::clamp(t > clip.start ? t - frame : t + frame, clip.start, std::max(clip.start, clip.end() - frame));
    int w = 0, h = 0;
    auto before = effectInput(seq, clip, effect.id(), at, quality, &w, &h);
    return before ? before.value() : nullptr;
}

Result<ConstImagePtr> Renderer::clipImage(const Sequence& seq, const Track& track, const Clip& clip, Time t,
                                          float quality) {
    int aw = 0, ah = 0;
    const Time sampleT = posterizedTimelineTime(seq, clip, t);
    auto srcR = clipSource(seq, clip, sampleT, quality, &aw, &ah);
    if (!srcR) return srcR;
    ConstImagePtr src = srcR.value();
    if (!src) return src;
    // The clip is fitted to the frame by its source size. An effect may return a larger image, grown evenly on every
    // side (a glow spilling past the edge): the fit stays that of the source and the centre stays the centre.
    const int baseW = src->width(), baseH = src->height();
    const int cw = std::max(1, static_cast<int>(seq.width * quality));
    const int ch = std::max(1, static_cast<int>(seq.height * quality));

    // Effects chain, evaluated in clip-local time on the source image.
    auto populateTemporalExternals = [&](const Node& fx, RenderContext& ctx) {
        if (fx.typeName() == "fx.time.echo") {
            const int nEcho = std::clamp(static_cast<int>(std::lround(fx.getFloat("num_echoes", ctx.time))), 0, 16);
            const double echoSec = static_cast<double>(fx.getFloat("echo_time", ctx.time));
            const int64_t echoMicro = std::llround(echoSec * 1000000.0);
            const Time maxT = std::max(clip.start, clip.end() - seq.frameRate.frameDuration());
            for (int k = 1; k <= nEcho; ++k) {
                const Time et = t + Rational(echoMicro * k, 1000000);
                if (et < clip.start || et > maxT) continue;
                if (auto er = clipSource(seq, clip, et, quality); er && er.value())
                    ctx.externals["echo_" + std::to_string(k)] = er.value();
            }
        } else if (fx.typeName() == "fx.distort.warp_stabilizer" && fx.getString("analysis").empty()) {
            const Time fd = seq.frameRate.frameDuration();
            const Time maxT = std::max(clip.start, clip.end() - fd);
            const Time tp = std::clamp(t - fd, clip.start, maxT);
            const Time tn = std::clamp(t + fd, clip.start, maxT);
            if (auto pr = clipSource(seq, clip, tp, quality); pr && pr.value()) ctx.externals["stab_prev"] = pr.value();
            if (auto nr = clipSource(seq, clip, tn, quality); nr && nr.value()) ctx.externals["stab_next"] = nr.value();
        } else if (fx.typeName() == "fx.linear.overlay") {
            if (auto before = frameBefore(seq, clip, fx, t, quality)) ctx.externals["previous_frame"] = before;
        }
    };
    auto clearTemporalExternals = [](RenderContext& ctx) {
        for (int k = 1; k <= 16; ++k) ctx.externals.erase("echo_" + std::to_string(k));
        ctx.externals.erase("stab_prev");
        ctx.externals.erase("stab_next");
        ctx.externals.erase("previous_frame");
    };

    const Chain chain = chainOf(seq, clip);
    if (!chain.all.empty()) {
        RenderContext ctx;
        ctx.time = clip.effectTime(sampleT);
        ctx.rate = seq.frameRate;
        ctx.width = aw;
        ctx.height = ah;
        ctx.quality = quality;
        ctx.clipName = clip.name;
        ctx.sequenceName = seq.name;
        ctx.mediaFileName = std::filesystem::path(clip.mediaPath).filename().string();
        ctx.sequenceTime = t;
        ctx.mediaTime = clip.sourceTime(sampleT);
        std::size_t place = 0;
        for (const auto& fx : chain.all) {
            ctx.time = place++ < chain.ofFile ? ctx.mediaTime : clip.effectTime(sampleT);
            if (t_muteEffects || !plays(*fx)) continue;
            ctx.maxGrow = growAllowance(baseW, baseH, src->width(), src->height());
            if (fx->typeName() == "fx.keying.track_matte_key") {
                const int matteIdx = static_cast<int>(std::lround(fx->getFloat("matte", ctx.time)));
                if (matteIdx >= 1 && static_cast<size_t>(matteIdx) <= seq.videoTracks.size() && t_matteDepth < kMaxMatteDepth) {
                    const Track& mTrack = *seq.videoTracks[static_cast<size_t>(matteIdx - 1)];
                    if (&mTrack != &track) {
                        ConstImagePtr matteImg;
                        if (ClipPtr mClip = mTrack.clipAt(t); mClip && mClip->enabled && mClip->useVideo) {
                            MatteScope guard;
                            if (auto mr = clipImage(seq, mTrack, *mClip, t, quality); mr && mr.value()) matteImg = mr.value();
                        }
                        if (!matteImg) matteImg = std::make_shared<Image>(cw, ch);
                        ctx.externals["track_matte"] = matteImg;
                    }
                }
            }
            populateTemporalExternals(*fx, ctx);
            ImagePtr out = runMasked(*fx, ctx, src);
            ctx.externals.erase("track_matte");
            clearTemporalExternals(ctx);
            if (out) src = out;
        }
    }

    // Place on a canvas with the clip's motion (fit-to-frame + user transform).
    const Time lt = clip.effectTime(t);
    if (clip.motion.cropped(lt)) {
        RenderContext ctx;
        const ConstImagePtr whole = src;
        if (ImagePtr cut = cropOf(clip, lt, float(src->width()), float(src->height()), baseW, baseH)->process(ctx, std::span(&whole, 1))) src = cut;
    }
    auto layer = std::make_shared<Image>(cw, ch);
    const float fit = clip.kind == Clip::Kind::Generator
                          ? static_cast<float>(cw) / baseW
                          : std::min(static_cast<float>(cw) / baseW, static_cast<float>(ch) / baseH);
    Transform2D tr;
    Vec2 userScale = clip.motion.scale.valueAt(lt);
    tr.scale = {userScale.x * fit, userScale.y * fit};
    tr.rotationDeg = clip.motion.rotation.valueAt(lt);
    // Anchor offset is authored in source pixels; the source is already at preview scale.
    tr.anchor = Vec2{src->width() * 0.5f, src->height() * 0.5f} + clip.motion.anchor.valueAt(lt) * quality;
    tr.position = Vec2{cw * 0.5f, ch * 0.5f} + clip.motion.position.valueAt(lt) * quality;
    ops::composite(*layer, *src, tr.matrix(), 1.0f, BlendMode::Normal);
    if (const float soft = std::clamp(clip.motion.antiFlicker.valueAt(lt), 0.0f, 1.0f); soft > 0) {  // Anti-flicker Filter: a part of the lines above and below
        Image up(cw, ch), down(cw, ch);
        ops::composite(up, *layer, Mat3::translate({0, -quality}), 1.0f, BlendMode::Normal);
        ops::composite(down, *layer, Mat3::translate({0, quality}), 1.0f, BlendMode::Normal);
        float* d = layer->data();
        const float *a = up.data(), *b = down.data();
        for (size_t i = 0, n = size_t(cw) * size_t(ch) * 4; i < n; ++i) d[i] += ((a[i] + b[i]) * 0.5f - d[i]) * (soft * 0.5f);
    }

    return ConstImagePtr(layer);
}

namespace {
// One side of a transition: a clip with a picture of its own.
const Clip* sideOf(const ClipPtr& c) { return c && c->enabled && c->useVideo && c->kind != Clip::Kind::Adjustment ? c.get() : nullptr; }
float opacityAt(const Clip& c, Time t) { return clamp01(c.motion.opacity.valueAt(c.effectTime(t))) * c.fadeAt(c.localTime(t)); }

NodePtr transitionNode(const Track::Joint& joint, const Sequence& seq, float quality, RenderContext& ctx) {
    NodePtr node = NodeRegistry::instance().create(joint.how->type);
    if (!node || node->inputCount() != 2) return nullptr;
    if (joint.how->settings.isObject()) {
        Json own = Json::object();
        own["params"] = joint.how->settings;
        node->paramsFromJson(own);
    }
    node->setFloat("progress", static_cast<float>(joint.progress));
    ctx.width = seq.width;
    ctx.height = seq.height;
    ctx.quality = quality;
    return node;
}
}  // namespace

Result<ConstImagePtr> Renderer::jointImage(const Sequence& seq, const Track& track, const Track::Joint& joint, Time t, float quality) {
    const int cw = std::max(1, static_cast<int>(seq.width * quality)), ch = std::max(1, static_cast<int>(seq.height * quality));
    const auto side = [&](const ClipPtr& c) -> ConstImagePtr {
        const Clip* clip = sideOf(c);
        auto layer = clip ? clipImage(seq, track, *clip, t, quality) : Result<ConstImagePtr>(ConstImagePtr());
        if (!layer || !layer.value()) return std::make_shared<Image>(cw, ch);
        const float o = opacityAt(*clip, t);
        if (o >= 1.0f) return layer.value();
        auto faint = std::make_shared<Image>(cw, ch);
        ops::composite(*faint, *layer.value(), Mat3::identity(), o, BlendMode::Normal);
        return faint;
    };
    ConstImagePtr in[2] = {side(joint.from), side(joint.to)};
    RenderContext ctx;
    if (const NodePtr node = transitionNode(joint, seq, quality, ctx))
        if (ImagePtr mixed = node->process(ctx, in)) return ConstImagePtr(mixed);
    return in[joint.progress < 0.5 ? 0 : 1];
}

void Renderer::releaseIdleMemory() {
    if (m_gpu && !m_gpu->lost()) m_gpu->releaseIdleMemory();
    detail::releaseFramePool();
}

gpu::DevicePtr Renderer::gpuDevice() {
    if (!m_gpuChosen) { m_gpu = gpu::defaultDevice(); m_gpuChosen = true; }
    if (m_gpu && m_gpu->lost()) m_gpu = gpu::replaceLostDevice(m_gpu);
    return m_gpu;
}

Result<gpu::TexturePtr> Renderer::clipLayerGpu(gpu::Device& dev, const Sequence& seq, const Track& track, const Clip& clip,
                                               Time t, float quality, bool forDisplay) {
    int aw = 0, ah = 0;
    const Time sampleT = posterizedTimelineTime(seq, clip, t);
    const int cw = std::max(1, static_cast<int>(seq.width * quality));
    const int ch = std::max(1, static_cast<int>(seq.height * quality));
    // A picture for a window from a source that is shown at half its size or less (4K footage in an HD sequence): it is
    // worked on at the size it is shown, a power of two smaller, as a preview at half resolution is.
    float sourceQuality = quality;
    if (forDisplay && clip.kind == Clip::Kind::Media)
        if (auto reader = mediaReader(clip.mediaPath); reader && reader.value()->info().width > 0 && reader.value()->info().height > 0) {
            const auto needsWhole = [](const NodePtr& fx) {
                const std::string type = fx->typeName();
                return type == "fx.keying.track_matte_key" || type == "fx.time.echo" || type == "fx.distort.warp_stabilizer" ||
                       type == "fx.linear.overlay";
            };
            int fullW = reader.value()->info().width, fullH = reader.value()->info().height;
            if (usesProxies() && !m_project.media.proxyFor(clip.mediaPath).empty())  // its size is the original's
                if (auto original = m_project.media.probe(clip.mediaPath)) fullW = original.value().width, fullH = original.value().height;
            const Vec2 user = clip.motion.scale.valueAt(clip.localTime(t));
            const float shown = std::min(float(seq.width) / float(std::max(1, fullW)), float(seq.height) / float(std::max(1, fullH))) * std::max(std::abs(user.x), std::abs(user.y));
            if (std::ranges::none_of(chainOf(seq, clip).all, needsWhole))
                for (float s = shown; s <= 0.5f && sourceQuality > quality * 0.13f; s *= 2) sourceQuality *= 0.5f;
        }
    gpu::TexturePtr cur;
    int baseW = 0, baseH = 0;
    if (clip.kind == Clip::Kind::Generator) {
        if (!clip.generator) return gpu::TexturePtr{};
        RenderContext ctx;
        ctx.time = clip.frameHold ? clip.frameHoldLocal : clip.localTime(sampleT);
        ctx.clipLength = clip.duration;
        ctx.rate = seq.frameRate;
        ctx.width = seq.width;
        ctx.height = seq.height;
        ctx.quality = quality;
        aw = seq.width;
        ah = seq.height;
        cur = clip.generator->evaluateGpu(dev, ctx);
        if (!cur) return gpu::TexturePtr{};
        if (cur->width() != cw || cur->height() != ch) {
            Image img = ops::resize(dev.download(*cur), cw, ch);
            cur = dev.upload(img);
        }
        baseW = cur->width();
        baseH = cur->height();
    } else {
        auto srcR = clipSource(seq, clip, sampleT, sourceQuality, &aw, &ah, forDisplay);
        if (!srcR) return srcR.error();
        if (!srcR.value()) return gpu::TexturePtr{};
        cur = dev.uploadImage(*srcR.value());  // 8-bit sources go up as 8-bit
        baseW = srcR.value()->width();
        baseH = srcR.value()->height();  // fit by the source (see clipImage)
    }

    const Chain chain = chainOf(seq, clip);
    if (!chain.all.empty()) {
        RenderContext ctx;
        ctx.time = clip.effectTime(sampleT);
        ctx.rate = seq.frameRate;
        ctx.width = aw;
        ctx.height = ah;
        ctx.quality = sourceQuality;
        ctx.clipName = clip.name;
        ctx.sequenceName = seq.name;
        ctx.mediaFileName = std::filesystem::path(clip.mediaPath).filename().string();
        ctx.sequenceTime = t;
        ctx.mediaTime = clip.sourceTime(sampleT);
        std::size_t place = 0;
        for (const auto& fx : chain.all) {
            ctx.time = place++ < chain.ofFile ? ctx.mediaTime : clip.effectTime(sampleT);
            if (t_muteEffects || !plays(*fx)) continue;
            ctx.maxGrow = growAllowance(baseW, baseH, cur->width(), cur->height());
            gpu::TexturePtr matteTex;
            if (fx->typeName() == "fx.keying.track_matte_key") {
                const int matteIdx = static_cast<int>(std::lround(fx->getFloat("matte", ctx.time)));
                if (matteIdx >= 1 && static_cast<size_t>(matteIdx) <= seq.videoTracks.size() && t_matteDepth < kMaxMatteDepth) {
                    const Track& mTrack = *seq.videoTracks[static_cast<size_t>(matteIdx - 1)];
                    if (&mTrack != &track) {
                        if (ClipPtr mClip = mTrack.clipAt(t); mClip && mClip->enabled && mClip->useVideo) {
                            MatteScope guard;
                            if (auto mr = clipLayerGpu(dev, seq, mTrack, *mClip, t, quality); mr && mr.value())
                                matteTex = mr.value();
                        }
                        if (!matteTex) {
                            matteTex = dev.create(cw, ch);
                            dev.fill(*matteTex, {0, 0, 0, 0});
                        }
                    }
                }
            } else if (fx->typeName() == "fx.time.echo") {
                const int nEcho = std::clamp(static_cast<int>(std::lround(fx->getFloat("num_echoes", ctx.time))), 0, 16);
                const int64_t echoMicro = std::llround(static_cast<double>(fx->getFloat("echo_time", ctx.time)) * 1000000.0);
                const Time maxT = std::max(clip.start, clip.end() - seq.frameRate.frameDuration());
                for (int k = 1; k <= nEcho; ++k) {
                    const Time et = t + Rational(echoMicro * k, 1000000);
                    if (et < clip.start || et > maxT) continue;
                    if (auto er = clipSource(seq, clip, et, quality); er && er.value())
                        ctx.externals["echo_" + std::to_string(k)] = er.value();
                }
            } else if (fx->typeName() == "fx.distort.warp_stabilizer" && fx->getString("analysis").empty()) {
                const Time fd = seq.frameRate.frameDuration();
                const Time maxT = std::max(clip.start, clip.end() - fd);
                const Time tp = std::clamp(t - fd, clip.start, maxT);
                const Time tn = std::clamp(t + fd, clip.start, maxT);
                if (auto pr = clipSource(seq, clip, tp, quality); pr && pr.value()) ctx.externals["stab_prev"] = pr.value();
                if (auto nr = clipSource(seq, clip, tn, quality); nr && nr.value()) ctx.externals["stab_next"] = nr.value();
            } else if (fx->typeName() == "fx.linear.overlay") {
                if (auto before = frameBefore(seq, clip, *fx, t, quality)) ctx.externals["previous_frame"] = before;
            }
            gpu::TexturePtr next = runMaskedGpu(dev, *fx, ctx, *cur, matteTex.get());
            if (!next) { // CPU fallback for effects without a GPU kernel (identical result, slower)
                ConstImagePtr img = std::make_shared<Image>(dev.download(*cur));
                if (matteTex) ctx.externals["track_matte"] = std::make_shared<Image>(dev.download(*matteTex));
                if (ImagePtr out = runMasked(*fx, ctx, img)) next = dev.upload(*out);
                ctx.externals.erase("track_matte");
            }
            for (int k = 1; k <= 16; ++k) ctx.externals.erase("echo_" + std::to_string(k));
            ctx.externals.erase("stab_prev");
            ctx.externals.erase("stab_next");
            ctx.externals.erase("previous_frame");
            if (next) cur = next;
        }
    }

    const Time lt = clip.effectTime(t);
    if (clip.motion.cropped(lt)) {
        RenderContext ctx;
        gpu::Texture* const whole = cur.get();
        if (auto cut = cropOf(clip, lt, float(cur->width()), float(cur->height()), baseW, baseH)->processGpu(dev, ctx, std::span(&whole, 1))) cur = cut;
    }
    auto layer = dev.create(cw, ch);
    const float fit = clip.kind == Clip::Kind::Generator
                          ? static_cast<float>(cw) / baseW
                          : std::min(static_cast<float>(cw) / baseW, static_cast<float>(ch) / baseH);
    Transform2D tr;
    Vec2 userScale = clip.motion.scale.valueAt(lt);
    tr.scale = {userScale.x * fit, userScale.y * fit};
    tr.rotationDeg = clip.motion.rotation.valueAt(lt);
    tr.anchor = Vec2{cur->width() * 0.5f, cur->height() * 0.5f} + clip.motion.anchor.valueAt(lt) * sourceQuality;
    tr.position = Vec2{cw * 0.5f, ch * 0.5f} + clip.motion.position.valueAt(lt) * quality;
    dev.composite(*layer, *cur, tr.matrix(), 1.0f, BlendMode::Normal);
    if (const float soft = std::clamp(clip.motion.antiFlicker.valueAt(lt), 0.0f, 1.0f); soft > 0) {
        const auto up = dev.create(cw, ch), down = dev.create(cw, ch);
        dev.composite(*up, *layer, Mat3::translate({0, -quality}), 1.0f, BlendMode::Normal);
        dev.composite(*down, *layer, Mat3::translate({0, quality}), 1.0f, BlendMode::Normal);
        layer = dev.mix(*layer, *dev.mix(*up, *down, 0.5f), soft * 0.5f);
    }
    return layer;
}

Result<gpu::TexturePtr> Renderer::jointGpu(gpu::Device& dev, const Sequence& seq, const Track& track, const Track::Joint& joint, Time t, float quality,
                                           bool forDisplay) {
    const int cw = std::max(1, static_cast<int>(seq.width * quality)), ch = std::max(1, static_cast<int>(seq.height * quality));
    const auto side = [&](const ClipPtr& c) -> gpu::TexturePtr {
        const Clip* clip = sideOf(c);
        auto layer = clip ? clipLayerGpu(dev, seq, track, *clip, t, quality, forDisplay) : Result<gpu::TexturePtr>(gpu::TexturePtr());
        const float o = clip ? opacityAt(*clip, t) : 1.0f;
        if (layer && layer.value() && o >= 1.0f) return layer.value();
        auto empty = dev.create(cw, ch);
        dev.fill(*empty, {0, 0, 0, 0});
        if (layer && layer.value()) dev.composite(*empty, *layer.value(), Mat3::identity(), o, BlendMode::Normal);
        return empty;
    };
    const gpu::TexturePtr from = side(joint.from), to = side(joint.to);
    RenderContext ctx;
    if (const NodePtr node = transitionNode(joint, seq, quality, ctx)) {
        if (node->supportsGpu()) {
            gpu::Texture* in[2] = {from.get(), to.get()};
            if (auto mixed = node->processGpu(dev, ctx, in)) return mixed;
        }
        ConstImagePtr in[2] = {std::make_shared<Image>(dev.download(*from)), std::make_shared<Image>(dev.download(*to))};
        if (ImagePtr out = node->process(ctx, in)) return dev.upload(*out);
    }
    return joint.progress < 0.5 ? from : to;
}

// What Transparency Grid shows through: forty squares down the frame.
static Image chequered(int w, int h) {
    Image floor(w, h);
    const int cell = std::max(2, h / 40);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = (x / cell + y / cell) % 2 ? 0.133f : 0.216f;
            floor.setPixel(x, y, Color(v, v, v, 1));
        }
    return floor;
}

Result<ConstImagePtr> Renderer::renderFrameGpu(gpu::Device& dev, const Sequence& seq, Time ft, const RenderSettings& rs) {
    const int w = std::max(1, static_cast<int>(seq.width * rs.quality));
    const int h = std::max(1, static_cast<int>(seq.height * rs.quality));
    auto canvas = dev.create(w, h);
    const bool grid = rs.transparencyGrid && t_nestDepth == 0;
    const Color bg = grid || (rs.keepAlpha && t_nestDepth == 0) ? Color(0, 0, 0, 0) : seq.background;
    dev.fill(*canvas, {bg.r * bg.a, bg.g * bg.a, bg.b * bg.a, bg.a});
    for (const auto& track : seq.videoTracks) {
        if (track->muted) continue;
        ClipPtr clip = track->clipAt(ft);
        if (const auto joint = track->transitionAt(ft); joint && (sideOf(joint->from) || sideOf(joint->to))) {
            if (auto both = jointGpu(dev, seq, *track, *joint, ft, rs.quality, rs.forDisplay && t_nestDepth == 0); both && both.value())
                dev.composite(*canvas, *both.value(), Mat3::identity(), 1.0f, clip->motion.blend);
            continue;
        }
        if (!clip || !clip->enabled || !clip->useVideo) continue;
        if (clip->kind == Clip::Kind::Adjustment) {  // no layer of its own: it re-renders what is already below
            applyAdjustmentGpu(dev, seq, *clip, canvas, ft, rs.quality);
            continue;
        }
        auto layer = clipLayerGpu(dev, seq, *track, *clip, ft, rs.quality, rs.forDisplay && t_nestDepth == 0);
        if (!layer) {
            QD_WARN("clip '{}' failed to render on GPU: {}", clip->name, layer.error().message);
            continue;
        }
        if (!layer.value()) continue;
        const Time lt = clip->effectTime(ft);
        dev.composite(*canvas, *layer.value(), Mat3::identity(), clamp01(clip->motion.opacity.valueAt(lt)) * clip->fadeAt(clip->localTime(ft)), clip->motion.blend);
    }
    applyAdjustmentGpu(dev, seq, seq.gradeClip(), canvas, ft, rs.quality);
    if (grid) {
        auto floor = dev.upload(chequered(canvas->width(), canvas->height()));
        dev.composite(*floor, *canvas, Mat3::identity(), 1.0f, BlendMode::Normal);
        canvas = floor;
    }
    if (rs.forDisplay && rs.onCard && t_nestDepth == 0) return ConstImagePtr(std::make_shared<Image>(dev.forWindow(*canvas)));
    if ((rs.forDisplay || rs.eightBit) && t_nestDepth == 0) return ConstImagePtr(std::make_shared<Image>(dev.downloadSrgb8(*canvas)));
    // Back as half floats: half the traffic, unpacked straight from transfer memory (rounding ~5e-4 relative,
    // far below what a 10-bit export or the display keeps).
    return ConstImagePtr(std::make_shared<Image>(dev.downloadHalf(*canvas)));
}

Result<ConstImagePtr> Renderer::renderFrame(const Sequence& seq, Time t, const RenderSettings& rs) {
    try {
        return renderFrameNow(seq, t, rs);
    } catch (const std::bad_alloc&) {
        m_cache.clear();
        return makeError("not enough memory for this frame");
    } catch (const std::exception& e) {
        return makeError(e.what());
    }
}

Result<ConstImagePtr> Renderer::renderFrameNow(const Sequence& seq, Time t, const RenderSettings& rs) {
    const MuteScope muted(rs.muteEffects);
    m_interpOnGpu = rs.backend != RenderBackend::Cpu && gpuDevice() != nullptr;
    const int64_t frame = seq.frameRate.frameAt(t);
    const uint64_t key = hashKey(seq.id, deepRevision(seq), static_cast<uint64_t>(frame),
                                 static_cast<uint64_t>(rs.quality * 1000) + (rs.backend == RenderBackend::Cpu ? 1u << 20 : 0u) +
                                     (usesProxies() ? 1u << 21 : 0u) + (rs.forDisplay ? 1u << 22 : 0u) + (t_muteEffects ? 1u << 23 : 0u) + (rs.eightBit ? 1u << 25 : 0u) + (rs.transparencyGrid && t_nestDepth == 0 ? 1u << 24 : 0u) + (rs.keepAlpha && t_nestDepth == 0 ? 1u << 26 : 0u));  // proxy frames never stand in for originals
    // Frames that show a Draft Link depend on another document: never serve them from cache.
    const bool hasLink = showsLink(seq, seq.frameRate.timeOfFrame(frame));
    if (!hasLink)
        if (auto cached = m_cache.get(key)) return cached;
    // Disk render cache (green frames), for the outermost sequence only.
    uint64_t diskSig = 0;
    if (t_nestDepth == 0 && !hasLink && !t_muteEffects && !rs.transparencyGrid && !rs.keepAlpha && m_project.renderCache) {
        diskSig = frameSignature(seq, frame);
        if (m_useDiskCache && diskSig && m_project.renderCache->contains(diskSig)) {
            if (auto stored = m_project.renderCache->load(diskSig)) {
                const int w = std::max(1, static_cast<int>(seq.width * rs.quality));
                const int h = std::max(1, static_cast<int>(seq.height * rs.quality));
                Image& img = stored.value();
                auto out = std::make_shared<Image>(img.width() == w && img.height() == h ? std::move(img) : ops::resize(img, w, h));
                m_lastBackend = "render cache";
                m_cache.put(key, out);
                return ConstImagePtr(out);
            }
        }
    }
    const auto renderStart = std::chrono::steady_clock::now();
    auto remember = [&] {  // how long a full-size frame really takes here (render bar: red or yellow)
        if (!diskSig || rs.quality < 1.0f) return;
        const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - renderStart).count();
        std::lock_guard lk(m_sigMutex);
        if (m_renderMs.size() > 50000) m_renderMs.clear();
        m_renderMs[diskSig] = ms;
    };
    struct BackendScope {
        RenderBackend saved = t_backend;
        explicit BackendScope(RenderBackend b) { if (t_nestDepth == 0) t_backend = b; }
        ~BackendScope() { t_backend = saved; }
    } backendScope(rs.backend);

    if (rs.backend != RenderBackend::Cpu) {
        if (auto dev = gpuDevice()) {
            // A card that is out of memory, or that the system has just reset, gives this frame up to the processor.
            Result<ConstImagePtr> r = makeError("not rendered");
            try {
                r = renderFrameGpu(*dev, seq, seq.frameRate.timeOfFrame(frame), rs);
            } catch (const std::bad_alloc&) {
                r = makeError("the graphics card is out of memory");
            } catch (const gpu::DeviceError& e) {
                r = makeError(e.what());
            }
            if (r) {
                m_lastBackend = "GPU: " + dev->info().name;
                m_cache.put(key, r.value());
                remember();
                return r;
            }
            QD_WARN("GPU render failed ({}), falling back to CPU", r.error().message);
            m_interpOnGpu = false;
        } else if (rs.backend == RenderBackend::Gpu) {
            return makeError("no GPU device available");
        }
    }
    m_lastBackend = "CPU";

    const int w = std::max(1, static_cast<int>(seq.width * rs.quality));
    const int h = std::max(1, static_cast<int>(seq.height * rs.quality));
    const bool grid = rs.transparencyGrid && t_nestDepth == 0;
    auto canvas = std::make_shared<Image>(ops::solid(w, h, grid || (rs.keepAlpha && t_nestDepth == 0) ? Color(0, 0, 0, 0) : seq.background));
    const Time ft = seq.frameRate.timeOfFrame(frame);

    for (const auto& track : seq.videoTracks) {
        if (track->muted) continue;
        ClipPtr clip = track->clipAt(ft);
        if (const auto joint = track->transitionAt(ft); joint && (sideOf(joint->from) || sideOf(joint->to))) {
            if (auto both = jointImage(seq, *track, *joint, ft, rs.quality); both && both.value())
                ops::composite(*canvas, *both.value(), Mat3::identity(), 1.0f, clip->motion.blend);
            continue;
        }
        if (!clip || !clip->enabled || !clip->useVideo) continue;
        if (clip->kind == Clip::Kind::Adjustment) {  // no layer of its own: it re-renders what is already below
            applyAdjustmentCpu(seq, *clip, canvas, ft, rs.quality);
            continue;
        }
        auto layer = clipImage(seq, *track, *clip, ft, rs.quality);
        if (!layer) {
            QD_WARN("clip '{}' failed to render: {}", clip->name, layer.error().message);
            continue;
        }
        if (!layer.value()) continue;
        const Time lt = clip->effectTime(ft);
        ops::composite(*canvas, *layer.value(), Mat3::identity(), clamp01(clip->motion.opacity.valueAt(lt)) * clip->fadeAt(clip->localTime(ft)),
                       clip->motion.blend);
    }
    applyAdjustmentCpu(seq, seq.gradeClip(), canvas, ft, rs.quality);
    if (grid) {
        auto floor = std::make_shared<Image>(chequered(w, h));
        ops::composite(*floor, *canvas, Mat3{}, 1.0f, BlendMode::Normal);
        canvas = floor;
    }
    if (rs.forDisplay && t_nestDepth == 0) {
        std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
        canvas->toRGBA8(px.data(), w * 4);
        canvas = std::make_shared<Image>(Image::fromRGBA8(std::move(px), w, h, w * 4));
    }
    m_cache.put(key, canvas);
    remember();
    return ConstImagePtr(canvas);
}

Result<AudioBuffer> Renderer::clipAudio(const Clip& clip, Time from, size_t frames, const AudioFormat& fmt) {
    // Source reader in the output format, for any clip kind. Times before 0 read as silence.
    std::function<Result<AudioBuffer>(Time, size_t)> read;
    if (clip.kind == Clip::Kind::Media) {
        auto reader = mediaReader(clip.mediaPath);
        if (!reader) return reader.error();
        if (!reader.value()->info().hasAudio) return AudioBuffer(frames, fmt.channels);
        read = [r = reader.value(), fmt](Time at, size_t n) { return r->audio(at, n, fmt); };
    } else if (clip.kind == Clip::Kind::Linked) {
        if (m_project.linkDepth > 4) return AudioBuffer(frames, fmt.channels);
        auto doc = m_project.linked.open(clip.linkedPath);
        if (!doc) return doc.error();
        SequencePtr ls = doc.value()->project->findSequence(clip.linkedSequence);
        if (!ls) return AudioBuffer(frames, fmt.channels);
        auto* d = doc.value();
        const int depth = m_project.linkDepth + 1;
        read = [d, ls, fmt, depth](Time at, size_t n) {
            d->project->linkDepth = depth;
            auto r = d->renderer->renderAudio(*ls, at, n, fmt, false);
            d->project->linkDepth = 0;
            return r;
        };
    } else if (clip.kind == Clip::Kind::Nested) {
        SequencePtr ns = m_project.findSequence(clip.nestedSequence);
        if (!ns || t_nestDepth >= kMaxNestDepth) return AudioBuffer(frames, fmt.channels);
        read = [this, ns, fmt](Time at, size_t n) {
            NestScope scope;
            return renderAudio(*ns, at, n, fmt, false);
        };
    } else {
        return AudioBuffer(frames, fmt.channels);
    }
    auto readPadded = [&](Time at, size_t n) -> Result<AudioBuffer> {
        if (at >= Time{}) return read(at, n);
        // Leading silence before the start of the source.
        const int64_t lead = std::min<int64_t>(static_cast<int64_t>(n),
            static_cast<int64_t>(std::llround(((Time{} - at) * Rational(fmt.sampleRate)).toDouble())));
        AudioBuffer out(n, fmt.channels);
        if (static_cast<size_t>(lead) < n) {
            auto tail = read(Time{}, n - static_cast<size_t>(lead));
            if (!tail) return tail;
            std::copy(tail.value().samples().begin(), tail.value().samples().end(), out.data() + lead * fmt.channels);
        }
        return out;
    };

    // Music that was remixed is one new sound, made of pieces of the file; speed and direction are of that one.
    const auto heard = [&](Time at, size_t n) -> Result<AudioBuffer> {
        if (!clip.remix) return readPadded(at, n);
        return audio::readRemixed(clip.remix->pieces, static_cast<int64_t>(std::llround(at.toDouble() * fmt.sampleRate)), n, fmt.sampleRate, fmt.channels,
                                  [&](int64_t first, size_t much) { return readPadded(Rational(first, fmt.sampleRate), much); });
    };

    if (!clip.hasTimeRemap()) return heard(clip.sourceTime(from), frames);

    if (!clip.timeRemap.empty()) {
        const double sr = fmt.sampleRate;
        const TimeRemapCurve& curve = clip.timeRemap;
        const int64_t outFirst = static_cast<int64_t>(std::llround((clip.localTime(from) * Rational(fmt.sampleRate)).toDouble()));
        return audio::remapAudioCurve([&](int64_t j) { return curve.offsetSeconds(double(j) / sr) * sr; },
                                      [&](int64_t j) { return curve.speedSeconds(double(j) / sr); }, outFirst, frames,
                                      fmt.channels, [&](int64_t first, size_t n) {
                                          return heard(clip.sourceIn + Rational(first, fmt.sampleRate), n);
                                      });
    }

    audio::TimeRemap map;
    map.speed = clip.speed;
    map.reverse = clip.reverse;
    map.maintainPitch = clip.maintainPitch;
    map.spanSamples = static_cast<int64_t>(std::llround((clip.sourceSpan() * Rational(fmt.sampleRate)).toDouble()));
    const int64_t outFirst = static_cast<int64_t>(std::llround((clip.localTime(from) * Rational(fmt.sampleRate)).toDouble()));
    return audio::remapAudio(map, outFirst, frames, fmt.channels, [&](int64_t first, size_t n) {
        return heard(clip.sourceIn + Rational(first, fmt.sampleRate), n);
    });
}

Result<AudioBuffer> Renderer::renderAudio(const Sequence& seq, Time start, size_t frames) {
    // A meter in the chain has to hear the sound, so what was mixed ahead of time is not played past it.
    const auto measured = [](const Sequence& s) {
        const auto meter = [](const std::vector<AudioEffectPtr>& chain) { return std::ranges::any_of(chain, [](const AudioEffectPtr& e) { return e->enabled() && e->type() == "afx.loudness_meter"; }); };
        for (const auto* list : {&s.videoTracks, &s.audioTracks, &s.submixes})
            for (const auto& t : *list)
                if (meter(t->audioEffects) || std::ranges::any_of(t->clips, [&](const ClipPtr& c) { return meter(c->audioEffects); })) return true;
        return meter(s.mix->audioEffects);
    };
    if (m_project.audioPreview && m_useAudioPreview && !measured(seq))
        if (auto ready = m_project.audioPreview->read(m_project, seq, start, frames)) return std::move(*ready);
    return renderAudio(seq, start, frames, seq.audioFormat, true);
}

// How many channels of a clip are read before anything is done to them: two on a standard track, whatever the file has;
// all of them on a track that keeps them apart.
int Renderer::clipChannels(const Track& track, const Clip& clip) {
    using audio::TrackSound;
    if (track.sound == TrackSound::Standard || track.sound == TrackSound::Mono) return 2;
    int has = 2;
    if (clip.kind == Clip::Kind::Media) {
        if (auto reader = mediaReader(clip.mediaPath)) has = std::max(1, reader.value()->info().channels);
    } else if (clip.kind == Clip::Kind::Nested) {
        if (const SequencePtr inside = m_project.findSequence(clip.nestedSequence)) has = inside->audioFormat.channels;
    }
    if (track.sound == TrackSound::Surround) return has <= 2 ? has : 6;
    return std::clamp(has, 1, audio::kMostChannels);
}

Result<AudioBuffer> Renderer::renderAudio(const Sequence& seq, Time start, size_t frames, const AudioFormat& fmt, bool master) {
    // A sequence is always mixed to its own channels, and what was made of them is what another number of channels is made of.
    const int own = std::clamp(seq.audioFormat.channels, 1, audio::kMostChannels);
    const audio::MixFormat format = seq.mixFormat();
    if (fmt.channels != own) {
        auto mixed = renderAudio(seq, start, frames, {fmt.sampleRate, own}, master);
        return mixed ? Result<AudioBuffer>(audio::folded(mixed.value(), format, fmt.channels)) : mixed;
    }
    const bool stereo = format == audio::MixFormat::Stereo;
    const audio::Mixdown how = audio::mixdown();
    AudioBuffer mix(frames, fmt.channels);
    const Time end = start + Rational(static_cast<int64_t>(frames), fmt.sampleRate);
    const int64_t seqStartSample = static_cast<int64_t>(std::llround(start.toDouble() * fmt.sampleRate));
    bool anySolo = false;
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks, &seq.submixes})
        for (const auto& t : *list) anySolo |= t->solo;
    // Alone: the strip itself, or a submix that its sound ends in.
    const auto alone = [&](const Track& track) {
        const Track* t = &track;
        for (std::size_t steps = 0; t && steps <= seq.submixes.size(); ++steps) {
            if (t->solo) return true;
            t = t->output ? seq.findSubmix(t->output).get() : nullptr;
        }
        return false;
    };

    // Signal flow (like a hardware console):
    //   clip source (speed/reverse) -> clip audio FX -> clip volume/pan -> track bus -> track FX
    //   -> track volume/pan -> submix (its FX, volume and pan) -> mix (its FX, volume and pan)
    // and a send takes a copy to a submix, from before the track's volume or from after it.
    const std::vector<TrackPtr> submixes = seq.submixOrder();
    std::vector<AudioBuffer> into(submixes.size());
    const auto entry = [&](ObjectId id) -> AudioBuffer* {
        for (std::size_t i = 0; i < submixes.size(); ++i)
            if (submixes[i]->id == id) {
                if (into[i].frames() == 0) into[i] = AudioBuffer(frames, fmt.channels);
                return &into[i];
            }
        return nullptr;
    };
    const bool metered = m_meters && master && t_nestDepth == 0;
    MixMeters::Levels levels;
    // Through a level and a place that may both be moving: worked out at every kStep samples of the sequence and straight in
    // between, so it comes out the same however the sequence is cut into blocks.
    const auto along = [&](AudioBuffer& out, const AudioBuffer& sound, const auto& sharesAt) {
        constexpr int64_t kStep = 256;
        const auto at = [&](int64_t sample) { return sharesAt(Rational(sample, fmt.sampleRate)); };
        int64_t cell = seqStartSample / kStep - (seqStartSample < 0 && seqStartSample % kStep ? 1 : 0);
        audio::Shares a = at(cell * kStep);
        for (std::size_t done = 0; done < frames; ++cell) {
            const audio::Shares b = at((cell + 1) * kStep);
            const int64_t in = seqStartSample + static_cast<int64_t>(done) - cell * kStep;
            const std::size_t n = std::min(frames - done, static_cast<std::size_t>(kStep - in));
            a.add(out.data() + done * std::size_t(out.channels()), sound.data() + done * std::size_t(sound.channels()), n, &b,
                  static_cast<float>(in) / float(kStep), static_cast<float>(in + static_cast<int64_t>(n)) / float(kStep));
            a = b;
            done += n;
        }
    };
    const auto scaled = [](audio::Shares s, float g) {
        for (float& v : s.share) v *= g;
        return s;
    };
    // A strip's sound, with its effects done, through its volume and pan to where it goes.
    const auto deliver = [&](const Track& strip, const AudioBuffer& sound, bool track) {
        AudioBuffer out(frames, fmt.channels);
        const audio::TrackSound kind = track ? strip.sound : audio::TrackSound::Adaptive;  // a submix has the channels of the mix
        const bool plain = stereo && (kind == audio::TrackSound::Standard || kind == audio::TrackSound::Adaptive);
        const auto place = [&](Time t) {
            const float low = strip.lfeAt(t);
            return audio::placeShares(kind, format, fmt.channels,
                                      {strip.panAt(t), strip.depthAt(t), strip.centerAt(t), low <= Track::kNoLfe ? 0.0f : audio::dbToGain(low), track ? std::span<const std::uint32_t>(strip.routes) : std::span<const std::uint32_t>()}, how);
        };
        if (plain) audio::mixInto(out, sound, audio::dbToGain(strip.volumeAt(start)), audio::dbToGain(strip.volumeAt(end)), strip.panAt(start));
        else along(out, sound, [&](Time t) { return scaled(place(t), audio::dbToGain(strip.volumeAt(t))); });
        for (const Send& s : strip.sends)
            if (AudioBuffer* to = s.muted ? nullptr : entry(s.to)) {
                const float g = audio::dbToGain(s.volumeDb);
                if (plain || (stereo && !s.preFader)) {
                    audio::mixInto(*to, s.preFader ? sound : out, g, g, s.pan);
                } else if (!s.preFader) {
                    audio::mixInto(*to, out, g, g);
                } else {  // before the volume, and at its own balance in front of the middle
                    const audio::Shares shares = scaled(audio::placeShares(kind, format, fmt.channels, {.pan = s.pan, .depth = -1, .routes = strip.routes}, how), g);
                    shares.add(to->data(), sound.data(), frames);
                }
            }
        if (metered) levels.push_back({strip.id, MixMeters::peaksOf(out)});
        AudioBuffer* submix = strip.output ? entry(strip.output) : nullptr;
        float* d = submix ? submix->data() : mix.data();
        for (std::size_t k = 0; k < out.samples().size(); ++k) d[k] += out.samples()[k];
    };

    auto mixTrack = [&](const Track& track) -> Result<void> {
        if (track.muted || (anySolo && !alone(track))) return {};
        const int wide = audio::trackChannels(track.sound, fmt.channels);
        AudioBuffer bus(frames, wide);
        bool hasSignal = false;
        for (const auto& clip : track.clips) {
            if (!clip->enabled || !clip->useAudio || clip->kind == Clip::Kind::Generator) continue;
            // An echo or a reverb goes on after the clip has ended, over whatever follows it: the clip is heard as
            // silence going through its effects until the last of it has died away.
            const double tail = chainTailSeconds(clip->audioEffects);
            // Under a crossfade both clips play on past the cut.
            struct Cross { const Transition* how; Track::Span at; bool in; };
            std::vector<Cross> crosses;
            const auto isCross = [](const std::optional<Transition>& how) { return how && how->duration > Time{} && how->type.rfind("atrans.", 0) == 0; };
            Time heardStart = clip->start, ownEnd = clip->end();
            if (isCross(clip->transitionIn)) {
                crosses.push_back({&*clip->transitionIn, track.transitionSpan(*clip), true});
                heardStart = crosses.back().at.from;
            }
            const ClipPtr next = track.touching(*clip, true);
            if (next && next->transitionIn) {
                if (isCross(next->transitionIn)) {
                    crosses.push_back({&*next->transitionIn, track.transitionSpan(*next), false});
                    ownEnd = std::max(ownEnd, crosses.back().at.to);
                }
            } else if (isCross(clip->transitionOut)) {
                crosses.push_back({&*clip->transitionOut, {clip->end() - clip->transitionOut->duration, clip->end()}, false});
            }
            const Time heardEnd = tail > 0 ? ownEnd + Rational(static_cast<int64_t>(std::ceil(tail * 1000)), 1000) : ownEnd;
            if (heardEnd <= start || heardStart >= end) continue;
            Time os = std::max(start, heardStart), oe = std::min(end, heardEnd);
            int64_t i0 = static_cast<int64_t>(std::llround(((os - start) * Rational(fmt.sampleRate)).toDouble()));
            int64_t i1 = static_cast<int64_t>(std::llround(((oe - start) * Rational(fmt.sampleRate)).toDouble()));
            i1 = std::min<int64_t>(i1, static_cast<int64_t>(frames));
            if (i1 <= i0) continue;
            if (clip->kind == Clip::Kind::Media) {
                auto reader = mediaReader(clip->mediaPath);
                if (!reader) {
                    std::error_code ec;
                    const bool missing = m_project.media.isOffline(clip->mediaPath) ||
                                         (!clip->mediaPath.empty() && !std::filesystem::exists(std::filesystem::u8path(clip->mediaPath), ec));
                    if (!missing) return reader.error();
                    continue;  // an offline clip plays nothing, so the rest of the mix still exports
                }
                if (!reader.value()->info().hasAudio) continue;
            }
            const int ch = clipChannels(track, *clip);
            const AudioFormat asked{fmt.sampleRate, ch};
            // Where the clip itself stops, inside this stretch.
            const int64_t own = std::clamp(static_cast<int64_t>(std::llround(((ownEnd - start) * Rational(fmt.sampleRate)).toDouble())), i0, i1);
            auto buf = own > i0 ? clipAudio(*clip, os, static_cast<size_t>(own - i0), asked) : Result<AudioBuffer>(AudioBuffer(0, ch));
            if (!buf) return buf.error();
            if (own < i1) {
                AudioBuffer rung(static_cast<size_t>(i1 - i0), ch);
                std::copy(buf.value().samples().begin(), buf.value().samples().end(), rung.data());
                buf = std::move(rung);
            }
            if (clip->channels != Clip::Channels::AsRecorded && ch == 2) {
                float* s = buf.value().data();
                for (size_t k = 0; k < buf.value().frames(); ++k, s += 2) {
                    const float l = s[0], r = s[1];
                    using C = Clip::Channels;
                    s[0] = clip->channels == C::LeftOnBoth ? l : clip->channels == C::Mono ? (l + r) * 0.5f : r;
                    s[1] = clip->channels == C::RightOnBoth ? r : clip->channels == C::Mono ? (l + r) * 0.5f : l;
                }
            }
            if (!clip->audioEffects.empty()) {
                int64_t localSample = static_cast<int64_t>(std::llround(clip->localTime(os).toDouble() * fmt.sampleRate));
                runAudioChain(clip->audioEffects, buf.value(), fmt.sampleRate, localSample, clip->localTime(os));
            }
            float g0 = audio::dbToGain(clip->volumeDb.valueAt(clip->localTime(os)));
            float g1 = audio::dbToGain(clip->volumeDb.valueAt(clip->localTime(oe)));
            AudioBuffer slice(static_cast<size_t>(i1 - i0), ch);
            audio::mixInto(slice, buf.value(), g0, g1, clip->pan);
            if (clip->fadeIn > Time{} || clip->fadeOut > Time{}) {  // a sine keeps the loudness of a fade even
                float* sd = slice.data();
                const double from = clip->localTime(os).toDouble(), length = clip->duration.toDouble();
                double in = std::max(0.0, clip->fadeIn.toDouble()), out = std::max(0.0, clip->fadeOut.toDouble());
                if (in + out > length) { const double k = length / (in + out); in *= k; out *= k; }
                for (size_t k = 0; k < slice.frames(); ++k) {
                    const double t = from + static_cast<double>(k) / fmt.sampleRate;
                    if (t >= in && t <= length - out) continue;
                    const double v = std::clamp(std::min(in > 0 ? t / in : 1.0, out > 0 ? (length - t) / out : 1.0), 0.0, 1.0);
                    const float g = static_cast<float>(std::sin(v * 1.5707963267948966));
                    for (int c = 0; c < ch; ++c) sd[k * static_cast<size_t>(ch) + static_cast<size_t>(c)] *= g;
                }
            }
            // The crossfades it is in (Constant Gain, Constant Power, Exponential Fade).
            for (const Cross& x : crosses) {
                const double from = (os - x.at.from).toDouble(), length = x.how->duration.toDouble(), step = 1.0 / fmt.sampleRate;
                float* sd = slice.data();
                for (size_t k = 0; k < slice.frames(); ++k) {
                    const double at = (from + static_cast<double>(k) * step) / length;
                    if (x.in ? at >= 1 : at <= 0) continue;
                    float outG = 1.0f, inG = 1.0f;
                    audioTransitionGains(x.how->type, static_cast<float>(at), outG, inG);
                    for (int c = 0; c < ch; ++c) sd[k * static_cast<size_t>(ch) + static_cast<size_t>(c)] *= x.in ? inG : outG;
                }
            }
            float* d = bus.data() + i0 * wide;
            if (ch == wide) {
                for (size_t k = 0; k < slice.samples().size(); ++k) d[k] += slice.samples()[k];
            } else {  // a file with other channels than the track: 5.1 as such, any others without places
                const bool places = track.sound == audio::TrackSound::Surround || (ch == 6 && wide <= 2);
                audio::Shares shares = audio::foldShares(places ? audio::MixFormat::Surround : audio::MixFormat::Multichannel, ch, wide, how);
                if (ch == 1 && format == audio::MixFormat::Multichannel) shares.at(1, 0) = 0;  // one channel stays one: its routes say where it goes
                shares.add(d, slice.data(), slice.frames());
            }
            hasSignal = true;
        }
        // Track inserts run even on silence so reverb/delay tails ring out naturally.
        if (!track.audioEffects.empty()) {
            runAudioChain(track.audioEffects, bus, fmt.sampleRate, seqStartSample, start);
            hasSignal = true;
        }
        if (!hasSignal) return {};
        deliver(track, bus, true);
        return {};
    };

    // Video tracks carry linked audio of their media clips; audio tracks carry audio-only clips.
    for (const auto& t : seq.videoTracks) if (auto r = mixTrack(*t); !r) return r.error();
    for (const auto& t : seq.audioTracks) if (auto r = mixTrack(*t); !r) return r.error();
    for (std::size_t i = 0; i < submixes.size(); ++i) {
        const Track& strip = *submixes[i];
        if (into[i].frames() == 0 && strip.audioEffects.empty()) continue;  // nothing plays into it
        if (into[i].frames() == 0) into[i] = AudioBuffer(frames, fmt.channels);
        if (strip.muted) continue;
        runAudioChain(strip.audioEffects, into[i], fmt.sampleRate, seqStartSample, start);
        const AudioBuffer sound = std::move(into[i]);
        into[i] = AudioBuffer();
        deliver(strip, sound, false);
    }
    const Track& last = *seq.mix;
    if (last.muted) mix.clear();
    if (!last.audioEffects.empty()) runAudioChain(last.audioEffects, mix, fmt.sampleRate, seqStartSample, start);
    const float v0 = last.volumeAt(start), v1 = last.volumeAt(end), turn = last.panAt(start);
    if (v0 != 0 || v1 != 0 || turn != 0 || (!stereo && last.volumeDb.isAnimated())) {
        AudioBuffer out(frames, fmt.channels);
        if (stereo) {
            audio::mixInto(out, mix, audio::dbToGain(v0), audio::dbToGain(v1), turn);
        } else {
            along(out, mix, [&](Time t) {
                audio::Shares same;
                same.from = same.to = fmt.channels;
                for (int c = 0; c < fmt.channels; ++c) same.at(c, c) = audio::dbToGain(last.volumeAt(t));
                return same;
            });
        }
        mix = std::move(out);
    }
    if (master) audio::softClip(mix);
    if (metered) {
        levels.push_back({last.id, MixMeters::peaksOf(mix)});
        m_meters->add(seqStartSample, static_cast<int64_t>(frames), fmt.sampleRate, std::move(levels));
    }
    return mix;
}

std::string channelPath(const std::string& path, int channel, int channels) {
    static constexpr const char* kStereo[] = {"L", "R"}, *kSurround[] = {"L", "R", "C", "LFE", "Ls", "Rs"};
    const std::string name = channels == 2 ? kStereo[channel & 1] : channels == 6 && channel < 6 ? kSurround[channel] : std::to_string(channel + 1);
    const std::size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    const std::size_t at = dot == std::string::npos || (slash != std::string::npos && dot < slash) ? path.size() : dot;
    return path.substr(0, at) + "_" + name + path.substr(at);
}

namespace {
// Puts what the sequence is mixed to, and what the file is to have of it, into the settings. A stereo sequence is written as
// it always was. Returns how many channels the mix is folded into before the writer gets it.
int soundOfFile(const Sequence& seq, EncodeSettings& es, const std::string& path) {
    es.audioFormat = seq.audioFormat;
    const int own = seq.audioFormat.channels;
    if (seq.mixFormat() == audio::MixFormat::Stereo) {
        es.audioChannels = std::min(es.audioChannels, 2);
        return own;
    }
    const bool numbered = seq.mixFormat() == audio::MixFormat::Multichannel;
    int wanted = es.audioChannels > 0 ? std::min(es.audioChannels, std::max(2, own)) : own;
    std::string box = es.container;
    if (const std::size_t dot = path.find_last_of('.'); box.empty() && dot != std::string::npos) box = path.substr(dot + 1);
    if (wanted > 2 && (wanted != own || !carriesChannels(es.audioCodec.empty() ? "aac" : es.audioCodec, box, wanted, numbered))) wanted = 2;
    es.withoutPlaces = numbered && wanted > 2;
    es.audioFormat.channels = wanted;
    es.audioChannels = 0;
    return wanted;
}
}  // namespace

Result<void> Renderer::exportAudioOnly(const Sequence& seq, const std::string& path, ExportOptions opts) {
    EncodeSettings es = opts.encode;
    es.audioOnly = true;
    es.withAudio = true;
    // One file, or one for each channel.
    const int channels = es.separateChannels ? seq.audioFormat.channels : soundOfFile(seq, es, path);
    if (es.separateChannels) es.audioFormat = seq.audioFormat;
    const bool apart = es.separateChannels && channels > 1;
    if (apart) es.audioFormat.channels = es.audioChannels = 1;
    std::vector<std::unique_ptr<MediaWriter>> writers;
    std::vector<std::string> written;
    for (int c = 0; c < (apart ? channels : 1); ++c) {
        written.push_back(apart ? channelPath(path, c, seq.mixFormat() == audio::MixFormat::Multichannel ? -channels : channels) : path);
        auto one = createMediaWriter(written.back(), es);
        if (!one) return one.error();
        writers.push_back(std::move(one.value()));
    }

    // The original media, like any export (proxies are for the monitor).
    struct Originals {
        Renderer& r;
        bool was;
        ~Originals() { r.m_useProxies = was; }
    } originals{*this, m_useProxies};
    m_useProxies = false;

    const int rate = std::max(1, seq.audioFormat.sampleRate);
    const Time endT = opts.rangeEnd.value_or(seq.duration());
    const Time span = endT - opts.rangeStart;
    const Rational inSamples = span * Rational(rate);
    const int64_t total = std::max<int64_t>(0, inSamples.num / inSamples.den);
    const int64_t block = std::max<int64_t>(1, rate / 10);  // a tenth of a second per mix
    int64_t done = 0;
    while (done < total) {
        if (opts.cancel && opts.cancel->load()) {
            writers.clear();
            std::error_code ec;
            if (apart)  // the one who asked knows only the name it asked for
                for (const std::string& p : written) std::filesystem::remove(std::filesystem::u8path(p), ec);
            return makeError("export cancelled");
        }
        const int64_t n = std::min(block, total - done);
        auto ab = renderAudio(seq, opts.rangeStart + Rational(done, rate), static_cast<size_t>(n));
        if (!ab) return ab.error();
        for (std::size_t c = 0; c < writers.size(); ++c) {
            if (!apart) {
                if (auto r = writers[c]->writeAudio(ab.value().channels() == channels ? ab.value() : audio::folded(ab.value(), seq.mixFormat(), channels)); !r) return r;
                continue;
            }
            AudioBuffer one(std::size_t(n), 1);
            for (std::size_t i = 0; i < std::size_t(n); ++i) one.data()[i] = ab.value().data()[i * std::size_t(channels) + c];
            if (auto r = writers[c]->writeAudio(one); !r) return r;
        }
        done += n;
        if (opts.onProgress) opts.onProgress(static_cast<double>(done) / static_cast<double>(total));
    }
    m_exportStats = ExportStats{};
    for (const auto& one : writers)
        if (auto r = one->finish(); !r) return r;
    return {};
}

Result<void> Renderer::exportImageSequence(const Sequence& seq, const ImageSequenceSettings& settings, ExportOptions opts) {
    // Originals, like any export: proxies are for the monitor.
    struct Originals {
        Renderer& r;
        bool was;
        bool disk;
        ~Originals() {
            r.m_useProxies = was;
            r.m_useDiskCache = disk;
        }
    } originals{*this, m_useProxies, m_useDiskCache};
    m_useProxies = false;
    m_useDiskCache = false;

    const Time endT = opts.rangeEnd.value_or(seq.duration());
    const int64_t f0 = seq.frameRate.frameAt(opts.rangeStart);
    const int64_t f1 = seq.frameRate.frameAt(endT);
    const int64_t total = std::max<int64_t>(1, f1 - f0);
    m_exportStats = ExportStats{};
    for (int64_t f = f0; f < f1; ++f) {
        if (opts.cancel && opts.cancel->load()) return makeError("export cancelled");
        auto img = renderFrame(seq, seq.frameRate.timeOfFrame(f), {});
        if (!img) return img.error();
        if (auto r = writeImageSequenceFrame(*img.value(), settings, f - f0); !r) return r;
        ++m_exportStats.frames;
        if (opts.onProgress) opts.onProgress(static_cast<double>(f - f0 + 1) / static_cast<double>(total));
    }
    QD_INFO("image sequence: {} frames written to {}", m_exportStats.frames, settings.directory);
    return {};
}

Result<void> Renderer::exportSequence(const Sequence& seq, const std::string& path, ExportOptions opts) {
    if (opts.encode.audioOnly) return exportAudioOnly(seq, path, opts);
    EncodeSettings es = opts.encode;
    // Smaller than the sequence (720p of a 1080p edit): rendered at that size, as a preview at a lower resolution is.
    float quality = 1.0f;
    if (opts.width > 0 && opts.width < seq.width) {
        quality = (float(opts.width) + 0.01f) / float(seq.width);
        es.width = std::max(2, int(float(seq.width) * quality));
        es.height = std::max(2, int(float(seq.height) * quality));
        if (es.width % 2 || es.height % 2) return makeError("this size does not come to an even number of lines: " + std::to_string(es.width) + " x " + std::to_string(es.height));
        opts.smartRender = false;
    } else {
        es.width = seq.width;
        es.height = seq.height;
    }
    es.frameRate = seq.frameRate;
    const int soundChannels = soundOfFile(seq, es, path);
    auto writerR = createMediaWriter(path, es);
    if (!writerR) return writerR.error();
    auto& writer = *writerR.value();
    if (opts.onEncoder) opts.onEncoder(writer.encoderName());

    // Export always reads the original media, whatever the proxy toggle says (like Premiere's default).
    struct Originals {
        Renderer& r;
        bool was;
        bool disk;
        ~Originals() { r.m_useProxies = was; r.m_useDiskCache = disk; }
    } originals{*this, m_useProxies, m_useDiskCache};
    m_useProxies = opts.useProxies;
    m_useDiskCache = opts.usePreviews;
    {
        std::lock_guard lk(m_interpMutex);
        m_interpCache.clear();  // in-between source frames may come from proxies
        m_flowCache.clear();
    }

    const Time endT = opts.rangeEnd.value_or(seq.duration());
    const int64_t f0 = seq.frameRate.frameAt(opts.rangeStart);
    const int64_t f1 = seq.frameRate.frameAt(endT);
    const int64_t total = std::max<int64_t>(1, f1 - f0);
    int64_t samplesWritten = 0;

    // Smart rendering plan: which frames are copied from which source (decided before any rendering).
    m_exportStats = ExportStats{};
    struct Copy { MediaReader* reader = nullptr; Time time; };
    std::vector<Copy> plan;
    std::map<std::string, std::unique_ptr<MediaReader>> copyReaders;  // own readers: used by this thread only
    const CompressedFormat outFormat = writer.videoFormat();
    if (opts.smartRender && outFormat.intraOnly) {
        plan.resize(size_t(std::max<int64_t>(0, f1 - f0)));
        std::map<std::string, bool> usable;
        for (int64_t f = f0; f < f1; ++f) {
            std::string source;
            Time ts;
            if (!passThroughSource(seq, f, &source, &ts)) continue;
            auto u = usable.find(source);
            if (u == usable.end()) {
                bool ok = false;
                if (auto rr = openMediaReader(source)) {
                    auto fmt = rr.value()->compressedFormat();
                    ok = fmt && fmt.value().matches(outFormat);
                    if (ok) copyReaders[source] = std::move(rr.value());
                }
                u = usable.emplace(source, ok).first;
            }
            if (u->second) plan[size_t(f - f0)] = Copy{copyReaders[source].get(), ts};
        }
    }
    auto copyFrame = [&](int64_t f) -> const Copy* {
        if (plan.empty()) return nullptr;
        const Copy& c = plan[size_t(f - f0)];
        return c.reader ? &c : nullptr;
    };

    RenderSettings asked;
    asked.quality = quality;
    asked.keepAlpha = writer.keepsAlpha();
    asked.eightBit = true;  // every writer takes its pictures in 8 bits
    // Render ahead on worker threads (each with its own Renderer) while this thread encodes in order.
    int workers = opts.renderWorkers > 0 ? opts.renderWorkers : perf::currentProfile().renderWorkers;
    workers = int(std::clamp<int64_t>(workers, 1, std::min<int64_t>(8, total)));
    struct Ahead {
        std::mutex m;
        std::condition_variable cv;
        struct Made {
            Result<ConstImagePtr> picture;
            std::shared_ptr<PreparedFrame> prepared;  // ready for the encoder, when the writer can do that aside
        };
        std::map<int64_t, Made> done;
        int64_t next = 0;      // next frame a worker takes
        int64_t consumed = 0;  // frames the encoder has taken
        bool stop = false;
    } ahead;
    ahead.next = f0;
    ahead.consumed = f0;
    // Frames rendered but not yet encoded, at most: two for each worker, fewer when they are large for this computer.
    const uint64_t frameBytes = uint64_t(seq.width) * uint64_t(seq.height) * 4 * sizeof(float);
    const int64_t window = int64_t(memory::picturesThatFit(frameBytes, size_t(workers) * 2, 2));
    std::vector<std::thread> pool;
    std::vector<std::unique_ptr<Renderer>> renderers;
    if (workers > 1) {
        for (int i = 0; i < workers; ++i) {
            renderers.push_back(std::make_unique<Renderer>(m_project));
            renderers.back()->setUseProxies(opts.useProxies);
            renderers.back()->setUseDiskCache(opts.usePreviews);
        }
        for (int i = 0; i < workers; ++i) {
            pool.emplace_back([&, i] {
                for (;;) {
                    int64_t f;
                    {
                        std::unique_lock lk(ahead.m);
                        ahead.cv.wait(lk, [&] { return ahead.stop || ahead.next >= f1 || ahead.next < ahead.consumed + window; });
                        if (ahead.stop || ahead.next >= f1) return;
                        f = ahead.next++;
                    }
                    Result<ConstImagePtr> img = ConstImagePtr{};  // copied by the encoder thread: nothing to render
                    std::shared_ptr<PreparedFrame> prepared;
                    if (!copyFrame(f)) {
                        img = renderers[size_t(i)]->renderFrame(seq, seq.frameRate.timeOfFrame(f), asked);
                        // Its colours are turned into the file's here, beside the others, and not in the one thread that
                        // encodes: that one had more to do than all the renderers together, and they waited for it.
                        if (img && img.value())
                            if (auto p = writer.prepareVideo(*img.value()); p && p.value()) {
                                prepared = std::move(p.value());
                                img = ConstImagePtr{};
                            }
                    }
                    std::lock_guard lk(ahead.m);
                    ahead.done.emplace(f, Ahead::Made{std::move(img), std::move(prepared)});
                    ahead.cv.notify_all();
                }
            });
        }
    }
    struct Joiner {
        Ahead& a;
        std::vector<std::thread>& p;
        ~Joiner() {
            { std::lock_guard lk(a.m); a.stop = true; }
            a.cv.notify_all();
            for (auto& t : p) t.join();
        }
    } joiner{ahead, pool};

    for (int64_t f = f0; f < f1; ++f) {
        if (opts.cancel && opts.cancel->load()) return makeError("export cancelled");
        Time t = seq.frameRate.timeOfFrame(f);
        Result<ConstImagePtr> img = makeError("not rendered");
        std::shared_ptr<PreparedFrame> prepared;
        if (workers > 1) {
            std::unique_lock lk(ahead.m);
            ahead.cv.wait(lk, [&] { return ahead.done.count(f) > 0; });
            img = std::move(ahead.done.at(f).picture);
            prepared = std::move(ahead.done.at(f).prepared);
            ahead.done.erase(f);
            ahead.consumed = f + 1;
            ahead.cv.notify_all();
        } else {
            img = copyFrame(f) ? Result<ConstImagePtr>(ConstImagePtr{}) : renderFrame(seq, t, asked);
        }
        if (!img) return img.error();
        bool copied = false;
        if (const Copy* c = copyFrame(f)) {
            if (auto packet = c->reader->compressedVideo(c->time)) {
                if (auto r = writer.writeVideoPacket(packet.value()); !r) return r;
                copied = true;
                ++m_exportStats.copied;
            } else {
                QD_WARN("smart render: frame {} not copied ({}), rendering it", f, packet.error().message);
            }
        }
        if (!copied && prepared) {
            if (auto r = writer.writePrepared(*prepared); !r) return r;
        } else if (!copied) {
            if (!img.value()) img = renderFrame(seq, t, asked);  // planned as a copy but the copy failed
            if (!img) return img.error();
            if (auto r = writer.writeVideo(*img.value()); !r) return r;
        }
        ++m_exportStats.frames;

        if (es.withAudio) {
            // Audio samples up to the end of this frame (exact, no drift).
            Time frameEnd = seq.frameRate.timeOfFrame(f + 1) - opts.rangeStart;
            int64_t target = (frameEnd * Rational(seq.audioFormat.sampleRate)).num /
                             (frameEnd * Rational(seq.audioFormat.sampleRate)).den;
            int64_t n = target - samplesWritten;
            if (n > 0) {
                auto ab = renderAudio(seq, opts.rangeStart + Rational(samplesWritten, seq.audioFormat.sampleRate),
                                      static_cast<size_t>(n));
                if (!ab) return ab.error();
                if (auto r = writer.writeAudio(ab.value().channels() == soundChannels ? ab.value() : audio::folded(ab.value(), seq.mixFormat(), soundChannels)); !r) return r;
                samplesWritten = target;
            }
        }
        if (opts.onProgress) opts.onProgress(static_cast<double>(f - f0 + 1) / total);
    }
    if (m_exportStats.copied) QD_INFO("smart render: {} of {} frames copied from sources", m_exportStats.copied, m_exportStats.frames);
    return writer.finish();
}

bool Renderer::passThroughSource(const Sequence& seq, int64_t frame, std::string* path, Time* sourceTime) {
    const Time t = seq.frameRate.timeOfFrame(frame);
    for (const auto& fx : seq.gradeClip().effects)
        if (fx->enabled()) return false;
    const Clip* only = nullptr;
    for (const auto& track : seq.videoTracks) {
        if (track->muted) continue;
        ClipPtr clip = track->clipAt(t);
        if (track->transitionAt(t)) return false;
        if (!clip || !clip->enabled || !clip->useVideo) continue;
        if (only) return false;  // two layers: composited
        only = clip.get();
    }
    if (!only || only->kind != Clip::Kind::Media) return false;
    const Clip& c = *only;
    for (const auto& fx : chainOf(seq, c).all)
        if (fx->enabled()) return false;
    if (c.speed != Rational(1) || c.reverse || !c.timeRemap.empty() || c.frameHold) return false;
    const Time lt = c.localTime(t);
    const Vec2 pos = c.motion.position.valueAt(lt), scale = c.motion.scale.valueAt(lt), anchor = c.motion.anchor.valueAt(lt);
    if (pos.x != 0 || pos.y != 0 || scale.x != 1 || scale.y != 1 || anchor.x != 0 || anchor.y != 0) return false;
    if (c.motion.cropped(lt) || c.motion.antiFlicker.valueAt(lt) > 0) return false;
    if (c.motion.rotation.valueAt(lt) != 0 || c.motion.opacity.valueAt(lt) < 1.0f || c.fadeAt(lt) < 1.0f || c.motion.blend != BlendMode::Normal) return false;
    auto info = m_project.media.probe(c.mediaPath);
    if (!info || !info.value().hasVideo || info.value().isStill) return false;
    const MediaInfo& mi = info.value();
    if (mi.width != seq.width || mi.height != seq.height || !(mi.frameRate.fps == seq.frameRate.fps)) return false;
    *path = c.mediaPath;
    *sourceTime = c.sourceFrameTime(t, seq.frameRate.frameDuration());
    return true;
}

// ---------------------------------------------------------------- disk render cache: signatures and render bar
namespace {
uint64_t fnv64(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}
uint64_t timeKey(Time t) { return hashKey(uint64_t(t.num), uint64_t(t.den), 0x7469, 0); }
uint64_t floatBits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
// Effects that cost a lot per pixel weigh more in the render-bar guess.
int effectWeight(const std::string& type) {
    for (const char* heavy : {"blur", "glow", "lumetri", "noise", "sharpen", "lens", "warp", "flare", "denoise", "stabil"})
        if (type.find(heavy) != std::string::npos) return 2;
    return 1;
}
} // namespace

uint64_t Renderer::clipHash(const Clip& clip, const Sequence& seq, uint64_t also) {
    // By what the clip is, not where it is in memory: playback draws from copies of the timeline, and a copy may stand
    // where another one stood.
    const uint64_t key = hashKey(seq.id, clip.id, 0x636c6970, 0), revision = seq.revision + also;
    {
        std::lock_guard lk(m_sigMutex);
        auto it = m_clipHashes.find(key);
        if (it != m_clipHashes.end() && it->second.revision == revision) return it->second.hash;
    }
    // Everything that changes the picture; not where the clip sits, its name or ids, or its audio.
    Json j = clip.toJson();
    auto& o = j.asObject();
    for (const char* k : {"id", "name", "start", "volumeDb", "pan", "audioEffects", "useAudio", "maintainPitch", "link", "markers"}) o.erase(k);
    if (clip.kind == Clip::Kind::Media)  // Interpret Footage changes the picture and not the clip
        if (const auto info = m_project.media.probe(clip.mediaPath); info && !info.value().interpretation.empty()) o["interpretation"] = info.value().interpretation;
    if (o.count("effects"))
        for (auto& e : o["effects"].asArray())
            if (e.isObject()) e.asObject().erase("id");
    // The length only changes the picture of a reversed clip (it plays from its end); trimming the out point
    // of any other clip keeps its renders.
    const bool rolls = clip.generator && std::ranges::any_of(clip.generator->nodes(), [](const auto& n) {
        return n.second->typeName() == "fx.generate.text" && n.second->getFloat("roll", Time{}) > 0.5f;
    });  // words that roll take the whole of the clip for it
    if (!clip.reverse && !rolls) o.erase("duration");
    const uint64_t h = fnv64(j.dump(0));
    std::lock_guard lk(m_sigMutex);
    if (m_clipHashes.size() > 20000) m_clipHashes.clear();
    m_clipHashes[key] = ClipHash{revision, h};
    return h;
}

uint64_t Renderer::fileIdentity(const std::string& path) {
    namespace fs = std::filesystem;
    if (m_project.media.isOffline(path)) return hashKey(fnv64(path), 0x6f66666c, 0x696e65, 0);  // it shows the offline card
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    {
        std::lock_guard lk(m_sigMutex);
        auto it = m_fileIds.find(path);
        if (it != m_fileIds.end() && now - it->second.checkedMs < 2000) return it->second.id;
    }
    // Path, size and modification time: a replaced or re-exported source file sends its frames back to red.
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    const auto mt = fs::last_write_time(path, ec).time_since_epoch().count();
    const uint64_t id = hashKey(fnv64(path), ec ? 0 : size, uint64_t(mt), 0x66696c65);
    std::lock_guard lk(m_sigMutex);
    if (m_fileIds.size() > 4096) m_fileIds.clear();
    m_fileIds[path] = FileId{now, id};
    return id;
}

uint64_t Renderer::signatureAt(const Sequence& seq, Time t, int depth, int* weight, bool* cacheable) {
    uint64_t h = hashKey(kSignatureVersion, uint64_t(seq.width) << 32 | uint32_t(seq.height),
                         hashKey(floatBits(seq.background.r), floatBits(seq.background.g), floatBits(seq.background.b),
                                 floatBits(seq.background.a)),
                         timeKey(seq.frameRate.fps));
    if (depth > kMaxNestDepth) { *cacheable = false; return h; }
    auto clipPart = [&](const Clip& c, Time at) -> uint64_t {
        uint64_t ch = hashKey(clipHash(c, seq), timeKey(at - c.start), 0x636c6970, 0);
        switch (c.kind) {
        case Clip::Kind::Media:
            ch = hashKey(ch, fileIdentity(c.mediaPath), 0, 0);
            if (const Clip* held = seq.sourceOf(c)) {
                ch = hashKey(ch, clipHash(*held, seq, sourcesRevision(seq)), 0x66696c65, 0);
                for (const auto& e : held->effects) *weight += effectWeight(e->typeName());
            }
            break;
        case Clip::Kind::Linked:
            *cacheable = false;  // another document: may change at any time
            break;
        case Clip::Kind::Nested:
            if (SequencePtr ns = m_project.findSequence(c.nestedSequence)) {
                const Time nt = ns->frameRate.timeOfFrame(ns->frameRate.frameAt(c.sourceFrameTime(at, seq.frameRate.frameDuration())));
                int inner = 0;
                ch = hashKey(ch, signatureAt(*ns, nt, depth + 1, &inner, cacheable), 0, 0);
                *weight += std::max(1, inner);
            } else {
                *cacheable = false;
            }
            break;
        case Clip::Kind::Generator:
            *weight += 1;
            break;
        case Clip::Kind::Adjustment:
            break;  // no source of its own; its effect chain is weighed with the clip
        }
        for (const auto& e : c.effects) *weight += effectWeight(e->typeName());
        if (c.frameInterpolation == FrameInterpolation::OpticalFlow) *weight += 4;
        else if (c.frameInterpolation == FrameInterpolation::Blending) *weight += 1;
        return ch;
    };
    int layers = 0;
    for (const auto& track : seq.videoTracks) {
        if (track->muted) continue;
        ClipPtr clip = track->clipAt(t);
        const auto joint = track->transitionAt(t);
        const Clip *from = joint ? sideOf(joint->from) : nullptr, *to = joint ? sideOf(joint->to) : nullptr;
        if (!from && !to && (!clip || !clip->enabled || !clip->useVideo)) continue;
        ++layers;
        uint64_t lh = 0;
        if (from || to) {
            *weight += 1;
            lh = hashKey(from ? clipPart(*from, t) : 0, to ? clipPart(*to, t) : 0, joint->how->signature(), uint64_t(std::llround(joint->progress * 1e6)));
        } else {
            lh = clipPart(*clip, t);
        }
        h = hashKey(h, lh, uint64_t(layers), 0);
    }
    *weight += std::max(0, layers - 1);
    if (!seq.gradeClip().effects.empty()) h = hashKey(h, clipPart(seq.gradeClip(), t), 0x67726164, 0);
    return h;
}

uint64_t Renderer::frameSignature(const Sequence& seq, int64_t frame) {
    int weight = 0;
    bool cacheable = true;
    const uint64_t h = signatureAt(seq, seq.frameRate.timeOfFrame(frame), 0, &weight, &cacheable);
    return cacheable ? (h ? h : 1) : 0;
}

RenderState Renderer::frameState(const Sequence& seq, int64_t frame) {
    int weight = 0;
    bool cacheable = true;
    uint64_t sig = signatureAt(seq, seq.frameRate.timeOfFrame(frame), 0, &weight, &cacheable);
    if (cacheable && !sig) sig = 1;
    if (cacheable && m_project.renderCache && m_project.renderCache->contains(sig)) return RenderState::Green;
    if (weight == 0) return RenderState::None;
    // Measured on this machine (a full-size render of exactly this frame) wins over the guess: with N render
    // workers in parallel, real time needs each frame in under N frame durations.
    const auto& prof = perf::currentProfile();
    const double budgetMs = 1000.0 * seq.frameRate.frameDuration().toDouble() * std::max(1, prof.renderWorkers);
    if (cacheable) {
        std::lock_guard lk(m_sigMutex);
        auto it = m_renderMs.find(sig);
        if (it != m_renderMs.end()) return it->second > budgetMs ? RenderState::Red : RenderState::Yellow;
    }
    // The guess: how much work the frame is, against what this class of machine plays live.
    const int redAt = prof.tier == perf::Tier::Low ? 3 : prof.tier == perf::Tier::Mid ? 5 : prof.tier == perf::Tier::High ? 7 : 9;
    return weight >= redAt ? RenderState::Red : RenderState::Yellow;
}

std::vector<RenderBarSegment> Renderer::renderBar(const Sequence& seq, Time from, Time to) {
    std::vector<RenderBarSegment> out;
    const int64_t f0 = std::max<int64_t>(0, seq.frameRate.frameAt(from));
    const int64_t f1 = seq.frameRate.frameAt(to) + (seq.frameRate.timeOfFrame(seq.frameRate.frameAt(to)) < to ? 1 : 0);
    for (int64_t f = f0; f < f1; ++f) {
        const RenderState st = frameState(seq, f);
        const Time a = seq.frameRate.timeOfFrame(f), b = seq.frameRate.timeOfFrame(f + 1);
        if (!out.empty() && out.back().state == st && out.back().end == a) out.back().end = b;
        else out.push_back({a, b, st});
    }
    return out;
}

std::vector<uint64_t> Renderer::frameSignatures(const Sequence& seq, Time from, Time to) {
    std::vector<uint64_t> out;
    const int64_t f0 = std::max<int64_t>(0, seq.frameRate.frameAt(from)), f1 = seq.frameRate.frameAt(to);
    for (int64_t f = f0; f < f1; ++f)
        if (uint64_t s = frameSignature(seq, f)) out.push_back(s);
    return out;
}

} // namespace qd

#include "qd/photo/Card.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <list>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "qd/core/Log.h"
#include "qd/gpu/Gpu.h"
#include "qd/photo/Compositor.h"
#include "qd/photo/Filters.h"
#include "qd/photo/Paint.h"

namespace qd::photo::card {
namespace {

constexpr int kTile = Raster::kTile;
constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr uint32_t kColour = kTile * kTile, kGrey = kColour / 4;  // words a tile takes in the store

std::atomic<bool> g_every{false};
std::atomic<long long> g_flattened{0}, g_filtered{0}, g_refused{0};

// ---------------------------------------------------------------- the tree of layers as one list of steps
// The numbers here are those of the switch in photo_flatten.comp.
enum Op : uint32_t { Clear = 1, Copy, Load, All, Through, Over, Solid, Fade, Full, Take, Adjust, Adjusted, Lay, Ring, Down };
constexpr uint32_t kRegisters = 24, kWords = 16;

struct From {  // where a step reads: a raster, and where its (0, 0) is
    const Raster* raster;
    int x, y;
    friend bool operator==(const From&, const From&) = default;
};

// Mirrors Row in Compositor.cpp, step for step: what that does to a row, this writes down for a pixel.
class Writer {
public:
    std::vector<uint32_t> steps, tables;
    std::vector<From> sources;
    bool fits = true;  // false: something the card has no step for

    void stack(std::span<const Node> nodes, uint32_t d) {
        for (size_t i = 0; i < nodes.size() && fits;) {
            size_t end = i + 1;
            while (end < nodes.size() && nodes[end].clipped) ++end;
            const Node& base = nodes[i];
            const auto clips = nodes.subspan(i + 1, end - i - 1);
            i = end;
            if (!base.visible) continue;
            if (base.knockout != Node::Knockout::None || !base.shapes || base.blending) { fits = false; return; }
            if (!base.clipsBlendTogether && !base.adjust && base.paints.empty() && std::ranges::any_of(clips, &Node::visible)) clipAlone(base, clips, d);
            else layer(base, clips, d);
        }
    }

private:
    uint32_t m_next = 1;  // register 0 is the picture

    struct Reg {  // one of the card's registers, for as long as it is needed
        Writer& w;
        uint32_t n;
        explicit Reg(Writer& writer) : w(writer), n(writer.m_next++) { if (n >= kRegisters) { w.fits = false; n = kRegisters - 1; } }
        ~Reg() { --w.m_next; }
        Reg(const Reg&) = delete;
        Reg& operator=(const Reg&) = delete;
    };
    uint32_t* step(Op op, uint32_t d, uint32_t s = 0, uint32_t from = 0, uint32_t blend = 0, uint32_t rule = 0, uint32_t extra = 0) {
        const size_t at = steps.size();
        steps.resize(at + kWords);
        uint32_t* p = steps.data() + at;
        p[0] = op | blend << 8 | rule << 16 | extra << 24;
        p[1] = d;
        p[2] = s;
        p[3] = from;
        return p;
    }
    static uint32_t bits(float v) { return std::bit_cast<uint32_t>(v); }
    static uint32_t code(Blend b) { return static_cast<uint32_t>(b); }
    // "Fill" weakens the colour towards what changes nothing in eight modes: 0 alpha, 1 white, 2 black, 3 grey.
    static uint32_t ruleOf(const Node& n, Blend m) {
        if (n.group) return 0;
        switch (m) {
            case Blend::ColorBurn: case Blend::LinearBurn: return 1;
            case Blend::ColorDodge: case Blend::LinearDodge: case Blend::Difference: return 2;
            case Blend::VividLight: case Blend::LinearLight: case Blend::HardMix: return 3;
            default: return 0;
        }
    }
    static Blend modeOf(const Node& n) { return n.blend == Blend::PassThrough ? Blend::Normal : n.blend; }

    uint32_t source(const Raster* r, int x, int y) {
        const From f{r, x, y};
        const auto it = std::ranges::find(sources, f);
        if (it != sources.end()) return static_cast<uint32_t>(it - sources.begin());
        sources.push_back(f);
        return static_cast<uint32_t>(sources.size() - 1);
    }
    void through(const Mask& m) {
        if (!m.enabled) return;
        if (!m.raster) { fits = false; return; }
        uint32_t* p = step(Through, 0, 0, source(m.raster, m.at.x, m.at.y));
        p[4] = bits(1.0f - m.density);
        p[5] = bits(m.density / 255.0f);
    }
    void shown(const Node& n) { step(All, 0); through(n.mask); through(n.vectorMask); }

    void content(const Node& n, uint32_t d) {
        if (n.group) { step(Clear, d); stack(n.children, d); return; }
        if (n.raster) step(Load, d, 0, source(n.raster, n.at.x, n.at.y));
        else { step(Clear, d); if (n.rgba) fits = false; }
    }
    void clipOnto(uint32_t base, std::span<const Node> clips) {
        const Reg solid(*this);
        step(Copy, solid.n, base);
        step(Full, solid.n);
        for (const Node& c : clips) if (c.visible) layer(c, {}, solid.n);
        step(Take, base, solid.n);
    }

    void layer(const Node& n, std::span<const Node> clips, uint32_t d) {
        if (n.blending) { fits = false; return; }
        if (n.adjust) return adjustBelow(n, clips, d);
        const bool anyClip = n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible);
        if (!n.paints.empty()) return withPaints(n, clips, d);
        if (n.group && n.blend == Blend::PassThrough && !anyClip) return passThrough(n, d);
        const Reg own(*this);
        content(n, own.n);
        if (anyClip) clipOnto(own.n, clips);
        const Blend m = modeOf(n);
        shown(n);
        uint32_t* p = step(Over, d, own.n, 0, code(m), ruleOf(n, m));
        p[4] = bits(n.opacity);
        p[5] = bits(n.fill);
    }
    void asSolid(const Node& n, uint32_t d, uint32_t own) {
        const Blend m = modeOf(n);
        step(Solid, d, own, 0, code(m), ruleOf(n, m))[5] = bits(n.fill);
    }
    void clipAlone(const Node& base, std::span<const Node> clips, uint32_t d) {
        const Reg own(*this), after(*this);
        content(base, own.n);
        step(Copy, after.n, d);
        asSolid(base, after.n, own.n);
        for (const Node& c : clips) if (c.visible) layer(c, {}, after.n);
        shown(base);
        step(Fade, d, after.n, own.n, 0, 0, 1)[4] = bits(base.opacity);
    }
    void lay(const Paint& p, uint32_t d, float strength, bool covered = true) {
        const bool cover = covered && p.cover;
        uint32_t* s = step(Lay, d, 0, cover ? source(p.cover, p.at.x, p.at.y) : 0, code(p.blend), p.steps ? p.style : 0u, (cover ? 1u : 0u) | (p.steps ? 2u : 0u) | (p.picture ? 4u : 0u));
        s[4] = bits(p.opacity * strength);
        for (size_t i = 0; i < 3; ++i) s[5 + i] = bits(p.colour[i]);
        if (p.picture) steps[steps.size() - kWords + 12] = source(p.picture, p.at.x, p.at.y);
        if (!p.steps) return;
        s[8] = bits(p.cx); s[9] = bits(p.cy); s[10] = bits(p.ux); s[11] = bits(p.uy);
        s[12] = static_cast<uint32_t>(tables.size());
        gradients.push_back(steps.size() - kWords + 12);
        for (size_t i = 0; i <= 1024; ++i) for (const float v : p.steps[i]) tables.push_back(bits(v));
    }
    void withPaints(const Node& n, std::span<const Node> clips, uint32_t d) {
        const Reg own(*this), before(*this), within(*this);
        content(n, own.n);
        if (n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible)) clipOnto(own.n, clips);
        step(Copy, before.n, d);
        step(Copy, within.n, d);
        for (const Paint& p : n.paints) {
            if (p.place != Paint::Place::Under) continue;
            if (p.hides) {
                if (!p.cover) continue;
                const Reg ring(*this);
                step(Copy, ring.n, within.n);
                lay(p, ring.n, n.opacity, false);
                step(Ring, d, ring.n, source(p.cover, p.at.x, p.at.y));
                continue;
            }
            lay(p, d, n.opacity);
            if (p.seenThrough) lay(p, within.n, 1);
        }
        if (n.paintsAsGroup) {
            const Reg solid(*this);
            step(Copy, solid.n, own.n);
            step(Full, solid.n);
            for (const Paint& p : n.paints) if (p.place == Paint::Place::Inside) lay(p, solid.n, 1);
            step(Take, own.n, solid.n);
        }
        asSolid(n, within.n, own.n);
        if (!n.clipsBlendTogether) for (const Node& c : clips) if (c.visible) layer(c, {}, within.n);
        if (!n.paintsAsGroup) for (const Paint& p : n.paints) if (p.place == Paint::Place::Inside) lay(p, within.n, 1);
        shown(n);
        uint32_t* p = step(Down, d, within.n, before.n, code(modeOf(n)));
        p[4] = bits(n.opacity);
        p[6] = own.n;
    }
    void passThrough(const Node& n, uint32_t d) {
        const Reg after(*this);
        step(Copy, after.n, d);
        stack(n.children, after.n);
        shown(n);
        step(Fade, d, after.n)[4] = bits(n.opacity * n.fill);
    }
    void adjustBelow(const Node& n, std::span<const Node> clips, uint32_t d) {
        const Reg after(*this);
        step(Copy, after.n, d);
        const auto way = static_cast<uint32_t>(n.adjust->way());
        if (n.adjust->way() > Adjuster::Way::Map) { fits = false; return; }
        if (n.adjust->way() != Adjuster::Way::Nothing) {
            adjustments.push_back(steps.size() + 3);
            step(Adjust, after.n, 0, static_cast<uint32_t>(tables.size()), 0, 0, way);
            if (n.adjust->way() == Adjuster::Way::Table) for (const auto& t : n.adjust->tables()) for (const float v : t) tables.push_back(bits(v));
            else {
                for (const float v : n.adjust->numbers()) tables.push_back(bits(v));
                for (const float v : n.adjust->first()) tables.push_back(bits(v));
                for (const float v : n.adjust->second()) tables.push_back(bits(v));
            }
        }
        if (n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible)) clipOnto(after.n, clips);
        shown(n);
        step(Adjusted, d, after.n, 0, code(modeOf(n)))[4] = bits(n.opacity * n.fill);
    }

public:
    std::vector<size_t> gradients, adjustments;  // words that say where a table begins, counted from the tables' own start
};

// ---------------------------------------------------------------- the store: tiles of layers that are on the card
class Store {
public:
    explicit Store(gpu::DevicePtr device) : m_device(std::move(device)) {
        // As much as a driver must let a kernel see, and four times that where it does and the card has the room.
        const uint64_t have = m_device->info().memoryBytes;
        for (const size_t mb : {size_t(512), size_t(256), size_t(124)}) {
            if (mb > 124 && (have >> 20) < mb * 6) continue;
            try {
                m_buffer = m_device->createBytes(mb << 20);
                const size_t words = (mb << 20) / 4, grey = words / 6;
                m_colour.resize((words - grey) / kColour);
                m_grey.resize(grey / kGrey);
                m_greyFrom = static_cast<uint32_t>(m_colour.size() * kColour);
                return;
            } catch (const std::exception&) {
                m_buffer.reset();
            }
        }
        throw std::bad_alloc();
    }
    gpu::Texture* buffer() { return m_buffer.get(); }
    // A new run: what it asks for from here on stays until the next.
    void begin() {
        ++m_run;
        // What nobody asked for in a while is let go: its owners are the pixels of a layer, perhaps of a closed document.
        for (auto* v : {&m_colour, &m_grey})
            for (Slot& s : *v)
                if (s.run && s.run + 48 < m_run) { (v == &m_colour ? m_knownColour : m_knownGrey).erase(s.key); s = {}; }
    }

    // Where the 256 x 256 pixels of `from` under tile (tx, ty) of the picture are, and what stands for them when there
    // are none. Nothing, when the store is full of what this run already asked for.
    std::optional<uint32_t> place(const From& from, int tx, int ty, int level) {
        const Rect r{tx * kTile - from.x, ty * kTile - from.y, kTile, kTile};
        std::vector<std::shared_ptr<const void>> owners;
        from.raster->owners(r, level, owners);
        if (owners.empty()) return kNone;
        const bool grey = from.raster->channels() == 1;
        // Where the pixels lie among their owners' decides it, and which those are.
        const int size = kTile >> level;
        uint64_t key = 1469598103934665603ull;
        const auto add = [&](uint64_t v) { key = (key ^ v) * 1099511628211ull; key ^= key >> 29; };
        add(static_cast<uint64_t>(level) << 1 | static_cast<uint64_t>(grey));
        add(static_cast<uint64_t>(static_cast<uint32_t>(r.x - floorDiv(r.x, size) * size)) << 32 | static_cast<uint32_t>(r.y - floorDiv(r.y, size) * size));
        for (int y = floorDiv(r.y, size); y <= floorDiv(r.bottom() - 1, size); ++y)
            for (int x = floorDiv(r.x, size); x <= floorDiv(r.right() - 1, size); ++x) add(from.raster->has(x, y) ? 1 : 0);
        add(from.raster->outside());
        for (const auto& o : owners) add(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(o.get())));
        auto& slots = grey ? m_grey : m_colour;
        auto& known = grey ? m_knownGrey : m_knownColour;
        const auto where = [&](uint32_t i) { return grey ? m_greyFrom + i * kGrey : i * kColour; };
        if (const auto it = known.find(key); it != known.end() && slots[it->second].owners == owners) {
            slots[it->second].run = m_run;
            return where(it->second);
        }
        // The one that nobody asked for the longest.
        uint32_t take = kNone;
        for (uint32_t i = 0; i < slots.size(); ++i)
            if (slots[i].run != m_run && (take == kNone || slots[i].run < slots[take].run)) { take = i; if (!slots[i].run) break; }
        if (take == kNone) return std::nullopt;
        Slot& s = slots[take];
        if (s.run) { if (const auto it = known.find(s.key); it != known.end() && it->second == take) known.erase(it); }
        s = {m_run, key, std::move(owners)};
        known[key] = take;
        const size_t bytes = static_cast<size_t>(kTile) * kTile * (grey ? 1 : 4), at = m_fresh.size();
        m_fresh.resize(at + bytes);
        for (int y = 0; y < kTile; ++y) from.raster->readRow(r.x, r.y + y, kTile, m_fresh.data() + at + static_cast<size_t>(y) * kTile * (grey ? 1 : 4), level);
        m_puts.push_back({where(take), static_cast<uint32_t>(at / 4), static_cast<uint32_t>(bytes / 4)});
        return where(take);
    }
    // Sends what is new.
    void send() {
        if (m_puts.empty()) return;
        const gpu::TexturePtr up = m_device->uploadBytes(m_fresh.data(), m_fresh.size());
        for (const Put& p : m_puts) {
            gpu::Dispatch d;
            d.kernel = "photo_put";
            d.textures = {m_buffer.get(), up.get()};
            d.params = &p;
            d.paramsSize = sizeof p;
            d.groupsX = static_cast<int>(p.count / 256);
            m_device->dispatch(d);
        }
        m_puts.clear();
        m_fresh.clear();
        if (m_fresh.capacity() > (size_t(64) << 20)) m_fresh.shrink_to_fit();
    }
    // Something went wrong half way: nothing in it is to be believed.
    void forget() {
        m_puts.clear();
        m_fresh.clear();
        m_knownColour.clear();
        m_knownGrey.clear();
        for (auto* v : {&m_colour, &m_grey}) for (Slot& s : *v) s = {};
    }

private:
    struct Slot { uint64_t run = 0, key = 0; std::vector<std::shared_ptr<const void>> owners; };
    struct Put { uint32_t to, from, count; };
    gpu::DevicePtr m_device;
    gpu::TexturePtr m_buffer;
    std::vector<Slot> m_colour, m_grey;
    std::unordered_map<uint64_t, uint32_t> m_knownColour, m_knownGrey;
    uint32_t m_greyFrom = 0;
    uint64_t m_run = 0;
    std::vector<uint8_t> m_fresh;
    std::vector<Put> m_puts;
};

struct Card {
    std::mutex mutex;
    gpu::DevicePtr device;
    std::unique_ptr<Store> store;
    bool gone = false;  // it was lost, or never had the room: the processor from then on
};
Card& card() {
    static Card c;
    return c;
}
// With the lock held. The device, when it may be asked.
gpu::Device* ready(Card& c) {
    if (c.gone) return nullptr;
    if (!c.device) c.device = gpu::defaultDeviceIfReady();
    if (!c.device || (c.device->info().software && !everyJob())) return nullptr;  // a card drawn by the processor is no help to it
    if (c.device->lost()) { c.gone = true; return nullptr; }
    return c.device.get();
}
void failed(Card& c, const std::exception& e) {
    ++g_refused;
    QD_WARN("photo: the graphics card could not do it, the processor goes on: {}", e.what());
    if (c.store) c.store->forget();
    if (!c.device || c.device->lost()) c.gone = true;
}

bool flattenOn(const std::vector<Node>& nodes, std::span<const Piece> pieces, int level) {
    int64_t pixels = 0;
    for (const Piece& p : pieces) pixels += static_cast<int64_t>(p.area.w) * p.area.h;
    // A dab of the brush is quicker done than sent.
    if (!everyJob() && pixels * static_cast<int64_t>(std::max<size_t>(1, nodes.size())) < 400000) return false;
    Card& c = card();
    const std::unique_lock lock(c.mutex, std::try_to_lock);
    if (!lock) return false;
    gpu::Device* const device = ready(c);
    if (!device) return false;
    Writer w;
    w.stack(nodes, 0);
    if (!w.fits || w.steps.size() / kWords > 4000) { ++g_refused; return false; }
    for (const Piece& p : pieces) if (p.area.empty() || floorDiv(p.area.x, kTile) != floorDiv(p.area.right() - 1, kTile) || floorDiv(p.area.y, kTile) != floorDiv(p.area.bottom() - 1, kTile)) return false;
    try {
        if (!c.store) c.store = std::make_unique<Store>(c.device);
        const size_t sources = std::max<size_t>(1, w.sources.size());
        for (const size_t at : w.gradients) w.steps[at] += static_cast<uint32_t>(w.steps.size());
        for (const size_t at : w.adjustments) w.steps[at] += static_cast<uint32_t>(w.steps.size());
        // As many pieces at once as the store holds the tiles of.
        for (size_t from = 0; from < pieces.size();) {
            c.store->begin();
            std::vector<uint32_t> program(w.steps);
            program.insert(program.end(), w.tables.begin(), w.tables.end());
            const size_t table = program.size();
            size_t to = from, words = 0;
            for (; to < pieces.size(); ++to) {
                const int tx = floorDiv(pieces[to].area.x, kTile), ty = floorDiv(pieces[to].area.y, kTile);
                std::vector<uint32_t> row;
                for (const From& f : w.sources) {
                    const auto at = c.store->place(f, tx, ty, level);
                    if (!at) break;
                    row.push_back(*at);
                    row.push_back(f.raster->channels() == 1 ? f.raster->outside() : 0u);
                }
                if (row.size() != w.sources.size() * 2) break;
                row.resize(sources * 2);
                program.insert(program.end(), row.begin(), row.end());
                words += static_cast<size_t>(pieces[to].area.w) * pieces[to].area.h;
            }
            if (to == from) { ++g_refused; c.store->forget(); return false; }  // one tile alone has more layers than fit
            c.store->send();
            const gpu::TexturePtr steps = device->uploadBytes(program.data(), program.size() * 4), out = device->createBytes(words * 4);
            struct { int32_t w, h, x0, y0, tx, ty; uint32_t out0, steps, sources; } push{};
            uint32_t at = 0;
            for (size_t i = from; i < to; ++i) {
                const Rect& r = pieces[i].area;
                push = {r.w, r.h, r.x, r.y, floorDiv(r.x, kTile) * kTile, floorDiv(r.y, kTile) * kTile, at, static_cast<uint32_t>(w.steps.size() / kWords), static_cast<uint32_t>(table + (i - from) * sources * 2)};
                gpu::Dispatch d;
                d.kernel = "photo_flatten";
                d.textures = {out.get(), c.store->buffer(), steps.get()};
                d.params = &push;
                d.paramsSize = sizeof push;
                d.groupsX = (r.w + 15) / 16;
                d.groupsY = (r.h + 15) / 16;
                device->dispatch(d);
                at += static_cast<uint32_t>(r.w) * static_cast<uint32_t>(r.h);
            }
            device->downloadBytes(*out, words * 4, [&](const uint8_t* p) {
                for (size_t i = from; i < to; ++i) {
                    const size_t bytes = static_cast<size_t>(pieces[i].area.w) * pieces[i].area.h * 4;
                    std::memcpy(pieces[i].out, p, bytes);
                    p += bytes;
                }
            });
            from = to;
        }
        ++g_flattened;
        return true;
    } catch (const std::exception& e) {
        failed(c, e);
        return false;
    }
}

// ---------------------------------------------------------------- filters
constexpr size_t kMost = size_t(120) << 20;  // in one buffer, which every driver allows

// `area` blurred by a running mean taken so many times, from `in` whose edge goes on. In bands, so that no buffer is too large.
void means(gpu::Device& device, const Source& in, const Rect& area, Mean mean, int times, std::span<uint8_t> out) {
    const bool box = times == 1;
    const int pad = times * (mean.r + 1);
    const int wide = area.w + 2 * pad, room = static_cast<int>(kMost / (static_cast<size_t>(wide) * 16)) - 2 * pad;
    if (room < 16) throw gpu::DeviceError("the blur is too wide for one buffer");
    for (int y0 = 0; y0 < area.h; y0 += room) {
        const int rows = std::min(room, area.h - y0), high = rows + 2 * pad;
        const size_t pixels = static_cast<size_t>(wide) * high;
        const gpu::TexturePtr first = device.uploadFilled(pixels * 4, [&](uint8_t* to) {
            for (int y = 0; y < high; ++y) {
                // A row of the picture with its first and last pixel drawn out.
                const int sy = std::clamp(area.y + y0 - pad + y, in.have.y, in.have.bottom() - 1), x0 = area.x - pad, l = std::clamp(in.have.x - x0, 0, wide), r = std::clamp(in.have.right() - x0, l, wide);
                for (int x = 0; x < l; ++x, to += 4) std::memcpy(to, in.at(in.have.x, sy), 4);
                if (r > l) std::memcpy(to, in.at(x0 + l, sy), static_cast<size_t>(r - l) * 4);
                to += static_cast<size_t>(r - l) * 4;
                for (int x = r; x < wide; ++x, to += 4) std::memcpy(to, in.at(in.have.right() - 1, sy), 4);
            }
        });
        gpu::TexturePtr a = device.createBytes(pixels * 16), b = device.createBytes(pixels * 16);
        const auto pass = [&](int op, gpu::Texture& to, gpu::Texture& from) {
            const struct { int32_t w, h, op, r, box; float edge; } push{wide, high, op, mean.r, box ? 1 : 0, mean.edge};
            gpu::Dispatch d;
            d.kernel = "photo_blur";
            d.textures = {&to, &from, first.get()};
            d.params = &push;
            d.paramsSize = sizeof push;
            d.groupsX = ((op == 2 ? wide : high) + 63) / 64;
            device.dispatch(d);
        };
        pass(0, *a, *first);
        for (int i = 0; i < times; ++i) {
            pass(1, *b, *a);
            pass(2, *a, *b);
        }
        const gpu::TexturePtr done = device.createBytes(pixels * 4);
        pass(3, *done, *a);
        device.downloadBytes(*done, pixels * 4, [&](const uint8_t* p) {
            for (int y = 0; y < rows; ++y) std::memcpy(out.data() + static_cast<size_t>(y0 + y) * area.w * 4, p + (static_cast<size_t>(y + pad) * wide + pad) * 4, static_cast<size_t>(area.w) * 4);
        });
    }
}

struct Gather { int32_t hx, hy, hw, hh, ax, ay, aw, ah, row0, rows, op; uint32_t seed; std::array<float, 16> p; };
void gather(gpu::Device& device, const Source& in, const Rect& area, Gather push, double work, std::span<const uint8_t> second, std::span<uint8_t> out) {
    if (in.rgba.size() > kMost || out.size() > kMost) throw gpu::DeviceError("the layer is larger than one buffer");
    const gpu::TexturePtr src = device.uploadBytes(in.rgba.data(), in.rgba.size()), done = device.createBytes(out.size());
    const gpu::TexturePtr with = second.empty() ? nullptr : device.uploadBytes(second.data(), second.size());
    push.hx = in.have.x; push.hy = in.have.y; push.hw = in.have.w; push.hh = in.have.h;
    push.ax = area.x; push.ay = area.y; push.aw = area.w; push.ah = area.h;
    // Windows takes a card away from who keeps it for two seconds, so a long piece of work goes in many short ones:
    // `work` is how many pixels one pixel looks at.
    const int band = std::max(8, static_cast<int>(std::min<double>(area.h, 6e8 / (std::max(1.0, work) * area.w))) / 8 * 8);
    for (int y = 0; y < area.h; y += band) {
        push.row0 = y;
        push.rows = std::min(band, area.h - y);
        gpu::Dispatch d;
        d.kernel = "photo_gather";
        d.textures = {done.get(), src.get(), with.get()};
        d.params = &push;
        d.paramsSize = sizeof push;
        d.groupsX = (area.w + 7) / 8;
        d.groupsY = (push.rows + 7) / 8;
        device.dispatch(d);
        device.finish();
    }
    device.downloadBytes(*done, out.size(), [&](const uint8_t* p) { std::memcpy(out.data(), p, out.size()); });
}

bool filterOn(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out) {
    const std::string& t = f.type;
    const auto n = [&](const char* k) { return static_cast<float>(f.number(k)); };
    constexpr float kPi = std::numbers::pi_v<float>;
    const bool smart = t == "smart" && f.word("mode") == "normal";
    if (t != "gaussian" && t != "highPass" && t != "box" && t != "motion" && t != "radial" && t != "surface" && t != "halftone" && !smart) return false;
    if (r.empty() || in.have.empty() || (!everyJob() && static_cast<int64_t>(r.w) * r.h < 200000)) return false;
    Card& c = card();
    const std::lock_guard lock(c.mutex);
    gpu::Device* const device = ready(c);
    if (!device) return false;
    try {
        const double pixels = static_cast<double>(r.w) * r.h;
        if (t == "gaussian" || t == "highPass") {
            const float radius = n("radius");
            if (radius * 3 > 2990 || radius < kFineBlur) return false;  // the small ones are quick, and made another way
            means(*device, in, r, meanOf(radius), 3, out);
            if (t == "highPass")
                for (int y = 0; y < r.h; ++y)
                    for (int x = 0; x < r.w; ++x) {
                        uint8_t* o = out.data() + (static_cast<size_t>(y) * r.w + x) * 4;
                        const uint8_t* p = in.at(r.x + x, r.y + y);
                        for (size_t k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(std::clamp(128.0f + p[k] - o[k], 0.0f, 255.0f) + 0.5f);
                        o[3] = p[3];
                    }
        } else if (t == "box") {
            means(*device, in, r, {static_cast<int>(std::lround(n("radius"))), 0}, 1, out);
        } else if (t == "motion") {
            const float a = n("angle") * kPi / 180, far = n("distance");
            const int count = std::clamp(static_cast<int>(std::ceil(far)) + 1, 2, 401);
            Gather g{};
            g.p = {static_cast<float>(count), std::cos(a), -std::sin(a), far, std::fabs(std::cos(a)) < 1e-3f || std::fabs(std::sin(a)) < 1e-3f ? 1.0f : 0.0f};
            gather(*device, in, r, g, count * 4.0, {}, out);
        } else if (t == "radial") {
            const float amount = n("amount");
            const bool spin = f.word("method") == "spin", draft = f.word("quality") == "draft";
            const int most = draft ? 12 : f.word("quality") == "best" ? 512 : 48;
            Gather g{};
            g.op = 1;
            g.seed = f.seed;
            g.p = {r.x + n("x") / 100 * r.w, r.y + n("y") / 100 * r.h, spin ? amount * kPi / 180 : amount / 200, static_cast<float>(most), spin ? 1.0f : 0.0f, draft ? 1.0f : 0.0f};
            gather(*device, in, r, g, most * 8.0, {}, out);
        } else if (t == "halftone") {
            const float cell = n("radius") * std::numbers::sqrt2_v<float>;
            std::vector<uint8_t> soft(out.size());
            means(*device, in, r, {std::max(1, static_cast<int>(cell * 0.75f)), 0}, 1, soft);
            Gather g{};
            g.op = 3;
            g.p[0] = cell;
            for (size_t i = 0; i < 3; ++i) {
                const float a = n(i == 0 ? "angle1" : i == 1 ? "angle2" : "angle3") * kPi / 180;
                g.p[1 + i * 2] = std::cos(a);
                g.p[2 + i * 2] = std::sin(a);
            }
            gather(*device, in, r, g, 120, soft, out);
        } else {
            // Its cost grows with the square of the radius, where the processor's running counts do not: past this the
            // processor is no slower.
            const int radius = static_cast<int>(std::lround(n("radius")));
            const double look = smart ? 289 : (2.0 * radius + 1) * (2.0 * radius + 1);
            if (!everyJob() && ((radius > 40 && !smart) || pixels * look > 4e10)) return false;
            Gather g{};
            g.op = 2;
            g.p = {static_cast<float>(radius), n("threshold") * (smart ? 2.55f : 2.5f), smart ? 1.0f : 0.0f};
            gather(*device, in, r, g, look, {}, out);
        }
        ++g_filtered;
        return true;
    } catch (const std::exception& e) {
        failed(c, e);
        return false;
    }
}

constexpr Helper kHelper{flattenOn, filterOn};

} // namespace

void use(bool on) { setHelper(on ? &kHelper : nullptr); }
bool inUse() {
    if (!helper()) return false;
    Card& c = card();
    const std::unique_lock lock(c.mutex, std::try_to_lock);
    return !lock || ready(c);
}
bool everyJob() { return g_every.load(std::memory_order_relaxed); }
void setEveryJob(bool on) { g_every = on; }
Work done() { return {g_flattened.load(), g_filtered.load(), g_refused.load()}; }

} // namespace qd::photo::card

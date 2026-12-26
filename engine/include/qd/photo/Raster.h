#pragma once
// Draft Core engine - the pixels of a photo layer, mask or selection: a plane without edges, kept in 256 x 256 tiles.
//
// Copying a raster copies pointers; writing to one copies only the tiles it touches. That is what makes the history
// cheap (a brush stroke on a 24-megapixel layer keeps the few tiles it painted, not the layer) and what lets a stroke
// run past the edge of the layer without anything being resized. An empty tile costs nothing.
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace qd::photo {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    constexpr int right() const noexcept { return x + w; }
    constexpr int bottom() const noexcept { return y + h; }
    constexpr bool empty() const noexcept { return w <= 0 || h <= 0; }
    friend constexpr bool operator==(const Rect&, const Rect&) = default;
};
Rect intersect(const Rect& a, const Rect& b) noexcept;
Rect unite(const Rect& a, const Rect& b) noexcept;  // an empty one adds nothing

constexpr int floorDiv(int a, int b) noexcept { return a >= 0 ? a / b : -((-a + b - 1) / b); }

class Raster {
public:
    static constexpr int kTile = 256;
    static constexpr int kLevels = 6;  // 1/2 .. 1/64

    // 4 channels: straight RGBA, transparent outside. 1 channel: grey, `outside` where nothing was ever written.
    explicit Raster(int channels = 4, uint8_t outside = 0) noexcept : m_channels(channels), m_outside(outside) {}

    int channels() const noexcept { return m_channels; }
    uint8_t outside() const noexcept { return m_outside; }
    bool empty() const noexcept { return m_tiles.empty(); }
    size_t tileCount() const noexcept { return m_tiles.size(); }

    // `width` pixels from (x, y). False when every one of them is "outside" (they are written all the same).
    // With a level, x and y count pixels of the picture halved that many times.
    bool readRow(int x, int y, int width, uint8_t* out, int level = 0) const;
    void read(const Rect& r, uint8_t* out) const;  // r.w * channels bytes a row
    std::vector<uint8_t> read(const Rect& r) const;
    void write(const Rect& r, const uint8_t* in);

    // Calls fn(part, pixels, stride) for every tile r touches; part is in raster pixels and pixels points at its
    // first one. The tile is this raster's own by then. Tiles are visited one after another.
    template <typename Fn>
    void edit(const Rect& r, Fn&& fn) {
        if (r.empty()) return;
        for (int ty = floorDiv(r.y, kTile); ty <= floorDiv(r.bottom() - 1, kTile); ++ty)
            for (int tx = floorDiv(r.x, kTile); tx <= floorDiv(r.right() - 1, kTile); ++tx) {
                const Rect whole{tx * kTile, ty * kTile, kTile, kTile}, part = intersect(whole, r);
                uint8_t* p = own(tx, ty);
                fn(part, p + (static_cast<size_t>(part.y - whole.y) * kTile + (part.x - whole.x)) * m_channels,
                   kTile * m_channels);
            }
    }

    void fill(const Rect& r, std::span<const uint8_t> value);  // one pixel's bytes
    // What holds the pixels of `r` (at the level): the same owners mean the same pixels, for as long as they are held.
    void owners(const Rect& r, int level, std::vector<std::shared_ptr<const void>>& into) const;
    bool has(int tx, int ty) const { return m_tiles.contains({ty, tx}); }  // a tile of the full size
    void prune();        // drops tiles that hold nothing but "outside"
    Rect tiles() const;  // the rectangle all tiles cover
    Rect inked() const;  // tight: alpha above zero, or grey that differs from "outside"

    // Every tile, for saving: (tile x, tile y) and kTile * kTile * channels bytes.
    template <typename Fn>
    void eachTile(Fn&& fn) const {
        for (const auto& [key, tile] : m_tiles) fn(key.second, key.first, std::span<const uint8_t>(tile->pixels));
    }
    void setTile(int tx, int ty, std::span<const uint8_t> pixels);

private:
    // Half, quarter ... size copies of a tile, made the first time a zoomed-out view asks. Readers on several threads
    // may race to make them: one wins and the others' are dropped, and all are the same.
    struct Tile {
        explicit Tile(std::vector<uint8_t> p) : pixels(std::move(p)) {}
        ~Tile() { delete small.load(std::memory_order_relaxed); }
        Tile(const Tile&) = delete;
        Tile& operator=(const Tile&) = delete;
        const uint8_t* at(int level, int channels) const;
        std::vector<uint8_t> pixels;
        mutable std::atomic<const std::vector<uint8_t>*> small{nullptr};
    };
    using Key = std::pair<int, int>;  // (ty, tx): rows of tiles stay together

    uint8_t* own(int tx, int ty);  // this raster's own copy of a tile, made if missing
    bool isOutside(std::span<const uint8_t> pixels) const;

    int m_channels;
    uint8_t m_outside;
    std::map<Key, std::shared_ptr<Tile>> m_tiles;
};

} // namespace qd::photo

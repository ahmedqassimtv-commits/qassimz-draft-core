#include "qd/photo/Raster.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

namespace qd::photo {

Rect intersect(const Rect& a, const Rect& b) noexcept {
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    const Rect r{x, y, std::min(a.right(), b.right()) - x, std::min(a.bottom(), b.bottom()) - y};
    return r.empty() ? Rect{} : r;
}

Rect unite(const Rect& a, const Rect& b) noexcept {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.right(), b.right()) - x, std::max(a.bottom(), b.bottom()) - y};
}

const uint8_t* Raster::Tile::at(int level, int channels) const {
    if (level <= 0) return pixels.data();
    const std::vector<uint8_t>* made = small.load(std::memory_order_acquire);
    if (!made) {
        auto all = std::make_unique<std::vector<uint8_t>>();
        size_t total = 0;
        for (int l = 1; l <= kLevels; ++l) total += static_cast<size_t>(kTile >> l) * (kTile >> l) * channels;
        all->resize(total);
        const uint8_t* from = pixels.data();
        uint8_t* to = all->data();
        for (int l = 1; l <= kLevels; ++l) {
            const int n = kTile >> l, wide = n * 2;
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    const uint8_t* a = from + (static_cast<size_t>(y) * 2 * wide + static_cast<size_t>(x) * 2) * channels;
                    const uint8_t* q[4] = {a, a + channels, a + static_cast<size_t>(wide) * channels,
                                           a + (static_cast<size_t>(wide) + 1) * channels};
                    uint8_t* o = to + (static_cast<size_t>(y) * n + x) * channels;
                    if (channels == 1) {
                        o[0] = static_cast<uint8_t>((q[0][0] + q[1][0] + q[2][0] + q[3][0] + 2) / 4);
                        continue;
                    }
                    const int cover = q[0][3] + q[1][3] + q[2][3] + q[3][3];  // colour counts as much as it covers
                    for (int c = 0; c < 3; ++c) {
                        const int sum = q[0][c] * q[0][3] + q[1][c] * q[1][3] + q[2][c] * q[2][3] + q[3][c] * q[3][3];
                        o[c] = cover ? static_cast<uint8_t>((sum + cover / 2) / cover) : uint8_t{0};
                    }
                    o[3] = static_cast<uint8_t>((cover + 2) / 4);
                }
            from = to;
            to += static_cast<size_t>(n) * n * channels;
        }
        const std::vector<uint8_t>* expected = nullptr;
        if (small.compare_exchange_strong(expected, all.get(), std::memory_order_acq_rel)) made = all.release();
        else made = expected;
    }
    size_t skip = 0;
    for (int l = 1; l < level; ++l) skip += static_cast<size_t>(kTile >> l) * (kTile >> l) * channels;
    return made->data() + skip;
}

bool Raster::readRow(int x, int y, int width, uint8_t* out, int level) const {
    const int size = kTile >> level, ty = floorDiv(y, size), inTile = y - ty * size;
    bool any = false;
    for (int done = 0; done < width;) {
        const int px = x + done, tx = floorDiv(px, size), from = px - tx * size, n = std::min(size - from, width - done);
        const auto it = m_tiles.find({ty, tx});
        uint8_t* to = out + static_cast<size_t>(done) * m_channels;
        if (it == m_tiles.end()) {
            std::memset(to, m_channels == 1 ? m_outside : 0, static_cast<size_t>(n) * m_channels);
        } else {
            std::memcpy(to, it->second->at(level, m_channels) + (static_cast<size_t>(inTile) * size + from) * m_channels,
                        static_cast<size_t>(n) * m_channels);
            any = true;
        }
        done += n;
    }
    return any;
}

void Raster::owners(const Rect& r, int level, std::vector<std::shared_ptr<const void>>& into) const {
    if (r.empty()) return;
    const int size = kTile >> level, x0 = floorDiv(r.x, size), x1 = floorDiv(r.right() - 1, size), y0 = floorDiv(r.y, size), y1 = floorDiv(r.bottom() - 1, size);
    for (int ty = y0; ty <= y1; ++ty)
        for (auto it = m_tiles.lower_bound({ty, x0}); it != m_tiles.end() && it->first.first == ty && it->first.second <= x1; ++it) into.push_back(it->second);
}

void Raster::read(const Rect& r, uint8_t* out) const {
    for (int y = 0; y < r.h; ++y) readRow(r.x, r.y + y, r.w, out + static_cast<size_t>(y) * r.w * m_channels);
}

std::vector<uint8_t> Raster::read(const Rect& r) const {
    if (r.empty()) return {};
    std::vector<uint8_t> out(static_cast<size_t>(r.w) * r.h * m_channels);
    read(r, out.data());
    return out;
}

void Raster::write(const Rect& r, const uint8_t* in) {
    edit(r, [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y)
            std::memcpy(p + static_cast<size_t>(y) * stride,
                        in + (static_cast<size_t>(part.y - r.y + y) * r.w + (part.x - r.x)) * m_channels,
                        static_cast<size_t>(part.w) * m_channels);
    });
}

void Raster::fill(const Rect& r, std::span<const uint8_t> value) {
    edit(r, [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y)
            for (int x = 0; x < part.w; ++x) std::memcpy(p + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * m_channels, value.data(), static_cast<size_t>(m_channels));
    });
}

uint8_t* Raster::own(int tx, int ty) {
    auto& slot = m_tiles[{ty, tx}];
    if (!slot) {
        slot = std::make_shared<Tile>(std::vector<uint8_t>(static_cast<size_t>(kTile) * kTile * m_channels, m_channels == 1 ? m_outside : uint8_t{0}));
    } else if (slot.use_count() > 1 || slot->small.load(std::memory_order_acquire)) {
        slot = std::make_shared<Tile>(slot->pixels);
    } else {
        std::atomic_thread_fence(std::memory_order_acquire);  // the last other holder may have been a save on another thread
    }
    return slot->pixels.data();
}

void Raster::setTile(int tx, int ty, std::span<const uint8_t> pixels) {
    m_tiles[{ty, tx}] = std::make_shared<Tile>(std::vector<uint8_t>(pixels.begin(), pixels.end()));
}

bool Raster::isOutside(std::span<const uint8_t> pixels) const {
    if (m_channels == 1) return std::ranges::all_of(pixels, [this](uint8_t v) { return v == m_outside; });
    for (size_t i = 3; i < pixels.size(); i += 4)
        if (pixels[i]) return false;
    return true;
}

void Raster::prune() {
    std::erase_if(m_tiles, [this](const auto& e) { return isOutside(e.second->pixels); });
}

Rect Raster::tiles() const {
    Rect r;
    for (const auto& [key, tile] : m_tiles) r = unite(r, {key.second * kTile, key.first * kTile, kTile, kTile});
    return r;
}

Rect Raster::inked() const {
    Rect r;
    for (const auto& [key, tile] : m_tiles) {
        const Rect whole{key.second * kTile, key.first * kTile, kTile, kTile};
        if (intersect(whole, r) == whole) continue;  // already inside: it cannot make the answer larger
        const uint8_t* p = tile->pixels.data() + (m_channels == 4 ? 3 : 0);
        const uint8_t none = m_channels == 4 ? uint8_t{0} : m_outside;
        int l = kTile, t = kTile, right = -1, b = -1;
        for (int y = 0; y < kTile; ++y)
            for (int x = 0; x < kTile; ++x, p += m_channels)
                if (*p != none) {
                    l = std::min(l, x);
                    right = std::max(right, x);
                    t = std::min(t, y);
                    b = y;
                }
        if (right >= 0) r = unite(r, {whole.x + l, whole.y + t, right - l + 1, b - t + 1});
    }
    return r;
}

} // namespace qd::photo

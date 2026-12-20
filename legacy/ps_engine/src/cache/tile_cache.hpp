#pragma once

#include <cstdint>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ps {

struct TileKey {
    uint64_t layerId = 0;
    int tileX = 0;
    int tileY = 0;
    bool operator==(const TileKey& o) const {
        return layerId == o.layerId && tileX == o.tileX && tileY == o.tileY;
    }
};

struct TileKeyHash {
    size_t operator()(const TileKey& k) const {
        return std::hash<uint64_t>{}(k.layerId ^ (static_cast<uint64_t>(k.tileX) << 20) ^ (static_cast<uint64_t>(k.tileY) << 40));
    }
};

class TileCache {
public:
    explicit TileCache(size_t maxBytes = 256ull * 1024 * 1024, std::string spillDir = "");

    bool get(const TileKey& key, std::vector<float>& outRgba);
    void put(const TileKey& key, const std::vector<float>& rgba);
    void invalidateLayer(uint64_t layerId);
    void clear();

    size_t currentBytes() const;
    size_t tileCount() const;

private:
    std::string spillPathFor(const TileKey& key) const;

    size_t maxBytes_;
    size_t currentBytes_ = 0;
    std::string spillDir_;
    mutable std::mutex mutex_;
    std::list<TileKey> lru_;
    std::unordered_map<TileKey, std::pair<std::vector<float>, std::list<TileKey>::iterator>, TileKeyHash> map_;
};

} // namespace ps

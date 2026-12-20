#include "cache/tile_cache.hpp"

#include <algorithm>
#include <fstream>

namespace ps {

TileCache::TileCache(size_t maxBytes, std::string spillDir)
    : maxBytes_(std::max<size_t>(1024 * 1024, maxBytes)), spillDir_(std::move(spillDir)) {}

std::string TileCache::spillPathFor(const TileKey& k) const {
    return spillDir_ + "/tile_" + std::to_string(k.layerId) + "_" + std::to_string(k.tileX) + "_" + std::to_string(k.tileY) + ".bin";
}

bool TileCache::get(const TileKey& key, std::vector<float>& outRgba) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto it = map_.find(key);
    if (it != map_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second.second);
        outRgba = it->second.first;
        return true;
    }
    if (!spillDir_.empty()) {
        std::ifstream ifs(spillPathFor(key), std::ios::binary);
        if (ifs) {
            uint64_t count = 0;
            ifs.read(reinterpret_cast<char*>(&count), sizeof(count));
            if (count > 0 && count < (1ull << 24)) {
                outRgba.resize(static_cast<size_t>(count));
                ifs.read(reinterpret_cast<char*>(outRgba.data()), static_cast<std::streamsize>(count * sizeof(float)));
                return true;
            }
        }
    }
    return false;
}

void TileCache::put(const TileKey& key, const std::vector<float>& rgba) {
    std::lock_guard<std::mutex> lk(mutex_);
    size_t bytes = rgba.size() * sizeof(float);
    auto it = map_.find(key);
    if (it != map_.end()) {
        currentBytes_ -= it->second.first.size() * sizeof(float);
        it->second.first = rgba;
        currentBytes_ += bytes;
        lru_.splice(lru_.begin(), lru_, it->second.second);
        return;
    }
    while (currentBytes_ + bytes > maxBytes_ && !lru_.empty()) {
        TileKey evict = lru_.back();
        lru_.pop_back();
        auto eit = map_.find(evict);
        if (eit != map_.end()) {
            if (!spillDir_.empty()) {
                std::ofstream ofs(spillPathFor(evict), std::ios::binary);
                if (ofs) {
                    uint64_t cnt = eit->second.first.size();
                    ofs.write(reinterpret_cast<const char*>(&cnt), sizeof(cnt));
                    ofs.write(reinterpret_cast<const char*>(eit->second.first.data()), static_cast<std::streamsize>(cnt * sizeof(float)));
                }
            }
            currentBytes_ -= eit->second.first.size() * sizeof(float);
            map_.erase(eit);
        }
    }
    lru_.push_front(key);
    map_[key] = {rgba, lru_.begin()};
    currentBytes_ += bytes;
}

void TileCache::invalidateLayer(uint64_t layerId) {
    std::lock_guard<std::mutex> lk(mutex_);
    for (auto it = lru_.begin(); it != lru_.end();) {
        if (it->layerId == layerId) {
            auto mit = map_.find(*it);
            if (mit != map_.end()) {
                currentBytes_ -= mit->second.first.size() * sizeof(float);
                map_.erase(mit);
            }
            it = lru_.erase(it);
        } else {
            ++it;
        }
    }
}

void TileCache::clear() {
    std::lock_guard<std::mutex> lk(mutex_);
    map_.clear();
    lru_.clear();
    currentBytes_ = 0;
}

size_t TileCache::currentBytes() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return currentBytes_;
}

size_t TileCache::tileCount() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return map_.size();
}

} // namespace ps

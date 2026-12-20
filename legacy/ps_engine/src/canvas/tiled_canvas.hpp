#pragma once

#include "color/color_engine.hpp"
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ps {

// Memory-aware 256x256 sparse tiled RGBA32F pixel buffer (supports very large documents)
class TiledCanvas {
public:
    static constexpr int kTileSize = 256;

    TiledCanvas() = default;
    TiledCanvas(int width, int height, ColorRGBA fill = ColorRGBA{0, 0, 0, 0});

    int width() const { return width_; }
    int height() const { return height_; }
    bool empty() const { return width_ <= 0 || height_ <= 0; }

    ColorRGBA getPixel(int x, int y) const;
    void setPixel(int x, int y, const ColorRGBA& c);
    ColorRGBA sampleBilinear(float x, float y, bool clampEdge = false) const;

    void fill(const ColorRGBA& c);
    void resizeNearest(int newW, int newH);
    void resizeBilinear(int newW, int newH);
    void crop(int x, int y, int newW, int newH);

    // Conversion to/from flat buffers (8-bit, 16-bit, 32-bit float)
    std::vector<uint8_t> toRGBA8() const;
    std::vector<uint16_t> toRGBA16() const;
    void fromRGBA8(int w, int h, const uint8_t* data);
    void fromRGBA16(int w, int h, const uint16_t* data);

    size_t allocatedTileCount() const { return tiles_.size(); }

private:
    static uint64_t tileKey(int tx, int ty) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(tx)) << 32) | static_cast<uint32_t>(ty);
    }

    int width_ = 0;
    int height_ = 0;
    ColorRGBA defaultFill_{0, 0, 0, 0};
    std::unordered_map<uint64_t, std::vector<ColorRGBA>> tiles_;
};

struct ViewportState {
    float zoom = 1.0f;       // 1.0 = 100% Actual Pixels
    float panX = 0.0f;
    float panY = 0.0f;
    float rotationDeg = 0.0f;

    void fitToScreen(int docW, int docH, int viewW, int viewH);
    void actualPixels() { zoom = 1.0f; rotationDeg = 0.0f; }
};

} // namespace ps

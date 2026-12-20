#include "canvas/tiled_canvas.hpp"

#include <algorithm>
#include <cmath>

namespace ps {

TiledCanvas::TiledCanvas(int width, int height, ColorRGBA fill)
    : width_(std::max(0, width)), height_(std::max(0, height)), defaultFill_(fill) {}

ColorRGBA TiledCanvas::getPixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return ColorRGBA{0, 0, 0, 0};
    int tx = x / kTileSize, ty = y / kTileSize;
    auto it = tiles_.find(tileKey(tx, ty));
    if (it == tiles_.end()) return defaultFill_;
    int lx = x % kTileSize, ly = y % kTileSize;
    return it->second[static_cast<size_t>(ly) * kTileSize + lx];
}

void TiledCanvas::setPixel(int x, int y, const ColorRGBA& c) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    int tx = x / kTileSize, ty = y / kTileSize;
    uint64_t k = tileKey(tx, ty);
    auto it = tiles_.find(k);
    if (it == tiles_.end()) {
        auto [ins, _] = tiles_.emplace(k, std::vector<ColorRGBA>(kTileSize * kTileSize, defaultFill_));
        it = ins;
    }
    int lx = x % kTileSize, ly = y % kTileSize;
    it->second[static_cast<size_t>(ly) * kTileSize + lx] = c;
}

ColorRGBA TiledCanvas::sampleBilinear(float x, float y, bool clampEdge) const {
    if (empty()) return ColorRGBA{0, 0, 0, 0};
    if (!clampEdge && (x < 0.0f || y < 0.0f || x > width_ - 1.0f || y > height_ - 1.0f)) {
        return ColorRGBA{0, 0, 0, 0};
    }
    x = std::max(0.0f, std::min(static_cast<float>(width_ - 1), x));
    y = std::max(0.0f, std::min(static_cast<float>(height_ - 1), y));
    int x0 = static_cast<int>(std::floor(x));
    int y0 = static_cast<int>(std::floor(y));
    int x1 = std::min(width_ - 1, x0 + 1);
    int y1 = std::min(height_ - 1, y0 + 1);
    float tx = x - x0, ty = y - y0;

    ColorRGBA p00 = getPixel(x0, y0), p10 = getPixel(x1, y0);
    ColorRGBA p01 = getPixel(x0, y1), p11 = getPixel(x1, y1);
    auto l = [](float a, float b, float t) { return a + (b - a) * t; };
    ColorRGBA top{l(p00.r, p10.r, tx), l(p00.g, p10.g, tx), l(p00.b, p10.b, tx), l(p00.a, p10.a, tx)};
    ColorRGBA bot{l(p01.r, p11.r, tx), l(p01.g, p11.g, tx), l(p01.b, p11.b, tx), l(p01.a, p11.a, tx)};
    return ColorRGBA{l(top.r, bot.r, ty), l(top.g, bot.g, ty), l(top.b, bot.b, ty), l(top.a, bot.a, ty)};
}

void TiledCanvas::fill(const ColorRGBA& c) {
    tiles_.clear();
    defaultFill_ = c;
}

void TiledCanvas::resizeNearest(int newW, int newH) {
    TiledCanvas dst(newW, newH, defaultFill_);
    for (int y = 0; y < newH; ++y) {
        int sy = (height_ > 0) ? (y * height_ / std::max(1, newH)) : 0;
        for (int x = 0; x < newW; ++x) {
            int sx = (width_ > 0) ? (x * width_ / std::max(1, newW)) : 0;
            dst.setPixel(x, y, getPixel(sx, sy));
        }
    }
    *this = std::move(dst);
}

void TiledCanvas::resizeBilinear(int newW, int newH) {
    TiledCanvas dst(newW, newH, defaultFill_);
    float sx = static_cast<float>(std::max(1, width_ - 1)) / std::max(1, newW - 1);
    float sy = static_cast<float>(std::max(1, height_ - 1)) / std::max(1, newH - 1);
    for (int y = 0; y < newH; ++y) {
        for (int x = 0; x < newW; ++x) {
            dst.setPixel(x, y, sampleBilinear(x * sx, y * sy, true));
        }
    }
    *this = std::move(dst);
}

void TiledCanvas::crop(int cx, int cy, int newW, int newH) {
    TiledCanvas dst(newW, newH, ColorRGBA{0, 0, 0, 0});
    for (int y = 0; y < newH; ++y) {
        for (int x = 0; x < newW; ++x) {
            int sx = cx + x, sy = cy + y;
            if (sx >= 0 && sy >= 0 && sx < width_ && sy < height_) {
                dst.setPixel(x, y, getPixel(sx, sy));
            }
        }
    }
    *this = std::move(dst);
}

std::vector<uint8_t> TiledCanvas::toRGBA8() const {
    std::vector<uint8_t> out(static_cast<size_t>(width_) * height_ * 4);
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            ColorRGBA c = getPixel(x, y);
            size_t idx = (static_cast<size_t>(y) * width_ + x) * 4;
            out[idx + 0] = ColorEngine::floatToU8(c.r);
            out[idx + 1] = ColorEngine::floatToU8(c.g);
            out[idx + 2] = ColorEngine::floatToU8(c.b);
            out[idx + 3] = ColorEngine::floatToU8(c.a);
        }
    }
    return out;
}

std::vector<uint16_t> TiledCanvas::toRGBA16() const {
    std::vector<uint16_t> out(static_cast<size_t>(width_) * height_ * 4);
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            ColorRGBA c = getPixel(x, y);
            size_t idx = (static_cast<size_t>(y) * width_ + x) * 4;
            out[idx + 0] = ColorEngine::floatToU16(c.r);
            out[idx + 1] = ColorEngine::floatToU16(c.g);
            out[idx + 2] = ColorEngine::floatToU16(c.b);
            out[idx + 3] = ColorEngine::floatToU16(c.a);
        }
    }
    return out;
}

void TiledCanvas::fromRGBA8(int w, int h, const uint8_t* data) {
    width_ = w; height_ = h; tiles_.clear();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            setPixel(x, y, ColorRGBA{
                ColorEngine::u8ToFloat(data[idx + 0]),
                ColorEngine::u8ToFloat(data[idx + 1]),
                ColorEngine::u8ToFloat(data[idx + 2]),
                ColorEngine::u8ToFloat(data[idx + 3])});
        }
    }
}

void TiledCanvas::fromRGBA16(int w, int h, const uint16_t* data) {
    width_ = w; height_ = h; tiles_.clear();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            setPixel(x, y, ColorRGBA{
                ColorEngine::u16ToFloat(data[idx + 0]),
                ColorEngine::u16ToFloat(data[idx + 1]),
                ColorEngine::u16ToFloat(data[idx + 2]),
                ColorEngine::u16ToFloat(data[idx + 3])});
        }
    }
}

void ViewportState::fitToScreen(int docW, int docH, int viewW, int viewH) {
    if (docW <= 0 || docH <= 0 || viewW <= 0 || viewH <= 0) return;
    zoom = std::min(static_cast<float>(viewW) / docW, static_cast<float>(viewH) / docH);
    panX = 0.0f;
    panY = 0.0f;
}

} // namespace ps

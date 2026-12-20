#include "selection/selection_engine.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

namespace ps {

SelectionMask::SelectionMask(int width, int height)
    : width_(std::max(0, width)), height_(std::max(0, height)),
      mask_(static_cast<size_t>(width_) * height_, 0.0f) {}

float SelectionMask::get(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return 0.0f;
    return mask_[static_cast<size_t>(y) * width_ + x];
}

void SelectionMask::set(int x, int y, float v) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    mask_[static_cast<size_t>(y) * width_ + x] = clamp01(v);
}

void SelectionMask::clear() { std::fill(mask_.begin(), mask_.end(), 0.0f); }
void SelectionMask::selectAll() { std::fill(mask_.begin(), mask_.end(), 1.0f); }
void SelectionMask::invert() { for (auto& v : mask_) v = 1.0f - v; }

void SelectionMask::combinePixel(int x, int y, float val, SelectionCombineOp op) {
    float cur = get(x, y);
    switch (op) {
        case SelectionCombineOp::New:       set(x, y, val); break;
        case SelectionCombineOp::Add:       set(x, y, std::max(cur, val)); break;
        case SelectionCombineOp::Subtract:  set(x, y, clamp01(cur - val)); break;
        case SelectionCombineOp::Intersect: set(x, y, std::min(cur, val)); break;
    }
}

void SelectionMask::selectRect(int rx, int ry, int rw, int rh, SelectionCombineOp op) {
    if (op == SelectionCombineOp::New) clear();
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            float v = (x >= rx && x < rx + rw && y >= ry && y < ry + rh) ? 1.0f : 0.0f;
            if (op == SelectionCombineOp::Intersect || v > 0.0f) combinePixel(x, y, v, op);
        }
    }
}

void SelectionMask::selectEllipse(float cx, float cy, float rx, float ry, SelectionCombineOp op) {
    if (op == SelectionCombineOp::New) clear();
    rx = std::max(0.5f, rx); ry = std::max(0.5f, ry);
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            float nx = (x + 0.5f - cx) / rx;
            float ny = (y + 0.5f - cy) / ry;
            float d = std::sqrt(nx * nx + ny * ny);
            // Smooth 1px anti-aliased edge
            float edge = 1.0f / std::max(1.0f, std::min(rx, ry));
            float v = clamp01((1.0f - d) / edge + 0.5f);
            if (op == SelectionCombineOp::Intersect || v > 0.0f) combinePixel(x, y, v, op);
        }
    }
}

void SelectionMask::selectPolygon(const std::vector<std::pair<float, float>>& pts, SelectionCombineOp op) {
    if (pts.size() < 3) return;
    if (op == SelectionCombineOp::New) clear();
    for (int y = 0; y < height_; ++y) {
        float py = y + 0.5f;
        for (int x = 0; x < width_; ++x) {
            float px = x + 0.5f;
            bool inside = false;
            for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++) {
                float xi = pts[i].first, yi = pts[i].second;
                float xj = pts[j].first, yj = pts[j].second;
                bool intersect = ((yi > py) != (yj > py)) &&
                                 (px < (xj - xi) * (py - yi) / (yj - yi + 1e-7f) + xi);
                if (intersect) inside = !inside;
            }
            float v = inside ? 1.0f : 0.0f;
            if (op == SelectionCombineOp::Intersect || v > 0.0f) combinePixel(x, y, v, op);
        }
    }
}

void SelectionMask::magicWand(
    const TiledCanvas& src, int seedX, int seedY, float tolerance, bool contiguous, SelectionCombineOp op) {
    if (seedX < 0 || seedY < 0 || seedX >= width_ || seedY >= height_) return;
    if (op == SelectionCombineOp::New) clear();
    ColorRGBA seedCol = src.getPixel(seedX, seedY);
    auto match = [&](int x, int y) {
        ColorRGBA p = src.getPixel(x, y);
        float d = std::sqrt((p.r - seedCol.r) * (p.r - seedCol.r) +
                            (p.g - seedCol.g) * (p.g - seedCol.g) +
                            (p.b - seedCol.b) * (p.b - seedCol.b));
        return d <= tolerance;
    };

    std::vector<float> tmp(static_cast<size_t>(width_) * height_, 0.0f);
    if (!contiguous) {
        for (int y = 0; y < height_; ++y)
            for (int x = 0; x < width_; ++x)
                if (match(x, y)) tmp[static_cast<size_t>(y) * width_ + x] = 1.0f;
    } else {
        std::vector<uint8_t> vis(static_cast<size_t>(width_) * height_, 0);
        std::queue<std::pair<int, int>> q;
        q.push({seedX, seedY});
        vis[static_cast<size_t>(seedY) * width_ + seedX] = 1;
        while (!q.empty()) {
            auto [x, y] = q.front(); q.pop();
            tmp[static_cast<size_t>(y) * width_ + x] = 1.0f;
            static constexpr int dx[4] = {-1, 1, 0, 0};
            static constexpr int dy[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                int nx = x + dx[k], ny = y + dy[k];
                if (nx >= 0 && ny >= 0 && nx < width_ && ny < height_) {
                    size_t idx = static_cast<size_t>(ny) * width_ + nx;
                    if (!vis[idx] && match(nx, ny)) {
                        vis[idx] = 1;
                        q.push({nx, ny});
                    }
                }
            }
        }
    }
    for (int y = 0; y < height_; ++y)
        for (int x = 0; x < width_; ++x)
            combinePixel(x, y, tmp[static_cast<size_t>(y) * width_ + x], op);
}

void SelectionMask::feather(float radiusPx) {
    int r = static_cast<int>(std::round(radiusPx));
    if (r <= 0 || width_ <= 0 || height_ <= 0) return;
    std::vector<float> tmp(mask_.size(), 0.0f);
    for (int it = 0; it < 2; ++it) {
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                float s = 0; int c = 0;
                for (int dx = -r; dx <= r; ++dx) {
                    int nx = std::max(0, std::min(width_ - 1, x + dx));
                    s += mask_[static_cast<size_t>(y) * width_ + nx]; ++c;
                }
                tmp[static_cast<size_t>(y) * width_ + x] = s / c;
            }
        }
        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                float s = 0; int c = 0;
                for (int dy = -r; dy <= r; ++dy) {
                    int ny = std::max(0, std::min(height_ - 1, y + dy));
                    s += tmp[static_cast<size_t>(ny) * width_ + x]; ++c;
                }
                mask_[static_cast<size_t>(y) * width_ + x] = s / c;
            }
        }
    }
}

void SelectionMask::expand(int r) {
    if (r <= 0) return;
    std::vector<float> out = mask_;
    for (int y = 0; y < height_; ++y)
        for (int x = 0; x < width_; ++x) {
            float m = 0.0f;
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx)
                    if (dx * dx + dy * dy <= r * r) m = std::max(m, get(x + dx, y + dy));
            out[static_cast<size_t>(y) * width_ + x] = m;
        }
    mask_.swap(out);
}

void SelectionMask::contract(int r) {
    if (r <= 0) return;
    std::vector<float> out = mask_;
    for (int y = 0; y < height_; ++y)
        for (int x = 0; x < width_; ++x) {
            float m = 1.0f;
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx)
                    if (dx * dx + dy * dy <= r * r) m = std::min(m, get(x + dx, y + dy));
            out[static_cast<size_t>(y) * width_ + x] = m;
        }
    mask_.swap(out);
}

void SelectionMask::border(int widthPx) {
    int r = std::max(1, widthPx / 2);
    SelectionMask expM = *this; expM.expand(r);
    SelectionMask conM = *this; conM.contract(r);
    for (size_t i = 0; i < mask_.size(); ++i) {
        mask_[i] = clamp01(expM.mask_[i] - conM.mask_[i]);
    }
}

} // namespace ps

#include "document/document.hpp"

#include <algorithm>
#include <cmath>

namespace ps {

Document::Document(const DocumentSpec& spec) : spec_(spec) {
    layers_.addLayer(LayerType::Background, "Background", spec_.width, spec_.height, spec_.background);
}

void Document::addGuide(bool vertical, float posPx) {
    guides_.push_back(Guide{vertical, posPx});
}

float Document::snapCoordinate(bool isX, float coordPx, float thresholdPx) const {
    for (const auto& g : guides_) {
        if (g.vertical == isX && std::abs(coordPx - g.positionPx) <= thresholdPx) {
            return g.positionPx;
        }
    }
    if (grid_.snapToGrid && grid_.spacingPx > 0.5f) {
        float nearest = std::round(coordPx / grid_.spacingPx) * grid_.spacingPx;
        if (std::abs(coordPx - nearest) <= thresholdPx) return nearest;
    }
    return coordPx;
}

std::string Document::getMetadata(const std::string& key) const {
    auto it = metadata_.find(key);
    return (it == metadata_.end()) ? "" : it->second;
}

void Document::resizeImage(int newW, int newH) {
    if (newW <= 0 || newH <= 0) return;
    float sx = static_cast<float>(newW) / std::max(1, spec_.width);
    float sy = static_cast<float>(newH) / std::max(1, spec_.height);
    spec_.width = newW;
    spec_.height = newH;
    for (auto& l : layers_.layers()) {
        int lw = std::max(1, static_cast<int>(std::round(l.pixels.width() * sx)));
        int lh = std::max(1, static_cast<int>(std::round(l.pixels.height() * sy)));
        l.pixels.resizeBilinear(lw, lh);
        l.offsetX = static_cast<int>(std::round(l.offsetX * sx));
        l.offsetY = static_cast<int>(std::round(l.offsetY * sy));
    }
    dirty_ = true;
}

void Document::resizeCanvas(int newW, int newH, int anchorOffsetX, int anchorOffsetY) {
    if (newW <= 0 || newH <= 0) return;
    spec_.width = newW;
    spec_.height = newH;
    for (auto& l : layers_.layers()) {
        l.offsetX += anchorOffsetX;
        l.offsetY += anchorOffsetY;
    }
    dirty_ = true;
}

void Document::crop(int x, int y, int newW, int newH) {
    if (newW <= 0 || newH <= 0) return;
    spec_.width = newW;
    spec_.height = newH;
    for (auto& l : layers_.layers()) {
        l.pixels.crop(x - l.offsetX, y - l.offsetY, newW, newH);
        l.offsetX = 0;
        l.offsetY = 0;
    }
    dirty_ = true;
}

Document Document::duplicate(const std::string& newTitle) const {
    Document copy = *this;
    copy.spec_.title = newTitle;
    return copy;
}

} // namespace ps

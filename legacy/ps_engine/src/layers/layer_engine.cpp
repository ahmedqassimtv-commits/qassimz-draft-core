#include "layers/layer_engine.hpp"

#include <algorithm>
#include <cmath>

namespace ps {

Layer& LayerStack::addLayer(LayerType type, const std::string& name, int width, int height, ColorRGBA fill) {
    Layer l;
    l.id = nextId_++;
    l.name = name;
    l.type = type;
    l.pixels = TiledCanvas(width, height, fill);
    if (type == LayerType::Background) l.locked = true;
    layers_.push_back(std::move(l));
    return layers_.back();
}

bool LayerStack::deleteLayer(uint64_t id) {
    auto it = std::find_if(layers_.begin(), layers_.end(), [id](const Layer& l) { return l.id == id; });
    if (it == layers_.end()) return false;
    layers_.erase(it);
    return true;
}

Layer* LayerStack::duplicateLayer(uint64_t id) {
    Layer* src = findLayer(id);
    if (!src) return nullptr;
    Layer copy = *src;
    copy.id = nextId_++;
    copy.name += " copy";
    layers_.push_back(std::move(copy));
    return &layers_.back();
}

Layer* LayerStack::findLayer(uint64_t id) {
    for (auto& l : layers_) if (l.id == id) return &l;
    return nullptr;
}

const Layer* LayerStack::findLayer(uint64_t id) const {
    for (const auto& l : layers_) if (l.id == id) return &l;
    return nullptr;
}

bool LayerStack::renameLayer(uint64_t id, const std::string& newName) {
    if (auto* l = findLayer(id)) { l->name = newName; return true; }
    return false;
}

bool LayerStack::reorderLayer(uint64_t id, size_t newIndex) {
    auto it = std::find_if(layers_.begin(), layers_.end(), [id](const Layer& l) { return l.id == id; });
    if (it == layers_.end()) return false;
    Layer item = std::move(*it);
    layers_.erase(it);
    newIndex = std::min(newIndex, layers_.size());
    layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(newIndex), std::move(item));
    return true;
}

void LayerStack::linkLayers(uint64_t idA, uint64_t idB) {
    auto* a = findLayer(idA);
    auto* b = findLayer(idB);
    if (!a || !b || idA == idB) return;
    if (std::find(a->linkedLayerIds.begin(), a->linkedLayerIds.end(), idB) == a->linkedLayerIds.end())
        a->linkedLayerIds.push_back(idB);
    if (std::find(b->linkedLayerIds.begin(), b->linkedLayerIds.end(), idA) == b->linkedLayerIds.end())
        b->linkedLayerIds.push_back(idA);
}

void LayerStack::translateLayer(uint64_t id, int dx, int dy) {
    auto* l = findLayer(id);
    if (!l || l->locked) return;
    l->offsetX += dx;
    l->offsetY += dy;
    for (uint64_t lid : l->linkedLayerIds) {
        if (auto* linked = findLayer(lid); linked && !linked->locked) {
            linked->offsetX += dx;
            linked->offsetY += dy;
        }
    }
}

Layer& LayerStack::convertToSmartObject(uint64_t id) {
    auto* l = findLayer(id);
    if (!l) return addLayer(LayerType::SmartObject, "Smart Object", 1, 1);
    l->type = LayerType::SmartObject;
    l->smartObject.originalPixels = l->pixels;
    l->smartObject.scaleX = 1.0f;
    l->smartObject.scaleY = 1.0f;
    l->smartObject.rotationDeg = 0.0f;
    return *l;
}

bool LayerStack::rasterizeSmartObject(uint64_t id) {
    auto* l = findLayer(id);
    if (!l || l->type != LayerType::SmartObject) return false;
    int nw = std::max(1, static_cast<int>(std::round(l->smartObject.originalPixels.width() * l->smartObject.scaleX)));
    int nh = std::max(1, static_cast<int>(std::round(l->smartObject.originalPixels.height() * l->smartObject.scaleY)));
    l->pixels = l->smartObject.originalPixels;
    l->pixels.resizeBilinear(nw, nh);
    l->type = LayerType::Pixel;
    return true;
}

} // namespace ps

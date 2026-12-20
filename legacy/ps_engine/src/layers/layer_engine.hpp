#pragma once

#include "canvas/tiled_canvas.hpp"
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace ps {

enum class LayerType {
    Pixel,
    Background,
    Text,
    Shape,
    SmartObject,
    Adjustment,
    Group,
    Fill
};

enum class BlendMode {
    Normal,
    Dissolve,
    Darken,
    Multiply,
    ColorBurn,
    Lighten,
    Screen,
    ColorDodge,
    Overlay,
    SoftLight,
    HardLight,
    Difference,
    Exclusion,
    Hue,
    Saturation,
    Color,
    Luminosity
};

enum class AdjustmentKind {
    None,
    BrightnessContrast,
    Levels,
    Exposure,
    HueSaturation,
    Invert
};

struct LayerMaskData {
    bool enabled = false;
    bool linked = true;
    bool inverted = false;
    float density = 1.0f;
    float featherPx = 0.0f;
    TiledCanvas alpha; // stored in alpha channel [0..1]
};

struct SmartObjectData {
    bool isLinked = false;
    std::string linkedPath;
    TiledCanvas originalPixels; // preserved non-destructively across transforms
    float scaleX = 1.0f, scaleY = 1.0f, rotationDeg = 0.0f;
};

struct AdjustmentData {
    AdjustmentKind kind = AdjustmentKind::None;
    float p0 = 0.0f, p1 = 0.0f, p2 = 1.0f; // e.g., brightness/contrast, exposure/offset/gamma
};

struct TextLayerData {
    std::string utf8Text;
    std::string fontFamily = "Sans";
    float fontSizePt = 24.0f;
    float tracking = 0.0f;
    float leading = 28.0f;
    bool rtl = false;
    ColorRGBA textColor{1, 1, 1, 1};
};

struct Layer {
    uint64_t id = 0;
    std::string name;
    LayerType type = LayerType::Pixel;
    bool visible = true;
    bool locked = false;
    bool clippingMask = false;
    float opacity = 1.0f;
    float fillOpacity = 1.0f;
    BlendMode blendMode = BlendMode::Normal;
    int offsetX = 0;
    int offsetY = 0;
    int groupParentId = -1;
    std::vector<uint64_t> linkedLayerIds;

    TiledCanvas pixels;
    LayerMaskData mask;
    SmartObjectData smartObject;
    AdjustmentData adjustment;
    TextLayerData textData;
};

class LayerStack {
public:
    Layer& addLayer(LayerType type, const std::string& name, int width, int height, ColorRGBA fill = ColorRGBA{0, 0, 0, 0});
    bool deleteLayer(uint64_t id);
    Layer* duplicateLayer(uint64_t id);
    Layer* findLayer(uint64_t id);
    const Layer* findLayer(uint64_t id) const;
    bool renameLayer(uint64_t id, const std::string& newName);
    bool reorderLayer(uint64_t id, size_t newIndex);
    void linkLayers(uint64_t idA, uint64_t idB);
    void translateLayer(uint64_t id, int dx, int dy); // respects lock & linked layers

    // Smart Object operations (Part 11)
    Layer& convertToSmartObject(uint64_t id);
    bool rasterizeSmartObject(uint64_t id);

    // deque, not vector: addLayer hands back a reference and callers keep it
    // across later additions, which a vector invalidates on reallocation.
    std::deque<Layer>& layers() { return layers_; }
    const std::deque<Layer>& layers() const { return layers_; }
    size_t count() const { return layers_.size(); }

private:
    uint64_t nextId_ = 1;
    std::deque<Layer> layers_;
};

} // namespace ps

#pragma once

#include "vfx/image.hpp"
#include <string>
#include <vector>

namespace vfx {

enum class BlendMode {
    Normal,
    Multiply,
    Screen,
    Overlay,
    Add,
    Darken,
    Lighten,
    Difference,
    SoftLight,
    HardLight,
    ColorDodge,
    Exclusion
};

enum class MaskShapeType {
    Rectangle,
    Ellipse
};

enum class MaskOp {
    Add,
    Subtract,
    Intersect
};

struct LayerMask {
    MaskShapeType shape = MaskShapeType::Rectangle;
    MaskOp op = MaskOp::Add;
    float centerX = 0.5f;   // normalized [0..1]
    float centerY = 0.5f;
    float width = 0.5f;     // normalized [0..1]
    float height = 0.5f;
    float featherPx = 0.0f;
    float opacity = 1.0f;
    bool inverted = false;
};

struct LayerTransform {
    float anchorX = 0.5f;   // normalized [0..1]
    float anchorY = 0.5f;
    float posX = 0.5f;      // normalized [0..1] in comp
    float posY = 0.5f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotationDeg = 0.0f;
    float opacity = 1.0f;
};

struct CompLayer {
    std::string name;
    ImageRGBAF image;
    LayerTransform transform;
    BlendMode blendMode = BlendMode::Normal;
    std::vector<LayerMask> masks;
    int parentIndex = -1;   // -1 = no parent
    bool enabled = true;
};

class Compositor {
public:
    static PixelF blendPixels(const PixelF& dst, const PixelF& src, BlendMode mode);
    static ImageRGBAF renderComposition(
        int width,
        int height,
        const std::vector<CompLayer>& layers,
        PixelF background = PixelF{0.0f, 0.0f, 0.0f, 1.0f});
};

} // namespace vfx

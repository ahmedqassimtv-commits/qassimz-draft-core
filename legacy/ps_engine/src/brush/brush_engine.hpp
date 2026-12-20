#pragma once

#include "canvas/tiled_canvas.hpp"
#include "selection/selection_engine.hpp"
#include <vector>

namespace ps {

enum class BrushToolMode {
    Brush,
    Pencil,
    Eraser,
    CloneStamp,
    Dodge,
    Burn
};

struct BrushPoint {
    float x = 0.0f;
    float y = 0.0f;
    float pressure = 1.0f; // [0..1] tablet pressure
    float tiltX = 0.0f;
    float tiltY = 0.0f;
};

struct BrushSettings {
    BrushToolMode mode = BrushToolMode::Brush;
    float diameterPx = 20.0f;
    float hardness = 0.8f;      // [0..1]
    float spacing = 0.25f;      // fraction of diameter [0.05..2.0]
    float opacity = 1.0f;       // [0..1]
    float flow = 1.0f;          // [0..1]
    bool sizeJitterByPressure = true;
    bool opacityByPressure = false;
    ColorRGBA color{1, 0, 0, 1};
    int cloneOffsetX = 0;
    int cloneOffsetY = 0;
};

class BrushEngine {
public:
    static void applyStroke(
        TiledCanvas& target,
        const std::vector<BrushPoint>& stroke,
        const BrushSettings& settings,
        const SelectionMask* selection = nullptr);
};

} // namespace ps

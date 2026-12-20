#pragma once

#include "canvas/tiled_canvas.hpp"
#include <utility>
#include <vector>

namespace ps {

enum class SelectionCombineOp {
    New,
    Add,
    Subtract,
    Intersect
};

class SelectionMask {
public:
    SelectionMask() = default;
    SelectionMask(int width, int height);

    int width() const { return width_; }
    int height() const { return height_; }
    float get(int x, int y) const;
    void set(int x, int y, float v);

    void clear();
    void selectAll();
    void invert();

    void selectRect(int x, int y, int w, int h, SelectionCombineOp op = SelectionCombineOp::New);
    void selectEllipse(float cx, float cy, float rx, float ry, SelectionCombineOp op = SelectionCombineOp::New);
    void selectPolygon(const std::vector<std::pair<float, float>>& pts, SelectionCombineOp op = SelectionCombineOp::New);
    void magicWand(const TiledCanvas& src, int seedX, int seedY, float tolerance, bool contiguous = true, SelectionCombineOp op = SelectionCombineOp::New);

    void feather(float radiusPx);
    void expand(int radiusPx);
    void contract(int radiusPx);
    void border(int widthPx);

private:
    void combinePixel(int x, int y, float val, SelectionCombineOp op);
    int width_ = 0;
    int height_ = 0;
    std::vector<float> mask_;
};

} // namespace ps

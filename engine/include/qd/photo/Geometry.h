#pragma once
// Draft Core engine - outlines and their pixels, for selections and shapes, plus moving pixels through a matrix.
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "qd/photo/Raster.h"

namespace qd::photo {

struct Point {
    float x = 0, y = 0;
    friend constexpr bool operator==(const Point&, const Point&) = default;
};
using Contour = std::vector<Point>;  // closed by itself
using Colour = std::array<uint8_t, 4>;

// x' = a*x + c*y + e, y' = b*x + d*y + f.
struct Affine {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Point at(Point p) const noexcept {
        return {static_cast<float>(a * p.x + c * p.y + e), static_cast<float>(b * p.x + d * p.y + f)};
    }
    double det() const noexcept { return a * d - b * c; }
    Affine inverse() const noexcept;  // identity when it cannot be undone
    bool onlyMoves() const noexcept { return a == 1 && b == 0 && c == 0 && d == 1; }
    friend Affine operator*(const Affine& p, const Affine& q) noexcept;  // q first, then p
    friend constexpr bool operator==(const Affine&, const Affine&) = default;
    static constexpr Affine move(double x, double y) { return {1, 0, 0, 1, x, y}; }
    static constexpr Affine scale(double x, double y) { return {x, 0, 0, y, 0, 0}; }
};

Contour rectangle(float x, float y, float w, float h, float radius = 0);
Contour ellipse(float x, float y, float w, float h);
// The outline of a stroke of `width` centred on `c`, as contours to fill together (nonzero).
std::vector<Contour> outline(const Contour& c, float width, bool closed);

enum class Rule : uint8_t { NonZero, EvenOdd };
// How much of each pixel the contours cover, 0..255, inside `within`. Without antialias a pixel is in when its centre is.
Raster cover(std::span<const Contour> contours, const Rect& within, Rule rule = Rule::NonZero, bool antialias = true, int lines = 8);  // lines: how many times each row of pixels is looked at

// The raster seen through `m`. Smaller goes through the raster's own half sizes, so fine detail does not shimmer;
// larger is bicubic. Colours are weighed by their coverage, so edges do not pick up the colour of clear pixels.
Raster transformed(const Raster& from, const Affine& m);

// How new pixels are made when a picture changes size. Automatic is `transformed`; the others are what their names say
// and are weighed over all the pixels that go into one when it gets smaller. Smoother gives soft enlargements, Sharper
// keeps the bite of a reduction.
enum class Resample : uint8_t { Automatic, Nearest, Bilinear, Bicubic, Smoother, Sharper };
// `from` with its corner at (x, y), made sx by sy times as large about (0, 0). `solid`: what lies outside it goes on like
// its edge, for a layer as large as the page; otherwise it is clear there, and its edge softens as anything else does.
Raster resized(const Raster& from, int x, int y, double sx, double sy, Resample how, bool solid);

} // namespace qd::photo

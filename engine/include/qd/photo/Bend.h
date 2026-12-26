#pragma once
// Pictures bent instead of only turned and sized: a net of cells lies over a picture, every corner of it is moved, and the
// picture goes with them. The corners of a box pulled one by one, a warp with its handles, pins that hold and pull, and
// planes that stand at an angle all come down to such a net.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/photo/Geometry.h"
#include "qd/photo/Type.h"

namespace qd::photo {

struct Spot {
    double x = 0, y = 0;
    friend constexpr bool operator==(const Spot&, const Spot&) = default;
};

struct Net {
    double x = 0, y = 0, across = 1, down = 1;  // where its first corner was, and how large a cell was
    int cols = 0, rows = 0;                     // cells
    std::vector<Spot> to;                       // where the corners are now: (cols + 1) * (rows + 1), row after row
    std::vector<uint8_t> cells;                 // 0: this one is not there; empty: all are
    std::vector<float> depth;                   // of the corners: what is deeper lies under; empty: all the same
    size_t corner(int i, int j) const noexcept { return static_cast<size_t>(j) * static_cast<size_t>(cols + 1) + static_cast<size_t>(i); }
    bool there(int i, int j) const noexcept { return i >= 0 && j >= 0 && i < cols && j < rows && (cells.empty() || cells[static_cast<size_t>(j) * static_cast<size_t>(cols) + static_cast<size_t>(i)] != 0); }
};
// The raster, whose (0, 0) is at (dx, dy), seen through the net; in the document's places, and nothing outside `within`.
Raster throughNet(const Raster& from, int dx, int dy, const Net& net, const Rect& within);

// What a transform makes of a box when it is more than a matrix. First the warp, then the corners, then `at`.
struct Bend {
    double x = 0, y = 0, w = 0, h = 0;                               // the box, in the places of what is bent
    std::array<Spot, 4> corners{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};   // in the box from 0 to 1: left top, right top, right bottom, left bottom
    TextWarp warp;                                                   // a style of its own, or "cylinder"; "none" with a mesh is the hand's
    std::vector<double> across, down;                                // where the mesh is split, between 0 and 1, rising
    std::vector<Spot> mesh;                                          // points of its curves, three for each part and one: (3 * cols + 1) * (3 * rows + 1); empty: none
    Affine at;                                                       // from the places of the box to the document
    int cols() const noexcept { return static_cast<int>(across.size()) + 1; }
    int rows() const noexcept { return static_cast<int>(down.size()) + 1; }
    std::optional<Affine> plain() const;  // when a matrix does all of it
    Spot operator()(Spot p) const;
    Spot back(Spot p) const;              // what comes to this place, or as near to it as there is
};
constexpr int kMeshParts = 50;                                        // each way
std::vector<Spot> flatMesh(std::span<const double> across, std::span<const double> down);  // one that bends nothing yet
// The same picture with one more split, and with one less.
void splitMesh(Bend& b, bool upright, double at);
void joinMesh(Bend& b, bool upright, size_t which);
Json bendToJson(const Bend& b);
Bend bendFromJson(const Json& j);  // whatever is in it, kept inside the limits; `box` that is not there stays empty

using Way = std::function<Spot(Spot)>;
Net netOf(const Rect& picture, const Way& way);  // fine enough to follow it, and a little larger than the picture

// ---- pins (Puppet.cpp)
struct Pin {
    double x = 0, y = 0, toX = 0, toY = 0;
    std::optional<double> turn;  // degrees clockwise; not said: as what is round it asks for
    int depth = 0;
};
struct Puppet {
    std::string mode = "normal";  // rigid | normal | distort: how much of it may grow
    int density = 1;              // 0 few cells, 1, 2 many
    double expansion = 2;         // how far the net goes past what is inked
    std::vector<Pin> pins;
};
Json puppetToJson(const Puppet& p);
Puppet puppetFromJson(const Json& j);
Result<Net> puppetNet(const Raster& from, int dx, int dy, const Puppet& p);  // coarse: what the user sees

// Planes that stand at an angle: four corners each, as they were and as they are.
struct Slab { std::array<Spot, 4> from, to; };
std::vector<Slab> planesFromJson(const Json& j);
Result<Net> planesNet(const Rect& picture, std::span<const Slab> planes);

Net finer(const Net& net, int times);  // the same net, smooth between its corners

}  // namespace qd::photo

#pragma once
// Draft Core engine - CPU reference for the GPU "pixel_ops" kernel (engine/shaders/pixel_ops.comp).
// Both implementations must produce the same result; tests/test_effects.cpp enforces it.
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "qd/image/Image.h"

namespace qd::fx {

void applyPixelOp(Image& img, int op, std::span<const float> params, std::span<const float> table = {});

// Monotone cubic curve through 5 points at x = 0, .25, .5, .75, 1 -> 256-entry table.
std::vector<float> curveTable(const float y[5]);

// Parses an Adobe/Resolve .cube 3D LUT. Returns {size, table(size^3 * 3, red fastest)}.
struct Lut3D { int size = 0; std::vector<float> table; };
Result<Lut3D> loadCubeLut(const std::string& path);
// A look: a .cube file by its path, or one of the engine's own by its id ("look:...").
Result<Lut3D> loadLook(const std::string& name);
std::vector<std::pair<std::string, std::string>> builtInLooks();  // id and name

} // namespace qd::fx

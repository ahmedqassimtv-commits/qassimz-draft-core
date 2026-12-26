#pragma once
// A table of colours as an ICC device link, from RGB to RGB: how .psd files keep the table of a Color Lookup layer
// whatever kind of file it came from.
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "qd/photo/Adjust.h"

namespace qd::photo {

std::optional<Cube> cubeFromProfile(std::span<const uint8_t> icc);  // nothing for a link that is more than one even table
std::string cubeToProfile(const Cube& cube);

} // namespace qd::photo

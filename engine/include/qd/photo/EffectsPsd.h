#pragma once
// Draft Core engine - layer effects as .psd files hold them: the "lfx2" and "lmfx" blocks, both ways.
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "qd/photo/Effects.h"

namespace qd::photo {

// `block` is the whole block. What could not be kept is added to `notes`, once each, as a sentence.
// `corner` is where patterns linked to the layer begin and `page` the document's own corner, both in the layer's pixels.
Effects effectsFromPsd(std::span<const uint8_t> block, float lightAngle, float lightAltitude, std::vector<std::string>& notes, Point corner = {}, Point page = {});
// The gradient a fill layer or a shape is filled with, from its descriptor.
GradientFill gradientFromPsd(const Json& fill);
// The block and its key: "lmfx" when there are two of a kind, which "lfx2" has no room for.
std::vector<uint8_t> effectsToPsd(const Effects& fx, std::string& key);

} // namespace qd::photo

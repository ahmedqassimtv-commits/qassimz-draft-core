#pragma once
// Draft Core engine - the "descriptor" of Photoshop files: named, typed values nested in one another, which newer
// parts of a .psd are written in (fill colours, strokes, layer effects, text). Read into JSON:
//   objects and lists as they are; numbers, percentages and measures as numbers; enumerations as their value's name;
//   text as UTF-8; raw data as a string of its bytes; references and other rarities as null.
#include <cstdint>
#include <span>

#include "qd/core/Json.h"
#include "qd/core/Result.h"

namespace qd::psd {

// `bytes` starts at the descriptor itself, after the version its block opens with.
// `classes`: every object also says what it is, as "_class".
Result<Json> readDescriptor(std::span<const uint8_t> bytes, bool classes = false);

} // namespace qd::psd

#pragma once
// The filters that need more than a look round a pixel (FiltersMore.cpp): blurs as a lens makes them, sharpening that
// knows what blurred the picture, light, paint.
#include <cstdint>
#include <span>
#include <vector>

#include "qd/photo/Filters.h"

namespace qd::photo::parts {
const std::vector<FilterType>& moreFilters();
int moreReach(const Filter& f);
bool runMore(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out);  // false: it is none of these
}  // namespace qd::photo::parts

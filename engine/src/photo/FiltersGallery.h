#pragma once
// The forty-seven filters of the Filter Gallery (FiltersGallery.cpp): paint, pencils, strokes, glass, paper and stone.
#include <cstdint>
#include <span>
#include <vector>

#include "qd/photo/Filters.h"

namespace qd::photo::parts {
const std::vector<FilterType>& galleryFilters();
int galleryReach(const Filter& f);
bool runGallery(const Filter& f, const Source& in, const Rect& r, std::span<uint8_t> out);  // false: it is none of these
}  // namespace qd::photo::parts

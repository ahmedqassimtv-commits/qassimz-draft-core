#pragma once
// Draft Core engine - patterns: small pictures that repeat. Documents and presets name one by its id; the pixels are
// kept once, here, for as long as the program runs.
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "qd/photo/Raster.h"

namespace qd::photo {

struct Pattern {
    std::string id, name;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  // straight, width x height
};
using PatternPtr = std::shared_ptr<const Pattern>;

void keepPattern(PatternPtr pattern);             // from now on known by its id; the first one of an id stays
PatternPtr patternOf(std::string_view id);        // null when nobody brought it
std::vector<PatternPtr> knownPatterns();          // in the order they came, the program's own first

// `area` covered with the pattern, whose corner is at (x, y), at `scale` and turned by `angle` degrees against the clock.
// Made smaller, whole blocks of its pixels are averaged first, so that nothing flickers.
Raster tiled(const Pattern& pattern, const Rect& area, double x, double y, float scale, float angle);

} // namespace qd::photo

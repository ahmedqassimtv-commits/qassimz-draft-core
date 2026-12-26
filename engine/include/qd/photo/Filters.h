#pragma once
// Draft Core engine - the filters of a photo layer: each is described once (its name, its values and their limits), and
// a dialog, a menu and a script all read that. A filter sees the layer as straight 8-bit RGBA in document coordinates.
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "qd/photo/Geometry.h"
#include "qd/photo/Raster.h"

namespace qd::photo {

struct FilterValue {
    std::string_view name, label;
    double min = 0, max = 0, start = 0;
    std::string_view unit;
    struct Choice { std::string_view id, label; };
    std::vector<Choice> choices;  // when there are any the value is one of these ids, the one numbered `start` unless said
};
struct FilterType {
    std::string_view id, label;
    std::vector<FilterValue> values;  // none: it runs at once, with nothing to ask
    // Over the whole page (or the selection's box) and round its middle, and not only where the layer has something.
    bool page = false;
    std::string_view group = {};  // of the Filter Gallery: the folder it is in there
};
std::span<const FilterType> filterTypes();
const FilterType* filterType(std::string_view id);

// What was asked for. Values are kept inside their limits when read; unknown ones are ignored.
struct Filter {
    std::string type;
    std::map<std::string, double, std::less<>> numbers;
    std::map<std::string, std::string, std::less<>> words;
    Colour front{0, 0, 0, 255}, back{255, 255, 255, 255};
    Rect page{};  // all that is being filtered, when only a part of it is asked for
    uint32_t seed = 1;  // the same picture every time for the same number

    double number(std::string_view name) const;
    std::string_view word(std::string_view name) const;
};

// The pixels a filter reads: `have` of the document, and past it the nearest pixel at its edge.
struct Source {
    Rect have;
    std::span<const uint8_t> rgba;
    const uint8_t* at(int x, int y) const noexcept;
};
// How far from a pixel the filter looks, so that enough of the layer is read.
int filterReach(const Filter& f);
// Writes `area` (inside or beyond `in.have`) as straight RGBA, area.w * 4 bytes a row.
void runFilter(const Filter& f, const Source& in, const Rect& area, std::span<uint8_t> out);

} // namespace qd::photo

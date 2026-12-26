#pragma once
// Where a word may be cut at the end of a line.
#include <cstddef>
#include <string_view>
#include <vector>

namespace qd::photo {

// After how many of its letters; empty for short words and for those that are not in the English alphabet.
std::vector<size_t> hyphensIn(std::u32string_view word);

} // namespace qd::photo

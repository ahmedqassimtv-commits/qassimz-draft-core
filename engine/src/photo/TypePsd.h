#pragma once
// The type layers of .psd files: what a text says and how it looks, there and back.
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "qd/photo/Document.h"

namespace qd::photo {

// The block a type layer has ("TySh"). False when it holds no text that can be read. `missing` gets the names of fonts
// that are not installed here.
// `ppi`: of the document; what a run does not say is meant in points.
bool textFromPsd(std::span<const uint8_t> block, double ppi, TextSpec& text, Affine& at, std::vector<std::string>& missing);
std::vector<uint8_t> textToPsd(const TextSpec& text, const Affine& at);

} // namespace qd::photo

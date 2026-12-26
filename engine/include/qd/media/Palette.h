// Draft Core - a picture in at most 255 colours of its own and "nothing here", as a GIF holds it. The colours are chosen for
// each picture (median cut), and an ordered pattern stands in for the ones between them, so that a still part stays still
// from frame to frame.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace qd {

struct Indexed {
    std::array<uint32_t, 256> palette{};  // 0xAARRGGBB; the last entry is nothing (alpha 0)
    std::vector<uint8_t> pixels;          // width * height, row after row
};

inline constexpr uint8_t kNothing = 255;

// rgba: straight 8-bit RGBA. A GIF's pixel is there or it is not: every one is taken as there; what is less than half there
// becomes nothing; or as many of them as it is there, in a pattern.
enum class Cover { Whole, HardEdges, Dithered };
Indexed indexColours(const uint8_t* rgba, int width, int height, int stride, Cover cover);

}  // namespace qd

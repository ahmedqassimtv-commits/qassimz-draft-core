#pragma once
// Draft Core engine - the photo compositor: a layered picture (FotoDraft, DrawDraft, the .psd files other programs
// write) flattened the way photo editors flatten it.
//
// The video renderer blends in linear light on premultiplied 32-bit float, which is right for light. Photo editors
// blend 8-bit documents in the document's own encoded colour, and every .psd in the world was drawn against that:
// black at 50% over white is 128 there and 188 in linear light. So this is a second compositor beside ops::composite,
// not a mode of it, and a program picks the one its documents mean.
//
// The same source builds into the desktop engine and into the web module (web/), and both must give the same bytes.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "qd/photo/Adjust.h"
#include "qd/photo/Raster.h"

namespace qd::photo {

enum class Blend : uint8_t {
    Normal, Dissolve,
    Darken, Multiply, ColorBurn, LinearBurn, DarkerColor,
    Lighten, Screen, ColorDodge, LinearDodge, LighterColor,
    Overlay, SoftLight, HardLight, VividLight, LinearLight, PinLight, HardMix,
    Difference, Exclusion, Subtract, Divide,
    Hue, Saturation, Color, Luminosity,
    PassThrough,  // groups only
    Count
};

// The four-character key a .psd stores for the mode ("norm", "mul ", "lddg"...). Unknown keys give Normal.
Blend blendFromPsdKey(std::string_view key) noexcept;
std::string_view blendPsdKey(Blend mode) noexcept;

// One grey plane over part of the document. Outside its rectangle the value is `outside`.
struct Mask {
    const uint8_t* data = nullptr;  // w*h bytes, 255 shows; not owned
    Rect at;
    uint8_t outside = 0;
    float density = 1.0f;  // 0 = no effect, 1 = full
    bool enabled = false;
    const Raster* raster = nullptr;  // instead of data: a tiled plane whose (0, 0) is at (at.x, at.y); not owned
};

// A layer or, when `group` is set, a folder of them. Pixels are straight (not premultiplied) 8-bit RGBA, not owned.
// With `adjust` set it has no pixels: it changes the colours of what is below it, inside its mask.
struct Node {
    bool group = false;
    const uint8_t* rgba = nullptr;  // at.w * at.h * 4 bytes
    Rect at;
    const Raster* raster = nullptr;  // instead of rgba: tiled pixels whose (0, 0) is at (at.x, at.y)
    const Adjuster* adjust = nullptr;
    bool visible = true;
    bool clipped = false;    // clipped to the first unclipped layer below it
    bool clipsBlendTogether = true;  // the layers clipped to this one paint on it first, then the lot blends once
    float opacity = 1.0f;    // the whole layer
    float fill = 1.0f;       // its pixels only
    Blend blend = Blend::Normal;
    Mask mask;
    Mask vectorMask;         // the rasterised outline, when a layer has both
    std::vector<Node> children;  // bottom to top
};

// Flattens `nodes` (bottom to top) over transparent and writes straight 8-bit RGBA for `area` of the document into
// `out` (area.w * area.h * 4 bytes). Asking for a small area costs only that area, so a brush stroke repaints what it
// touched. Rows run in parallel on the job system.
// `level` halves the scale that many times: `area`, every `at` and every raster are then read at that size (rasters
// keep their own small copies), so a picture shown at 25% costs what is on screen, not what is in the file.
void flatten(const std::vector<Node>& nodes, Rect area, uint8_t* out, int level = 0);

} // namespace qd::photo

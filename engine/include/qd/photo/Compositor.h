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
#include <array>
#include <cstdint>
#include <span>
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
// What a mode makes of one opaque colour over another, 0..1.
std::array<float, 3> blended(Blend mode, const std::array<float, 3>& below, const std::array<float, 3>& above) noexcept;

// One grey plane over part of the document. Outside its rectangle the value is `outside`.
struct Mask {
    const uint8_t* data = nullptr;  // w*h bytes, 255 shows; not owned
    Rect at;
    uint8_t outside = 0;
    float density = 1.0f;  // 0 = no effect, 1 = full
    bool enabled = false;
    const Raster* raster = nullptr;  // instead of data: a tiled plane whose (0, 0) is at (at.x, at.y); not owned
};

// Something an effect lays on a layer's shape: one colour or a gradient, as much as `cover` says.
struct Paint {
    enum class Place : uint8_t { Under, Inside } place = Place::Inside;  // round the shape and behind it, or in it
    Blend blend = Blend::Normal;
    float opacity = 1.0f;
    std::array<float, 3> colour{};   // 0..1
    const Raster* cover = nullptr;   // grey; null = all of it. Not owned
    Rect at;                         // where the cover's (0, 0) is
    bool seenThrough = false;        // Under: also behind a layer whose fill is low
    bool hides = false;              // Under: what is under it by then is not seen through it
    const Raster* picture = nullptr;  // colours of its own instead, placed as the cover is; not owned
    // A gradient instead of the colour: 1025 steps, and where along it a point of the document is.
    const std::array<float, 4>* steps = nullptr;
    uint8_t style = 0;               // GradientFill::Style
    float cx = 0, cy = 0, ux = 0, uy = 0;  // where it begins (straight) or its middle; one step along it, as 0..1 a pixel
};

// Where a layer is seen by how light it is itself and what is under it, and which channels it changes. A range is four
// levels: nothing up to the first, all from the second to the third, nothing past the fourth, and evenly between.
struct Blending {
    using Range = std::array<uint8_t, 4>;
    std::array<Range, 4> self{{{0, 0, 255, 255}, {0, 0, 255, 255}, {0, 0, 255, 255}, {0, 0, 255, 255}}};  // of its grey, red, green, blue
    std::array<Range, 4> under = self;
    std::array<bool, 3> channels{true, true, true};
    bool plain() const { return *this == Blending{}; }
    friend bool operator==(const Blending&, const Blending&) = default;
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
    enum class Knockout : uint8_t { None, Shallow, Deep } knockout = Knockout::None;  // its shape shows what is under its group, or under everything
    bool shapes = true;      // its transparency is its shape; false: everywhere is, for its clipped layers and effects
    bool background = false; // the document's Background: what is under everything
    const Blending* blending = nullptr;  // null: seen everywhere, in every channel; not owned
    float opacity = 1.0f;    // the whole layer
    float fill = 1.0f;       // its pixels only
    Blend blend = Blend::Normal;
    Mask mask;
    Mask vectorMask;         // the rasterised outline, when a layer has both
    std::vector<Node> children;  // bottom to top
    std::vector<Paint> paints;   // its effects, bottom to top
    bool paintsAsGroup = false;  // the inside ones colour the layer before it blends
};

// Flattens `nodes` (bottom to top) over transparent and writes straight 8-bit RGBA for `area` of the document into
// `out` (area.w * area.h * 4 bytes). Asking for a small area costs only that area, so a brush stroke repaints what it
// touched. Rows run in parallel on the job system.
// `level` halves the scale that many times: `area`, every `at` and every raster are then read at that size (rasters
// keep their own small copies), so a picture shown at 25% costs what is on screen, not what is in the file.
void flatten(const std::vector<Node>& nodes, Rect area, uint8_t* out, int level = 0);

// Something faster beside the processor (Card.h), where there is one. Each says false for what it cannot or need not do,
// having written nothing, and the processor then does it. The web module has none.
struct Filter;
struct Source;
struct Piece {
    Rect area;               // of the document, at the level
    uint8_t* out = nullptr;  // area.w * area.h * 4 bytes
};
struct Helper {
    bool (*flatten)(const std::vector<Node>& nodes, std::span<const Piece> pieces, int level) = nullptr;
    bool (*filter)(const Filter& f, const Source& in, const Rect& area, std::span<uint8_t> out) = nullptr;
};
void setHelper(const Helper* helper) noexcept;  // null: the processor does everything. It must outlive its use
const Helper* helper() noexcept;

} // namespace qd::photo

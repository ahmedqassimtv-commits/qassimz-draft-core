#pragma once
// Draft Core engine - what puts colour on a photo layer or its mask: brush strokes, fills, gradients, and the
// neighbourhood filters. Everything here works on rasters; Document decides which layer and what may be touched.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "qd/photo/Geometry.h"
#include "qd/photo/Raster.h"

namespace qd::photo {

struct Brush {
    float size = 60;       // pixels across
    float hardness = 0.8f; // how much of the radius is solid
    float opacity = 1;     // the most a whole stroke can cover
    float flow = 1;        // what each dab adds
    float spacing = 0;     // of the size; 0 picks one that leaves no steps
    bool pressureSize = false, pressureFlow = false;
};
enum class Ink : uint8_t { Paint, Erase, Clone, Dodge, Burn, Saturate, Desaturate, Blur, Sharpen, Count };

// What limits any change to pixels.
struct Limits {
    std::shared_ptr<const Raster> selection;  // document coordinates; null = everything
    int dx = 0, dy = 0;                       // the raster's (0, 0) in the document
    bool lockAlpha = false;                   // colours change, transparency does not
};

// A stroke while it is being made. The dabs gather in one coverage plane and the raster is painted again from the
// copy it started as, so opacity holds for the whole stroke however often it crosses itself.
class Stroke {
public:
    // `on` is a layer (4 channels) or a mask (1 channel, painted with the grey of `colour`).
    Stroke(std::shared_ptr<Raster> on, Ink ink, const Brush& brush, Colour colour, Limits limits, Point cloneFrom = {});
    // Continues to `to` (document coordinates); returns what changed, in document coordinates.
    Rect to(Point to, float pressure = 1);
    const Rect& touched() const noexcept { return m_touched; }

private:
    void dab(Point at, float pressure);
    void lay(const Rect& r);

    std::shared_ptr<Raster> m_on;
    Raster m_base, m_cover{1};
    Ink m_ink;
    Brush m_brush;
    Colour m_colour;
    Limits m_limits;
    Point m_from, m_last;
    float m_lastPressure = 1, m_left = 0;
    bool m_started = false;
    Rect m_dirty, m_touched;
};

// Lays `colour` over `on` as much as `cover` says (document coordinates). Alpha 0 with `erase` takes away instead.
void paintThrough(Raster& on, const Raster& cover, Colour colour, const Limits& limits, bool erase = false);

enum class GradientKind : uint8_t { Linear, Radial };
void gradient(Raster& on, const Rect& area, GradientKind kind, Point from, Point to, Colour a, Colour b, const Limits& limits);

// Pixels like the one at `at`: every channel within `tolerance`. `rgba` is area.w * area.h pixels.
Raster similar(const std::vector<uint8_t>& rgba, const Rect& area, Point at, int tolerance, bool contiguous);

void blur(Raster& on, const Rect& area, float radius, const Limits& limits);     // Gaussian
void sharpen(Raster& on, const Rect& area, float radius, float amount, const Limits& limits);  // unsharp mask
// A whole picture, w x h straight RGBA, blurred; past its edges the pixel at the edge goes on.
std::vector<uint8_t> blurred(std::span<const uint8_t> rgba, int w, int h, float radius);
// The running mean that, taken three times across and three times down, makes a blur of `sigma`: 2r + 1 pixels in full
// and one more at each end that counts `edge`, so that it grows evenly from nothing.
constexpr float kFineBlur = 3;  // below it a blur is made of its own weights, not of means
struct Mean { int r; float edge; };
Mean meanOf(float sigma);
// A mask with its edges softened by `by` pixels: three means one after the other, each twice as wide, with parts of pixels.
Raster feathered(const Raster& grey, float by);
// A grey plane softened by `radius`; past its edges it counts as `outside`.
Raster softened(const Raster& grey, const Rect& within, float radius);

} // namespace qd::photo

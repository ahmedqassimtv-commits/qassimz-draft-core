#pragma once
// Draft Core engine - what puts colour on a photo layer or its mask: brush strokes, fills, gradients, and the
// neighbourhood filters. Everything here works on rasters; Document decides which layer and what may be touched.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "qd/photo/Brush.h"
#include "qd/photo/Geometry.h"
#include "qd/photo/Pattern.h"
#include "qd/photo/Raster.h"

namespace qd::photo {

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
    Rect to(Point to, const Pen& pen = {});
    Rect hold();    // the pen stands still and paint goes on coming: another mark where it is, with Build-up on
    Rect finish();  // what smoothing still holds back
    const Rect& touched() const noexcept { return m_touched; }

private:
    // Where a line of marks has got to: the brush has one, and the second tip of a dual brush another.
    struct Walk { float left = 0; int marks = 0; float step = 1; };
    void line(Point to, const Pen& pen);     // straight on from where the last one ended
    void curve(Point by, Point to, const Pen& pen);
    void walk(Walk& w, bool second, Point from, Point to, const Pen& a, const Pen& b);
    void marks(Walk& w, bool second, Point at, const Pen& pen);
    void mark(const Mark& m, bool second, float flow, float most, float depth, const Colour& colour);
    void lay(const Rect& r);
    void painted(uint8_t* o, const float ink[3], float a, int x, int y) const;
    std::vector<float> textureOver(const Rect& r) const;  // 0..1, one a pixel
    Rect laid();     // paints what the marks since the last time touched
    float next();    // chance, 0..1: the same stroke makes the same marks
    Colour inkFor(const Pen& pen, int n);

    std::shared_ptr<Raster> m_on;
    Raster m_base, m_cover{1}, m_second{1}, m_inks{4};
    Ink m_ink;
    Brush m_brush;
    BrushTipPtr m_tip, m_tip2;
    PatternPtr m_texture;
    Colour m_colour, m_strokeColour;
    Limits m_limits;
    Point m_from, m_last, m_hand, m_corner;  // where marks have got to, the hand, and the last corner the hand made
    Pen m_lastPen;
    Walk m_first, m_other;
    float m_way = 0, m_firstWay = 0, m_firstTurn = 0;  // degrees against the clock
    bool m_started = false, m_going = false;           // going: it has a direction
    uint32_t m_rolls = 0;
    std::vector<float> m_stamp;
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

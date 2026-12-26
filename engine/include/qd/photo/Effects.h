#pragma once
// Draft Core engine - layer effects: shadows, glows, bevel, satin, overlays and strokes that follow a layer's shape and
// are never pixels of it. An effect is a few numbers; what it needs drawn is one or two grey planes ("covers") worked
// out from the layer's shape, kept with the layer, and moved with it. Only the tiles under a brush are made again.
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/Json.h"
#include "qd/photo/Compositor.h"
#include "qd/photo/Geometry.h"
#include "qd/photo/Raster.h"

namespace qd::photo {

struct GradientFill {
    enum class Style : uint8_t { Linear, Radial, Angle, Reflected, Diamond } style = Style::Linear;
    float angle = 90, scale = 1;
    bool reverse = false;
    float right = 0, down = 0;  // its middle, moved by parts of the shape
    enum class Method : uint8_t { Classic, Perceptual, Linear, Smooth, Plain } method = Method::Classic;  // how one colour becomes the next
    float smoothness = 1;       // how much slower that is next to a stop
    std::vector<std::pair<float, std::array<uint8_t, 3>>> colours{{0.0f, {0, 0, 0}}, {1.0f, {255, 255, 255}}};
    std::vector<std::pair<float, float>> alphas{{0.0f, 1.0f}, {1.0f, 1.0f}};
    friend bool operator==(const GradientFill&, const GradientFill&) = default;
};

struct Effect {
    enum class Type : uint8_t { DropShadow, InnerShadow, OuterGlow, InnerGlow, Bevel, Satin, ColourOverlay, GradientOverlay, Stroke, PatternOverlay, Count } type = Type::DropShadow;
    bool on = true;
    Blend blend = Blend::Normal;
    float opacity = 1;
    Colour colour{0, 0, 0, 255};
    float angle = 120, distance = 0, size = 0, spread = 0;  // degrees to the light, pixels, pixels, 0..1
    bool precise = false;     // glows: an even fall by the distance to the edge, not a soft one
    std::vector<std::pair<float, float>> contour;  // shadows, glows, satin: 0..255 what a fall becomes; empty = itself
    float range = 0.5f;       // glows: which part of the fall is solid
    bool knocksOut = true;    // drop shadow: not seen through a layer whose fill is low
    bool fromCentre = false;  // inner glow
    bool invert = false;      // satin
    enum class Side : uint8_t { Outside, Inside, Center } side = Side::Outside;  // stroke
    bool useGradient = false; // stroke and glows: `gradient` instead of `colour`; a glow goes through it from the edge outwards
    GradientFill gradient;
    std::string pattern;      // pattern overlay, and a stroke that has one: its id (Pattern.h)
    float patternScale = 1, patternAngle = 0, patternX = 0, patternY = 0;  // its corner, in the layer's own pixels
    // Bevel: blend, opacity and colour are the lit side's.
    float altitude = 30, depth = 1, soften = 0;
    enum class Bevel : uint8_t { Inner, Outer, Emboss, Pillow } bevel = Bevel::Inner;
    bool up = true, hard = false;
    Blend shadeBlend = Blend::Multiply;
    float shadeOpacity = 0.75f;
    Colour shade{0, 0, 0, 255};
    friend bool operator==(const Effect&, const Effect&) = default;
};

struct Effects {
    std::vector<Effect> list;  // as a panel lists them: the topmost first
    bool on = true;
    bool asGroup = false;      // what lies inside the shape becomes the layer's own colour before it blends
    bool active() const;       // anything to draw at all
    float reach() const;       // how far past the shape they are seen, in pixels
    friend bool operator==(const Effects&, const Effects&) = default;
};

// The layer's shape, 0..255, for a rectangle of its own coordinates.
using ShapeReader = std::function<void(const Rect& r, uint8_t* grey)>;

// The covers of a layer's effects, for the shape they were made from.
struct EffectCovers {
    std::vector<int64_t> stamp;   // what they were made from; another one means they are old
    std::vector<std::shared_ptr<const Raster>> keep;  // what the stamp names by address stays alive with it
    std::shared_ptr<const Effects> effects;
    Rect shape;                   // what the shape covers
    std::vector<Raster> covers;   // in the order paintsOf() names them
    std::vector<Raster> pictures;  // patterns laid out over the shape; empty for the others
    std::vector<std::vector<std::array<float, 4>>> gradients;  // 1025 steps each, straight colour and opacity
};
std::shared_ptr<EffectCovers> makeCovers(std::shared_ptr<const Effects> effects, const ShapeReader& shape, const Rect& inked);
void remakeCovers(EffectCovers& covers, const ShapeReader& shape, const Rect& changed, const Rect& inked);

// How the compositor draws them. `at` is the layer's place at that level. The result points into `covers`.
std::vector<Paint> paintsOf(const EffectCovers& covers, Rect at, int level);

// `area` painted with a gradient that lies over `box`.
Raster painted(const GradientFill& gradient, const Rect& box, const Rect& area);

// ---- as text: what commands, documents and the interface use
std::string_view effectId(Effect::Type t);
Effect effectOf(Effect::Type t);                    // as a new one comes
bool effectFromId(std::string_view id, Effect::Type& out);
Json effectJson(const Effect& e);
Effect effectFrom(const Json& j, Effect base);      // the values j has, over base
Json effectsJson(const Effects& e);
Effects effectsFrom(const Json& j);
Json describeEffects();                             // every kind, its values and their ranges

} // namespace qd::photo

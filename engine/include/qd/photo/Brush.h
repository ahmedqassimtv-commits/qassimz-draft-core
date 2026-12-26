#pragma once
// Draft Core engine - what a brush is: its tip, and everything about it that changes along a stroke. Stroke (Paint.h)
// makes the marks. A brush travels as JSON between the program and the engine, and comes out of and goes into .abr files.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Result.h"
#include "qd/photo/Compositor.h"

namespace qd::photo {

// A tip made of a picture. Documents and brushes name one by its id; the pixels are kept once, as patterns are.
struct BrushTip {
    std::string id, name;
    int width = 0, height = 0;
    std::vector<uint8_t> grey;  // width x height, 255 where it paints
    std::vector<std::vector<uint8_t>> smaller = {};  // half as large, and half of that: keepTip makes them
};
using BrushTipPtr = std::shared_ptr<const BrushTip>;
void keepTip(BrushTipPtr tip);          // from now on known by its id; the first one of an id stays
BrushTipPtr tipOf(std::string_view id);  // null when nobody brought it
std::vector<BrushTipPtr> knownTips();

// What the hand that holds the pen does at a point. A mouse is an upright pen pressed fully.
struct Pen {
    float pressure = 1;
    float tilt = 0;     // 0 upright .. 1 lying down
    float leaning = 0;  // which way it leans, degrees against the clock
    float turn = 0;     // round its own axis, degrees
    float wheel = 1;
    constexpr Pen() = default;
    constexpr Pen(float p) : pressure(p) {}  // NOLINT(google-explicit-constructor): most callers know nothing else
};

// How one value moves along a stroke: something drives it between `least` and all of it, and chance takes some away.
struct Sway {
    enum class By : uint8_t { Off, Fade, Pressure, Tilt, Wheel, FirstWay, Way, FirstTurn, Turn, Count };
    By by = By::Off;
    int steps = 25;    // for Fade: how many marks it lasts
    float jitter = 0;  // 0..1, but 0..10 where it says how far marks scatter
    float least = 0;   // 0..1
};

// How a texture, or the second tip of a dual brush, bites into what the first one laid.
enum class Grain : uint8_t { Multiply, Subtract, Darken, Overlay, ColorDodge, ColorBurn, LinearBurn, HardMix, LinearHeight, Height, Count };

struct Brush {
    float size = 60;       // pixels across
    float hardness = 0.8f; // how much of the radius is solid
    float opacity = 1;     // the most a whole stroke can cover
    float flow = 1;        // what each dab adds
    float spacing = 0;     // of the size; 0 picks one that leaves no steps
    bool pressureSize = false, pressureFlow = false;

    // The tip
    std::string tip = {};           // the id of one made of a picture; empty: round
    float angle = 0, roundness = 1; // degrees against the clock; how high for its width
    bool flipX = false, flipY = false;
    bool pencil = false;            // a pixel is painted or not, never partly
    Blend mode = Blend::Normal;
    enum class Under : uint8_t { No, Behind, Clear };
    Under under = Under::No;        // the two modes only paint has

    // Shape Dynamics
    bool shapes = false;
    Sway sizes = {}, angles = {}, rounds = {.least = 0.25f};
    float tiltScale = 2;
    bool flipsX = false, flipsY = false, projected = false;

    // Scattering
    bool scatters = false, bothWays = false;
    Sway scatter = {}, counts = {};
    int count = 1;

    // Texture
    bool textured = false, textureInvert = false, textureEach = false;
    std::string texture = {};  // a pattern's id
    float textureScale = 1, textureBright = 0, textureContrast = 0, depth = 1;  // -1..1 for the two in the middle
    Grain grain = Grain::Multiply;
    Sway depths = {};

    // Dual Brush: what the first tip lays shows only where the second has been too
    struct Second {
        std::string tip = {};
        float size = 30, hardness = 1, angle = 0, roundness = 1, spacing = 0.25f;
        bool flipX = false, flipY = false, flips = false, bothWays = false;
        Sway scatter = {}, counts = {};
        int count = 1;
        Grain grain = Grain::Multiply;
    };
    bool dual = false;
    Second second = {};

    // Color Dynamics: jitters 0..1, purity -1..1
    bool colours = false, coloursEach = true;
    Sway inks = {};  // between the front colour and the back one
    float hue = 0, saturation = 0, brightness = 0, purity = 0;
    std::array<uint8_t, 4> back = {255, 255, 255, 255};

    // Transfer
    bool transfers = false;
    Sway opacities = {}, flows = {};

    // Brush Pose: what the pen is said to do, whatever it does
    bool posed = false, poseTilt = false, poseTurn = false, posePressure = false;
    Pen pose = {};

    bool noise = false, wetEdges = false, buildUp = false, keepsTexture = false;
    bool smooth = false;       // corners between two reports of the mouse are rounded
    float smoothing = 0;       // 0..1: how far the line lags behind the hand
    bool pulled = false;       // it is dragged by a string, and stands still while the string is slack
    bool catchesUp = true, catchesUpAtEnd = true;

    // What only some tools ask for
    std::string pattern = {};    // Pattern Stamp
    float wet = 0.8f, load = 0.5f, mix = 0.5f;  // Mixer Brush: how much it picks up, how long its paint lasts, how much of what it lays was picked up
    bool finger = false;         // Smudge begins with the front colour on it
    float tolerance = 0.3f;      // Color Replacement, Background Eraser: how unlike the colour under the middle may be
    enum class Look : uint8_t { Always, Once, Back, Count };
    Look look = Look::Always;    // where that colour comes from: under each mark, under the first, or the back colour
    bool sparesFront = false;    // Background Eraser leaves the front colour alone

    bool pieces = true;          // Spot Healing: made again from pieces of what is round it; else the nearest like place

    // Symmetry: every mark is made again on the other sides of these axes
    enum class Fold : uint8_t { Off, Upright, Level, Both, Diagonal, Radial, Mandala, Count };
    Fold fold = Fold::Off;
    float foldX = 0, foldY = 0;
    int folds = 5;
};

Json brushToJson(const Brush& brush);
Brush brushFromJson(const Json& j, Brush start = {});  // what it does not say stays as `start` has it

// A brush with a name, in a group of the Brushes panel ("Dry Media/Chalk" is one group inside another).
struct BrushPreset {
    std::string name, group;
    Brush brush;
};
std::vector<BrushPreset> ownBrushes();  // the ones the program comes with, all drawn by it

// Photoshop's brush files. Reading one makes its tips and patterns known. What is not understood is left out, and
// `notes` says what.
Result<std::vector<BrushPreset>> readAbr(std::span<const uint8_t> bytes, std::vector<std::string>* notes = nullptr);
std::vector<uint8_t> writeAbr(std::span<const BrushPreset> brushes);

class Document;
// What is selected in it, or all of it, as a tip: dark paints, white and what is clear do not. Known from then on.
Result<BrushTipPtr> tipFrom(const Document& doc, const std::string& name);

// ---- for the engine itself
// One mark of a tip, wherever it lies.
struct Mark {
    float x = 0, y = 0, size = 1, angle = 0, round = 1;
    bool flipX = false, flipY = false;
};
// The pixels it touches, and how much of each it covers, 0..1. `tip` null is a round one of that hardness.
Rect boxOf(const Mark& mark, const BrushTip* tip);
void coverOf(const Mark& mark, const BrushTip* tip, float hardness, bool pencil, const Rect& box, std::span<float> out);
float bitten(Grain grain, float cover, float grey, float depth);  // both 0..1
// A stroke of the brush drawn across a w x h picture, as the panels show it: how much of each pixel it covers.
std::vector<uint8_t> strokePreview(const Brush& brush, int w, int h);

} // namespace qd::photo

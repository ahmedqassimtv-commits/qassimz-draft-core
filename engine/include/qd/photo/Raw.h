#pragma once
// Draft Core engine - developing a photograph as a darkroom does: light, colour, the detail in it and the lens it came
// through, all of it said by one list of values and worked out in one pass from the pixels as they were.
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/Json.h"
#include "qd/photo/Filters.h"

namespace qd::photo {

// One slider: where it stands in the window, its limits and where it starts.
struct RawValue {
    std::string_view id, label, panel, group;
    double min = 0, max = 0, start = 0;
    std::string_view unit;
    int digits = 0;
};
std::span<const RawValue> rawValues();       // of the whole picture
std::span<const RawValue> rawLocalValues();  // of a mask
using RawNumbers = std::map<std::string, double, std::less<>>;  // only what differs from the start

struct RawPoint { float x = 0, y = 0; };
struct RawStroke {
    std::vector<RawPoint> points;  // document pixels
    float size = 100, feather = 0.5f, flow = 1;
    bool erase = false;
};
// Where a part of the values applies.
struct RawMask {
    std::string name, kind = "linear";  // linear | radial | brush | light | colour
    bool on = true, invert = false;
    float amount = 1;                   // of everything it does, 0..2
    RawPoint from, to;                  // linear: from all of it to none; radial: the middle and the corner of its box
    float turn = 0, feather = 0.5f;     // radial: degrees; how soft
    float low = 0, high = 1, soft = 0.1f;  // light: from which to which; colour: how near is near
    std::array<float, 3> colour{0, 0, 0};  // 0..1
    std::vector<RawStroke> strokes;
    RawNumbers values;
};
struct RawSpot {  // a colour picked in the picture, and what becomes of those like it
    std::array<float, 3> hsl{0, 0, 0};  // 0..1
    float hue = 0, saturation = 0, luminance = 0, variance = 0, range = 0.5f;  // -1..1, range 0..1
};

struct Raw {
    RawNumbers numbers;
    using Curve = std::vector<std::pair<float, float>>;  // 0..255
    std::array<Curve, 4> curves;                         // all, red, green, blue; empty: straight
    std::string glow = "bloom";                          // bloom | diffusion | halation | motion | streak
    std::string vignette = "highlights";                 // highlights | colour | paint
    bool grey = false;                                   // black and white, by the mixer's own row
    std::vector<RawSpot> spots;
    std::vector<RawMask> masks;

    double number(std::string_view id) const;
    void set(std::string_view id, double v);  // kept inside its limits
    bool plain() const;                       // it changes nothing
};
Json rawToJson(const Raw& raw);  // without what stands where it starts
Raw rawFromJson(const Json& j);  // whatever is in it, kept inside the limits

// The pixels of a layer with smaller copies of them, so that a small picture of it is quick and does not flicker.
class RawSource {
public:
    RawSource() = default;
    RawSource(std::vector<uint8_t> rgba, const Rect& at);
    const Rect& area() const noexcept { return m_at; }
    bool empty() const noexcept { return m_levels.empty(); }
    // Premultiplied 0..1, at a point in document pixels; `step`: how many of them one pixel of the result covers.
    std::array<float, 4> at(double x, double y, double step) const;
    const std::array<float, 3>& air() const noexcept { return m_air; }  // the colour of what is far away, for haze: of all of it, whatever is seen

private:
    struct Level { int w = 0, h = 0; std::vector<uint8_t> px; };
    std::vector<Level> m_levels;
    Rect m_at;
    std::array<float, 3> m_air{1, 1, 1};
};
struct RawFrame {        // what is asked for: `w` x `h` pixels from x, y of the document, `scale` of them to one of its own
    double x = 0, y = 0, scale = 1;
    int w = 0, h = 0;
};
struct RawSeen { std::array<std::array<uint32_t, 256>, 3> count{}; };  // how many pixels of red, green and blue have each value
// Straight 8-bit RGBA. `show`: 0 the picture; 1 + n: where mask n reaches, in red over it.
std::vector<uint8_t> develop(const Raw& raw, const RawSource& from, const RawFrame& frame, RawSeen* seen = nullptr, int show = 0);

// ---- what the picture says by itself
void rawAuto(const RawSource& from, Raw& raw);  // the Light and Color sliders from how its tones lie
std::pair<double, double> rawNeutral(std::array<float, 3> rgb);  // temperature and tint that make this colour grey; 0..1, as encoded
enum class Upright : uint8_t { Off, Auto, Level, Vertical, Full };
void rawUpright(const RawSource& from, Upright how, Raw& raw);   // turns and leans the picture until its edges stand

} // namespace qd::photo

#pragma once
// Draft Core engine - developing a photograph as a darkroom does: light, colour, the detail in it and the lens it came
// through, all of it said by one list of values and worked out in one pass from the pixels as they were.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/Json.h"
#include "qd/photo/Adjust.h"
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
    std::string how = "add";            // of a part: add | subtract | intersect
    std::vector<RawMask> parts;         // what is put to it, taken from it or kept of it, one after the other
};
// A place that is mended before anything else is done, in the pixels as they were.
struct RawFix {
    std::string kind = "remove";        // remove | heal | clone | eye
    std::vector<RawPoint> points;       // of the picture before it was leaned or turned
    float size = 40, feather = 0.3f, opacity = 1;
    bool found = true;                  // the place to take from is found by itself; else it is `by` away
    int byX = 0, byY = 0;
};
struct RawLook {  // a table of colours laid over the picture, as strong as `amount`: 0..2
    std::string name, file;             // one of rawLooks(), or a .cube file by its path
    float amount = 1;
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
    std::vector<RawFix> fixes;
    RawLook look;                                        // the profile
    std::vector<RawLook> tables;                         // up to three, after the grading
    std::vector<std::array<float, 4>> guides;            // up to four lines that should stand or lie, x y x y, of the picture before it was leaned
    std::optional<std::array<float, 2>> white;           // of a camera's file: the light it was taken in, kelvin and tint; none: as the camera saw it
    bool fit = false;                                    // as much larger as it takes to have no empty corner

    double number(std::string_view id) const;
    void set(std::string_view id, double v);  // kept inside its limits
    bool plain() const;                       // it changes nothing
};
Json rawToJson(const Raw& raw);  // without what stands where it starts
Raw rawFromJson(const Json& j);  // whatever is in it, kept inside the limits

struct RawProfile { std::string_view group, name; };
std::span<const RawProfile> rawLooks();
std::shared_ptr<const Cube> rawTable(const RawLook& look);  // none when nobody knows it or the file is not there

// From a point of the result to where it was in the picture, and back: the lean, the turn, the size and the lens.
class RawMap {
public:
    RawMap(const Raw& raw, const Rect& area);
    bool moves() const noexcept { return m_moves; }
    bool under(double& x, double& y) const noexcept;  // false: from behind the camera
    void over(double& x, double& y) const noexcept;

private:
    Rect m_area;
    double m_half = 1, m_midX = 0, m_midY = 0, m_vert = 0, m_hori = 0, m_cos = 1, m_sin = 0, m_size = 1, m_wide = 1, m_bulge = 0, m_offX = 0, m_offY = 0;
    bool m_moves = false;
};

// The pixels of a layer with smaller copies of them, so that a small picture of it is quick and does not flicker.
// How the numbers of a sensor become a picture. Their light is as it was, with white brighter than the page can be.
struct RawCamera {
    std::array<float, 9> toPicture{1, 0, 0, 0, 1, 0, 0, 0, 1};  // from the sensor's colours, balanced as the camera chose
    std::array<float, 9> fromXyz{};                             // the sensor's colours of a light, before they are balanced
    std::array<float, 3> balance{1, 1, 1};
    std::array<float, 2> seen{5500, 0};                         // kelvin and tint of the light it was taken in
    std::vector<float> bend;                                    // the look of film, from encoded 0..kRawTop to encoded 0..1
    float bent(float v) const noexcept { const float t = std::clamp(v / 2.0f, 0.0f, 1.0f) * static_cast<float>(bend.size() - 1); const auto i = std::min(bend.size() - 2, static_cast<size_t>(t)); return bend[i] + (bend[i + 1] - bend[i]) * (t - static_cast<float>(i)); }
};
inline constexpr float kRawTop = 2;  // the brightest that is kept of a camera's file, encoded: more than two stops over white
std::array<float, 3> rawBalance(const RawCamera& camera, std::array<float, 2> light);         // what makes grey grey under it
std::array<float, 2> rawLight(const RawCamera& camera, const std::array<float, 3>& balance);  // kelvin and tint

class RawSource {
public:
    RawSource() = default;
    RawSource(std::vector<uint8_t> rgba, const Rect& at);
    RawSource(std::vector<uint16_t> rgba, const Rect& at, std::shared_ptr<const RawCamera> camera);  // 65535 is kRawTop
    const std::shared_ptr<const RawCamera>& camera() const noexcept { return m_camera; }
    std::vector<uint8_t> bytes() const;                       // of the full size, eight bits each
    RawSource with(const std::vector<uint8_t>& bytes) const;  // the same picture where they are the same, and else these
    const Rect& area() const noexcept { return m_at; }
    bool empty() const noexcept { return m_levels.empty(); }
    // Premultiplied 0..1, at a point in document pixels; `step`: how many of them one pixel of the result covers.
    std::array<float, 4> at(double x, double y, double step) const;
    const std::array<float, 3>& air() const noexcept { return m_air; }  // the colour of what is far away, for haze: of all of it, whatever is seen

private:
    struct Level { int w = 0, h = 0; std::vector<uint8_t> px; std::vector<uint16_t> deep; };  // one of the two
    void levels();
    std::shared_ptr<const RawCamera> m_camera;
    std::vector<Level> m_levels;
    Rect m_at;
    std::array<float, 3> m_air{1, 1, 1};
};
// The same picture with its places mended; what was mended the last time is not done again when more is asked for.
class RawFixed {
public:
    const RawSource& of(const Raw& raw, const RawSource& from);

private:
    std::vector<std::string> m_done;
    std::vector<uint8_t> m_px;
    RawSource m_source;
};
// Where a place would take from: how far away, in pixels of the picture; nothing when none is like it.
std::array<int, 2> rawPlace(const RawFix& fix, const RawSource& from);

struct RawFrame {        // what is asked for: `w` x `h` pixels from x, y of the document, `scale` of them to one of its own
    double x = 0, y = 0, scale = 1;
    int w = 0, h = 0;
};
struct RawSeen { std::array<std::array<uint32_t, 256>, 3> count{}; };  // how many pixels of red, green and blue have each value
// Straight 8-bit RGBA. `show`: 0 the picture; 1 + n: where mask n reaches, in red over it; kRawEdges: what is made
// sharper, white; kRawDust - n: small spots white on black, `n` 0..100 for how faint they may be. `from` is taken as it
// is: its places are mended by RawFixed before.
inline constexpr int kRawEdges = -1, kRawDust = -100;
std::vector<uint8_t> develop(const Raw& raw, const RawSource& from, const RawFrame& frame, RawSeen* seen = nullptr, int show = 0);

// ---- what the picture says by itself
void rawAuto(const RawSource& from, Raw& raw);  // the Light and Color sliders from how its tones lie
std::array<float, 2> rawNeutralLight(const RawCamera& camera, std::array<float, 3> rgb);  // the light that makes this colour grey; as it was, encoded, before it is bent
std::pair<double, double> rawNeutral(std::array<float, 3> rgb);  // temperature and tint that make this colour grey; 0..1, as encoded
enum class Upright : uint8_t { Off, Auto, Level, Vertical, Full, Guided };  // guided: by raw.guides, two of them at least
void rawUpright(const RawSource& from, Upright how, Raw& raw);   // turns and leans the picture until its edges stand

} // namespace qd::photo

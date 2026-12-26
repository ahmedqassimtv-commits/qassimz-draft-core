#pragma once
// Draft Core engine - colour adjustments: the same numbers whether they sit in a layer above the picture (nothing
// below is touched) or are written into a layer's pixels (Image > Adjustments).
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace qd::photo {

// A table of colours for colours (a .cube file): `size` steps of red, of green and of blue, red the fastest, each three
// numbers from 0 to 1. Between its points a colour is worked out from the four corners of the tetrahedron it is in.
struct Cube {
    std::string name;
    int size = 0;
    std::vector<float> rgb;
    std::array<float, 3> low{0, 0, 0}, high{1, 1, 1};  // the colours its first and last steps stand for
    void apply(float& r, float& g, float& b) const noexcept;
    friend bool operator==(const Cube&, const Cube&) = default;
};
std::optional<Cube> cubeFromText(std::string_view text);  // what a .cube file says; nothing when it says something else
std::string cubeToText(const Cube& cube);

// What the user set: a type and its values. Unknown values are ignored and missing ones take the type's default.
struct Adjustment {
    std::string type;  // "levels", "curves", ... (adjustmentTypes)
    std::vector<std::pair<std::string, double>> values;
    using Points = std::vector<std::pair<float, float>>;
    Points points;                 // curves: 0..255, by x
    std::array<Points, 3> single;  // curves of red, green and blue by themselves, before `points`; empty = straight
    std::array<uint8_t, 3> dark{0, 0, 0}, light{255, 255, 255};  // gradient map ends; photo filter and the tint of black & white use `light`
    std::vector<std::pair<float, std::array<uint8_t, 3>>> ramp;  // gradient map: every stop, 0..1; empty = `dark` to `light`
    std::shared_ptr<const Cube> cube;  // color lookup
    float middle = 127.0f / 255;       // the old contrast spreads from here; from the picture's own middle when it is applied to one

    double value(std::string_view name) const;  // the type's default when not set
    void set(std::string_view name, double v);  // kept inside the type's limits
    friend bool operator==(const Adjustment&, const Adjustment&) = default;  // a cube is the same by address
};

struct AdjustValue {
    std::string_view name, label;
    double min, max, start;
    std::string_view unit;
    std::string_view channel{};  // the part of the picture it is for: a channel, a range of colours, the shadows
};
struct AdjustType {
    std::string_view id, label, icon;
    std::vector<AdjustValue> values;
    enum class Extra : uint8_t { None, Curve, OneColour, TwoColours, Table } extra = Extra::None;
    std::string_view whole{};                // what the values without a channel are for, where others have one
    std::vector<std::pair<std::string_view, std::string_view>> parts{};  // the channels, with their names
};
std::span<const AdjustType> adjustmentTypes();
const AdjustType* adjustmentType(std::string_view id);

// An adjustment made ready to run. Colours are 0..1 in the document's own encoding.
class Adjuster {
public:
    explicit Adjuster(const Adjustment& a);
    explicit Adjuster(const std::array<float, 256>& curve);  // one curve for the three channels, 0..1
    void apply(float& r, float& g, float& b) const noexcept;
    void apply(std::span<uint8_t> rgba) const noexcept;  // straight 8-bit pixels; alpha stays

    enum class Way : uint8_t { Nothing, Table, Vibrance, Hue, BlackWhite, Filter, Threshold, Map, HueRanges, Mixer, Selective, Ramp, Cube };
    // What it is made of, for the same on a graphics card.
    Way way() const noexcept { return m_way; }
    const std::array<std::array<float, 1025>, 3>& tables() const noexcept { return m_table; }
    const std::array<float, 8>& numbers() const noexcept { return m_n; }
    const std::array<float, 3>& first() const noexcept { return m_a; }
    const std::array<float, 3>& second() const noexcept { return m_b; }

private:
    float look(int channel, float v) const noexcept;
    Way m_way = Way::Nothing;
    std::array<std::array<float, 1025>, 3> m_table{};
    std::array<float, 8> m_n{};
    std::array<float, 3> m_a{}, m_b{};
    struct Range { float from = 0, solid = 0, until = 0, to = 0, hue = 0, saturation = 0, lightness = 0; };  // of hues, in turns
    void hue(float& r, float& g, float& b) const noexcept;
    void selective(float& r, float& g, float& b) const noexcept;
    std::vector<Range> m_ranges;
    std::vector<float> m_more;  // the mixer's rows, selective colour's inks, the ramp
    std::shared_ptr<const qd::photo::Cube> m_cube;
};

// The curve through `points` (a natural cubic, flat outside them) at v; both 0..255.
float curveAt(std::span<const std::pair<float, float>> points, float v);

} // namespace qd::photo

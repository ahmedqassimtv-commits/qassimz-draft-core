#pragma once
// Pushing a picture about as if it were wet: every stroke bends a net laid over the layer, and the picture is read
// through the net. What was done is a list of strokes, so it can be kept, played again and undone.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/photo/Geometry.h"
#include "qd/photo/Raw.h"

namespace qd::photo {

struct LiquidStroke {
    // warp | twirl | twirlBack | pucker | bloat | push | reconstruct | smooth | freeze | thaw: along the points;
    // maskNone | maskAll | maskInvert | restore | fade (by `amount`): of all of it.
    std::string tool = "warp";
    float size = 100, density = 50, pressure = 100, rate = 80, amount = 0;  // document pixels; 0..100
    bool pin = true;  // the edges of the picture stay
    std::vector<std::array<float, 3>> points;  // x, y, and how long the brush was held there in seconds
};
Json liquidToJson(std::span<const LiquidStroke> strokes);
std::vector<LiquidStroke> liquidFromJson(const Json& j);  // whatever is in it, kept inside the limits

class LiquidNet {
public:
    LiquidNet() = default;
    explicit LiquidNet(const Rect& area);
    const Rect& area() const noexcept { return m_at; }
    bool plain() const noexcept;  // nothing is moved
    void play(const LiquidStroke& stroke) { begin(stroke); for (size_t i = 0; i < stroke.points.size(); ++i) to(stroke, i); }
    // The same as it is drawn: begin with one that has no points yet, and then each point as it comes.
    void begin(const LiquidStroke& stroke);
    void to(const LiquidStroke& stroke, size_t point);
    std::array<float, 2> moved(double x, double y) const;  // where the pixel here comes from, as a distance
    float held(double x, double y) const;                  // how much it is frozen, 0..1

private:
    template <typename Fn> void under(float x, float y, float radius, float density, Fn&& fn);
    void dab(const LiquidStroke& s, float x, float y, float dx, float dy, float seconds);
    Rect m_at;
    float m_step = 1;
    int m_w = 0, m_h = 0;
    std::vector<std::array<float, 2>> m_by;
    std::vector<float> m_ice;
    float m_left = 0;  // of the way to the next dab
};
// `shows`: 0 the picture, 1 with what is frozen in red.
std::vector<uint8_t> liquified(const LiquidNet& net, const RawSource& from, const RawFrame& frame, bool pin, bool ice = false, std::array<uint8_t, 3> iceColour = {255, 40, 40});

}  // namespace qd::photo

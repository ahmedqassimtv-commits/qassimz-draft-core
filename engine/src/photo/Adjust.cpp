#include "qd/photo/Adjust.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace qd::photo {
namespace {

using Extra = AdjustType::Extra;

const std::vector<AdjustType>& types() {
    static const std::vector<AdjustType> all{
        {"brightness", "Brightness/Contrast", "brightness", {{"brightness", "Brightness", -150, 150, 0, ""}, {"contrast", "Contrast", -100, 100, 0, ""}, {"legacy", "Use Legacy", 0, 1, 0, "on"}}},
        {"levels", "Levels", "levels", {{"black", "Shadows", 0, 253, 0, ""}, {"gamma", "Midtones", 0.1, 9.99, 1, ""}, {"white", "Highlights", 2, 255, 255, ""}, {"outBlack", "Output black", 0, 255, 0, ""}, {"outWhite", "Output white", 0, 255, 255, ""},
            {"red.black", "Shadows", 0, 253, 0, "", "red"}, {"red.gamma", "Midtones", 0.1, 9.99, 1, "", "red"}, {"red.white", "Highlights", 2, 255, 255, "", "red"}, {"red.outBlack", "Output black", 0, 255, 0, "", "red"}, {"red.outWhite", "Output white", 0, 255, 255, "", "red"},
            {"green.black", "Shadows", 0, 253, 0, "", "green"}, {"green.gamma", "Midtones", 0.1, 9.99, 1, "", "green"}, {"green.white", "Highlights", 2, 255, 255, "", "green"}, {"green.outBlack", "Output black", 0, 255, 0, "", "green"}, {"green.outWhite", "Output white", 0, 255, 255, "", "green"},
            {"blue.black", "Shadows", 0, 253, 0, "", "blue"}, {"blue.gamma", "Midtones", 0.1, 9.99, 1, "", "blue"}, {"blue.white", "Highlights", 2, 255, 255, "", "blue"}, {"blue.outBlack", "Output black", 0, 255, 0, "", "blue"}, {"blue.outWhite", "Output white", 0, 255, 255, "", "blue"}}, Extra::None, "RGB", {{"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}}},
        {"curves", "Curves", "curves", {}, Extra::Curve},
        {"exposure", "Exposure", "exposure", {{"exposure", "Exposure", -20, 20, 0, ""}, {"offset", "Offset", -0.5, 0.5, 0, ""}, {"gamma", "Gamma", 0.1, 9.99, 1, ""}}},
        {"vibrance", "Vibrance", "vibrance", {{"vibrance", "Vibrance", -100, 100, 0, ""}, {"saturation", "Saturation", -100, 100, 0, ""}}},
        {"hue", "Hue/Saturation", "hue", {{"hue", "Hue", -180, 180, 0, "\u00B0"}, {"saturation", "Saturation", -100, 100, 0, ""}, {"lightness", "Lightness", -100, 100, 0, ""}, {"colorize", "Colorize", 0, 1, 0, "on"},
            {"reds.hue", "Hue", -180, 180, 0, "\u00B0", "reds"}, {"reds.saturation", "Saturation", -100, 100, 0, "", "reds"}, {"reds.lightness", "Lightness", -100, 100, 0, "", "reds"}, {"reds.from", "Range from", 0, 360, 315, "\u00B0", "reds"}, {"reds.solid", "Whole from", 0, 360, 345, "\u00B0", "reds"}, {"reds.until", "Whole to", 0, 360, 15, "\u00B0", "reds"}, {"reds.to", "Range to", 0, 360, 45, "\u00B0", "reds"},
            {"yellows.hue", "Hue", -180, 180, 0, "\u00B0", "yellows"}, {"yellows.saturation", "Saturation", -100, 100, 0, "", "yellows"}, {"yellows.lightness", "Lightness", -100, 100, 0, "", "yellows"}, {"yellows.from", "Range from", 0, 360, 15, "\u00B0", "yellows"}, {"yellows.solid", "Whole from", 0, 360, 45, "\u00B0", "yellows"}, {"yellows.until", "Whole to", 0, 360, 75, "\u00B0", "yellows"}, {"yellows.to", "Range to", 0, 360, 105, "\u00B0", "yellows"},
            {"greens.hue", "Hue", -180, 180, 0, "\u00B0", "greens"}, {"greens.saturation", "Saturation", -100, 100, 0, "", "greens"}, {"greens.lightness", "Lightness", -100, 100, 0, "", "greens"}, {"greens.from", "Range from", 0, 360, 75, "\u00B0", "greens"}, {"greens.solid", "Whole from", 0, 360, 105, "\u00B0", "greens"}, {"greens.until", "Whole to", 0, 360, 135, "\u00B0", "greens"}, {"greens.to", "Range to", 0, 360, 165, "\u00B0", "greens"},
            {"cyans.hue", "Hue", -180, 180, 0, "\u00B0", "cyans"}, {"cyans.saturation", "Saturation", -100, 100, 0, "", "cyans"}, {"cyans.lightness", "Lightness", -100, 100, 0, "", "cyans"}, {"cyans.from", "Range from", 0, 360, 135, "\u00B0", "cyans"}, {"cyans.solid", "Whole from", 0, 360, 165, "\u00B0", "cyans"}, {"cyans.until", "Whole to", 0, 360, 195, "\u00B0", "cyans"}, {"cyans.to", "Range to", 0, 360, 225, "\u00B0", "cyans"},
            {"blues.hue", "Hue", -180, 180, 0, "\u00B0", "blues"}, {"blues.saturation", "Saturation", -100, 100, 0, "", "blues"}, {"blues.lightness", "Lightness", -100, 100, 0, "", "blues"}, {"blues.from", "Range from", 0, 360, 195, "\u00B0", "blues"}, {"blues.solid", "Whole from", 0, 360, 225, "\u00B0", "blues"}, {"blues.until", "Whole to", 0, 360, 255, "\u00B0", "blues"}, {"blues.to", "Range to", 0, 360, 285, "\u00B0", "blues"},
            {"magentas.hue", "Hue", -180, 180, 0, "\u00B0", "magentas"}, {"magentas.saturation", "Saturation", -100, 100, 0, "", "magentas"}, {"magentas.lightness", "Lightness", -100, 100, 0, "", "magentas"}, {"magentas.from", "Range from", 0, 360, 255, "\u00B0", "magentas"}, {"magentas.solid", "Whole from", 0, 360, 285, "\u00B0", "magentas"}, {"magentas.until", "Whole to", 0, 360, 315, "\u00B0", "magentas"}, {"magentas.to", "Range to", 0, 360, 345, "\u00B0", "magentas"}},
            Extra::None, "Master", {{"reds", "Reds"}, {"yellows", "Yellows"}, {"greens", "Greens"}, {"cyans", "Cyans"}, {"blues", "Blues"}, {"magentas", "Magentas"}}},
        {"balance", "Color Balance", "balance", {{"red", "Cyan to red", -100, 100, 0, ""}, {"green", "Magenta to green", -100, 100, 0, ""}, {"blue", "Yellow to blue", -100, 100, 0, ""}, {"luminosity", "Preserve Luminosity", 0, 1, 1, "on"},
            {"shadows.red", "Cyan to red", -100, 100, 0, "", "shadows"}, {"shadows.green", "Magenta to green", -100, 100, 0, "", "shadows"}, {"shadows.blue", "Yellow to blue", -100, 100, 0, "", "shadows"}, {"highlights.red", "Cyan to red", -100, 100, 0, "", "highlights"}, {"highlights.green", "Magenta to green", -100, 100, 0, "", "highlights"}, {"highlights.blue", "Yellow to blue", -100, 100, 0, "", "highlights"}},
            Extra::None, "Midtones", {{"shadows", "Shadows"}, {"highlights", "Highlights"}}},
        {"bw", "Black & White", "bw", {{"reds", "Reds", -200, 300, 40, "%"}, {"yellows", "Yellows", -200, 300, 60, "%"}, {"greens", "Greens", -200, 300, 40, "%"}, {"cyans", "Cyans", -200, 300, 60, "%"}, {"blues", "Blues", -200, 300, 20, "%"}, {"magentas", "Magentas", -200, 300, 80, "%"}, {"tint", "Tint", 0, 1, 0, "on"}}, Extra::OneColour},
        {"mixer", "Channel Mixer", "channel-mixer", {{"mono", "Monochrome", 0, 1, 0, "on"},
            {"red.red", "Red", -200, 200, 100, "%", "red"}, {"red.green", "Green", -200, 200, 0, "%", "red"}, {"red.blue", "Blue", -200, 200, 0, "%", "red"}, {"red.constant", "Constant", -200, 200, 0, "%", "red"},
            {"green.red", "Red", -200, 200, 0, "%", "green"}, {"green.green", "Green", -200, 200, 100, "%", "green"}, {"green.blue", "Blue", -200, 200, 0, "%", "green"}, {"green.constant", "Constant", -200, 200, 0, "%", "green"},
            {"blue.red", "Red", -200, 200, 0, "%", "blue"}, {"blue.green", "Green", -200, 200, 0, "%", "blue"}, {"blue.blue", "Blue", -200, 200, 100, "%", "blue"}, {"blue.constant", "Constant", -200, 200, 0, "%", "blue"},
            {"grey.red", "Red", -200, 200, 40, "%", "grey"}, {"grey.green", "Green", -200, 200, 40, "%", "grey"}, {"grey.blue", "Blue", -200, 200, 20, "%", "grey"}, {"grey.constant", "Constant", -200, 200, 0, "%", "grey"}},
            Extra::None, "", {{"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}, {"grey", "Gray"}}},
        {"selective", "Selective Color", "selective-color", {{"absolute", "Absolute", 0, 1, 0, "on"},
            {"reds.cyan", "Cyan", -100, 100, 0, "%", "reds"}, {"reds.magenta", "Magenta", -100, 100, 0, "%", "reds"}, {"reds.yellow", "Yellow", -100, 100, 0, "%", "reds"}, {"reds.black", "Black", -100, 100, 0, "%", "reds"},
            {"yellows.cyan", "Cyan", -100, 100, 0, "%", "yellows"}, {"yellows.magenta", "Magenta", -100, 100, 0, "%", "yellows"}, {"yellows.yellow", "Yellow", -100, 100, 0, "%", "yellows"}, {"yellows.black", "Black", -100, 100, 0, "%", "yellows"},
            {"greens.cyan", "Cyan", -100, 100, 0, "%", "greens"}, {"greens.magenta", "Magenta", -100, 100, 0, "%", "greens"}, {"greens.yellow", "Yellow", -100, 100, 0, "%", "greens"}, {"greens.black", "Black", -100, 100, 0, "%", "greens"},
            {"cyans.cyan", "Cyan", -100, 100, 0, "%", "cyans"}, {"cyans.magenta", "Magenta", -100, 100, 0, "%", "cyans"}, {"cyans.yellow", "Yellow", -100, 100, 0, "%", "cyans"}, {"cyans.black", "Black", -100, 100, 0, "%", "cyans"},
            {"blues.cyan", "Cyan", -100, 100, 0, "%", "blues"}, {"blues.magenta", "Magenta", -100, 100, 0, "%", "blues"}, {"blues.yellow", "Yellow", -100, 100, 0, "%", "blues"}, {"blues.black", "Black", -100, 100, 0, "%", "blues"},
            {"magentas.cyan", "Cyan", -100, 100, 0, "%", "magentas"}, {"magentas.magenta", "Magenta", -100, 100, 0, "%", "magentas"}, {"magentas.yellow", "Yellow", -100, 100, 0, "%", "magentas"}, {"magentas.black", "Black", -100, 100, 0, "%", "magentas"},
            {"whites.cyan", "Cyan", -100, 100, 0, "%", "whites"}, {"whites.magenta", "Magenta", -100, 100, 0, "%", "whites"}, {"whites.yellow", "Yellow", -100, 100, 0, "%", "whites"}, {"whites.black", "Black", -100, 100, 0, "%", "whites"},
            {"neutrals.cyan", "Cyan", -100, 100, 0, "%", "neutrals"}, {"neutrals.magenta", "Magenta", -100, 100, 0, "%", "neutrals"}, {"neutrals.yellow", "Yellow", -100, 100, 0, "%", "neutrals"}, {"neutrals.black", "Black", -100, 100, 0, "%", "neutrals"},
            {"blacks.cyan", "Cyan", -100, 100, 0, "%", "blacks"}, {"blacks.magenta", "Magenta", -100, 100, 0, "%", "blacks"}, {"blacks.yellow", "Yellow", -100, 100, 0, "%", "blacks"}, {"blacks.black", "Black", -100, 100, 0, "%", "blacks"}},
            Extra::None, "", {{"reds", "Reds"}, {"yellows", "Yellows"}, {"greens", "Greens"}, {"cyans", "Cyans"}, {"blues", "Blues"}, {"magentas", "Magentas"}, {"whites", "Whites"}, {"neutrals", "Neutrals"}, {"blacks", "Blacks"}}},
        {"lookup", "Color Lookup", "color-lookup", {}, Extra::Table},
        {"filter", "Photo Filter", "photo-filter", {{"density", "Density", 1, 100, 25, "%"}, {"luminosity", "Preserve Luminosity", 0, 1, 1, "on"}}, Extra::OneColour},
        {"invert", "Invert", "invert", {}},
        {"posterize", "Posterize", "posterize", {{"levels", "Levels", 2, 255, 4, ""}}},
        {"threshold", "Threshold", "threshold", {{"level", "Threshold level", 1, 255, 128, ""}}},
        {"gradientMap", "Gradient Map", "gradient-map", {{"reverse", "Reverse", 0, 1, 0, "on"}}, Extra::TwoColours},
    };
    return all;
}

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float grey(float r, float g, float b) { return 0.3f * r + 0.59f * g + 0.11f * b; }
// The colour with another brightness: moved there, and drawn towards grey where it would leave 0..1.
void brighten(float& r, float& g, float& b, float to) {
    const float d = to - grey(r, g, b);
    r += d; g += d; b += d;
    const float y = grey(r, g, b), lo = std::min({r, g, b}), hi = std::max({r, g, b});
    if (lo < 0) { const float k = y / std::max(1e-6f, y - lo); r = y + (r - y) * k; g = y + (g - y) * k; b = y + (b - y) * k; }
    if (hi > 1) { const float k = (1 - y) / std::max(1e-6f, hi - y); r = y + (r - y) * k; g = y + (g - y) * k; b = y + (b - y) * k; }
    r = clamp01(r); g = clamp01(g); b = clamp01(b);
}
// The light a value stands for, and back: some adjustments are sums of light, not of values.
struct Light {
    std::array<float, 1026> to{};
    std::array<float, 4098> from{};
    Light() {
        for (size_t i = 0; i < to.size(); ++i) { const double v = static_cast<double>(i) / 1024; to[i] = static_cast<float>(v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4)); }
        for (size_t i = 0; i < from.size(); ++i) { const double r = static_cast<double>(i) / 4096, v = r * r; from[i] = static_cast<float>(v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055); }
    }
};
const Light kLight;
template <size_t N> float along(const std::array<float, N>& t, float at) { const auto i = static_cast<size_t>(at); return t[i] + (t[i + 1] - t[i]) * (at - static_cast<float>(i)); }
inline float light(float v) { return along(kLight.to, clamp01(v) * 1024); }
inline float value(float l) { return along(kLight.from, std::sqrt(clamp01(l)) * 4096); }  // evenly in the root, so the dark end is as fine

// Vibrance: colours move towards or away from grey by how much colour they have, in light. The form and its numbers were
// fitted to what Photoshop 28 makes of 40,000 colours; it is within one step of it on average (tools/fotodraft).
void vibrance(float& r, float& g, float& b, float amount) {
    const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    if (d <= 0 || amount == 0) return;
    const float s = d / hi, t = 1 - s;
    float now, k;
    if (amount < 0) {
        const float u = -amount, part = clamp01(0.2492f + t * (1.1085f + t * (-0.1505f - 0.2593f * t)));
        now = s * clamp01(1 - part * (u + 0.0586f * u * (1 - u)));
        k = 1.75f * u * s * t;
    } else {
        // Skin is spared: reds and oranges move less.
        const float h = hi == r ? (g >= b ? (g - b) / d : 6 + (g - b) / d) : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d;
        constexpr float least = 0.8318f;
        const float u = amount * (h <= 0.5f ? least : h < 5.0f / 6 ? least + (1 - least) * (h - 0.5f) * 3 : h > 5 ? 1 - (1 - least) * (h - 5) : 1.0f);
        now = std::min(1.0f, s * (1 + u * (0.8892f * s * t + 1.5829f * std::pow(1 - hi, 0.8452f) * std::pow(t, 2.0822f))));
        k = -0.4945f * u * s * t;
    }
    const float top = hi * (1 - k * (1 - hi)), low = top * (1 - now), by = (top - low) / d;
    r = low + (r - lo) * by;
    g = low + (g - lo) * by;
    b = low + (b - lo) * by;
}

// What Brightness makes of every eighth value from 0 to 255, for some of its settings: read off Photoshop 28. Between two
// settings it is between their curves.
struct Brighter { float amount; std::array<float, 33> to; };
constexpr std::array<Brighter, 9> kBrighter{{
    {-150, {0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37, 40, 44, 47, 50, 53, 56, 60, 63, 67, 71, 75, 79, 85, 90, 97, 106, 116, 131, 156, 255}},
    {-100, {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64, 68, 73, 77, 82, 87, 92, 98, 104, 111, 118, 127, 136, 147, 160, 177, 204, 255}},
    {-50, {0, 6, 12, 18, 23, 29, 35, 41, 47, 53, 58, 64, 70, 76, 82, 88, 93, 99, 105, 112, 118, 125, 132, 140, 148, 156, 165, 175, 186, 198, 212, 230, 255}},
    {-20, {0, 7, 14, 21, 28, 35, 42, 49, 56, 63, 71, 78, 85, 92, 99, 106, 113, 120, 127, 134, 141, 148, 156, 163, 171, 179, 187, 196, 205, 215, 227, 240, 255}},
    {0, {0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112, 120, 128, 136, 144, 152, 160, 168, 176, 184, 192, 200, 208, 216, 224, 232, 240, 248, 255}},
    {20, {0, 9, 18, 27, 36, 45, 54, 64, 73, 82, 91, 100, 109, 118, 127, 136, 145, 154, 163, 172, 181, 189, 197, 205, 212, 220, 226, 233, 238, 243, 248, 252, 255}},
    {50, {0, 11, 22, 33, 44, 55, 66, 77, 88, 99, 110, 121, 132, 142, 152, 162, 171, 180, 188, 196, 203, 210, 217, 223, 228, 233, 238, 242, 246, 249, 251, 254, 255}},
    {100, {0, 15, 30, 45, 60, 75, 90, 105, 120, 135, 149, 161, 173, 184, 193, 202, 209, 216, 222, 227, 232, 236, 240, 243, 245, 247, 249, 250, 252, 253, 253, 254, 255}},
    {150, {0, 21, 41, 62, 82, 103, 124, 144, 162, 179, 193, 205, 214, 222, 229, 234, 239, 242, 245, 247, 249, 250, 251, 252, 253, 253, 254, 254, 254, 255, 255, 255, 255}},
}};
float brighter(float amount, float v) {  // v: 0..255
    size_t k = 1;
    while (k + 1 < kBrighter.size() && kBrighter[k].amount < amount) ++k;
    const auto on = [v](const Brighter& b) {  // a smooth line through its points
        std::array<std::pair<float, float>, 33> p;
        for (size_t i = 0; i < 33; ++i) p[i] = {std::min(255.0f, static_cast<float>(i) * 8), b.to[i]};
        return curveAt(p, v);
    };
    const float t = std::clamp((amount - kBrighter[k - 1].amount) / (kBrighter[k].amount - kBrighter[k - 1].amount), 0.0f, 1.0f);
    return on(kBrighter[k - 1]) * (1 - t) + on(kBrighter[k]) * t;
}

// Between two stops of a gradient: slower next to them, as Photoshop's are.
inline float eased(float u) { return 0.5f * u + 0.5f * u * u * (3 - 2 * u); }
constexpr std::array<const char*, 6> kHues{"reds", "yellows", "greens", "cyans", "blues", "magentas"};
constexpr std::array<const char*, 9> kInks{"reds", "yellows", "greens", "cyans", "blues", "magentas", "whites", "neutrals", "blacks"};

struct Hsl { float h, s, l; };
Hsl toHsl(float r, float g, float b) {
    const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), l = (hi + lo) / 2, d = hi - lo;
    if (d <= 0.0f) return {0, 0, l};
    const float s = d / std::max(1e-6f, 1.0f - std::fabs(2 * l - 1));
    const float h = hi == r ? std::fmod((g - b) / d + 6.0f, 6.0f) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    return {h * 60, std::min(1.0f, s), l};
}
void fromHsl(Hsl c, float& r, float& g, float& b) {
    const float chroma = (1 - std::fabs(2 * c.l - 1)) * c.s, k = c.h / 60, x = chroma * (1 - std::fabs(std::fmod(k, 2.0f) - 1)), m = c.l - chroma / 2;
    const int side = static_cast<int>(k) % 6;
    constexpr int order[6][3] = {{0, 1, 2}, {1, 0, 2}, {2, 0, 1}, {2, 1, 0}, {1, 2, 0}, {0, 2, 1}};
    const float v[3] = {chroma + m, x + m, m};
    r = v[order[side][0]];
    g = v[order[side][1]];
    b = v[order[side][2]];
}
std::array<float, 3> unit(const std::array<uint8_t, 3>& c) { return {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f}; }

} // namespace

std::span<const AdjustType> adjustmentTypes() { return types(); }
const AdjustType* adjustmentType(std::string_view id) {
    const auto it = std::ranges::find(types(), id, &AdjustType::id);
    return it == types().end() ? nullptr : &*it;
}

double Adjustment::value(std::string_view name) const {
    for (const auto& [k, v] : values)
        if (k == name) return v;
    if (const AdjustType* t = adjustmentType(type))
        for (const AdjustValue& v : t->values)
            if (v.name == name) return v.start;
    return 0;
}

void Adjustment::set(std::string_view name, double v) {
    const AdjustType* t = adjustmentType(type);
    if (!t || !std::isfinite(v)) return;
    const auto spec = std::ranges::find(t->values, name, &AdjustValue::name);
    if (spec == t->values.end()) return;
    v = std::clamp(v, spec->min, spec->max);
    const auto it = std::ranges::find(values, name, [](const auto& p) { return std::string_view(p.first); });
    if (it != values.end()) it->second = v;
    else values.emplace_back(name, v);
}

float curveAt(std::span<const std::pair<float, float>> p, float v) {
    const size_t n = p.size();
    if (n == 0) return v;
    if (v <= p.front().first) return p.front().second;
    if (v >= p.back().first) return p.back().second;
    std::vector<float> m(n, 0.0f), u(n, 0.0f);
    for (size_t i = 1; i + 1 < n; ++i) {
        const float wide = std::max(1e-3f, p[i + 1].first - p[i - 1].first), before = std::max(1e-3f, p[i].first - p[i - 1].first), after = std::max(1e-3f, p[i + 1].first - p[i].first);
        const float s = before / wide, q = s * m[i - 1] + 2;
        m[i] = (s - 1) / q;
        u[i] = (6 * ((p[i + 1].second - p[i].second) / after - (p[i].second - p[i - 1].second) / before) / wide - s * u[i - 1]) / q;
    }
    for (size_t i = n - 1; i-- > 0;) m[i] = m[i] * m[i + 1] + u[i];
    size_t k = 1;
    while (k + 1 < n && p[k].first < v) ++k;
    const float h = std::max(1e-3f, p[k].first - p[k - 1].first), a = (p[k].first - v) / h, b = 1 - a;
    return a * p[k - 1].second + b * p[k].second + ((a * a * a - a) * m[k - 1] + (b * b * b - b) * m[k]) * h * h / 6;
}

Adjuster::Adjuster(const Adjustment& a) {
    const auto num = [&](std::string_view n) { return static_cast<float>(a.value(n)); };
    const auto table = [&](auto&& f) {
        m_way = Way::Table;
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i <= 1024; ++i) m_table[static_cast<size_t>(c)][static_cast<size_t>(i)] = clamp01(f(c, static_cast<float>(i) / 1024.0f));
    };
    if (a.type == "brightness") {
        const float k = num("contrast") / 100;
        if (num("legacy") >= 0.5f) {
            // The old way: everything moves by the same amount, then spreads from the middle.
            const float add = num("brightness") / 255, slope = k >= 1 ? 1000.0f : k > 0 ? 1 / (1 - k) : 1 + k;
            const float mid = a.middle;
            table([&](int, float v) { return k > 0 ? (v + add - mid) * slope + mid : (v - mid) * slope + mid + add; });
        } else if (num("brightness") != 0 || k != 0.0f) {
            // Brightness first, black and white where they are. Contrast then lifts one side of the middle and lowers the
            // other by 25 levels at most.
            const std::array<std::pair<float, float>, 4> bend{{{0, 0}, {63, 63 - 25 * k}, {191, 191 + 25 * k}, {255, 255}}};
            const float lift = num("brightness");
            table([&](int, float v) { return clamp01(curveAt(bend, brighter(lift, v * 255)) / 255); });
        }
    } else if (a.type == "levels") {
        struct Level { float lo, hi, g, o0, o1; };
        const auto read = [&](const std::string& of) {
            const float lo = num(of + "black");
            return Level{lo, std::max(lo + 1, num(of + "white")), 1 / num(of + "gamma"), num(of + "outBlack"), num(of + "outWhite")};
        };
        const auto run = [](const Level& l, float v) { return (l.o0 + std::pow(clamp01((v * 255 - l.lo) / (l.hi - l.lo)), l.g) * (l.o1 - l.o0)) / 255; };
        const Level all = read(""), one[3] = {read("red."), read("green."), read("blue.")};
        table([&](int c, float v) { return run(all, run(one[c], v)); });
    } else if (a.type == "curves") {
        const auto run = [](const Adjustment::Points& p, float v) { return p.size() < 2 ? v : std::clamp(curveAt(p, v), 0.0f, 255.0f); };
        table([&](int c, float v) { return run(a.points, run(a.single[static_cast<size_t>(c)], v * 255)) / 255; });
    } else if (a.type == "exposure") {
        const float k = std::exp2(num("exposure")), o = num("offset"), g = 1 / num("gamma");
        table([&](int, float v) { return std::pow(std::max(0.0f, std::pow(v, 2.2f) * k + o), g / 2.2f); });
    } else if (a.type == "balance") {
        // Levels of its own for each channel: the shadows move where black is, the highlights where white is, the midtones
        // the bend between. To keep the light, all three are first moved so that none, or none on the whole, gains by it.
        std::array<std::array<float, 3>, 3> by{};
        const std::array<const char*, 3> parts{"shadows.", "", "highlights."}, names{"red", "green", "blue"};
        for (size_t p = 0; p < 3; ++p) for (size_t c = 0; c < 3; ++c) by[p][c] = num(std::string(parts[p]) + names[c]);
        const bool keep = num("luminosity") >= 0.5f;
        if (keep)
            for (size_t p = 0; p < 3; ++p) {
                const float hi = std::max({by[p][0], by[p][1], by[p][2]}), lo = std::min({by[p][0], by[p][1], by[p][2]});
                for (float& v : by[p]) v -= p == 0 ? hi : p == 2 ? lo : (hi + lo) / 2;
            }
        std::array<std::array<float, 3>, 3> level{};  // black, white, bend
        for (size_t c = 0; c < 3; ++c)
            level[c] = {std::max(0.0f, -by[0][c]) / 255, 1 - std::max(0.0f, by[2][c]) / 255, std::exp2(-(by[1][c] + (keep ? 0 : (by[0][c] + by[2][c]) / 2)) / 100)};
        if (level != std::array<std::array<float, 3>, 3>{{{0, 1, 1}, {0, 1, 1}, {0, 1, 1}}})
            table([&](int c, float v) { const auto& l = level[static_cast<size_t>(c)]; return std::pow(clamp01((v - l[0]) / (l[1] - l[0])), l[2]); });
    } else if (a.type == "invert") {
        table([](int, float v) { return 1 - v; });
    } else if (a.type == "posterize") {
        m_way = Way::Table;
        const float n = std::round(num("levels"));
        // The table is made on whole 8-bit values so a step falls where the document's own values fall.
        for (auto& t : m_table)
            for (int i = 0; i <= 1024; ++i) t[static_cast<size_t>(i)] = std::min(n - 1, std::floor(std::round(static_cast<float>(i) * 255 / 1024) / 256 * n)) / (n - 1);
    } else if (a.type == "vibrance") {
        m_way = Way::Vibrance;
        m_n = {num("vibrance") / 100, num("saturation") / 100};
    } else if (a.type == "hue") {
        m_way = Way::Hue;
        m_n = {num("hue") / 360, num("saturation") / 100, num("lightness") / 100, num("colorize")};
        if (m_n[3] < 0.5f)
            for (const char* name : kHues) {
                const std::string k = std::string(name) + ".";
                const Range r{num(k + "from") / 360, num(k + "solid") / 360, num(k + "until") / 360, num(k + "to") / 360, num(k + "hue") / 360, num(k + "saturation") / 100, num(k + "lightness") / 100};
                if (r.hue != 0 || r.saturation != 0 || r.lightness != 0) { m_ranges.push_back(r); m_way = Way::HueRanges; }
            }
    } else if (a.type == "bw") {
        m_way = Way::BlackWhite;
        m_n = {num("reds") / 100, num("yellows") / 100, num("greens") / 100, num("cyans") / 100, num("blues") / 100, num("magentas") / 100, num("tint")};
        m_a = unit(a.light);
    } else if (a.type == "filter") {
        m_way = Way::Filter;
        m_n = {num("density") / 100, num("luminosity")};
        const auto c = unit(a.light);
        const float R = light(c[0]), G = light(c[1]), B = light(c[2]), k = m_n[0];
        m_b = {1 - k + k * (0.4360747f * R + 0.3850649f * G + 0.1430804f * B) / 0.96422f, 1 - k + k * (0.2225045f * R + 0.7168786f * G + 0.0606169f * B), 1 - k + k * (0.0139322f * R + 0.0971045f * G + 0.7141733f * B) / 0.82521f};
    } else if (a.type == "threshold") {
        m_way = Way::Threshold;
        m_n = {(num("level") - 0.5f) / 255};
    } else if (a.type == "gradientMap") {
        const bool turned = num("reverse") >= 0.5f;
        m_way = Way::Map;
        m_a = unit(turned ? a.light : a.dark);
        m_b = unit(turned ? a.dark : a.light);
        if (a.ramp.size() > 1) {
            m_way = Way::Ramp;
            m_more.resize(1025 * 3);
            for (size_t i = 0; i <= 1024; ++i) {
                const float at = static_cast<float>(turned ? 1024 - i : i) / 1024;
                size_t k = 1;
                while (k + 1 < a.ramp.size() && a.ramp[k].first < at) ++k;
                const float t = eased(clamp01((at - a.ramp[k - 1].first) / std::max(1e-5f, a.ramp[k].first - a.ramp[k - 1].first)));
                const auto one = unit(a.ramp[k - 1].second), two = unit(a.ramp[k].second);
                for (size_t c = 0; c < 3; ++c) m_more[i * 3 + c] = one[c] + (two[c] - one[c]) * t;
            }
        }
    } else if (a.type == "mixer") {
        m_way = Way::Mixer;
        const bool mono = num("mono") >= 0.5f;
        for (const char* to : {"red.", "green.", "blue."}) for (const char* from : {"red", "green", "blue", "constant"}) m_more.push_back(num((mono ? std::string("grey.") : std::string(to)) + from) / 100);
    } else if (a.type == "selective") {
        m_n = {num("absolute")};
        for (const char* k : kInks) for (const char* ink : {".cyan", ".magenta", ".yellow", ".black"}) m_more.push_back(num(std::string(k) + ink) / 100);
        if (std::ranges::any_of(m_more, [](float v) { return v != 0; })) m_way = Way::Selective;
    } else if (a.type == "lookup") {
        if (a.cube && a.cube->size > 1 && a.cube->rgb.size() == static_cast<size_t>(a.cube->size) * a.cube->size * a.cube->size * 3) { m_way = Way::Cube; m_cube = a.cube; }
    }
}

Adjuster::Adjuster(const std::array<float, 256>& curve) : m_way(Way::Table) {
    for (auto& t : m_table)
        for (size_t i = 0; i <= 1024; ++i) {
            const float at = static_cast<float>(i) * 255 / 1024;
            const auto k = std::min<size_t>(254, static_cast<size_t>(at));
            t[i] = clamp01(curve[k] + (curve[k + 1] - curve[k]) * (at - static_cast<float>(k)));
        }
}

float Adjuster::look(int channel, float v) const noexcept {
    const auto& t = m_table[static_cast<size_t>(channel)];
    const float at = clamp01(v) * 1024;
    const auto i = static_cast<size_t>(at);
    return i >= 1024 ? t[1024] : t[i] + (t[i + 1] - t[i]) * (at - static_cast<float>(i));
}

void Adjuster::apply(float& r, float& g, float& b) const noexcept {
    switch (m_way) {
        case Way::Nothing: return;
        case Way::Table:
            r = look(0, r);
            g = look(1, g);
            b = look(2, b);
            return;
        case Way::Vibrance: {
            float R = light(r), G = light(g), B = light(b);
            vibrance(R, G, B, m_n[0]);
            if (const float k = 1 + m_n[1]; k != 1) {  // away from the grey as light as it; blue hardly counts
                const float y = 0.28804f * R + 0.71187f * G + 0.00009f * B;
                R = y + (R - y) * k; G = y + (G - y) * k; B = y + (B - y) * k;
            }
            r = value(R); g = value(G); b = value(B);
            return;
        }
        case Way::Hue:
        case Way::HueRanges: hue(r, g, b); return;
        case Way::BlackWhite: {
            const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), mid = r + g + b - hi - lo;
            const float one = hi == r ? m_n[0] : hi == g ? m_n[2] : m_n[4];
            const float two = lo == b ? m_n[1] : lo == r ? m_n[3] : m_n[5];
            const float y = clamp01(lo + (hi - mid) * one + (mid - lo) * two);
            r = g = b = y;
            if (m_n[6] >= 0.5f) { r = m_a[0]; g = m_a[1]; b = m_a[2]; brighten(r, g, b, y); }
            return;
        }
        case Way::Filter: {
            // Light through coloured glass: each of X, Y and Z is let through by as much as the colour has of it.
            const float y = grey(r, g, b), R = light(r), G = light(g), B = light(b);
            const float X = (0.4360747f * R + 0.3850649f * G + 0.1430804f * B) * m_b[0], Y = (0.2225045f * R + 0.7168786f * G + 0.0606169f * B) * m_b[1], Z = (0.0139322f * R + 0.0971045f * G + 0.7141733f * B) * m_b[2];
            r = value(3.1338561f * X - 1.6168667f * Y - 0.4906146f * Z);
            g = value(-0.9787684f * X + 1.9161415f * Y + 0.0334540f * Z);
            b = value(0.0719453f * X - 0.2289914f * Y + 1.4052427f * Z);
            if (m_n[1] >= 0.5f) brighten(r, g, b, y);
            return;
        }
        case Way::Threshold: r = g = b = grey(r, g, b) >= m_n[0] ? 1.0f : 0.0f; return;
        case Way::Map: {
            const float v = eased(clamp01(grey(r, g, b)));
            r = m_a[0] + (m_b[0] - m_a[0]) * v;
            g = m_a[1] + (m_b[1] - m_a[1]) * v;
            b = m_a[2] + (m_b[2] - m_a[2]) * v;
            return;
        }
        case Way::Ramp: {
            const float at = clamp01(grey(r, g, b)) * 1024;
            const auto i = std::min<size_t>(1023, static_cast<size_t>(at));
            const float t = at - static_cast<float>(i);
            const float* p = m_more.data() + i * 3;
            r = p[0] + (p[3] - p[0]) * t;
            g = p[1] + (p[4] - p[1]) * t;
            b = p[2] + (p[5] - p[2]) * t;
            return;
        }
        case Way::Mixer: {
            const float in[3] = {r, g, b};
            const auto row = [&](size_t i) { return clamp01(in[0] * m_more[i] + in[1] * m_more[i + 1] + in[2] * m_more[i + 2] + m_more[i + 3]); };
            r = row(0);
            g = row(4);
            b = row(8);
            return;
        }
        case Way::Selective: selective(r, g, b); return;
        case Way::Cube: m_cube->apply(r, g, b); return;
    }
}

void Adjuster::hue(float& r, float& g, float& b) const noexcept {
    const auto lighter = [](float v, float by) { return clamp01(by > 0 ? v + (1 - v) * by : v * (1 + by)); };
    const auto stronger = [](float s, float by) { return clamp01(by > 0 ? s / (1.01f - by) : s * (1 + by)); };
    if (m_n[3] >= 0.5f) {
        Hsl c = toHsl(r, g, b);
        c.h = std::fmod(m_n[0] + 1, 1.0f) * 360;
        c.s = clamp01(m_n[1]);
        c.l = lighter(c.l, m_n[2]);
        fromHsl(c, r, g, b);
        return;
    }
    r = lighter(r, m_n[2]);
    g = lighter(g, m_n[2]);
    b = lighter(b, m_n[2]);
    Hsl c = toHsl(r, g, b);
    float turn = m_n[0], more = 0, light = 0;
    const float at = c.h / 360;
    const auto on = [](float v) { return v - std::floor(v); };
    for (const Range& k : m_ranges) {
        const float h = on(at - k.from), up = on(k.solid - k.from), down = on(k.until - k.from), end = on(k.to - k.from);
        const float in = h < up ? h / std::max(1e-6f, up) : h <= down ? 1.0f : h <= end ? (end - h) / std::max(1e-6f, end - down) : 0.0f;
        turn += k.hue * in;
        light = std::clamp(light + k.lightness * in, -1.0f, 1.0f);
        const float s = k.saturation, add = s > 0 ? s * (1 - std::pow(1 - in, 1.5f / (1.05f - s * s * s * s))) : s * in;
        // Two ranges over each other add up as how many times more, so half and half again make two thirds.
        const auto times = [](float v) { return v > 0 ? v / std::max(1e-4f, 1 - v) : v; };
        const float sum = times(more) + times(add);
        more = sum > 0 ? sum / (1 + sum) : std::max(-1.0f, sum);
    }
    if (light != 0) {
        // A range's own lightness keeps to its colours: grey has none to change.
        const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), s = hi > 0 ? (hi - lo) / hi : 0;
        float v = hi, t = s;
        if (light > 0) t = s * (1 - light);
        else {
            const float d = 1 / (s + 1e-3f);
            v = clamp01(hi * (1 + light * s));
            t = clamp01(1 + (d - 1) / (std::fabs(light) - d + 1e-3f));
        }
        const float k = hi > lo ? t / std::max(1e-6f, s) : 0, m = v / std::max(1e-6f, hi);
        r = v - (hi - r) * k * m;
        g = v - (hi - g) * k * m;
        b = v - (hi - b) * k * m;
        c = toHsl(clamp01(r), clamp01(g), clamp01(b));
    }
    c.h = on(c.h / 360 + turn) * 360;
    c.s = stronger(stronger(c.s, m_n[1]), more);
    fromHsl(c, r, g, b);
}

// Each range is the part of a colour that stands out of its neighbours; what is asked of its inks is done to that part,
// of what there is of the ink (relative) or as it is (absolute).
void Adjuster::selective(float& r, float& g, float& b) const noexcept {
    const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), mid = r + g + b - hi - lo;
    const float in[3] = {r, g, b};
    const float part[9] = {hi == r ? hi - mid : 0, lo == b ? mid - lo : 0, hi == g ? hi - mid : 0, lo == r ? mid - lo : 0, hi == b ? hi - mid : 0, lo == g ? mid - lo : 0,
                           std::max(0.0f, lo - 0.5f) * 2, 1 - std::fabs(hi - 0.5f) - std::fabs(lo - 0.5f), std::max(0.0f, 0.5f - hi) * 2};
    float add[3] = {};
    for (size_t k = 0; k < 9; ++k) {
        if (part[k] <= 0) continue;
        const float black = m_more[k * 4 + 3];
        for (size_t c = 0; c < 3; ++c) {
            const float ink = m_more[k * 4 + c], by = (-1 - ink) * black - ink;
            add[c] += std::clamp(m_n[0] >= 0.5f ? by : by * (1 - in[c]), -in[c], 1 - in[c]) * part[k];
        }
    }
    r = clamp01(r + add[0]);
    g = clamp01(g + add[1]);
    b = clamp01(b + add[2]);
}

// ---------------------------------------------------------------- tables
void Cube::apply(float& r, float& g, float& b) const noexcept {
    const float in[3] = {r, g, b};
    size_t at[3];
    float t[3];
    for (size_t c = 0; c < 3; ++c) {
        const float v = clamp01((in[c] - low[c]) / std::max(1e-6f, high[c] - low[c])) * static_cast<float>(size - 1);
        at[c] = std::min(static_cast<size_t>(size - 2), static_cast<size_t>(v));
        t[c] = v - static_cast<float>(at[c]);
    }
    const size_t step[3] = {3, static_cast<size_t>(size) * 3, static_cast<size_t>(size) * size * 3};
    // From the nearest corner to the farthest, along the channel that has gone the farthest first.
    std::array<size_t, 3> order{0, 1, 2};
    std::ranges::sort(order, [&](size_t x, size_t y) { return t[x] > t[y]; });
    const float* p = rgb.data() + at[0] * step[0] + at[1] * step[1] + at[2] * step[2];
    float out[3];
    for (size_t c = 0; c < 3; ++c) out[c] = p[c] * (1 - t[order[0]]);
    for (size_t k = 0; k < 3; ++k) {
        p += step[order[k]];
        const float w = t[order[k]] - (k < 2 ? t[order[k + 1]] : 0);
        for (size_t c = 0; c < 3; ++c) out[c] += p[c] * w;
    }
    r = clamp01(out[0]);
    g = clamp01(out[1]);
    b = clamp01(out[2]);
}

std::optional<Cube> cubeFromText(std::string_view text) {
    Cube c;
    std::string line;
    const auto numbers = [&](size_t from, std::array<float, 3>& v) {
        const char* p = line.c_str() + from;
        for (float& x : v) {
            char* end = nullptr;
            x = std::strtof(p, &end);
            if (end == p || !std::isfinite(x)) return false;
            p = end;
        }
        return true;
    };
    size_t want = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find_first_of("\r\n", at), text.size());
        line.assign(text.substr(at, end - at));
        at = end + 1;
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') continue;
        line.erase(0, first);
        std::array<float, 3> v{};
        if (line.starts_with("TITLE")) {
            const size_t a = line.find('"'), b = line.rfind('"');
            if (a != std::string::npos && b > a) c.name = line.substr(a + 1, std::min<size_t>(200, b - a - 1));
        } else if (line.starts_with("LUT_3D_SIZE")) {
            c.size = std::atoi(line.c_str() + 11);
            if (c.size < 2 || c.size > 129) return std::nullopt;
            want = static_cast<size_t>(c.size) * c.size * c.size * 3;
            c.rgb.reserve(want);
        } else if (line.starts_with("DOMAIN_MIN")) { if (!numbers(10, c.low)) return std::nullopt; }
        else if (line.starts_with("DOMAIN_MAX")) { if (!numbers(10, c.high)) return std::nullopt; }
        else if (line.starts_with("LUT_1D_SIZE")) return std::nullopt;
        else if (std::isdigit(static_cast<unsigned char>(line[0])) || line[0] == '-' || line[0] == '+' || line[0] == '.') {
            if (!numbers(0, v) || c.rgb.size() >= want) return std::nullopt;
            c.rgb.insert(c.rgb.end(), v.begin(), v.end());
        }
    }
    if (!want || c.rgb.size() != want) return std::nullopt;
    return c;
}
std::string cubeToText(const Cube& c) {
    std::string s = "TITLE \"" + c.name + "\"\nLUT_3D_SIZE " + std::to_string(c.size) + "\n";
    char b[96];
    const auto three = [&](const char* before, const float* v) { std::snprintf(b, sizeof b, "%s%.6f %.6f %.6f\n", before, static_cast<double>(v[0]), static_cast<double>(v[1]), static_cast<double>(v[2])); s += b; };
    three("DOMAIN_MIN ", c.low.data());
    three("DOMAIN_MAX ", c.high.data());
    for (size_t i = 0; i + 2 < c.rgb.size(); i += 3) three("", c.rgb.data() + i);
    return s;
}

void Adjuster::apply(std::span<uint8_t> rgba) const noexcept {
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        float c[3] = {rgba[i] / 255.0f, rgba[i + 1] / 255.0f, rgba[i + 2] / 255.0f};
        apply(c[0], c[1], c[2]);
        for (size_t k = 0; k < 3; ++k) rgba[i + k] = static_cast<uint8_t>(clamp01(c[k]) * 255.0f + 0.5f);
    }
}

} // namespace qd::photo

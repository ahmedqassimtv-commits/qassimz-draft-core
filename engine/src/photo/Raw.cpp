#include "qd/photo/Raw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/photo/Adjust.h"

namespace qd::photo {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr std::array<const char*, 8> kHues{"red", "orange", "yellow", "green", "aqua", "blue", "purple", "magenta"};
constexpr std::array<float, 8> kAt{0, 30, 60, 120, 180, 240, 275, 315};  // degrees

const std::vector<RawValue>& table() {
    static const std::vector<RawValue> all = [] {
        std::vector<RawValue> v{
            {"exposure", "Exposure", "light", "", -5, 5, 0, "", 2}, {"contrast", "Contrast", "light", "", -100, 100, 0, "", 0},
            {"highlights", "Highlights", "light", "", -100, 100, 0, "", 0}, {"shadows", "Shadows", "light", "", -100, 100, 0, "", 0},
            {"whites", "Whites", "light", "", -100, 100, 0, "", 0}, {"blacks", "Blacks", "light", "", -100, 100, 0, "", 0},
            {"temp", "Temperature", "color", "White Balance", -100, 100, 0, "", 0}, {"tint", "Tint", "color", "White Balance", -100, 100, 0, "", 0},
            {"vibrance", "Vibrance", "color", "", -100, 100, 0, "", 0}, {"saturation", "Saturation", "color", "", -100, 100, 0, "", 0},
            {"texture", "Texture", "effects", "", -100, 100, 0, "", 0}, {"clarity", "Clarity", "effects", "", -100, 100, 0, "", 0}, {"dehaze", "Dehaze", "effects", "", -100, 100, 0, "", 0},
            {"glow", "Glow", "effects", "Glow", 0, 100, 0, "", 0}, {"glowRange", "Range", "effects", "Glow", 0, 100, 50, "", 0}, {"glowSpread", "Spread", "effects", "Glow", 0, 100, 50, "", 0}, {"glowWarmth", "Warmth", "effects", "Glow", -100, 100, 0, "", 0},
            {"glowTurn", "Direction", "effects", "Glow", 0, 360, 0, "\u00B0", 0}, {"glowSoft", "Softness", "effects", "Glow", 0, 100, 50, "", 0},
            {"vignette", "Vignetting", "effects", "Vignetting", -100, 100, 0, "", 0}, {"vignetteMiddle", "Midpoint", "effects", "Vignetting", 0, 100, 50, "", 0}, {"vignetteRound", "Roundness", "effects", "Vignetting", -100, 100, 0, "", 0},
            {"vignetteFeather", "Feather", "effects", "Vignetting", 0, 100, 50, "", 0}, {"vignetteLights", "Highlights", "effects", "Vignetting", 0, 100, 0, "", 0},
            {"grain", "Grain", "effects", "Grain", 0, 100, 0, "", 0}, {"grainSize", "Size", "effects", "Grain", 0, 100, 25, "", 0}, {"grainRough", "Roughness", "effects", "Grain", 0, 100, 50, "", 0},
            {"curveHighlights", "Highlights", "curve", "Parametric", -100, 100, 0, "", 0}, {"curveLights", "Lights", "curve", "Parametric", -100, 100, 0, "", 0}, {"curveDarks", "Darks", "curve", "Parametric", -100, 100, 0, "", 0}, {"curveShadows", "Shadows", "curve", "Parametric", -100, 100, 0, "", 0},
            {"split1", "Shadows Split", "curve", "Splits", 5, 75, 25, "", 0}, {"split2", "Midtone Split", "curve", "Splits", 15, 85, 50, "", 0}, {"split3", "Highlight Split", "curve", "Splits", 25, 95, 75, "", 0},
            {"refine", "Refine Saturation", "curve", "Point", 0, 200, 100, "", 0},
        };
        static std::vector<std::string> names;  // of the mixer's rows; the table refers to them
        names.reserve(64);
        const auto hues = [&](const char* what, const char* group) {
            constexpr std::array<const char*, 8> labels{"Reds", "Oranges", "Yellows", "Greens", "Aquas", "Blues", "Purples", "Magentas"};
            for (size_t i = 0; i < 8; ++i) { names.push_back(std::string(what) + "." + kHues[i]); v.push_back({names.back(), labels[i], "mixer", group, -100, 100, 0, "", 0}); }
        };
        hues("hue", "Hue"); hues("saturation", "Saturation"); hues("luminance", "Luminance"); hues("grey", "Black & White");
        for (const auto& [id, label] : std::initializer_list<std::pair<const char*, const char*>>{{"shadow", "Shadows"}, {"mid", "Midtones"}, {"high", "Highlights"}, {"all", "Global"}}) {
            names.push_back(std::string(id) + ".hue"); v.push_back({names.back(), "Hue", "grading", label, 0, 360, 0, "", 0});
            names.push_back(std::string(id) + ".saturation"); v.push_back({names.back(), "Saturation", "grading", label, 0, 100, 0, "", 0});
            names.push_back(std::string(id) + ".luminance"); v.push_back({names.back(), "Luminance", "grading", label, -100, 100, 0, "", 0});
        }
        v.insert(v.end(), {
            {"blending", "Blending", "grading", "", 0, 100, 50, "", 0}, {"balance", "Balance", "grading", "", -100, 100, 0, "", 0},
            {"sharpen", "Sharpening", "detail", "Sharpening", 0, 150, 0, "", 0}, {"sharpenRadius", "Radius", "detail", "Sharpening", 0.5, 3, 1, "", 1}, {"sharpenDetail", "Detail", "detail", "Sharpening", 0, 100, 25, "", 0}, {"sharpenMask", "Masking", "detail", "Sharpening", 0, 100, 0, "", 0},
            {"noise", "Noise Reduction", "detail", "Noise Reduction", 0, 100, 0, "", 0}, {"noiseDetail", "Detail", "detail", "Noise Reduction", 0, 100, 50, "", 0}, {"noiseContrast", "Contrast", "detail", "Noise Reduction", 0, 100, 0, "", 0},
            {"colourNoise", "Color Noise Reduction", "detail", "Color Noise Reduction", 0, 100, 0, "", 0}, {"colourDetail", "Detail", "detail", "Color Noise Reduction", 0, 100, 50, "", 0}, {"colourSmooth", "Smoothness", "detail", "Color Noise Reduction", 0, 100, 50, "", 0},
            {"distortion", "Distortion", "optics", "", -100, 100, 0, "", 0}, {"lens", "Vignette", "optics", "Vignette", -100, 100, 0, "", 0}, {"lensMiddle", "Midpoint", "optics", "Vignette", 0, 100, 50, "", 0},
            {"purple", "Purple Amount", "optics", "Defringe", 0, 20, 0, "", 0}, {"purpleFrom", "Purple Hue from", "optics", "Defringe", 0, 100, 30, "", 0}, {"purpleTo", "to", "optics", "Defringe", 0, 100, 70, "", 0},
            {"green", "Green Amount", "optics", "Defringe", 0, 20, 0, "", 0}, {"greenFrom", "Green Hue from", "optics", "Defringe", 0, 100, 40, "", 0}, {"greenTo", "to", "optics", "Defringe", 0, 100, 60, "", 0},
            {"vertical", "Vertical", "geometry", "", -100, 100, 0, "", 0}, {"horizontal", "Horizontal", "geometry", "", -100, 100, 0, "", 0}, {"rotate", "Rotate", "geometry", "", -10, 10, 0, "\u00B0", 1}, {"aspect", "Aspect", "geometry", "", -100, 100, 0, "", 0},
            {"scale", "Scale", "geometry", "", 50, 150, 100, "", 0}, {"offsetX", "X Offset", "geometry", "", -100, 100, 0, "", 1}, {"offsetY", "Y Offset", "geometry", "", -100, 100, 0, "", 1},
            {"shadowTint", "Shadows Tint", "calibration", "Shadows", -100, 100, 0, "", 0}, {"redHue", "Hue", "calibration", "Red Primary", -100, 100, 0, "", 0}, {"redSaturation", "Saturation", "calibration", "Red Primary", -100, 100, 0, "", 0},
            {"greenHue", "Hue", "calibration", "Green Primary", -100, 100, 0, "", 0}, {"greenSaturation", "Saturation", "calibration", "Green Primary", -100, 100, 0, "", 0}, {"blueHue", "Hue", "calibration", "Blue Primary", -100, 100, 0, "", 0}, {"blueSaturation", "Saturation", "calibration", "Blue Primary", -100, 100, 0, "", 0},
        });
        return v;
    }();
    return all;
}
const std::vector<RawValue>& locals() {
    static const std::vector<RawValue> all{
        {"exposure", "Exposure", "light", "", -4, 4, 0, "", 2}, {"contrast", "Contrast", "light", "", -100, 100, 0, "", 0}, {"highlights", "Highlights", "light", "", -100, 100, 0, "", 0}, {"shadows", "Shadows", "light", "", -100, 100, 0, "", 0}, {"whites", "Whites", "light", "", -100, 100, 0, "", 0}, {"blacks", "Blacks", "light", "", -100, 100, 0, "", 0},
        {"temp", "Temperature", "color", "", -100, 100, 0, "", 0}, {"tint", "Tint", "color", "", -100, 100, 0, "", 0}, {"hue", "Hue", "color", "", -180, 180, 0, "", 0}, {"saturation", "Saturation", "color", "", -100, 100, 0, "", 0},
        {"texture", "Texture", "effects", "", -100, 100, 0, "", 0}, {"clarity", "Clarity", "effects", "", -100, 100, 0, "", 0}, {"dehaze", "Dehaze", "effects", "", -100, 100, 0, "", 0},
        {"sharpen", "Sharpness", "detail", "", -100, 100, 0, "", 0}, {"noise", "Noise", "detail", "", -100, 100, 0, "", 0}};
    return all;
}
const RawValue* find(const std::vector<RawValue>& in, std::string_view id) { const auto it = std::ranges::find(in, id, &RawValue::id); return it == in.end() ? nullptr : &*it; }
double read(const RawNumbers& n, const std::vector<RawValue>& in, std::string_view id) {
    if (const auto it = n.find(id); it != n.end()) return it->second;
    const RawValue* v = find(in, id);
    return v ? v->start : 0;
}
void keep(RawNumbers& n, const std::vector<RawValue>& in, std::string_view id, double x) {
    const RawValue* v = find(in, id);
    if (!v || !std::isfinite(x)) return;
    x = std::clamp(x, v->min, v->max);
    if (x == v->start) n.erase(std::string(id)); else n.insert_or_assign(std::string(id), x);
}

template <typename Fn>
void rows(int h, Fn&& fn) {
    JobSystem::instance().parallelFor(0, static_cast<size_t>(std::max(0, h)), 8, [&](size_t from, size_t to) { for (size_t y = from; y < to; ++y) fn(static_cast<int>(y)); });
}
float linear(float v) { return v <= 0 ? 0 : v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float encoded(float v) { return v <= 0 ? 0 : v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }
float smooth(float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
float luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
float mixed(float a, float b, float k) { return a + (b - a) * k; }

using Plane = std::vector<float>;
// The mean of a square round every pixel, in place.
void boxes(Plane& p, int w, int h, int r) {
    if (r < 1) return;
    rows(h, [&](int y) {
        float* q = p.data() + static_cast<size_t>(y) * w;
        std::vector<double> sum(static_cast<size_t>(w) + 1, 0);
        for (int x = 0; x < w; ++x) sum[static_cast<size_t>(x) + 1] = sum[static_cast<size_t>(x)] + q[x];
        for (int x = 0; x < w; ++x) { const int a = std::max(0, x - r), b = std::min(w, x + r + 1); q[x] = static_cast<float>((sum[static_cast<size_t>(b)] - sum[static_cast<size_t>(a)]) / (b - a)); }
    });
    constexpr int strip = 64;
    rows((w + strip - 1) / strip, [&](int s) {
        const int x0 = s * strip, n = std::min(strip, w - x0);
        std::vector<double> sum(static_cast<size_t>(h + 1) * n, 0);
        for (int y = 0; y < h; ++y) for (int i = 0; i < n; ++i) sum[static_cast<size_t>(y + 1) * n + i] = sum[static_cast<size_t>(y) * n + i] + p[static_cast<size_t>(y) * w + x0 + i];
        for (int y = 0; y < h; ++y) { const int a = std::max(0, y - r), b = std::min(h, y + r + 1); for (int i = 0; i < n; ++i) p[static_cast<size_t>(y) * w + x0 + i] = static_cast<float>((sum[static_cast<size_t>(b) * n + i] - sum[static_cast<size_t>(a) * n + i]) / (b - a)); }
    });
}
struct Small { Plane p; int w = 0, h = 0; };
Small smaller(const Plane& p, int w, int h, int by) {
    Small s;
    s.w = std::max(1, (w + by - 1) / by);
    s.h = std::max(1, (h + by - 1) / by);
    s.p.resize(static_cast<size_t>(s.w) * s.h);
    rows(s.h, [&](int y) {
        for (int x = 0; x < s.w; ++x) {
            double sum = 0;
            int n = 0;
            for (int j = y * by; j < std::min(h, (y + 1) * by); ++j) for (int i = x * by; i < std::min(w, (x + 1) * by); ++i) { sum += p[static_cast<size_t>(j) * w + i]; ++n; }
            s.p[static_cast<size_t>(y) * s.w + x] = n ? static_cast<float>(sum / n) : 0.0f;
        }
    });
    return s;
}
float between(const Small& s, float x, float y) {
    x = std::clamp(x, 0.0f, static_cast<float>(s.w - 1)); y = std::clamp(y, 0.0f, static_cast<float>(s.h - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y), x1 = std::min(x0 + 1, s.w - 1), y1 = std::min(y0 + 1, s.h - 1);
    const float kx = x - static_cast<float>(x0), ky = y - static_cast<float>(y0);
    const auto at = [&](int i, int j) { return s.p[static_cast<size_t>(j) * s.w + i]; };
    return mixed(mixed(at(x0, y0), at(x1, y0), kx), mixed(at(x0, y1), at(x1, y1), kx), ky);
}
// `p` made soft, but for where `guide` has an edge (He's guided filter); worked out small and laid over the whole.
Plane guided(const Plane& guide, const Plane& p, int w, int h, float radius, float eps) {
    const int by = std::max(1, static_cast<int>(radius / 4)), r = std::max(1, static_cast<int>(std::lround(radius / static_cast<float>(by))));
    Small i = smaller(guide, w, h, by), q = &guide == &p ? i : smaller(p, w, h, by);
    const size_t n = i.p.size();
    Plane ii(n), iq(n);
    for (size_t k = 0; k < n; ++k) { ii[k] = i.p[k] * i.p[k]; iq[k] = i.p[k] * q.p[k]; }
    boxes(ii, i.w, i.h, r); boxes(iq, i.w, i.h, r); boxes(i.p, i.w, i.h, r); boxes(q.p, i.w, i.h, r);
    Small a{Plane(n), i.w, i.h}, b{Plane(n), i.w, i.h};
    for (size_t k = 0; k < n; ++k) { a.p[k] = (iq[k] - i.p[k] * q.p[k]) / (std::max(0.0f, ii[k] - i.p[k] * i.p[k]) + eps); b.p[k] = q.p[k] - a.p[k] * i.p[k]; }
    boxes(a.p, i.w, i.h, r); boxes(b.p, i.w, i.h, r);
    Plane out(static_cast<size_t>(w) * h);
    rows(h, [&](int y) {
        const float sy = (static_cast<float>(y) + 0.5f) / static_cast<float>(by) - 0.5f;
        for (int x = 0; x < w; ++x) { const float sx = (static_cast<float>(x) + 0.5f) / static_cast<float>(by) - 0.5f; const size_t k = static_cast<size_t>(y) * w + x; out[k] = between(a, sx, sy) * guide[k] + between(b, sx, sy); }
    });
    return out;
}
Plane soft(Plane p, int w, int h, float sigma) {  // three boxes are as good as a bell
    const int r = static_cast<int>(std::lround(sigma * 0.94f));
    if (r >= 1) { for (int i = 0; i < 3; ++i) boxes(p, w, h, r); return p; }
    const float e = std::exp(-0.5f / std::max(0.01f, sigma * sigma)), sum = 1 + 2 * e;  // under one box: three weights
    Plane q(p.size());
    rows(h, [&](int y) { for (int x = 0; x < w; ++x) { const size_t k = static_cast<size_t>(y) * w; q[k + x] = (p[k + x] + e * (p[k + std::max(0, x - 1)] + p[k + std::min(w - 1, x + 1)])) / sum; } });
    rows(h, [&](int y) { const size_t up = static_cast<size_t>(std::max(0, y - 1)) * w, at = static_cast<size_t>(y) * w, down = static_cast<size_t>(std::min(h - 1, y + 1)) * w; for (int x = 0; x < w; ++x) p[at + x] = (q[at + x] + e * (q[up + x] + q[down + x])) / sum; });
    return p;
}

struct Hsl { float h = 0, s = 0, l = 0; };  // h in degrees
Hsl hslOf(float r, float g, float b) {
    const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    Hsl o{0, 0, (hi + lo) / 2};
    if (d <= 1e-6f) return o;
    o.s = d / std::max(1e-6f, 1 - std::fabs(2 * o.l - 1));
    o.h = hi == r ? std::fmod((g - b) / d + 6, 6.0f) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    o.h *= 60;
    return o;
}
std::array<float, 3> rgbOf(const Hsl& c) {
    const float k = c.s * (1 - std::fabs(2 * c.l - 1)), h = std::fmod(std::fmod(c.h, 360.0f) + 360, 360.0f) / 60, x = k * (1 - std::fabs(std::fmod(h, 2.0f) - 1)), m = c.l - k / 2;
    const int i = static_cast<int>(h) % 6;
    const std::array<std::array<float, 3>, 6> t{{{k, x, 0}, {x, k, 0}, {0, k, x}, {0, x, k}, {x, 0, k}, {k, 0, x}}};
    const auto& q = t[static_cast<size_t>(i)];
    return {q[0] + m, q[1] + m, q[2] + m};
}
// How much of each of the eight hues a colour is: two neighbours share it.
std::array<float, 8> shares(float hue) {
    std::array<float, 8> w{};
    for (size_t i = 0; i < 8; ++i) {
        const float a = kAt[i], b = i == 7 ? 360 : kAt[i + 1];
        if (hue >= a && hue < b) { const float t = smooth(0, 1, (hue - a) / (b - a)); w[i] = 1 - t; w[(i + 1) % 8] = t; break; }
    }
    return w;
}
uint32_t hash(int x, int y, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 0x9E3779B1u ^ static_cast<uint32_t>(y) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return h ^ (h >> 15);
}
float speck(float x, float y, uint32_t seed) {  // -1..1, one bump a unit
    const float fx = std::floor(x), fy = std::floor(y), kx = smooth(0, 1, x - fx), ky = smooth(0, 1, y - fy);
    const auto at = [&](int i, int j) { return static_cast<float>(hash(static_cast<int>(fx) + i, static_cast<int>(fy) + j, seed) >> 8) / 8388608.0f - 1; };
    return mixed(mixed(at(0, 0), at(1, 0), kx), mixed(at(0, 1), at(1, 1), kx), ky);
}

// What can differ from pixel to pixel: the whole picture's own and what the masks add.
struct Local {
    float exposure = 0, contrast = 0, highlights = 0, shadows = 0, whites = 0, blacks = 0, temp = 0, tint = 0, hue = 0, saturation = 0, texture = 0, clarity = 0, dehaze = 0, sharpen = 0, noise = 0;
};
constexpr std::array<std::pair<const char*, float Local::*>, 15> kLocal{{{"exposure", &Local::exposure}, {"contrast", &Local::contrast}, {"highlights", &Local::highlights}, {"shadows", &Local::shadows}, {"whites", &Local::whites}, {"blacks", &Local::blacks}, {"temp", &Local::temp}, {"tint", &Local::tint}, {"hue", &Local::hue},
                                                                     {"saturation", &Local::saturation}, {"texture", &Local::texture}, {"clarity", &Local::clarity}, {"dehaze", &Local::dehaze}, {"sharpen", &Local::sharpen}, {"noise", &Local::noise}}};

// Brighter by so many stops. What would go past white is bent under it, most of it, so that skies keep their colour.
float exposed(float v, float gain) {
    v *= gain;
    if (gain <= 1) return v;
    constexpr float knee = 0.5f;
    if (v <= knee) return v;
    const float top = 1 + (gain - 1) * 0.65f, u = v - knee;
    return knee + u / (1 + u * (1 / (1 - knee) - 1 / (top - knee)));
}
// Whites, blacks and contrast, on an encoded value.
float ended(float v, const Local& p) {
    if (p.whites != 0) { const float k = smooth(0.25f, 1.0f, v); v += p.whites * 0.22f * k * (p.whites > 0 ? v : 1.0f); }
    if (p.blacks != 0) { const float k = 1 - smooth(0.0f, 0.55f, v); v += p.blacks * 0.24f * k * k * (p.blacks > 0 ? 1.0f : std::min(1.0f, 0.15f + v * 6)); }
    if (p.contrast != 0) {
        const float c = std::clamp(v, 0.0f, 1.0f);
        if (p.contrast > 0) v += (c * c * (3 - 2 * c) - c) * p.contrast * 1.1f;  // steeper in the middle, the ends where they were
        else v = 0.46f + (v - 0.46f) * (1 + p.contrast * 0.42f);
    }
    return v;
}
}  // namespace

std::span<const RawValue> rawValues() { return table(); }
std::span<const RawValue> rawLocalValues() { return locals(); }
double Raw::number(std::string_view id) const { return read(numbers, table(), id); }
void Raw::set(std::string_view id, double v) { keep(numbers, table(), id, v); }
bool Raw::plain() const {
    return numbers.empty() && !white && !grey && spots.empty() && fixes.empty() && (look.name.empty() || look.amount <= 0) && std::ranges::all_of(tables, [](const RawLook& k) { return k.amount <= 0; }) && std::ranges::all_of(curves, [](const Curve& c) { return c.size() < 2 || std::ranges::all_of(c, [](const auto& p) { return p.first == p.second; }); }) &&
           std::ranges::all_of(masks, [](const RawMask& m) { return !m.on || m.values.empty() || m.amount <= 0; });
}

namespace {
Json fixToJson(const RawFix& f) {
    Json o = Json::object(), p = Json::array();
    for (const RawPoint& q : f.points) { p.push(Json(q.x)); p.push(Json(q.y)); }
    o["kind"] = Json(f.kind); o["points"] = std::move(p); o["size"] = Json(f.size); o["feather"] = Json(f.feather); o["opacity"] = Json(f.opacity);
    if (!f.found) o["by"] = Json(Json::Array{Json(f.byX), Json(f.byY)});
    return o;
}
}  // namespace
Json rawToJson(const Raw& raw) {
    Json j = Json::object();
    const auto numbers = [](const RawNumbers& n) { Json o = Json::object(); for (const auto& [k, v] : n) o[k] = Json(v); return o; };
    if (!raw.numbers.empty()) j["values"] = numbers(raw.numbers);
    constexpr std::array<const char*, 4> names{"all", "red", "green", "blue"};
    for (size_t c = 0; c < 4; ++c) if (raw.curves[c].size() > 1) { Json l = Json::array(); for (const auto& [x, y] : raw.curves[c]) l.push(Json(Json::Array{Json(x), Json(y)})); j["curves"][names[c]] = std::move(l); }
    if (raw.glow != "bloom") j["glow"] = Json(raw.glow);
    if (raw.vignette != "highlights") j["vignette"] = Json(raw.vignette);
    if (raw.grey) j["grey"] = Json(true);
    if (!raw.spots.empty()) {
        Json l = Json::array();
        for (const RawSpot& s : raw.spots) { Json o = Json::object(); o["hsl"] = Json(Json::Array{Json(s.hsl[0]), Json(s.hsl[1]), Json(s.hsl[2])}); o["hue"] = Json(s.hue); o["saturation"] = Json(s.saturation); o["luminance"] = Json(s.luminance); o["variance"] = Json(s.variance); o["range"] = Json(s.range); l.push(std::move(o)); }
        j["spots"] = std::move(l);
    }
    if (!raw.masks.empty()) {
        Json l = Json::array();
        const auto put = [&](const auto& self, const RawMask& m, bool part) -> Json {
            Json o = Json::object();
            o["name"] = Json(m.name); o["kind"] = Json(m.kind); o["on"] = Json(m.on); o["invert"] = Json(m.invert); o["amount"] = Json(m.amount);
            o["from"] = Json(Json::Array{Json(m.from.x), Json(m.from.y)}); o["to"] = Json(Json::Array{Json(m.to.x), Json(m.to.y)});
            o["turn"] = Json(m.turn); o["feather"] = Json(m.feather); o["low"] = Json(m.low); o["high"] = Json(m.high); o["soft"] = Json(m.soft);
            o["colour"] = Json(Json::Array{Json(m.colour[0]), Json(m.colour[1]), Json(m.colour[2])});
            if (!m.strokes.empty()) {
                Json all = Json::array();
                for (const RawStroke& s : m.strokes) { Json k = Json::object(), p = Json::array(); for (const RawPoint& q : s.points) { p.push(Json(q.x)); p.push(Json(q.y)); } k["points"] = std::move(p); k["size"] = Json(s.size); k["feather"] = Json(s.feather); k["flow"] = Json(s.flow); k["erase"] = Json(s.erase); all.push(std::move(k)); }
                o["strokes"] = std::move(all);
            }
            if (part) o["how"] = Json(m.how); else o["values"] = numbers(m.values);
            if (!m.parts.empty()) { Json all = Json::array(); for (const RawMask& q : m.parts) all.push(self(self, q, true)); o["parts"] = std::move(all); }
            return o;
        };
        for (const RawMask& m : raw.masks) l.push(put(put, m, false));
        j["masks"] = std::move(l);
    }
    if (!raw.fixes.empty()) {
        Json l = Json::array();
        for (const RawFix& f : raw.fixes) l.push(fixToJson(f));
        j["fixes"] = std::move(l);
    }
    const auto table = [](const RawLook& k) { Json o = Json::object(); o["name"] = Json(k.name); if (!k.file.empty()) o["file"] = Json(k.file); o["amount"] = Json(k.amount); return o; };
    if (!raw.look.name.empty()) j["look"] = table(raw.look);
    if (!raw.tables.empty()) { Json l = Json::array(); for (const RawLook& k : raw.tables) l.push(table(k)); j["tables"] = std::move(l); }
    if (!raw.guides.empty()) { Json l = Json::array(); for (const auto& g : raw.guides) l.push(Json(Json::Array{Json(g[0]), Json(g[1]), Json(g[2]), Json(g[3])})); j["guides"] = std::move(l); }
    if (raw.white) { Json l = Json::object(); l["kelvin"] = Json((*raw.white)[0]); l["tint"] = Json((*raw.white)[1]); j["white"] = std::move(l); }
    if (raw.fit) j["fit"] = Json(true);
    return j;
}
Raw rawFromJson(const Json& j) {
    Raw raw;
    const auto num = [](const Json& o, const char* k, double without, double lo, double hi) { const double v = o.at(k).asNumber(without); return static_cast<float>(std::isfinite(v) ? std::clamp(v, lo, hi) : without); };
    const auto two = [](const Json& l) { const auto& a = l.asArray(); return a.size() < 2 ? RawPoint{} : RawPoint{static_cast<float>(std::clamp(a[0].asNumber(), -1e6, 1e6)), static_cast<float>(std::clamp(a[1].asNumber(), -1e6, 1e6))}; };
    const auto three = [](const Json& l) { std::array<float, 3> v{}; const auto& a = l.asArray(); for (size_t i = 0; i < 3 && i < a.size(); ++i) v[i] = static_cast<float>(std::clamp(a[i].asNumber(), 0.0, 1.0)); return v; };
    for (const auto& [k, v] : j.at("values").asObject()) if (v.isNumber()) raw.set(k, v.asNumber());
    constexpr std::array<const char*, 4> names{"all", "red", "green", "blue"};
    for (size_t c = 0; c < 4; ++c) {
        Raw::Curve p;
        for (const Json& q : j.at("curves").at(names[c]).asArray()) if (const RawPoint at = two(q); p.size() < 32) p.emplace_back(std::clamp(at.x, 0.0f, 255.0f), std::clamp(at.y, 0.0f, 255.0f));
        std::ranges::sort(p);
        p.erase(std::ranges::unique(p, {}, [](const auto& q) { return q.first; }).begin(), p.end());
        if (p.size() > 1) raw.curves[c] = std::move(p);
    }
    const auto among = [](const std::string& s, std::initializer_list<const char*> of) { return std::ranges::any_of(of, [&](const char* o) { return s == o; }); };
    if (const std::string g = j.at("glow").asString(); among(g, {"bloom", "diffusion", "halation", "motion", "streak"})) raw.glow = g;
    if (const std::string v = j.at("vignette").asString(); among(v, {"highlights", "colour", "paint"})) raw.vignette = v;
    raw.grey = j.at("grey").asBool();
    for (const Json& s : j.at("spots").asArray()) {
        if (raw.spots.size() >= 8) break;
        RawSpot q;
        q.hsl = three(s.at("hsl")); q.hue = num(s, "hue", 0, -1, 1); q.saturation = num(s, "saturation", 0, -1, 1); q.luminance = num(s, "luminance", 0, -1, 1); q.variance = num(s, "variance", 0, -1, 1); q.range = num(s, "range", 0.5, 0, 1);
        raw.spots.push_back(q);
    }
    const auto mask = [&](const auto& self, const Json& o, bool part) -> RawMask {
        RawMask m;
        m.name = o.at("name").asString().substr(0, 200);
        if (const std::string k = o.at("kind").asString(); among(k, {"linear", "radial", "brush", "light", "colour"})) m.kind = k;
        m.on = o.at("on").asBool(true); m.invert = o.at("invert").asBool(); m.amount = num(o, "amount", 1, 0, 2);
        m.from = two(o.at("from")); m.to = two(o.at("to")); m.turn = num(o, "turn", 0, -360, 360); m.feather = num(o, "feather", 0.5, 0, 1);
        m.low = num(o, "low", 0, 0, 1); m.high = num(o, "high", 1, 0, 1); m.soft = num(o, "soft", 0.1, 0, 1); m.colour = three(o.at("colour"));
        for (const Json& k : o.at("strokes").asArray()) {
            if (m.strokes.size() >= 2000) break;
            RawStroke s;
            const auto& p = k.at("points").asArray();
            for (size_t i = 0; i + 1 < p.size() && i < 40000; i += 2) s.points.push_back({static_cast<float>(std::clamp(p[i].asNumber(), -1e6, 1e6)), static_cast<float>(std::clamp(p[i + 1].asNumber(), -1e6, 1e6))});
            s.size = num(k, "size", 100, 1, 10000); s.feather = num(k, "feather", 0.5, 0, 1); s.flow = num(k, "flow", 1, 0, 1); s.erase = k.at("erase").asBool();
            m.strokes.push_back(std::move(s));
        }
        if (part) { if (const std::string h = o.at("how").asString(); among(h, {"add", "subtract", "intersect"})) m.how = h; return m; }
        for (const auto& [k, v] : o.at("values").asObject()) if (v.isNumber()) keep(m.values, locals(), k, v.asNumber());
        for (const Json& q : o.at("parts").asArray()) if (m.parts.size() < 16) m.parts.push_back(self(self, q, true));
        return m;
    };
    for (const Json& o : j.at("masks").asArray()) if (raw.masks.size() < 32) raw.masks.push_back(mask(mask, o, false));
    for (const Json& o : j.at("fixes").asArray()) {
        if (raw.fixes.size() >= 500) break;
        RawFix f;
        if (const std::string k = o.at("kind").asString(); among(k, {"remove", "heal", "clone", "eye"})) f.kind = k;
        const auto& p = o.at("points").asArray();
        for (size_t i = 0; i + 1 < p.size() && i < 20000; i += 2) f.points.push_back({static_cast<float>(std::clamp(p[i].asNumber(), -1e6, 1e6)), static_cast<float>(std::clamp(p[i + 1].asNumber(), -1e6, 1e6))});
        f.size = num(o, "size", 40, 1, 4000); f.feather = num(o, "feather", 0.3, 0, 1); f.opacity = num(o, "opacity", 1, 0, 1);
        if (const auto& by = o.at("by").asArray(); by.size() == 2) { f.found = false; f.byX = static_cast<int>(std::clamp(by[0].asNumber(), -1e6, 1e6)); f.byY = static_cast<int>(std::clamp(by[1].asNumber(), -1e6, 1e6)); }
        if (!f.points.empty()) raw.fixes.push_back(std::move(f));
    }
    const auto table = [&](const Json& o) { return RawLook{o.at("name").asString().substr(0, 200), o.at("file").asString().substr(0, 4096), num(o, "amount", 1, 0, 2)}; };
    if (j.at("look").isObject()) raw.look = table(j.at("look"));
    for (const Json& o : j.at("tables").asArray()) if (raw.tables.size() < 3) raw.tables.push_back(table(o));
    for (const Json& o : j.at("guides").asArray()) if (const auto& a = o.asArray(); a.size() == 4 && raw.guides.size() < 4) { std::array<float, 4> g{}; for (size_t i = 0; i < 4; ++i) g[i] = static_cast<float>(std::clamp(a[i].asNumber(), -1e6, 1e6)); raw.guides.push_back(g); }
    if (const Json& l = j.at("white"); l.isObject()) raw.white = {num(l, "kelvin", 5500, 2000, 50000), num(l, "tint", 0, -150, 150)};
    raw.fit = j.at("fit").asBool();
    return raw;
}

// ---------------------------------------------------------------- the pixels
namespace {
Plane lowest(Plane p, int w, int h, int rad) {  // the least within `rad` each way
    for (const bool down : {false, true}) {
        Plane q(p.size());
        rows(h, [&](int y) { for (int x = 0; x < w; ++x) { float v = 1; for (int k = -rad; k <= rad; ++k) { const int i = down ? x : std::clamp(x + k, 0, w - 1), j = down ? std::clamp(y + k, 0, h - 1) : y; v = std::min(v, p[static_cast<size_t>(j) * w + i]); } q[static_cast<size_t>(y) * w + x] = v; } });
        p = std::move(q);
    }
    return p;
}
}  // namespace
namespace {
std::array<float, 9> times(const std::array<float, 9>& a, const std::array<float, 9>& b) { std::array<float, 9> o{}; for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) for (size_t k = 0; k < 3; ++k) o[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j]; return o; }
std::array<float, 9> inverse(const std::array<float, 9>& m) {
    const float a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6], d = m[0] * a + m[1] * b + m[2] * c;
    if (std::fabs(d) < 1e-9f) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    return {a / d, (m[2] * m[7] - m[1] * m[8]) / d, (m[1] * m[5] - m[2] * m[4]) / d, b / d, (m[0] * m[8] - m[2] * m[6]) / d, (m[2] * m[3] - m[0] * m[5]) / d, c / d, (m[1] * m[6] - m[0] * m[7]) / d, (m[0] * m[4] - m[1] * m[3]) / d};
}
// Where the light of a glowing body lies (Krystek 1985), and beside it by the tint.
std::array<double, 3> xyzOf(std::array<float, 2> light) {
    const auto at = [](double t) { return std::array{(0.860117757 + 1.54118254e-4 * t + 1.28641212e-7 * t * t) / (1 + 8.42420235e-4 * t + 7.08145163e-7 * t * t), (0.317398726 + 4.22806245e-5 * t + 4.20481691e-8 * t * t) / (1 - 2.89741816e-5 * t + 1.61456053e-7 * t * t)}; };
    const double t = std::clamp(static_cast<double>(light[0]), 1500.0, 60000.0);
    const auto a = at(t), b = at(t * 1.001);
    double du = b[0] - a[0], dv = b[1] - a[1];
    const double len = std::hypot(du, dv);
    du /= len; dv /= len;
    const double off = -light[1] / 3000.0, u = a[0] + dv * off, v = a[1] - du * off;  // up from the curve is green
    const double d = 2 * u - 8 * v + 4, X = 3 * u / d, Y = 2 * v / d;
    return {X / Y, 1, (1 - X - Y) / Y};
}
}  // namespace
std::array<float, 3> rawBalance(const RawCamera& c, std::array<float, 2> light) {
    const auto l = xyzOf(light);
    std::array<float, 3> k{};
    for (size_t i = 0; i < 3; ++i) k[i] = 1 / std::max(0.01f, static_cast<float>(c.fromXyz[i * 3] * l[0] + c.fromXyz[i * 3 + 1] * l[1] + c.fromXyz[i * 3 + 2] * l[2]));
    return {k[0] / k[1], 1, k[2] / k[1]};
}
std::array<float, 2> rawLight(const RawCamera& c, const std::array<float, 3>& balance) {
    // The kelvin by blue against red, which the tint hardly moves; then the tint by green; and once more round.
    const float blueRed = std::log2(balance[2] / balance[0]), green = std::log2(balance[0] * balance[2]);
    std::array<float, 2> l{5500, 0};
    for (int n = 0; n < 12; ++n) {
        float lo = std::log(2000.0f), hi = std::log(50000.0f);
        for (int i = 0; i < 30; ++i) { const float m = (lo + hi) / 2; const auto k = rawBalance(c, {std::exp(m), l[1]}); if (std::log2(k[2] / k[0]) > blueRed) lo = m; else hi = m; }
        l[0] = std::exp((lo + hi) / 2);
        float a = -150, b = 150;
        const auto of = [&](float t) { const auto k = rawBalance(c, {l[0], t}); return std::log2(k[0] * k[2]); };
        const bool up = of(150) > of(-150);
        for (int i = 0; i < 24; ++i) { const float m = (a + b) / 2; if ((of(m) < green) == up) a = m; else b = m; }
        l[1] = (a + b) / 2;
    }
    return l;
}
std::array<float, 2> rawNeutralLight(const RawCamera& c, std::array<float, 3> rgb) {
    const auto back = inverse(c.toPicture);
    std::array<float, 3> k{};
    for (size_t i = 0; i < 3; ++i) k[i] = c.balance[i] / std::max(1e-4f, back[i * 3] * linear(rgb[0]) + back[i * 3 + 1] * linear(rgb[1]) + back[i * 3 + 2] * linear(rgb[2]));
    return rawLight(c, {k[0] / k[1], 1, k[2] / k[1]});
}

RawSource::RawSource(std::vector<uint8_t> rgba, const Rect& at_) : m_at(at_) {
    if (at_.empty() || rgba.size() < static_cast<size_t>(at_.w) * at_.h * 4) { m_at = {}; return; }
    m_levels.push_back({at_.w, at_.h, std::move(rgba), {}});
    levels();
}
RawSource::RawSource(std::vector<uint16_t> rgba, const Rect& at_, std::shared_ptr<const RawCamera> camera) : m_camera(std::move(camera)), m_at(at_) {
    if (at_.empty() || !m_camera || m_camera->bend.size() < 2 || rgba.size() < static_cast<size_t>(at_.w) * at_.h * 4) { m_at = {}; m_camera.reset(); return; }
    m_levels.push_back({at_.w, at_.h, {}, std::move(rgba)});
    levels();
}
std::vector<uint8_t> RawSource::bytes() const {
    if (m_levels.empty()) return {};
    const Level& l = m_levels.front();
    if (l.deep.empty()) return l.px;
    std::vector<uint8_t> out(l.deep.size());
    rows(l.h, [&](int y) { for (size_t i = static_cast<size_t>(y) * l.w * 4, e = i + static_cast<size_t>(l.w) * 4; i < e; ++i) out[i] = static_cast<uint8_t>((l.deep[i] + 128) / 257); });
    return out;
}
RawSource RawSource::with(const std::vector<uint8_t>& now) const {
    if (m_levels.empty() || m_levels.front().deep.empty()) return RawSource(now, m_at);
    std::vector<uint16_t> to = m_levels.front().deep;
    for (size_t i = 0; i < to.size() && i < now.size(); ++i) if (now[i] != (to[i] + 128) / 257) to[i] = static_cast<uint16_t>(std::clamp(now[i] * 257 + static_cast<int>(hash(static_cast<int>(i), 3, 5) & 255) - 128, 0, 65535));  // no steps where it was smooth
    return RawSource(std::move(to), m_at, m_camera);
}
void RawSource::levels() {
    const auto half = []<typename T>(const std::vector<T>& from, int w, std::vector<T>& to, int nw, int nh) {
        to.resize(static_cast<size_t>(nw) * nh * 4);
        rows(nh, [&](int y) {
            const T *p = from.data() + static_cast<size_t>(y) * 2 * w * 4, *q = p + static_cast<size_t>(w) * 4;
            T* o = to.data() + static_cast<size_t>(y) * nw * 4;
            for (int x = 0; x < nw; ++x, p += 8, q += 8, o += 4) {
                using Wide = std::conditional_t<sizeof(T) == 1, int, int64_t>;
                const Wide alpha = Wide{p[3]} + p[7] + q[3] + q[7];
                for (int c = 0; c < 3; ++c) o[c] = alpha ? static_cast<T>((Wide{p[c]} * p[3] + Wide{p[c + 4]} * p[7] + Wide{q[c]} * q[3] + Wide{q[c + 4]} * q[7] + alpha / 2) / alpha) : T{0};
                o[3] = static_cast<T>((alpha + 2) / 4);
            }
        });
    };
    while (m_levels.back().w > 64 && m_levels.back().h > 64) {
        const Level& a = m_levels.back();
        Level b{a.w / 2, a.h / 2, {}, {}};
        if (a.deep.empty()) half(a.px, a.w, b.px, b.w, b.h); else half(a.deep, a.w, b.deep, b.w, b.h);
        m_levels.push_back(std::move(b));
    }
    // Far away is where even the least of the three colours is high.
    const Level& l = *std::ranges::find_if(m_levels, [&](const Level& q) { return std::max(q.w, q.h) <= 512 || &q == &m_levels.back(); });
    const int rad = std::clamp(static_cast<int>(std::hypot(l.w, l.h) * 0.007), 1, 6);  // more only where a picture is a long strip
    Plane least(static_cast<size_t>(l.w) * l.h);
    const auto of = [&](size_t i) { return l.deep.empty() ? static_cast<float>(l.px[i]) / 255 : static_cast<float>(l.deep[i]) / 65535 * kRawTop; };
    for (size_t i = 0; i < least.size(); ++i) least[i] = of(i * 4 + 3) > 0 ? std::min({of(i * 4), of(i * 4 + 1), of(i * 4 + 2)}) : 0.0f;
    least = lowest(std::move(least), l.w, l.h, rad);
    std::vector<float> order = least;
    const size_t top = order.size() - 1 - order.size() / 200;
    std::ranges::nth_element(order, order.begin() + static_cast<std::ptrdiff_t>(top));
    const float thick = std::max(0.02f, order[top]);
    std::array<double, 3> sum{};
    double hits = 0;
    for (size_t i = 0; i < least.size(); ++i) if (least[i] >= thick) { for (size_t c = 0; c < 3; ++c) sum[c] += of(i * 4 + c); ++hits; }
    if (hits <= 0) return;
    for (size_t c = 0; c < 3; ++c) m_air[c] = std::clamp(static_cast<float>(sum[c] / hits), 0.35f, 1.0f);
    const float grey = (m_air[0] + m_air[1] + m_air[2]) / 3;
    for (float& v : m_air) v = mixed(v, grey, 0.4f);
}
std::array<float, 4> RawSource::at(double x, double y, double step) const {
    std::array<float, 4> s{};
    if (m_levels.empty()) return s;
    x -= m_at.x;
    y -= m_at.y;
    if (x < 0 || y < 0 || x >= m_at.w || y >= m_at.h) return s;
    size_t n = 0;
    while (n + 1 < m_levels.size() && step >= 1.9) { step /= 2; ++n; }
    const Level& l = m_levels[n];
    const double k = static_cast<double>(l.w) / m_at.w, q = static_cast<double>(l.h) / m_at.h;
    const double fx = x * k - 0.5, fy = y * q - 0.5;
    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    const auto kx = static_cast<float>(fx - x0), ky = static_cast<float>(fy - y0);
    const auto take = [&](int i, int j, float w) {
        if (w <= 0) return;
        const size_t n_ = (static_cast<size_t>(std::clamp(j, 0, l.h - 1)) * l.w + std::clamp(i, 0, l.w - 1)) * 4;
        if (!l.deep.empty()) {
            const uint16_t* p = l.deep.data() + n_;
            const float a = p[3] / 65535.0f * w;
            for (size_t c = 0; c < 3; ++c) s[c] += p[c] * (kRawTop / 65535.0f) * a;
            s[3] += a;
            return;
        }
        const uint8_t* p = l.px.data() + n_;
        const float a = p[3] / 255.0f * w;
        for (size_t c = 0; c < 3; ++c) s[c] += p[c] / 255.0f * a;
        s[3] += a;
    };
    if (kx < 1e-3f && ky < 1e-3f) take(x0, y0, 1);
    else { take(x0, y0, (1 - kx) * (1 - ky)); take(x0 + 1, y0, kx * (1 - ky)); take(x0, y0 + 1, (1 - kx) * ky); take(x0 + 1, y0 + 1, kx * ky); }
    return s;
}

std::vector<uint8_t> develop(const Raw& raw, const RawSource& from, const RawFrame& asked, RawSeen* seen, int show) {
    if (asked.w < 1 || asked.h < 1 || from.empty()) return {};
    // What looks round a pixel is given what lies outside the frame too, so that a part of a picture is as it is in all of it.
    std::array<int, 4> more{};  // left, top, right, bottom
    if (!raw.numbers.empty() || !raw.masks.empty()) {
        constexpr std::array<std::string_view, 9> wide_{"highlights", "shadows", "clarity", "texture", "dehaze", "noise", "colourNoise", "sharpen", "purple"};
        const auto on = [&](const RawNumbers& v, std::string_view id) { return v.contains(id); };
        float reach = 0;
        const auto diagonal = static_cast<float>(std::hypot(from.area().w, from.area().h) * asked.scale);
        for (const std::string_view id : wide_) if (on(raw.numbers, id) || std::ranges::any_of(raw.masks, [&](const RawMask& m) { return on(m.values, id); })) reach = std::max(reach, diagonal * 0.045f + 24);
        if (raw.number("glow") > 0) reach = std::max(reach, diagonal * (0.02f + static_cast<float>(raw.number("glowSpread")) * 0.0009f));
        const int most = std::min(384, static_cast<int>(reach));
        const Rect a = from.area();
        const double left = (asked.x - a.x) * asked.scale, top = (asked.y - a.y) * asked.scale;
        const auto part = [&](double outside) { return static_cast<int>(std::clamp(std::ceil(outside), 0.0, static_cast<double>(most))); };
        more = {part(left), part(top), part(a.w * asked.scale - left - asked.w), part(a.h * asked.scale - top - asked.h)};
    }
    const RawFrame f{asked.x - more[0] / asked.scale, asked.y - more[1] / asked.scale, asked.scale, asked.w + more[0] + more[2], asked.h + more[1] + more[3]};
    const int w = f.w, h = f.h;
    const size_t count = static_cast<size_t>(w) * h;
    const auto n = [&](std::string_view id) { return static_cast<float>(raw.number(id)); };
    const auto c = [&](std::string_view id) { return static_cast<float>(raw.number(id) / 100); };
    const Rect whole = from.area();
    const double step = 1 / f.scale, half = std::max(whole.w, whole.h) / 2.0, midX = whole.x + whole.w / 2.0, midY = whole.y + whole.h / 2.0;
    const auto scale = static_cast<float>(f.scale);
    const float across = static_cast<float>(std::hypot(whole.w, whole.h)) * scale;  // the whole picture's diagonal, in these pixels
    std::vector<uint8_t> out(count * 4);

    // ---- where every pixel comes from
    const RawMap map(raw, whole);
    Plane r(count), g(count), b(count), alpha(count);
    rows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            double sx = f.x + (x + 0.5) * step, sy = f.y + (y + 0.5) * step;
            if (map.moves() && !map.under(sx, sy)) continue;
            const auto p = from.at(sx, sy, step);
            const size_t i = static_cast<size_t>(y) * w + x;
            alpha[i] = p[3];
            if (p[3] > 0) { r[i] = p[0] / p[3]; g[i] = p[1] / p[3]; b[i] = p[2] / p[3]; }
        }
    });

    // A camera's file: its light is kept as it was until everything that needs it is done, and only then bent.
    const RawCamera* camera = from.camera().get();
    const float top = camera ? kRawTop : 1;
    std::array<float, 9> relit{1, 0, 0, 0, 1, 0, 0, 0, 1};
    if (camera && raw.white) {
        const auto k = rawBalance(*camera, *raw.white);
        relit = times(camera->toPicture, times({k[0] / camera->balance[0], 0, 0, 0, k[1] / camera->balance[1], 0, 0, 0, k[2] / camera->balance[2]}, inverse(camera->toPicture)));
        rows(h, [&](int y) {
            for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) {
                const float a = linear(r[i]), q = linear(g[i]), u = linear(b[i]);
                r[i] = std::min(top, encoded(relit[0] * a + relit[1] * q + relit[2] * u)); g[i] = std::min(top, encoded(relit[3] * a + relit[4] * q + relit[5] * u)); b[i] = std::min(top, encoded(relit[6] * a + relit[7] * q + relit[8] * u));
            }
        });
    }
    const auto page = [&](float v) { return camera ? camera->bent(v) : v; };  // as it is seen with nothing done to it

    // ---- masks: how much of each pixel they hold
    std::vector<const RawMask*> masks;
    for (const RawMask& m : raw.masks) if (m.on && ((!m.values.empty() && m.amount > 0) || &m - raw.masks.data() == show - 1)) masks.push_back(&m);
    Plane lum(count);
    rows(h, [&](int y) { for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) lum[i] = luma(r[i], g[i], b[i]); });
    std::vector<Plane> held(masks.size());
    const auto reaches = [&](const RawMask& m) {
        Plane to(count, 0);
        if (m.kind == "brush") {
            for (const RawStroke& s : m.strokes) {
                const float rad = std::max(0.5f, s.size / 2 * scale), hard = rad * (1 - s.feather * 0.95f);
                Plane one(count, 0);
                float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                std::vector<RawPoint> pts;
                for (const RawPoint& p : s.points) { pts.push_back({static_cast<float>((p.x - f.x) * f.scale), static_cast<float>((p.y - f.y) * f.scale)}); x0 = std::min(x0, pts.back().x); y0 = std::min(y0, pts.back().y); x1 = std::max(x1, pts.back().x); y1 = std::max(y1, pts.back().y); }
                const int ya = std::max(0, static_cast<int>(y0 - rad)), yb = std::min(h, static_cast<int>(y1 + rad) + 2), xa = std::max(0, static_cast<int>(x0 - rad)), xb = std::min(w, static_cast<int>(x1 + rad) + 2);
                if (ya >= yb || xa >= xb) continue;
                rows(yb - ya, [&](int row) {
                    const int y = ya + row;
                    for (size_t i = 0; i < pts.size(); ++i) {  // from each point to the next: the nearest of them counts
                        const RawPoint a = pts[i], e = pts[std::min(i + 1, pts.size() - 1)];
                        if (static_cast<float>(y) < std::min(a.y, e.y) - rad - 1 || static_cast<float>(y) > std::max(a.y, e.y) + rad + 1) continue;
                        const float dx = e.x - a.x, dy = e.y - a.y, len = dx * dx + dy * dy;
                        for (int x = std::max(xa, static_cast<int>(std::min(a.x, e.x) - rad)); x < std::min(xb, static_cast<int>(std::max(a.x, e.x) + rad) + 2); ++x) {
                            const float px = static_cast<float>(x) + 0.5f - a.x, py = static_cast<float>(y) + 0.5f - a.y, t = len > 0 ? std::clamp((px * dx + py * dy) / len, 0.0f, 1.0f) : 0.0f, d = std::hypot(px - t * dx, py - t * dy);
                            if (d < rad) { float& q = one[static_cast<size_t>(y) * w + x]; q = std::max(q, 1 - smooth(hard, rad + 0.01f, d)); }
                        }
                    }
                    for (int x = xa; x < xb; ++x) { const size_t i = static_cast<size_t>(y) * w + x; const float v = one[i] * s.flow; to[i] = s.erase ? to[i] * (1 - v) : to[i] + (1 - to[i]) * v; }
                });
            }
        } else {
            const Hsl want = hslOf(m.colour[0], m.colour[1], m.colour[2]);
            const float dx = m.to.x - m.from.x, dy = m.to.y - m.from.y, len = std::max(1e-3f, dx * dx + dy * dy), t = -m.turn * kPi / 180, ct = std::cos(t), st = std::sin(t);
            rows(h, [&](int y) {
                for (int x = 0; x < w; ++x) {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    const auto px = static_cast<float>(f.x + (x + 0.5) * step) - m.from.x, py = static_cast<float>(f.y + (y + 0.5) * step) - m.from.y;
                    if (m.kind == "linear") to[i] = 1 - smooth(0, 1, (px * dx + py * dy) / len);
                    else if (m.kind == "radial") {
                        const float u = (px * ct - py * st) / std::max(1.0f, std::fabs(dx)), v = (px * st + py * ct) / std::max(1.0f, std::fabs(dy)), d = std::hypot(u, v);
                        to[i] = 1 - smooth(1 - m.feather, 1.0f + 0.002f, d);
                    } else if (m.kind == "light") {
                        const float s = std::max(0.002f, m.soft);
                        to[i] = smooth(m.low - s, m.low, page(lum[i]) + 1e-4f) * (1 - smooth(m.high, m.high + s, page(lum[i]) - 1e-4f));
                    } else {
                        const Hsl q = hslOf(page(r[i]), page(g[i]), page(b[i]));
                        float dh = std::fabs(q.h - want.h);
                        dh = std::min(dh, 360 - dh) / 180 * std::min(q.s, want.s) * 2.2f;
                        const float d = std::sqrt(dh * dh * 4 + (q.s - want.s) * (q.s - want.s) * 0.4f + (q.l - want.l) * (q.l - want.l));
                        to[i] = 1 - smooth(m.soft * 0.5f, m.soft + 0.05f, d);
                    }
                }
            });
        }
        return to;
    };
    for (size_t k = 0; k < masks.size(); ++k) {
        Plane to = reaches(*masks[k]);
        for (const RawMask& q : masks[k]->parts) {
            if (!q.on) continue;
            Plane part = reaches(q);
            const int how = q.how == "subtract" ? 1 : q.how == "intersect" ? 2 : 0;
            for (size_t i = 0; i < count; ++i) { const float v = q.invert ? 1 - part[i] : part[i]; to[i] = how == 1 ? to[i] * (1 - v) : how == 2 ? to[i] * v : to[i] + v - to[i] * v; }
        }
        if (masks[k]->invert) for (float& v : to) v = 1 - v;
        held[k] = std::move(to);
    }
    // What the picture as a whole and each mask ask for, as shares of one.
    Local all;
    std::vector<Local> each(masks.size());
    for (const auto& [id, at] : kLocal) {
        const bool stops = std::string_view(id) == "exposure";
        if (std::string_view(id) != "hue" && std::string_view(id) != "sharpen" && std::string_view(id) != "noise") all.*at = stops ? n(id) : c(id);
        for (size_t k = 0; k < masks.size(); ++k) { const auto v = static_cast<float>(read(masks[k]->values, locals(), id)); each[k].*at = (stops || std::string_view(id) == "hue" ? v : v / 100) * masks[k]->amount; }
    }
    const auto uses = [&](float Local::*at) { return all.*at != 0 || std::ranges::any_of(each, [&](const Local& l) { return l.*at != 0; }); };

    // ---- noise, and colour that does not belong to an edge
    const float px = std::max(0.2f, scale);  // a pixel of the document, here
    const bool calms = n("noise") > 0 || std::ranges::any_of(each, [](const Local& l) { return l.noise != 0; });
    if (calms || n("colourNoise") > 0) {
        Plane cr(count), cb(count);
        rows(h, [&](int y) { for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) { cr[i] = r[i] - lum[i]; cb[i] = b[i] - lum[i]; } });
        Plane calm = lum;
        if (calms) {
            const float much = c("noise"), eps = 0.0004f + 0.02f * std::max(much, 0.35f) * std::max(much, 0.35f) * (1.3f - c("noiseDetail"));
            const Plane s = guided(lum, lum, w, h, std::max(1.0f, (2 + much * 3) * px), eps);
            const float back = c("noiseContrast") * 0.35f;
            rows(h, [&](int y) {
                for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) {
                    float k = std::min(1.0f, much * 1.6f);
                    for (size_t q = 0; q < masks.size(); ++q) k += each[q].noise * held[q][i];
                    k = std::clamp(k, 0.0f, 1.0f);
                    calm[i] = mixed(lum[i], s[i], k) + (lum[i] - s[i]) * back * k;
                }
            });
        }
        if (const float much = c("colourNoise"); much > 0) {
            const float rad = std::max(1.0f, (2 + 10 * much * (0.5f + c("colourSmooth"))) * px), eps = 0.0005f + 0.01f * (1.2f - c("colourDetail"));
            const Plane a = guided(lum, cr, w, h, rad, eps), q = guided(lum, cb, w, h, rad, eps);
            const float k = std::min(1.0f, much * 2);
            for (size_t i = 0; i < count; ++i) { cr[i] = mixed(cr[i], a[i], k); cb[i] = mixed(cb[i], q[i], k); }
        }
        rows(h, [&](int y) {
            for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) {
                const float green = -(0.2126f * cr[i] + 0.0722f * cb[i]) / 0.7152f;
                r[i] = std::clamp(calm[i] + cr[i], 0.0f, top); g[i] = std::clamp(calm[i] + green, 0.0f, top); b[i] = std::clamp(calm[i] + cb[i], 0.0f, top);
                lum[i] = luma(r[i], g[i], b[i]);
            }
        });
    }
    if (n("purple") > 0 || n("green") > 0) {
        const Plane s = soft(lum, w, h, std::max(0.6f, 2.5f * px));
        const float p0 = 240 + n("purpleFrom") * 0.9f, p1 = 240 + n("purpleTo") * 0.9f, g0 = 60 + n("greenFrom") * 1.2f, g1 = 60 + n("greenTo") * 1.2f, kp = n("purple") / 20, kg = n("green") / 20;
        rows(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x, up = static_cast<size_t>(std::max(0, y - 1)) * w + x, dn = static_cast<size_t>(std::min(h - 1, y + 1)) * w + x, lf = i - (x > 0), rt = i + (x + 1 < w);
                const float edge = smooth(0.02f, 0.12f, std::fabs(s[rt] - s[lf]) + std::fabs(s[dn] - s[up]) + std::fabs(lum[i] - s[i]));
                if (edge <= 0) continue;
                const Hsl q = hslOf(r[i], g[i], b[i]);
                const auto in = [&](float a, float e) { return smooth(a - 12, a, q.h) * (1 - smooth(e, e + 12, q.h)); };
                const float k = std::min(1.0f, edge * (kp * in(p0, p1) + kg * in(g0, g1)) * 1.4f);
                r[i] = mixed(r[i], lum[i], k); g[i] = mixed(g[i], lum[i], k); b[i] = mixed(b[i], lum[i], k);
            }
        });
    }

    // ---- the picture without its detail, at three sizes
    Plane base, mid, fine, coarse, haze;
    if (camera) {  // what is dark and what is light goes by the page; how light a place was, by the light
        if (uses(&Local::highlights) || uses(&Local::shadows)) base = guided(lum, lum, w, h, std::max(2.0f, across * 0.018f), 0.012f);
        if (uses(&Local::dehaze)) haze = lum;
        rows(h, [&](int y) { for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) lum[i] = page(lum[i]); });
    }
    if (!camera && (uses(&Local::highlights) || uses(&Local::shadows))) base = guided(lum, lum, w, h, std::max(2.0f, across * 0.018f), 0.012f);
    if (uses(&Local::clarity)) mid = guided(lum, lum, w, h, std::max(2.0f, across * 0.011f), 0.03f);
    if (uses(&Local::texture)) { fine = guided(lum, lum, w, h, std::max(1.0f, 1.2f * px), 0.0004f); coarse = guided(lum, lum, w, h, std::max(1.5f, 7 * px), 0.006f); }
    const std::array<float, 3> air = from.air();
    if (uses(&Local::dehaze)) {  // the least of the three colours round a pixel is how much air is in front of it
        const int by = std::max(1, static_cast<int>(across / 500));
        Plane least(count);
        for (size_t i = 0; i < count; ++i) least[i] = alpha[i] > 0 ? std::min({r[i], g[i], b[i]}) : 0.0f;
        Small s = smaller(least, w, h, by);
        const int rad = std::max(1, static_cast<int>(across / static_cast<float>(by) * 0.007f));
        s.p = lowest(std::move(s.p), s.w, s.h, rad);
        Plane whole_(count);
        rows(h, [&](int y) { for (int x = 0; x < w; ++x) whole_[static_cast<size_t>(y) * w + x] = between(s, (static_cast<float>(x) + 0.5f) / static_cast<float>(by) - 0.5f, (static_cast<float>(y) + 0.5f) / static_cast<float>(by) - 0.5f); });
        haze = guided(camera ? haze : lum, whole_, w, h, std::max(2.0f, across * 0.02f), 0.0015f);
    }

    // ---- everything a pixel can do by itself
    std::array<std::array<float, 1025>, 4> bend{};  // the curves, both kinds: the last is for all three colours
    bool bends = false, pointed = false;
    {
        const float s1 = n("split1") / 100, s2 = std::max(s1 + 0.05f, n("split2") / 100), s3 = std::max(s2 + 0.05f, n("split3") / 100);
        const std::array<float, 4> lift{c("curveShadows"), c("curveDarks"), c("curveLights"), c("curveHighlights")}, middle{s1 / 2, (s1 + s2) / 2, (s2 + s3) / 2, (s3 + 1) / 2}, reach{s1 * 1.1f, (s2 - s1) * 1.3f, (s3 - s2) * 1.3f, (1 - s3) * 1.1f};
        const bool parts = std::ranges::any_of(lift, [](float v) { return v != 0; });
        for (size_t k = 0; k < 4; ++k) pointed = pointed || raw.curves[k].size() > 1;
        bends = parts || pointed;
        for (size_t i = 0; i <= 1024 && bends; ++i) {
            float v = static_cast<float>(i) / 1024;
            if (parts) { float d = 0; for (size_t k = 0; k < 4; ++k) { const float u = std::clamp((v - middle[k]) / reach[k], -1.0f, 1.0f); d += lift[k] * 0.11f * (1 - u * u) * (1 - u * u); } v = std::clamp(v + d * std::min(1.0f, std::min(v, 1 - v) * 12), 0.0f, 1.0f); }
            for (size_t k = 0; k < 4; ++k) bend[k][i] = k == 3 ? v : static_cast<float>(i) / 1024;
            if (raw.curves[0].size() > 1) bend[3][i] = std::clamp(curveAt(raw.curves[0], bend[3][i] * 255) / 255, 0.0f, 1.0f);
            for (size_t k = 0; k < 3; ++k) if (raw.curves[k + 1].size() > 1) bend[k][i] = std::clamp(curveAt(raw.curves[k + 1], bend[k][i] * 255) / 255, 0.0f, 1.0f);
        }
    }
    const auto look = [](const std::array<float, 1025>& t, float v) { v = std::clamp(v, 0.0f, 1.0f) * 1024; const auto i = std::min<size_t>(1023, static_cast<size_t>(v)); return mixed(t[i], t[i + 1], v - static_cast<float>(i)); };
    const float refine = c("refine");
    std::array<std::array<float, 8>, 4> mix{};
    bool mixes = raw.grey;
    for (size_t i = 0; i < 8; ++i) { constexpr std::array<const char*, 4> what{"hue.", "saturation.", "luminance.", "grey."}; for (size_t k = 0; k < 4; ++k) { mix[k][i] = c(std::string(what[k]) + kHues[i]); mixes = mixes || (k < 3 && mix[k][i] != 0); } }
    struct Wheel { std::array<float, 3> tint{}; float light = 0; };
    std::array<Wheel, 4> wheels;  // shadows, midtones, highlights, all
    bool grades = false;
    for (size_t i = 0; i < 4; ++i) {
        const std::string id = std::array<const char*, 4>{"shadow", "mid", "high", "all"}[i];
        const float s = c(id + ".saturation");
        const auto t = rgbOf({n(id + ".hue"), 1, 0.5f});
        const float y = luma(t[0], t[1], t[2]);
        for (size_t k = 0; k < 3; ++k) wheels[i].tint[k] = (t[k] - y) * s * 0.42f;
        wheels[i].light = c(id + ".luminance") * 0.2f;
        grades = grades || s != 0 || wheels[i].light != 0;
    }
    const float overlap = 0.12f + c("blending") * 0.45f, border = c("balance") * 0.25f;
    // The three primaries turned and made stronger or weaker; what is grey stays grey.
    std::array<std::array<float, 3>, 3> prime{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    const bool primes = std::ranges::any_of(std::array{"redHue", "redSaturation", "greenHue", "greenSaturation", "blueHue", "blueSaturation"}, [&](const char* k) { return n(k) != 0; });
    if (primes) {
        const std::array<const char*, 3> names{"red", "green", "blue"};
        for (size_t p = 0; p < 3; ++p) {
            const float t = c(std::string(names[p]) + "Hue") * 0.35f, s = c(std::string(names[p]) + "Saturation") * 0.5f;
            std::array<float, 3> v{};
            v[p] = 1;
            v[(p + 1) % 3] = std::max(0.0f, t);
            v[(p + 2) % 3] = std::max(0.0f, -t);
            const float y = (v[0] + v[1] + v[2]) / 3;
            for (size_t k = 0; k < 3; ++k) prime[k][p] = y + (v[k] - y) * (1 + s);
        }
        for (auto& row : prime) { const float s = row[0] + row[1] + row[2]; if (std::fabs(s) > 0.05f) for (float& v : row) v /= s; }
    }
    const float vibrance = c("vibrance"), shade = c("shadowTint");
    const float lens = c("lens"), lensMid = c("lensMiddle");
    const float vig = c("vignette"), vigMid = c("vignetteMiddle"), vigRound = c("vignetteRound"), vigSoft = std::max(0.02f, c("vignetteFeather")), vigLights = c("vignetteLights");
    const float grain = c("grain"), grainSize = 0.8f + c("grainSize") * 3.2f, grainRough = c("grainRough");
    const std::shared_ptr<const Cube> profile = raw.look.amount > 0 && !raw.look.name.empty() ? rawTable(raw.look) : nullptr;
    std::vector<std::pair<std::shared_ptr<const Cube>, float>> tables;
    for (const RawLook& k : raw.tables) if (k.amount > 0) if (auto t = rawTable(k)) tables.emplace_back(std::move(t), k.amount);
    const auto laid = [](const Cube& t, float amount, float& R, float& G, float& B) {
        float x = std::clamp(R, 0.0f, 1.0f), y = std::clamp(G, 0.0f, 1.0f), z = std::clamp(B, 0.0f, 1.0f);
        const float a = x, e = y, u = z;
        t.apply(x, y, z);
        R = std::clamp(a + (x - a) * amount, 0.0f, 1.0f); G = std::clamp(e + (y - e) * amount, 0.0f, 1.0f); B = std::clamp(u + (z - u) * amount, 0.0f, 1.0f);
    };
    const bool plainLook = !uses(&Local::exposure) && !uses(&Local::temp) && !uses(&Local::tint) && lens == 0;

    const auto pixel = [&](int x, int y, size_t i, float& R, float& G, float& B) {
        Local p = all;
        for (size_t k = 0; k < masks.size(); ++k) if (const float m = held[k][i]; m > 0) for (const auto& [id, at] : kLocal) p.*at += each[k].*at * m;
        float bl = base.empty() ? 0 : base[i];
        // Haze goes first: what is behind it is what the rest should see.
        if (p.dehaze != 0) {
            const float grey = (air[0] + air[1] + air[2]) / 3, much = std::clamp(haze[i] / grey, 0.0f, 1.0f);
            const std::array<float*, 3> ch{&R, &G, &B};
            if (p.dehaze > 0) {
                const float t = std::max(0.18f, 1 - 0.85f * p.dehaze * much);
                const float before = luma(R, G, B);
                for (size_t k = 0; k < 3; ++k) *ch[k] = std::max(0.0f, (*ch[k] - air[k]) / t + air[k]);
                const float lift = 1 + 0.12f * p.dehaze * (1 - much);  // it would come out too dark
                for (float* v : ch) *v = std::min(top, *v * lift);
                if (!base.empty() && before > 1e-4f) bl *= luma(R, G, B) / before;
            } else for (size_t k = 0; k < 3; ++k) *ch[k] = mixed(*ch[k], air[k] * 0.92f, -p.dehaze * (0.35f + 0.35f * much));
        }
        const auto fall = [&] {  // the lens lets less through at its edge
            const double u = (f.x + (x + 0.5) * step - midX) / half, v = (f.y + (y + 0.5) * step - midY) / half;
            const auto d = static_cast<float>(std::hypot(u, v) / std::hypot(whole.w / 2.0 / half, whole.h / 2.0 / half));
            return std::exp2(lens * 2 * std::pow(std::clamp(d, 0.0f, 1.5f), 1.2f + lensMid * 4));
        };
        if (camera) {
            float gain = std::exp2(p.exposure);
            if (lens != 0) gain *= fall();
            if (p.highlights != 0 || p.shadows != 0) {  // by the place, and before the light is bent: what was over white comes back
                bl = page(encoded(linear(bl) * gain));
                const float hiW = smooth(0.35f, 0.95f, bl), loW = (1 - smooth(0.05f, 0.6f, bl)) * (0.35f + 0.65f * smooth(0.0f, 0.12f, bl));
                gain *= std::exp2(p.highlights * hiW * (p.highlights < 0 ? 1.7f : 0.7f) + p.shadows * loW * (p.shadows > 0 ? 1.5f : 1.1f));
            }
            std::array<float, 3> tinted{gain, gain, gain};
            if (p.temp != 0 || p.tint != 0) {
                const float a = std::exp2(p.temp * 0.55f), q = std::exp2(-p.temp * 0.75f), m = std::exp2(-p.tint * 0.4f), y1 = luma(a, m, q);
                tinted = {gain * a / y1, gain * m / y1, gain * q / y1};
            }
            const bool same = tinted[0] == 1 && tinted[1] == 1 && tinted[2] == 1;
            R = page(same ? R : encoded(linear(R) * tinted[0])); G = page(same ? G : encoded(linear(G) * tinted[1])); B = page(same ? B : encoded(linear(B) * tinted[2]));
        }
        // Light as it was before it was encoded.
        if (!plainLook && !camera) {
            float lr = linear(R), lg = linear(G), lb = linear(B);
            if (p.temp != 0 || p.tint != 0) {
                const float a = std::exp2(p.temp * 0.55f), q = std::exp2(-p.temp * 0.75f), m = std::exp2(-p.tint * 0.4f), y0 = luma(1, 1, 1), y1 = luma(a, m, q);
                lr *= a * y0 / y1; lg *= m * y0 / y1; lb *= q * y0 / y1;
            }
            float gain = std::exp2(p.exposure);
            if (lens != 0) gain *= fall();
            if (gain != 1) {
                const float hi = std::max({lr, lg, lb});
                if (hi > 0) {
                    const float k = exposed(hi, gain) / hi;
                    // The brightest colour is bent, and the others go with it, and a little on their own: so do films.
                    lr = mixed(lr * k, exposed(lr, gain), 0.35f); lg = mixed(lg * k, exposed(lg, gain), 0.35f); lb = mixed(lb * k, exposed(lb, gain), 0.35f);
                }
                if (!base.empty()) bl = encoded(exposed(linear(bl), gain));
            }
            R = encoded(lr); G = encoded(lg); B = encoded(lb);
        }
        if (!camera && (p.highlights != 0 || p.shadows != 0)) {  // by the place a pixel is in, not by the pixel: so its detail stays
            const float hiW = smooth(0.35f, 0.95f, bl), loW = (1 - smooth(0.05f, 0.6f, bl)) * (0.35f + 0.65f * smooth(0.0f, 0.12f, bl));
            const float ev = p.highlights * hiW * (p.highlights < 0 ? 0.85f : 0.55f) + p.shadows * loW * (p.shadows > 0 ? 0.85f : 0.7f), k = std::exp2(ev);
            const float hi = std::max({R, G, B}), to = k > 1 && hi > 0.5f ? exposed(hi, k) / std::max(hi, 1e-4f) : k;
            R *= to; G *= to; B *= to;
        }
        if (p.clarity != 0 || p.texture != 0) {
            const float v = luma(R, G, B), at = lum[i];
            float d = 0;
            if (p.clarity != 0) { const float e = at - mid[i]; d += e * p.clarity * (p.clarity > 0 ? 0.95f : 0.65f) * (1 - std::pow(std::fabs(2 * std::clamp(v, 0.0f, 1.0f) - 1), 3.0f)); }
            if (p.texture != 0) { const float e = fine[i] - coarse[i]; d += e * p.texture * (p.texture > 0 ? 1.5f : 0.85f) + (p.texture > 0 ? 0.0f : (at - fine[i]) * p.texture * 0.5f); }
            const float to = std::max(0.0f, v + d);
            if (v > 0.002f) { const float k = to / v; R *= k; G *= k; B *= k; } else { R += d; G += d; B += d; }
        }
        if (p.whites != 0 || p.blacks != 0 || p.contrast != 0) { R = ended(R, p); G = ended(G, p); B = ended(B, p); }
        R = std::clamp(R, 0.0f, 1.0f); G = std::clamp(G, 0.0f, 1.0f); B = std::clamp(B, 0.0f, 1.0f);
        if (shade != 0) { const float k = (1 - smooth(0, 0.35f, luma(R, G, B))) * shade * 0.08f; R += k * 0.5f; B += k * 0.5f; G -= k * 0.5f; }
        if (primes) { const float a = R, e = G, u = B; R = std::max(0.0f, prime[0][0] * a + prime[0][1] * e + prime[0][2] * u); G = std::max(0.0f, prime[1][0] * a + prime[1][1] * e + prime[1][2] * u); B = std::max(0.0f, prime[2][0] * a + prime[2][1] * e + prime[2][2] * u); }
        if (bends) {
            const float a = look(bend[3], R), e = look(bend[3], G), u = look(bend[3], B);
            if (refine != 1) {  // the curve on the light alone leaves the colour as strong as it was
                const float v = luma(R, G, B), to = look(bend[3], v), k = v > 1e-4f ? to / v : 1;
                R = mixed(R * k, a, refine); G = mixed(G * k, e, refine); B = mixed(B * k, u, refine);
            } else { R = a; G = e; B = u; }
            if (pointed) { R = look(bend[0], R); G = look(bend[1], G); B = look(bend[2], B); }
        }
        if (mixes || p.hue != 0 || !raw.spots.empty()) {
            Hsl q = hslOf(std::clamp(R, 0.0f, 1.0f), std::clamp(G, 0.0f, 1.0f), std::clamp(B, 0.0f, 1.0f));
            const float strong = smooth(0.0f, 0.4f, std::max({R, G, B}) - std::min({R, G, B}));  // a grey has no hue to go by
            if (raw.grey) {
                const auto s = shares(q.h);
                float k = 0;
                for (size_t t = 0; t < 8; ++t) k += s[t] * mix[3][t];
                const float v = std::clamp(luma(R, G, B) * std::exp2(k * strong * 1.2f), 0.0f, 1.0f);
                R = G = B = v;
            } else {
                float dh = p.hue, ds = 0, dl = 0;
                if (mixes) {
                    const auto s = shares(q.h);
                    for (size_t t = 0; t < 8; ++t) if (s[t] > 0) {
                        const float next = kAt[(t + 1) % 8] + (t == 7 ? 360.0f : 0.0f) - kAt[t], prev = kAt[t] - (t == 0 ? kAt[7] - 360 : kAt[t - 1]);
                        dh += s[t] * mix[0][t] * (mix[0][t] > 0 ? next : prev) * 0.75f;
                        ds += s[t] * mix[1][t];
                        dl += s[t] * mix[2][t] * strong;
                    }
                }
                for (const RawSpot& s : raw.spots) {
                    float away = std::fabs(q.h - s.hsl[0] * 360);
                    away = std::min(away, 360 - away) / 180;
                    const float d = std::sqrt(away * away * 16 + (q.s - s.hsl[1]) * (q.s - s.hsl[1]) * 0.35f + (q.l - s.hsl[2]) * (q.l - s.hsl[2]) * 0.35f), k = 1 - smooth(s.range * 0.35f, 0.12f + s.range * 0.8f, d);
                    if (k <= 0) continue;
                    dh += k * s.hue * 60;
                    ds += k * s.saturation;
                    dl += k * s.luminance;
                    if (s.variance != 0) {  // nearer to the colour that was picked, or farther from it
                        float t = s.hsl[0] * 360 - q.h;
                        t -= 360 * std::round(t / 360);
                        dh -= t * s.variance * k * 0.8f;
                        q.s = std::clamp(q.s - (s.hsl[1] - q.s) * s.variance * k * 0.8f, 0.0f, 1.0f);
                        q.l = std::clamp(q.l - (s.hsl[2] - q.l) * s.variance * k * 0.8f, 0.0f, 1.0f);
                    }
                }
                const float v = luma(R, G, B);
                q.h += dh;
                auto t = rgbOf(q);
                const float y = luma(t[0], t[1], t[2]), up = std::exp2(dl * 0.9f), sat = std::max(0.0f, 1 + (ds > 0 ? ds * 0.9f : ds));
                for (float& e : t) { e = y > 1e-4f ? e * v / y : e; e = v + (e - v) * sat; e *= up; }
                R = t[0]; G = t[1]; B = t[2];
            }
        }
        if (vibrance != 0 || p.saturation != 0) {
            const float hi = std::max({R, G, B}), lo = std::min({R, G, B}), v = luma(R, G, B), s = hi > 1e-4f ? (hi - lo) / hi : 0;
            float k = 1 + (p.saturation > 0 ? p.saturation : p.saturation);
            if (vibrance != 0) {
                const float skin = hi == R && G > B ? 0.55f : 1.0f;  // faces turn orange last
                k += vibrance > 0 ? vibrance * (1 - s) * (1 - s * 0.4f) * skin * 0.95f : vibrance * (0.45f + 0.45f * (1 - s));
            }
            k = std::max(0.0f, k);
            R = v + (R - v) * k; G = v + (G - v) * k; B = v + (B - v) * k;
        }
        if (grades) {
            const float v = std::clamp(luma(R, G, B), 0.0f, 1.0f), at = 0.5f - border;
            const float hiW = smooth(at + 0.02f - overlap * 0.4f, at + 0.25f + overlap, v), loW = 1 - smooth(at - 0.25f - overlap, at - 0.02f + overlap * 0.4f, v), miW = std::max(0.0f, 1 - std::fabs(v - at) / (0.3f + overlap * 0.6f));
            const std::array<float, 4> k{loW, miW, hiW, 1};
            const float room = std::min(1.0f, 4 * v * (1 - v) + 0.25f);  // black and white hold no tint
            for (size_t t = 0; t < 4; ++t) {
                const float a = k[t] * room, l = wheels[t].light * k[t] * (t == 0 ? 1 - v : t == 2 ? v : 1.0f);
                R += wheels[t].tint[0] * a + l; G += wheels[t].tint[1] * a + l; B += wheels[t].tint[2] * a + l;
            }
        }
        if (profile) laid(*profile, raw.look.amount, R, G, B);
        for (const auto& [t, amount] : tables) laid(*t, amount, R, G, B);
    };
    rows(h, [&](int y) { for (int x = 0; x < w; ++x) { const size_t i = static_cast<size_t>(y) * w + x; if (alpha[i] > 0) pixel(x, y, i, r[i], g[i], b[i]); } });

    // ---- sharper
    Plane whiter;  // what is shown instead of the picture
    if (show == kRawEdges) whiter.assign(count, 1);
    const bool sharpens = n("sharpen") > 0 || show == kRawEdges || std::ranges::any_of(each, [](const Local& l) { return l.sharpen != 0; });
    if (sharpens) {
        rows(h, [&](int y) { for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) lum[i] = luma(r[i], g[i], b[i]); });
        const Plane s = soft(lum, w, h, std::max(0.35f, n("sharpenRadius") * px));
        Plane edge;
        const float mask = c("sharpenMask"), detail = c("sharpenDetail"), much = n("sharpen") / 100 * 1.7f;
        if (mask > 0) edge = soft(lum, w, h, std::max(0.8f, 1.6f * px));
        rows(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                float k = much;
                for (size_t q = 0; q < masks.size(); ++q) k += each[q].sharpen * held[q][i] * 1.7f;
                if (k == 0 && whiter.empty()) continue;
                float d = lum[i] - s[i];
                // Little detail: the halo is held down; much: all of it goes in, noise too.
                const float most = 0.05f + detail * 0.25f;
                d = most * std::tanh(d / most);
                if (mask > 0) {
                    const size_t up = static_cast<size_t>(std::max(0, y - 1)) * w + x, dn = static_cast<size_t>(std::min(h - 1, y + 1)) * w + x, lf = i - (x > 0), rt = i + (x + 1 < w);
                    const float here = smooth(mask * 0.03f, mask * 0.14f + 0.005f, std::hypot(edge[rt] - edge[lf], edge[dn] - edge[up]));
                    k *= here;
                    if (!whiter.empty()) whiter[i] = here;
                }
                d *= k;
                r[i] += d; g[i] += d; b[i] += d;
            }
        });
    }
    // ---- light that spreads
    if (const float much = c("glow"); much > 0) {
        const float limit = 0.95f - c("glowRange") * 0.75f, reach = across * (0.004f + c("glowSpread") * 0.03f), warm = c("glowWarmth") + (raw.glow == "halation" ? 0.8f : 0.0f), t = n("glowTurn") * kPi / 180;
        const bool ray = raw.glow == "motion" || raw.glow == "streak";
        std::array<Plane, 3> lit{Plane(count), Plane(count), Plane(count)};
        rows(h, [&](int y) { for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) { const float k = smooth(limit, 1.0f, std::max({r[i], g[i], b[i]})) * alpha[i]; lit[0][i] = linear(r[i]) * k; lit[1][i] = linear(g[i]) * k; lit[2][i] = linear(b[i]) * k; } });
        for (size_t k = 0; k < 3; ++k) {
            Plane& p = lit[k];
            if (ray) {
                const int far = std::max(2, static_cast<int>(reach * 5)), side = raw.glow == "streak" ? -far : 0;
                const float dx = std::cos(t), dy = -std::sin(t), skip = std::max(1.0f, static_cast<float>(far) / 48);
                const Small one{soft(std::move(p), w, h, std::max(0.6f, reach * 0.12f * (0.2f + c("glowSoft")))), w, h};
                p.assign(count, 0);
                rows(h, [&](int y) { for (int x = 0; x < w; ++x) { float sum = 0, all_ = 0; for (float d = static_cast<float>(side); d <= static_cast<float>(far); d += skip) { const float q = 1 - std::fabs(d) / static_cast<float>(far + 1); const float sx = static_cast<float>(x) - dx * d, sy = static_cast<float>(y) - dy * d; if (sx >= 0 && sy >= 0 && sx < static_cast<float>(w) && sy < static_cast<float>(h)) sum += between(one, sx, sy) * q; all_ += q; } p[static_cast<size_t>(y) * w + x] = sum / all_ * 2.2f; } });
            } else if (raw.glow == "bloom") {
                Plane near = soft(p, w, h, reach * 0.4f), far = soft(std::move(p), w, h, reach * 1.6f);
                for (size_t i = 0; i < count; ++i) near[i] = near[i] * 0.6f + far[i] * 0.7f;
                p = std::move(near);
            } else p = soft(std::move(p), w, h, raw.glow == "halation" ? reach * 0.5f : reach);
        }
        const std::array<float, 3> hue{1 + std::max(0.0f, warm) * 0.35f, 1 - std::fabs(warm) * 0.12f, 1 - std::max(0.0f, warm) * 0.65f + std::max(0.0f, -warm) * 0.35f};
        const bool diffuse = raw.glow == "diffusion";
        rows(h, [&](int y) {
            for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) {
                const std::array<float*, 3> ch{&r[i], &g[i], &b[i]};
                for (size_t k = 0; k < 3; ++k) { const float v = std::clamp(linear(*ch[k]), 0.0f, 1.0f), a = std::min(1.0f, lit[k][i] * hue[k] * much * 1.5f), s = v + a - v * a; *ch[k] = encoded(diffuse ? mixed(v, s, 0.9f) * (1 - much * 0.06f) : s); }
            }
        });
    }
    // ---- the edges, and grain
    if (vig != 0 || grain > 0) {
        const float a = static_cast<float>(whole.w) / 2, q = static_cast<float>(whole.h) / 2;
        rows(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                const auto dx = static_cast<float>(f.x + (x + 0.5) * step), dy = static_cast<float>(f.y + (y + 0.5) * step);
                if (vig != 0) {
                    float u = std::fabs(dx - static_cast<float>(midX)) / a, v = std::fabs(dy - static_cast<float>(midY)) / q;
                    if (vigRound > 0) { const float s = std::min(a, q); u = mixed(u, u * a / s, vigRound); v = mixed(v, v * q / s, vigRound); }
                    const float power = vigRound < 0 ? 2 + -vigRound * 8 : 2, d = std::pow(std::pow(u, power) + std::pow(v, power), 1 / power) / (vigRound > 0 ? 1.0f : 1.0f);
                    const float start = 0.25f + vigMid * 0.95f, k = smooth(start - vigSoft * 0.75f, start + vigSoft * 0.75f + 0.01f, d);
                    if (k > 0) {
                        if (raw.vignette == "paint") { const float to = vig < 0 ? 0.0f : 1.0f, m = std::fabs(vig) * k; r[i] = mixed(r[i], to, m); g[i] = mixed(g[i], to, m); b[i] = mixed(b[i], to, m); }
                        else {
                            const float hi = std::max({r[i], g[i], b[i]});
                            float ev = vig * k * (vig < 0 ? 2.6f : 1.8f);
                            if (vig < 0) ev *= 1 - vigLights * smooth(0.45f, 0.95f, hi);
                            const float m = std::exp2(ev);
                            if (raw.vignette == "colour" || vig > 0) { const float to = vig > 0 ? encoded(exposed(linear(hi), m)) / std::max(hi, 1e-4f) : encoded(linear(hi) * m) / std::max(hi, 1e-4f); r[i] *= to; g[i] *= to; b[i] *= to; }
                            else { r[i] = encoded(linear(r[i]) * m); g[i] = encoded(linear(g[i]) * m); b[i] = encoded(linear(b[i]) * m); }
                        }
                    }
                }
                if (grain > 0 && alpha[i] > 0) {
                    const float s = 1 / grainSize, soft_ = speck(dx * s, dy * s, 7), rough = speck(dx * s * 2.3f, dy * s * 2.3f, 11), v = std::clamp(luma(r[i], g[i], b[i]), 0.0f, 1.0f);
                    // Seen from far the grains are smaller than a pixel and level one another out.
                    const float d = mixed(soft_, soft_ * 0.5f + rough * 0.8f, grainRough) * grain * 0.24f * (0.35f + 0.65f * 4 * v * (1 - v)) * std::min(1.0f, 0.15f + grainSize * scale * 0.6f);
                    r[i] += d; g[i] += d; b[i] += d;
                }
            }
        });
    }
    if (show <= kRawDust && show >= kRawDust - 100) {  // what is small and unlike what is round it
        rows(h, [&](int y) { for (size_t i = static_cast<size_t>(y) * w, e = i + static_cast<size_t>(w); i < e; ++i) lum[i] = luma(r[i], g[i], b[i]); });
        const Plane close = soft(lum, w, h, std::max(0.5f, 1.2f * px)), round = soft(lum, w, h, std::max(1.5f, 7 * px));
        const float limit = 0.09f * std::pow(1 - static_cast<float>(kRawDust - show) / 101, 2.0f) + 0.003f;
        whiter.resize(count);
        for (size_t i = 0; i < count; ++i) whiter[i] = smooth(limit * 0.6f, limit * 1.6f, std::fabs(close[i] - round[i]));
    }
    if (!whiter.empty()) for (size_t i = 0; i < count; ++i) r[i] = g[i] = b[i] = whiter[i];
    // ---- and out
    const Plane* shown = nullptr;
    for (size_t k = 0; k < masks.size(); ++k) if (masks[k] - raw.masks.data() == show - 1) shown = &held[k];
    rows(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            uint8_t* o = out.data() + i * 4;
            const auto to8 = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
            o[0] = to8(r[i]); o[1] = to8(g[i]); o[2] = to8(b[i]); o[3] = to8(alpha[i]);
        }
    });
    const auto kept = static_cast<size_t>(asked.w) * asked.h;
    if (kept != count) {
        std::vector<uint8_t> in(kept * 4);
        for (int y = 0; y < asked.h; ++y) std::copy_n(out.data() + (static_cast<size_t>(y + more[1]) * w + more[0]) * 4, static_cast<size_t>(asked.w) * 4, in.data() + static_cast<size_t>(y) * asked.w * 4);
        out = std::move(in);
    }
    if (seen) { *seen = {}; for (size_t i = 0; i < kept; ++i) if (out[i * 4 + 3]) for (size_t k = 0; k < 3; ++k) ++seen->count[k][out[i * 4 + k]]; }
    if (shown) for (int y = 0; y < asked.h; ++y) for (int x = 0; x < asked.w; ++x) { const float k = (*shown)[static_cast<size_t>(y + more[1]) * w + x + more[0]] * 0.55f; uint8_t* o = out.data() + (static_cast<size_t>(y) * asked.w + x) * 4; o[0] = static_cast<uint8_t>(mixed(o[0], 255, k)); o[1] = static_cast<uint8_t>(mixed(o[1], 40, k)); o[2] = static_cast<uint8_t>(mixed(o[2], 40, k)); }
    return out;
}

// ---------------------------------------------------------------- what the picture says by itself
void rawAuto(const RawSource& from, Raw& raw) {
    if (from.empty()) return;
    const Rect a = from.area();
    const double scale = std::min(1.0, 400.0 / std::max(a.w, a.h));
    const RawFrame f{static_cast<double>(a.x), static_cast<double>(a.y), scale, std::max(1, static_cast<int>(a.w * scale)), std::max(1, static_cast<int>(a.h * scale))};
    std::vector<uint8_t> px = develop(Raw{}, from, f);
    std::array<double, 256> count{};
    double all = 0, colour = 0;
    for (size_t i = 0; i < px.size(); i += 4) if (px[i + 3]) { const float r = px[i], g = px[i + 1], b = px[i + 2]; ++count[static_cast<size_t>(std::clamp(luma(r, g, b), 0.0f, 255.0f))]; ++all; const float hi = std::max({r, g, b}); colour += hi > 0 ? (hi - std::min({r, g, b})) / hi : 0; }
    if (all <= 0) return;
    colour /= all;
    const auto at = [&](double share) { double sum = 0; for (size_t i = 0; i < 256; ++i) { sum += count[i]; if (sum >= share * all) return static_cast<double>(i) / 255; } return 1.0; };
    const double low = at(0.005), dark = at(0.15), middle = at(0.5), light = at(0.85), high = at(0.995);
    const double ev = std::clamp(std::log2(linear(0.46f) / std::max(1e-3, static_cast<double>(linear(static_cast<float>(middle))))) * 0.45, -1.5, 1.8);
    raw.set("exposure", std::round(ev * 100) / 100);
    raw.set("contrast", std::round(std::clamp((0.42 - (light - dark)) * 60, -15.0, 25.0)));
    raw.set("highlights", std::round(-std::clamp((light - 0.6) * 160 + std::max(0.0, ev) * 25, 0.0, 85.0)));
    raw.set("shadows", std::round(std::clamp((0.3 - dark) * 150, 0.0, 70.0)));
    raw.set("whites", std::round(std::clamp((0.97 - high - ev * 0.08) * 120, -30.0, 45.0)));
    raw.set("blacks", std::round(-std::clamp(low * 160, 0.0, 40.0)));
    raw.set("vibrance", std::round(std::clamp((0.45 - colour) * 50, 0.0, 22.0)));
    raw.set("saturation", std::round(std::clamp((0.4 - colour) * 8, 0.0, 3.0)));
}
std::pair<double, double> rawNeutral(std::array<float, 3> rgb) {
    const double r = std::max(1e-4f, linear(rgb[0])), g = std::max(1e-4f, linear(rgb[1])), b = std::max(1e-4f, linear(rgb[2]));
    const double temp = std::clamp(std::log2(b / r) / 1.3, -1.0, 1.0);  // red goes up by 0.55 of it, blue down by 0.75
    const double tint = std::clamp(std::log2(g / std::sqrt(r * std::exp2(temp * 0.55) * b * std::exp2(-temp * 0.75))) / 0.4, -1.0, 1.0);
    return {std::round(temp * 100), std::round(tint * 100)};
}

namespace {
// The lean and the turn that make the lines that were drawn stand or lie, whichever each is nearer to: by small steps
// towards less of what is left of it. With two lines the picture is no more than leaned; more of them turn it as well.
void byGuides(const Rect& area, Raw& raw) {
    if (raw.guides.size() < 2 || area.empty()) return;
    constexpr std::array<const char*, 3> knobs{"vertical", "horizontal", "rotate"};
    const std::array<double, 3> unit{100, 100, 10};
    std::array<double, 3> v{};
    int standing = 0;
    for (const auto& g : raw.guides) standing += std::fabs(g[2] - g[0]) < std::fabs(g[3] - g[1]);
    const bool stands = standing >= 2, lies = static_cast<int>(raw.guides.size()) - standing >= 2;
    const auto left = [&](const std::array<double, 3>& at) {
        Raw one;
        one.numbers = raw.numbers;
        for (size_t i = 0; i < 3; ++i) one.numbers[knobs[i]] = std::clamp(at[i], -1.0, 1.0) * unit[i];
        const RawMap map(one, area);
        std::vector<double> e;
        for (const auto& g : raw.guides) {
            double x0 = g[0], y0 = g[1], x1 = g[2], y1 = g[3];
            const bool up = std::fabs(x1 - x0) < std::fabs(y1 - y0);
            map.over(x0, y0);
            map.over(x1, y1);
            const double len = std::max(1e-6, std::hypot(x1 - x0, y1 - y0));
            e.push_back((up ? x1 - x0 : y1 - y0) / len);
        }
        e.push_back(at[0] * (stands ? 0.002 : 5)); e.push_back(at[1] * (lies ? 0.002 : 5)); e.push_back(at[2] * 0.002);
        return e;
    };
    for (int turn = 0; turn < 24; ++turn) {  // Gauss and Newton
        const std::vector<double> e = left(v);
        std::array<std::vector<double>, 3> slope;
        for (size_t k = 0; k < 3; ++k) { auto w = v; w[k] += 1e-3; slope[k] = left(w); for (size_t i = 0; i < e.size(); ++i) slope[k][i] = (slope[k][i] - e[i]) / 1e-3; }
        std::array<std::array<double, 4>, 3> m{};
        for (size_t a = 0; a < 3; ++a) { for (size_t b = 0; b < 3; ++b) for (size_t i = 0; i < e.size(); ++i) m[a][b] += slope[a][i] * slope[b][i]; m[a][a] += 1e-9; for (size_t i = 0; i < e.size(); ++i) m[a][3] -= slope[a][i] * e[i]; }
        for (size_t a = 0; a < 3; ++a) for (size_t b = 0; b < 3; ++b) if (b != a) { const double q = m[b][a] / m[a][a]; for (size_t c = a; c < 4; ++c) m[b][c] -= q * m[a][c]; }
        double most = 0;
        for (size_t a = 0; a < 3; ++a) { const double d = std::clamp(m[a][3] / m[a][a], -0.4, 0.4); v[a] = std::clamp(v[a] + d, -1.0, 1.0); most = std::max(most, std::fabs(d)); }
        if (most < 1e-5) break;
    }
    raw.set("vertical", std::round(v[0] * 1000) / 10);
    raw.set("horizontal", std::round(v[1] * 1000) / 10);
    raw.set("rotate", std::round(v[2] * 1000) / 100);
}
}  // namespace

// Every strong edge says how far it is from standing up or lying down, and where: from how that changes across the picture
// comes how far the camera was turned, and how far it looked up or to a side.
void rawUpright(const RawSource& from, Upright how, Raw& raw) {
    for (const char* k : {"vertical", "horizontal", "rotate"}) raw.set(k, 0);
    if (how == Upright::Off || from.empty()) return;
    if (how == Upright::Guided) { byGuides(from.area(), raw); return; }
    const Rect a = from.area();
    const double scale = std::min(1.0, 700.0 / std::max(a.w, a.h));
    const RawFrame f{static_cast<double>(a.x), static_cast<double>(a.y), scale, std::max(8, static_cast<int>(a.w * scale)), std::max(8, static_cast<int>(a.h * scale))};
    const std::vector<uint8_t> px = develop(Raw{}, from, f);
    Plane lum(static_cast<size_t>(f.w) * f.h);
    for (size_t i = 0; i < lum.size(); ++i) lum[i] = luma(px[i * 4], px[i * 4 + 1], px[i * 4 + 2]) / 255;
    lum = soft(std::move(lum), f.w, f.h, 1.0f);
    struct Edge { double lean, at, much; };  // lean: radians away from upright (or level); at: how far across, -1..1
    std::array<std::vector<Edge>, 2> edges;
    const double half = std::max(f.w, f.h) / 2.0;
    for (int y = 2; y < f.h - 2; ++y)
        for (int x = 2; x < f.w - 2; ++x) {
            const auto v = [&](int i, int j) { return static_cast<double>(lum[static_cast<size_t>(y + j) * f.w + x + i]); };
            const double gx = v(1, -1) + 2 * v(1, 0) + v(1, 1) - v(-1, -1) - 2 * v(-1, 0) - v(-1, 1), gy = v(-1, 1) + 2 * v(0, 1) + v(1, 1) - v(-1, -1) - 2 * v(0, -1) - v(1, -1), m = std::hypot(gx, gy);
            if (m < 0.25) continue;
            const double up = std::atan2(gy, gx), t = up - std::numbers::pi * std::round(up / std::numbers::pi), s = up - std::numbers::pi / 2 - std::numbers::pi * std::round((up - std::numbers::pi / 2) / std::numbers::pi);
            constexpr double most = 0.38;
            if (std::fabs(t) < most) edges[0].push_back({t, (x - f.w / 2.0) / half, m});
            if (std::fabs(s) < most) edges[1].push_back({s, (y - f.h / 2.0) / half, m});
        }
    // The line lean = a + b * at that most of them are on: by trying, then by the least squares of those near it.
    const auto fit = [](const std::vector<Edge>& e, bool slopes) {
        std::pair<double, double> best{0, 0};
        if (e.size() < 60) return best;
        double most = -1;
        const size_t skip = std::max<size_t>(1, e.size() / 6000);
        for (double s = slopes ? -0.36 : 0; s <= (slopes ? 0.361 : 0); s += 0.03)
            for (double o = -0.24; o <= 0.2401; o += 0.01) { double sum = 0; for (size_t i = 0; i < e.size(); i += skip) { const double d = (e[i].lean - o - s * e[i].at) / 0.012; if (std::fabs(d) < 3) sum += e[i].much * std::exp(-d * d); } sum *= 1 - 0.25 * std::fabs(s) - 0.3 * std::fabs(o); if (sum > most) { most = sum; best = {o, s}; } }
        for (int turn = 0; turn < 6; ++turn) {
            double w = 0, x = 0, y = 0, xx = 0, xy = 0;
            for (const Edge& k : e) { const double d = (k.lean - best.first - best.second * k.at) / 0.02; if (std::fabs(d) > 3) continue; const double q = k.much * std::exp(-d * d); w += q; x += q * k.at; y += q * k.lean; xx += q * k.at * k.at; xy += q * k.at * k.lean; }
            if (w <= 0) break;
            const double det = w * xx - x * x;
            if (slopes && det > 1e-6 * w * w) best = {(y * xx - x * xy) / det, (w * xy - x * y) / det}; else best.first = y / w;
        }
        return best;
    };
    const bool stand = how != Upright::Level, lie = how == Upright::Full;
    const auto up = fit(edges[0], stand), flat = fit(edges[1], lie);
    const double level = how == Upright::Level && edges[1].size() > edges[0].size() / 2 ? flat.first : edges[0].size() >= 60 ? up.first : flat.first;
    raw.set("rotate", std::round(std::clamp(-level * 180 / std::numbers::pi, -10.0, 10.0) * 10) / 10);
    const double part = how == Upright::Auto ? 0.8 : 1.0;
    if (stand) raw.set("vertical", std::round(std::clamp(up.second / 0.55 * 100 * part, -100.0, 100.0)));
    if (lie) raw.set("horizontal", std::round(std::clamp(-flat.second / 0.55 * 100, -100.0, 100.0)));
}

// ---------------------------------------------------------------- where a point goes
RawMap::RawMap(const Raw& raw, const Rect& a) : m_area(a) {
    const auto n = [&](std::string_view id) { return raw.number(id); };
    m_half = std::max(1, std::max(a.w, a.h)) / 2.0;
    m_midX = a.x + a.w / 2.0;
    m_midY = a.y + a.h / 2.0;
    const double turn = -n("rotate") * std::numbers::pi / 180;
    m_vert = n("vertical") / 100 * 0.55; m_hori = n("horizontal") / 100 * 0.55; m_cos = std::cos(turn); m_sin = std::sin(turn);
    m_size = 100 / std::max(1.0, n("scale")); m_wide = std::exp2(-n("aspect") / 100 * 0.5); m_bulge = n("distortion") / 100 * 0.3;
    m_offX = n("offsetX") / 100 * a.w / m_half; m_offY = -n("offsetY") / 100 * a.h / m_half;
    m_moves = m_vert != 0 || m_hori != 0 || turn != 0 || m_size != 1 || m_wide != 1 || m_bulge != 0 || m_offX != 0 || m_offY != 0;
    if (!raw.fit || !m_moves) return;
    // As much larger as it takes for the whole edge to come from inside the picture.
    const auto whole = [&] {
        for (int i = 0; i < 160; ++i) {
            const double t = (i % 40) / 40.0, w = a.w - 1.0, h = a.h - 1.0;
            double x = a.x + 0.5 + (i < 40 ? t * w : i < 80 ? w : i < 120 ? w - t * w : 0), y = a.y + 0.5 + (i < 40 ? 0 : i < 80 ? t * h : i < 120 ? h : h - t * h);
            if (!under(x, y) || x < a.x || y < a.y || x > a.x + a.w || y > a.y + a.h) return false;
        }
        return true;
    };
    if (whole()) return;
    const double was = m_size;
    double lo = 0.1, hi = 1;
    for (int i = 0; i < 20; ++i) { const double k = (lo + hi) / 2; m_size = was * k; (whole() ? lo : hi) = k; }
    m_size = was * lo;
}
bool RawMap::under(double& x, double& y) const noexcept {
    const double u = ((x - m_midX) / m_half - m_offX) * m_size * m_wide, v = ((y - m_midY) / m_half - m_offY) * m_size / m_wide;
    const double tu = u * m_cos - v * m_sin, tv = u * m_sin + v * m_cos, z = 1 + m_vert * tv + m_hori * tu;
    if (z < 0.05) return false;
    const double p = tu / z, q = tv / z, k = 1 + m_bulge * (p * p + q * q);
    x = m_midX + p * k * m_half;
    y = m_midY + q * k * m_half;
    return true;
}
void RawMap::over(double& x, double& y) const noexcept {
    if (!m_moves) return;
    const double p0 = (x - m_midX) / m_half, q0 = (y - m_midY) / m_half;
    double p = p0, q = q0;
    if (m_bulge != 0) for (int i = 0; i < 12; ++i) { const double k = 1 + m_bulge * (p * p + q * q); p = p0 / k; q = q0 / k; }
    // tu = p z and tv = q z, where z is made of both.
    const double z = 1 / std::max(0.05, 1 - m_vert * q - m_hori * p), tu = p * z, tv = q * z;
    const double u = tu * m_cos + tv * m_sin, v = -tu * m_sin + tv * m_cos;
    x = m_midX + (u / (m_size * m_wide) + m_offX) * m_half;
    y = m_midY + (v * m_wide / m_size + m_offY) * m_half;
}

} // namespace qd::photo

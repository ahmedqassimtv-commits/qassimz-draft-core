// The colour math of grading. engine/shaders/pixel_ops.comp is its mirror: a change here is a change there.
#include "qd/color/Grade.h"

#include <algorithm>
#include <cmath>

#include "qd/image/Image.h"

namespace qd::grade {

namespace {

using M3 = std::array<double, 9>;
using V3d = std::array<double, 3>;

constexpr float kGrey = 0.18f;
constexpr float kPivot = 0.4613561f;  // mid grey as it is encoded for the screen
constexpr float kWhiteStop = 2.4739312f;  // log2(1 / 0.18)

M3 times(const M3& a, const M3& b) {
    M3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r[std::size_t(i * 3 + j)] += a[std::size_t(i * 3 + k)] * b[std::size_t(k * 3 + j)];
    return r;
}
V3d times(const M3& a, const V3d& v) {
    return {a[0] * v[0] + a[1] * v[1] + a[2] * v[2], a[3] * v[0] + a[4] * v[1] + a[5] * v[2], a[6] * v[0] + a[7] * v[1] + a[8] * v[2]};
}
M3 inverse(const M3& m) {
    const double a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6];
    const double k = 1 / (m[0] * a + m[1] * b + m[2] * c);
    return {a * k, (m[2] * m[7] - m[1] * m[8]) * k, (m[1] * m[5] - m[2] * m[4]) * k,
            b * k, (m[0] * m[8] - m[2] * m[6]) * k, (m[2] * m[3] - m[0] * m[5]) * k,
            c * k, (m[1] * m[6] - m[0] * m[7]) * k, (m[0] * m[4] - m[1] * m[3]) * k};
}

// ITU-R BT.709 primaries with D65, to CIE XYZ.
constexpr M3 kToXyz{0.4123907993, 0.3575843394, 0.1804807884, 0.2126390059, 0.7151686788, 0.0721923154, 0.0193308187, 0.1191947798, 0.9505321522};
constexpr M3 kBradford{0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296};

using Uv = std::array<double, 2>;  // CIE 1960
Uv uvOf(const std::array<double, 2>& xy) {
    const double d = -2 * xy[0] + 12 * xy[1] + 3;
    return {4 * xy[0] / d, 6 * xy[1] / d};
}
V3d whiteOf(const Uv& uv) {  // XYZ with Y = 1
    const double d = 2 * uv[0] - 8 * uv[1] + 4, x = 3 * uv[0] / d, y = 2 * uv[1] / d;
    return {x / y, 1, (1 - x - y) / y};
}

M3 adapt(const Uv& from, const Uv& to) {
    const V3d a = times(kBradford, whiteOf(from)), b = times(kBradford, whiteOf(to));
    const M3 cones{b[0] / a[0], 0, 0, 0, b[1] / a[1], 0, 0, 0, b[2] / a[2]};
    const M3 xyz = times(inverse(kBradford), times(cones, kBradford));
    M3 m = times(inverse(kToXyz), times(xyz, kToXyz));
    // The two whites are near the picture's white and not exactly it, so its luminance is put back.
    const V3d w = times(m, V3d{1, 1, 1});
    const double k = 1 / (kToXyz[3] * w[0] + kToXyz[4] * w[1] + kToXyz[5] * w[2]);
    for (double& v : m) v *= k;
    return m;
}

constexpr double kDayMired = 1e6 / 6504;
Uv lineAt(double mired) { return uvOf(blackBody(1e6 / mired)); }

float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
float luma(Rgb c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

}  // namespace

std::array<double, 2> blackBody(double kelvin) {
    // Kim et al., the usual cubic fit of Planck's law in CIE 1931.
    const double t = std::clamp(kelvin, 1667.0, 25000.0), i = 1000 / t;
    const double x = t < 4000 ? ((-0.2661239 * i - 0.2343589) * i + 0.8776956) * i + 0.179910
                              : ((-3.0258469 * i + 2.1070379) * i + 0.2226347) * i + 0.240390;
    const double y = t < 2222 ? ((-1.1063814 * x - 1.34811020) * x + 2.18555832) * x - 0.20219683
                   : t < 4000 ? ((-0.9549476 * x - 1.37418593) * x + 2.09137015) * x - 0.16748867
                              : ((3.0817580 * x - 5.87338670) * x + 3.75112997) * x - 0.37001483;
    return {x, y};
}

std::array<double, 9> whiteBalance(double temperature, double tint) {
    const double warm = std::fabs(temperature) * 1.4, across = std::fabs(tint) * 0.0003;  // 100: 3400 K, and 0.03 across
    M3 heat{1, 0, 0, 0, 1, 0, 0, 0, 1}, side = heat;
    if (warm > 0) {
        heat = adapt(lineAt(kDayMired), lineAt(kDayMired + warm));
        if (temperature < 0) heat = inverse(heat);
    }
    if (across > 0) {
        const Uv at = lineAt(kDayMired), a = lineAt(kDayMired - 1), b = lineAt(kDayMired + 1);
        const double du = b[0] - a[0], dv = b[1] - a[1], n = std::hypot(du, dv);
        side = adapt(at, {at[0] + dv / n * across, at[1] - du / n * across});  // below the line is magenta
        if (tint < 0) side = inverse(side);
    }
    // The other way round when cooling: undoing two steps starts with the last one.
    return temperature < 0 ? times(side, heat) : times(heat, side);
}

void pack(const Basic& b, float p[16]) {
    const auto m = whiteBalance(b.temperature, b.tint);
    const double k = std::exp2(static_cast<double>(b.exposure));
    for (std::size_t i = 0; i < 9; ++i) p[i] = static_cast<float>(m[i] * k);
    const float rest[] = {b.contrast, b.highlights, b.shadows, b.whites, b.blacks, b.saturation, b.vibrance};
    for (std::size_t i = 0; i < 7; ++i) p[9 + i] = rest[i] / 100;
}

float zones(float x, float highlights, float shadows, float whites) {
    // One after the other: each keeps lighter lighter than darker, so all of them do.
    if (highlights < 0) x += 1.5f * highlights * smooth(-0.5f, 2.5f, x);
    else x += 0.7f * highlights * smooth(-0.5f, 1.0f, x) * (1 - smooth(0.7f, kWhiteStop, x));  // white stays white
    x += 1.5f * shadows * smooth(-9, -5, x) * (1 - smooth(-3.5f, 0.5f, x));                      // black stays black
    return x + 0.8f * whites * smooth(0.9f, 2.6f, x);
}

float tone(float linear, float contrast, float blacks) {
    const float start = linear <= 0 ? linear * 12.92f : linearToSrgb(linear);
    float v = start;
    if (contrast < 0) {
        v = kPivot + (v - kPivot) * (1 + contrast * 0.5f);
    } else if (contrast > 0 && v > 0) {
        const float g = std::exp2(contrast);
        v = v <= kPivot ? kPivot * std::pow(v / kPivot, g) : v <= 1 ? 1 - (1 - kPivot) * std::pow((1 - v) / (1 - kPivot), g) : 1 + (v - 1) / g;
    }
    if (v < 0.5f) {
        const float d = 1 - std::max(v, 0.f) * 2;
        v += 0.1f * blacks * d * d;
        if (blacks < 0) v = std::max(v, std::min(start, 0.f));
    }
    return v <= 0 ? v / 12.92f : srgbToLinear(v);
}

Rgb saturate(Rgb c, float saturation, float vibrance) {
    const float y = luma(c), hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), d = hi - lo;
    float s = saturation;
    if (vibrance != 0 && hi > 1e-6f) {
        float amount = vibrance * (1 - std::clamp(d / hi, 0.f, 1.f));
        if (c.r >= hi && c.g >= c.b && d > 1e-6f) {  // red to yellow, where skin is: a sixth of a turn, skin in its middle
            const float t = (c.g - c.b) / d, near = 1 - std::fabs(t - 0.4f) / 0.4f;
            amount *= 1 - 0.5f * std::max(near, 0.f);
        }
        s *= 1 + amount;
    }
    return {y + (c.r - y) * s, y + (c.g - y) * s, y + (c.b - y) * s};
}

Rgb basic(const float p[16], Rgb l) {
    Rgb c{p[0] * l.r + p[1] * l.g + p[2] * l.b, p[3] * l.r + p[4] * l.g + p[5] * l.b, p[6] * l.r + p[7] * l.g + p[8] * l.b};
    if (const float y = luma(c); y > 1e-7f && (p[10] != 0 || p[11] != 0 || p[12] != 0)) {
        const float x = std::log2(y / kGrey), k = std::exp2(zones(x, p[10], p[11], p[12]) - x);
        c = {c.r * k, c.g * k, c.b * k};
    }
    if (p[9] != 0 || p[13] != 0) {
        const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b});
        const float top = tone(hi, p[9], p[13]), low = tone(lo, p[9], p[13]), k = hi - lo > 1e-6f ? (top - low) / (hi - lo) : 0;
        c = {low + (c.r - lo) * k, low + (c.g - lo) * k, low + (c.b - lo) * k};
    }
    if (p[14] != 1 || p[15] != 0) c = saturate(c, p[14], p[15]);
    return {std::max(c.r, 0.f), std::max(c.g, 0.f), std::max(c.b, 0.f)};
}

Rgb balance(const float t[9], bool keep, Rgb c) {
    const float y = luma(c);
    if (y <= 1e-7f) return c;
    const float x = std::log2(y / kGrey), dark = 1 - smooth(-4, 0, x), light = smooth(0, kWhiteStop, x), mid = 1 - dark - light;
    const auto gain = [&](int i) { return std::exp2(0.006f * (t[i] * dark + t[i + 3] * mid + t[i + 6] * light)); };
    const Rgb o{c.r * gain(0), c.g * gain(1), c.b * gain(2)};
    const float k = keep ? y / std::max(luma(o), 1e-9f) : 1;
    return {o.r * k, o.g * k, o.b * k};
}

}  // namespace qd::grade

// The colour math of grading. engine/shaders/pixel_ops.comp is its mirror: a change here is a change there.
#include "qd/color/Grade.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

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

Rgb balance(const float t[9], bool keep, Rgb c, const float* lights) {
    const float y = luma(c);
    if (y <= 1e-7f) return c;
    const float x = std::log2(y / kGrey), dark = 1 - smooth(-4, 0, x), light = smooth(0, kWhiteStop, x), mid = 1 - dark - light;
    const auto gain = [&](int i) { return std::exp2(0.006f * (t[i] * dark + t[i + 3] * mid + t[i + 6] * light)); };
    const Rgb o{c.r * gain(0), c.g * gain(1), c.b * gain(2)};
    float k = keep ? y / std::max(luma(o), 1e-9f) : 1;
    if (lights) k *= std::exp2(0.015f * (lights[0] * dark + lights[1] * mid + lights[2] * light));
    return {o.r * k, o.g * k, o.b * k};
}

// ---------------------------------------------------------------- the look
bool Creative::rests() const {
    return faded == 0 && vibrance == 0 && saturation == 100 && shadow[0] == 0 && shadow[1] == 0 && highlight[0] == 0 && highlight[1] == 0;
}

Rgb wheel(float x, float y) { return {y, -0.8660254f * x - 0.5f * y, 0.8660254f * x - 0.5f * y}; }

void pack(const Creative& c, float p[16]) {
    const Rgb s = wheel(c.shadow[0], c.shadow[1]), h = wheel(c.highlight[0], c.highlight[1]);
    const float all[] = {c.faded / 100, c.vibrance / 100, c.saturation / 100, s.r, s.g, s.b, h.r, h.g, h.b, c.balance / 100};
    std::copy(std::begin(all), std::end(all), p);
}

Rgb creative(const float p[16], Rgb c) {
    if (p[1] != 0 || p[2] != 1) c = saturate(c, p[2], p[1]);
    c = {std::max(c.r, 0.f), std::max(c.g, 0.f), std::max(c.b, 0.f)};
    if (const float y = luma(c); y > 1e-7f) {
        const float light = smooth(-3, 3, std::log2(y / kGrey) + 2 * p[9]), dark = 1 - light;
        const Rgb o{c.r * std::exp2(0.7f * (p[3] * dark + p[6] * light)), c.g * std::exp2(0.7f * (p[4] * dark + p[7] * light)), c.b * std::exp2(0.7f * (p[5] * dark + p[8] * light))};
        const float k = y / std::max(luma(o), 1e-9f);
        c = {o.r * k, o.g * k, o.b * k};
    }
    if (p[0] != 0) {
        const auto fade = [&](float l) {
            const float v = linearToSrgb(l), up = 1 - std::min(v, 1.f), top = std::min(v, 1.f);
            return srgbToLinear(v + p[0] * (0.16f * up * up * up - 0.07f * top * top * top));
        };
        c = {fade(c.r), fade(c.g), fade(c.b)};
    }
    return c;
}

// ---------------------------------------------------------------- vignette
void pack(const Vignette& v, float p[16]) {
    p[0] = v.amount;
    p[1] = 0.2f + 1.4f * v.midpoint / 100;             // where half of it is reached: the frame's sides are at 1
    p[2] = 0.01f + 0.9f * v.feather / 100;
    p[3] = std::clamp(v.roundness / 100, -1.f, 1.f);
}

float vignette(const float p[16], float x, float y, float aspect) {
    float across = std::fabs(2 * x - 1), down = std::fabs(2 * y - 1);
    const float wide = std::max(aspect, 1.f), tall = std::max(1 / std::max(aspect, 1e-6f), 1.f), round = std::max(p[3], 0.f);
    // Up to a circle through the middle of the short sides one way, up to the frame's own rectangle the other.
    across *= 1 + (wide - 1) * round, down *= 1 + (tall - 1) * round;
    const float n = 2 + 8 * std::max(-p[3], 0.f);
    const float d = std::pow(std::pow(across, n) + std::pow(down, n), 1 / n);
    return p[0] * smooth(p[1] - p[2], p[1] + p[2], d);
}

// ---------------------------------------------------------------- curves
std::vector<CurvePoint> curvePoints(std::string_view text) {
    std::vector<CurvePoint> out;
    const char *at = text.data(), *end = at + text.size();
    while (at < end) {
        CurvePoint p;
        auto r = std::from_chars(at, end, p.x);
        if (r.ec != std::errc{} || r.ptr == end || *r.ptr != ',') return {};
        r = std::from_chars(r.ptr + 1, end, p.y);
        if (r.ec != std::errc{} || (r.ptr != end && *r.ptr != ';') || !std::isfinite(p.x) || !std::isfinite(p.y)) return {};
        out.push_back({std::clamp(p.x, 0.f, 1.f), std::clamp(p.y, 0.f, 1.f)});
        at = r.ptr == end ? end : r.ptr + 1;
    }
    std::stable_sort(out.begin(), out.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    out.erase(std::unique(out.begin(), out.end(), [](const CurvePoint& a, const CurvePoint& b) { return b.x - a.x < 1e-4f; }), out.end());
    return out;
}

std::string curveText(const std::vector<CurvePoint>& points) {
    std::string out;
    for (const auto& p : points) {
        char one[40];
        const auto x = std::to_chars(one, one + 18, p.x, std::chars_format::fixed, 4);
        *x.ptr = ',';
        const auto y = std::to_chars(x.ptr + 1, one + sizeof one, p.y, std::chars_format::fixed, 4);
        if (!out.empty()) out += ';';
        out.append(one, y.ptr);
    }
    return out;
}

void curveSamples(const std::vector<CurvePoint>& points, bool wrap, bool flat, float* out, std::size_t count) {
    std::vector<CurvePoint> p = points;
    if (wrap && !p.empty()) {  // the same line again on either side, so it meets itself at the edge
        const auto one = p;
        for (std::size_t i = one.size(); i-- > 0;) p.insert(p.begin(), {one[i].x - 1, one[i].y});
        for (const auto& q : one) p.push_back({q.x + 1, q.y});
    }
    const std::size_t n = p.size();
    std::vector<double> d(n), m(n);
    for (std::size_t i = 0; i + 1 < n; ++i) d[i] = (double(p[i + 1].y) - p[i].y) / std::max(1e-6, double(p[i + 1].x) - p[i].x);
    for (std::size_t i = 0; i < n; ++i) m[i] = n < 2 ? 0 : i == 0 ? d[0] : i + 1 == n ? d[n - 2] : d[i - 1] * d[i] <= 0 ? 0 : (d[i - 1] + d[i]) / 2;
    for (std::size_t i = 0; i + 1 < n; ++i) {
        if (d[i] == 0) { m[i] = m[i + 1] = 0; continue; }
        const double a = m[i] / d[i], b = m[i + 1] / d[i], s = a * a + b * b;
        if (s > 9) m[i] = 3 / std::sqrt(s) * a * d[i], m[i + 1] = 3 / std::sqrt(s) * b * d[i];
    }
    std::size_t at = 0;
    for (std::size_t k = 0; k < count; ++k) {
        const double x = double(k) / double(count - 1);
        if (n == 0) { out[k] = wrap || flat ? 0.5f : float(x); continue; }
        if (x <= p[0].x) { out[k] = p[0].y; continue; }
        if (x >= p[n - 1].x) { out[k] = p[n - 1].y; continue; }
        while (at + 2 < n && x > p[at + 1].x) ++at;
        const double h = double(p[at + 1].x) - p[at].x, t = (x - p[at].x) / h, t2 = t * t, t3 = t2 * t;
        out[k] = float((2 * t3 - 3 * t2 + 1) * p[at].y + (t3 - 2 * t2 + t) * h * m[at] + (3 * t2 - 2 * t3) * p[at + 1].y + (t3 - t2) * h * m[at + 1]);
    }
}

namespace {
float readCurve(const float* tables, int which, float v) {
    const float x = std::clamp(v, 0.f, 1.f) * float(kCurveSize - 1);
    const auto i = std::size_t(x), j = std::min(i + 1, kCurveSize - 1);
    const float* t = tables + std::size_t(which) * kCurveSize;
    return t[i] + (t[j] - t[i]) * (x - float(i));
}
// Hue (turns), saturation and brightness of code values, as the colour strips in the panel show them.
Rgb hsv(Rgb e) {
    const float hi = std::max({e.r, e.g, e.b}), lo = std::min({e.r, e.g, e.b}), d = hi - lo;
    if (d <= 1e-6f) return {0, 0, hi};
    const float h = hi == e.r ? (e.g - e.b) / d : hi == e.g ? 2 + (e.b - e.r) / d : 4 + (e.r - e.g) / d;
    return {h < 0 ? h / 6 + 1 : h / 6, d / hi, hi};
}
Rgb rgbOf(Rgb c) {
    const auto part = [&](float n) {
        const float k = std::fmod(n + c.r * 6, 6.f);
        return c.b - c.b * c.g * std::max(0.f, std::min({k, 4 - k, 1.f}));
    };
    return {part(5), part(3), part(1)};
}
Rgb encoded(Rgb c) { return {linearToSrgb(std::max(c.r, 0.f)), linearToSrgb(std::max(c.g, 0.f)), linearToSrgb(std::max(c.b, 0.f))}; }
Rgb decoded(Rgb c) { return {srgbToLinear(std::max(c.r, 0.f)), srgbToLinear(std::max(c.g, 0.f)), srgbToLinear(std::max(c.b, 0.f))}; }
}  // namespace

Rgb curves(const float* t, Rgb c) {
    const Rgb e = encoded(c);
    const auto through = [&](float v, int own) {
        const float over = std::max(v - 1, 0.f);  // brighter than white keeps its distance from it
        const float m = readCurve(t, Master, v) + over;
        return readCurve(t, own, m) + std::max(m - 1, 0.f);
    };
    const Rgb o{through(e.r, Red), through(e.g, Green), through(e.b, Blue)};
    const Rgb h = hsv(o);
    Rgb l = decoded(o);
    // A grey has no hue: what the hue curves do fades in with the colour.
    const float has = smooth(0.01f, 0.08f, h.g), y = luma(l);
    const float turn = (readCurve(t, HueHue, h.r) - 0.5f) * has;
    if (std::fabs(turn) > 1e-5f) {
        float to = h.r + turn;
        to -= std::floor(to);
        l = decoded(rgbOf({to, h.g, h.b}));
        const float k = y / std::max(luma(l), 1e-7f);  // another colour of the same brightness
        l = {l.r * k, l.g * k, l.b * k};
    }
    const float level = std::clamp(0.2126f * o.r + 0.7152f * o.g + 0.0722f * o.b, 0.f, 1.f);
    const float gain = std::exp2((readCurve(t, HueLuma, h.r) - 0.5f) * 3 * has);
    const float sat = (1 + (2 * readCurve(t, HueSat, h.r) - 1) * has) * 2 * readCurve(t, LumaSat, level) * 2 * readCurve(t, SatSat, h.g);
    return {std::max(gain * (y + (l.r - y) * sat), 0.f), std::max(gain * (y + (l.g - y) * sat), 0.f), std::max(gain * (y + (l.b - y) * sat), 0.f)};
}

// ---------------------------------------------------------------- one colour of the picture
void pack(const Key& k, int show, float p[16]) {
    const float all[] = {k.hue / 360, k.hueRange / 360, std::max(k.hueSoft / 360, 1e-4f), k.satLow / 100, k.satHigh / 100, std::max(k.satSoft / 100, 1e-4f),
                         k.lumaLow / 100, k.lumaHigh / 100, std::max(k.lumaSoft / 100, 1e-4f), k.invert ? 1.f : 0.f, float(show)};
    std::fill_n(p, 16, 0.f);
    std::copy(std::begin(all), std::end(all), p);
}

float key(const float p[16], Rgb linear) {
    const Rgb e = encoded(linear), h = hsv(e);
    const float level = std::clamp(0.2126f * e.r + 0.7152f * e.g + 0.0722f * e.b, 0.f, 1.f);
    float away = std::fabs(h.r - p[0]);
    away = std::min(away, 1 - away);
    float m = 1;
    if (p[1] < 0.4999f) m = (1 - smooth(p[1], p[1] + p[2], away)) * smooth(0.01f, 0.08f, h.g);
    m *= smooth(p[3] - p[5], p[3], h.g) * (1 - smooth(p[4], p[4] + p[5], h.g));
    m *= smooth(p[6] - p[8], p[6], level) * (1 - smooth(p[7], p[7] + p[8], level));
    return p[9] > 0.5f ? 1 - m : m;
}

Rgb correct(const float* t, Rgb c) {
    c = basic(t, c);
    return balance(t + 16, t[25] > 0.5f, c, t + 26);
}

Rgb secondary(const float p[16], const float* correction, Rgb c) {
    const float m = key(p, c);
    if (p[10] > 3.5f) return {m, m, m};
    if (p[10] > 2.5f) return {srgbToLinear(m), srgbToLinear(m), srgbToLinear(m)};
    const Rgb to = m > 0 ? correct(correction, c) : c;
    const Rgb o{c.r + (to.r - c.r) * m, c.g + (to.g - c.g) * m, c.b + (to.b - c.b) * m};
    if (p[10] < 0.5f) return o;
    const float rest = p[10] > 1.5f ? 0 : luma(c);
    return {rest + (o.r - rest) * m, rest + (o.g - rest) * m, rest + (o.b - rest) * m};
}

// ---------------------------------------------------------------- Color Mode
bool ModePart::rests() const {
    return temperature == 0 && tint == 0 && balanceX == 0 && balanceY == 0 && exposure == 0 && contrast == 1 && black == 0 && saturation == 1;
}

Rgb push(float x, float y) {
    const float r = 1.5748f * y, b = 1.8556f * x, g = -(0.2126f * r + 0.0722f * b) / 0.7152f;
    return {std::exp2(r), std::exp2(g), std::exp2(b)};
}

void pack(const ModePart (&parts)[kModeParts], float* t) {
    for (std::size_t z = 0; z < kModeParts; ++z, t += kModeSize) {
        const ModePart& m = parts[z];
        const auto w = whiteBalance(m.temperature, m.tint);
        const double k = std::exp2(double(m.exposure));
        for (std::size_t i = 0; i < 9; ++i) t[i] = float(w[i] * k);
        const Rgb to = push(m.balanceX, m.balanceY);
        const float rest[] = {to.r, to.g, to.b, std::max(m.contrast, 0.f), std::clamp(kPivot + m.pivot, 0.05f, 0.95f), m.black, std::max(m.saturation, 0.f), m.low, m.high, std::max(m.soft, 1e-3f), m.rests() ? 0.f : 1.f};
        std::copy(std::begin(rest), std::end(rest), t + 9);
    }
}

namespace {
float modeTone(float linear, float contrast, float pivot, float black) {
    const float start = linear <= 0 ? linear * 12.92f : linearToSrgb(linear);
    float v = start;
    if (contrast < 1) v = pivot + (v - pivot) * contrast;
    else if (contrast > 1 && v > 0)
        v = v <= pivot ? pivot * std::pow(v / pivot, contrast) : v <= 1 ? 1 - (1 - pivot) * std::pow((1 - v) / (1 - pivot), contrast) : 1 + (v - 1) / contrast;
    if (v < 0.5f) {
        const float d = 1 - std::max(v, 0.f) * 2;
        v += 0.25f * black * d * d;
        if (black < 0) v = std::max(v, std::min(start, 0.f));
    }
    return v <= 0 ? v / 12.92f : srgbToLinear(v);
}
}  // namespace

Rgb mode(const float* t, Rgb c) {
    for (std::size_t z = 0; z < kModeParts; ++z, t += kModeSize) {
        if (t[19] < 0.5f) continue;
        const float was = luma(c), x = std::log2(std::max(was, 1e-7f) / kGrey);
        float w = 1;
        if (z == 1) w = 1 - smooth(-4, 0.5f, x);
        else if (z == 2) w = smooth(-0.5f, kWhiteStop, x);
        else if (z == 3) {
            const float v = std::clamp(linearToSrgb(std::max(was, 0.f)), 0.f, 1.f);
            w = smooth(t[16] - t[18], t[16], v) * (1 - smooth(t[17], t[17] + t[18], v));
        }
        Rgb l{std::max(t[0] * c.r + t[1] * c.g + t[2] * c.b, 0.f), std::max(t[3] * c.r + t[4] * c.g + t[5] * c.b, 0.f), std::max(t[6] * c.r + t[7] * c.g + t[8] * c.b, 0.f)};
        const Rgb to{l.r * t[9], l.g * t[10], l.b * t[11]};
        const float k = luma(l) / std::max(luma(to), 1e-9f);
        l = {to.r * k, to.g * k, to.b * k};
        if (t[12] != 1 || t[14] != 0) {
            const float hi = std::max({l.r, l.g, l.b}), lo = std::min({l.r, l.g, l.b});
            const float top = modeTone(hi, t[12], t[13], t[14]), low = modeTone(lo, t[12], t[13], t[14]), s = hi - lo > 1e-6f ? (top - low) / (hi - lo) : 0;
            l = {low + (l.r - lo) * s, low + (l.g - lo) * s, low + (l.b - lo) * s};
        }
        const float y = luma(l);
        const auto put = [&](float was1, float now) { return was1 + (std::max(y + (now - y) * t[15], 0.f) - was1) * w; };
        c = {put(c.r, l.r), put(c.g, l.g), put(c.b, l.b)};
    }
    return c;
}

void shiftCurves(const std::vector<Shift>& shifts, std::vector<CurvePoint> (&out)[3]) {
    for (auto& o : out) o.clear();
    std::vector<Shift> s;
    for (const Shift& one : shifts)
        if (one.hue >= 0) s.push_back(one), s.back().hue = std::fmod(one.hue, 360.f);
    if (s.empty() || std::all_of(s.begin(), s.end(), [](const Shift& a) { return a.sat == 0 && a.turn == 0 && a.luma == 0; })) return;
    std::sort(s.begin(), s.end(), [](const Shift& a, const Shift& b) { return a.hue < b.hue; });
    const auto put = [&](float hue, float sat, float turn, float light) {
        const float x = (hue - 360 * std::floor(hue / 360)) / 360;
        out[0].push_back({x, 0.5f + std::clamp(sat, -1.f, 1.f) / 2});
        out[1].push_back({x, 0.5f + std::clamp(turn, -1.f, 1.f) / 6});
        out[2].push_back({x, 0.5f + std::clamp(light, -1.f, 1.f) / 2});
    };
    // Each colour has its hill; where the next one is far, the ground between them stays as it was.
    constexpr float kReach = 45;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const Shift &a = s[i], &b = s[(i + 1) % s.size()];
        const float gap = i + 1 < s.size() ? b.hue - a.hue : b.hue + 360 - a.hue;
        put(a.hue, a.sat, a.turn, a.luma);
        if (gap > 2 * kReach) put(a.hue + kReach, 0, 0, 0), put(b.hue - kReach, 0, 0, 0);
        else put(a.hue + gap / 2, (a.sat + b.sat) / 4, (a.turn + b.turn) / 4, (a.luma + b.luma) / 4);
    }
    for (auto& o : out) std::sort(o.begin(), o.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
}

std::vector<float> mainHues(const std::vector<Rgb>& pixels, std::size_t most) {
    std::array<double, 72> count{};
    for (const Rgb& p : pixels) {
        const Rgb h = hsv(encoded(p));
        if (h.g < 0.06f || h.b < 0.06f) continue;
        count[std::min(std::size_t(h.r * 72), std::size_t(71))] += double(h.g) * std::sqrt(double(h.b));
    }
    std::array<double, 72> soft{};
    for (std::size_t i = 0; i < 72; ++i)
        for (int d = -3; d <= 3; ++d) soft[i] += count[(i + 72 + std::size_t(d + 72)) % 72] * (4 - std::abs(d));
    const double all = std::max(*std::max_element(soft.begin(), soft.end()), 1e-9);
    std::vector<float> out;
    while (out.size() < most) {
        const std::size_t at = std::size_t(std::max_element(soft.begin(), soft.end()) - soft.begin());
        if (soft[at] < all * 0.02) break;
        out.push_back((float(at) + 0.5f) * 5);
        for (int d = -5; d <= 5; ++d) soft[(at + 72 + std::size_t(d + 72)) % 72] = 0;
    }
    return out;
}

// ---------------------------------------------------------------- auto
void balanceFor(Rgb c, float& temperature, float& tint) {
    temperature = tint = 0;
    if (luma(c) <= 1e-6f) return;
    const auto off = [&](double t, double i) {
        const auto m = whiteBalance(t, i);
        const double r = m[0] * c.r + m[1] * c.g + m[2] * c.b, g = m[3] * c.r + m[4] * c.g + m[5] * c.b, b = m[6] * c.r + m[7] * c.g + m[8] * c.b;
        const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        return std::hypot(r / y - 1, g / y - 1, b / y - 1);
    };
    double t = 0, i = 0, best = off(0, 0);
    for (double step = 32; step > 0.05; step /= 2)  // down the slope, a finer step each time it stops falling
        for (bool moved = true; moved;) {
            moved = false;
            for (const auto& [dt, di] : {std::pair{step, 0.0}, std::pair{-step, 0.0}, std::pair{0.0, step}, std::pair{0.0, -step}}) {
                const double nt = std::clamp(t + dt, -100.0, 100.0), ni = std::clamp(i + di, -100.0, 100.0), at = off(nt, ni);
                if (at < best - 1e-12) best = at, t = nt, i = ni, moved = true;
            }
        }
    temperature = float(t);
    tint = float(i);
}

Basic autoTone(const std::vector<Rgb>& pixels) {
    Basic b;
    if (pixels.size() < 16) return b;
    // The white balance, from what is nearly grey: its average is made grey, in part, because a room lit warm is warm.
    double r = 0, g = 0, bl = 0, n = 0;
    for (const Rgb& c : pixels) {
        const Rgb h = hsv(encoded(c));
        if (h.b < 0.15f || h.b > 0.97f || h.g > 0.3f) continue;
        const double w = 1 - h.g / 0.3;
        r += w * c.r, g += w * c.g, bl += w * c.b, n += w;
    }
    if (n > 0.02 * double(pixels.size())) {
        balanceFor({float(r / n), float(g / n), float(bl / n)}, b.temperature, b.tint);
        b.temperature = std::clamp(b.temperature, -60.f, 60.f) * 0.7f;
        b.tint = std::clamp(b.tint, -40.f, 40.f) * 0.7f;
    }
    std::vector<float> light;
    light.reserve(pixels.size());
    float p[16];
    pack(b, p);
    for (const Rgb& c : pixels) light.push_back(luma(basic(p, c)));
    std::sort(light.begin(), light.end());
    const auto part = [&](double q) { return std::max(light[std::size_t(q * double(light.size() - 1))], 1e-6f); };
    const float low = part(0.005), middle = part(0.5), high = part(0.995);
    // The middle goes most of the way to where a picture reads, unless that would burn what is bright.
    b.exposure = std::clamp(0.6f * std::log2(0.16f / middle), -1.5f, 1.5f);
    b.exposure = std::min(b.exposure, std::max(0.f, std::log2(1 / high) + 0.6f));
    // A flat shot gets contrast until its ends are three quarters of the range apart, or the setting is strong.
    const auto level = [&](float from) {
        pack(b, p);
        return linearToSrgb(luma(basic(p, {from, from, from})));
    };
    while (b.contrast < 60 && level(high) - level(low) < 0.72f) b.contrast += 2;
    const auto solve = [&](float from, float target, float Basic::* what) {
        float a = -100, z = 100;
        for (int i = 0; i < 24; ++i) {
            b.*what = (a + z) / 2;
            pack(b, p);
            (luma(basic(p, {from, from, from})) < target ? a : z) = b.*what;
        }
        b.*what = std::round(b.*what * 10) / 10;
    };
    // The ends, each with its own control; whites that are far over are brought in by the highlights as well.
    const float lit = high * std::exp2(b.exposure);
    if (lit > 1) b.highlights = -std::round(std::min(60.f, 60 * std::log2(lit)));
    if (low < 0.25f) solve(low, 0.0016f, &Basic::blacks);
    if (lit > 0.25f) solve(high, 0.9f, &Basic::whites);
    b.exposure = std::round(b.exposure * 100) / 100;
    b.temperature = std::round(b.temperature * 10) / 10;
    b.tint = std::round(b.tint * 10) / 10;
    return b;
}

namespace {
// A picture as three tones: how bright each is in stops, and what colour it leans to, in stops of each channel.
struct Tones { double level[3] = {}, lean[3][3] = {}, colour = 0; };
Tones tonesOf(const std::vector<Rgb>& pixels) {
    Tones t;
    std::vector<std::pair<float, const Rgb*>> by;
    by.reserve(pixels.size());
    for (const Rgb& c : pixels)
        if (const float y = luma(c); y > 1e-5f) by.emplace_back(std::log2(y / kGrey), &c);
    if (by.size() < 9) return t;
    std::sort(by.begin(), by.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t z = 0; z < 3; ++z) {
        const std::size_t from = by.size() * z / 3, to = by.size() * (z + 1) / 3;
        double sum[4] = {};
        for (std::size_t i = from; i < to; ++i) {
            sum[0] += by[i].second->r, sum[1] += by[i].second->g, sum[2] += by[i].second->b;
            sum[3] += by[i].first;
        }
        t.level[z] = sum[3] / double(to - from);
        const double y = 0.2126 * sum[0] + 0.7152 * sum[1] + 0.0722 * sum[2];
        for (int c = 0; c < 3; ++c) t.lean[z][c] = std::log2(std::max(sum[c], 1e-9) / std::max(y, 1e-9));
    }
    for (const auto& [x, c] : by) {
        const float hi = std::max({c->r, c->g, c->b}), lo = std::min({c->r, c->g, c->b});
        t.colour += hi > 0 ? (hi - lo) / hi : 0;
    }
    t.colour /= double(by.size());
    return t;
}
}  // namespace

Match match(const std::vector<Rgb>& from, const std::vector<Rgb>& to) {
    Match m;
    const Tones want = tonesOf(to);
    std::vector<Rgb> now = from;
    for (int round = 0; round < 12; ++round) {  // one range leans on the next: a few steps settle all three
        const Tones have = tonesOf(now);
        for (std::size_t z = 0; z < 3; ++z) {
            m.lights[z] = std::clamp(m.lights[z] + float(0.6 * (want.level[z] - have.level[z]) / 0.015), -100.f, 100.f);
            for (std::size_t c = 0; c < 3; ++c) m.tints[z * 3 + c] = std::clamp(m.tints[z * 3 + c] + float(0.6 * (want.lean[z][c] - have.lean[z][c]) / 0.006), -100.f, 100.f);
        }
        if (have.colour > 0.01) m.saturation = std::clamp(m.saturation * float(std::pow(std::max(want.colour, 0.0) / have.colour, 0.5)), 0.f, 200.f);
        for (std::size_t i = 0; i < from.size(); ++i) now[i] = balance(m.tints, true, saturate(from[i], m.saturation / 100, 0), m.lights);
    }
    return m;
}

}  // namespace qd::grade

// CPU mirror of engine/shaders/pixel_ops.comp. Keep both in sync.
#include "qd/effects/PixelOps.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "qd/color/Grade.h"
#include "qd/core/JobSystem.h"
#include "qd/core/Math.h"

namespace qd::fx {

namespace {
struct V3 { float r, g, b; };
inline float luma(V3 c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
inline V3 enc(V3 c) { return {linearToSrgb(c.r), linearToSrgb(c.g), linearToSrgb(c.b)}; }
inline float lin1(float v) { return srgbToLinear(v); }
inline V3 lin(V3 c) { return {lin1(c.r), lin1(c.g), lin1(c.b)}; }
inline float c01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float smooth01(float e0, float e1, float x) {
    float t = c01((x - e0) / std::max(e1 - e0, 1e-6f));
    return t * t * (3.0f - 2.0f * t);
}
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline float fract(float x) { return x - std::floor(x); }

V3 rgb2hsl(V3 c) {
    float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b});
    float l = (mx + mn) * 0.5f, h = 0, s = 0, d = mx - mn;
    if (d > 1e-6f) {
        s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
        if (mx == c.r) h = (c.g - c.b) / d + (c.g < c.b ? 6.0f : 0.0f);
        else if (mx == c.g) h = (c.b - c.r) / d + 2.0f;
        else h = (c.r - c.g) / d + 4.0f;
        h /= 6.0f;
    }
    return {h, s, l};
}
float hue2rgb(float p, float q, float t) {
    if (t < 0) t += 1;
    if (t > 1) t -= 1;
    if (t < 1.0f / 6) return p + (q - p) * 6 * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3) return p + (q - p) * (2.0f / 3 - t) * 6;
    return p;
}
V3 hsl2rgb(V3 h) {
    if (h.g <= 1e-6f) return {h.b, h.b, h.b};
    float q = h.b < 0.5f ? h.b * (1 + h.g) : h.b + h.g - h.b * h.g;
    float p = 2 * h.b - q;
    return {hue2rgb(p, q, h.r + 1.0f / 3), hue2rgb(p, q, h.r), hue2rgb(p, q, h.r - 1.0f / 3)};
}
float lutAt(std::span<const float> t, int ch, float v) {
    float x = c01(v) * 255.0f;
    int i = static_cast<int>(std::floor(x)), j = std::min(i + 1, 255);
    return mixf(t[ch * 256 + i], t[ch * 256 + j], x - i);
}

void pixel(int op, const float* p, std::span<const float> tbl, float* px, int x, int y, int w, int h) {
    if (op == 12) { for (int k = 0; k < 4; ++k) px[k] *= p[0]; return; }
    if (op == 13) {
        float cx = w * 0.5f, cy = h * 0.5f;
        float dd = Vec2(x + 0.5f - cx, y + 0.5f - cy).length() / std::sqrt(cx * cx + cy * cy);
        float soft = std::max(p[1], 0.01f);
        float t = c01((dd - (1.0f - soft)) / soft);
        float k = 1.0f - p[0] * t * t * (3.0f - 2.0f * t);
        px[0] *= k; px[1] *= k; px[2] *= k;
        return;
    }
    if (op == 14) {
        float l = luma({px[0], px[1], px[2]});
        float k = l > p[0] ? std::min((l - p[0]) / std::max(1e-4f, 1.0f - p[0]), 1.0f) : 0.0f;
        for (int c = 0; c < 4; ++c) px[c] *= k;
        return;
    }
    const float a = px[3];
    if (a <= 1e-6f) return;
    V3 L{px[0] / a, px[1] / a, px[2] / a};
    auto store = [&](V3 c, float na) { px[0] = c.r * na; px[1] = c.g * na; px[2] = c.b * na; px[3] = na; };

    if (op == 16) {
        V3 o{L.r * p[0] + L.g * p[1] + L.b * p[2] + p[9], L.r * p[3] + L.g * p[4] + L.b * p[5] + p[10],
             L.r * p[6] + L.g * p[7] + L.b * p[8] + p[11]};
        store({std::max(o.r, 0.f), std::max(o.g, 0.f), std::max(o.b, 0.f)}, a);
        return;
    }
    if (op == 10) {
        V3 e = enc(L);
        V3 k{p[0], p[1], p[2]};
        float cb = -0.1687f * e.r - 0.3313f * e.g + 0.5f * e.b, cr = 0.5f * e.r - 0.4187f * e.g - 0.0813f * e.b;
        float kb = -0.1687f * k.r - 0.3313f * k.g + 0.5f * k.b, kr = 0.5f * k.r - 0.4187f * k.g - 0.0813f * k.b;
        float dist = std::sqrt((cb - kb) * (cb - kb) + (cr - kr) * (cr - kr));
        float alpha = smooth01(p[3], p[3] + std::max(p[4], 1e-4f), dist);
        float spill = p[5];
        if (spill > 0) {
            if (k.g >= k.r && k.g >= k.b) e.g = mixf(e.g, std::min(e.g, (e.r + e.b) * 0.5f), spill);
            else if (k.b >= k.r) e.b = mixf(e.b, std::min(e.b, (e.r + e.g) * 0.5f), spill);
            else e.r = mixf(e.r, std::min(e.r, (e.g + e.b) * 0.5f), spill);
        }
        store(lin(e), a * alpha);
        return;
    }
    if (op == 11) {
        float l = luma(enc(L));
        float alpha = smooth01(p[0] - p[1], p[0] + p[1], l);
        if (p[2] > 0.5f) alpha = 1 - alpha;
        store(L, a * alpha);
        return;
    }
    if (op == 26 || op == 27) {
        const grade::Rgb in{L.r, L.g, L.b};
        const grade::Rgb o = op == 26 ? grade::curves(tbl.data(), in) : grade::secondary(p, tbl.data(), in);
        store({o.r, o.g, o.b}, a);
        return;
    }
    if (op == 31) {
        const grade::Rgb o = grade::creative(p, {L.r, L.g, L.b});
        store({o.r, o.g, o.b}, a);
        return;
    }
    if (op == 32) {
        const float k = std::exp2(grade::vignette(p, (static_cast<float>(x) + 0.5f) / static_cast<float>(w), (static_cast<float>(y) + 0.5f) / static_cast<float>(h),
                                                  static_cast<float>(w) / static_cast<float>(h)));
        for (int c = 0; c < 3; ++c) px[c] *= k;
        return;
    }
    if (op == 28) {
        const grade::Rgb o = grade::mode(tbl.data(), {L.r, L.g, L.b});
        store({o.r, o.g, o.b}, a);
        return;
    }
    if (op == 29) {  // what the edge-keeping blur averages: the brightness and its square
        const float v = linearToSrgb(std::max(luma(L), 0.f));
        px[0] = v, px[1] = v * v, px[2] = 0, px[3] = 1;
        return;
    }
    if (op == 30) {  // its line through each neighbourhood: steep where there is an edge, flat where there is texture
        const float mean = px[0], k = std::max(px[1] - mean * mean, 0.f), q = k / (k + p[0]);
        px[0] = q, px[1] = mean * (1 - q), px[2] = 0, px[3] = 1;
        return;
    }
    if (op >= 17 && op <= 19) {  // grading works on light, not on code values: see qd/color/Grade.h
        const grade::Rgb in{L.r, L.g, L.b};
        const grade::Rgb o = op == 17 ? grade::basic(p, in) : op == 18 ? grade::balance(p, p[9] > 0.5f, in, p + 10) : grade::saturate(in, 1 + p[1] / 100, p[0] / 100);
        store({std::max(o.r, 0.f), std::max(o.g, 0.f), std::max(o.b, 0.f)}, a);
        return;
    }
    const V3 orig = L;
    V3 e = enc(L);
    switch (op) {
        case 1: e = {1 - c01(e.r), 1 - c01(e.g), 1 - c01(e.b)}; break;
        case 2: { float v = luma(e) >= p[0] ? 1.f : 0.f; e = {v, v, v}; break; }
        case 3: {
            float n = std::max(p[0], 2.0f);
            auto q = [&](float v) { return std::floor(c01(v) * (n - 1) + 0.5f) / (n - 1); };
            e = {q(e.r), q(e.g), q(e.b)};
            break;
        }
        case 4: {
            V3 hsl = rgb2hsl({c01(e.r), c01(e.g), c01(e.b)});
            hsl.r = fract(hsl.r + p[0] / 360.0f);
            hsl.g = c01(hsl.g * (1 + p[1] / 100.0f));
            float Lg = p[2] / 100.0f;
            hsl.b = Lg >= 0 ? hsl.b + (1 - hsl.b) * Lg : hsl.b * (1 + Lg);
            e = hsl2rgb(hsl);
            break;
        }
        case 5: {
            float l = luma(e);
            V3 t{mixf(p[0], p[3], l), mixf(p[1], p[4], l), mixf(p[2], p[5], l)};
            e = {mixf(e.r, t.r, p[6]), mixf(e.g, t.g, p[6]), mixf(e.b, t.b, p[6])};
            break;
        }
        case 6: { float l = luma(e); e = {l, l, l}; break; }
        case 7: {
            float k = 1 + p[1] / 100.0f, b = p[0] / 100.0f;
            e = {(e.r - 0.5f) * k + 0.5f + b, (e.g - 0.5f) * k + 0.5f + b, (e.b - 0.5f) * k + 0.5f + b};
            break;
        }
        case 8: {
            auto lv = [&](float v) {
                float t = c01((v - p[0]) / std::max(p[1] - p[0], 1e-4f));
                t = std::pow(t, 1.0f / std::max(p[2], 0.01f));
                return p[3] + t * (p[4] - p[3]);
            };
            e = {lv(e.r), lv(e.g), lv(e.b)};
            break;
        }
        case 9: e = {lutAt(tbl, 1, lutAt(tbl, 0, e.r)), lutAt(tbl, 2, lutAt(tbl, 0, e.g)), lutAt(tbl, 3, lutAt(tbl, 0, e.b))}; break;
        case 20: {
            int n = static_cast<int>(p[0]);
            auto at = [&](int r, int g, int b, int c) { return tbl[static_cast<size_t>(((b * n + g) * n + r) * 3 + c)]; };
            float xs[3] = {c01(e.r) * (n - 1), c01(e.g) * (n - 1), c01(e.b) * (n - 1)};
            int i0[3], i1[3];
            float f[3];
            for (int k = 0; k < 3; ++k) {
                i0[k] = static_cast<int>(std::floor(xs[k]));
                i1[k] = std::min(i0[k] + 1, n - 1);
                f[k] = xs[k] - i0[k];
            }
            // Tetrahedral: of the six pyramids of the cell the one the colour lies in. Greys stay grey (see pixel_ops.comp).
            const int most = f[0] >= f[1] ? (f[1] >= f[2] || f[0] >= f[2] ? 0 : 2) : (f[2] > f[1] ? 2 : 1);
            const int least = f[0] >= f[1] ? (f[1] >= f[2] ? 2 : 1) : (f[0] >= f[2] ? 2 : 0);
            int one[3] = {i0[0], i0[1], i0[2]}, two[3] = {i1[0], i1[1], i1[2]};
            one[most] = i1[most];
            two[least] = i0[least];
            const float hi = f[most], lo = f[least], mid = f[0] + f[1] + f[2] - hi - lo;
            float out[3];
            for (int c = 0; c < 3; ++c)
                out[c] = at(i0[0], i0[1], i0[2], c) * (1 - hi) + at(one[0], one[1], one[2], c) * (hi - mid) + at(two[0], two[1], two[2], c) * (mid - lo) + at(i1[0], i1[1], i1[2], c) * lo;
            e = {mixf(e.r, out[0], p[1]), mixf(e.g, out[1], p[1]), mixf(e.b, out[2], p[1])};
            break;
        }
        case 15: {
            float th = p[0];
            auto s = [&](float v) { return v > th ? 1 - v : v; };
            e = {s(e.r), s(e.g), s(e.b)};
            break;
        }
        case 21: {
            float ex = std::clamp(p[0], 0.1f, 20.0f) / 10.0f;
            e = {std::pow(c01(e.r), ex), std::pow(c01(e.g), ex), std::pow(c01(e.b), ex)};
            break;
        }
        case 22: {
            float l = luma({c01(e.r), c01(e.g), c01(e.b)});
            float b = p[0], wh = std::max(p[1], b + 1e-4f), soft = std::max(p[2], 0.0f);
            float v = soft <= 1e-5f
                          ? ((l >= b && l <= wh) ? 1.0f : 0.0f)
                          : smooth01(b - soft, b + soft, l) * (1.0f - smooth01(wh - soft, wh + soft, l));
            if (p[3] > 0.5f) v = 1.0f - v;
            e = {v, v, v};
            break;
        }
        case 23: {
            if (p[4] > 0.5f && (static_cast<float>(x) + 0.5f) / static_cast<float>(w) < p[5] / 100.0f) break;
            float k = p[1] / 100.0f;
            float br = p[0] / 100.0f;
            e = {(e.r - 0.5f) * k + 0.5f + br, (e.g - 0.5f) * k + 0.5f + br, (e.b - 0.5f) * k + 0.5f + br};
            if (std::fabs(p[2]) > 1e-5f) {
                V3 hsl = rgb2hsl({c01(e.r), c01(e.g), c01(e.b)});
                hsl.r = fract(hsl.r + p[2] / 360.0f);
                e = hsl2rgb(hsl);
            }
            float l = luma(e);
            float sf = p[3] / 100.0f;
            e = {l + (e.r - l) * sf, l + (e.g - l) * sf, l + (e.b - l) * sf};
            break;
        }
        case 24: {
            V3 ec{c01(e.r), c01(e.g), c01(e.b)};
            float dr = ec.r - p[0], dg = ec.g - p[1], db = ec.b - p[2];
            float dist = std::sqrt(dr * dr + dg * dg + db * db) / 1.7320508f;
            float sim = p[3] / 100.0f;
            float feather = std::max(sim * 0.25f, 0.02f);
            float keep = 1.0f - smooth01(std::max(0.0f, sim - feather * 0.5f), sim + feather * 0.5f, dist);
            if (p[4] > 0.5f) keep = 1.0f - keep;
            float g = luma(ec);
            e = {mixf(g, ec.r, keep), mixf(g, ec.g, keep), mixf(g, ec.b, keep)};
            break;
        }
        case 25: {
            V3 ec{c01(e.r), c01(e.g), c01(e.b)};
            V3 srcHsl = rgb2hsl(ec);
            V3 fromHsl = rgb2hsl({p[0], p[1], p[2]});
            V3 toHsl = rgb2hsl({p[3], p[4], p[5]});
            float dh = std::fabs(srcHsl.r - fromHsl.r);
            if (dh > 0.5f) dh = 1.0f - dh;
            float tol = p[8] / 100.0f * 0.5f;
            float soft = std::max(p[9] / 100.0f * 0.25f, 1e-4f);
            float matte = 1.0f - smooth01(tol, tol + soft, dh);
            if (fromHsl.g > 0.05f) matte *= smooth01(0.02f, 0.12f, srcHsl.g);
            if (p[10] > 0.5f) {
                e = {matte, matte, matte};
                break;
            }
            int mode = static_cast<int>(p[6] + 0.5f);
            bool tf = p[7] > 0.5f;
            V3 dstHsl = srcHsl;
            dstHsl.r = tf ? fract(srcHsl.r + (toHsl.r - fromHsl.r)) : toHsl.r;
            if (mode == 2 || mode == 3) dstHsl.g = tf ? c01(srcHsl.g + (toHsl.g - fromHsl.g)) : toHsl.g;
            if (mode == 1 || mode == 3) dstHsl.b = tf ? c01(srcHsl.b + (toHsl.b - fromHsl.b)) : toHsl.b;
            V3 repl = hsl2rgb(dstHsl);
            e = {mixf(ec.r, repl.r, matte), mixf(ec.g, repl.g, matte), mixf(ec.b, repl.b, matte)};
            break;
        }
        default: return;
    }
    V3 out = lin({std::max(e.r, 0.f), std::max(e.g, 0.f), std::max(e.b, 0.f)});
    if (op == 1 && p[0] > 0) out = {mixf(out.r, orig.r, p[0]), mixf(out.g, orig.g, p[0]), mixf(out.b, orig.b, p[0])};
    store(out, a);
}
} // namespace

void applyPixelOp(Image& img, int op, std::span<const float> params, std::span<const float> table) {
    float p[16] = {0};
    std::copy_n(params.begin(), std::min<size_t>(params.size(), 16), p);
    const int w = img.width(), h = img.height();
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 8, [&](size_t y0, size_t y1) {
        for (size_t y = y0; y < y1; ++y) {
            float* row = img.row(static_cast<int>(y));
            for (int x = 0; x < w; ++x) pixel(op, p, table, row + x * 4, x, static_cast<int>(y), w, h);
        }
    });
}

std::vector<float> curveTable(const float y[5]) {
    // Fritsch-Carlson monotone cubic interpolation (no overshoot = no colour artefacts).
    const float xs[5] = {0, 0.25f, 0.5f, 0.75f, 1};
    float d[4], m[5];
    for (int i = 0; i < 4; ++i) d[i] = (y[i + 1] - y[i]) / 0.25f;
    m[0] = d[0]; m[4] = d[3];
    for (int i = 1; i < 4; ++i) m[i] = (d[i - 1] * d[i] <= 0) ? 0 : (d[i - 1] + d[i]) * 0.5f;
    for (int i = 0; i < 4; ++i) {
        if (d[i] == 0) { m[i] = m[i + 1] = 0; continue; }
        float a = m[i] / d[i], b = m[i + 1] / d[i], s = a * a + b * b;
        if (s > 9) { float t = 3 / std::sqrt(s); m[i] = t * a * d[i]; m[i + 1] = t * b * d[i]; }
    }
    std::vector<float> out(256);
    for (int k = 0; k < 256; ++k) {
        float x = k / 255.0f;
        int i = std::min(3, static_cast<int>(x / 0.25f));
        float hh = 0.25f, t = (x - xs[i]) / hh;
        float h00 = 2 * t * t * t - 3 * t * t + 1, h10 = t * t * t - 2 * t * t + t, h01 = -2 * t * t * t + 3 * t * t, h11 = t * t * t - t * t;
        out[k] = h00 * y[i] + h10 * hh * m[i] + h01 * y[i + 1] + h11 * hh * m[i + 1];
    }
    return out;
}

Result<Lut3D> loadCubeLut(const std::string& path) {
    std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())));  // UTF-8, whatever Windows is set to
    if (!f) return makeError("cannot open LUT " + path);
    Lut3D lut;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string key;
        ss >> key;
        if (key == "LUT_3D_SIZE") {
            ss >> lut.size;
            // The .cube specification allows 2..256 points per axis; anything else is not a LUT.
            if (!ss || lut.size < 2 || lut.size > 256) return makeError("invalid LUT_3D_SIZE in " + path);
            lut.table.reserve(static_cast<size_t>(lut.size) * lut.size * lut.size * 3);
            continue;
        }
        if (key == "TITLE" || key == "DOMAIN_MIN" || key == "DOMAIN_MAX" || key == "LUT_1D_SIZE") continue;
        float r, g, b;
        std::istringstream vs(line);
        if (vs >> r >> g >> b) { lut.table.push_back(r); lut.table.push_back(g); lut.table.push_back(b); }
    }
    if (lut.size < 2 || lut.table.size() != static_cast<size_t>(lut.size) * lut.size * lut.size * 3)
        return makeError("invalid or unsupported .cube LUT (only 3D LUTs): " + path);
    return lut;
}

} // namespace qd::fx

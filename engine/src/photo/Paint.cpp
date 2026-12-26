#include "qd/photo/Paint.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {

inline uint8_t to8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f); }
inline float grey(const uint8_t* p) { return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]; }
inline float scattered(int x, int y) {  // chance that belongs to a pixel, 0..1
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65536;
}
inline Rect moved(const Rect& r, int dx, int dy) { return {r.x + dx, r.y + dy, r.w, r.h}; }

// Straight colour `c` at coverage `a` (0..1) over the pixel p.
inline void over(uint8_t* p, const float c[3], float a, bool lockAlpha) {
    if (a <= 0) return;
    const float below = p[3] / 255.0f;
    if (lockAlpha) {
        if (p[3])
            for (int k = 0; k < 3; ++k) p[k] = to8(p[k] + (c[k] - p[k]) * a);
        return;
    }
    const float out = a + below * (1 - a), k = a / out;
    for (int i = 0; i < 3; ++i) p[i] = to8(p[i] + (c[i] - p[i]) * k);
    p[3] = to8(out * 255);
}

// Three passes of a running mean are a Gaussian to the eye, and cost the same at any radius.
// Every channel of a row, and every column beside another, runs its own sum; they run side by side, so that memory is
// read in the order it lies in.
void meanPass(std::vector<float>& v, int w, int h, int ch, Mean mean, bool across) {
    const int r = mean.r;
    const double edge = mean.edge, all = 1 / (2.0 * r + 1 + 2 * edge);
    const auto wide = static_cast<size_t>(w) * static_cast<size_t>(ch);
    constexpr size_t kBand = 64;  // columns (of one channel) at a time, down
    const size_t lines = across ? static_cast<size_t>(h) : (wide + kBand - 1) / kBand;
    const int n = across ? w : h;
    JobSystem::instance().parallelFor(0, lines, across ? 16 : 1, [&](size_t from, size_t to) {
        std::vector<float> in;
        std::vector<double> sums;
        for (size_t l = from; l < to; ++l) {
            float* p = v.data() + (across ? l * wide : l * kBand);
            const size_t many = across ? static_cast<size_t>(ch) : std::min(kBand, wide - l * kBand), step = across ? static_cast<size_t>(ch) : wide;
            in.resize(static_cast<size_t>(n) * many);
            for (size_t i = 0; i < static_cast<size_t>(n); ++i) std::copy_n(p + i * step, many, in.data() + i * many);
            const auto at = [&](int i) { return in.data() + static_cast<size_t>(std::clamp(i, 0, n - 1)) * many; };
            sums.assign(many, 0.0);
            for (int i = -r; i <= r; ++i) {
                const float* q = at(i);
                for (size_t c = 0; c < many; ++c) sums[c] += q[c];
            }
            for (int i = 0; i < n; ++i) {
                float* o = p + static_cast<size_t>(i) * step;
                const float *next = at(i + r + 1), *last = at(i - r), *before = at(i - r - 1);
                for (size_t c = 0; c < many; ++c) {
                    o[c] = static_cast<float>((sums[c] + edge * (static_cast<double>(before[c]) + next[c])) * all);
                    sums[c] += next[c] - last[c];
                }
            }
        }
    });
}
// Small blurs by the weights themselves, as Photoshop's come out at a half, one and two pixels; between them, between those.
std::vector<float> fineKernel(float sigma) {
    if (!(sigma < kFineBlur) || !(sigma > 0)) return {};
    struct Known { float sigma; std::array<float, 10> w; };
    std::array<Known, 5> known{{{0, {1}}, {0.5f, {0.5698f, 0.2151f}}, {1, {0.3745f, 0.2346f, 0.0705f, 0.0078f}}, {2, {0.2258f, 0.1682f, 0.1172f, 0.0666f, 0.0273f, 0.0079f}}, {kFineBlur, {}}}};
    {   // the last is what the running means make of it, so that nothing jumps where they take over
        const Mean m = meanOf(kFineBlur);
        std::vector<double> one, all{1};
        for (int i = -m.r - 1; i <= m.r + 1; ++i) one.push_back((std::abs(i) > m.r ? m.edge : 1.0) / (2 * m.r + 1 + 2.0 * m.edge));
        for (int t = 0; t < 3; ++t) {
            std::vector<double> next(all.size() + one.size() - 1, 0.0);
            for (size_t a = 0; a < all.size(); ++a) for (size_t b = 0; b < one.size(); ++b) next[a + b] += all[a] * one[b];
            all = std::move(next);
        }
        for (size_t i = 0; i < known[4].w.size() && all.size() / 2 + i < all.size(); ++i) known[4].w[i] = static_cast<float>(all[all.size() / 2 + i]);
    }
    size_t n = 1;
    while (n + 1 < known.size() && known[n].sigma < sigma) ++n;
    const float t = (sigma - known[n - 1].sigma) / (known[n].sigma - known[n - 1].sigma);
    std::vector<float> k(10);
    float sum = 0;
    for (size_t i = 0; i < 10; ++i) { k[i] = known[n - 1].w[i] * (1 - t) + known[n].w[i] * t; sum += k[i] * (i ? 2.0f : 1.0f); }
    while (k.size() > 1 && k.back() < 1e-5f) k.pop_back();
    for (float& v : k) v /= sum;
    return k;
}
void fine(std::vector<float>& v, int w, int h, int ch, const std::vector<float>& k) {
    const auto wide = static_cast<size_t>(w) * static_cast<size_t>(ch);
    const auto far = static_cast<int>(k.size()) - 1;
    std::vector<float> half(v.size());
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 16, [&](size_t from, size_t to) {
        for (size_t y = from; y < to; ++y) {
            const float* p = v.data() + y * wide;
            float* o = half.data() + y * wide;
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < ch; ++c) {
                    float s = p[x * ch + c] * k[0];
                    for (int i = 1; i <= far; ++i) s += (p[std::max(0, x - i) * ch + c] + p[std::min(w - 1, x + i) * ch + c]) * k[static_cast<size_t>(i)];
                    o[x * ch + c] = s;
                }
        }
    });
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 16, [&](size_t from, size_t to) {
        for (size_t y = from; y < to; ++y) {
            float* o = v.data() + y * wide;
            const float* m = half.data() + y * wide;
            for (size_t x = 0; x < wide; ++x) o[x] = m[x] * k[0];
            for (int i = 1; i <= far; ++i) {
                const float *a = half.data() + static_cast<size_t>(std::max(0, static_cast<int>(y) - i)) * wide, *b = half.data() + static_cast<size_t>(std::min(h - 1, static_cast<int>(y) + i)) * wide, by = k[static_cast<size_t>(i)];
                for (size_t x = 0; x < wide; ++x) o[x] += (a[x] + b[x]) * by;
            }
        }
    });
}
void gaussian(std::vector<float>& v, int w, int h, int ch, float sigma) {
    if (const std::vector<float> k = fineKernel(sigma); !k.empty()) { fine(v, w, h, ch, k); return; }
    const Mean mean = meanOf(sigma);
    for (int i = 0; i < 3 && (mean.r || mean.edge > 0); ++i) {
        meanPass(v, w, h, ch, mean, true);
        meanPass(v, w, h, ch, mean, false);
    }
}

// Premultiplied floats of `r` in the raster, softened.
std::vector<float> soft(const Raster& from, const Rect& r, float radius) {
    const std::vector<uint8_t> b = from.read(r);
    std::vector<float> v(b.size());
    if (from.channels() == 1) std::ranges::copy(b, v.begin());
    else
        for (size_t i = 0; i < b.size(); i += 4) {
            const float a = b[i + 3] / 255.0f;
            v[i] = b[i] * a; v[i + 1] = b[i + 1] * a; v[i + 2] = b[i + 2] * a; v[i + 3] = b[i + 3];
        }
    gaussian(v, r.w, r.h, from.channels(), radius);
    return v;
}

// Runs make(soft pixel, original, out) over `area` (document) with the neighbourhood it needs, weighed by the selection.
template <typename Make>
void filter(Raster& on, const Rect& area, float radius, const Limits& limits, Make&& make) {
    const Rect r = moved(area, -limits.dx, -limits.dy);
    if (r.empty()) return;
    const int pad = static_cast<int>(std::ceil(radius * 3)) + 2, ch = on.channels();
    const Rect wide{r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad};
    const std::vector<float> s = soft(on, wide, radius);
    std::vector<uint8_t> sel;
    if (limits.selection) sel = limits.selection->read(area);
    on.edit(r, [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y)
            for (int x = 0; x < part.w; ++x) {
                const int rx = part.x - r.x + x, ry = part.y - r.y + y;
                const float k = sel.empty() ? 1.0f : sel[static_cast<size_t>(ry) * r.w + rx] / 255.0f;
                if (k <= 0) continue;
                uint8_t* o = p + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * ch;
                make(s.data() + (static_cast<size_t>(ry + pad) * wide.w + rx + pad) * ch, o, k);
            }
    });
}

} // namespace

// ---------------------------------------------------------------- strokes

std::vector<float> Stroke::textureOver(const Rect& r) const {
    const std::vector<uint8_t> px = tiled(*m_texture, r, 0, 0, m_brush.textureScale, 0).read(r);
    std::vector<float> out(static_cast<size_t>(r.w) * r.h);
    const float slope = m_brush.textureContrast >= 0 ? 1 + 3 * m_brush.textureContrast : 1 + m_brush.textureContrast;
    for (size_t i = 0; i < out.size(); ++i) {
        const float g = grey(px.data() + i * 4) / 255 * (px[i * 4 + 3] / 255.0f), v = std::clamp((g - 0.5f) * slope + 0.5f + m_brush.textureBright * 0.5f, 0.0f, 1.0f);
        out[i] = m_brush.textureInvert ? 1 - v : v;
    }
    return out;
}

void Stroke::painted(uint8_t* o, const float ink[3], float a, int x, int y) const {
    const bool lock = m_limits.lockAlpha;
    if (m_brush.under == Brush::Under::Clear) { if (!lock) o[3] = to8(o[3] * (1 - a)); return; }
    if (m_brush.under == Brush::Under::Behind) {  // only what is not filled yet
        if (lock) return;
        const float above = o[3] / 255.0f, all = above + a * (1 - above);
        if (all <= 0) return;
        for (int c = 0; c < 3; ++c) o[c] = to8((o[c] * above + ink[c] * a * (1 - above)) / all);
        o[3] = to8(all * 255);
        return;
    }
    if (m_brush.mode == Blend::Dissolve) { if (scattered(x, y) < a) over(o, ink, 1, lock); return; }
    if (m_brush.mode == Blend::Normal || !o[3]) { over(o, ink, a, lock); return; }
    const std::array<float, 3> hit = blended(m_brush.mode, {o[0] / 255.0f, o[1] / 255.0f, o[2] / 255.0f}, {ink[0] / 255, ink[1] / 255, ink[2] / 255});
    const float below = o[3] / 255.0f;  // over what is half clear the mode counts by half
    const float c[3] = {ink[0] + (hit[0] * 255 - ink[0]) * below, ink[1] + (hit[1] * 255 - ink[1]) * below, ink[2] + (hit[2] * 255 - ink[2]) * below};
    over(o, c, a, lock);
}

void Stroke::lay(const Rect& r) {
    const int ch = m_on->channels(), dx = m_limits.dx, dy = m_limits.dy;
    const Rect mine = moved(r, -dx, -dy);
    std::vector<uint8_t> out = m_base.read(mine), cover = m_cover.read(r);
    // What else shapes the whole stroke rather than one mark of it.
    if (m_brush.dual) {
        const std::vector<uint8_t> second = m_second.read(r);
        for (size_t i = 0; i < cover.size(); ++i) if (cover[i]) cover[i] = to8(bitten(m_brush.second.grain, cover[i] / 255.0f, second[i] / 255.0f, 1) * 255);
    }
    if (m_texture && !m_brush.textureEach) {
        const std::vector<float> grey = textureOver(r);
        for (size_t i = 0; i < cover.size(); ++i) if (cover[i]) cover[i] = to8(bitten(m_brush.grain, cover[i] / 255.0f, grey[i], m_brush.depth) * 255);
    }
    if (m_brush.wetEdges)  // paint gathers where the stroke thins out
        for (uint8_t& c : cover) { const float k = c / 255.0f; c = to8(k * (2.6f - 2.05f * k) * 255); }
    if (m_limits.selection) {
        const std::vector<uint8_t> sel = m_limits.selection->read(r);
        for (size_t i = 0; i < cover.size(); ++i) cover[i] = static_cast<uint8_t>((cover[i] * sel[i] + 127) / 255);
    }
    std::vector<uint8_t> source;
    std::vector<float> near;
    if (m_ink == Ink::Clone || m_ink == Ink::Heal)
        source = m_base.read(moved(mine, static_cast<int>(std::lround(m_from.x)), static_cast<int>(std::lround(m_from.y))));
    else if (m_ink == Ink::Pattern) {
        if (const PatternPtr p = patternOf(m_brush.pattern)) source = tiled(*p, r, 0, 0, 1, 0).read(r); else return;
    } else if (m_ink == Ink::History) {
        if (!m_was) return;
        source = m_was->read(moved(mine, m_wasX, m_wasY));
    }
    constexpr float kNear = 1.6f;
    constexpr int kPad = 7;
    const Rect wide{mine.x - kPad, mine.y - kPad, mine.w + 2 * kPad, mine.h + 2 * kPad};
    if (m_ink == Ink::Blur || m_ink == Ink::Sharpen) near = soft(m_base, wide, kNear);
    std::vector<uint8_t> inks;  // each mark's own colour, where they have one
    if (m_brush.colours && m_ink == Ink::Paint) inks = m_inks.read(r);

    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            const size_t i = static_cast<size_t>(y) * r.w + x;
            const float a = cover[i] / 255.0f * m_brush.opacity;
            if (a <= 0) continue;
            uint8_t* o = out.data() + i * ch;
            const uint8_t* own = inks.empty() || !inks[i * 4 + 3] ? m_colour.data() : inks.data() + i * 4;
            const float ink[3] = {float(own[0]), float(own[1]), float(own[2])};
            if (ch == 1) {
                const float value = grey(own), want = m_ink == Ink::Erase ? 0 : m_ink == Ink::Paint ? value : near.empty() ? o[0] : near[(static_cast<size_t>(y + kPad) * wide.w + x + kPad)];
                o[0] = to8(o[0] + (want - o[0]) * a);
                continue;
            }
            switch (m_ink) {
                case Ink::Paint: painted(o, ink, a, r.x + x, r.y + y); break;
                case Ink::Erase:
                    if (m_limits.lockAlpha) over(o, ink, a, true);
                    else o[3] = to8(o[3] * (1 - a));
                    break;
                case Ink::History: {  // as it was, clear where it was clear
                    const uint8_t* s = source.data() + i * 4;
                    const float was = s[3] / 255.0f, now = o[3] / 255.0f, all = now + (was - now) * a;
                    if (m_limits.lockAlpha || all <= 0) { const float c[3] = {float(s[0]), float(s[1]), float(s[2])}; if (s[3]) over(o, c, a, true); break; }
                    for (int c = 0; c < 3; ++c) o[c] = to8((o[c] * now * (1 - a) + s[c] * was * a) / all);
                    o[3] = to8(all * 255);
                    break;
                }
                case Ink::Spot: { constexpr float dark[3] = {20, 20, 20}; over(o, dark, a * 0.45f, true); break; }  // only to be seen; finish() mends it
                case Ink::Backdrop: if (!m_limits.lockAlpha) o[3] = to8(o[3] * (1 - a)); break;
                case Ink::Replace: {
                    if (!o[3]) break;
                    const std::array<float, 3> hit = blended(m_brush.mode == Blend::Normal ? Blend::Color : m_brush.mode, {o[0] / 255.0f, o[1] / 255.0f, o[2] / 255.0f}, {ink[0] / 255, ink[1] / 255, ink[2] / 255});
                    const float c[3] = {hit[0] * 255, hit[1] * 255, hit[2] * 255};
                    over(o, c, a, true);
                    break;
                }
                case Ink::Pattern:
                case Ink::Heal:
                case Ink::Clone: {
                    const uint8_t* s = source.data() + i * 4;
                    const float c[3] = {float(s[0]), float(s[1]), float(s[2])};
                    over(o, c, a * s[3] / 255.0f, m_limits.lockAlpha);
                    break;
                }
                case Ink::Dodge:
                case Ink::Burn:
                    for (int c = 0; c < 3; ++c) {
                        const float v = o[c] / 255.0f, w = m_ink == Ink::Dodge ? 1 - (1 - v) * (1 - v * 0.6f) : v * (1 - (1 - v) * 0.6f);
                        o[c] = to8((v + (w - v) * a) * 255);
                    }
                    break;
                case Ink::Saturate:
                case Ink::Desaturate: {
                    const float g = grey(o), k = m_ink == Ink::Saturate ? 1 + a * 0.7f : 1 - a;
                    for (int c = 0; c < 3; ++c) o[c] = to8(g + (o[c] - g) * k);
                    break;
                }
                default: {
                    const float* s = near.data() + (static_cast<size_t>(y + kPad) * wide.w + x + kPad) * 4;
                    if (s[3] < 0.5f) break;
                    for (int c = 0; c < 3; ++c) {
                        const float blurred = s[c] * 255 / s[3], want = m_ink == Ink::Blur ? blurred : o[c] + (o[c] - blurred) * 1.4f;
                        o[c] = to8(o[c] + (want - o[c]) * a);
                    }
                    if (m_ink == Ink::Blur && !m_limits.lockAlpha) o[3] = to8(o[3] + (s[3] - o[3]) * a);
                }
            }
        }
    m_on->write(mine, out.data());
}

// ---------------------------------------------------------------- fills

void paintThrough(Raster& on, const Raster& cover, Colour colour, const Limits& limits, bool erase) {
    const float ink[3] = {float(colour[0]), float(colour[1]), float(colour[2])};
    cover.eachTile([&](int tx, int ty, std::span<const uint8_t> grey8) {
        const Rect tile{tx * Raster::kTile, ty * Raster::kTile, Raster::kTile, Raster::kTile};
        std::vector<uint8_t> c(grey8.begin(), grey8.end());
        if (limits.selection) {
            const std::vector<uint8_t> sel = limits.selection->read(tile);
            for (size_t i = 0; i < c.size(); ++i) c[i] = static_cast<uint8_t>((c[i] * sel[i] + 127) / 255);
        }
        if (std::ranges::all_of(c, [](uint8_t v) { return v == 0; })) return;
        const Rect mine = moved(tile, -limits.dx, -limits.dy);
        on.edit(mine, [&](const Rect& part, uint8_t* p, int stride) {
            for (int y = 0; y < part.h; ++y)
                for (int x = 0; x < part.w; ++x) {
                    const float a = c[static_cast<size_t>(part.y - mine.y + y) * Raster::kTile + (part.x - mine.x + x)] / 255.0f;
                    if (a <= 0) continue;
                    uint8_t* o = p + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * on.channels();
                    if (on.channels() == 1) o[0] = to8(o[0] + ((erase ? 0 : grey(colour.data())) - o[0]) * a * (erase ? 1 : colour[3] / 255.0f));
                    else if (erase && !limits.lockAlpha) o[3] = to8(o[3] * (1 - a));
                    else over(o, ink, a * colour[3] / 255.0f, limits.lockAlpha);
                }
        });
    });
}

void gradient(Raster& on, const Rect& area, GradientKind kind, Point from, Point to, Colour a, Colour b, const Limits& limits) {
    const float dx = to.x - from.x, dy = to.y - from.y, len2 = std::max(1e-3f, dx * dx + dy * dy), len = std::sqrt(len2);
    std::vector<uint8_t> sel;
    if (limits.selection) sel = limits.selection->read(area);
    const Rect mine = moved(area, -limits.dx, -limits.dy);
    on.edit(mine, [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y)
            for (int x = 0; x < part.w; ++x) {
                const int ax = part.x - mine.x + x, ay = part.y - mine.y + y;
                const float px = static_cast<float>(area.x + ax) + 0.5f - from.x, py = static_cast<float>(area.y + ay) + 0.5f - from.y;
                const float k = std::clamp(kind == GradientKind::Linear ? (px * dx + py * dy) / len2 : std::hypot(px, py) / len, 0.0f, 1.0f);
                float c[4];
                for (size_t i = 0; i < 4; ++i) c[i] = a[i] + (float(b[i]) - a[i]) * k;
                const float s = (sel.empty() ? 1.0f : sel[static_cast<size_t>(ay) * area.w + ax] / 255.0f) * c[3] / 255.0f;
                uint8_t* o = p + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * on.channels();
                if (on.channels() == 1) o[0] = to8(o[0] + (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2] - o[0]) * s);
                else over(o, c, s, limits.lockAlpha);
            }
    });
}

Raster similar(const std::vector<uint8_t>& rgba, const Rect& area, Point at, int tolerance, bool contiguous) {
    Raster out(1);
    if (area.empty()) return out;
    const int w = area.w, h = area.h;
    const int sx = std::clamp(static_cast<int>(std::floor(at.x)) - area.x, 0, w - 1), sy = std::clamp(static_cast<int>(std::floor(at.y)) - area.y, 0, h - 1);
    const uint8_t* q = rgba.data() + (static_cast<size_t>(sy) * w + sx) * 4;
    const auto like = [&](size_t i) {
        const uint8_t* p = rgba.data() + i * 4;
        if (!p[3] || !q[3]) return p[3] == q[3];  // clear pixels are alike whatever colour they hold
        for (int c = 0; c < 4; ++c)
            if (std::abs(p[c] - q[c]) > tolerance) return false;
        return true;
    };
    std::vector<uint8_t> hit(static_cast<size_t>(w) * h);
    if (!contiguous) {
        for (size_t i = 0; i < hit.size(); ++i) hit[i] = like(i) ? 255 : 0;
    } else {
        std::vector<std::pair<int, int>> todo{{sx, sy}};  // whole runs at a time
        while (!todo.empty()) {
            const auto [x, y] = todo.back();
            todo.pop_back();
            const size_t row = static_cast<size_t>(y) * w;
            if (hit[row + x] || !like(row + x)) continue;
            int l = x, r = x;
            while (l > 0 && !hit[row + l - 1] && like(row + l - 1)) --l;
            while (r + 1 < w && !hit[row + r + 1] && like(row + r + 1)) ++r;
            std::fill(hit.begin() + static_cast<std::ptrdiff_t>(row + l), hit.begin() + static_cast<std::ptrdiff_t>(row + r + 1), uint8_t{255});
            for (const int ny : {y - 1, y + 1}) {
                if (ny < 0 || ny >= h) continue;
                const size_t next = static_cast<size_t>(ny) * w;
                for (int i = l; i <= r; ++i)
                    if (!hit[next + i] && like(next + i) && (i == l || hit[next + i - 1] || !like(next + i - 1))) todo.emplace_back(i, ny);
            }
        }
    }
    out.write(area, hit.data());
    out.prune();
    return out;
}

// ---------------------------------------------------------------- neighbourhood filters

void blur(Raster& on, const Rect& area, float radius, const Limits& limits) {
    filter(on, area, radius, limits, [&](const float* s, uint8_t* o, float k) {
        if (on.channels() == 1) { o[0] = to8(o[0] + (s[0] - o[0]) * k); return; }
        const float a = limits.lockAlpha ? o[3] : o[3] + (s[3] - o[3]) * k;
        if (s[3] > 0.01f) {
            // Mixed premultiplied, so a colour never bleeds out of clear pixels.
            for (int c = 0; c < 3; ++c) {
                const float mixed = o[c] * (o[3] / 255.0f) * (1 - k) + s[c] * k, cover = o[3] * (1 - k) + s[3] * k;
                o[c] = to8(cover > 0 ? mixed * 255 / cover : 0);
            }
        }
        o[3] = to8(a);
    });
}

Mean meanOf(float sigma) {
    // A third of the variance each: the widest whole mean below that, and as much of the next pixel as is missing.
    const double each = static_cast<double>(sigma) * sigma / 3;
    if (!(each > 0)) return {0, 0};
    const int r = static_cast<int>(std::floor((std::sqrt(12 * each + 1) - 1) / 2));
    const double n = 2.0 * r + 1, next = r + 1.0;
    return {r, static_cast<float>(std::clamp(n * (r * next / 3 - each) / (2 * (each - next * next)), 0.0, 1.0))};
}
std::vector<uint8_t> blurred(std::span<const uint8_t> rgba, int w, int h, float radius) {
    std::vector<float> v(rgba.size());
    for (size_t i = 0; i < rgba.size(); i += 4) {
        const float a = rgba[i + 3] / 255.0f;
        v[i] = rgba[i] * a; v[i + 1] = rgba[i + 1] * a; v[i + 2] = rgba[i + 2] * a; v[i + 3] = rgba[i + 3];
    }
    gaussian(v, w, h, 4, radius);
    std::vector<uint8_t> out(rgba.begin(), rgba.end());
    for (size_t i = 0; i < out.size(); i += 4) {
        const float* s = v.data() + i;
        if (s[3] > 0.01f) for (size_t c = 0; c < 3; ++c) out[i + c] = to8(s[c] * 255 / s[3]);
        out[i + 3] = to8(s[3]);
    }
    return out;
}

void sharpen(Raster& on, const Rect& area, float radius, float amount, const Limits& limits) {
    filter(on, area, radius, limits, [&](const float* s, uint8_t* o, float k) {
        if (on.channels() == 1) { o[0] = to8(o[0] + (o[0] - s[0]) * amount * k); return; }
        if (s[3] < 0.5f) return;
        for (int c = 0; c < 3; ++c) o[c] = to8(o[c] + (o[c] - s[c] * 255 / s[3]) * amount * k);
    });
}

Raster softened(const Raster& grey8, const Rect& within, float radius) {
    Raster out(1, grey8.outside());
    const int pad = static_cast<int>(std::ceil(radius * 3)) + 2;
    Rect r = grey8.inked();
    if (r.empty()) return grey8;
    r = {r.x - pad, r.y - pad, r.w + 2 * pad, r.h + 2 * pad};
    const Rect big = r;
    const Rect wide{big.x - pad, big.y - pad, big.w + 2 * pad, big.h + 2 * pad};
    const std::vector<float> s = soft(grey8, wide, radius);
    const Rect keep = intersect(big, within);
    if (keep.empty()) return out;
    std::vector<uint8_t> b(static_cast<size_t>(keep.w) * keep.h);
    for (int y = 0; y < keep.h; ++y)
        for (int x = 0; x < keep.w; ++x)
            b[static_cast<size_t>(y) * keep.w + x] = to8(s[static_cast<size_t>(keep.y - wide.y + y) * wide.w + (keep.x - wide.x + x)]);
    out.write(keep, b.data());
    out.prune();
    return out;
}

Raster feathered(const Raster& grey, float by) {
    const Rect inked = grey.inked();
    if (by <= 0 || inked.empty()) return grey;
    const int reach = static_cast<int>(std::ceil(by)), pad = 3 * reach, w = inked.w + 2 * pad, h = inked.h + 2 * pad;
    // A mean over whole pixels is a little wider than it says, so its half is found for which three of them spread by `by`.
    double low = 0.5, high = reach;
    const auto spread = [&](double half) {
        double all = 0, sum = 0;
        for (int c = -reach - 1; c <= reach + 1; ++c) { const double o = std::max(0.0, std::min(c + 0.5, half) - std::max(c - 0.5, -half)); all += o; sum += o * c * c; }
        return 3 * sum / all;
    };
    const double want = static_cast<double>(by) * by;
    if (spread(low) < want) for (int i = 0; i < 40; ++i) { const double mid = (low + high) / 2; (spread(mid) < want ? low : high) = mid; }
    else high = low;
    const double half = high;
    const float outside = grey.outside();
    std::vector<float> px(static_cast<size_t>(w) * h), other(px.size());
    JobSystem::instance().parallelFor(0, static_cast<size_t>(inked.h), 16, [&](size_t from, size_t to) {
        std::vector<uint8_t> row(static_cast<size_t>(inked.w));
        for (size_t y = from; y < to; ++y) {
            grey.readRow(inked.x, inked.y + static_cast<int>(y), inked.w, row.data());
            float* o = px.data() + (y + static_cast<size_t>(pad)) * w + pad;
            for (size_t x = 0; x < row.size(); ++x) o[x] = row[x] - outside;
        }
    });
    // Three means along the rows, then the same along the columns by turning the picture over.
    const auto along = [&](const std::vector<float>& in, std::vector<float>& turned, int width, int height) {
        JobSystem::instance().parallelFor(0, static_cast<size_t>(height), 16, [&](size_t from, size_t to) {
            std::vector<double> sum(static_cast<size_t>(width) + 1), line(static_cast<size_t>(width));
            for (size_t y = from; y < to; ++y) {
                const float* r = in.data() + y * static_cast<size_t>(width);
                std::copy_n(r, width, line.begin());
                for (int pass = 0; pass < 3; ++pass) {
                    for (size_t x = 0; x < line.size(); ++x) sum[x + 1] = sum[x] + line[x];
                    const auto upTo = [&](double at) {
                        at = std::clamp(at, 0.0, static_cast<double>(width));
                        const auto c = std::min(static_cast<size_t>(at), line.size() - 1);
                        return sum[c] + (at - static_cast<double>(c)) * (sum[c + 1] - sum[c]);
                    };
                    std::vector<double> next(line.size());
                    for (size_t x = 0; x < line.size(); ++x) { const double c = static_cast<double>(x) + 0.5; next[x] = (upTo(c + half) - upTo(c - half)) / (2 * half); }
                    line.swap(next);
                }
                for (size_t x = 0; x < line.size(); ++x) turned[x * static_cast<size_t>(height) + y] = static_cast<float>(line[x]);
            }
        });
    };
    along(px, other, w, h);
    along(other, px, h, w);
    Raster out(1, grey.outside());
    std::vector<uint8_t> bytes(static_cast<size_t>(w) * 64);
    for (int y = 0; y < h; y += 64) {
        const int n = std::min(64, h - y);
        for (size_t i = 0, all = static_cast<size_t>(w) * n; i < all; ++i) bytes[i] = static_cast<uint8_t>(std::clamp(px[static_cast<size_t>(y) * w + i] + outside, 0.0f, 255.0f) + 0.5f);
        out.write({inked.x - pad, inked.y - pad + y, w, n}, bytes.data());
    }
    out.prune();
    return out;
}

} // namespace qd::photo

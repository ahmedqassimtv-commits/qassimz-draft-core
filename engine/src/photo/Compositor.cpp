#include "qd/photo/Compositor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {

struct Rgb {
    float r, g, b;
};
struct Pixel {
    float r = 0, g = 0, b = 0, a = 0;  // straight colour
};

constexpr std::array<std::string_view, static_cast<size_t>(Blend::Count)> kKeys = {
    "norm", "diss", "dark", "mul ", "idiv", "lbrn", "dkCl", "lite", "scrn", "div ", "lddg", "lgCl", "over", "sLit",
    "hLit", "vLit", "lLit", "pLit", "hMix", "diff", "smud", "fsub", "fdiv", "hue ", "sat ", "colr", "lum ", "pass"};

// ---- one channel at a time: b = what is below, s = this layer

inline float burn(float b, float s) { return b >= 1.0f ? 1.0f : s <= 0.0f ? 0.0f : 1.0f - std::min(1.0f, (1.0f - b) / s); }
inline float dodge(float b, float s) { return b <= 0.0f ? 0.0f : s >= 1.0f ? 1.0f : std::min(1.0f, b / (1.0f - s)); }
inline float hardLight(float b, float s) { return s <= 0.5f ? 2.0f * b * s : 1.0f - 2.0f * (1.0f - b) * (1.0f - s); }

inline float channel(Blend m, float b, float s) {
    switch (m) {
        case Blend::Darken: return std::min(b, s);
        case Blend::Multiply: return b * s;
        case Blend::ColorBurn: return burn(b, s);
        case Blend::LinearBurn: return std::max(0.0f, b + s - 1.0f);
        case Blend::Lighten: return std::max(b, s);
        case Blend::Screen: return b + s - b * s;
        case Blend::ColorDodge: return dodge(b, s);
        case Blend::LinearDodge: return std::min(1.0f, b + s);
        case Blend::Overlay: return hardLight(s, b);
        case Blend::SoftLight:
            return s <= 0.5f ? b - (1.0f - 2.0f * s) * b * (1.0f - b) : b + (2.0f * s - 1.0f) * (std::sqrt(b) - b);
        case Blend::HardLight: return hardLight(b, s);
        case Blend::VividLight: return s <= 0.0f ? 0.0f : s >= 1.0f ? 1.0f  // at its ends the layer wins, unlike burn and dodge
                               : s <= 0.5f ? burn(b, 2.0f * s) : dodge(b, 2.0f * s - 1.0f);
        case Blend::LinearLight: return std::clamp(b + 2.0f * s - 1.0f, 0.0f, 1.0f);
        case Blend::PinLight: return s <= 0.5f ? std::min(b, 2.0f * s) : std::max(b, 2.0f * s - 1.0f);
        case Blend::HardMix: return b + s > 1.0f || (b + s == 1.0f && b >= s) ? 1.0f : 0.0f;  // a tie goes to what is below
        case Blend::Difference: return std::fabs(b - s);
        case Blend::Exclusion: return b + s - 2.0f * b * s;
        case Blend::Subtract: return std::max(0.0f, b - s);
        case Blend::Divide: return s <= 0.0f ? (b <= 0.0f ? 0.0f : 1.0f) : std::min(1.0f, b / s);
        default: return s;
    }
}

// ---- the whole colour at once

inline float lum(Rgb c) { return 0.3f * c.r + 0.59f * c.g + 0.11f * c.b; }
inline float sat(Rgb c) { return std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b}); }
inline Rgb withLum(Rgb c, float l) {
    const float d = l - lum(c);
    c = {c.r + d, c.g + d, c.b + d};
    const float y = lum(c), lo = std::min({c.r, c.g, c.b}), hi = std::max({c.r, c.g, c.b});
    const auto pull = [&](float k) {
        c = {y + (c.r - y) * k, y + (c.g - y) * k, y + (c.b - y) * k};
    };
    if (lo < 0.0f) pull(y / (y - lo));
    if (hi > 1.0f) pull((1.0f - y) / (hi - y));
    return c;
}
inline Rgb withSat(Rgb c, float s) {
    const float lo = std::min({c.r, c.g, c.b}), range = sat(c);
    if (range <= 0.0f) return {0, 0, 0};
    const float k = s / range;
    return {(c.r - lo) * k, (c.g - lo) * k, (c.b - lo) * k};
}

inline Rgb mix(Blend m, Rgb b, Rgb s) {
    switch (m) {
        case Blend::Normal:
        case Blend::Dissolve:
        case Blend::PassThrough: return s;
        case Blend::DarkerColor: return lum(s) < lum(b) ? s : b;
        case Blend::LighterColor: return lum(s) > lum(b) ? s : b;
        case Blend::Hue: return withLum(withSat(s, sat(b)), lum(b));
        case Blend::Saturation: return withLum(withSat(b, sat(s)), lum(b));
        case Blend::Color: return withLum(s, lum(b));
        case Blend::Luminosity: return withLum(b, lum(s));
        default: return {channel(m, b.r, s.r), channel(m, b.g, s.g), channel(m, b.b, s.b)};
    }
}

// "Fill" is not opacity for eight modes: it weakens the colour towards the one that changes nothing, before blending.
enum class FillRule : uint8_t { Alpha, ToWhite, ToBlack, ToGrey };
constexpr FillRule fillRule(Blend m) {
    switch (m) {
        case Blend::ColorBurn:
        case Blend::LinearBurn: return FillRule::ToWhite;
        case Blend::ColorDodge:
        case Blend::LinearDodge:
        case Blend::Difference: return FillRule::ToBlack;
        case Blend::VividLight:
        case Blend::LinearLight:
        case Blend::HardMix: return FillRule::ToGrey;
        default: return FillRule::Alpha;
    }
}
inline Rgb weaken(FillRule rule, Rgb s, float fill) {
    const float rest = rule == FillRule::ToWhite ? 1.0f - fill : rule == FillRule::ToGrey ? 0.5f * (1.0f - fill) : 0.0f;
    return {s.r * fill + rest, s.g * fill + rest, s.b * fill + rest};
}

// Layer `s` with coverage `alpha` over `d`.
inline void over(Blend m, Pixel& d, Rgb s, float alpha) {
    if (alpha <= 0.0f) return;
    const float out = alpha + d.a - alpha * d.a;
    if (d.a > 0.0f && m != Blend::Normal) {
        const Rgb hit = mix(m, {d.r, d.g, d.b}, s);
        s = {s.r + (hit.r - s.r) * d.a, s.g + (hit.g - s.g) * d.a, s.b + (hit.b - s.b) * d.a};
    }
    const float k = alpha / out;
    d = {d.r + (s.r - d.r) * k, d.g + (s.g - d.g) * k, d.b + (s.b - d.b) * k, out};
}

// Dissolve keeps or drops whole pixels; the pattern hangs on the document position, so it does not crawl.
inline float dither(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65536.0f;
}

// How much of each pixel of a row a mask shows.
class Shown {
public:
    Shown(const Mask& m, int x0, int y, int width, int level) {
        if (!m.enabled) return;
        const float add = 1.0f - m.density, mul = m.density / 255.0f;
        m_row.assign(static_cast<size_t>(width), add + mul * m.outside);
        if (m.raster) {
            std::vector<uint8_t> grey(static_cast<size_t>(width));
            m.raster->readRow(x0 - m.at.x, y - m.at.y, width, grey.data(), level);
            for (size_t i = 0; i < grey.size(); ++i) m_row[i] = add + mul * grey[i];
        } else if (m.data && y >= m.at.y && y < m.at.y + m.at.h) {
            const uint8_t* row = m.data + static_cast<size_t>(y - m.at.y) * m.at.w;
            for (int x = std::max(x0, m.at.x), end = std::min(x0 + width, m.at.x + m.at.w); x < end; ++x)
                m_row[static_cast<size_t>(x - x0)] = add + mul * row[x - m.at.x];
        }
    }
    float operator[](int i) const { return m_row.empty() ? 1.0f : m_row[static_cast<size_t>(i)]; }

private:
    std::vector<float> m_row;
};

// One row of the area. Everything below works a row at a time, so rows are independent and can run anywhere.
class Row {
public:
    Row(int x0, int y, int width, int level) : m_x0(x0), m_y(y), m_width(width), m_level(level) {}

    // Where a layer that knocks out shows through to: what its group began on, or what lies under everything.
    struct Ground {
        bool wanted = false;                        // some layer does knock out: only then is any of it kept
        bool root = false;                          // not in a group that is put together by itself
        const std::vector<Pixel>* group = nullptr;  // null: nothing, transparent
        const std::vector<Pixel>* deep = nullptr;
    } ground;

    void stack(std::span<const Node> nodes, std::vector<Pixel>& dst) const {
        if (ground.wanted && ground.root && !ground.deep && !ground.group && !nodes.empty() && nodes[0].background) {
            stackOn(nodes.first(1), dst);
            const std::vector<Pixel> deep(dst);
            Row on(*this);
            on.ground.deep = &deep;
            return on.stackOn(nodes.subspan(1), dst);
        }
        stackOn(nodes, dst);
    }

    void stackOn(std::span<const Node> nodes, std::vector<Pixel>& dst) const {
        for (size_t i = 0; i < nodes.size();) {
            size_t end = i + 1;
            while (end < nodes.size() && nodes[end].clipped) ++end;
            const Node& base = nodes[i];
            const auto clips = nodes.subspan(i + 1, end - i - 1);
            i = end;
            if (!base.visible) continue;
            place(base, clips, dst);
        }
    }

    // One layer with what is clipped to it, where its blending ranges let it be seen and in the channels it changes.
    void place(const Node& base, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        if (!base.blending) return compose(base, clips, dst);
        const std::vector<Pixel> before(dst);
        compose(base, clips, dst);
        std::vector<Pixel> own;
        if (base.adjust) own = before; else content(base, own);
        const auto seen = [](const Blending::Range& r, float v) {
            v *= 255;
            const float up = v >= r[1] ? 1.0f : v < r[0] ? 0.0f : (v - r[0] + 0.5f) / static_cast<float>(r[1] - r[0] + 1);
            const float down = v <= r[2] ? 1.0f : v > r[3] ? 0.0f : (r[3] - v + 0.5f) / static_cast<float>(r[3] - r[2] + 1);
            return std::min(up, down);
        };
        const auto all = [&](const std::array<Blending::Range, 4>& r, const Pixel& p) { return seen(r[0], lum({p.r, p.g, p.b})) * seen(r[1], p.r) * seen(r[2], p.g) * seen(r[3], p.b); };
        for (size_t i = 0; i < dst.size(); ++i) {
            Pixel d = before[i];
            fade(d, dst[i], (own[i].a > 0 ? all(base.blending->self, own[i]) : 1.0f) * (before[i].a > 0 ? all(base.blending->under, before[i]) : 1.0f));
            if (!base.blending->channels[0]) d.r = before[i].r;
            if (!base.blending->channels[1]) d.g = before[i].g;
            if (!base.blending->channels[2]) d.b = before[i].b;
            dst[i] = d;
        }
    }

    void compose(const Node& base, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        {
            if (ground.wanted && base.knockout != Node::Knockout::None && !base.adjust) knock(base, clips, dst);
            else if (!base.clipsBlendTogether && !base.adjust && base.paints.empty() && std::ranges::any_of(clips, &Node::visible)) clipAlone(base, clips, dst);
            else layer(base, clips, dst);
        }
    }

private:
    Shown shown(const Mask& m) const { return {m, m_x0, m_y, m_width, m_level}; }

    void layer(const Node& n, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        if (n.adjust) return adjustBelow(n, clips, dst);
        const bool anyClip = n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible);
        if (!n.paints.empty()) return withPaints(n, clips, dst);
        if (n.group && n.blend == Blend::PassThrough && !anyClip) return passThrough(n, dst);
        std::vector<Pixel> own;
        content(n, own);
        if (anyClip) clipOnto(own, clips);
        const Blend m = n.blend == Blend::PassThrough ? Blend::Normal : n.blend;
        const FillRule rule = n.group ? FillRule::Alpha : fillRule(m);
        const Shown mask = shown(n.mask), outline = shown(n.vectorMask);
        for (int i = 0; i < m_width; ++i) put(n, m, rule, dst[static_cast<size_t>(i)], own[static_cast<size_t>(i)], n.opacity * mask[i] * outline[i], i);
    }

    // One pixel of a layer over what is below, as much as `shown` says. In the modes where fill weakens the colour, the
    // colour goes on whole and the change it makes is what fill had already scaled down, so nothing is scaled twice.
    void put(const Node& n, Blend m, FillRule rule, Pixel& d, const Pixel& s, float shown, int i) const {
        if (s.a <= 0.0f) return;
        float a = s.a * n.fill * shown;
        const float part = rule == FillRule::Alpha ? 1.0f : n.shapes ? n.fill : n.fill * s.a;
        if (part >= 1.0f || m == Blend::HardMix) {
            Rgb c{s.r, s.g, s.b};
            if (part < 1.0f) { c = weaken(rule, c, part); a = s.a * shown; }
            if (m == Blend::Dissolve) a = a > dither(m_x0 + i, m_y) ? 1.0f : 0.0f;
            return over(m, d, c, a);
        }
        if (part <= 0.0f || a <= 0.0f) return;
        Rgb c{s.r, s.g, s.b};
        if (d.a > 0.0f) {
            const Rgb hit = mix(m, {d.r, d.g, d.b}, weaken(rule, c, part));
            const auto to = [&](float from, float below, float mixed) { return from + (below + (mixed - below) / part - from) * d.a; };
            c = {to(c.r, d.r, hit.r), to(c.g, d.g, hit.g), to(c.b, d.b, hit.b)};
        }
        over(Blend::Normal, d, c, a);
        d.r = std::clamp(d.r, 0.0f, 1.0f);
        d.g = std::clamp(d.g, 0.0f, 1.0f);
        d.b = std::clamp(d.b, 0.0f, 1.0f);
    }

    // A layer that knocks out: in its shape stands what is under its group or under everything, and on that the layer.
    void knock(const Node& n, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        const std::vector<Pixel>* to = n.knockout == Node::Knockout::Deep || (ground.root && !ground.group) ? ground.deep : nullptr;
        if (!to) to = ground.group;
        std::vector<Pixel> on = to ? *to : std::vector<Pixel>(static_cast<size_t>(m_width));
        std::vector<Pixel> own;
        content(n, own);
        const Shown mask = shown(n.mask), outline = shown(n.vectorMask);
        Node whole(n);
        whole.knockout = Node::Knockout::None;
        whole.mask.enabled = whole.vectorMask.enabled = false;
        if (n.group && n.blend == Blend::PassThrough) layer(whole, clips, on);
        else {
            // As if it were solid: its shape decides afterwards how much of all this shows.
            std::vector<Pixel> solid(own);
            for (Pixel& p : solid) p.a = p.a > 0.0f ? 1.0f : 0.0f;
            if (n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible)) clipOnto(solid, clips);
            const Blend m = n.blend == Blend::PassThrough ? Blend::Normal : n.blend;
            const FillRule rule = n.group ? FillRule::Alpha : fillRule(m);
            for (const Paint& p : n.paints) if (p.place == Paint::Place::Under) lay(p, dst, n.opacity);
            for (int i = 0; i < m_width; ++i) put(n, m, rule, on[static_cast<size_t>(i)], solid[static_cast<size_t>(i)], n.opacity, i);
            for (const Paint& p : n.paints) if (p.place == Paint::Place::Inside) lay(p, on, n.opacity);
            if (!n.clipsBlendTogether) for (const Node& c : clips) if (c.visible) place(c, {}, on);
        }
        for (int i = 0; i < m_width; ++i) fade(dst[static_cast<size_t>(i)], on[static_cast<size_t>(i)], own[static_cast<size_t>(i)].a * mask[i] * outline[i]);
    }

    // Clipped layers that do not blend as one group each blend with everything below: the base goes down as if it were
    // solid, they follow, and the base's own coverage then decides how much of all that shows.
    void clipAlone(const Node& base, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        std::vector<Pixel> own;
        content(base, own);
        const Blend m = base.blend == Blend::PassThrough ? Blend::Normal : base.blend;
        const FillRule rule = base.group ? FillRule::Alpha : fillRule(m);
        const Shown mask = shown(base.mask), outline = shown(base.vectorMask);
        std::vector<Pixel> after(dst);
        for (int i = 0; i < m_width; ++i) {
            Pixel s = own[static_cast<size_t>(i)];
            if (base.shapes && s.a > 0.0f) s.a = 1;
            put(base, m, rule, after[static_cast<size_t>(i)], s, 1, i);
        }
        for (const Node& c : clips)
            if (c.visible) place(c, {}, after);
        for (int i = 0; i < m_width; ++i)
            fade(dst[static_cast<size_t>(i)], after[static_cast<size_t>(i)], (base.shapes ? own[static_cast<size_t>(i)].a : 1.0f) * base.opacity * mask[i] * outline[i]);
    }

    // Lays an effect over a row, as much as its cover and `strength` say.
    void lay(const Paint& p, std::vector<Pixel>& on, float strength) const {
        std::vector<uint8_t> grey;
        if (p.cover) {
            grey.resize(static_cast<size_t>(m_width));
            if (!p.cover->readRow(m_x0 - p.at.x, m_y - p.at.y, m_width, grey.data(), m_level) && p.cover->outside() == 0) return;
        }
        std::vector<uint8_t> colours;
        if (p.picture) {
            colours.resize(static_cast<size_t>(m_width) * 4);
            if (!p.picture->readRow(m_x0 - p.at.x, m_y - p.at.y, m_width, colours.data(), m_level)) return;
        }
        for (int i = 0; i < m_width; ++i) {
            float a = p.opacity * strength;
            const bool glows = p.steps && p.style == 5;  // through its colours by how much of it there is
            if (p.cover && !glows) a *= grey[static_cast<size_t>(i)] / 255.0f;
            if (a <= 0.0f || (glows && !grey.empty() && !grey[static_cast<size_t>(i)])) continue;
            Rgb c{p.colour[0], p.colour[1], p.colour[2]};
            if (p.picture) {
                const uint8_t* q = colours.data() + static_cast<size_t>(i) * 4;
                c = {q[0] / 255.0f, q[1] / 255.0f, q[2] / 255.0f};
                a *= q[3] / 255.0f;
            }
            if (p.steps) {
                const float dx = static_cast<float>(m_x0 + i) + 0.5f - p.cx, dy = static_cast<float>(m_y) + 0.5f - p.cy;
                const float u = dx * p.ux + dy * p.uy, v = dx * -p.uy + dy * p.ux;
                float t = 0;
                switch (p.style) {
                    case 1: t = std::sqrt(u * u + v * v); break;                                            // radial
                    case 2: t = std::atan2(v, u) / 6.2831853f; t = t < 0 ? 1.0f + t : t; break;                      // angle
                    case 3: t = std::fabs(u); break;                                                        // reflected
                    case 4: t = std::max(std::fabs(u), std::fabs(v)); break;                                // diamond
                    case 5: t = grey.empty() ? 0.0f : 1.0f - grey[static_cast<size_t>(i)] / 255.0f; break;
                    default: t = u; break;
                }
                const auto& s = p.steps[static_cast<size_t>(std::clamp(t, 0.0f, 1.0f) * 1024.0f + 0.5f)];
                c = {s[0], s[1], s[2]};
                a *= s[3];
            }
            if (p.blend == Blend::Dissolve) a = a > dither(m_x0 + i, m_y) ? 1.0f : 0.0f;
            over(p.blend, on[static_cast<size_t>(i)], c, a);
        }
    }

    // A layer with effects. Shadows and outside strokes go down first. In the shape the layer is laid as if it were solid
    // over what was there before them, the inner effects on it; the shape then decides how much of which shows, so an
    // edge never lets the layer's own colour through an overlay, nor its shadow through a layer with no fill.
    void withPaints(const Node& n, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        std::vector<Pixel> own;
        content(n, own);
        const bool together = n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible);
        if (together) clipOnto(own, clips);
        const Blend m = n.blend == Blend::PassThrough ? Blend::Normal : n.blend;
        const FillRule rule = n.group ? FillRule::Alpha : fillRule(m);
        const Shown mask = shown(n.mask), outline = shown(n.vectorMask);
        std::vector<Pixel> before(dst), within(dst);
        for (const Paint& p : n.paints)
            if (p.place == Paint::Place::Under) {
                if (p.hides) {  // an outside stroke: a shadow does not show through it either
                    std::vector<Pixel> ring(within);
                    Paint all = p;
                    all.cover = nullptr;
                    lay(all, ring, n.opacity);
                    std::vector<uint8_t> grey(static_cast<size_t>(m_width));
                    if (!p.cover || !p.cover->readRow(m_x0 - p.at.x, m_y - p.at.y, m_width, grey.data(), m_level)) continue;
                    for (size_t i = 0; i < grey.size(); ++i) if (grey[i]) fade(dst[i], ring[i], grey[i] / 255.0f);
                    continue;
                }
                lay(p, dst, n.opacity);
                if (p.seenThrough) lay(p, within, 1);
            }
        if (n.paintsAsGroup) {
            std::vector<Pixel> solid(own);
            for (Pixel& p : solid) p.a = p.a > 0.0f ? 1.0f : 0.0f;
            for (const Paint& p : n.paints)
                if (p.place == Paint::Place::Inside) lay(p, solid, 1);
            for (size_t i = 0; i < own.size(); ++i)
                if (own[i].a > 0.0f) own[i] = {solid[i].r, solid[i].g, solid[i].b, own[i].a};
        }
        for (int i = 0; i < m_width; ++i) {
            Pixel s = own[static_cast<size_t>(i)];
            if (n.shapes && s.a > 0.0f) s.a = 1;
            put(n, m, rule, within[static_cast<size_t>(i)], s, 1, i);
        }
        if (!n.clipsBlendTogether)  // each on what is there by now, not on the base alone
            for (const Node& c : clips)
                if (c.visible) place(c, {}, within);
        if (!n.paintsAsGroup)
            for (const Paint& p : n.paints)
                if (p.place == Paint::Place::Inside) lay(p, within, 1);
        for (int i = 0; i < m_width; ++i) {
            const auto k = static_cast<size_t>(i);
            float shape = (n.shapes ? own[k].a : bounds(n, i)) * mask[i] * outline[i];
            if (shape <= 0.0f) continue;
            float strength = n.opacity;
            if (m == Blend::Dissolve) { shape = shape * strength > dither(m_x0 + i, m_y) ? 1.0f : 0.0f; strength = 1; }
            fade(before[k], within[k], strength);
            fade(dst[k], before[k], shape);
        }
    }

    // 1 inside the rectangle of a layer whose transparency is not its shape.
    float bounds(const Node& n, int i) const {
        const Rect r = n.at.w > 0 ? n.at : Rect{n.at.x, n.at.y, 0, 0};
        return m_x0 + i >= r.x && m_x0 + i < r.right() && m_y >= r.y && m_y < r.bottom() ? 1.0f : 0.0f;
    }

    // d becomes the mix of d and s by t, in premultiplied terms.
    static void fade(Pixel& d, const Pixel& s, float t) {
        const float a = d.a + (s.a - d.a) * t;
        if (a <= 0.0f) { d = {}; return; }
        const float kd = d.a * (1.0f - t) / a, ks = s.a * t / a;
        d = {d.r * kd + s.r * ks, d.g * kd + s.g * ks, d.b * kd + s.b * ks, a};
    }

    // The layer's own pixels (a group is flattened by itself first).
    void content(const Node& n, std::vector<Pixel>& out) const {
        out.assign(static_cast<size_t>(m_width), Pixel{});
        if (n.group) {
            Row alone(*this);
            alone.ground = {.wanted = ground.wanted};
            return alone.stack(n.children, out);
        }
        if (n.raster) {
            std::vector<uint8_t> bytes(static_cast<size_t>(m_width) * 4);
            if (!n.raster->readRow(m_x0 - n.at.x, m_y - n.at.y, m_width, bytes.data(), m_level)) return;
            const uint8_t* p = bytes.data();
            for (Pixel& o : out) {
                if (p[3]) o = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
                p += 4;
            }
            return;
        }
        const int sy = m_y - n.at.y;
        if (!n.rgba || sy < 0 || sy >= n.at.h) return;
        const int from = std::max(0, n.at.x - m_x0), to = std::min(m_width, n.at.x + n.at.w - m_x0);
        const uint8_t* p = n.rgba + (static_cast<size_t>(sy) * n.at.w + (m_x0 + from - n.at.x)) * 4;
        for (int i = from; i < to; ++i, p += 4)
            out[static_cast<size_t>(i)] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
    }

    // Clipped layers paint on the base's colour and never change its shape; the base's mode and opacity come after.
    void clipOnto(std::vector<Pixel>& base, std::span<const Node> clips) const {
        std::vector<Pixel> solid(base);
        for (Pixel& p : solid) p.a = p.a > 0.0f ? 1.0f : 0.0f;
        for (const Node& c : clips)
            if (c.visible) place(c, {}, solid);
        for (size_t i = 0; i < base.size(); ++i)
            if (base[i].a > 0.0f) base[i] = {solid[i].r, solid[i].g, solid[i].b, base[i].a};
    }

    // A pass-through group's layers blend straight with what is below; its opacity and mask fade the whole change.
    void passThrough(const Node& n, std::vector<Pixel>& dst) const {
        std::vector<Pixel> after(dst);
        Row in(*this);
        if (ground.wanted) in.ground.group = &dst;
        in.stack(n.children, after);
        const Shown mask = shown(n.mask), outline = shown(n.vectorMask);
        for (int i = 0; i < m_width; ++i) {
            const float t = n.opacity * n.fill * mask[i] * outline[i];
            fade(dst[static_cast<size_t>(i)], after[static_cast<size_t>(i)], t);
        }
    }

    // An adjustment: what is below with its colours changed goes back on itself through the layer's mode, opacity and
    // mask. Nothing appears where there was nothing. Layers clipped to it paint inside what it shows.
    void adjustBelow(const Node& n, std::span<const Node> clips, std::vector<Pixel>& dst) const {
        std::vector<Pixel> after(dst);
        for (Pixel& p : after)
            if (p.a > 0.0f) n.adjust->apply(p.r, p.g, p.b);
        if (n.clipsBlendTogether && std::ranges::any_of(clips, &Node::visible)) clipOnto(after, clips);
        const Blend m = n.blend == Blend::PassThrough ? Blend::Normal : n.blend;
        const Shown mask = shown(n.mask), outline = shown(n.vectorMask);
        for (int i = 0; i < m_width; ++i) {
            Pixel& d = dst[static_cast<size_t>(i)];
            if (d.a <= 0.0f) continue;
            const Pixel& s = after[static_cast<size_t>(i)];
            const float a = d.a;
            Pixel solid{d.r, d.g, d.b, 1.0f};
            over(m, solid, {s.r, s.g, s.b}, n.opacity * n.fill * mask[i] * outline[i]);
            d = {solid.r, solid.g, solid.b, a};
        }
    }

    int m_x0, m_y, m_width, m_level;
};

inline uint8_t to8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

} // namespace

namespace {
std::atomic<const Helper*> g_helper{nullptr};
}
void setHelper(const Helper* helper) noexcept { g_helper.store(helper, std::memory_order_release); }
const Helper* helper() noexcept { return g_helper.load(std::memory_order_acquire); }

std::array<float, 3> blended(Blend mode, const std::array<float, 3>& below, const std::array<float, 3>& above) noexcept {
    const Rgb c = mix(mode, {below[0], below[1], below[2]}, {above[0], above[1], above[2]});
    return {c.r, c.g, c.b};
}

Blend blendFromPsdKey(std::string_view key) noexcept {
    const auto it = std::ranges::find(kKeys, key);
    return it == kKeys.end() ? Blend::Normal : static_cast<Blend>(it - kKeys.begin());
}

std::string_view blendPsdKey(Blend mode) noexcept {
    const auto i = static_cast<size_t>(mode);
    return i < kKeys.size() ? kKeys[i] : kKeys[0];
}

void flatten(const std::vector<Node>& nodes, Rect area, uint8_t* out, int level) {
    if (area.w <= 0 || area.h <= 0 || !out) return;
    const auto knocks = [](const auto& self, const std::vector<Node>& list) -> bool { return std::ranges::any_of(list, [&](const Node& n) { return n.knockout != Node::Knockout::None || self(self, n.children); }); };
    const Row::Ground ground{.wanted = knocks(knocks, nodes), .root = true};
    JobSystem::instance().parallelFor(0, static_cast<size_t>(area.h), 8, [&](size_t from, size_t to) {
        std::vector<Pixel> row;
        for (size_t y = from; y < to; ++y) {
            row.assign(static_cast<size_t>(area.w), Pixel{});
            Row on(area.x, area.y + static_cast<int>(y), area.w, level);
            on.ground = ground;
            on.stack(nodes, row);
            uint8_t* p = out + y * static_cast<size_t>(area.w) * 4;
            for (const Pixel& c : row) {
                p[0] = to8(c.r); p[1] = to8(c.g); p[2] = to8(c.b); p[3] = to8(c.a);
                p += 4;
            }
        }
    });
}

} // namespace qd::photo

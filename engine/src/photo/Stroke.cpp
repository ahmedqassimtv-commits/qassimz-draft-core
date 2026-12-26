// A stroke's walk from where the hand was to where it is, and the marks it makes on the way. What the marks add up to is
// painted by Stroke::lay, in Paint.cpp.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "qd/photo/Paint.h"

namespace qd::photo {
namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr size_t kMostMarks = 200000;  // a report of the mouse from another continent does not hang the program

inline uint8_t to8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f); }
Point between(Point a, Point b, float k) { return {a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k}; }
Pen between(const Pen& a, const Pen& b, float k) {
    const auto mid = [k](float p, float q) { return p + (q - p) * k; };
    Pen out(mid(a.pressure, b.pressure));
    out.tilt = mid(a.tilt, b.tilt);
    out.leaning = a.leaning + std::remainder(b.leaning - a.leaning, 360.0f) * k;
    out.turn = a.turn + std::remainder(b.turn - a.turn, 360.0f) * k;
    out.wheel = mid(a.wheel, b.wheel);
    return out;
}

// Hue in turns, saturation and brightness 0..1, and back.
std::array<float, 3> hsb(const Colour& c) {
    const float r = c[0] / 255.0f, g = c[1] / 255.0f, b = c[2] / 255.0f, hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    const float h = d <= 0 ? 0 : hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    return {h / 6 - std::floor(h / 6), hi > 0 ? d / hi : 0, hi};
}
Colour rgb(float h, float s, float v, uint8_t a) {
    h = (h - std::floor(h)) * 6;
    const auto at = [&](float n) { const float k = std::fmod(n + h, 6.0f); return to8(255 * (v - v * s * std::clamp(std::min(k, 4 - k), 0.0f, 1.0f))); };
    return {at(5), at(3), at(1), a};
}
} // namespace

Stroke::Stroke(std::shared_ptr<Raster> on, Ink ink, const Brush& brush, Colour colour, Limits limits, Point cloneFrom)
    : m_on(std::move(on)), m_base(*m_on), m_ink(ink), m_brush(brush), m_colour(colour), m_strokeColour(colour), m_limits(std::move(limits)), m_from(cloneFrom) {
    m_brush.size = std::clamp(m_brush.size, 1.0f, 5000.0f);
    m_brush.hardness = std::clamp(m_brush.hardness, 0.0f, 1.0f);
    m_brush.opacity = std::clamp(m_brush.opacity, 0.0f, 1.0f);
    m_brush.flow = std::clamp(m_brush.flow, 0.01f, 1.0f);
    m_brush.roundness = std::clamp(m_brush.roundness, 0.01f, 1.0f);
    m_tip = m_brush.tip.empty() ? nullptr : tipOf(m_brush.tip);
    m_tip2 = m_brush.second.tip.empty() ? nullptr : tipOf(m_brush.second.tip);
    if (m_brush.textured) m_texture = patternOf(m_brush.texture);
}

float Stroke::next() {
    uint32_t h = (++m_rolls) * 0x9E3779B1u;
    h = (h ^ (h >> 15)) * 0x85EBCA77u;
    h = (h ^ (h >> 13)) * 0xC2B2AE3Du;
    return static_cast<float>((h ^ (h >> 16)) >> 8) / 16777216.0f;
}

// ---------------------------------------------------------------- the walk

Rect Stroke::to(Point p, const Pen& given) {
    Pen pen = given;
    pen.pressure = std::clamp(pen.pressure, 0.0f, 1.0f);
    if (m_brush.posed) {
        if (m_brush.posePressure) pen.pressure = m_brush.pose.pressure;
        if (m_brush.poseTilt) { pen.tilt = m_brush.pose.tilt; pen.leaning = m_brush.pose.leaning; }
        if (m_brush.poseTurn) pen.turn = m_brush.pose.turn;
    }
    if (!m_started) {
        m_started = true;
        m_last = m_hand = m_corner = p;
        m_lastPen = pen;
        m_firstTurn = pen.turn;
        m_going = false;
        // A brush that looks along its way waits until there is one.
        using By = Sway::By;
        const bool looks = m_brush.shapes && (m_brush.angles.by == By::Way || m_brush.angles.by == By::FirstWay);
        if (!looks) { marks(m_first, false, p, pen); if (m_brush.dual) marks(m_other, true, p, pen); }
        m_first.left = m_first.step;
        m_other.left = m_other.step;
        if (looks) m_first.left = 0;
        return laid();
    }
    m_hand = p;
    Point reach = p;
    if (m_brush.smoothing > 0) {
        const float k = m_brush.smoothing;
        if (m_brush.pulled) {
            const float string = 2 + k * 100, d = std::hypot(p.x - m_corner.x, p.y - m_corner.y);
            if (d <= string) return {};
            reach = between(m_corner, p, (d - string) / d);
        } else {
            reach = between(m_corner, p, std::max(0.03f, std::pow(1 - k, 1.6f)));
        }
    }
    if (m_brush.smooth || m_brush.smoothing > 0) {  // round the corner that was: from the middle of one side of it to the middle of the other
        curve(m_corner, between(m_corner, reach, 0.5f), pen);
        m_corner = reach;
    } else {
        m_corner = reach;
        line(reach, pen);
    }
    return laid();
}

Rect Stroke::hold() {
    if (!m_started || !m_brush.buildUp) return {};
    marks(m_first, false, m_last, m_lastPen);
    return laid();
}

Rect Stroke::finish() {
    if (!m_started) return {};
    line(m_corner, m_lastPen);
    if (m_brush.smoothing > 0 && m_brush.catchesUpAtEnd) line(m_hand, m_lastPen);
    if (!m_first.marks) { marks(m_first, false, m_last, m_lastPen); if (m_brush.dual) marks(m_other, true, m_last, m_lastPen); }  // it never went anywhere
    const Rect r = laid();
    if ((m_ink != Ink::Heal && m_ink != Ink::Spot) || m_touched.empty()) return r;
    heal();
    return m_touched;
}

void Stroke::curve(Point by, Point to, const Pen& pen) {
    const Point from = m_last;
    const float bend = std::fabs((by.x - from.x) * (to.y - from.y) - (by.y - from.y) * (to.x - from.x)), len = std::hypot(by.x - from.x, by.y - from.y) + std::hypot(to.x - by.x, to.y - by.y);
    const int n = bend < 0.5f ? 1 : std::clamp(static_cast<int>(std::sqrt(len) * 1.2f), 2, 64);
    const Pen start = m_lastPen;
    for (int i = 1; i <= n; ++i) {
        const float k = static_cast<float>(i) / static_cast<float>(n);
        line(between(between(from, by, k), between(by, to, k), k), between(start, pen, k));
    }
}

void Stroke::line(Point p, const Pen& pen) {
    const float dx = p.x - m_last.x, dy = p.y - m_last.y;
    if (std::hypot(dx, dy) > 0.01f) {
        const float way = std::atan2(-dy, dx) * 180 / kPi;
        if (!m_going) { m_firstWay = m_way = way; m_going = true; }
        m_way = way;
    }
    walk(m_first, false, m_last, p, m_lastPen, pen);
    if (m_brush.dual) walk(m_other, true, m_last, p, m_lastPen, pen);
    m_last = p;
    m_lastPen = pen;
}

void Stroke::walk(Walk& w, bool second, Point from, Point to, const Pen& a, const Pen& b) {
    const float len = std::hypot(to.x - from.x, to.y - from.y);
    if (len <= 0) return;
    float at = w.left;
    for (size_t n = 0; at <= len && n < kMostMarks; ++n) {
        const float k = at / len;
        marks(w, second, between(from, to, k), between(a, b, k));
        at += w.step;
    }
    w.left = at - len;
}

// ---------------------------------------------------------------- the marks

// All that is made at one place of the walk: one mark, or as many as Scattering says.
void Stroke::marks(Walk& w, bool second, Point at, const Pen& pen) {
    const Brush& b = m_brush;
    const int n = w.marks++;
    const auto driven = [&](const Sway& s) {  // 0..1
        switch (s.by) {
            case Sway::By::Fade: return std::max(0.0f, 1 - static_cast<float>(n) / static_cast<float>(s.steps));
            case Sway::By::Pressure: return pen.pressure;
            case Sway::By::Tilt: return 1 - std::clamp(pen.tilt, 0.0f, 1.0f);
            case Sway::By::Wheel: return pen.wheel;
            default: return 1.0f;
        }
    };
    const auto swayed = [&](const Sway& s) {
        const float k = s.least + (1 - s.least) * driven(s);
        return std::clamp(k * (s.jitter > 0 ? 1 - s.jitter * next() : 1.0f), s.least, 1.0f);
    };

    float size = b.size, step = 0, angle = b.angle, round = b.roundness, flow = b.flow, most = 1;
    bool fx = b.flipX, fy = b.flipY;
    if (second) {
        const Brush::Second& s = b.second;
        size = s.size;
        angle = s.angle;
        round = std::max(0.01f, s.roundness);
        fx = s.flipX;
        fy = s.flipY;
        flow = 1;
        if (s.flips) { fx ^= next() < 0.5f; fy ^= next() < 0.5f; }
        step = std::max(0.01f, s.spacing);
    } else {
        if (b.pressureSize) size *= std::max(0.05f, pen.pressure);
        if (b.pressureFlow) flow *= pen.pressure;
        if (b.shapes) {
            size *= swayed(b.sizes);
            if (b.sizes.by == Sway::By::Tilt) round *= std::max(0.05f, 1 - std::clamp(pen.tilt, 0.0f, 1.0f) * (1 - 1 / std::max(1.0f, b.tiltScale)));
        }
        step = b.spacing > 0 ? b.spacing : b.hardness > 0.9f ? 0.12f : 0.08f;
    }
    size = std::max(1.0f, size);
    w.step = std::max(1.0f, size * step);

    const Sway& many = second ? b.second.counts : b.counts;
    const Sway& stray = second ? b.second.scatter : b.scatter;
    const bool spread = second || b.scatters;
    int count = second ? b.second.count : b.scatters ? b.count : 1;
    if (spread && (many.by != Sway::By::Off || many.jitter > 0)) count = std::max(1, static_cast<int>(std::lround(static_cast<float>(count) * swayed(many))));
    const float turning = m_way * kPi / 180;
    for (int i = 0; i < count; ++i) {
        Mark m{at.x, at.y, size, angle, round, fx, fy};
        float depth = b.depth;
        if (!second && b.shapes) {
            if (i > 0) m.size = std::max(1.0f, b.size * (b.pressureSize ? std::max(0.05f, pen.pressure) : 1.0f) * swayed(b.sizes));
            switch (b.angles.by) {
                case Sway::By::Off: break;
                case Sway::By::FirstWay: m.angle += m_firstWay; break;
                case Sway::By::Way: m.angle += m_way; break;
                case Sway::By::FirstTurn: m.angle += m_firstTurn; break;
                case Sway::By::Turn: m.angle += pen.turn; break;
                case Sway::By::Tilt: m.angle += pen.leaning; break;
                default: m.angle += 360 * driven(b.angles); break;
            }
            if (b.angles.jitter > 0) m.angle += (next() * 2 - 1) * 180 * b.angles.jitter;
            if (b.rounds.by != Sway::By::Off || b.rounds.jitter > 0) m.round = std::max(0.01f, m.round * swayed(b.rounds));
            if (b.flipsX && next() < 0.5f) m.flipX = !m.flipX;
            if (b.flipsY && next() < 0.5f) m.flipY = !m.flipY;
            if (b.projected) { m.angle += pen.turn; m.round = std::max(0.05f, m.round * (1 - 0.8f * std::clamp(pen.tilt, 0.0f, 1.0f))); }
        }
        if (spread && stray.jitter > 0) {
            const float far = stray.jitter * size * driven(stray), across = (next() * 2 - 1) * far;
            m.x += std::sin(turning) * across;  // to the sides of the way it goes
            m.y += std::cos(turning) * across;
            if (second ? b.second.bothWays : b.bothWays) { const float along = (next() * 2 - 1) * far; m.x += std::cos(turning) * along; m.y -= std::sin(turning) * along; }
        }
        float f = flow;
        if (!second && b.transfers) {
            most = swayed(b.opacities);
            f *= swayed(b.flows);
        }
        if (!second && b.textured && b.textureEach && (b.depths.by != Sway::By::Off || b.depths.jitter > 0)) depth *= swayed(b.depths);
        if (!second && b.colours && m_ink == Ink::Paint && (b.coloursEach || (n == 0 && i == 0))) m_strokeColour = inkFor(pen, n);
        mark(m, second, f, most, depth, m_strokeColour);
        if (b.fold == Brush::Fold::Off) continue;

        // The same mark on the other sides. A mark seen in a mirror that lies at `axis` is turned the other way and over.
        const auto mirrored = [&](Mark q, float axis) {
            const float a = axis * kPi / 180, c = std::cos(2 * a), s = std::sin(2 * a), dx = q.x - b.foldX, dy = -(q.y - b.foldY);
            q.x = b.foldX + dx * c + dy * s;
            q.y = b.foldY - (dx * s - dy * c);
            q.angle = 2 * axis - q.angle;
            q.flipY = !q.flipY;
            return q;
        };
        const auto turned = [&](Mark q, float by) {
            const float a = by * kPi / 180, c = std::cos(a), s = std::sin(a), dx = q.x - b.foldX, dy = -(q.y - b.foldY);
            q.x = b.foldX + dx * c - dy * s;
            q.y = b.foldY - (dx * s + dy * c);
            q.angle += by;
            return q;
        };
        const auto also = [&](const Mark& q) { mark(q, second, f, most, depth, m_strokeColour); };
        switch (b.fold) {
            case Brush::Fold::Upright: also(mirrored(m, 90)); break;
            case Brush::Fold::Level: also(mirrored(m, 0)); break;
            case Brush::Fold::Both: also(mirrored(m, 90)); also(mirrored(m, 0)); also(turned(m, 180)); break;
            case Brush::Fold::Diagonal: also(mirrored(m, 45)); also(mirrored(m, -45)); also(turned(m, 180)); break;
            case Brush::Fold::Radial:
            case Brush::Fold::Mandala:
                for (int k = 0; k < b.folds; ++k) {
                    const float by = 360.0f * static_cast<float>(k) / static_cast<float>(b.folds);
                    if (k) also(turned(m, by));
                    if (b.fold == Brush::Fold::Mandala) also(turned(mirrored(m, 90), by));
                }
                break;
            default: break;
        }
    }
}

Colour Stroke::inkFor(const Pen& pen, int n) {
    const Brush& b = m_brush;
    float back = 0;  // how far towards the back colour
    if (b.inks.by == Sway::By::Fade) back = std::min(1.0f, static_cast<float>(n) / static_cast<float>(b.inks.steps));
    else if (b.inks.by == Sway::By::Pressure) back = 1 - pen.pressure;
    else if (b.inks.by == Sway::By::Tilt) back = std::clamp(pen.tilt, 0.0f, 1.0f);
    else if (b.inks.by == Sway::By::Wheel) back = 1 - pen.wheel;
    if (b.inks.jitter > 0) back += (1 - back) * b.inks.jitter * next();
    Colour c = m_colour;
    for (size_t i = 0; i < 3; ++i) c[i] = to8(static_cast<float>(c[i]) + (static_cast<float>(b.back[i]) - static_cast<float>(c[i])) * back);
    auto [h, s, v] = hsb(c);
    if (b.hue > 0) h += (next() - 0.5f) * b.hue;
    if (b.saturation > 0) s = std::clamp(s + (next() * 2 - 1) * b.saturation, 0.0f, 1.0f);
    if (b.brightness > 0) v = std::clamp(v + (next() * 2 - 1) * b.brightness, 0.0f, 1.0f);
    if (b.purity != 0) s = std::clamp(b.purity > 0 ? s + (1 - s) * b.purity * (s > 0 ? 1.0f : 0.0f) : s * (1 + b.purity), 0.0f, 1.0f);
    return rgb(h, s, v, c[3]);
}

void Stroke::mark(const Mark& m, bool second, float flow, float most, float depth, const Colour& colour) {
    const BrushTip* tip = (second ? m_tip2 : m_tip).get();
    const Rect box = boxOf(m, tip);
    if (box.empty() || box.w > 20000 || box.h > 20000) return;
    m_stamp.resize(static_cast<size_t>(box.w) * box.h);
    coverOf(m, tip, second ? m_brush.second.hardness : m_brush.hardness, !second && m_brush.pencil, box, m_stamp);
    if (!second) {
        if (m_brush.noise)
            for (float& c : m_stamp) if (c > 0 && c < 1) c = std::clamp(c + (next() - 0.5f) * 2 * std::min(c, 1 - c), 0.0f, 1.0f);
        if (m_texture && m_brush.textureEach) {
            const std::vector<float> grey = textureOver(box);
            for (size_t i = 0; i < m_stamp.size(); ++i) m_stamp[i] = bitten(m_brush.grain, m_stamp[i], grey[i], depth);
        }
    }
    if (!second && (m_ink == Ink::Smudge || m_ink == Ink::Mix)) { smear(m, box, flow, colour); return; }
    if (!second && (m_ink == Ink::Replace || m_ink == Ink::Backdrop)) only(m, box);
    const bool own = !second && m_brush.colours && m_ink == Ink::Paint;
    const float top = 255 * most;
    (second ? m_second : m_cover).edit(box, [&](const Rect& part, uint8_t* p, int stride) {
        for (int y = 0; y < part.h; ++y) {
            const float* c = m_stamp.data() + static_cast<size_t>(part.y - box.y + y) * box.w + (part.x - box.x);
            uint8_t* row = p + static_cast<size_t>(y) * stride;
            for (int x = 0; x < part.w; ++x)
                if (c[x] > 0 && row[x] < top) row[x] = to8(row[x] + (top - row[x]) * c[x] * flow);
        }
    });
    if (own)
        m_inks.edit(box, [&](const Rect& part, uint8_t* p, int stride) {
            for (int y = 0; y < part.h; ++y) {
                const float* c = m_stamp.data() + static_cast<size_t>(part.y - box.y + y) * box.w + (part.x - box.x);
                uint8_t* o = p + static_cast<size_t>(y) * stride;
                for (int x = 0; x < part.w; ++x, o += 4) {
                    const float a = c[x] * flow * most, below = o[3] / 255.0f, all = a + below * (1 - a);
                    if (a <= 0) continue;
                    for (size_t k = 0; k < 3; ++k) o[k] = to8(o[k] + (static_cast<float>(colour[k]) - o[k]) * a / all);
                    o[3] = std::max<uint8_t>(1, to8(all * 255));
                }
            }
        });
    m_dirty = unite(m_dirty, box);
}

// The tip drags what it touches along: it holds a picture of what is under it, lays some of it down at the next mark, and
// takes some of what is there.
void Stroke::smear(const Mark& m, const Rect& box, float flow, const Colour& colour) {
    const int ch = m_on->channels(), side = static_cast<int>(std::ceil(m_brush.size * 1.45f)) + 6;  // the same for every mark, however it is turned
    const Rect mine{box.x - m_limits.dx, box.y - m_limits.dy, box.w, box.h};
    std::vector<uint8_t> px = m_on->read(mine);
    std::vector<uint8_t> sel;
    if (m_limits.selection) sel = m_limits.selection->read(box);
    const bool fresh = m_carried.empty();
    // What it holds lies about the middle of the tip, not about the corner of its box, which jumps by whole pixels.
    const int ox = static_cast<int>(std::floor(m.x)) - box.x, oy = static_cast<int>(std::floor(m.y)) - box.y, half = side / 2;
    if (fresh) { m_carriedSide = side; m_carried.assign(static_cast<size_t>(side) * side * 4, 0.0f); }
    const bool mixes = m_ink == Ink::Mix;
    const float hold = mixes ? m_brush.wet : m_brush.opacity, k0 = colour[0], k1 = colour[1], k2 = colour[2];
    const float paint = mixes ? m_paintLeft : 0;
    if (mixes) m_paintLeft = std::max(0.0f, m_paintLeft - (1 - m_brush.load) * 0.02f);  // a brush that was dipped once runs dry
    for (int y = 0; y < box.h; ++y)
        for (int x = 0; x < box.w; ++x) {
            const int cx = x - ox + half, cy = y - oy + half;
            if (cx < 0 || cy < 0 || cx >= side || cy >= side) continue;
            const size_t i = static_cast<size_t>(y) * box.w + x;
            uint8_t* o = px.data() + i * ch;
            float* b = m_carried.data() + (static_cast<size_t>(cy) * side + cx) * 4;
            const float a = ch == 4 ? o[3] / 255.0f : 1.0f;
            const std::array<float, 4> there = ch == 4 ? std::array{o[0] * a, o[1] * a, o[2] * a, a * 255} : std::array{float(o[0]), float(o[0]), float(o[0]), 255.0f};
            if (fresh) {
                if (m_brush.finger && !mixes) { b[0] = k0; b[1] = k1; b[2] = k2; b[3] = 255; } else std::copy_n(there.begin(), 4, b);
                if (!m_brush.finger && !mixes) continue;  // it has only just taken it up
            }
            float c = m_stamp[i];
            if (!sel.empty()) c *= sel[i] / 255.0f;
            std::array<float, 4> lays{};
            if (mixes) {
                const std::array<float, 4> own{k0, k1, k2, 255};
                const float picked = paint > 0 ? m_brush.wet > 0 ? m_brush.mix : 0.0f : 1.0f;
                for (size_t q = 0; q < 4; ++q) lays[q] = own[q] * paint * (1 - picked) + b[q] * (1 - paint * (1 - picked));
            } else for (size_t q = 0; q < 4; ++q) lays[q] = b[q] * hold + there[q] * (1 - hold);
            const float down = mixes ? c * flow * m_brush.opacity : c;
            std::array<float, 4> now{};
            for (size_t q = 0; q < 4; ++q) now[q] = there[q] + (lays[q] - there[q]) * down;
            const float take = mixes ? m_brush.wet * 0.5f * c : 1.0f;
            for (size_t q = 0; q < 4; ++q) b[q] = mixes ? b[q] + (there[q] - b[q]) * take : lays[q];
            if (c <= 0) continue;
            if (ch == 1) { o[0] = to8(now[0]); continue; }
            if (m_limits.lockAlpha) { if (now[3] > 0.5f && o[3]) for (size_t q = 0; q < 3; ++q) o[q] = to8(now[q] * 255 / now[3]); continue; }
            if (now[3] > 0.5f) for (size_t q = 0; q < 3; ++q) o[q] = to8(now[q] * 255 / now[3]);
            o[3] = to8(now[3]);
        }
    m_on->write(mine, px.data());
    m_dirty = unite(m_dirty, box);
}

void Stroke::only(const Mark& m, const Rect& box) {
    const Rect mine{box.x - m_limits.dx, box.y - m_limits.dy, box.w, box.h};
    if (m_base.channels() != 4) return;
    const std::vector<uint8_t> px = m_base.read(mine);
    if (m_brush.look == Brush::Look::Back) m_sought = m_brush.back;
    else if (m_brush.look == Brush::Look::Always || !m_sought) {
        const std::vector<uint8_t> at = m_base.read({static_cast<int>(std::floor(m.x)) - m_limits.dx, static_cast<int>(std::floor(m.y)) - m_limits.dy, 1, 1});
        if (at[3]) m_sought = Colour{at[0], at[1], at[2], 255}; else if (!m_sought) { std::ranges::fill(m_stamp, 0.0f); return; }
    }
    const Colour want = *m_sought;
    const float most = std::max(1.0f, m_brush.tolerance * 255), soft = std::max(6.0f, most * 0.25f);
    for (size_t i = 0; i < m_stamp.size(); ++i) {
        if (m_stamp[i] <= 0) continue;
        const uint8_t* p = px.data() + i * 4;
        const auto far = [&](const Colour& c) { return static_cast<float>(std::max({std::abs(p[0] - c[0]), std::abs(p[1] - c[1]), std::abs(p[2] - c[2])})); };
        m_stamp[i] *= std::clamp((most - far(want)) / soft + 0.5f, 0.0f, 1.0f);
        if (m_brush.sparesFront && m_ink == Ink::Backdrop) m_stamp[i] *= std::clamp((far(m_colour) - 12) / 20, 0.0f, 1.0f);
    }
}

void Stroke::heal() {
    constexpr int kRim = 3;  // the soft edge of what goes is a little of it too
    const Rect r{m_touched.x - kRim, m_touched.y - kRim, m_touched.w + 2 * kRim, m_touched.h + 2 * kRim}, mine{r.x - m_limits.dx, r.y - m_limits.dy, r.w, r.h};
    m_touched = r;
    if (m_on->channels() != 4) return;
    std::vector<uint8_t> cover = m_cover.read(r);
    if (m_ink == Ink::Spot) {
        const std::vector<uint8_t> was = cover;
        for (int y = 0; y < r.h; ++y)
            for (int x = 0; x < r.w; ++x) {
                uint8_t& c = cover[static_cast<size_t>(y) * r.w + x];
                if (c) { c = 255; continue; }
                for (int j = std::max(0, y - kRim); j <= std::min(r.h - 1, y + kRim) && c < 255; ++j)
                    for (int i = std::max(0, x - kRim); i <= std::min(r.w - 1, x + kRim); ++i)
                        if (was[static_cast<size_t>(j) * r.w + i]) c = std::max<uint8_t>(c, std::hypot(i - x, j - y) < 2.1f ? 255 : 128);
            }
    }
    if (m_limits.selection) { const std::vector<uint8_t> sel = m_limits.selection->read(r); for (size_t i = 0; i < cover.size(); ++i) cover[i] = static_cast<uint8_t>((cover[i] * sel[i] + 127) / 255); }
    for (uint8_t& c : cover) c = to8(static_cast<float>(c) * m_brush.opacity);
    const std::vector<uint8_t> was = m_base.read(mine);
    m_on->write(mine, was.data());
    std::array<int, 2> by{static_cast<int>(std::lround(m_from.x)), static_cast<int>(std::lround(m_from.y))};
    if (m_ink == Ink::Spot) {
        if (m_brush.pieces && remade(*m_on, mine, cover, m_base.inked())) return;
        const auto place = likePlace(m_base, mine, cover, m_base.inked());
        if (!place) return;
        by = *place;
    }
    mend(*m_on, mine, cover, by[0], by[1]);
}

Rect Stroke::laid() {
    const Rect r = std::exchange(m_dirty, {});
    if (!r.empty() && m_ink != Ink::Smudge && m_ink != Ink::Mix) lay(r);  // those two have painted already
    m_touched = unite(m_touched, r);
    return r;
}

} // namespace qd::photo

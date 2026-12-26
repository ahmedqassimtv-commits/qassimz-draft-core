// The mouse pointer over a timeline: what a press would do at this place, and the picture that says so.
//
// One rule and one set of pictures for every program with a timeline (FilmDraft, AudioDraft, MotionDraft). The rule is
// a plain function of where the pointer is, which tool is chosen and which modifiers are held, so the picture and the
// edit cannot disagree: the program asks `pointerAt` on every move for the picture and once on the press for the edit.
//
// The pictures are drawn here from shapes at the size the screen asks for, so they are sharp from 100 % to 500 %.
// Colour carries the same meaning everywhere: coral leaves the rest of the timeline where it is, amber moves it.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace pointer {

enum class Edit {
    None,          // empty track
    Move,          // the clip's middle
    TrimIn, TrimOut,      // one edge, a gap is left
    RippleIn, RippleOut,  // one edge, everything after follows
    Roll,          // the cut between two clips
    StretchIn, StretchOut,
    RemixIn, RemixOut,    // the edge of a piece of music that is made to fit
    Slip, Slide,
    Cut, CutAll, NoCut,  // one track, every track, nothing under the blade
    SelectForward, SelectForwardTrack, SelectBack, SelectBackTrack,
    Copy,          // drag with Alt
    Insert,        // drop with Ctrl
    Pan, Zoom, ZoomOut, Text, Pen,
    Hold, HoldNo,  // something is in the hand: it can be let go here, or it cannot
    Number,        // a number that is pulled to the sides
    Rotate,        // round the corner of a picture
};

enum Mods : unsigned { Shift = 1, Ctrl = 2, Alt = 4 };

struct Place {
    float x = 0;                        // the pointer
    bool overClip = false;
    float clipLeft = 0, clipRight = 0;  // the clip under it, on screen
    bool touchesLeft = false, touchesRight = false;  // another clip starts or ends exactly at that edge
};

// How far an edge reaches into its clip. A wide clip gives a comfortable 8 px; a narrow one gives up a quarter of
// itself on each side, so its middle can always be picked up and dragged.
inline float edgeReach(float clipWidth) { return std::clamp(clipWidth / 4.f, 1.5f, 8.f); }

// The cut itself, for a roll. Kept to a quarter of the reach: editors complain that a wide roll zone takes the place
// where they expect a ripple, so the ripple keeps three quarters of the edge.
inline float rollReach(float clipWidth) { return std::max(1.f, edgeReach(clipWidth) / 4.f); }

inline Edit pointerAt(std::string_view tool, unsigned mods, const Place& p) {
    if (tool == "hand") return Edit::Pan;
    if (tool == "zoom") return mods & Alt ? Edit::ZoomOut : Edit::Zoom;
    if (tool == "type") return Edit::Text;
    if (tool == "track") return mods & Shift ? Edit::SelectForwardTrack : Edit::SelectForward;
    if (tool == "track-back") return mods & Shift ? Edit::SelectBackTrack : Edit::SelectBack;
    if (tool == "blade") return !p.overClip ? Edit::NoCut : mods & Shift ? Edit::CutAll : Edit::Cut;
    if (!p.overClip) return Edit::None;
    if (tool == "slip") return Edit::Slip;
    if (tool == "slide") return Edit::Slide;
    if (tool == "pen") return Edit::Pen;

    const float width = std::max(0.f, p.clipRight - p.clipLeft);
    const float left = p.x - p.clipLeft, right = p.clipRight - p.x, reach = edgeReach(width);
    const bool in = left < reach && left <= right, out = !in && right < reach;
    if (!in && !out) return tool == "select" && (mods & Alt) && !(mods & Ctrl) ? Edit::Copy : Edit::Move;

    const bool shared = in ? p.touchesLeft : p.touchesRight;
    const bool onCut = shared && (in ? left : right) < rollReach(width);
    if (tool == "roll") return shared ? Edit::Roll : in ? Edit::TrimIn : Edit::TrimOut;
    if (tool == "stretch") return in ? Edit::StretchIn : Edit::StretchOut;
    if (tool == "remix") return in ? Edit::RemixIn : Edit::RemixOut;
    // Ripple Edit and Selection are each other's opposite: Ctrl turns one into the other for as long as it is held.
    const bool ripple = (tool == "ripple") != ((mods & Ctrl) != 0);
    if (tool == "select" && (mods & Ctrl) && onCut) return Edit::Roll;
    if (ripple) return in ? Edit::RippleIn : Edit::RippleOut;
    return in ? Edit::TrimIn : Edit::TrimOut;
}

// ---------------------------------------------------------------- the pictures

struct Picture {
    int width = 0, height = 0, hotX = 0, hotY = 0;
    std::vector<std::uint8_t> rgba;  // straight alpha
    bool empty() const { return rgba.empty(); }
};

namespace detail {
struct P { float x, y; };
struct Shape { std::vector<P> points; std::uint32_t colour; };

inline constexpr std::uint32_t kCoral = 0xFF6B57, kAmber = 0xF6A545, kWhite = 0xFFFFFF, kEdge = 0x101010;

inline bool inside(const std::vector<P>& s, float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = s.size() - 1; i < s.size(); j = i++)
        if ((s[i].y > y) != (s[j].y > y) && x < (s[j].x - s[i].x) * (y - s[i].y) / (s[j].y - s[i].y) + s[i].x) in = !in;
    return in;
}
inline float distance(const std::vector<P>& s, float x, float y) {
    float best = 1e9f;
    for (std::size_t i = 0, j = s.size() - 1; i < s.size(); j = i++) {
        const float dx = s[i].x - s[j].x, dy = s[i].y - s[j].y, len = dx * dx + dy * dy;
        const float t = len > 0 ? std::clamp(((x - s[j].x) * dx + (y - s[j].y) * dy) / len, 0.f, 1.f) : 0.f;
        best = std::min(best, std::hypot(x - s[j].x - t * dx, y - s[j].y - t * dy));
    }
    return best;
}
inline Shape box(float x, float y, float w, float h, std::uint32_t c) { return {{{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, c}; }
// A bracket 14 tall whose back is at x and whose arms point to `side` (+1 right, -1 left).
inline Shape bracket(float x, int side, std::uint32_t c) {
    const float s = float(side);
    return {{{x, 9}, {x + 5 * s, 9}, {x + 5 * s, 11}, {x + 2 * s, 11}, {x + 2 * s, 21}, {x + 5 * s, 21}, {x + 5 * s, 23}, {x, 23}}, c};
}
// A horizontal arrow from `from` to its tip at `to`.
inline Shape arrow(float from, float to, float y, std::uint32_t c) {
    const float s = to > from ? 1.f : -1.f, neck = to - 4 * s;
    return {{{from, y - 1}, {neck, y - 1}, {neck, y - 4}, {to, y}, {neck, y + 4}, {neck, y + 1}, {from, y + 1}}, c};
}
inline Shape hand(float x, float y, std::uint32_t c) {  // the plain arrow pointer, its tip at (x, y)
    return {{{x, y}, {x, y + 14}, {x + 3.4f, y + 10.8f}, {x + 5.8f, y + 16}, {x + 8.2f, y + 15}, {x + 5.8f, y + 9.8f}, {x + 10, y + 9.6f}}, c};
}
// A safety-razor blade held at a slant, its lowest left corner on the cut at (x, y): notched ends, a slot along its
// middle. The first shapes are drawn over the later ones.
inline std::vector<Shape> blade(float x, float y, std::uint32_t c, float size = 1) {
    constexpr float k = 0.70710678f, half = 10, wide = 5.5f;
    const float cx = x + (half + wide) * k * size, cy = y + (half - wide) * k * size;
    const auto put = [&](std::initializer_list<P> flat, std::uint32_t colour) {
        Shape s{{}, colour};
        for (const P& p : flat) s.points.push_back({cx + (p.x - p.y) * k * size, cy + (p.x + p.y) * k * size});
        return s;
    };
    return {put({{-4.6f, -0.7f}, {4.6f, -0.7f}, {4.6f, 0.7f}, {-4.6f, 0.7f}}, kEdge),
            put({{-5.4f, -1.7f}, {-3.8f, -1.7f}, {-3.8f, 1.7f}, {-5.4f, 1.7f}}, kEdge),
            put({{3.8f, -1.7f}, {5.4f, -1.7f}, {5.4f, 1.7f}, {3.8f, 1.7f}}, kEdge),
            put({{-half, -wide}, {half, -wide}, {half, -2.6f}, {half - 1.8f, -2.6f}, {half - 1.8f, 2.6f}, {half, 2.6f}, {half, wide}, {-half, wide},
                 {-half, 2.6f}, {1.8f - half, 2.6f}, {1.8f - half, -2.6f}, {-half, -2.6f}}, c)};
}
// A closed hand, its knuckles up: four fingers folded over what it holds and the thumb across them.
inline std::vector<Shape> fist() {
    const auto line = [](float x, float top) { return box(x, top, 1, 4.5f, kEdge); };
    return {line(9.8f, 8), line(13.1f, 7.6f), line(16.4f, 8),
            {{{7, 9.6f}, {7.5f, 8}, {9, 7.3f}, {10.3f, 7.7f}, {11, 6.9f}, {12.6f, 6.7f}, {13.8f, 7.4f}, {15.2f, 6.9f}, {16.6f, 7.7f}, {17.9f, 7.6f}, {19.2f, 8.6f},
              {19.6f, 10.4f}, {19.6f, 14.6f}, {18.9f, 17.2f}, {17.6f, 19}, {17.6f, 21.6f}, {9.6f, 21.6f}, {9.4f, 19.6f}, {7.2f, 17.4f}, {5.3f, 14.9f}, {5, 12.9f}, {5.8f, 11.8f},
              {7, 12.2f}}, kWhite}};
}
inline Shape disc(float x, float y, float radius, std::uint32_t c) {
    Shape s{{}, c};
    for (int i = 0; i < 20; ++i) s.points.push_back({x + radius * std::cos(float(i) * 0.31415927f), y + radius * std::sin(float(i) * 0.31415927f)});
    return s;
}
// Three quarters of a ring with an arrow at each end.
inline std::vector<Shape> ring(std::uint32_t c) {
    constexpr float x = 16, y = 16, out = 8.6f, in = 6.4f, from = 0.35f, to = 4.36f;
    Shape s{{}, c};
    for (int i = 0; i <= 16; ++i) {
        const float a = from + (to - from) * float(i) / 16;
        s.points.push_back({x + out * std::cos(a), y + out * std::sin(a)});
    }
    for (int i = 16; i >= 0; --i) {
        const float a = from + (to - from) * float(i) / 16;
        s.points.push_back({x + in * std::cos(a), y + in * std::sin(a)});
    }
    const auto tip = [&](float a, float way) {
        const float m = (out + in) / 2, px = x + m * std::cos(a), py = y + m * std::sin(a), tx = -std::sin(a) * way, ty = std::cos(a) * way, nx = std::cos(a), ny = std::sin(a);
        return Shape{{{px + nx * 4, py + ny * 4}, {px + tx * 5, py + ty * 5}, {px - nx * 4, py - ny * 4}}, c};
    };
    return {tip(from, -1), tip(to, 1), s};
}
inline std::vector<Shape> shapes(Edit e) {
    switch (e) {
    case Edit::TrimIn: return {bracket(16, 1, kCoral), arrow(23, 30, 16, kCoral)};
    case Edit::TrimOut: return {bracket(16, -1, kCoral), arrow(9, 2, 16, kCoral)};
    case Edit::RippleIn: return {bracket(16, 1, kAmber), arrow(23, 30, 16, kAmber)};
    case Edit::RippleOut: return {bracket(16, -1, kAmber), arrow(9, 2, 16, kAmber)};
    case Edit::Roll:
        return {bracket(15, -1, kCoral), bracket(17, 1, kCoral), arrow(8, 1.5f, 16, kCoral), arrow(24, 30.5f, 16, kCoral)};
    case Edit::StretchIn: return {box(15, 7, 2, 18, kCoral), arrow(20, 29, 12, kCoral), arrow(29, 20, 20, kCoral)};
    case Edit::StretchOut: return {box(15, 7, 2, 18, kCoral), arrow(12, 3, 12, kCoral), arrow(3, 12, 20, kCoral)};
    case Edit::RemixIn: case Edit::RemixOut: {  // a torn edge
        const Shape edge{{{15, 5}, {18, 10}, {14, 15}, {18, 20}, {15, 27}, {13, 27}, {15.5f, 20.5f}, {11.5f, 15}, {15.5f, 10.5f}, {13, 5}}, kCoral};
        return e == Edit::RemixIn ? std::vector<Shape>{edge, arrow(20, 29, 16, kCoral)} : std::vector<Shape>{edge, arrow(10, 3, 16, kCoral)};
    }
    case Edit::Slip: return {box(5, 8, 2, 16, kWhite), box(25, 8, 2, 16, kWhite), arrow(15, 9, 16, kWhite), arrow(17, 23, 16, kWhite)};
    case Edit::Slide: return {box(12, 8, 2, 16, kWhite), box(18, 8, 2, 16, kWhite), arrow(9.5f, 2.5f, 16, kWhite), arrow(22.5f, 29.5f, 16, kWhite)};
    case Edit::Cut: {  // the line is where it cuts
        std::vector<Shape> v = blade(5.5f, 13, kWhite);
        v.push_back(box(4.75f, 3, 1.5f, 26, kWhite));
        return v;
    }
    case Edit::CutAll: {  // two blades on one line: every track at once
        std::vector<Shape> v = blade(5.5f, 9, kWhite, 0.76f);
        const auto under = blade(5.5f, 18.5f, kWhite, 0.76f);
        v.insert(v.end(), under.begin(), under.end());
        v.push_back(box(4.75f, 2, 1.5f, 28, kWhite));
        return v;
    }
    case Edit::NoCut: {  // nothing here to cut
        std::vector<Shape> v{{{{8, 26.5f}, {25.5f, 5}, {27, 6.2f}, {9.5f, 27.7f}}, kCoral}};
        const auto under = blade(5.5f, 13, 0x8A8A8A);
        v.insert(v.end(), under.begin(), under.end());
        return v;
    }
    case Edit::SelectForward: return {arrow(6, 26, 12, kWhite), arrow(6, 26, 21, kWhite)};
    case Edit::SelectForwardTrack: return {arrow(6, 26, 16, kWhite)};
    case Edit::SelectBack: return {arrow(26, 6, 12, kWhite), arrow(26, 6, 21, kWhite)};
    case Edit::SelectBackTrack: return {arrow(26, 6, 16, kWhite)};
    case Edit::Copy: return {hand(8, 5, kWhite), box(20, 21.25f, 8, 1.5f, kAmber), box(23.25f, 18, 1.5f, 8, kAmber)};
    case Edit::Hold: return fist();
    case Edit::HoldNo: {
        constexpr float x = 21.5f, y = 21.5f;
        std::vector<Shape> v{{{{x - 3.9f, y - 2.7f}, {x - 2.7f, y - 3.9f}, {x + 3.9f, y + 2.7f}, {x + 2.7f, y + 3.9f}}, kEdge}, disc(x, y, 3.4f, kWhite), disc(x, y, 4.7f, kEdge), disc(x, y, 5.9f, kWhite)};
        const auto under = fist();
        v.insert(v.end(), under.begin(), under.end());
        return v;
    }
    case Edit::Number:  // a finger on it, and the two ways it goes
        return {{{{14, 6.4f}, {14.6f, 5.2f}, {15.8f, 4.7f}, {17, 5.2f}, {17.6f, 6.4f}, {17.6f, 13}, {19.2f, 12.6f}, {20.5f, 13.4f}, {21.8f, 13.4f}, {22.8f, 14.8f}, {22.8f, 19.4f}, {21.4f, 23},
                  {21.4f, 25.6f}, {13.8f, 25.6f}, {13.4f, 23.4f}, {10.8f, 19.8f}, {9.6f, 17.2f}, {10.5f, 16}, {12, 16.4f}, {14, 18.4f}}, kWhite},
                arrow(9.5f, 3, 9, kWhite), arrow(22, 28.5f, 9, kWhite)};
    case Edit::Rotate: return ring(kWhite);
    case Edit::Insert: return {hand(8, 5, kWhite), box(19, 18, 1.5f, 9, kAmber), arrow(22, 30, 22.5f, kAmber)};
    default: return {};  // the system's own pointer says it
    }
}
}  // namespace detail

// The pointers of a cutting room are larger than the arrow: the side of the cut they are on is read at a glance.
inline constexpr float kSize = 1.4f;
// A hand is not: it lies over what it holds, and a number is small.
inline float sizeOf(Edit e) { return e == Edit::Number ? 0.8f : e == Edit::Hold || e == Edit::HoldNo || e == Edit::Rotate ? 1.f : kSize; }

// The picture for an edit at `scale` (1 = 100 %, 45 px). Empty when the system's own pointer already says it.
inline Picture draw(Edit e, float scale) {
    const auto shapes = detail::shapes(e);
    Picture out;
    if (shapes.empty()) return out;
    scale = std::clamp(scale, 1.f, 8.f) * sizeOf(e);
    const int n = int(std::lround(32 * scale));
    out.width = out.height = n;
    const bool tip = e == Edit::Copy || e == Edit::Insert, blade = e == Edit::Cut || e == Edit::CutAll || e == Edit::NoCut;
    const bool holds = e == Edit::Hold || e == Edit::HoldNo;  // by the middle of the hand
    out.hotX = int(std::lround((tip ? 8 : blade ? 5.5f : holds ? 12.5f : e == Edit::Number ? 15.8f : 16) * scale));
    out.hotY = int(std::lround((tip ? 5 : holds ? 13 : e == Edit::Number ? 6 : 16) * scale));
    out.rgba.assign(std::size_t(n) * std::size_t(n) * 4, 0);
    constexpr int kSub = 4;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int s = 0; s < kSub * kSub; ++s) {
                const float px = (float(x) + (float(s % kSub) + 0.5f) / kSub) / scale, py = (float(y) + (float(s / kSub) + 0.5f) / kSub) / scale;
                std::int64_t colour = -1;
                for (const auto& shape : shapes)
                    if (detail::inside(shape.points, px, py)) { colour = shape.colour; break; }
                    // a dark line around every shape: it has to read on a light clip as well as on a dark track
                    else if (colour < 0 && detail::distance(shape.points, px, py) < 1.f) colour = detail::kEdge;
                if (colour < 0) continue;
                r += float((colour >> 16) & 255); g += float((colour >> 8) & 255); b += float(colour & 255); a += 1;
            }
            if (a <= 0) continue;
            std::uint8_t* d = &out.rgba[(std::size_t(y) * std::size_t(n) + std::size_t(x)) * 4];
            d[0] = std::uint8_t(std::lround(r / a)); d[1] = std::uint8_t(std::lround(g / a)); d[2] = std::uint8_t(std::lround(b / a));
            d[3] = std::uint8_t(std::lround(a * 255 / (kSub * kSub)));
        }
    return out;
}

}  // namespace pointer

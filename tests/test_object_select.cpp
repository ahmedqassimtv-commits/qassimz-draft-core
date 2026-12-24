// An object found from a rough line round it, corrected by hand, and followed; a drawn mask that keeps to what it covers.
#include <cmath>
#include <functional>
#include <random>

#include "qd/effects/ObjectSelect.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define OTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define OCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
struct Scene {
    Vec2 at{170, 120};
    float r = 50, turn = 0;
    bool in(float x, float y) const {  // a disk with a bar through it
        const float dx = x - at.x, dy = y - at.y, u = std::cos(turn) * dx + std::sin(turn) * dy, v = -std::sin(turn) * dx + std::cos(turn) * dy;
        return std::hypot(dx, dy) < r || (std::fabs(u) < 1.6f * r && std::fabs(v) < 0.3f * r);
    }
    Image picture() const {
        std::mt19937 g(5);
        std::normal_distribution<float> n(0, 0.03f);
        std::vector<float> grain(400 * 300);
        for (float& v : grain) v = n(g);
        Image i(320, 240);
        for (int y = 0; y < 240; ++y)
            for (int x = 0; x < 320; ++x) {
                const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                const bool o = in(px, py);
                const float dx = px - at.x, dy = py - at.y, u = std::cos(turn) * dx + std::sin(turn) * dy, v = -std::sin(turn) * dx + std::cos(turn) * dy;
                const float t = o ? 0.12f * std::sin(u * 0.35f) * std::cos(v * 0.3f) : 0.08f * std::sin(px * 0.21f + 1) * std::cos(py * 0.17f);
                const float k = grain[std::size_t(y * 400 + x)] * 0.5f + t;
                i.setPixel(x, y, {srgbToLinear(std::clamp((o ? 0.75f : 0.25f) + k, 0.f, 1.f)), srgbToLinear(std::clamp((o ? 0.45f : 0.4f) + k, 0.f, 1.f)), srgbToLinear(std::clamp((o ? 0.35f : 0.3f) + k, 0.f, 1.f)), 1});
            }
        return i;
    }
};
// How much two areas have in common: 1 when they are the same.
double same(const object::Matte& m, const Scene& s) {
    double both = 0, either = 0;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) {
            const bool a = m.at[std::size_t(y * m.w + x)] > 0.5f, b = s.in((float(x) + 0.5f) * 320 / float(m.w), (float(y) + 0.5f) * 240 / float(m.h));
            both += a && b, either += a || b;
        }
    return both / std::max(either, 1.0);
}
}  // namespace

OTEST(object_is_found_from_a_box_round_it) {
    const Scene s;
    const Image p = s.picture();
    OCHECK(same(object::find(p, 1, {{{70, 50}, {270, 190}}}), s) > 0.95);
    OCHECK(same(object::find(p, 1, {{{170, 110}}}), s) > 0.9);  // and from a click on it
    // A reduced picture and the full one's coordinates
    OCHECK(same(object::find(p, 2, {{{140, 100}, {540, 380}}}), s) > 0.95);
    OCHECK(object::find(p, 1, {}).empty());
}

OTEST(object_is_corrected_by_hand) {
    const Scene s;
    const Image p = s.picture();
    const auto all = object::find(p, 1, {{{70, 50}, {270, 190}}});
    const auto less = object::find(p, 1, {{{70, 50}, {170, 190}}, false}, all);
    const auto count = [](const object::Matte& m) { double n = 0; for (const float v : m.at) n += v; return n; };
    OCHECK(count(less) < 0.62 * count(all) && count(less) > 0.38 * count(all));
    const auto back = object::find(p, 1, {{{70, 50}, {175, 190}}, true}, less);
    OCHECK(same(back, s) > 0.93);
}

OTEST(object_outline_is_its_edge) {
    const Scene s;
    const auto m = object::find(s.picture(), 1, {{{70, 50}, {270, 190}}});
    const auto line = object::outline(m, 320, 240);
    OCHECK(line.outlines.size() == 1 && line.outlines[0].size() < 120);
    OCHECK(same(object::matteOf(line, 320, 240, 320), s) > 0.95);
    // something that reaches the edge of the picture still closes
    object::Matte half{8, 8, std::vector<float>(64, 1.f)};
    for (int i = 0; i < 64; ++i) half.at[std::size_t(i)] = i % 8 < 4;
    const auto h = object::matteOf(object::outline(half, 80, 80), 80, 80, 80);
    double sum = 0;
    for (const float v : h.at) sum += v;
    OCHECK(std::fabs(sum - 3200) < 200);
}

OTEST(object_is_followed_through_frames) {
    Scene s;
    Image was = s.picture();
    auto m = object::find(was, 1, {{{70, 50}, {270, 190}}});
    for (int f = 0; f < 6; ++f) {
        s.at = s.at + Vec2{4, 2};
        s.turn += 0.03f;
        const Image now = s.picture();
        m = object::follow(was, now, m, object::kFaster);
        was = now;
    }
    OCHECK(same(m, s) > 0.92);
}

OTEST(mask_follows_what_it_covers) {
    Scene s;
    mask::Shape shape = mask::ellipse(s.at, {60, 40});
    Image was = s.picture();
    for (int f = 0; f < 6; ++f) {
        s.at = s.at + Vec2{3, -2};
        const Image now = s.picture();
        const auto m = object::motion(was, now, shape, 1, object::Moves::PositionScaleRotation, object::kFaster);
        OCHECK(m.has_value());
        if (m) shape = mask::moved(shape, *m);
        was = now;
    }
    const Vec2 c = (shape.outlines[0][0].at + shape.outlines[0][2].at) * 0.5f;
    OCHECK((c - s.at).length() < 3);
    const Image flat(320, 240, {0.2f, 0.2f, 0.2f, 1});
    OCHECK(!object::motion(flat, flat, shape, 1, object::Moves::Position));
}

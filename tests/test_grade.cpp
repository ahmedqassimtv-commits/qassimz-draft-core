// Grading: each control does what its name says and nothing else, measured against colour science rather than against
// numbers copied from the code. The same sliders on the processor and on the graphics card give the same picture.
#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <vector>

#include "qd/color/Grade.h"
#include "qd/effects/PixelOps.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/Image.h"
#include "qd/image/ImageOps.h"

using namespace qd;
using grade::Rgb;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define GTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define GCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
bool near(double a, double b, double by = 1e-3) { return std::fabs(a - b) <= by; }
double luma(Rgb c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }
double hue(Rgb c) {
    const double hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), d = hi - lo;
    const double h = hi == c.r ? (c.g - c.b) / d : hi == c.g ? 2 + (c.b - c.r) / d : 4 + (c.r - c.g) / d;
    return h < 0 ? h + 6 : h;
}
Rgb with(grade::Basic b, Rgb c) {
    float p[16];
    grade::pack(b, p);
    return grade::basic(p, c);
}
// xy of a linear Rec.709 colour, and McCamy's colour temperature of it
std::pair<double, double> xy(double r, double g, double b) {
    const double X = 0.4123907993 * r + 0.3575843394 * g + 0.1804807884 * b, Y = 0.2126390059 * r + 0.7151686788 * g + 0.0721923154 * b, Z = 0.0193308187 * r + 0.1191947798 * g + 0.9505321522 * b;
    return {X / (X + Y + Z), Y / (X + Y + Z)};
}
double kelvin(std::pair<double, double> c) {
    const double n = (c.first - 0.3320) / (0.1858 - c.second);
    return ((449 * n + 3525) * n + 6823.3) * n + 5520.33;
}
const Rgb kSome[] = {{0.18f, 0.18f, 0.18f}, {0.6f, 0.3f, 0.2f}, {0.02f, 0.05f, 0.09f}, {0.9f, 0.85f, 0.4f}, {0.1f, 0.5f, 0.2f}, {0.001f, 0.002f, 0.0015f}, {1.6f, 1.2f, 0.9f}};
}  // namespace

GTEST(grade_at_rest_changes_nothing) {
    for (const Rgb c : kSome) {
        const Rgb o = with({}, c);
        GCHECK(near(o.r, c.r, 1e-6) && near(o.g, c.g, 1e-6) && near(o.b, c.b, 1e-6));
        const float none[9]{};
        const Rgb w = grade::balance(none, true, c);
        GCHECK(near(w.r, c.r, 1e-6) && near(w.g, c.g, 1e-6) && near(w.b, c.b, 1e-6));
    }
}

GTEST(grade_white_balance_is_an_adaptation) {
    // The black-body line is where the standard puts it: illuminant A is 2856 K at (0.4476, 0.4074).
    const auto a = grade::blackBody(2856);
    GCHECK(near(a[0], 0.4476, 0.001) && near(a[1], 0.4074, 0.001));
    // Halfway up, white has the temperature that is 70 mireds from daylight, and its luminance has not moved.
    for (const auto& [t, k] : {std::pair{50.0, 1e6 / (1e6 / 6504 + 70)}, std::pair{100.0, 1e6 / (1e6 / 6504 + 140)}}) {
        const auto m = grade::whiteBalance(t, 0);
        const double r = m[0] + m[1] + m[2], g = m[3] + m[4] + m[5], b = m[6] + m[7] + m[8];
        GCHECK(std::fabs(kelvin(xy(r, g, b)) / k - 1) < 0.03);
        GCHECK(near(0.2126390059 * r + 0.7151686788 * g + 0.0721923154 * b, 1, 1e-6) && r > 1 && b < 1);
    }
    // Tint keeps the temperature and takes green away.
    const auto m = grade::whiteBalance(0, 60);
    GCHECK(std::fabs(kelvin(xy(m[0] + m[1] + m[2], m[3] + m[4] + m[5], m[6] + m[7] + m[8])) / 6504 - 1) < 0.08 && m[3] + m[4] + m[5] < 1);
    // What was shifted comes back with the opposite settings, exactly.
    for (const auto& [t, n] : {std::pair{70.0, 0.0}, std::pair{40.0, -80.0}, std::pair{90.0, 55.0}, std::pair{0.0, 100.0}}) {
        const auto go = grade::whiteBalance(t, n), back = grade::whiteBalance(-t, -n);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                double v = 0;
                for (int k = 0; k < 3; ++k) v += back[std::size_t(i * 3 + k)] * go[std::size_t(k * 3 + j)];
                GCHECK(near(v, i == j, 1e-9));
            }
    }
}

GTEST(grade_exposure_is_in_stops) {
    for (const Rgb c : kSome) {
        const Rgb up = with({.exposure = 1}, c), down = with({.exposure = -2}, c);
        GCHECK(near(up.r, 2 * c.r, 1e-5) && near(up.b, 2 * c.b, 1e-5) && near(down.g, c.g / 4, 1e-5));
    }
}

GTEST(grade_tone_controls_keep_to_their_part) {
    const auto grey = [](grade::Basic b, float v) { return with(b, {v, v, v}).g; };
    for (const float c : {-100.f, -40.f, 40.f, 100.f}) GCHECK(near(grey({.contrast = c}, 0.18f), 0.18, 5e-4));  // mid grey is the pivot
    GCHECK(near(grey({.contrast = 100}, 1), 1) && near(grey({.contrast = 100}, 0), 0));                        // and nothing is clipped
    GCHECK(grey({.contrast = 60}, 0.5f) > 0.5f && grey({.contrast = 60}, 0.05f) < 0.05f && grey({.contrast = -60}, 0.5f) < 0.5f);
    for (const float v : {-100.f, 100.f}) {
        GCHECK(near(grey({.highlights = v}, 0.1f), 0.1, 2e-4) && near(grey({.shadows = v}, 0.3f), 0.3, 2e-3) && near(grey({.whites = v}, 0.3f), 0.3, 2e-4));
        GCHECK(near(grey({.blacks = v}, 0.25f), 0.25, 1e-3) && near(grey({.shadows = v}, 0), 0));
    }
    GCHECK(grey({.highlights = -100}, 0.9f) < 0.45f && near(grey({.highlights = 100}, 1), 1) && grey({.highlights = 100}, 0.35f) > 0.42f);
    GCHECK(grey({.shadows = 100}, 0.01f) > 0.024f && grey({.whites = 100}, 1) > 1.5f && grey({.blacks = 100}, 0) > 0.005f && grey({.blacks = -100}, 0.004f) < 1e-6f);
    // Whatever the settings, a lighter grey never comes out darker.
    bool rises = true;
    for (int s = 0; s < 243; ++s) {
        const auto at = [&](int k) { return float((s / int(std::pow(3, k))) % 3 - 1) * 100; };
        const grade::Basic b{.contrast = at(0), .highlights = at(1), .shadows = at(2), .whites = at(3), .blacks = at(4)};
        float last = -1;
        for (double x = -14; x < 3; x += 0.02) {
            const float v = grey(b, float(0.18 * std::exp2(x)));
            rises = rises && v >= last - 1e-5f;
            last = v;
        }
    }
    GCHECK(rises);
}

GTEST(grade_light_does_not_change_colour_and_colour_does_not_change_light) {
    for (const Rgb c : kSome) {
        if (c.r == c.g && c.g == c.b) continue;
        for (const grade::Basic& b : {grade::Basic{.contrast = 70}, grade::Basic{.contrast = -50}, grade::Basic{.highlights = -80, .shadows = 60}, grade::Basic{.whites = -60}, grade::Basic{.exposure = 1.3f}})
            GCHECK(near(hue(with(b, c)), hue(c), 0.01));
        for (const grade::Basic& b : {grade::Basic{.saturation = 40}, grade::Basic{.saturation = 115}, grade::Basic{.vibrance = -70}, grade::Basic{.temperature = 0, .saturation = 0}})
            GCHECK(near(luma(with(b, c)) / luma(c), 1, 2e-3));
        const float tints[9] = {40, -20, -20, -30, 10, 20, 60, 0, -60};
        GCHECK(near(luma(grade::balance(tints, true, c)) / luma(c), 1, 1e-3));
    }
    const Rgb none = with({.saturation = 0}, {0.6f, 0.3f, 0.2f});
    GCHECK(near(none.r, none.g, 1e-6) && near(none.g, none.b, 1e-6));
    // Vibrance: pale colours gain more than strong ones, and skin half of what it would.
    const auto gain = [](Rgb c) { const Rgb o = with({.vibrance = 80}, c); return (o.r - luma(o)) / (c.r - luma(c)); };
    GCHECK(gain({0.5f, 0.42f, 0.45f}) > gain({0.5f, 0.05f, 0.08f}) + 0.3 && gain({0.5f, 0.45f, 0.45f}) > 1.6 && gain({0.5f, 0.44f, 0.4f}) < 1.5);
}

GTEST(grade_wheels_reach_only_their_tones) {
    const auto tinted = [](int zone, float v) {
        float t[9]{};
        t[zone * 3] = 100;
        const Rgb o = grade::balance(t, true, {v, v, v});
        return o.r / o.b;
    };
    GCHECK(tinted(0, 0.008f) > 1.4 && near(tinted(0, 0.4f), 1) && near(tinted(2, 0.1f), 1) && tinted(2, 0.95f) > 1.4 && tinted(1, 0.18f) > 1.4);
}

GTEST(grade_is_the_same_on_the_processor_and_the_graphics_card) {
    const gpu::DevicePtr dev = gpu::createDevice();
    if (!dev) return;  // no Vulkan here: the build with it checks this
    Image in(64, 64);
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> stops(-9, 1.5f), tint(0.3f, 1), alpha(0.2f, 1);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const float v = std::exp2(stops(rng)), a = alpha(rng);
            float* px = in.row(y) + x * 4;
            px[0] = v * tint(rng) * a, px[1] = v * tint(rng) * a, px[2] = v * tint(rng) * a, px[3] = a;
        }
    std::uniform_real_distribution<float> any(-100, 100);
    for (int round = 0; round < 24; ++round) {
        float p[16]{};
        const int op = 17 + round % 3;
        if (op == 17) grade::pack({any(rng), any(rng), any(rng) / 50, any(rng), any(rng), any(rng), any(rng), any(rng), 100 + any(rng), any(rng)}, p);
        else for (int i = 0; i < 9; ++i) p[i] = any(rng);
        if (op == 18) p[9] = float(round & 1);
        Image cpu = in;
        fx::applyPixelOp(cpu, op, p, {});
        auto tex = dev->upload(in);
        dev->pixelOp(*tex, op, p, {});
        const Image gpu = dev->download(*tex);
        float worst = 0;
        for (int y = 0; y < 64; ++y)
            for (int i = 0; i < 256; ++i) worst = std::max(worst, std::fabs(cpu.row(y)[i] - gpu.row(y)[i]) / std::max(0.05f, std::fabs(cpu.row(y)[i])));
        GCHECK(worst < 0.004f);
    }
}

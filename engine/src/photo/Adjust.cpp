#include "qd/photo/Adjust.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace qd::photo {
namespace {

using Extra = AdjustType::Extra;

const std::vector<AdjustType>& types() {
    static const std::vector<AdjustType> all{
        {"brightness", "Brightness/Contrast", "brightness", {{"brightness", "Brightness", -150, 150, 0, ""}, {"contrast", "Contrast", -100, 100, 0, ""}, {"legacy", "Use Legacy", 0, 1, 0, "on"}}},
        {"levels", "Levels", "levels", {{"black", "Shadows", 0, 253, 0, ""}, {"gamma", "Midtones", 0.1, 9.99, 1, ""}, {"white", "Highlights", 2, 255, 255, ""}, {"outBlack", "Output black", 0, 255, 0, ""}, {"outWhite", "Output white", 0, 255, 255, ""},
            {"red.black", "Shadows", 0, 253, 0, "", "red"}, {"red.gamma", "Midtones", 0.1, 9.99, 1, "", "red"}, {"red.white", "Highlights", 2, 255, 255, "", "red"}, {"red.outBlack", "Output black", 0, 255, 0, "", "red"}, {"red.outWhite", "Output white", 0, 255, 255, "", "red"},
            {"green.black", "Shadows", 0, 253, 0, "", "green"}, {"green.gamma", "Midtones", 0.1, 9.99, 1, "", "green"}, {"green.white", "Highlights", 2, 255, 255, "", "green"}, {"green.outBlack", "Output black", 0, 255, 0, "", "green"}, {"green.outWhite", "Output white", 0, 255, 255, "", "green"},
            {"blue.black", "Shadows", 0, 253, 0, "", "blue"}, {"blue.gamma", "Midtones", 0.1, 9.99, 1, "", "blue"}, {"blue.white", "Highlights", 2, 255, 255, "", "blue"}, {"blue.outBlack", "Output black", 0, 255, 0, "", "blue"}, {"blue.outWhite", "Output white", 0, 255, 255, "", "blue"}}},
        {"curves", "Curves", "curves", {}, Extra::Curve},
        {"exposure", "Exposure", "exposure", {{"exposure", "Exposure", -20, 20, 0, ""}, {"offset", "Offset", -0.5, 0.5, 0, ""}, {"gamma", "Gamma", 0.1, 9.99, 1, ""}}},
        {"vibrance", "Vibrance", "vibrance", {{"vibrance", "Vibrance", -100, 100, 0, ""}, {"saturation", "Saturation", -100, 100, 0, ""}}},
        {"hue", "Hue/Saturation", "hue", {{"hue", "Hue", -180, 180, 0, "\u00B0"}, {"saturation", "Saturation", -100, 100, 0, ""}, {"lightness", "Lightness", -100, 100, 0, ""}, {"colorize", "Colorize", 0, 1, 0, "on"}}},
        {"balance", "Color Balance", "balance", {{"red", "Cyan to red", -100, 100, 0, ""}, {"green", "Magenta to green", -100, 100, 0, ""}, {"blue", "Yellow to blue", -100, 100, 0, ""}}},
        {"bw", "Black & White", "bw", {{"reds", "Reds", -200, 300, 40, "%"}, {"yellows", "Yellows", -200, 300, 60, "%"}, {"greens", "Greens", -200, 300, 40, "%"}, {"cyans", "Cyans", -200, 300, 60, "%"}, {"blues", "Blues", -200, 300, 20, "%"}, {"magentas", "Magentas", -200, 300, 80, "%"}}},
        {"filter", "Photo Filter", "photo-filter", {{"density", "Density", 1, 100, 25, "%"}}, Extra::OneColour},
        {"invert", "Invert", "invert", {}},
        {"posterize", "Posterize", "posterize", {{"levels", "Levels", 2, 255, 4, ""}}},
        {"threshold", "Threshold", "threshold", {{"level", "Threshold level", 1, 255, 128, ""}}},
        {"gradientMap", "Gradient Map", "gradient-map", {}, Extra::TwoColours},
    };
    return all;
}

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float grey(float r, float g, float b) { return 0.299f * r + 0.587f * g + 0.114f * b; }

struct Hsl { float h, s, l; };
Hsl toHsl(float r, float g, float b) {
    const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), l = (hi + lo) / 2, d = hi - lo;
    if (d <= 0.0f) return {0, 0, l};
    const float s = d / std::max(1e-6f, 1.0f - std::fabs(2 * l - 1));
    const float h = hi == r ? std::fmod((g - b) / d + 6.0f, 6.0f) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    return {h * 60, std::min(1.0f, s), l};
}
void fromHsl(Hsl c, float& r, float& g, float& b) {
    const float chroma = (1 - std::fabs(2 * c.l - 1)) * c.s, k = c.h / 60, x = chroma * (1 - std::fabs(std::fmod(k, 2.0f) - 1)), m = c.l - chroma / 2;
    const int side = static_cast<int>(k) % 6;
    constexpr int order[6][3] = {{0, 1, 2}, {1, 0, 2}, {2, 0, 1}, {2, 1, 0}, {1, 2, 0}, {0, 2, 1}};
    const float v[3] = {chroma + m, x + m, m};
    r = v[order[side][0]];
    g = v[order[side][1]];
    b = v[order[side][2]];
}
std::array<float, 3> unit(const std::array<uint8_t, 3>& c) { return {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f}; }

} // namespace

std::span<const AdjustType> adjustmentTypes() { return types(); }
const AdjustType* adjustmentType(std::string_view id) {
    const auto it = std::ranges::find(types(), id, &AdjustType::id);
    return it == types().end() ? nullptr : &*it;
}

double Adjustment::value(std::string_view name) const {
    for (const auto& [k, v] : values)
        if (k == name) return v;
    if (const AdjustType* t = adjustmentType(type))
        for (const AdjustValue& v : t->values)
            if (v.name == name) return v.start;
    return 0;
}

void Adjustment::set(std::string_view name, double v) {
    const AdjustType* t = adjustmentType(type);
    if (!t || !std::isfinite(v)) return;
    const auto spec = std::ranges::find(t->values, name, &AdjustValue::name);
    if (spec == t->values.end()) return;
    v = std::clamp(v, spec->min, spec->max);
    const auto it = std::ranges::find(values, name, [](const auto& p) { return std::string_view(p.first); });
    if (it != values.end()) it->second = v;
    else values.emplace_back(name, v);
}

float curveAt(std::span<const std::pair<float, float>> p, float v) {
    const size_t n = p.size();
    if (n == 0) return v;
    if (v <= p.front().first) return p.front().second;
    if (v >= p.back().first) return p.back().second;
    std::vector<float> m(n, 0.0f), u(n, 0.0f);
    for (size_t i = 1; i + 1 < n; ++i) {
        const float wide = std::max(1e-3f, p[i + 1].first - p[i - 1].first), before = std::max(1e-3f, p[i].first - p[i - 1].first), after = std::max(1e-3f, p[i + 1].first - p[i].first);
        const float s = before / wide, q = s * m[i - 1] + 2;
        m[i] = (s - 1) / q;
        u[i] = (6 * ((p[i + 1].second - p[i].second) / after - (p[i].second - p[i - 1].second) / before) / wide - s * u[i - 1]) / q;
    }
    for (size_t i = n - 1; i-- > 0;) m[i] = m[i] * m[i + 1] + u[i];
    size_t k = 1;
    while (k + 1 < n && p[k].first < v) ++k;
    const float h = std::max(1e-3f, p[k].first - p[k - 1].first), a = (p[k].first - v) / h, b = 1 - a;
    return a * p[k - 1].second + b * p[k].second + ((a * a * a - a) * m[k - 1] + (b * b * b - b) * m[k]) * h * h / 6;
}

Adjuster::Adjuster(const Adjustment& a) {
    const auto num = [&](std::string_view n) { return static_cast<float>(a.value(n)); };
    const auto table = [&](auto&& f) {
        m_way = Way::Table;
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i <= 1024; ++i) m_table[static_cast<size_t>(c)][static_cast<size_t>(i)] = clamp01(f(c, static_cast<float>(i) / 1024.0f));
    };
    if (a.type == "brightness") {
        const float g = std::exp2(-num("brightness") / 100), k = num("contrast") / 100;
        if (num("legacy") >= 0.5f) {
            // The old way: everything moves by the same amount, then spreads from the middle.
            const float add = num("brightness") / 255, slope = k >= 1 ? 1000.0f : k > 0 ? 1 / (1 - k) : 1 + k;
            table([&](int, float v) { return (v + add - 0.5f) * slope + 0.5f; });
        } else if (g != 1.0f || k != 0.0f)
            table([&](int, float v) {
                v = std::pow(v, g);
                return k >= 0 ? v + (v * v * (3 - 2 * v) - v) * k * 1.4f : 0.5f + (v - 0.5f) * (1 + k);
            });
    } else if (a.type == "levels") {
        struct Level { float lo, hi, g, o0, o1; };
        const auto read = [&](const std::string& of) {
            const float lo = num(of + "black");
            return Level{lo, std::max(lo + 1, num(of + "white")), 1 / num(of + "gamma"), num(of + "outBlack"), num(of + "outWhite")};
        };
        const auto run = [](const Level& l, float v) { return (l.o0 + std::pow(clamp01((v * 255 - l.lo) / (l.hi - l.lo)), l.g) * (l.o1 - l.o0)) / 255; };
        const Level all = read(""), one[3] = {read("red."), read("green."), read("blue.")};
        table([&](int c, float v) { return run(all, run(one[c], v)); });
    } else if (a.type == "curves") {
        const auto run = [](const Adjustment::Points& p, float v) { return p.size() < 2 ? v : std::clamp(curveAt(p, v), 0.0f, 255.0f); };
        table([&](int c, float v) { return run(a.points, run(a.single[static_cast<size_t>(c)], v * 255)) / 255; });
    } else if (a.type == "exposure") {
        const float k = std::exp2(num("exposure")), o = num("offset"), g = 1 / num("gamma");
        table([&](int, float v) { return std::pow(std::max(0.0f, std::pow(v, 2.2f) * k + o), g / 2.2f); });
    } else if (a.type == "balance") {
        const float d[3] = {num("red"), num("green"), num("blue")};
        table([&](int c, float v) { return v + d[c] / 100 * 0.4f * (1 - (2 * v - 1) * (2 * v - 1)); });
    } else if (a.type == "invert") {
        table([](int, float v) { return 1 - v; });
    } else if (a.type == "posterize") {
        m_way = Way::Table;
        const float n = std::round(num("levels"));
        // The table is made on whole 8-bit values so a step falls where the document's own values fall.
        for (auto& t : m_table)
            for (int i = 0; i <= 1024; ++i) t[static_cast<size_t>(i)] = std::min(n - 1, std::floor(std::round(static_cast<float>(i) * 255 / 1024) / 255 * n)) / (n - 1);
    } else if (a.type == "vibrance") {
        m_way = Way::Vibrance;
        m_n = {num("vibrance") / 100, num("saturation") / 100};
    } else if (a.type == "hue") {
        m_way = Way::Hue;
        m_n = {num("hue"), num("saturation") / 100, num("lightness") / 100, num("colorize")};
    } else if (a.type == "bw") {
        m_way = Way::BlackWhite;
        m_n = {num("reds") / 100, num("yellows") / 100, num("greens") / 100, num("cyans") / 100, num("blues") / 100, num("magentas") / 100};
    } else if (a.type == "filter") {
        m_way = Way::Filter;
        m_n = {num("density") / 100};
        m_a = unit(a.light);
    } else if (a.type == "threshold") {
        m_way = Way::Threshold;
        m_n = {(num("level") - 0.5f) / 255};
    } else if (a.type == "gradientMap") {
        m_way = Way::Map;
        m_a = unit(a.dark);
        m_b = unit(a.light);
    }
}

Adjuster::Adjuster(const std::array<float, 256>& curve) : m_way(Way::Table) {
    for (auto& t : m_table)
        for (size_t i = 0; i <= 1024; ++i) {
            const float at = static_cast<float>(i) * 255 / 1024;
            const auto k = std::min<size_t>(254, static_cast<size_t>(at));
            t[i] = clamp01(curve[k] + (curve[k + 1] - curve[k]) * (at - static_cast<float>(k)));
        }
}

float Adjuster::look(int channel, float v) const noexcept {
    const auto& t = m_table[static_cast<size_t>(channel)];
    const float at = clamp01(v) * 1024;
    const auto i = static_cast<size_t>(at);
    return i >= 1024 ? t[1024] : t[i] + (t[i + 1] - t[i]) * (at - static_cast<float>(i));
}

void Adjuster::apply(float& r, float& g, float& b) const noexcept {
    switch (m_way) {
        case Way::Nothing: return;
        case Way::Table:
            r = look(0, r);
            g = look(1, g);
            b = look(2, b);
            return;
        case Way::Vibrance: {
            const float y = grey(r, g, b), sat = std::max({r, g, b}) - std::min({r, g, b}), k = (1 + m_n[1]) * (1 + m_n[0] * (1 - sat));
            r = clamp01(y + (r - y) * k);
            g = clamp01(y + (g - y) * k);
            b = clamp01(y + (b - y) * k);
            return;
        }
        case Way::Hue: {
            Hsl c = toHsl(r, g, b);
            if (m_n[3] >= 0.5f) {
                c.h = std::fmod(m_n[0] + 360, 360.0f);
                c.s = clamp01(0.25f + m_n[1] / 1.34f);
            } else {
                c.h = std::fmod(c.h + m_n[0] + 360, 360.0f);
                c.s = clamp01(m_n[1] > 0 ? c.s / std::max(0.01f, 1 - m_n[1]) : c.s * (1 + m_n[1]));
            }
            c.l = clamp01(m_n[2] > 0 ? c.l + (1 - c.l) * m_n[2] : c.l * (1 + m_n[2]));
            fromHsl(c, r, g, b);
            return;
        }
        case Way::BlackWhite: {
            const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), mid = r + g + b - hi - lo;
            const float one = hi == r ? m_n[0] : hi == g ? m_n[2] : m_n[4];
            const float two = lo == b ? m_n[1] : lo == r ? m_n[3] : m_n[5];
            r = g = b = clamp01(lo + (hi - mid) * one + (mid - lo) * two);
            return;
        }
        case Way::Filter: {
            const float k = m_n[0], y = grey(r, g, b);
            r *= 1 - k + k * m_a[0];
            g *= 1 - k + k * m_a[1];
            b *= 1 - k + k * m_a[2];
            const float back = y - grey(r, g, b);
            r = clamp01(r + back);
            g = clamp01(g + back);
            b = clamp01(b + back);
            return;
        }
        case Way::Threshold: r = g = b = grey(r, g, b) >= m_n[0] ? 1.0f : 0.0f; return;
        case Way::Map: {
            const float v = grey(r, g, b);
            r = m_a[0] + (m_b[0] - m_a[0]) * v;
            g = m_a[1] + (m_b[1] - m_a[1]) * v;
            b = m_a[2] + (m_b[2] - m_a[2]) * v;
            return;
        }
    }
}

void Adjuster::apply(std::span<uint8_t> rgba) const noexcept {
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        float c[3] = {rgba[i] / 255.0f, rgba[i + 1] / 255.0f, rgba[i + 2] / 255.0f};
        apply(c[0], c[1], c[2]);
        for (size_t k = 0; k < 3; ++k) rgba[i + k] = static_cast<uint8_t>(clamp01(c[k]) * 255.0f + 0.5f);
    }
}

} // namespace qd::photo

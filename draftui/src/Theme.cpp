// DraftUI - themes and sizes from md_tokens.json (see Theme.h).
#include "draftui/Assets.h"
#include "draftui/Theme.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>

#include "qd/core/Json.h"

namespace draftui {
namespace {
// The design's amber accents (C-Button board) and the token each one stands for.
struct Accent {
    Color amber;
    const char* token;
};
constexpr Accent kAccents[] = {
    {rgb(0xF0A34A), "accent-background-color-default"},
    {rgb(0xF5B366), "accent-background-color-hover"},
    {rgb(0xD98D35), "accent-background-color-down"},
};
}  // namespace

Color parseHexColor(std::string_view s, bool* ok) {
    if (ok) *ok = false;
    if (s.empty() || s[0] != '#' || (s.size() != 7 && s.size() != 9)) return {0};
    std::uint32_t v = 0;
    const auto [p, ec] = std::from_chars(s.data() + 1, s.data() + s.size(), v, 16);
    if (ec != std::errc() || p != s.data() + s.size()) return {0};
    if (ok) *ok = true;
    return s.size() == 7 ? Color{(v << 8) | 0xFFu} : Color{v};
}

qd::Result<ThemeTokens> ThemeTokens::load(const std::string& path) {
    const auto text = assets::readText(path);
    if (!text) return qd::makeError("draftui: no tokens file at " + path);
    auto parsed = qd::Json::parse(*text);
    if (!parsed) return qd::makeError("draftui: the tokens file does not parse: " + parsed.error().message);
    const qd::Json& j = parsed.value();
    ThemeTokens t;
    if (j.at("themes").isObject())
        for (const auto& [name, tokens] : j.at("themes").asObject()) {
            auto& out = t.m_themes[name];
            if (!tokens.isObject()) continue;
            for (const auto& [token, value] : tokens.asObject()) {
                bool ok = false;
                const Color c = value.isString() ? parseHexColor(value.asString(), &ok) : Color{0};
                if (ok) out[token] = c;
            }
        }
    if (j.at("metrics").isObject())
        for (const auto& [section, tokens] : j.at("metrics").asObject()) {
            if (!tokens.isObject()) continue;
            auto& out = t.m_metrics[section];
            for (const auto& [token, value] : tokens.asObject())
                if (value.isString()) out[token] = value.asString();
                else if (value.isNumber()) out[token] = std::to_string(value.asNumber());
        }
    if (!t.m_themes.count("dark")) return qd::makeError("draftui: the tokens file has no dark theme");
    // The amber theme: the dark greys with the design's amber accents (and dark text on them).
    auto amber = t.m_themes["dark"];
    for (const Accent& a : kAccents) amber[a.token] = a.amber;
    amber["on-accent-text-color"] = rgb(0x1C1206);
    t.m_themes["amber"] = std::move(amber);
    t.m_themes["dark"]["on-accent-text-color"] = rgb(0xFFFFFF);
    if (t.m_themes.count("light")) t.m_themes["light"]["on-accent-text-color"] = rgb(0xFFFFFF);
    return t;
}

std::vector<std::string> ThemeTokens::themes() const {
    std::vector<std::string> out{"amber"};
    for (const auto& [name, _] : m_themes)
        if (name != "amber") out.push_back(name);
    return out;
}

bool ThemeTokens::hasTheme(std::string_view theme) const { return m_themes.find(theme == kDarkest ? "dark" : theme) != m_themes.end(); }

Color ThemeTokens::color(std::string_view theme, std::string_view token, Color fallback) const {
    const auto t = m_themes.find(theme == kDarkest ? "dark" : theme);
    if (t == m_themes.end()) return fallback;
    const auto c = t->second.find(token);
    return c == t->second.end() ? fallback : c->second;
}

float ThemeTokens::px(std::string_view section, std::string_view token, float fallback) const {
    const auto s = m_metrics.find(section);
    if (s == m_metrics.end()) return fallback;
    const auto v = s->second.find(token);
    if (v == s->second.end()) return fallback;
    float out = fallback;
    const std::string& text = v->second;
    std::from_chars(text.data(), text.data() + text.size(), out);
    return out;
}

std::function<Color(Color)> ThemeTokens::boardColors(std::string_view theme, std::string_view accent) const {
    if (theme == "amber" || !hasTheme(theme)) return {};
    if (theme == kDarkest)
        return [dark = boardColors("dark", accent)](Color c) {
            const Color as = dark(c);
            const int top = std::max({as.r(), as.g(), as.b()}), low = std::min({as.r(), as.g(), as.b()});
            if (as.a() < 0xFF || top - low > 8 || top >= 0x50) return as;
            const auto down = [top](std::uint8_t v) { return std::uint32_t(std::lround(v * (0.55 + 0.45 * top / 80.0))); };
            return Color{(down(as.r()) << 24) | (down(as.g()) << 16) | (down(as.b()) << 8) | 0xFFu};
        };
    // Each opaque colour of the dark theme -> the token holding it; the grey ramp first (color-gray-*), so a grey
    // moves to the same step of the target theme's ramp.
    std::map<std::uint32_t, std::string> tokenOf;
    const auto& dark = m_themes.at("dark");
    for (const auto& [token, c] : dark)
        if (c.a() == 0xFF && token.rfind("color-gray-", 0) == 0) tokenOf.emplace(c.rgba, token);
    for (const auto& [token, c] : dark)
        if (c.a() == 0xFF) tokenOf.emplace(c.rgba, token);
    // The boards' amber is the default accent and stays as it is; the token accent replaces it.
    // So do the words on it: the token's white is for the token's blue, and on amber nobody can read it.
    if (accent != "amber") {
        for (const Accent& a : kAccents) tokenOf[a.amber.rgba] = a.token;
        tokenOf[rgb(0x1C1206).rgba] = "on-accent-text-color";
    }
    std::map<std::uint32_t, Color> map;
    for (const auto& [rgbaKey, token] : tokenOf) map[rgbaKey] = color(theme, token, Color{rgbaKey});
    // The grey ramp, dark value -> target value, for greys the file does not name (#1E1E1E between gray-50 and
    // gray-100): placed at the same fraction between the two nearest steps.
    std::vector<std::pair<float, Color>> ramp;
    for (const auto& [token, c] : dark)
        if (token.rfind("color-gray-", 0) == 0 && c.a() == 0xFF && c.r() == c.g() && c.g() == c.b())
            ramp.push_back({float(c.r()), color(theme, token, c)});
    std::sort(ramp.begin(), ramp.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const bool light = theme == "light";
    return [map = std::move(map), ramp = std::move(ramp), light](Color c) -> Color {
        const Color opaque{c.rgba | 0xFFu};
        if (const auto it = map.find(opaque.rgba); it != map.end()) return {(it->second.rgba & 0xFFFFFF00u) | c.a()};
        if (c.r() == c.g() && c.g() == c.b() && ramp.size() >= 2) {
            const float v = float(c.r());
            std::size_t i = 1;
            while (i + 1 < ramp.size() && ramp[i].first < v) ++i;
            const auto& [v0, c0] = ramp[i - 1];
            const auto& [v1, c1] = ramp[i];
            const float t = v1 > v0 ? std::clamp((v - v0) / (v1 - v0), 0.0f, 1.0f) : 0.0f;
            auto mix = [t](int a, int b) { return std::uint32_t(std::lround(float(a) + (float(b) - float(a)) * t)) & 0xFFu; };
            return {(mix(c0.r(), c1.r()) << 24) | (mix(c0.g(), c1.g()) << 16) | (mix(c0.b(), c1.b()) << 8) | c.a()};
        }
        // Translucent white (dividers, hovers) becomes translucent black on a light theme.
        if (light && c.a() < 0xFF && c.r() > 0xF0 && c.g() > 0xF0 && c.b() > 0xF0) return {c.a()};
        return c;
    };
}

std::function<Color(Color)> adjusted(std::function<Color(Color)> colors, const Adjust& how, bool light) {
    if (!how.any()) return colors;
    return [colors = std::move(colors), how, light](Color c) {
        const Color as = colors ? colors(c) : c;
        const int top = std::max({as.r(), as.g(), as.b()}), low = std::min({as.r(), as.g(), as.b()});
        const auto each = [&as](auto&& f) {
            const auto one = [&f](std::uint8_t v) { return std::uint32_t(std::lround(std::clamp(f(float(v)), 0.f, 255.f))); };
            return Color{(one(as.r()) << 24) | (one(as.g()) << 16) | (one(as.b()) << 8) | as.a()};
        };
        const Color opaque{c.rgba | 0xFFu};
        if (std::any_of(std::begin(kAccents), std::end(kAccents), [opaque](const Accent& a) { return a.amber == opaque; })) {
            const float k = 1 + (how.controls - Adjust::kControls) * 0.7f;
            return k == 1 ? as : each([k](float v) { return v * k; });
        }
        if (top - low > 8 || as.a() < 0xFF) return as;  // a colour of its own, or a veil over what is under it
        const float v = float(top);
        const bool surface = light ? low >= 0xD0 : top < 0x60;
        if (surface) {
            // The deep ones move less when it gets darker, so that black stays black and the steps between them stay.
            const float b = how.brightness - Adjust::kBrightness;
            float to = v;
            if (light) to = b < 0 ? v + b / Adjust::kBrightness * 40 : v + (255 - v) * b / (1 - Adjust::kBrightness);
            else to = b < 0 ? v * (1 + b / Adjust::kBrightness * 0.45f * (1 - v / 160)) : v + b / (1 - Adjust::kBrightness) * 46;
            if (how.contrast && !light && top >= 0x34) to += 26;  // the lines round things
            return each([d = to - v](float x) { return x + d; });
        }
        if (!how.contrast) return as;
        return light ? each([](float x) { return x * 0.55f; }) : each([](float x) { return x + (255 - x) * 0.45f; });
    };
}

}  // namespace draftui

#pragma once
// DraftUI - the design tokens file (md_tokens.json, desktop medium) as the source of every size and colour, the way
// Adobe's interface works: one set of sizes, several colour themes.
//   - Sizes: metrics (spacing, sizing, radii, borders, typography) read by name.
//   - Themes: "amber" (the FilmDraft Pro 2027 design: amber accent on the dark greys), "dark" (the file's dark theme,
//     blue accent) and "light" (the file's light theme). Only colours differ between them.
// The design boards are drawn in the amber theme; boardColors(theme) maps each of their colours to the token that
// holds it (the greys to the same step of the theme's grey ramp, the amber accents to the accent tokens), so a
// board shows in any theme without being drawn again.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "draftui/Tokens.h"
#include "qd/core/Result.h"

namespace draftui {

// The dark theme with its grounds taken further down, for a dark room; what is written and what is coloured stays. It is
// worked out and not in the file, so themes() does not list it.
inline constexpr std::string_view kDarkest = "darkest";

class ThemeTokens {
public:
    // Reads md_tokens.json. Uses qd::Json (the program or test links its implementation).
    static qd::Result<ThemeTokens> load(const std::string& path);

    std::vector<std::string> themes() const;  // "amber" first, then the file's own
    bool hasTheme(std::string_view theme) const;
    // A colour token of a theme ("amber" answers from "dark" with the amber accents), or `fallback`.
    Color color(std::string_view theme, std::string_view token, Color fallback = {0}) const;
    // A size token in px from a metrics section ("spacing", "sizing", "radii", "borders"), or `fallback`.
    float px(std::string_view section, std::string_view token, float fallback) const;
    // Colour map for the design boards in `theme` (identity for "amber"). `accent` says what the boards' amber
    // accent becomes: "amber" keeps the boards' own #F0A34A, "blue" (or any other name) maps it to the theme's
    // accent tokens, which is what the program used to do for every theme.
    std::function<Color(Color)> boardColors(std::string_view theme, std::string_view accent = "blue") const;

private:
    std::map<std::string, std::map<std::string, Color, std::less<>>, std::less<>> m_themes;
    std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> m_metrics;
};

// What a person changes about a theme with the sliders of Preferences > Appearance: how light its surfaces are, how
// strong its accent is, and words that stand further out of their ground. The defaults change nothing.
struct Adjust {
    static constexpr float kBrightness = 0.2f, kControls = 0.62f;
    float brightness = kBrightness, controls = kControls;  // 0..1
    bool contrast = false;
    bool any() const { return brightness != kBrightness || controls != kControls || contrast; }
};
std::function<Color(Color)> adjusted(std::function<Color(Color)> colors, const Adjust& how, bool light);

// "#RRGGBB" / "#RRGGBBAA" -> Color; `ok` false when it is not a colour.
Color parseHexColor(std::string_view s, bool* ok = nullptr);

}  // namespace draftui

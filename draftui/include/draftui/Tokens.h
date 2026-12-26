#pragma once
// DraftUI - the design tokens of FilmDraft Pro 2027 (docs: FilmDraft Pro 2027 UI handoff, "Colours, fonts and
// sizes"). Every colour, font and size a DraftUI component draws comes from here; components never spell a value.
// Sizes are design pixels at 100 % scale (96 DPI); Scale.h turns them into device pixels.
#include <span>
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace draftui {

// 0xRRGGBBAA, as the handoff writes colours (#FFFFFF14 = white at alpha 0x14).
struct Color {
    std::uint32_t rgba = 0x000000FF;
    constexpr std::uint8_t r() const { return std::uint8_t(rgba >> 24); }
    constexpr std::uint8_t g() const { return std::uint8_t(rgba >> 16); }
    constexpr std::uint8_t b() const { return std::uint8_t(rgba >> 8); }
    constexpr std::uint8_t a() const { return std::uint8_t(rgba); }
    friend constexpr bool operator==(Color, Color) = default;
};
constexpr Color rgb(std::uint32_t hex) { return {(hex << 8) | 0xFFu}; }
constexpr Color rgba(std::uint32_t hex) { return {hex}; }

enum class Theme { Dark, Light };

struct Palette {
    Color pasteboard, bar, panel, raised, control, controlHover, border;
    Color text, textStrong, textMuted, textFaint;
    Color accent, onAccent, panelShortcut, modifier, positive, warning, negative, negativeAlt;
};

// Dark is the default theme; Light follows the handoff's light table (C-TokensLight) where it differs.
constexpr Palette kDark{
    rgb(0x111111), rgb(0x1B1B1B), rgb(0x1E1E1E), rgb(0x222222), rgb(0x2C2C2C), rgb(0x3A3A3A), rgba(0xFFFFFF14),
    rgb(0xDBDBDB), rgb(0xF2F2F2), rgb(0xAFAFAF), rgb(0x8A8A8A),
    rgb(0xF0A34A), rgb(0x1C1206), rgb(0x2EC4B0), rgb(0x8067FF), rgb(0x099D59), rgb(0xE8C23A), rgb(0xDF3422),
    rgb(0xE5484D)};

// Clip label colours: the clip body and the ~50 % darker shade its waveform is drawn in. They do not change with
// the theme. The names and colours are the person's to change (Preferences > Labels), so these are what they start from.
struct LabelStart {
    std::string_view name;
    Color clip, wave;
};
inline constexpr LabelStart kLabelStarts[] = {
    {"Violet", rgb(0x7A6FD8), rgb(0x3D3592)},   {"Lavender", rgb(0x9A7FD6), rgb(0x4D3884)},
    {"Caribbean", rgb(0x1F9E78), rgb(0x0A5640)}, {"Cerulean", rgb(0x2F86CF), rgb(0x164873)},
    {"Forest", rgb(0x4D8A3A), rgb(0x264A1B)},    {"Mango", rgb(0xE8A13F), rgb(0x7A4E10)},
    {"Rose", rgb(0xC9567E), rgb(0x6E2340)},      {"Iris", rgb(0x5A5A5A), rgb(0x3A3A3A)},
    {"Sand", rgb(0xC8B27A), rgb(0x6B5B2F)},
    {"Teal", rgb(0x2BA6A6), rgb(0x0F5757)},
    {"Sky", rgb(0x6FB3E0), rgb(0x2F5F80)},
    {"Navy", rgb(0x3F56B0), rgb(0x1D2A60)},
    {"Plum", rgb(0x93489B), rgb(0x4A1F50)},
    {"Brick", rgb(0xC4553B), rgb(0x6A2718)},
    {"Olive", rgb(0x8E9A38), rgb(0x484F16)},
    {"Slate", rgb(0x71808F), rgb(0x384350)},
};
struct LabelColor {
    std::string name;
    Color clip, wave;
};
// The labels as they are now. Changed on the interface thread, between paints.
inline std::array<LabelColor, std::size(kLabelStarts)> kLabels = [] {
    std::array<LabelColor, std::size(kLabelStarts)> all;
    for (std::size_t i = 0; i < all.size(); ++i) all[i] = {std::string(kLabelStarts[i].name), kLabelStarts[i].clip, kLabelStarts[i].wave};
    return all;
}();

// Fonts: the designs' own, Barlow for the interface and Azeret Mono for numbers and timecode, the same in every
// EffectDraft program (owner, 20 Dec 2026); Vazirmatn for Arabic text. The interface and numbers fonts are a
// setting: any family in the program's fonts folder can be chosen, so a font an update adds there is offered
// without a code change. Change them only on the interface thread, between paints.
// Where the fonts folder holds Thmanyah Sans it is the interface, the numbers and the Arabic in one family, as on the
// website (owner, 24 Dec 2026). Its licence lets a program carry it only sealed inside, so the file is not in the
// repository and a build without it keeps the fonts above.
struct Fonts {
    static constexpr std::string_view defaultUi = "Barlow";
    static constexpr std::string_view defaultNumbers = "Azeret Mono";
    static constexpr std::string_view arabic = "Vazirmatn";
    static constexpr std::string_view house = "thmanyah sans";
    // The families there are; says whether the house one is among them, and makes it the default when it is.
    static void offer(std::span<const std::string> families) {
        state().hasHouse = std::ranges::find(families, house) != families.end();
    }
    // Its figures differ in width (a 1 takes little more than half a 0), so a running timecode would shake: they are
    // set in cells of one width (TextStyle::evenDigits).
    static bool evenDigits(std::string_view text) noexcept {
        if (text.starts_with('-') || text.starts_with('+')) text.remove_prefix(1);
        return numbers() == house && !text.empty() && text[0] >= '0' && text[0] <= '9';  // not in a name: A1, V2
    }
    static std::string_view ui() noexcept { return state().ui; }
    static std::string_view numbers() noexcept { return state().numbers; }
    // An empty name means the default. Names are kept for the life of the program (a handful at most), so a view
    // a style took earlier never dangles.
    static void set(std::string_view ui, std::string_view numbers) {
        State& s = state();
        s.ui = s.keep(!ui.empty() ? ui : s.hasHouse ? house : defaultUi);
        s.numbers = s.keep(!numbers.empty() ? numbers : s.hasHouse ? house : defaultNumbers);
    }
    static void reset() { set({}, {}); }

private:
    struct State {
        std::deque<std::string> names;
        bool hasHouse = false;
        std::string_view ui = defaultUi, numbers = defaultNumbers;
        std::string_view keep(std::string_view n) {
            for (const auto& k : names)
                if (k == n) return k;
            return names.emplace_back(n);
        }
    };
    static State& state() noexcept {
        static State s;
        return s;
    }
};

// The font families in a folder of .ttf / .otf files, read from each file's name table (typographic family, else
// family), sorted and without repeats. Files that are not fonts are skipped. Works on every platform.
std::vector<std::string> fontFamiliesIn(const std::string& folder);

// Type sizes (design px).
struct TypeSize {
    static constexpr float caption = 11, ui = 12, modeTab = 13, body = 14, title = 18, heading = 22;
    static constexpr float timecodeMonitor = 12, timecodeTimeline = 15, timecodeTable = 11, timecodePanel = 44;
};

// Layout sizes (design px).
struct Size {
    static constexpr float controlS = 24, controlM = 32;
    static constexpr float menuBar = 28, header = 40, panelTabs = 30, modeTab = 36;
    static constexpr float iconS = 16, iconM = 18;
    static constexpr float radiusS = 4, radiusM = 6, radiusL = 8;
    static constexpr float panelGap = 4;
    static constexpr float trackHeader = 176, trackS = 26, trackM = 46, trackL = 56;
    static constexpr float propertyLabel = 96, propertyValue = 84;
    static constexpr float ruler = 54, focusRing = 1.5f, selection = 1.5f;
    static constexpr float tooltipMaxWidth = 280, toastWidth = 340;
    static constexpr float minWindowWidth = 1024, minWindowHeight = 640;
};

// Motion (milliseconds); switching workspaces, the playhead and the meters never animate.
struct Motion {
    static constexpr int menu = 80, dialog = 140, toast = 200, panelMaximize = 160, tooltipDelay = 600;
};

// The 14-degree slant of the Light Cuts mark: active-tab indicator, playhead head and logo strokes.
constexpr float kSlantDegrees = 14.0f;

}  // namespace draftui

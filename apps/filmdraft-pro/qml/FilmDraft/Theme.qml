pragma Singleton
import QtQuick

// FilmDraft Pro design tokens. Every colour, size and font in the interface comes from here, and every value
// here comes from the Movie Draft design system (ui/tokens/md_tokens.json), which is built into the Draft Core
// engine: main.cpp asks the engine for the resolved tokens of the current theme (qd_ui_tokens_json) and exposes
// them as `fdTokens`; switching theme swaps that object and the whole interface follows. The second argument of
// each lookup is only the fallback for tools that run the interface without the engine.
// Sizes use the compact end of the token scale (font-size-50/75, base-height-xs/s), the density of Premiere.
QtObject {
    readonly property var tokens: (typeof fdTokens !== "undefined" && fdTokens) ? fdTokens : ({})
    readonly property string themeName: tokens.theme || "dark"
    function c(name, fallback) { const v = tokens[name]; return v !== undefined ? v : fallback }
    function px(name, fallback) { const v = tokens[name]; return v !== undefined ? Math.round(parseFloat(v)) : fallback }

    // ── Surfaces ─────────────────────────────────────────────
    readonly property color pasteboard: c("background-pasteboard-color", "#111111")   // window background, gaps between panels
    readonly property color layer1: c("color-gray-50", "#1b1b1b")        // panels
    readonly property color layer2: c("background-layer-2-color", "#222222")        // raised areas inside panels (tab strips, fields)
    readonly property color control: c("color-gray-100", "#2c2c2c")       // fields, inactive controls
    readonly property color controlHigh: c("neutral-subtle-background-color-default", "#393939")   // selected segment, track
    readonly property color viewerBack: c("color-gray-25", "#111111")    // behind the video frame
    readonly property color divider: Qt.rgba(textTitle.r, textTitle.g, textTitle.b, 0.12)     // 1 px lines
    readonly property color dividerSoft: Qt.rgba(textTitle.r, textTitle.g, textTitle.b, 0.08)
    readonly property color hover: Qt.rgba(textTitle.r, textTitle.g, textTitle.b, 0.08)   // hover fill on quiet buttons

    // ── Text ─────────────────────────────────────────────────
    readonly property color textTitle: c("color-gray-900", "#f2f2f2")
    readonly property color textBody: c("color-gray-800", "#dbdbdb")
    readonly property color textSubdued: c("color-gray-700", "#afafaf")
    readonly property color textDisabled: c("color-gray-600", "#8a8a8a")

    // ── Accent (interface blue) ──────────────────────────────
    readonly property color accent: c("accent-background-color-default", "#4069fd")
    readonly property color accentHover: c("accent-background-color-hover", "#345bf8")
    readonly property color accentText: c("accent-visual-color", "#5681ff")     // accent-coloured text and lines on dark
    readonly property color accentSubtle: c("accent-subtle-background-color-default", "#0c2175")   // selected rows, active tool backgrounds
    readonly property color textOnAccent: "#ffffff"

    // ── Product ──────────────────────────────────────────────
    readonly property color productAmber: "#f0a34a"   // FilmDraft Pro symbol and product moments only
    readonly property color productAmberDark: "#4a2a06"

    // ── Status ───────────────────────────────────────────────
    readonly property color negative: c("negative-visual-color", "#fc432e")
    readonly property color notice: c("notice-visual-color", "#e06400")
    readonly property color positive: c("positive-visual-color", "#099d59")

    // ── Clip and label colours (bright, dark) ────────────────
    // each: [<name>-background-color-default, <name>-subtle-background-color-default]
    function label(n, b, d) { return [c(n + "-background-color-default", b), c(n + "-subtle-background-color-default", d)] }
    readonly property var labels: ({
        "blue":      label("blue", "#4069fd", "#0c2175"),
        "seafoam":   label("seafoam", "#088670", "#00322c"),
        "purple":    label("purple", "#9d4ee4", "#40007a"),
        "celery":    label("celery", "#4e9a17", "#153301"),
        "turquoise": label("turquoise", "#09838e", "#003136"),
        "fuchsia":   label("fuchsia", "#ba3cce", "#4f005f"),
        "orange":    label("orange", "#e06400", "#4a2000"),
        "yellow":    label("yellow", "#da9f00", "#3d2c00"),
        "magenta":   label("magenta", "#e0245e", "#4d0b1f")
    })

    // ── Render bar and markers ───────────────────────────────
    readonly property color renderRed: "#fc432e"
    readonly property color renderYellow: "#da9f00"
    readonly property color renderGreen: "#099d59"
    readonly property var markerColours: ["#5681ff", "#18c16e", "#f9ce00", "#ff3377", "#ff8900", "#ad69e9", "#3fb1ff", "#f2f2f2"]

    // ── Grade levels (Color workspace) ───────────────────────
    readonly property color levelClip: "#4069fd"
    readonly property color levelGroup: "#e06400"
    readonly property color levelTimeline: "#9d4ee4"

    // ── Type ─────────────────────────────────────────────────
    readonly property string fontSans: "ZT Nature"       // interface and body (the owner's choice; the tokens name IBM Plex Sans Arabic)
    readonly property string fontMono: "ZT Nature"       // numbers too (running timecodes use TabularText: fixed digit cells)
    readonly property string fontArabic: "Vazirmatn"     // Arabic text (also the fallback for Arabic inside ZT Nature text)
    readonly property int textXs: px("font-size-25", 10)
    readonly property int textS: px("font-size-50", 11)
    readonly property int textM: px("font-size-50", 11)
    readonly property int textL: px("font-size-75", 12)      // default UI size (Premiere's panels)
    readonly property int textXl: px("font-size-100", 14)
    readonly property int titleS: px("font-size-200", 16)
    readonly property int titleM: px("font-size-500", 22)

    // ── Spacing (4 px grid) ──────────────────────────────────
    readonly property int s1: px("spacing-75", 4)
    readonly property int s2: px("spacing-100", 8)
    readonly property int s3: px("spacing-200", 12)
    readonly property int s4: px("spacing-300", 16)
    readonly property int s5: px("spacing-350", 20)
    readonly property int s6: px("spacing-400", 24)

    // ── Radii ────────────────────────────────────────────────
    readonly property int radiusS: px("corner-radius-75", 3) - 1
    readonly property int radiusM: px("corner-radius-75", 3)
    readonly property int radiusL: px("corner-radius-100", 4)
    readonly property int radiusPanel: px("corner-radius-100", 4)

    // ── Control heights ──────────────────────────────────────
    readonly property int controlS: px("base-height-xs", 20)
    readonly property int controlM: px("base-height-xs", 20) + 2
    readonly property int controlL: px("base-height-s", 24)
    readonly property int headerHeight: px("base-height-m", 32) + 2
    readonly property int rowHeight: px("base-height-xs", 20) + 1    // list and property rows
    readonly property int tabHeight: px("base-height-s", 24) + 4     // panel tab strips
    readonly property int menuBarHeight: 22

    // ── Motion ───────────────────────────────────────────────
    readonly property int durationFast: 120
    readonly property int durationMedium: 240
}

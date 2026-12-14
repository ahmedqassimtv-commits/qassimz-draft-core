pragma Singleton
import QtQuick

// FilmDraft Pro design tokens (dark theme).
// Every colour, size and font in the interface comes from here.
QtObject {
    // ── Surfaces ─────────────────────────────────────────────
    readonly property color pasteboard: "#111111"   // window background, gaps between panels
    readonly property color layer1: "#1b1b1b"        // panels
    readonly property color layer2: "#222222"        // raised areas inside panels
    readonly property color control: "#2c2c2c"       // fields, inactive controls
    readonly property color controlHigh: "#393939"   // selected segment, track
    readonly property color viewerBack: "#0a0a0a"    // behind the video frame
    readonly property color divider: "#1fffffff"     // #ffffff1f, 1 px lines
    readonly property color dividerSoft: "#14ffffff" // #ffffff14
    readonly property color hover: "#14ffffff"       // hover fill on quiet buttons

    // ── Text ─────────────────────────────────────────────────
    readonly property color textTitle: "#f2f2f2"
    readonly property color textBody: "#dbdbdb"
    readonly property color textSubdued: "#afafaf"
    readonly property color textDisabled: "#8a8a8a"

    // ── Accent (interface blue) ──────────────────────────────
    readonly property color accent: "#4069fd"
    readonly property color accentHover: "#345bf8"
    readonly property color accentText: "#5681ff"     // accent-coloured text and lines on dark
    readonly property color accentSubtle: "#0c2175"   // selected rows, active tool backgrounds
    readonly property color textOnAccent: "#ffffff"

    // ── Product ──────────────────────────────────────────────
    readonly property color productAmber: "#f0a34a"   // FilmDraft Pro symbol and product moments only
    readonly property color productAmberDark: "#4a2a06"

    // ── Status ───────────────────────────────────────────────
    readonly property color negative: "#fc432e"
    readonly property color notice: "#da9f00"
    readonly property color positive: "#099d59"

    // ── Clip and label colours (bright, dark) ────────────────
    readonly property var labels: ({
        "blue":      ["#4069fd", "#0c2175"],
        "seafoam":   ["#088670", "#00322c"],
        "purple":    ["#9d4ee4", "#40007a"],
        "celery":    ["#4e9a17", "#153301"],
        "turquoise": ["#09838e", "#003136"],
        "fuchsia":   ["#ba3cce", "#4f005f"],
        "orange":    ["#e06400", "#4a2000"],
        "yellow":    ["#da9f00", "#3d2c00"],
        "magenta":   ["#e0245e", "#4d0b1f"]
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
    readonly property string fontSans: "ZT Nature"       // interface and body
    readonly property string fontMono: "ZT Nature"       // numbers too (running timecodes use TabularText: fixed digit cells)
    readonly property string fontArabic: "Vazirmatn"     // Arabic text (also the fallback for Arabic inside ZT Nature text)
    readonly property int textXs: 10
    readonly property int textS: 11
    readonly property int textM: 12
    readonly property int textL: 13     // default UI size
    readonly property int textXl: 14
    readonly property int titleS: 16
    readonly property int titleM: 22

    // ── Spacing (4 px grid) ──────────────────────────────────
    readonly property int s1: 4
    readonly property int s2: 8
    readonly property int s3: 12
    readonly property int s4: 16
    readonly property int s5: 20
    readonly property int s6: 24

    // ── Radii ────────────────────────────────────────────────
    readonly property int radiusS: 4
    readonly property int radiusM: 6
    readonly property int radiusL: 8
    readonly property int radiusPanel: 10

    // ── Control heights ──────────────────────────────────────
    readonly property int controlS: 24
    readonly property int controlM: 28
    readonly property int controlL: 32
    readonly property int headerHeight: 40

    // ── Motion ───────────────────────────────────────────────
    readonly property int durationFast: 120
    readonly property int durationMedium: 240
}

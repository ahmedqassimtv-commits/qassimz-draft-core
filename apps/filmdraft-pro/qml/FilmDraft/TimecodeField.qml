import QtQuick
import QtQuick.Controls.Basic

// Timecode display with direct entry (Part 15).
// Click to type. "+100" moves forward 1 s, "-15" back 15 frames, "1000" → 00:00:10:00 (digits fill from the right).
// Drag left/right to scrub. Ctrl+click cycles the display format.
// frames is the position in frames; fps the timeline rate. Emits seek(frames) when committed or scrubbed.
Item {
    id: root
    property int frames: 0
    property real fps: 25
    property int pixelSize: Theme.textXl
    property int format: 0     // 0 timecode, 1 frames, 2 seconds, 3 feet+frames 35 mm
    readonly property var formats: ["Timecode", "Frames", "Seconds", "Feet + frames 35 mm"]
    signal seek(int frames)

    implicitWidth: label.implicitWidth + 16
    implicitHeight: 28

    function pad(n) { return (n < 10 ? "0" : "") + n }
    function toText(f) {
        const r = Math.round(root.fps)
        if (format === 1) return String(f)
        if (format === 2) return (f / root.fps).toFixed(2) + " s"
        if (format === 3) { const feet = Math.floor(f / 16); return String(feet).padStart(4, "0") + "+" + pad(f % 16) }
        const ff = f % r, s = Math.floor(f / r), h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60
        return pad(h) + ":" + pad(m) + ":" + pad(s % 60) + ":" + pad(ff)
    }
    function parse(t) {
        const r = Math.round(root.fps)
        t = t.trim()
        const rel = t.startsWith("+") ? 1 : (t.startsWith("-") || t.startsWith("−")) ? -1 : 0
        let digits = t.replace(/[^0-9]/g, "")
        if (digits === "") return root.frames
        digits = digits.padStart(8, "0").slice(-8)
        const h = +digits.slice(0, 2), m = +digits.slice(2, 4), s = +digits.slice(4, 6), f = +digits.slice(6, 8)
        const total = ((h * 3600 + m * 60 + s) * r) + f
        return Math.max(0, rel === 0 ? total : root.frames + rel * total)
    }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusM
        color: input.visible ? Theme.layer1 : "transparent"
        border.width: input.visible ? 1 : 0
        border.color: Theme.accent
    }
    Text {
        id: label
        visible: !input.visible
        anchors.centerIn: parent
        text: root.toText(root.frames)
        font.family: Theme.fontMono; font.pixelSize: root.pixelSize; font.weight: Font.Medium
        font.underline: area.containsMouse
        color: Theme.accentText
    }
    TextInput {
        id: input
        visible: false
        anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
        verticalAlignment: TextInput.AlignVCenter
        font.family: Theme.fontMono; font.pixelSize: root.pixelSize
        color: Theme.textTitle
        selectByMouse: true
        onAccepted: { root.frames = root.parse(text); root.seek(root.frames); visible = false }
        onActiveFocusChanged: if (!activeFocus) visible = false
        Keys.onEscapePressed: visible = false
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        enabled: !input.visible
        cursorShape: Qt.SizeHorCursor
        property real startX: 0; property int startF: 0; property bool dragged: false
        onPressed: (m) => { startX = m.x; startF = root.frames; dragged = false }
        onPositionChanged: (m) => {
            if (!pressed) return
            const d = Math.round((m.x - startX) / 3)
            if (Math.abs(d) > 0) { dragged = true; root.frames = Math.max(0, startF + d); root.seek(root.frames) }
        }
        onReleased: (m) => {
            if (dragged) return
            if (m.modifiers & Qt.ControlModifier) { root.format = (root.format + 1) % root.formats.length; return }
            input.text = ""; input.visible = true; input.forceActiveFocus()
        }
    }
}

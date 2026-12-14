import QtQuick
import QtQuick.Shapes

// Video scope drawn in a 200 × 120 frame: waveform, vectorscope, curves or histogram.
// The engine can replace `traces` with live paths (SVG path strings in the same 200 × 120 space).
Rectangle {
    id: sc
    property string kind: "waveform"     // waveform | vectorscope | curves | histogram
    property string title: ""
    property var traces: defaults[kind] || []
    property var readout: []             // [[label, value], ...]
    readonly property var defaults: ({
        "waveform": [ { d: wave(0), c: "#dbdbdb", w: 1 }, { d: wave(1.3), c: "#5681ff", w: 0.6 } ],
        "vectorscope": [ { d: "M100 60 C108 46 122 40 128 46 C132 52 116 58 108 64 C100 70 92 66 100 60Z", c: "#ffc974", w: 1, f: "#55ffad2d" },
                         { d: "M100 60 L80 76", c: "#ff6756", w: 1.4 } ],
        "curves": [ { d: "M10 110 C70 110 80 20 190 10", c: "#ff6756", w: 1.4 }, { d: "M10 110 C60 100 110 30 190 10", c: "#18c16e", w: 1.4 }, { d: "M10 110 L190 10", c: "#5681ff", w: 1.2 } ],
        "histogram": [ { d: "M10 110 C30 60 50 40 70 80 C90 100 110 30 130 50 C150 70 170 20 190 90 V110Z", c: "#dbdbdb", w: 0.8, f: "#26ffffff" },
                       { d: "M70 10v100M130 10v100", c: "#e06400", w: 1 } ]
    })
    // up to three traces; missing ones draw nothing
    function t(i) {
        const x = sc.traces && sc.traces[i]
        return x ? { d: x.d, c: x.c, w: x.w || 1, f: x.f || "transparent" } : { d: "M0 0", c: "transparent", w: 0, f: "transparent" }
    }
    function wave(phase) {
        let d = ""
        for (let i = 0; i <= 60; i++) {
            const x = 10 + i * 3
            const y = 60 - 30 * Math.sin(i / 6 + phase) * Math.cos(i / 17) - 10 * Math.sin(i / 2.3)
            d += (i ? "L" : "M") + x.toFixed(1) + " " + y.toFixed(1)
        }
        return d
    }

    implicitWidth: 220; implicitHeight: 160
    clip: true
    radius: Theme.radiusL
    color: "#e6111111"
    border.width: 1; border.color: Theme.divider

    Text { x: 10; y: 6; text: sc.title; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
    Item {
        id: plot
        anchors { left: parent.left; right: parent.right; top: parent.top; topMargin: 22; leftMargin: 6; rightMargin: 6 }
        height: Math.min(width * 0.6, sc.height - 44)
        clip: true
        Shape {
            width: 200; height: 120
            scale: Math.min(plot.width / 200, plot.height / 120)
            transformOrigin: Item.TopLeft
            ShapePath {
                strokeColor: "#1fffffff"; strokeWidth: 0.6; fillColor: "transparent"
                PathSvg { path: sc.kind === "vectorscope" ? "M100 10a50 50 0 1 0 .1 0zM100 10v100M50 60h100M65 25l70 70M135 25l-70 70" : "M10 10h180M10 37.5h180M10 65h180M10 92.5h180M10 110h180" }
            }
            ShapePath { strokeColor: sc.t(0).c; strokeWidth: sc.t(0).w; fillColor: sc.t(0).f; PathSvg { path: sc.t(0).d } }
            ShapePath { strokeColor: sc.t(1).c; strokeWidth: sc.t(1).w; fillColor: sc.t(1).f; PathSvg { path: sc.t(1).d } }
            ShapePath { strokeColor: sc.t(2).c; strokeWidth: sc.t(2).w; fillColor: sc.t(2).f; PathSvg { path: sc.t(2).d } }
        }
    }
    Row {
        anchors { left: parent.left; leftMargin: 10; bottom: parent.bottom; bottomMargin: 6 }
        spacing: 12
        Repeater {
            model: sc.readout
            delegate: Text {
                required property var modelData
                text: modelData[0] + " " + modelData[1]
                font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textBody
            }
        }
    }
}

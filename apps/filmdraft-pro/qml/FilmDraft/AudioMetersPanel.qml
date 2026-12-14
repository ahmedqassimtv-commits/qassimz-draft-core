import QtQuick

// Audio Meters (Premiere's panel beside the timeline): one bar per channel on a dB scale, peak hold lines,
// clip lights that stay red until clicked, and a solo button under each channel.
// The engine writes levels (dBFS, per channel) while playing; -100 or below means silence.
Rectangle {
    id: root
    property var levels: [-100, -100]       // current level per channel, dBFS
    property var peaks: [-100, -100]        // held peak per channel, dBFS
    property var clipped: [false, false]    // a channel went over 0 dB
    property real range: 60                 // dB shown, like Premiere's default (0 to -60)
    readonly property var marks: [0, -6, -12, -18, -24, -30, -36, -42, -48, -54]

    implicitWidth: 58
    color: Theme.layer1
    radius: Theme.radiusL

    function frac(db) { return Math.max(0, Math.min(1, (db + root.range) / root.range)) }

    Item {
        id: meters
        anchors { fill: parent; topMargin: 22; bottomMargin: 30; leftMargin: 6; rightMargin: 6 }

        // channel bars
        Row {
            id: bars
            x: 0
            height: parent.height
            spacing: 3
            Repeater {
                model: root.levels.length
                Item {
                    required property int index
                    width: 9; height: bars.height
                    LevelMeter { anchors.fill: parent; level: root.frac(root.levels[index]) }
                    Rectangle {   // peak hold
                        visible: root.peaks[index] > -root.range
                        width: parent.width; height: 2
                        y: parent.height * (1 - root.frac(root.peaks[index])) - 1
                        color: root.peaks[index] > -3 ? "#fc432e" : root.peaks[index] > -12 ? "#f9ce00" : "#18c16e"
                    }
                    Rectangle {   // clip light
                        y: -14; width: parent.width; height: 8; radius: 2
                        color: root.clipped[index] ? "#fc432e" : Theme.pasteboard
                        MouseArea { anchors.fill: parent; onClicked: Cmd.run("audio.resetClipLights") }
                    }
                }
            }
        }
        // dB scale
        Repeater {
            model: root.marks
            Text {
                required property var modelData
                x: bars.width + 4
                y: meters.height * (1 - root.frac(modelData)) - height / 2
                text: modelData === 0 ? "0" : String(modelData).replace("-", "−")
                font.family: Theme.fontMono; font.pixelSize: 9; color: Theme.textSubdued
            }
        }
    }
    // solo buttons, one per channel
    Row {
        anchors { left: parent.left; leftMargin: 6; bottom: parent.bottom; bottomMargin: 8 }
        spacing: 3
        Repeater {
            model: root.levels.length
            Rectangle {
                required property int index
                width: 9; height: 14; radius: 2
                color: soloArea.containsMouse ? Theme.hover : Theme.layer2
                Text { anchors.centerIn: parent; text: "S"; font.family: Theme.fontSans; font.pixelSize: 8; color: Theme.textSubdued }
                MouseArea { id: soloArea; anchors.fill: parent; hoverEnabled: true; onClicked: Cmd.run("audio.soloChannel", { channel: index }) }
            }
        }
    }
    Text {
        anchors { right: parent.right; rightMargin: 6; bottom: parent.bottom; bottomMargin: 9 }
        text: "dB"; font.family: Theme.fontSans; font.pixelSize: 9; color: Theme.textDisabled
    }
}

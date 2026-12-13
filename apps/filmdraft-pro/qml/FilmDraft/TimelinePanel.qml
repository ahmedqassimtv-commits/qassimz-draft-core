import QtQuick
import QtQuick.Controls.Basic

// Timeline: toolbar, ruler, track headers, clips, render bar, in/out range and playhead.
// tracks: [{ id, name, audio, height, targeted, clips: [{ start, length, label, color, video, fx, selected, tint }] }]
// start and length are fractions (0..1) of the visible duration; the engine can map frames to these.
EdPanel {
    id: root
    property string timecode: "00:01:24:12"
    property real playhead: 0.42
    property real inPoint: 0.20
    property real outPoint: 0.70
    property bool showRange: false
    property var ticks: ["00:00:00", "00:00:20", "00:00:40", "00:01:00", "00:01:20", "00:01:40", "00:02:00", "00:02:20"]
    property var renderBar: [ { start: 0, length: 0.22, color: "#099d59" }, { start: 0.224, length: 0.25, color: "#da9f00" }, { start: 0.478, length: 0.30, color: "#099d59" } ]
    property int headerWidth: 176
    property var tracks: []
    signal clipSelected(string trackId, int index)
    signal playheadMoved(real position)

    readonly property int rulerHeight: 28

    header: [
        Row {
            x: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 12
            Text { text: root.timecode; font.family: Theme.fontMono; font.pixelSize: Theme.textXl; font.weight: Font.Medium; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter }
            Row {
                spacing: 2
                anchors.verticalCenter: parent.verticalCenter
                EdIconButton { iconName: "snap"; checkable: true; checked: true; tip: "Snap (S)" }
                EdIconButton { iconName: "link"; checkable: true; checked: true; tip: "Linked selection" }
                EdIconButton { iconName: "marker"; tip: "Add marker (M)" }
                EdIconButton { iconName: "captions"; tip: "Captions track" }
            }
        },
        Text {
            anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
            text: "Rough cut 3 · 25 fps"
            font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued
        }
    ]

    // ── Ruler ────────────────────────────────────────────────
    Rectangle {
        id: ruler
        x: root.headerWidth
        width: parent.width - root.headerWidth
        height: root.rulerHeight
        color: Theme.layer1
        Repeater {
            model: root.ticks
            delegate: Item {
                required property int index
                required property var modelData
                x: ruler.width * index / root.ticks.length
                height: ruler.height
                Rectangle { width: 1; height: 8; y: ruler.height - 8; color: Theme.textDisabled }
                Text { x: 4; y: 5; text: modelData; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
            }
        }
        Repeater {   // render status
            model: root.renderBar
            delegate: Rectangle {
                required property var modelData
                x: ruler.width * modelData.start
                width: ruler.width * modelData.length
                y: ruler.height - 3; height: 3
                color: modelData.color
            }
        }
        Rectangle {
            visible: root.showRange
            x: ruler.width * root.inPoint
            width: ruler.width * (root.outPoint - root.inPoint)
            height: ruler.height
            color: "#144069fd"
            border.width: 1; border.color: Theme.accentText
        }
        MouseArea {
            anchors.fill: parent
            onPressed: (m) => { root.playhead = Math.max(0, Math.min(1, m.x / width)); root.playheadMoved(root.playhead) }
            onPositionChanged: (m) => { if (pressed) { root.playhead = Math.max(0, Math.min(1, m.x / width)); root.playheadMoved(root.playhead) } }
        }
    }
    Rectangle { x: 0; width: root.headerWidth; height: root.rulerHeight; color: Theme.layer1 }

    // ── Tracks ───────────────────────────────────────────────
    Flickable {
        id: body
        anchors { left: parent.left; right: parent.right; top: ruler.bottom; bottom: parent.bottom }
        contentHeight: trackCol.implicitHeight
        clip: true
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Column {
            id: trackCol
            width: body.width
            Repeater {
                model: root.tracks
                delegate: Item {
                    id: tr
                    required property var modelData
                    width: trackCol.width
                    height: modelData.height || 40
                    TrackHeader {
                        width: root.headerWidth
                        height: parent.height
                        trackId: tr.modelData.id
                        name: tr.modelData.name
                        audio: tr.modelData.audio === true
                        targeted: tr.modelData.targeted === true
                    }
                    Item {
                        id: lane
                        x: root.headerWidth
                        width: parent.width - root.headerWidth
                        height: parent.height
                        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.dividerSoft }
                        Repeater {
                            model: tr.modelData.clips
                            delegate: ClipItem {
                                required property int index
                                required property var modelData
                                x: lane.width * modelData.start
                                width: lane.width * modelData.length - 2
                                y: 3
                                height: lane.height - 6
                                label: modelData.label
                                bright: Theme.labels[modelData.color][0]
                                dark: Theme.labels[modelData.color][1]
                                video: modelData.video === true
                                hasEffect: modelData.fx === true
                                selected: modelData.selected === true
                                thumbTint: modelData.tint || "#000000"
                                onClicked: root.clipSelected(tr.modelData.id, index)
                            }
                        }
                    }
                }
            }
        }
    }

    // ── Playhead ─────────────────────────────────────────────
    Item {
        x: root.headerWidth + (parent.width - root.headerWidth) * root.playhead
        height: parent.height
        z: 10
        Rectangle { x: -0.5; width: 1; height: parent.height; color: Theme.accent }
        Rectangle {
            x: -6; y: 2; width: 12; height: 12; radius: 2
            color: Theme.accent
        }
    }
}

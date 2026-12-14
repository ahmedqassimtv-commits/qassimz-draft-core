import QtQuick
import QtQuick.Controls.Basic

// Timeline (Parts 12–15, 22, 24–29): tabs, timecode entry, tools, ruler with markers and render bar,
// in/out range, track headers, clips with context menus, gaps, playhead, zoom.
// tracks: [{ id, name, audio, height, targeted, patch, clips: [{ start, length, label, color, video, fx, selected, enabled, scene }] }]
// markers: [{ pos, colour, name }]. start, length and pos are fractions (0..1) of the visible range.
EdPanel {
    id: root
    property var timelines: ["Rough cut 3", "Assembly"]
    property int currentTimeline: 0
    property int frames: 2112
    property real fps: 25
    property real playhead: 0.42
    property real inPoint: 0.20
    property real outPoint: 0.70
    property bool showRange: outPoint > inPoint   // like Premiere: only once In and Out are set
    property bool snap: true
    property bool linked: true
    property real zoom: 0.5
    // Visible part of the sequence (0..1 of its length). The bottom bar, Alt+wheel and the zoom slider change it.
    property real viewStart: 0
    property real viewEnd: 1
    readonly property real viewSpan: Math.max(0.001, viewEnd - viewStart)
    function xOf(pos, w) { return (pos - viewStart) / viewSpan * w }
    function lenOf(l, w) { return l / viewSpan * w }
    function posAt(x, w) { return viewStart + x / w * viewSpan }
    // Show `span` of the sequence around `centre`, kept inside 0..1.
    function setView(centre, span) {
        span = Math.max(0.005, Math.min(1, span))
        let a = centre - span / 2
        a = Math.max(0, Math.min(1 - span, a))
        viewStart = a; viewEnd = a + span
    }
    property var ticks: ["00:00:00", "00:00:20", "00:00:40", "00:01:00", "00:01:20", "00:01:40", "00:02:00", "00:02:20"]
    property var renderBar: [ { start: 0, length: 0.22, color: "#099d59" }, { start: 0.224, length: 0.25, color: "#da9f00" }, { start: 0.478, length: 0.30, color: "#099d59" }, { start: 0.82, length: 0.08, color: "#fc432e" } ]
    property var markers: [ { pos: 0.12, colour: "#5681ff", name: "Opening" }, { pos: 0.33, colour: "#18c16e", name: "Tighten cut" },
                            { pos: 0.52, colour: "#f9ce00", name: "Replace music hit" }, { pos: 0.71, colour: "#ff3377", name: "Village website" } ]
    property int headerWidth: 206
    property var tracks: []
    property int bottomTab: 0     // shown by EditWorkspace: 0 timeline, 1 markers, 2 index
    signal clipSelected(string trackId, int index)
    signal playheadMoved(real position)

    readonly property int rulerHeight: 30

    header: [
        Row {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10
            TimecodeField { frames: root.frames; fps: root.fps; pixelSize: Theme.textXl + 2; anchors.verticalCenter: parent.verticalCenter
                onSeek: (f) => { root.frames = f; Cmd.run("playback.seekFrames", { frames: f }) } }
            Row {
                spacing: 2
                anchors.verticalCenter: parent.verticalCenter
                Text { visible: root.timelines.length === 0; text: "(no sequences)"; anchors.verticalCenter: parent.verticalCenter
                       color: Theme.textSubdued; font.family: Theme.fontSans; font.pixelSize: Theme.textM }
                Repeater {
                    model: root.timelines
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        width: tt.implicitWidth + 22; height: 26; radius: Theme.radiusM
                        color: index === root.currentTimeline ? Theme.controlHigh : "transparent"
                        Text { id: tt; anchors.centerIn: parent; text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: index === root.currentTimeline ? Theme.textTitle : Theme.textSubdued }
                        MouseArea { anchors.fill: parent; onClicked: { root.currentTimeline = index; Cmd.run("timeline.open", { name: modelData }) } }
                    }
                }
            }
            Rectangle { width: 1; height: 18; color: Theme.divider; anchors.verticalCenter: parent.verticalCenter }
            Row {
                spacing: 2
                anchors.verticalCenter: parent.verticalCenter
                EdIconButton { iconName: "snap"; checkable: true; checked: root.snap; tip: "Snap (S)"; onClicked: { root.snap = !root.snap; Cmd.run("timeline.toggleSnap") } }
                EdIconButton { iconName: "link"; checkable: true; checked: root.linked; tip: "Linked selection"; onClicked: { root.linked = !root.linked; Cmd.run("timeline.toggleLinkedSelection") } }
                EdIconButton { iconName: "marker"; tip: "Add marker (M)"; onClicked: Cmd.run("marker.add") }
                EdIconButton { iconName: "captions"; tip: "Captions track"; onClicked: Cmd.run("ui.workspace", { name: "Text" }) }
                EdIconButton { iconName: "render"; tip: "Render"; onClicked: renderMenu.popup(this, 0, height) }
            }
        },
        Row {
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 6
            EdSegmented { visible: root.width > 900; model: ["Timeline", "Markers", "Index"]; currentIndex: root.bottomTab; itemHeight: 22; fontSize: Theme.textS; onActivated: (i) => root.bottomTab = i }
            Icon { name: "zoom"; size: 14; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
            EdSlider { width: 90; value: root.zoom; anchors.verticalCenter: parent.verticalCenter; onMoved: { root.zoom = value; root.setView(root.playhead, 1 / (1 + value * 19)); Cmd.run("timeline.zoom", { value: value }) } }
        }
    ]

    EdMenu {
        id: renderMenu
        items: [ { label: "Render in to out", key: "Enter", icon: "render", cmd: "render.inToOut" }, { label: "Render effects in to out", icon: "render", cmd: "render.effectsInToOut" },
                 { label: "Render selection", icon: "render", cmd: "render.selection" }, { label: "Render audio", icon: "wave", cmd: "render.audio" }, { sep: true },
                 { label: "Delete render files", icon: "trash", cmd: "render.deleteAll" }, { label: "Delete render files in to out…", icon: "trash", cmd: "ui.dialog", args: { name: "deleteRender" } },
                 { sep: true }, { label: "Render settings…", icon: "wrench", cmd: "ui.dialog", args: { name: "preferences", section: "Timeline" } } ]
        onChosen: (d) => { if (d.cmd && d.cmd.indexOf("render.") === 0 && d.cmd !== "render.deleteAll") Cmd.run("ui.dialog", { name: "renderProgress" }) }
    }
    EdMenu {
        id: clipMenu
        items: [ { label: "Cut", key: "Ctrl+X", cmd: "edit.cut" }, { label: "Copy", key: "Ctrl+C", cmd: "edit.copy" }, { label: "Paste attributes…", cmd: "edit.pasteAttributes" },
                 { sep: true }, { label: "Enable", check: true, checked: true, cmd: "clip.toggleEnabled" }, { label: "Unlink", cmd: "clip.toggleLink" }, { label: "Group", cmd: "clip.group" },
                 { label: "Speed / duration…", key: "Ctrl+R", icon: "rate", cmd: "clip.speed" }, { sep: true },
                 { label: "Scale to frame size", icon: "fit", cmd: "clip.scaleToFrame" }, { label: "Set to frame size", icon: "fit", cmd: "clip.setToFrame" },
                 { label: "Fill frame", icon: "fill", cmd: "clip.fillFrame" }, { label: "Reset transform", icon: "transform", cmd: "clip.resetTransform" }, { sep: true },
                 { label: "Ripple delete", key: "Shift+Delete", cmd: "timeline.rippleDelete" }, { label: "Make subclip…", cmd: "ui.dialog", args: { name: "subclip" } },
                 { label: "Render selection", icon: "render", cmd: "render.selection" }, { label: "Reveal in Media", cmd: "clip.revealInMedia" }, { sep: true }, { head: "Label" } ]
            .concat(Object.keys(Theme.labels).map((k) => ({ label: k.charAt(0).toUpperCase() + k.slice(1), cmd: "clip.setLabel", args: { label: k } })))
    }
    EdMenu {
        id: gapMenu
        items: [ { label: "Ripple delete", key: "Shift+Delete", cmd: "timeline.rippleDeleteGap" }, { label: "Close gap", icon: "closeGap", cmd: "timeline.closeGap" },
                 { label: "Close all gaps on this track", cmd: "timeline.closeAllGapsOnTrack" }, { sep: true }, { label: "Select all gaps in timeline", cmd: "timeline.selectAllGaps" } ]
    }

    // ── Ruler ────────────────────────────────────────────────
    Rectangle {
        id: ruler
        x: root.headerWidth
        width: parent.width - root.headerWidth
        height: root.rulerHeight
        color: Theme.layer1
        clip: true
        Repeater {
            model: root.ticks
            delegate: Item {
                required property int index
                required property var modelData
                x: root.xOf(index / root.ticks.length, ruler.width)
                height: ruler.height
                Rectangle { width: 1; height: 8; y: ruler.height - 9; color: Theme.textDisabled }
                Text { x: 4; y: 4; text: modelData; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
            }
        }
        Repeater {   // markers
            model: root.markers
            delegate: Item {
                required property var modelData
                x: root.xOf(modelData.pos, ruler.width) - 5
                y: 15; width: 10; height: 12
                Rectangle { width: 10; height: 8; radius: 2; color: modelData.colour }
                Rectangle { x: 4.5; y: 8; width: 1; height: 4; color: modelData.colour }
                MouseArea { anchors.fill: parent; hoverEnabled: true; ToolTip.visible: containsMouse; ToolTip.text: modelData.name
                    onDoubleClicked: Cmd.run("ui.dialog", { name: "marker", marker: modelData.name }) }
            }
        }
        Repeater {   // render status
            model: root.renderBar
            delegate: Rectangle {
                required property var modelData
                x: root.xOf(modelData.start, ruler.width)
                width: root.lenOf(modelData.length, ruler.width)
                y: ruler.height - 3; height: 3
                color: modelData.color
            }
        }
        Rectangle {
            visible: root.showRange
            x: root.xOf(root.inPoint, ruler.width)
            width: root.lenOf(root.outPoint - root.inPoint, ruler.width)
            height: 13
            color: "#264069fd"
            border.width: 1; border.color: Theme.accentText
        }
        MouseArea {
            anchors.fill: parent
            z: -1
            onPressed: (m) => { root.playhead = Math.max(0, Math.min(1, root.posAt(m.x, width))); root.playheadMoved(root.playhead); Cmd.run("playback.seek", { position: root.playhead }) }
            onPositionChanged: (m) => { if (pressed) { root.playhead = Math.max(0, Math.min(1, root.posAt(m.x, width))); root.playheadMoved(root.playhead) } }
        }
    }
    Rectangle {
        x: 0; width: root.headerWidth; height: root.rulerHeight; color: Theme.layer1
        Text { x: 10; anchors.verticalCenter: parent.verticalCenter; text: "Source · Target"; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textDisabled }
    }

    // ── Tracks ───────────────────────────────────────────────
    Flickable {
        interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
        id: body
        anchors { left: parent.left; right: parent.right; top: ruler.bottom; bottom: zoomBar.top }
        contentHeight: trackCol.implicitHeight
        clip: true
        // Premiere's timeline never drags or flings its tracks: a drag is for clips and selection, and the tracks
        // scroll only with the wheel or the scroll bar, stopping at the ends (no bounce).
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
                        patch: tr.modelData.patch || ""
                    }
                    Item {
                        id: lane
                        clip: true
                        x: root.headerWidth
                        width: parent.width - root.headerWidth
                        height: parent.height
                        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.dividerSoft }
                        MouseArea {   // empty lane: right-click a gap
                            anchors.fill: parent
                            acceptedButtons: Qt.RightButton
                            onClicked: gapMenu.popup()
                        }
                        Repeater {
                            model: tr.modelData.clips
                            delegate: ClipItem {
                                required property int index
                                required property var modelData
                                x: root.xOf(modelData.start, lane.width)
                                width: root.lenOf(modelData.length, lane.width) - 2
                                y: 3
                                height: lane.height - 6
                                label: modelData.label
                                bright: Theme.labels[modelData.color][0]
                                dark: Theme.labels[modelData.color][1]
                                video: modelData.video === true
                                hasEffect: modelData.fx === true
                                selected: modelData.selected === true
                                enabledClip: modelData.enabled !== false
                                thumbTint: modelData.tint || "#000000"
                                onClicked: { root.clipSelected(tr.modelData.id, index); Cmd.run("timeline.selectClip", { track: tr.modelData.id, index: index }) }
                                onRightClicked: clipMenu.popup()
                            }
                        }
                    }
                }
            }
        }
    }

    // ── Premiere's zoom bar: drag an end to zoom, the middle to scroll, double-click to see everything ──
    Item {
        id: zoomBar
        anchors { left: parent.left; leftMargin: root.headerWidth; right: parent.right; rightMargin: 8; bottom: parent.bottom }
        height: 16
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: Theme.control }
        Rectangle {
            id: thumb
            x: root.viewStart * zoomBar.width
            width: Math.max(16, root.viewSpan * zoomBar.width)
            anchors.verticalCenter: parent.verticalCenter
            height: 8; radius: 4
            color: midArea.containsMouse || midArea.pressed ? Theme.textSubdued : Theme.textDisabled
            MouseArea {
                id: midArea
                anchors { fill: parent; leftMargin: 6; rightMargin: 6 }
                hoverEnabled: true
                property real startX: 0; property real startView: 0
                onPressed: (m) => { startX = m.x + thumb.x; startView = root.viewStart }
                onPositionChanged: (m) => {
                    if (!pressed) return
                    const d = (m.x + thumb.x - startX) / zoomBar.width
                    const span = root.viewSpan
                    const a = Math.max(0, Math.min(1 - span, startView + d))
                    root.viewStart = a; root.viewEnd = a + span
                }
                onDoubleClicked: { root.viewStart = 0; root.viewEnd = 1 }
            }
            Repeater {   // the two round ends
                model: 2
                Rectangle {
                    required property int index
                    width: 12; height: 12; radius: 6
                    anchors.verticalCenter: parent.verticalCenter
                    x: index === 0 ? -2 : thumb.width - 10
                    color: Theme.layer1; border.width: 2; border.color: endArea.containsMouse || endArea.pressed ? Theme.textTitle : Theme.textSubdued
                    MouseArea {
                        id: endArea
                        anchors.fill: parent; anchors.margins: -3
                        hoverEnabled: true; cursorShape: Qt.SizeHorCursor
                        onPositionChanged: (m) => {
                            if (!pressed) return
                            const p = Math.max(0, Math.min(1, (mapToItem(zoomBar, m.x, 0).x) / zoomBar.width))
                            if (index === 0) root.viewStart = Math.min(p, root.viewEnd - 0.005)
                            else root.viewEnd = Math.max(p, root.viewStart + 0.005)
                        }
                    }
                }
            }
        }
    }

    // Wheel as in Premiere: plain wheel scrolls sideways, Ctrl+wheel scrolls the tracks up and down,
    // Alt+wheel zooms around the mouse.
    WheelHandler {
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: (e) => {
            const steps = (e.pixelDelta.y !== 0 ? e.pixelDelta.y / 40 : e.angleDelta.y / 120)
            const lanesW = root.width - root.headerWidth
            if (e.modifiers & Qt.AltModifier) {
                const at = root.posAt(Math.max(0, point.position.x - root.headerWidth), lanesW)
                const span = root.viewSpan * Math.pow(0.85, steps)
                const k = (at - root.viewStart) / root.viewSpan
                const s = Math.max(0.005, Math.min(1, span))
                let a = Math.max(0, Math.min(1 - s, at - k * s))
                root.viewStart = a; root.viewEnd = a + s
            } else if (e.modifiers & Qt.ControlModifier) {
                body.contentY = Math.max(0, Math.min(body.contentHeight - body.height, body.contentY - steps * 40))
            } else {
                const span = root.viewSpan
                const a = Math.max(0, Math.min(1 - span, root.viewStart - steps * span * 0.1))
                root.viewStart = a; root.viewEnd = a + span
            }
        }
    }

    // ── No sequence yet (Premiere: "Drop media here to create a sequence.") ──
    Rectangle {
        visible: root.timelines.length === 0
        anchors.fill: parent   // the panel's content area (already below its header): covers ruler and tracks
        color: Theme.layer1
        z: 20
        Text {
            anchors.centerIn: parent
            text: "Drop media here to create a sequence."
            color: Theme.textBody; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium
        }
        DropArea {
            anchors.fill: parent
            onDropped: (d) => { if (d.hasUrls) Cmd.run("timeline.newFromFiles", { files: d.urls.map((u) => u.toString()) }) }
        }
    }

    // ── Playhead ─────────────────────────────────────────────
    Item {
        visible: root.playhead >= root.viewStart && root.playhead <= root.viewEnd
        x: root.headerWidth + root.xOf(root.playhead, parent.width - root.headerWidth)
        height: parent.height
        z: 10
        Rectangle { x: -0.5; width: 1; height: parent.height; color: Theme.accent }
        Rectangle { x: -6; y: 2; width: 12; height: 12; radius: 2; color: Theme.accent }
    }
}

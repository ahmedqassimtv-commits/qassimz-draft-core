import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Viewer (Parts 7–11, 26, 27): Source and Timeline viewers, zoom, playback resolution, safe margins,
// dropped-frame indicator, compare view, trim mode (two-up) and slip / slide (four-up).
// Put the engine's video item in `videoSurface`; without it a placeholder frame is drawn.
EdPanel {
    id: root
    property alias videoSurface: frameSlot.data
    property int source: 1                    // 0 Source, 1 Timeline
    property string sourceClip: "Aswan_Drone_01.mp4"
    property string sequenceName: "Rough cut 3"
    property string mode: "normal"           // normal | compare | trim | slip | slide
    property string compareMode: "side"      // side | v | h
    property string trimType: "roll"         // out | roll | in
    property int frames: 2112                // playhead, frames
    property real fps: 25
    property string duration: "00:24:10:00"
    property string inOut: "In→Out 00:00:12:16"
    property real aspect: 16 / 9
    property bool playing: false
    property bool safeMargins: false
    property bool loop: false
    property string zoom: "Fit"
    property string resolution: "1/2"
    property int droppedFrames: 0            // > 0 turns the indicator yellow
    property real progress: 0.42
    property real inPos: 0.30
    property real outPos: 0.48
    property string scene: "felucca"

    function tool(id, args) { Cmd.run(id, args) }

    header: [
        Row {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10
            EdSegmented { model: ["Source", "Timeline"]; currentIndex: root.source; onActivated: (i) => { root.source = i; root.mode = "normal"; Cmd.run("viewer.show", { which: i === 0 ? "source" : "timeline" }) } }
            Text { text: root.source === 0 ? (root.sourceClip === "" ? "(no clips)" : root.sourceClip) : (root.sequenceName === "" ? "(no sequences)" : root.sequenceName); font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
            Rectangle {
                visible: root.mode !== "normal"
                anchors.verticalCenter: parent.verticalCenter
                width: modeText.implicitWidth + 14; height: 20; radius: 10; color: Theme.accentSubtle
                Text { id: modeText; anchors.centerIn: parent; text: ({ compare: "Compare", trim: "Trim mode", slip: "Slip", slide: "Slide" })[root.mode] || ""; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.accentText }
            }
        },
        Row {
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            spacing: 4
            EdCombo { visible: root.width > 560; implicitWidth: 74; options: ["Fit", "10%", "25%", "50%", "75%", "100%", "150%", "200%", "400%"]; value: root.zoom; mono: true; onPicked: (v) => { root.zoom = v; Cmd.run("viewer.zoom", { value: v }) } }
            EdCombo { visible: root.width > 640; implicitWidth: 64; options: ["Full", "1/2", "1/4", "1/8", "1/16"]; value: root.resolution; mono: true; onPicked: (v) => { root.resolution = v; Cmd.run("viewer.playbackResolution", { value: v }) } }
            EdIconButton { iconName: "safe"; size: 26; checkable: true; checked: root.safeMargins; tip: "Safe margins"; onClicked: { root.safeMargins = !root.safeMargins; Cmd.run("viewer.toggleSafeMargins") } }
            EdIconButton { iconName: "compare"; size: 26; checkable: true; checked: root.mode === "compare"; tip: "Compare view"; onClicked: root.mode = root.mode === "compare" ? "normal" : "compare" }
            EdIconButton { iconName: "gear"; size: 26; tip: "Viewer settings"; onClicked: settingsMenu.popup(this, 0, height) }
        }
    ]
    EdMenu {
        id: settingsMenu
        items: [ { head: "Paused resolution" }, { label: "Full", radio: true, checked: true, cmd: "viewer.pausedResolution", args: { value: "Full" } },
                 { label: "1/2", radio: true, cmd: "viewer.pausedResolution", args: { value: "1/2" } }, { sep: true },
                 { label: "High-quality playback", check: true, cmd: "viewer.toggleHighQuality" },
                 { label: "Show dropped frame indicator", check: true, checked: true, cmd: "viewer.toggleDroppedFrames" },
                 { label: "Show rulers", check: true, cmd: "viewer.toggleRulers" }, { label: "Snap in viewer", check: true, checked: true, cmd: "viewer.toggleSnap" },
                 { sep: true }, { label: "Trim mode", key: "Shift+T", cmd: "ui.viewerMode", args: { mode: "trim" } },
                 { label: "Slip preview (four-up)", cmd: "ui.viewerMode", args: { mode: "slip" } }, { label: "Normal view", cmd: "ui.viewerMode", args: { mode: "normal" } } ]
        onChosen: (d) => { if (d.cmd === "ui.viewerMode") root.mode = d.args.mode }
    }

    // ── Picture area ─────────────────────────────────────────
    Rectangle {
        id: stage
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: transport.top }
        color: Theme.viewerBack
        clip: true

        // normal view
        Item {
            id: frameBox
            visible: root.mode === "normal"
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, (parent.height - 32) * root.aspect)
            height: width / root.aspect
            SceneFrame { anchors.fill: parent; scene: root.source === 0 ? (root.sourceClip === "" ? "black" : "drone") : root.scene; visible: frameSlot.children.length === 0 }
            Text {
                visible: root.source === 0 && root.sourceClip === "" && frameSlot.children.length === 0
                anchors.centerIn: parent
                text: "(no clips)"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued
            }
            Item { id: frameSlot; objectName: "programFrameSlot"; anchors.fill: parent }
            Rectangle { visible: root.safeMargins; anchors.centerIn: parent; width: parent.width * 0.93; height: parent.height * 0.93; color: "transparent"; border.width: 1; border.color: "#b3ffffff" }
            Rectangle { visible: root.safeMargins; anchors.centerIn: parent; width: parent.width * 0.90; height: parent.height * 0.90; color: "transparent"; border.width: 1; border.color: "#80ffffff" }
            Rectangle { visible: root.safeMargins; anchors.centerIn: parent; width: 14; height: 1; color: "#b3ffffff" }
            Rectangle { visible: root.safeMargins; anchors.centerIn: parent; width: 1; height: 14; color: "#b3ffffff" }
        }

        // compare view
        Item {
            visible: root.mode === "compare"
            anchors { fill: parent; margins: 14 }
            Row {
                visible: root.compareMode === "side"
                anchors.centerIn: parent
                spacing: 8
                Repeater {
                    model: [["Reference · Shot 4", "00:01:12:04", "village"], ["Current · Shot 7", "00:01:24:12", root.scene]]
                    delegate: Column {
                        required property var modelData
                        spacing: 4
                        SceneFrame { width: Math.min((stage.width - 50) / 2, (stage.height - 90) * root.aspect); height: width / root.aspect; scene: modelData[2] }
                        Text { text: modelData[0] + "  ·  " + modelData[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                    }
                }
            }
            Item {
                visible: root.compareMode !== "side"
                anchors.centerIn: parent
                width: Math.min(parent.width, (parent.height - 40) * root.aspect); height: width / root.aspect
                SceneFrame { anchors.fill: parent; scene: root.scene }
                Item {
                    clip: true
                    width: root.compareMode === "v" ? parent.width * wipe.pos : parent.width
                    height: root.compareMode === "h" ? parent.height * wipe.pos : parent.height
                    SceneFrame { width: parent.parent.width; height: parent.parent.height; scene: "village" }
                }
                Rectangle {
                    id: wipe
                    property real pos: 0.5
                    x: root.compareMode === "v" ? parent.width * pos - 1 : 0
                    y: root.compareMode === "h" ? parent.height * pos - 1 : 0
                    width: root.compareMode === "v" ? 2 : parent.width
                    height: root.compareMode === "h" ? 2 : parent.height
                    color: "#f2f2f2"
                }
                MouseArea { anchors.fill: parent; onPositionChanged: (m) => wipe.pos = Math.max(0, Math.min(1, root.compareMode === "v" ? m.x / width : m.y / height)) }
                Text { anchors { left: parent.left; top: parent.top; margins: 8 } text: "Reference"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: "#ffffff" }
                Text { anchors { right: parent.right; top: parent.top; margins: 8 } text: "Current"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: "#ffffff" }
            }
            Row {
                anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
                spacing: 6
                EdSegmented { model: ["Side by side", "Vertical split", "Horizontal split"]; currentIndex: ["side", "v", "h"].indexOf(root.compareMode); onActivated: (i) => root.compareMode = ["side", "v", "h"][i] }
                EdButton { text: "Match colour"; onClicked: Cmd.run("ui.workspace", { name: "Color", tab: "Match" }) }
            }
        }

        // trim mode: outgoing and incoming side of the cut
        Item {
            visible: root.mode === "trim"
            anchors { fill: parent; margins: 14 }
            Text { text: "Trimming the cut at 00:00:52:10 · V1"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody }
            Row {
                anchors.centerIn: parent
                anchors.verticalCenterOffset: -12
                spacing: 10
                Repeater {
                    model: [["Outgoing · Market_Interview_A", "market", "−00:00:00:06", root.trimType !== "in"], ["Incoming · Felucca_Wide", "felucca", "+00:00:00:06", root.trimType !== "out"]]
                    delegate: Column {
                        required property var modelData
                        spacing: 4
                        SceneFrame {
                            width: Math.min((stage.width - 60) / 2, (stage.height - 160) * root.aspect); height: width / root.aspect
                            scene: modelData[1]; opacity: modelData[3] ? 1 : 0.6
                            border.width: modelData[3] ? 3 : 1; border.color: modelData[3] ? Theme.accent : Theme.divider
                        }
                        Row { spacing: 8
                            Text { text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                            Text { text: modelData[2]; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.accentText } }
                    }
                }
            }
            Row {
                anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
                spacing: 6
                EdSegmented { model: ["Ripple out", "Roll", "Ripple in"]; currentIndex: ["out", "roll", "in"].indexOf(root.trimType); onActivated: (i) => { root.trimType = ["out", "roll", "in"][i]; Cmd.run("trim.setType", { type: root.trimType }) } }
                Item { width: 10; height: 1 }
                EdButton { text: "−5"; onClicked: Cmd.run("trim.nudge", { frames: -5 }) }
                EdButton { text: "−1"; onClicked: Cmd.run("trim.nudge", { frames: -1 }) }
                EdButton { text: "Add transition"; variant: "primary"; onClicked: Cmd.run("timeline.applyVideoTransition") }
                EdButton { text: "+1"; onClicked: Cmd.run("trim.nudge", { frames: 1 }) }
                EdButton { text: "+5"; onClicked: Cmd.run("trim.nudge", { frames: 5 }) }
                EdButton { text: "Done"; variant: "quiet"; onClicked: root.mode = "normal" }
            }
        }

        // slip / slide: four frames, both cuts at once
        Item {
            visible: root.mode === "slip" || root.mode === "slide"
            anchors { fill: parent; margins: 12 }
            readonly property var quad: root.mode === "slip"
                ? [["Previous clip · last frame", "market", "10:08:16:10", false], ["Next clip · first frame", "village", "00:00:00:00", false], ["Felucca · new in point", "felucca", "00:00:07:18", true], ["Felucca · new out point", "felucca", "00:00:27:06", true]]
                : [["Market · new out point", "market", "10:08:17:16", true], ["Village · new in point", "village", "00:00:01:06", true], ["Felucca · first frame", "felucca", "00:00:09:00", false], ["Felucca · last frame", "felucca", "00:00:28:12", false]]
            Grid {
                anchors.centerIn: parent
                anchors.verticalCenterOffset: -14
                columns: 2; spacing: 8
                Repeater {
                    model: parent.parent.quad
                    delegate: Column {
                        required property var modelData
                        spacing: 3
                        SceneFrame { width: Math.min((stage.width - 50) / 2, ((stage.height - 110) / 2) * root.aspect); height: width / root.aspect; scene: modelData[1]
                            border.width: modelData[3] ? 2 : 1; border.color: modelData[3] ? Theme.accent : Theme.divider }
                        Text { text: modelData[0] + " · " + modelData[2]; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: modelData[3] ? Theme.accentText : Theme.textSubdued }
                    }
                }
            }
            Row {
                anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
                spacing: 6
                EdSegmented { model: ["Slip (Y)", "Slide (U)"]; currentIndex: root.mode === "slip" ? 0 : 1; onActivated: (i) => root.mode = i === 0 ? "slip" : "slide" }
                EdButton { text: "−1"; onClicked: Cmd.run(root.mode + ".nudge", { frames: -1 }) }
                EdButton { text: "+1"; onClicked: Cmd.run(root.mode + ".nudge", { frames: 1 }) }
                EdButton { text: "Done"; variant: "quiet"; onClicked: root.mode = "normal" }
            }
        }

        // overlays: timecode and dropped-frame indicator
        Rectangle {
            visible: root.mode === "normal"
            x: 12; y: 10; width: tcLabel.implicitWidth + 12; height: 22; radius: Theme.radiusS; color: "#a6000000"
            Text { id: tcLabel; anchors.centerIn: parent; text: tc.toText(root.frames); font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textTitle }
        }
        Rectangle {
            visible: root.mode === "normal"
            anchors { right: parent.right; rightMargin: 12; top: parent.top; topMargin: 10 }
            width: dfText.implicitWidth + 24; height: 22; radius: Theme.radiusS; color: "#a6000000"
            Rectangle { x: 8; anchors.verticalCenter: parent.verticalCenter; width: 7; height: 7; radius: 4
                color: root.droppedFrames > 0 ? Theme.notice : root.playing ? "#18c16e" : "#6d6d6d" }
            Text { id: dfText; x: 19; anchors.verticalCenter: parent.verticalCenter
                text: root.droppedFrames > 0 ? root.droppedFrames + " frames dropped" : root.fps.toFixed(2) + " fps"
                font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textTitle }
            MouseArea { anchors.fill: parent; onClicked: { root.droppedFrames = 0; Cmd.run("viewer.resetDroppedFrames") } }
        }
        Row {   // drag video or audio only (Source viewer)
            visible: root.source === 0 && root.mode === "normal"
            anchors { left: parent.left; bottom: parent.bottom; margins: 10 }
            spacing: 4
            EdButton { text: "Video only"; iconName: "film"; size: 26; onClicked: Cmd.run("timeline.overwrite", { tracks: "video" }) }
            EdButton { text: "Audio only"; iconName: "wave"; size: 26; onClicked: Cmd.run("timeline.overwrite", { tracks: "audio" }) }
        }
    }

    // ── Transport, laid out like Premiere's Program Monitor ──────
    // timecode on the left and length on the right, a thin scrubber with the playhead, then small grey buttons
    // in the middle (no oversized play button).
    Item {
        id: transport
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 64
        TimecodeField {
            id: tc
            anchors { left: parent.left; leftMargin: 6; top: parent.top; topMargin: 2 }
            height: 20
            pixelSize: Theme.textXl
            frames: root.frames; fps: root.fps
            onSeek: (f) => { root.frames = f; Cmd.run("playback.seekFrames", { frames: f }) }
        }
        TabularText {
            anchors { right: parent.right; rightMargin: 10; verticalCenter: tc.verticalCenter }
            text: root.source === 0 && root.inOut !== "" ? root.inOut : root.duration
            pixelSize: Theme.textXl; color: Theme.textSubdued
        }
        Item {   // scrubber: ticks, the In/Out range, and the playhead
            id: scrub
            anchors { left: parent.left; right: parent.right; top: tc.bottom; topMargin: 4; leftMargin: 10; rightMargin: 10 }
            height: 12
            Repeater {
                model: 41
                Rectangle { required property int index; x: scrub.width * index / 40; y: index % 5 === 0 ? 2 : 6
                            width: 1; height: index % 5 === 0 ? 8 : 4; color: Theme.textDisabled; opacity: 0.6 }
            }
            Rectangle { visible: root.outPos > root.inPos; x: scrub.width * root.inPos; width: scrub.width * (root.outPos - root.inPos)
                        y: 9; height: 3; color: Theme.accentText; opacity: 0.6 }
            Rectangle {   // playhead
                x: scrub.width * root.progress - width / 2
                width: 9; height: 9; radius: 2; rotation: 45; y: 0
                color: Theme.accentText
            }
            MouseArea {
                anchors { fill: parent; topMargin: -3; bottomMargin: -3 }
                onPressed: (m) => { root.progress = Math.max(0, Math.min(1, m.x / width)); Cmd.run("playback.seek", { position: root.progress }) }
                onPositionChanged: (m) => { if (pressed) { root.progress = Math.max(0, Math.min(1, m.x / width)); Cmd.run("playback.seek", { position: root.progress }) } }
            }
        }
        Row {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 4 }
            spacing: 1
            EdIconButton { visible: root.width >= 520; iconName: "marker"; tip: "Add marker (M)"; onClicked: Cmd.run("marker.add") }
            EdIconButton { iconName: "markIn"; tip: "Mark in (I)"; onClicked: Cmd.run("mark.in") }
            EdIconButton { iconName: "markOut"; tip: "Mark out (O)"; onClicked: Cmd.run("mark.out") }
            Item { width: 8; height: 1 }
            EdIconButton { visible: root.width >= 460; iconName: "goIn"; tip: "Go to in (Shift+I)"; onClicked: Cmd.run("playback.goIn") }
            EdIconButton { iconName: "frameBack"; tip: "Step back one frame (Left)"; onClicked: Cmd.run("playback.stepFrames", { frames: -1 }) }
            EdIconButton { iconName: root.playing ? "pause" : "play"; tip: "Play / stop (Space)"
                           onClicked: { root.playing = !root.playing; Cmd.run("playback.toggle") } }
            EdIconButton { iconName: "frameFwd"; tip: "Step forward one frame (Right)"; onClicked: Cmd.run("playback.stepFrames", { frames: 1 }) }
            EdIconButton { visible: root.width >= 460; iconName: "goOut"; tip: "Go to out (Shift+O)"; onClicked: Cmd.run("playback.goOut") }
            Item { width: 8; height: 1 }
            EdIconButton { visible: root.width >= 560 && root.source === 0; iconName: "insert"; tip: "Insert (,)"; onClicked: Cmd.run("timeline.insert") }
            EdIconButton { visible: root.width >= 560 && root.source === 0; iconName: "overwrite"; tip: "Overwrite (.)"; onClicked: Cmd.run("timeline.overwrite") }
            EdIconButton { visible: root.width >= 560 && root.source === 1; iconName: "lift"; tip: "Lift (;)"; onClicked: Cmd.run("timeline.lift") }
            EdIconButton { visible: root.width >= 560 && root.source === 1; iconName: "extract"; tip: "Extract (')"; onClicked: Cmd.run("timeline.extract") }
            EdIconButton { visible: root.width >= 600; iconName: "camera"; tip: "Export frame (Shift+E)"; onClicked: Cmd.run("export.frame") }
            EdIconButton { visible: root.source === 0; iconName: "loop"; checkable: true; checked: root.loop; tip: "Loop"; onClicked: { root.loop = !root.loop; Cmd.run("playback.toggleLoop") } }
        }
    }
}

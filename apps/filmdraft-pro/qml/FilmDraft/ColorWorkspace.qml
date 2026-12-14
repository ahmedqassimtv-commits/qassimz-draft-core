import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Color workspace: shots, viewer with wipe / compare / solo, scopes, the operation stack
// (Clip → Group → Timeline, applied left to right), and the control tabs:
// Basic, Ranges, Hue shifts, Detail (two-way pads), Looks, Match, Map.
// Pad moves run color.set { op, control, x, y }.
Item {
    id: root
    property int currentShot: 3
    property int refShot: 0
    property string tab: "Basic"
    property string wipe: "v"
    property bool showWipe: true
    property bool compare: false
    property bool solo: false
    property string op: "c1"
    property string pad: "contrast"
    property bool padDragging: false
    property var shots: [["market", "CT", "Market_Interview_A"], ["title", "T", "Opening title"], ["drone", "CT", "Aswan_Drone_01"], ["felucca", "CGT", "Felucca_Wide"],
                         ["village", "GT", "Nubian_Village"], ["desert", "GT", "Desert_Road"], ["night", "GT", "City_Dusk"], ["market", "CT", "Market_Interview_B"]]
    property var ops: [["c1", "Clip", "Primary"], ["c2", "Clip", "Skin"], ["g1", "Group", "Warm river"], ["t1", "Timeline", "Nile base"], ["t2", "Timeline", "Film grain"]]
    readonly property var levelColour: ({ "Clip": Theme.levelClip, "Group": Theme.levelGroup, "Timeline": Theme.levelTimeline })
    readonly property var sets: ({
        "Basic": [["light", "Light", "black", "exposure", .44, .64, "+0.35 EV · −0.02", "waveform", Theme.accentText],
                  ["contrast", "Contrast", "pivot", "amount", .58, .70, "1.32 · pivot 0.42", "waveform", Theme.accentText],
                  ["wb", "White balance", "tint", "temperature", .52, .66, "+420 K · +3 tint", "vectorscope", "#ff8900"],
                  ["tone", "Tone balance", "magenta ↔ green", "warm ↕ cool", .60, .60, "hue 32° · 0.08", "vectorscope", "#da9f00"],
                  ["sat", "Saturation", "", "amount", .48, .72, "115%", "vectorscope", Theme.accentText]],
        "Ranges": [["shadows", "Shadows", "tint", "warm ↕ cool", .40, .42, "cool 0.06", "histogram", Theme.accentText],
                   ["mids", "Midtones", "tint", "warm ↕ cool", .50, .56, "neutral", "histogram", Theme.accentText],
                   ["highs", "Highlights", "tint", "warm ↕ cool", .58, .70, "warm 0.09", "histogram", "#ff8900"],
                   ["width", "Range width", "softness", "overlap", .52, .60, "0.30 · soft 0.4", "histogram", Theme.accentText]],
        "Hue shifts": [["hue", "Hue shift", "width", "shift", .36, .70, "orange → +8°", "curves", "#ff8900"],
                       ["hsat", "Saturation shift", "width", "amount", .50, .64, "orange 92%", "curves", "#ff8900"],
                       ["hlum", "Luma shift", "width", "amount", .52, .46, "blue −6%", "curves", Theme.accent]],
        "Detail": [["texture", "Texture", "size", "amount", .60, .66, "+18 · fine", "waveform", Theme.accentText],
                   ["sharp", "Sharpen", "radius", "amount", .40, .60, "+12 · 0.8 px", "waveform", Theme.accentText],
                   ["noise", "Noise", "detail", "reduce", .50, .48, "−22 · keep 60%", "waveform", Theme.accentText]] })
    readonly property var curPad: { const l = sets[tab] || []; for (const p of l) if (p[0] === pad) return p; return l.length ? l[0] : null }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 4

            EdPanel {   // shots
                Layout.preferredWidth: 176; Layout.fillHeight: true
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Shots · 8"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle } ]
                ListView {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    anchors { fill: parent; margins: 8 }
                    clip: true; spacing: 8
                    model: root.shots
                    delegate: Item {
                        required property int index
                        required property var modelData
                        width: ListView.view.width; height: width * 9 / 16 + 20
                        SceneFrame {
                            id: sf
                            width: parent.width; height: width * 9 / 16; radius: 6
                            scene: modelData[0]
                            border.width: index === root.currentShot ? 2 : root.compare && index === root.refShot ? 2 : 1
                            border.color: index === root.currentShot ? "#f2f2f2" : root.compare && index === root.refShot ? "#6bc7ff" : modelData[1].indexOf("G") >= 0 ? "#80e06400" : Theme.dividerSoft
                            Row { anchors { left: parent.left; top: parent.top; margins: 4 } spacing: 2
                                Repeater { model: modelData[1].split("")
                                    delegate: Rectangle { required property var modelData; width: 13; height: 13; radius: 3
                                        color: modelData === "C" ? Theme.levelClip : modelData === "G" ? Theme.levelGroup : Theme.levelTimeline
                                        Text { anchors.centerIn: parent; text: modelData; font.family: Theme.fontSans; font.pixelSize: 8; font.weight: Font.Bold; color: "#ffffff" } } } }
                        }
                        Text { anchors { top: sf.bottom; topMargin: 3 } text: String(index + 1).padStart(2, "0") + " · " + modelData[2]; width: parent.width; elide: Text.ElideRight
                            font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: index === root.currentShot ? Theme.textTitle : Theme.textSubdued }
                        MouseArea { anchors.fill: parent; onClicked: { root.currentShot = index; Cmd.run("color.selectShot", { index: index }) } }
                    }
                }
            }

            EdPanel {   // viewer
                Layout.fillWidth: true; Layout.fillHeight: true
                header: [
                    Row { x: 10; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                        Text { text: String(root.currentShot + 1).padStart(2, "0") + " · " + root.shots[root.currentShot][2]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: "00:01:24:12"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter } },
                    Row { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } spacing: 2
                        EdIconButton { iconName: "compare"; checkable: true; checked: root.wipe === "v" && root.showWipe; tip: "Vertical wipe"; onClicked: { root.wipe = "v"; root.showWipe = true } }
                        EdIconButton { iconName: "twoUp"; checkable: true; checked: root.wipe === "h" && root.showWipe; tip: "Horizontal wipe"; onClicked: { root.wipe = "h"; root.showWipe = true } }
                        EdIconButton { iconName: "eye"; checkable: true; checked: root.showWipe; tip: "Show the wipe (before / after)"; onClicked: root.showWipe = !root.showWipe }
                        EdIconButton { iconName: "fourUp"; checkable: true; checked: root.compare; tip: "Compare with other shots"; onClicked: root.compare = !root.compare }
                        EdIconButton { iconName: "layers"; checkable: true; checked: root.solo; tip: "Solo: hide titles and overlays above this clip"; onClicked: { root.solo = !root.solo; Cmd.run("color.toggleSolo") } } }
                ]
                Rectangle {
                    anchors.fill: parent
                    color: Theme.viewerBack
                    Item {
                        id: pic
                        anchors.centerIn: parent
                        anchors.verticalCenterOffset: root.compare ? -30 : 0
                        width: Math.min(parent.width - 24, (parent.height - (root.compare ? 90 : 24)) * 16 / 9); height: width * 9 / 16
                        SceneFrame { anchors.fill: parent; scene: root.shots[root.currentShot][0] }
                        Item {   // "before" half
                            visible: root.showWipe
                            clip: true
                            width: root.wipe === "v" ? parent.width * 0.5 : parent.width
                            height: root.wipe === "h" ? parent.height * 0.5 : parent.height
                            SceneFrame { width: pic.width; height: pic.height; scene: root.compare ? root.shots[root.refShot][0] : root.shots[root.currentShot][0]; dim: root.compare ? 0 : 0.25 }
                        }
                        Rectangle { visible: root.showWipe; x: root.wipe === "v" ? parent.width / 2 - 1 : 0; y: root.wipe === "h" ? parent.height / 2 - 1 : 0
                            width: root.wipe === "v" ? 2 : parent.width; height: root.wipe === "h" ? 2 : parent.height; color: "#f2f2f2" }
                        Text { visible: root.showWipe; anchors { left: parent.left; top: parent.top; margins: 8 } text: root.compare ? "Shot " + String(root.refShot + 1).padStart(2, "0") : "Before"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: "#ffffff" }
                        Text { visible: root.solo; anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 8 } text: "Solo · titles and overlays hidden"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: "#ffffff" }
                        ScopeView {   // floating scope while a pad is dragged
                            visible: root.padDragging && root.curPad !== null
                            anchors { right: parent.right; bottom: parent.bottom; margins: 10 }
                            width: 230; height: 170
                            kind: root.curPad ? root.curPad[7] : "waveform"
                            title: root.curPad ? root.curPad[1] : ""
                        }
                    }
                    Row {
                        visible: root.compare
                        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 10 }
                        spacing: 8
                        Text { text: "Compare with"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                        Repeater { model: [0, 1, 4]
                            delegate: SceneFrame { required property var modelData; width: 80; height: 45; radius: 4; scene: root.shots[modelData][0]
                                border.width: root.refShot === modelData ? 2 : 1; border.color: root.refShot === modelData ? "#6bc7ff" : Theme.divider
                                label: "Shot " + String(modelData + 1).padStart(2, "0")
                                MouseArea { anchors.fill: parent; onClicked: root.refShot = modelData } } }
                    }
                }
            }

            ColumnLayout {   // scopes
                Layout.preferredWidth: 250; Layout.maximumWidth: 250; Layout.fillWidth: false; Layout.fillHeight: true
                spacing: 4
                ScopeView { Layout.fillWidth: true; Layout.fillHeight: true; kind: "waveform"; title: "Waveform · luma"; readout: [["Contrast", "1.32"], ["Pivot", "0.42"]] }
                ScopeView { Layout.fillWidth: true; Layout.fillHeight: true; kind: "vectorscope"; title: "Vectorscope"; readout: [["Temp", "+420 K"], ["Tint", "+3"]] }
            }
        }

        // operation stack
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            radius: Theme.radiusPanel; color: Theme.layer1
            Row {
                anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                spacing: 6
                Text { text: "Operations · applied left to right"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter; rightPadding: 8 }
                Repeater {
                    model: root.ops
                    delegate: Row {
                        required property int index
                        required property var modelData
                        spacing: 6
                        readonly property bool newLevel: index === 0 || root.ops[index - 1][1] !== modelData[1]
                        Icon { visible: parent.newLevel && index > 0; name: "chevronRight"; size: 14; color: Theme.textDisabled; anchors.verticalCenter: parent.verticalCenter }
                        Rectangle { visible: parent.newLevel; height: 20; width: lv.implicitWidth + 12; radius: 4; color: root.levelColour[modelData[1]]; anchors.verticalCenter: parent.verticalCenter
                            Text { id: lv; anchors.centerIn: parent; text: modelData[1] === "Group" ? "Group · Golden hour" : modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; font.weight: Font.Medium; color: "#ffffff" } }
                        Rectangle {
                            height: 30; width: on.implicitWidth + 34; radius: Theme.radiusM
                            readonly property bool sel: root.op === modelData[0]
                            color: sel ? Qt.rgba(root.levelColour[modelData[1]].r, root.levelColour[modelData[1]].g, root.levelColour[modelData[1]].b, 0.25) : Theme.layer2
                            border.width: sel ? 1.5 : 1; border.color: sel ? root.levelColour[modelData[1]] : Theme.divider
                            Icon { x: 8; anchors.verticalCenter: parent.verticalCenter; name: "eye"; size: 13; color: root.levelColour[modelData[1]] }
                            Text { id: on; x: 26; anchors.verticalCenter: parent.verticalCenter; text: modelData[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle }
                            MouseArea { anchors.fill: parent; onClicked: { root.op = modelData[0]; Cmd.run("color.selectOperation", { id: modelData[0] }) } }
                        }
                        EdIconButton { visible: index === root.ops.length - 1 || root.ops[index + 1][1] !== modelData[1]; iconName: "plus"; size: 26; tip: "Add a " + modelData[1].toLowerCase() + " operation"
                            onClicked: Cmd.run("color.addOperation", { level: modelData[1] }) }
                    }
                }
            }
            EdButton { anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter } text: "Reset operation"; variant: "quiet"; iconName: "undo"; onClicked: Cmd.run("color.resetOperation", { id: root.op }) }
        }

        // controls
        EdPanel {
            Layout.fillWidth: true
            Layout.preferredHeight: 250
            header: [
                EdTabs { x: 12; model: ["Basic", "Ranges", "Hue shifts", "Detail", "Looks", "Match", "Map"]; currentIndex: model.indexOf(root.tab); onActivated: (i) => { root.tab = model[i]; const l = root.sets[root.tab]; if (l) root.pad = l[0][0] } },
                Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    text: "Editing · " + (root.ops.find((o) => o[0] === root.op) || ["", "", ""])[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
            ]
            Row {
                visible: root.sets[root.tab] !== undefined
                anchors { fill: parent; margins: 12 }
                spacing: 10
                Repeater {
                    model: root.sets[root.tab] || []
                    delegate: XYPad {
                        required property var modelData
                        width: Math.min(190, (parent.width - 40) / 5); height: parent.height
                        name: modelData[1]; xLabel: modelData[2]; yLabel: modelData[3]
                        xValue: modelData[4]; yValue: modelData[5]; valueText: modelData[6]; accent: modelData[8]
                        selected: root.pad === modelData[0]
                        onPickedPad: root.pad = modelData[0]
                        onDraggingChanged: root.padDragging = dragging
                        onMoved: (x, y) => Cmd.run("color.set", { op: root.op, control: modelData[0], x: x, y: y })
                    }
                }
            }
            ColorLooks { visible: root.tab === "Looks"; anchors.fill: parent }
            ColorMatch { visible: root.tab === "Match"; anchors.fill: parent }
            ColorMapView { visible: root.tab === "Map"; anchors.fill: parent }
        }
    }
}

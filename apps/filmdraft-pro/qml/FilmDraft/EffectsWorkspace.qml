import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Shapes

// Effects workspace: browser (video, audio, transitions, saved presets), program viewer,
// effect controls with keyframe lanes, the value graph and easing for the selected keyframe.
// Drag or double-click applies: effects.apply { name }. Parameters: effects.set { effect, param, value }.
Item {
    id: root
    property string kind: "Video"
    property string search: ""
    property real kfPos: 0.46
    property string easing: "Ease in and out"
    property var groups: ({
        "Video": [["Blur and sharpen", [["Gaussian blur", true, true], ["Directional blur", true, false], ["Sharpen", true, false]]],
                  ["Distort", [["Lens distortion", true, false], ["Warp stabilizer", false, true], ["Mirror", true, false]]],
                  ["Keying", [["Color key", true, false], ["Track matte", true, false]]], ["Stylize", [["Glow", true, false], ["Film grain", true, false]]]],
        "Audio": [["Repair", [["Reduce noise", false, false], ["De-hum", false, false]]], ["Dynamics", [["Compressor", false, false], ["Limiter", false, true]]], ["Space", [["Reverb", false, false]]]],
        "Transitions": [["Dissolve", [["Cross dissolve", true, true], ["Dip to black", true, false]]], ["Wipe", [["Push", true, false], ["Wipe", true, false]]], ["Zoom", [["Zoom through", true, false]]]],
        "Saved": [["My presets", [["Slow push in", true, true], ["Dream blur", true, true]]]] })
    property var controls: [
        { name: "Transform", on: true, params: [["Position", "1920, 1080", false], ["Scale", "112.0%", true], ["Rotation", "0.0°", false], ["Anchor", "1920, 1080", false]] },
        { name: "Colour balance", on: true, params: [["Temperature", "+420 K", false], ["Tint", "+3", false]] },
        { name: "Gaussian blur", on: true, params: [["Blurriness", "6.0", true], ["Dimensions", "Horizontal and vertical", false], ["Repeat edge pixels", "On", false]] } ]

    RowLayout {
        anchors.fill: parent
        spacing: 4
        EdPanel {   // browser
            Layout.preferredWidth: 300; Layout.fillHeight: true
            header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Effects"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle },
                      Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: "Drag onto a clip"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } ]
            ColumnLayout {
                anchors { fill: parent; margins: 10 }
                spacing: 8
                EdSearchField { Layout.fillWidth: true; placeholderText: "Search effects"; onTextChanged: root.search = text }
                EdSegmented { model: ["Video", "Audio", "Transitions", "Saved"]; currentIndex: model.indexOf(root.kind); onActivated: (i) => root.kind = model[i] }
                ListView {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    Layout.fillWidth: true; Layout.fillHeight: true
                    clip: true
                    model: root.groups[root.kind]
                    delegate: Column {
                        required property var modelData
                        width: ListView.view.width
                        Row { height: 30; spacing: 6
                            Icon { name: "chevronDown"; size: 12; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: modelData[1].length; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textDisabled; anchors.verticalCenter: parent.verticalCenter } }
                        Repeater {
                            model: modelData[1].filter((e) => root.search === "" || e[0].toLowerCase().indexOf(root.search.toLowerCase()) >= 0)
                            delegate: Rectangle {
                                required property var modelData
                                width: parent.width; height: 30; radius: Theme.radiusM
                                color: ea.containsMouse ? Theme.hover : "transparent"
                                Row { x: 20; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                                    Rectangle { width: 22; height: 16; radius: 4; color: root.kind === "Audio" ? "#09838e" : root.kind === "Transitions" ? "#393939" : "#4069fd"; opacity: 0.8; anchors.verticalCenter: parent.verticalCenter }
                                    Text { text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                                Row { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } spacing: 6
                                    Rectangle { visible: modelData[1]; width: 30; height: 16; radius: 3; color: "#003326"
                                        Text { anchors.centerIn: parent; text: "GPU"; font.family: Theme.fontMono; font.pixelSize: 8; color: "#18c16e" } }
                                    Icon { name: "star"; size: 12; color: modelData[2] ? "#f9ce00" : Theme.textDisabled } }
                                MouseArea { id: ea; anchors.fill: parent; hoverEnabled: true; onDoubleClicked: Cmd.run("effects.apply", { name: modelData[0] }) }
                            }
                        }
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 4
            EdPanel {
                Layout.fillWidth: true; Layout.fillHeight: true
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Program"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody },
                          Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: "00:00:" + (10 + Math.round(root.kfPos * 20)) + ":00"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.accentText } ]
                Rectangle { anchors.fill: parent; color: Theme.viewerBack
                    SceneFrame { anchors.centerIn: parent; width: Math.min(parent.width - 24, (parent.height - 24) * 16 / 9); height: width * 9 / 16; scene: "felucca" } }
            }
            EdPanel {   // keyframe
                Layout.fillWidth: true; Layout.preferredHeight: 170
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Selected keyframe · Scale"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle },
                          Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: (100 + root.kfPos * 24).toFixed(1) + "%"; font.family: Theme.fontMono; font.pixelSize: Theme.textL; color: Theme.accentText } ]
                RowLayout {
                    anchors { fill: parent; margins: 10 }
                    spacing: 12
                    Rectangle {   // value graph
                        Layout.fillWidth: true; Layout.fillHeight: true
                        radius: Theme.radiusM; color: Theme.pasteboard
                        clip: true
                        Shape {
                            id: graph
                            anchors.fill: parent
                            ShapePath { strokeColor: Theme.accentText; strokeWidth: 2; fillColor: "transparent"
                                startX: 10; startY: graph.height - 20
                                PathCubic { x: graph.width * root.kfPos; y: 20
                                    control1X: root.easing === "Linear" ? 10 : graph.width * root.kfPos * 0.6; control1Y: graph.height - 20
                                    control2X: root.easing === "Linear" ? graph.width * root.kfPos : graph.width * root.kfPos * 0.5; control2Y: 20 }
                                PathLine { x: graph.width - 10; y: 20 } }
                        }
                        Rectangle { x: parent.width * root.kfPos - 6; y: 14; width: 12; height: 12; rotation: 45; color: Theme.accent; border.width: 1.5; border.color: "#ffffff" }
                        Rectangle { x: 4; y: parent.height - 26; width: 12; height: 12; rotation: 45; color: "transparent"; border.width: 1.5; border.color: Theme.accentText }
                        MouseArea { anchors.fill: parent; onPositionChanged: (m) => { if (pressed) { root.kfPos = Math.max(0.1, Math.min(0.95, m.x / width)); Cmd.run("effects.moveKeyframe", { param: "Scale", position: root.kfPos }) } } }
                    }
                    Column {
                        Layout.preferredWidth: 220
                        spacing: 6
                        EdLabel { text: "Easing" }
                        Flow { width: parent.width; spacing: 4
                            Repeater { model: ["Linear", "Ease in", "Ease out", "Ease in and out", "Hold"]
                                delegate: Rectangle { required property var modelData; width: el.implicitWidth + 16; height: 24; radius: 12
                                    color: root.easing === modelData ? Theme.accentSubtle : "transparent"; border.width: 1; border.color: root.easing === modelData ? Theme.accent : Theme.divider
                                    Text { id: el; anchors.centerIn: parent; text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: root.easing === modelData ? Theme.accentText : Theme.textBody }
                                    MouseArea { anchors.fill: parent; onClicked: { root.easing = modelData; Cmd.run("effects.setEasing", { param: "Scale", easing: modelData }) } } } } }
                        Row { spacing: 4
                            EdButton { text: "Copy"; size: 26; onClicked: Cmd.run("effects.copyKeyframes") }
                            EdButton { text: "Reverse"; size: 26; onClicked: Cmd.run("effects.reverseKeyframes") } }
                    }
                }
            }
        }

        EdPanel {   // effect controls
            Layout.preferredWidth: 420; Layout.fillHeight: true
            header: [ Row { x: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 6
                Text { text: "Effect controls"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                Text { text: "· Felucca_Wide"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued } } ]
            Flickable {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                anchors { fill: parent; margins: 10 }
                contentHeight: ec.implicitHeight; clip: true
                Column {
                    id: ec
                    width: parent.width
                    spacing: 10
                    Repeater {
                        model: root.controls
                        delegate: Column {
                            required property var modelData
                            width: ec.width
                            spacing: 2
                            Row { spacing: 8; height: 28
                                Text { text: "fx"; font.family: Theme.fontMono; font.pixelSize: Theme.textS; font.weight: Font.Bold; color: Theme.accentText; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter } }
                            Repeater {
                                model: modelData.params
                                delegate: Item {
                                    required property var modelData
                                    width: ec.width; height: 28
                                    Text { anchors.verticalCenter: parent.verticalCenter; x: 16; width: 110; elide: Text.ElideRight; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
                                    Text { x: 130; anchors.verticalCenter: parent.verticalCenter; width: 100; elide: Text.ElideRight; text: modelData[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: modelData[2] ? Theme.accentText : Theme.textBody }
                                    Rectangle {   // keyframe lane
                                        x: 240; width: parent.width - 240; height: 18; anchors.verticalCenter: parent.verticalCenter; radius: 3; color: Theme.pasteboard
                                        Rectangle { visible: modelData[2]; x: 6; y: 5; width: 8; height: 8; rotation: 45; color: "transparent"; border.width: 1.5; border.color: Theme.accentText }
                                        Rectangle { visible: modelData[2]; x: parent.width * root.kfPos - 4; y: 5; width: 8; height: 8; rotation: 45; color: Theme.accent }
                                        Rectangle { x: parent.width * 0.42; width: 1; height: parent.height; color: Theme.accent; opacity: 0.6 }
                                    }
                                    MouseArea { x: 0; width: 240; height: parent.height; onDoubleClicked: Cmd.run("effects.toggleKeyframing", { param: modelData[0] }) }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

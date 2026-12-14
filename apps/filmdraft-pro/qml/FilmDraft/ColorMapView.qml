import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Color map: every shot and every operation in the order applied (Clip · Group · Timeline · Result),
// grade versions A / B, and grade history. Restoring runs color.restoreHistory { index }.
Item {
    id: root
    property int sel: 3
    property var rows: [["market", "Market_Interview_A", ["Primary", "Skin"], false], ["title", "Opening title", [], false], ["drone", "Aswan_Drone_01", ["Primary"], false],
                        ["felucca", "Felucca_Wide", ["Primary", "Skin"], true], ["village", "Nubian_Village", [], true], ["desert", "Desert_Road", [], true],
                        ["night", "City_Dusk", [], true], ["market", "Market_Interview_B", ["Primary"], false]]
    property var history: [["Contrast 1.32", "Primary · pad", "now"], ["Skin guard on", "Skin", "2 min"], ["Look: Golden river 80%", "Group · Golden hour", "6 min"], ["White balance +420 K", "Primary", "9 min"]]

    RowLayout {
        anchors { fill: parent; margins: 10 }
        spacing: 12
        Column {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 2
            Row {
                spacing: 0
                Repeater { model: [["Shot", 210], ["Clip", 190], ["Group", 150], ["Timeline", 150], ["Result", 80]]
                    delegate: Text { required property var modelData; width: modelData[1]; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } }
            }
            ListView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                width: parent.width; height: parent.height - 20
                clip: true
                model: root.rows
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: ListView.view.width; height: 24
                    color: index === root.sel ? "#14ffffff" : "transparent"
                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        Item { width: 210; height: 20
                            SceneFrame { width: 34; height: 19; radius: 3; scene: modelData[0] }
                            Text { x: 42; anchors.verticalCenter: parent.verticalCenter; text: String(index + 1).padStart(2, "0") + " " + modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textBody } }
                        Row { width: 190; spacing: 4
                            Repeater { model: modelData[2]; delegate: Rectangle { required property var modelData; width: ct.implicitWidth + 10; height: 18; radius: 3; color: "#2e4069fd"; border.width: 1; border.color: Theme.levelClip
                                Text { id: ct; anchors.centerIn: parent; text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: "#ffffff" } } }
                            Text { visible: modelData[2].length === 0; text: "no clip grade"; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textDisabled } }
                        Item { width: 150; height: 20
                            Rectangle { visible: modelData[3]; width: 136; height: 20; radius: 3; color: "#2ee06400"; border.width: 1; border.color: Theme.levelGroup
                                Text { anchors.centerIn: parent; text: "Golden hour"; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: "#ffffff" } } }
                        Rectangle { width: 136; height: 20; radius: 3; color: "#2e9d4ee4"; border.width: 1; border.color: Theme.levelTimeline
                            Text { anchors.centerIn: parent; text: "Nile base · Film grain"; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: "#ffffff" } }
                        Item { width: 14; height: 1 }
                        SceneFrame { width: 36; height: 20; radius: 3; scene: modelData[0]; tint: modelData[3] ? "#20ffb040" : "transparent" }
                    }
                    MouseArea { anchors.fill: parent; onClicked: root.sel = index }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: false; Layout.preferredWidth: 300; Layout.fillHeight: true
            spacing: 6
            Text { text: "Versions · " + root.rows[root.sel][1]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
            Row { spacing: 8
                Repeater { model: [["A · v2", "transparent"], ["B · v3 cooler", "#253060ff"]]
                    delegate: Column { required property var modelData; spacing: 3
                        SceneFrame { width: 140; height: 62; radius: 4; scene: root.rows[root.sel][0]; tint: modelData[1] }
                        Text { text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } } } }
            Row { spacing: 6
                EdButton { text: "Keep A"; size: 26; onClicked: Cmd.run("color.keepVersion", { version: "A" }) }
                EdButton { text: "Keep B"; size: 26; onClicked: Cmd.run("color.keepVersion", { version: "B" }) } }
            Text { text: "Grade history · double-click to restore"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
            Repeater { model: root.history
                delegate: Rectangle { required property int index; required property var modelData
                    Layout.fillWidth: true; height: 22; radius: 4; color: hm.containsMouse ? Theme.hover : "transparent"
                    Text { x: 4; anchors.verticalCenter: parent.verticalCenter; text: modelData[0] + " · " + modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textBody }
                    Text { anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } text: modelData[2]; font.family: Theme.fontMono; font.pixelSize: 9; color: Theme.textDisabled }
                    MouseArea { id: hm; anchors.fill: parent; hoverEnabled: true; onDoubleClicked: Cmd.run("color.restoreHistory", { index: index }) } } }
            Item { Layout.fillHeight: true }
        }
    }
}

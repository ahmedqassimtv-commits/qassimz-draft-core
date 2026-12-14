import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Titles workspace: templates (drag to the timeline), the title's layers, the program viewer with the
// title on the picture, and context-aware properties for the selected layer.
// Property edits run titles.set { layer, property, value }.
Item {
    id: root
    property string template: "Lower third"
    property string curLayerId: "name"
    property string nameText: "Amira Hassan"
    property string roleText: "Boat builder · Aswan"
    property var templates: [["Lower third", "#2a2118"], ["Opening title", "#0e1430"], ["Chapter", "#161616"], ["Location tag", "#1f2a1a"], ["Quote", "#231a24"], ["End credits", "#000000"]]
    property var layers: [["name", "type", "Name", "Text"], ["role", "type", "Role", "Text"], ["bar", "freeform", "Accent bar", "Shape"], ["panel", "layers", "Panel", "Shape"]]
    readonly property var curLayer: layers.find((l) => l[0] === curLayerId) || layers[0]
    readonly property bool isText: curLayer[3] === "Text"
    readonly property var sections: isText
        ? [ { title: "Text", rows: [["Font", "ZT Nature", "combo"], ["Weight", "SemiBold", "combo"], ["Size", "64 px", "num"], ["Tracking", "−1%", "num"], ["Colour", "#F2F2F2", "colour"]] },
            { title: "Arabic text", rows: [["Font", "Vazirmatn", "combo"], ["Direction", "Right to left", "combo"]] },
            { title: "Layout", rows: [["Position", "x 8% · y 72%", "num"], ["Align", "Left", "combo"], ["Max width", "44%", "num"]] },
            { title: "Animation", rows: [["In", "Slide up · 12 frames", "combo"], ["Out", "Fade · 8 frames", "combo"], ["Hold", "00:00:04:00", "num"]] } ]
        : [ { title: "Shape", rows: [["Fill", "#4069FD", "colour"], ["Width", "4 px", "num"], ["Height", "26%", "num"], ["Corner", "0", "num"]] },
            { title: "Layout", rows: [["Position", "x 8% · y 70%", "num"], ["Follow text height", "On", "combo"]] },
            { title: "Animation", rows: [["In", "Wipe up · 10 frames", "combo"], ["Out", "Fade · 8 frames", "combo"]] } ]

    RowLayout {
        anchors.fill: parent
        spacing: 4
        ColumnLayout {
            Layout.fillWidth: false; Layout.preferredWidth: 300; Layout.fillHeight: true
            spacing: 4
            EdPanel {
                Layout.fillWidth: true; Layout.fillHeight: true
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Title templates"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle },
                          Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: "Drag to timeline"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } ]
                GridView {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    anchors { fill: parent; margins: 8 }
                    clip: true
                    cellWidth: width / 2; cellHeight: cellWidth * 9 / 16 + 26
                    model: root.templates
                    delegate: Item {
                        required property var modelData
                        width: GridView.view.cellWidth; height: GridView.view.cellHeight
                        Rectangle {
                            id: tp
                            x: 3; y: 3; width: parent.width - 6; height: width * 9 / 16; radius: 6; color: modelData[1]
                            border.width: root.template === modelData[0] ? 2 : 1; border.color: root.template === modelData[0] ? Theme.accent : Theme.dividerSoft
                            // a sketch of each layout
                            Rectangle { visible: modelData[0] === "Lower third"; x: parent.width * .08; y: parent.height * .58; width: 3; height: parent.height * .26; color: Theme.accent }
                            Rectangle { visible: modelData[0] === "Lower third"; x: parent.width * .13; y: parent.height * .62; width: parent.width * .44; height: parent.height * .09; radius: 2; color: "#f2f2f2" }
                            Rectangle { visible: modelData[0] === "Lower third"; x: parent.width * .13; y: parent.height * .75; width: parent.width * .30; height: parent.height * .06; radius: 2; color: "#afafaf" }
                            Rectangle { visible: modelData[0] === "Opening title"; anchors.centerIn: parent; width: parent.width * .6; height: parent.height * .13; radius: 2; color: "#f2f2f2" }
                            Rectangle { visible: modelData[0] === "Chapter"; x: parent.width * .1; y: parent.height * .3; width: parent.width * .14; height: parent.height * .2; radius: 2; color: Theme.accent }
                            Rectangle { visible: modelData[0] === "Chapter"; x: parent.width * .1; y: parent.height * .56; width: parent.width * .5; height: parent.height * .1; radius: 2; color: "#f2f2f2" }
                            Rectangle { visible: modelData[0] === "Location tag"; x: parent.width * .56; y: parent.height * .12; width: parent.width * .36; height: parent.height * .14; radius: 8; color: "#a3000000"; border.width: 1; border.color: "#3dffffff" }
                            Rectangle { visible: modelData[0] === "Quote"; x: parent.width * .12; y: parent.height * .46; width: parent.width * .7; height: parent.height * .08; radius: 2; color: "#f2f2f2" }
                            Rectangle { visible: modelData[0] === "Quote"; x: parent.width * .12; y: parent.height * .22; width: parent.width * .1; height: parent.height * .18; radius: 2; color: "#ba3cce" }
                            Column { visible: modelData[0] === "End credits"; anchors.centerIn: parent; spacing: 4
                                Repeater { model: 3; delegate: Rectangle { required property int index; width: tp.width * (index === 1 ? .5 : .4); height: 4; radius: 2; color: index === 1 ? "#f2f2f2" : "#afafaf"; anchors.horizontalCenter: parent.horizontalCenter } } }
                        }
                        Text { anchors { left: tp.left; top: tp.bottom; topMargin: 4 } text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                        MouseArea { anchors.fill: parent; onClicked: root.template = modelData[0]; onDoubleClicked: Cmd.run("titles.addToTimeline", { template: modelData[0] }) }
                    }
                }
            }
            EdPanel {
                Layout.fillWidth: true; Layout.preferredHeight: 190
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Layers · " + root.template; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle } ]
                Column {
                    anchors { fill: parent; margins: 8 }
                    spacing: 2
                    Repeater {
                        model: root.layers
                        delegate: Rectangle {
                            required property var modelData
                            width: parent.width; height: 30; radius: Theme.radiusM
                            color: root.curLayerId === modelData[0] ? Theme.accent : la.containsMouse ? Theme.hover : "transparent"
                            Row { x: 8; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                                Icon { name: "eye"; size: 13; color: root.curLayerId === modelData[0] ? "#ffffff" : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                                Icon { name: modelData[1]; size: 14; color: root.curLayerId === modelData[0] ? "#ffffff" : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: modelData[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: root.curLayerId === modelData[0] ? "#ffffff" : Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                            MouseArea { id: la; anchors.fill: parent; hoverEnabled: true; onClicked: root.curLayerId = modelData[0] }
                        }
                    }
                }
            }
        }

        EdPanel {   // program
            Layout.fillWidth: true; Layout.fillHeight: true
            header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Program"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody },
                      Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: "00:00:03:10"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.accentText } ]
            Rectangle {
                anchors.fill: parent; color: Theme.viewerBack
                SceneFrame {
                    id: prog
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 24, (parent.height - 24) * 16 / 9); height: width * 9 / 16
                    scene: "market"
                    Rectangle { x: parent.width * .08; y: parent.height * .70; width: 4; height: parent.height * .16; color: Theme.accent
                        border.width: root.curLayerId === "bar" ? 1 : 0; border.color: "#ffffff" }
                    Column {
                        x: parent.width * .08 + 16; y: parent.height * .70
                        Text { text: root.nameText; font.family: Theme.fontSans; font.pixelSize: prog.height * 0.06; font.weight: Font.DemiBold; color: "#f2f2f2" }
                        Text { text: root.roleText; font.family: Theme.fontSans; font.pixelSize: prog.height * 0.035; color: "#dbdbdb" }
                    }
                    Rectangle {   // selection outline on the chosen text layer
                        visible: root.curLayerId === "name" || root.curLayerId === "role"
                        x: parent.width * .08 + 12; y: parent.height * (root.curLayerId === "name" ? .695 : .77)
                        width: parent.width * .42; height: parent.height * (root.curLayerId === "name" ? .075 : .05)
                        color: "transparent"; border.width: 1; border.color: Theme.accentText
                        Rectangle { anchors { left: parent.left; bottom: parent.top; bottomMargin: 2 } width: sl.implicitWidth + 8; height: 16; radius: 3; color: Theme.accent
                            Text { id: sl; anchors.centerIn: parent; text: root.curLayer[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: "#ffffff" } }
                    }
                }
            }
        }

        EdPanel {   // properties
            Layout.preferredWidth: 320; Layout.fillHeight: true
            header: [ Column { x: 12; anchors.verticalCenter: parent.verticalCenter
                Text { text: "Properties"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                Text { text: root.curLayer[3] + " · " + root.curLayer[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textSubdued } } ]
            Flickable {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                anchors { fill: parent; margins: 12; bottomMargin: 54 }
                contentHeight: pc.implicitHeight; clip: true
                Column {
                    id: pc
                    width: parent.width
                    spacing: 6
                    EdTextField { visible: root.isText; width: parent.width; text: root.curLayerId === "role" ? root.roleText : root.nameText
                        onTextEdited: { if (root.curLayerId === "role") root.roleText = text; else root.nameText = text; Cmd.run("titles.set", { layer: root.curLayerId, property: "text", value: text }) } }
                    Repeater {
                        model: root.sections
                        delegate: Column {
                            required property var modelData
                            width: pc.width
                            spacing: 4
                            Text { text: modelData.title; topPadding: 8; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold; color: Theme.textTitle }
                            Repeater {
                                model: modelData.rows
                                delegate: Item {
                                    required property var modelData
                                    width: pc.width; height: 30
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textSubdued }
                                    Loader {
                                        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                                        width: 160
                                        sourceComponent: modelData[2] === "combo" ? comboC : modelData[2] === "colour" ? colourC : numC
                                        property var row: modelData
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Component { id: comboC; EdCombo { options: [parent.row[1], "—"]; value: parent.row[1]; onPicked: (v) => Cmd.run("titles.set", { layer: root.curLayerId, property: parent.row[0], value: v }) } }
            Component { id: numC; EdTextField { mono: true; text: parent.row[1]; horizontalAlignment: TextInput.AlignRight; onEditingFinished: Cmd.run("titles.set", { layer: root.curLayerId, property: parent.row[0], value: text }) } }
            Component { id: colourC; Row { spacing: 6; layoutDirection: Qt.RightToLeft
                Rectangle { width: 22; height: 22; radius: 4; color: parent.parent.row[1]; border.width: 1; border.color: Theme.divider }
                Text { text: parent.parent.row[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter } } }
            Row {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 12 }
                spacing: 6
                EdButton { text: "Save as template"; onClicked: Cmd.run("titles.saveTemplate", { template: root.template }) }
                EdButton { text: "Apply to all 6"; variant: "primary"; onClicked: Cmd.run("titles.applyToAll", { template: root.template }) }
            }
        }
    }
}

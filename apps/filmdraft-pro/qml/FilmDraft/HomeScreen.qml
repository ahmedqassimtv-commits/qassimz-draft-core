import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Home (Part 2): navigation, new / open, templates, recent projects.
// The engine fills `recent` and `templates`; opening runs project.open / project.createFromTemplate.
Rectangle {
    id: root
    color: Theme.pasteboard
    property string userName: "[YOUR NAME]"
    property string version: "Version " + (Qt.application.version !== "" ? Qt.application.version : "dev")
    property int navIndex: 0
    property var nav: [ ["home", "Home"], ["clock", "Recent"], ["star", "Templates"], ["cloud", "Cloud projects"], ["info", "Learn"] ]
    property var templates: [
        { name: "Blank 16:9", spec: "3840×2160 · 25", w: 64, h: 36, c: "#8a8a8a", bg: "#1b1b1b" },
        { name: "Documentary", spec: "3840×2160 · 25", w: 64, h: 36, c: "#5681ff", bg: "#0c2175" },
        { name: "Vertical 9:16", spec: "1080×1920 · 30", w: 28, h: 50, c: "#d549eb", bg: "#4f005f" },
        { name: "Square 1:1", spec: "1080×1080 · 30", w: 44, h: 44, c: "#0cad8e", bg: "#00322c" },
        { name: "Interview", spec: "1920×1080 · 25", w: 64, h: 36, c: "#c7a370", bg: "#3a280e" },
        { name: "Cinema 2.39:1", spec: "4096×1716 · 24", w: 72, h: 30, c: "#f37500", bg: "#501b00" } ]
    property var recent: [
        { name: "Nile Documentary", when: "Edited 12 minutes ago", scene: "felucca", len: "00:24:10" },
        { name: "Aswan drone reel", when: "Yesterday", scene: "drone", len: "00:01:30" },
        { name: "Market interviews", when: "3 days ago", scene: "market", len: "00:42:05" },
        { name: "Village stories · vertical", when: "Last week", scene: "village", len: "00:00:58" },
        { name: "Title sequence tests", when: "Last week", scene: "title", len: "00:00:20" },
        { name: "Felucca timelapse", when: "2 weeks ago", scene: "felucca", len: "00:03:12" },
        { name: "Fields from above", when: "2 weeks ago", scene: "drone", len: "00:05:44" },
        { name: "Spice market B-roll", when: "Last month", scene: "market", len: "00:11:27" } ]
    signal openProject(string name)

    RowLayout {
        anchors { fill: parent; margins: 4 }
        spacing: 4

        Rectangle {   // side navigation
            Layout.fillHeight: true
            Layout.preferredWidth: 240
            radius: Theme.radiusPanel
            color: Theme.layer1
            ColumnLayout {
                anchors { fill: parent; margins: 16 }
                spacing: 6
                Row {
                    spacing: 10
                    // product symbol straight on the interface background, no coloured tile
                    ProductSymbol { size: 32; anchors.verticalCenter: parent.verticalCenter }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        Text { text: "FilmDraft Pro"; font.family: Theme.fontSans; font.pixelSize: Theme.titleS; font.weight: Font.DemiBold; color: Theme.textTitle }
                        Text { text: root.version; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                    }
                }
                Item { Layout.preferredHeight: 12 }
                EdButton { Layout.fillWidth: true; text: "New project"; iconName: "plus"; variant: "primary"; size: 34; onClicked: Cmd.run("ui.dialog", { name: "newProject" }) }
                EdButton { Layout.fillWidth: true; text: "Open project…"; iconName: "folder"; size: 34; onClicked: Cmd.run("project.open") }
                Item { Layout.preferredHeight: 10 }
                Repeater {
                    model: root.nav
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        Layout.fillWidth: true
                        height: 34; radius: Theme.radiusL
                        color: index === root.navIndex ? Theme.controlHigh : navArea.containsMouse ? Theme.hover : "transparent"
                        Row {
                            anchors { left: parent.left; leftMargin: 10; verticalCenter: parent.verticalCenter }
                            spacing: 10
                            Icon { name: modelData[0]; size: 16; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter }
                        }
                        MouseArea { id: navArea; anchors.fill: parent; hoverEnabled: true; onClicked: root.navIndex = index }
                    }
                }
                Item { Layout.fillHeight: true }
                Row {
                    spacing: 10
                    Rectangle { width: 30; height: 30; radius: 15; color: Theme.controlHigh; Icon { anchors.centerIn: parent; name: "user"; size: 16; color: Theme.textBody } }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: root.userName; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody }
                }
                Text { text: "An EffectDraft product"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textDisabled }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radiusPanel
            color: Theme.layer1
            Flickable {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                anchors { fill: parent; margins: 28 }
                contentHeight: col.implicitHeight
                clip: true
                ScrollBar.vertical: ScrollBar {}
                Column {
                    id: col
                    width: parent.width
                    spacing: 18
                    Text { text: "Welcome back"; font.family: Theme.fontSans; font.pixelSize: 28; font.weight: Font.DemiBold; color: Theme.textTitle }
                    Text { text: "Start from a template"; font.family: Theme.fontSans; font.pixelSize: Theme.titleS; font.weight: Font.Medium; color: Theme.textBody }
                    Grid {
                        width: parent.width
                        columns: Math.max(3, Math.floor(width / 190))
                        spacing: 12
                        Repeater {
                            model: root.templates
                            delegate: Rectangle {
                                required property var modelData
                                width: (col.width - 12 * (parent.columns - 1)) / parent.columns
                                height: 132; radius: Theme.radiusPanel
                                color: tArea.containsMouse ? Theme.controlHigh : Theme.layer2
                                border.width: 1; border.color: Theme.dividerSoft
                                Rectangle {
                                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
                                    height: 76; radius: Theme.radiusL; color: modelData.bg
                                    Rectangle { anchors.centerIn: parent; width: modelData.w; height: modelData.h; radius: 4; color: "transparent"; border.width: 2; border.color: modelData.c }
                                }
                                Column {
                                    anchors { left: parent.left; leftMargin: 12; bottom: parent.bottom; bottomMargin: 10 }
                                    Text { text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                                    Text { text: modelData.spec; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                                }
                                MouseArea { id: tArea; anchors.fill: parent; hoverEnabled: true; onClicked: Cmd.run("ui.dialog", { name: "newProject", template: modelData.name }) }
                            }
                        }
                    }
                    Item { width: 1; height: 6 }
                    Text { text: "Recent projects"; font.family: Theme.fontSans; font.pixelSize: Theme.titleS; font.weight: Font.Medium; color: Theme.textBody }
                    Grid {
                        width: parent.width
                        columns: Math.max(3, Math.floor(width / 230))
                        spacing: 14
                        Repeater {
                            model: root.recent
                            delegate: Item {
                                required property var modelData
                                width: (col.width - 14 * (parent.columns - 1)) / parent.columns
                                height: width * 9 / 16 + 50
                                SceneFrame {
                                    id: thumb
                                    width: parent.width; height: parent.width * 9 / 16
                                    radius: Theme.radiusL
                                    scene: modelData.scene || "felucca"
                                    source: modelData.thumb || ""
                                    border.width: rArea.containsMouse ? 2 : 0; border.color: Theme.accent
                                    Rectangle {
                                        anchors { right: parent.right; bottom: parent.bottom; margins: 6 }
                                        width: lenText.implicitWidth + 10; height: 18; radius: 4; color: "#b3000000"
                                        Text { id: lenText; anchors.centerIn: parent; text: modelData.len; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: "#ffffff" }
                                    }
                                }
                                Column {
                                    anchors { top: thumb.bottom; topMargin: 8 }
                                    Text { text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                                    Text { text: modelData.when; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
                                }
                                MouseArea { id: rArea; anchors.fill: parent; hoverEnabled: true; onClicked: root.openProject(modelData.name) }
                            }
                        }
                    }
                }
            }
        }
    }
}

import QtQuick
import QtQuick.Layouts

// New project (Part 2): name, location, template, import options, settings summary.
// Accept runs project.create { name, location, template, importNow, timelineFromMedia, copyMedia }.
EdDialog {
    id: dlg
    title: "New project"
    acceptText: "Create project"
    width: 860; height: 600
    property string template: "Documentary"
    property alias projectName: nameField.text
    property alias location: locField.text   // the engine fills this in (default folder, Browse…)
    property var templates: [["Blank 16:9", "3840×2160 · 25", 32, 18], ["Documentary", "3840×2160 · 25", 32, 18], ["Vertical 9:16", "1080×1920 · 30", 12, 22],
                             ["Square 1:1", "1080×1080 · 30", 18, 18], ["Interview", "1920×1080 · 25", 32, 18], ["Cinema 2.39:1", "4096×1716 · 24", 32, 13]]
    property var summary: [["Frame size", "3840 × 2160"], ["Frame rate", "25.00 fps"], ["Pixel aspect", "Square 1.0"], ["Audio", "48 kHz · Stereo"],
                           ["Colour space", "Rec. 709"], ["Timecode", "Non-drop"], ["Auto save", "Every 5 min"]]
    onAccepted: Cmd.run("project.create", { name: nameField.text, location: locField.text, template: dlg.template,
                                            importNow: importNow.checked, timelineFromMedia: autoTimeline.checked, copyMedia: copyMedia.checked })

    RowLayout {
        anchors { fill: parent; margins: 20 }
        spacing: 24
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10
            EdLabel { text: "Project name" }
            EdTextField { id: nameField; Layout.fillWidth: true; text: "Nile Documentary" }
            EdLabel { text: "Location" }
            RowLayout {
                Layout.fillWidth: true
                EdTextField { id: locField; Layout.fillWidth: true; mono: true; text: "D:\\Projects\\Nile" }
                EdButton { text: "Browse…"; onClicked: Cmd.run("project.chooseLocation") }
            }
            EdLabel { text: "Template" }
            GridLayout {
                Layout.fillWidth: true
                columns: 2; columnSpacing: 8; rowSpacing: 8
                Repeater {
                    model: dlg.templates
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool on: dlg.template === modelData[0]
                        Layout.fillWidth: true
                        height: 52; radius: Theme.radiusL
                        color: on ? Theme.accentSubtle : Theme.layer2
                        border.width: 1; border.color: on ? Theme.accent : Theme.dividerSoft
                        Row {
                            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                            spacing: 10
                            Rectangle { width: modelData[2]; height: modelData[3]; radius: 3; color: "transparent"; border.width: 1.5; border.color: on ? Theme.accentText : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                Text { text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: on ? Theme.accentText : Theme.textTitle }
                                Text { text: modelData[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                            }
                        }
                        MouseArea { anchors.fill: parent; onClicked: dlg.template = modelData[0] }
                    }
                }
            }
            Item { Layout.preferredHeight: 4 }
            EdCheck { id: importNow; text: "Import media now"; checked: true; hint: "opens the media browser" }
            EdCheck { id: autoTimeline; text: "Create a timeline from the imported media"; checked: true }
            EdCheck { id: copyMedia; text: "Copy media into the project folder"; checked: false }
            Item { Layout.fillHeight: true }
        }
        Rectangle {
            Layout.preferredWidth: 280
            Layout.fillHeight: true
            radius: Theme.radiusPanel
            color: Theme.layer2
            Column {
                anchors { fill: parent; margins: 16 }
                spacing: 6
                Text { text: dlg.template + " settings"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.Medium; color: Theme.textTitle }
                Item { width: 1; height: 6 }
                Repeater { model: dlg.summary; delegate: KeyValue { required property var modelData; width: parent.width; k: modelData[0]; v: modelData[1] } }
                Item { width: 1; height: 8 }
                Text { width: parent.width; wrapMode: Text.WordWrap; text: "Change any of these later in Timeline › Timeline settings."; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
            }
        }
    }
}

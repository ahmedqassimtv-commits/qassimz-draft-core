import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// New timeline (Part 3): presets by group, preview of the frame shape, specs, social formats, track setup.
// Accept runs timeline.create { name, preset }.
EdDialog {
    id: dlg
    title: "New timeline"
    acceptText: "Create timeline"
    extraButtons: ["Save preset…"]
    width: 1000; height: 640
    property string preset: "UHD 2160p 25"
    property var groups: [
        { name: "Broadcast", items: [["HD 1080p 25", "25p", "1920 × 1080", "16:9", "Full HD for television and the web at 25 frames per second."],
                                     ["UHD 2160p 25", "25p", "3840 × 2160", "16:9", "Ultra HD at 25 frames per second, with 48 kHz stereo audio. Matches 4K footage from most cameras."],
                                     ["HD 1080p 29.97", "29.97p", "1920 × 1080", "16:9", "Full HD at the 29.97 frame rate used across the Americas and Japan."]] },
        { name: "Cinema", items: [["DCI 4K 24", "24p", "4096 × 2160", "1.90:1", "Digital cinema 4K container at 24 frames per second."],
                                  ["Scope 2.39:1", "24p", "4096 × 1716", "2.39:1", "Widescreen cinema framing."]] },
        { name: "Social", items: [["Vertical 9:16", "30p", "1080 × 1920", "9:16", "Full-screen vertical video for short-form platforms."],
                                  ["Square 1:1", "30p", "1080 × 1080", "1:1", "Square video for feeds."],
                                  ["Portrait 4:5", "30p", "1080 × 1350", "4:5", "Tall feed video."]] },
        { name: "My presets", items: [["Nile master", "25p", "3840 × 2160", "16:9", "Your saved preset: UHD 25p, Rec. 709, six video and six audio tracks."]] } ]
    readonly property var sel: {
        for (const g of groups) for (const p of g.items) if (p[0] === preset) return { group: g.name, name: p[0], fps: p[1], size: p[2], ar: p[3], desc: p[4] }
        return { group: "", name: "", fps: "", size: "", ar: "16:9", desc: "" }
    }
    readonly property real arW: sel.ar.split(":")[0]
    readonly property real arH: sel.ar.split(":")[1]
    onAccepted: Cmd.run("timeline.create", { name: nameField.text, preset: dlg.preset })
    onExtraClicked: (l) => Cmd.run("timeline.savePreset", { preset: dlg.preset })

    RowLayout {
        anchors { fill: parent; margins: 16 }
        spacing: 16
        Rectangle {   // preset list
            Layout.preferredWidth: 300
            Layout.fillHeight: true
            radius: Theme.radiusPanel; color: Theme.layer2
            ListView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                anchors { fill: parent; margins: 8 }
                clip: true
                model: dlg.groups
                delegate: Column {
                    required property var modelData
                    width: ListView.view.width
                    Row {
                        height: 30; spacing: 6
                        Icon { name: "chevronDown"; size: 12; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                        Icon { name: "folder"; size: 14; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter }
                    }
                    Repeater {
                        model: modelData.items
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool on: dlg.preset === modelData[0]
                            width: parent.width; height: 30; radius: Theme.radiusM
                            color: on ? Theme.accent : pa.containsMouse ? Theme.hover : "transparent"
                            Text { x: 30; anchors.verticalCenter: parent.verticalCenter; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: on ? "#ffffff" : Theme.textBody }
                            Text { anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter } text: modelData[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: on ? "#ffffff" : Theme.textSubdued }
                            MouseArea { id: pa; anchors.fill: parent; hoverEnabled: true; onClicked: dlg.preset = modelData[0] }
                        }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 170
                radius: Theme.radiusPanel; color: Theme.layer2
                Rectangle {
                    anchors.centerIn: parent
                    readonly property real k: Math.min(220 / dlg.arW, 130 / dlg.arH)
                    width: dlg.arW * k; height: dlg.arH * k
                    radius: 4; color: "#144069fd"; border.width: 2; border.color: Theme.accent
                    Text { anchors.centerIn: parent; text: dlg.sel.ar; font.family: Theme.fontMono; font.pixelSize: Theme.textL; color: Theme.accentText }
                }
                Text { x: 14; y: 10; text: dlg.sel.group + " · " + dlg.sel.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
            }
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: dlg.sel.desc; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody }
            GridLayout {
                Layout.fillWidth: true
                columns: 2; columnSpacing: 24; rowSpacing: 0
                Repeater {
                    model: [["Frame size", dlg.sel.size], ["Frame rate", dlg.sel.fps], ["Pixel aspect", "Square 1.0"], ["Fields", "Progressive"],
                            ["Audio", "48 kHz · Stereo"], ["Colour space", "Rec. 709"], ["Video tracks", "3"], ["Audio tracks", "3 · Stereo"],
                            ["Timecode display", "Timecode " + dlg.sel.fps.replace("p", "")], ["Preview format", "ProRes 422 LT"]]
                    delegate: KeyValue { required property var modelData; Layout.fillWidth: true; k: modelData[0]; v: modelData[1] }
                }
            }
            EdLabel { text: "Social formats" }
            Row {
                spacing: 8
                Repeater {
                    model: [["Vertical 9:16", 8, 14], ["Square 1:1", 12, 12], ["Portrait 4:5", 11, 13.6], ["Landscape 16:9", 18, 10], ["Story 9:16 · 60s", 8, 14]]
                    delegate: Rectangle {
                        required property var modelData
                        width: sl.implicitWidth + 40; height: 30; radius: 15
                        color: "transparent"; border.width: 1; border.color: Theme.divider
                        Row { anchors.centerIn: parent; spacing: 8
                            Rectangle { width: modelData[1]; height: modelData[2]; radius: 2; color: "transparent"; border.width: 1.5; border.color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                            Text { id: sl; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                        MouseArea { anchors.fill: parent; onClicked: dlg.preset = modelData[0].indexOf("Vertical") === 0 ? "Vertical 9:16" : modelData[0].indexOf("Square") === 0 ? "Square 1:1" : modelData[0].indexOf("Portrait") === 0 ? "Portrait 4:5" : "HD 1080p 25" }
                    }
                }
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                Layout.fillWidth: true
                EdLabel { text: "Timeline name" }
                EdTextField { id: nameField; Layout.fillWidth: true; text: "Rough cut 4" }
            }
        }
    }
}

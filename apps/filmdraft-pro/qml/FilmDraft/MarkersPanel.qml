import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Markers (Part 29): list with colour filter, and the selected marker's editor.
// markers: [{ colour, name, type, note, tin, dur, scene }]. Edits run marker.update { index, field, value }.
Rectangle {
    id: root
    color: Theme.layer1
    radius: Theme.radiusPanel
    property string timelineName: "Rough cut 3"
    property var markers: [
        { colour: "#5681ff", name: "Opening", type: "Chapter", note: "Chapter 1 · shown in exported chapters", tin: "00:00:18:00", dur: "Point", scene: "title" },
        { colour: "#18c16e", name: "Tighten cut", type: "Comment", note: "Trim two seconds from the start of the drone shot", tin: "00:00:48:02", dur: "Point", scene: "drone" },
        { colour: "#f9ce00", name: "Replace music hit", type: "To-do", note: "The cymbal lands a beat after the cut to the felucca. Try the alt take from the score bin.", tin: "00:01:13:04", dur: "00:00:12:00", scene: "felucca" },
        { colour: "#ff3377", name: "Village website", type: "Web link", note: "Opens the village co-op page during playback in the export", tin: "00:01:42:10", dur: "Point", scene: "village" },
        { colour: "#f9ce00", name: "Clip: lens flare", type: "Clip marker", note: "On Market_Interview_A · 00:00:09:12 into the clip", tin: "00:00:09:12", dur: "Point", scene: "market" } ]
    property int current: 2
    property var hiddenColours: ({})
    readonly property var sel: markers[current] || markers[0] || ({ tin: "", name: "", dur: "", note: "", colour: "", type: "" })
    readonly property var types: ["Comment", "Chapter", "To-do", "Web link", "Segmentation"]

    RowLayout {
        anchors { fill: parent; margins: 10 }
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Text { text: "Markers"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                Text { text: root.timelineName + " · " + root.markers.length; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
                Item { Layout.fillWidth: true }
                Repeater {
                    model: Theme.markerColours.slice(0, 5)
                    delegate: Rectangle {
                        required property var modelData
                        width: 18; height: 18; radius: 5; color: modelData
                        opacity: root.hiddenColours[modelData] ? 0.25 : 1
                        MouseArea { anchors.fill: parent; onClicked: { const h = Object.assign({}, root.hiddenColours); h[modelData] = !h[modelData]; root.hiddenColours = h } }
                    }
                }
                EdIconButton { iconName: "plus"; tip: "Add marker (M)"; onClicked: Cmd.run("marker.add") }
            }
            ListView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                model: root.markers
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    visible: !root.hiddenColours[modelData.colour]
                    width: ListView.view.width; height: visible ? 56 : 0
                    color: index === root.current ? Theme.accentSubtle : ma.containsMouse ? Theme.hover : "transparent"
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.dividerSoft }
                    Row {
                        anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
                        spacing: 10
                        Rectangle { width: 4; height: 40; radius: 2; color: modelData.colour }
                        SceneFrame { width: 64; height: 36; radius: 3; scene: modelData.scene; anchors.verticalCenter: parent.verticalCenter }
                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            Row { spacing: 8
                                Text { text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                                Text { text: modelData.type; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } }
                            Text { width: root.width * 0.45; elide: Text.ElideRight; text: modelData.note; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
                        }
                    }
                    Column {
                        anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        Text { anchors.right: parent.right; text: modelData.tin; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textBody }
                        Text { anchors.right: parent.right; text: modelData.dur; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                    }
                    MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true
                        onClicked: root.current = index
                        onDoubleClicked: Cmd.run("playback.goToMarker", { index: index }) }
                }
            }
        }
        Rectangle {   // editor
            Layout.preferredWidth: 300; Layout.fillHeight: true
            radius: Theme.radiusL; color: Theme.layer2
            Text {
                visible: root.markers.length === 0
                anchors { top: parent.top; topMargin: 18; horizontalCenter: parent.horizontalCenter }
                text: "No markers"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued
            }
            Flickable {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                visible: root.markers.length > 0
                anchors { fill: parent; margins: 12 }
                contentHeight: ed.implicitHeight
                clip: true
                Column {
                    id: ed
                    width: parent.width
                    spacing: 8
                    Row { spacing: 8
                        Text { text: "Marker"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                        Text { text: root.sel.tin; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.accentText; anchors.baseline: parent.children[0].baseline } }
                    EdLabel { text: "Name" }
                    EdTextField { width: parent.width; text: root.sel.name; onEditingFinished: Cmd.run("marker.update", { index: root.current, field: "name", value: text }) }
                    EdLabel { text: "Duration" }
                    EdTextField { width: parent.width; mono: true; text: root.sel.dur; onEditingFinished: Cmd.run("marker.update", { index: root.current, field: "duration", value: text }) }
                    EdLabel { text: "Comments" }
                    Rectangle {
                        width: parent.width; height: 70; radius: Theme.radiusM; color: Theme.pasteboard; border.width: 1; border.color: Theme.dividerSoft
                        TextEdit { anchors { fill: parent; margins: 8 } text: root.sel.note; wrapMode: TextEdit.WordWrap; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle
                            onEditingFinished: Cmd.run("marker.update", { index: root.current, field: "note", value: text }) }
                    }
                    EdLabel { text: "Colour" }
                    Row { spacing: 6
                        Repeater { model: Theme.markerColours
                            delegate: Rectangle { required property var modelData; width: 24; height: 24; radius: 6; color: modelData
                                border.width: root.sel.colour === modelData ? 2 : 0; border.color: "#ffffff"
                                MouseArea { anchors.fill: parent; onClicked: Cmd.run("marker.update", { index: root.current, field: "colour", value: modelData }) } } } }
                    EdLabel { text: "Type" }
                    Flow { width: parent.width; spacing: 6
                        Repeater { model: root.types
                            delegate: Rectangle { required property var modelData; width: tl.implicitWidth + 18; height: 26; radius: 13
                                color: root.sel.type === modelData ? Theme.accentSubtle : "transparent"; border.width: 1; border.color: root.sel.type === modelData ? Theme.accent : Theme.divider
                                Text { id: tl; anchors.centerIn: parent; text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: root.sel.type === modelData ? Theme.accentText : Theme.textBody }
                                MouseArea { anchors.fill: parent; onClicked: Cmd.run("marker.update", { index: root.current, field: "type", value: modelData }) } } } }
                    EdCheck { text: "Ripple timeline markers with edits"; checked: true; onToggled: Cmd.run("marker.toggleRipple") }
                    Row { spacing: 8
                        EdButton { text: "Delete"; variant: "secondary"; onClicked: Cmd.run("marker.delete", { index: root.current }) }
                        EdButton { text: "Go to"; variant: "primary"; onClicked: Cmd.run("playback.goToMarker", { index: root.current }) } }
                }
            }
        }
    }
}

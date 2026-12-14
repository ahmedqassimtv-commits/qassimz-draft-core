import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Find (Part 6): criteria rows (column · operator · value), match all/any, and smart search by
// what is in the picture, said in the audio, or written in captions.
// Find next runs media.find { criteria, matchAll, matchCase, allBins }; smart search runs media.smartSearch { query, scopes }.
EdDialog {
    id: dlg
    title: "Find"
    acceptText: "Find next"
    rejectText: "Done"
    width: 900; height: 600
    property var criteria: [{ col: "Name", op: "Contains", val: "Drone" }, { col: "Used", op: "Equals", val: "0" }]
    property bool matchAll: true
    property var scopes: ({ "Visuals": true, "Spoken words": false, "Captions": false })
    property var smart: [
        { scene: "felucca", name: "Felucca_Wide.mov", tc: "00:00:24:10", pct: 94, match: "Strong" },
        { scene: "felucca", name: "Felucca_Sail.mov", tc: "00:00:08:02", pct: 88, match: "Strong" },
        { scene: "drone", name: "Aswan_Drone_03.mp4", tc: "00:00:41:17", pct: 61, match: "Possible" },
        { scene: "village", name: "Village_Doors.mp4", tc: "00:00:19:00", pct: 38, match: "Weak" } ]
    onAccepted: Cmd.run("media.find", { criteria: dlg.criteria, matchAll: dlg.matchAll, matchCase: mc.checked, allBins: ab.checked })

    RowLayout {
        anchors { fill: parent; margins: 16 }
        spacing: 16
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 8
            EdLabel { text: "Find clips where" }
            Repeater {
                model: dlg.criteria
                delegate: RowLayout {
                    required property int index
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 6
                    EdCombo { implicitWidth: 130; options: ["Name", "Label", "Used", "Duration", "Frame rate", "Description", "Media start"]; value: modelData.col }
                    EdCombo { implicitWidth: 130; options: ["Contains", "Equals", "Begins with", "Does not contain", "Greater than", "Less than"]; value: modelData.op }
                    EdTextField { Layout.fillWidth: true; text: modelData.val }
                    EdIconButton { iconName: "minus"; tip: "Remove criterion"; onClicked: { const c = dlg.criteria.slice(); c.splice(index, 1); dlg.criteria = c } }
                }
            }
            EdButton { text: "Add criterion"; iconName: "plus"; variant: "quiet"; onClicked: dlg.criteria = dlg.criteria.concat([{ col: "Name", op: "Contains", val: "" }]) }
            EdSegmented { model: ["Match all", "Match any"]; currentIndex: dlg.matchAll ? 0 : 1; onActivated: (i) => dlg.matchAll = i === 0 }
            EdCheck { id: mc; text: "Match case" }
            EdCheck { id: ab; text: "Search all bins"; checked: true }
            Item { Layout.fillHeight: true }
            EdButton { text: "Save as search bin"; iconName: "search"; onClicked: Cmd.run("media.saveSearchBin", { criteria: dlg.criteria }) }
        }
        Rectangle {
            Layout.preferredWidth: 400; Layout.fillHeight: true
            radius: Theme.radiusPanel; color: Theme.layer2
            ColumnLayout {
                anchors { fill: parent; margins: 12 }
                spacing: 8
                Text { text: "Smart search"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                EdSearchField { id: q; Layout.fillWidth: true; text: "felucca at sunset"; onAccepted: Cmd.run("media.smartSearch", { query: text, scopes: Object.keys(dlg.scopes).filter((k) => dlg.scopes[k]) }) }
                Row {
                    spacing: 6
                    Repeater {
                        model: [["image", "Visuals"], ["speaker", "Spoken words"], ["captions", "Captions"]]
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool on: dlg.scopes[modelData[1]]
                            width: sr.implicitWidth + 20; height: 26; radius: 13
                            color: on ? Theme.accentSubtle : "transparent"; border.width: 1; border.color: on ? Theme.accent : "#29ffffff"
                            Row { id: sr; anchors.centerIn: parent; spacing: 6
                                Icon { name: modelData[0]; size: 13; color: on ? Theme.accentText : Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: on ? Theme.accentText : Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                            MouseArea { anchors.fill: parent; onClicked: { const s = Object.assign({}, dlg.scopes); s[modelData[1]] = !s[modelData[1]]; dlg.scopes = s } }
                        }
                    }
                }
                ListView {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    Layout.fillWidth: true; Layout.fillHeight: true
                    clip: true; spacing: 6
                    model: dlg.smart
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width; height: 58; radius: Theme.radiusL; color: Theme.layer1
                        Row {
                            anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter }
                            spacing: 10
                            SceneFrame { width: 82; height: 46; radius: 4; scene: modelData.scene }
                            Column { anchors.verticalCenter: parent.verticalCenter
                                Text { text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle }
                                Text { text: modelData.tc; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued } }
                        }
                        Column {
                            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                            spacing: 4
                            Text { anchors.right: parent.right; text: modelData.match + " · " + modelData.pct + "%"; font.family: Theme.fontSans; font.pixelSize: Theme.textS
                                color: modelData.pct > 80 ? "#18c16e" : modelData.pct > 50 ? Theme.notice : Theme.textSubdued }
                            Rectangle { width: 80; height: 4; radius: 2; color: Theme.control
                                Rectangle { width: parent.width * modelData.pct / 100; height: 4; radius: 2; color: Theme.accent } }
                        }
                        MouseArea { anchors.fill: parent; onDoubleClicked: Cmd.run("viewer.openSource", { clip: modelData.name, timecode: modelData.tc }) }
                    }
                }
            }
        }
    }
}

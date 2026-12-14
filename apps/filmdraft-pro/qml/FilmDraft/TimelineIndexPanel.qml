import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Timeline index (Part 30): every clip in the open timeline as a table.
// Click a row to jump there; Select in timeline sends the selection; Export CSV writes the list.
Rectangle {
    id: root
    color: Theme.layer1
    radius: Theme.radiusPanel
    property string timelineName: "Rough cut 3"
    property string filter: "All"
    property var selected: ({ 1: true })
    property var rows: [
        ["Market_Interview_A", "V1", "00:00:00:00", "00:00:52:10", "00:00:52:10", "10:02:14:00", "10:03:06:10", "Online", "1"],
        ["Felucca_Wide", "V1", "00:00:52:10", "00:01:52:04", "00:00:59:19", "00:00:07:18", "00:01:07:12", "Online", "1"],
        ["Market_Interview_A", "V1", "00:01:53:04", "00:03:05:00", "00:01:11:21", "10:05:01:02", "10:06:12:23", "Online", "1"],
        ["Aswan_Drone_01", "V2", "00:00:52:20", "00:01:33:10", "00:00:40:15", "00:00:01:12", "00:00:42:02", "Online", "1"],
        ["Nubian_Village", "V2", "00:02:04:16", "00:02:26:00", "00:00:21:09", "00:00:31:00", "00:00:52:09", "Online", "1"],
        ["Opening title", "V3", "00:00:19:05", "00:00:52:14", "00:00:33:09", "—", "—", "Graphic", "—"],
        ["Lower third · Amira", "V3", "00:02:31:05", "00:02:59:20", "00:00:28:15", "—", "—", "Graphic", "—"],
        ["Interview A", "A1", "00:00:00:00", "00:00:52:10", "00:00:52:10", "10:02:14:00", "10:03:06:10", "Online", "1"],
        ["Interview A", "A1", "00:01:53:04", "00:03:05:00", "00:01:11:21", "10:05:01:02", "10:06:12:23", "Online", "1"],
        ["Ambience_River", "A2", "00:00:14:00", "00:01:40:00", "00:01:26:00", "00:00:00:00", "00:01:26:00", "Online", "1"],
        ["Score_Theme_v2", "A3", "00:00:05:12", "00:02:15:00", "00:02:09:13", "00:00:00:00", "00:02:09:13", "Online", "1"],
        ["Drone_Alt_Take", "V2", "00:01:40:00", "00:01:44:00", "00:00:04:00", "00:00:12:00", "00:00:16:00", "Offline", "0"] ]
    readonly property var cols: [["#", 0.04], ["Name", 0.18], ["Track", 0.06], ["Timeline in", 0.10], ["Timeline out", 0.10], ["Duration", 0.10], ["Source in", 0.10], ["Source out", 0.10], ["Status", 0.12], ["Uses", 0.10]]
    readonly property var shown: rows.map((r, i) => ({ r: r, i: i })).filter((x) =>
        filter === "All" || (filter === "Video" && x.r[1][0] === "V") || (filter === "Audio" && x.r[1][0] === "A") || (filter === "Offline" && x.r[7] === "Offline"))

    ColumnLayout {
        anchors { fill: parent; margins: 10 }
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Text { text: root.timelineName; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
            Text { text: root.rows.length + " clips · " + Object.keys(root.selected).filter((k) => root.selected[k]).length + " selected"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
            Item { Layout.fillWidth: true }
            EdSegmented { model: ["All", "Video", "Audio", "Offline", "Disabled"]; currentIndex: model.indexOf(root.filter); onActivated: (i) => root.filter = model[i] }
            EdButton { text: "Select in timeline"; onClicked: Cmd.run("timeline.selectClips", { rows: Object.keys(root.selected).filter((k) => root.selected[k]).map(Number) }) }
            EdButton { text: "Export CSV"; iconName: "export"; onClicked: Cmd.run("timeline.exportIndexCsv") }
        }
        Rectangle { Layout.fillWidth: true; height: 26; color: Theme.layer2; radius: Theme.radiusS
            Row { anchors.fill: parent
                Repeater { model: root.cols; delegate: Text { required property var modelData; width: root.width * modelData[1] - 2; height: 26; leftPadding: 6; verticalAlignment: Text.AlignVCenter; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } } } }
        ListView {
            interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
            WheelScroll {}
            Layout.fillWidth: true; Layout.fillHeight: true
            clip: true
            model: root.shown
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                required property var modelData
                required property int index
                width: ListView.view.width; height: 26
                color: root.selected[modelData.i] ? Theme.accentSubtle : index % 2 ? "#06ffffff" : "transparent"
                Row {
                    anchors.fill: parent
                    Text { width: root.width * 0.04 - 2; height: 26; leftPadding: 6; verticalAlignment: Text.AlignVCenter; text: modelData.i + 1; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                    Repeater {
                        model: modelData.r
                        delegate: Text {
                            required property int index
                            required property var modelData
                            width: root.width * root.cols[index + 1][1] - 2; height: 26; leftPadding: 6; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                            text: modelData
                            font.family: index === 0 ? Theme.fontSans : Theme.fontMono; font.pixelSize: index === 0 ? Theme.textM : Theme.textXs
                            color: modelData === "Offline" ? Theme.negative : index === 0 ? Theme.textTitle : Theme.textBody
                        }
                    }
                }
                MouseArea { anchors.fill: parent
                    onClicked: (m) => { const s = (m.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) ? Object.assign({}, root.selected) : {}; s[modelData.i] = !root.selected[modelData.i]; root.selected = s
                                        Cmd.run("playback.goToTimecode", { timecode: modelData.r[2] }) } }
            }
        }
    }
}

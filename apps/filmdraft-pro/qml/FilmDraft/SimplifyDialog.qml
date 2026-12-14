import QtQuick
import QtQuick.Layouts

// Simplify timeline (Part 31): makes a clean copy; the original is not changed.
// Accept runs timeline.simplify { name, options }.
EdDialog {
    id: dlg
    title: "Simplify timeline"
    subtitle: "Makes a clean copy of “Rough cut 3”. The original is not changed."
    acceptText: "Create simplified copy"
    width: 760; height: 560
    property var opts: [["Close gaps", "3", true], ["Remove disabled clips", "1", true], ["Remove muted audio", "0", true], ["Remove empty tracks", "2", true],
                        ["Move clips to the lowest free track", "", true], ["Keep timeline markers", "5", true], ["Flatten nested timelines", "", false], ["Keep effects and keyframes", "", true]]
    function lane(segs) { return segs }
    onAccepted: Cmd.run("timeline.simplify", { name: nameField.text, options: dlg.opts.filter((o) => o[2]).map((o) => o[0]) })

    RowLayout {
        anchors { fill: parent; margins: 20 }
        spacing: 24
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 6
            EdLabel { text: "New timeline name" }
            EdTextField { id: nameField; Layout.fillWidth: true; text: "Rough cut 3 · simplified" }
            Item { Layout.preferredHeight: 6 }
            Repeater {
                model: dlg.opts
                delegate: EdCheck {
                    required property int index
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData[0]; hint: modelData[1]; checked: modelData[2]
                    onToggled: { const o = dlg.opts.slice(); o[index] = [modelData[0], modelData[1], checked]; dlg.opts = o }
                }
            }
            Item { Layout.fillHeight: true }
        }
        ColumnLayout {
            Layout.fillWidth: false; Layout.preferredWidth: 280; Layout.fillHeight: true
            spacing: 10
            Repeater {
                model: [ { t: "Before · 6 tracks · 15 items", lanes: [[["#9d4ee4", .08, .14], ["#9d4ee4", .63, .12]], [["#088670", .22, .17], ["#088670", .52, .09]], [["#4069fd", 0, .40], ["#4069fd", .48, .30]], [["#4e9a17", 0, .40], ["#4e9a17", .48, .30]], [], []] },
                         { t: "After · 4 tracks · 11 items", lanes: [[["#9d4ee4", .08, .14], ["#088670", .22, .17], ["#088670", .44, .09], ["#9d4ee4", .55, .12]], [["#4069fd", 0, .70]], [["#4e9a17", 0, .70]], [["#ba3cce", .04, .82]]] } ]
                delegate: Rectangle {
                    required property var modelData
                    Layout.fillWidth: true
                    height: 40 + modelData.lanes.length * 14
                    radius: Theme.radiusL; color: Theme.layer2
                    Text { x: 10; y: 8; text: modelData.t; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                    Column {
                        x: 10; y: 30; width: parent.width - 20; spacing: 4
                        Repeater {
                            model: modelData.lanes
                            delegate: Rectangle {
                                required property var modelData
                                width: parent.width; height: 10; radius: 2; color: "#0affffff"
                                Repeater { model: modelData; delegate: Rectangle { required property var modelData; x: parent.width * modelData[1]; width: parent.width * modelData[2]; height: 10; radius: 2; color: modelData[0] } }
                            }
                        }
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }
}

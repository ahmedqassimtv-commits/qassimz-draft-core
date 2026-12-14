import QtQuick
import QtQuick.Layouts

// Make subclip (Part 9). Accept runs media.makeSubclip { name, in, out, restrictTrims }.
EdDialog {
    id: dlg
    title: "Make subclip"
    subtitle: "From the in and out points in the Source viewer · Ctrl+U"
    acceptText: "Make subclip"
    width: 520; height: 340
    property string inTc: "00:00:12:04"
    property string outTc: "00:00:24:20"
    onAccepted: Cmd.run("media.makeSubclip", { name: nameField.text, in: dlg.inTc, out: dlg.outTc, restrictTrims: restrict.checked })
    ColumnLayout {
        anchors { fill: parent; margins: 20 }
        spacing: 10
        EdLabel { text: "Name" }
        EdTextField { id: nameField; Layout.fillWidth: true; text: "Aswan_Drone_01 · river bend" }
        RowLayout {
            spacing: 16
            Text { text: "In " + dlg.inTc; font.family: Theme.fontMono; font.pixelSize: Theme.textL; color: Theme.accentText }
            Text { text: "Out " + dlg.outTc; font.family: Theme.fontMono; font.pixelSize: Theme.textL; color: Theme.accentText }
        }
        EdCheck { id: restrict; text: "Restrict trims to subclip boundaries"; checked: true }
        Item { Layout.fillHeight: true }
    }
}

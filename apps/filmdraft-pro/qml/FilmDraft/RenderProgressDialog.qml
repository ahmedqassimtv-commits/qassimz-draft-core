import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Render progress (Part 22). The engine updates the properties while rendering and closes it when done;
// Cancel runs render.cancel. The legend explains the render bar colours.
EdDialog {
    id: dlg
    title: "Rendering " + segment + " of " + segments + " segments"
    subtitle: task
    acceptText: "Run in background"
    rejectText: "Cancel"
    width: 560; height: 360
    property int segment: 2
    property int segments: 3
    property string task: "Felucca_Wide · colour balance, sharpen"
    property real progress: 0.58
    property string framesText: "869 of 1 498"
    property string speed: "41 fps · GPU"
    property string timeLeft: "00:00:15"
    onRejected: Cmd.run("render.cancel")
    onAccepted: Cmd.run("render.background")
    ColumnLayout {
        anchors { fill: parent; margins: 20 }
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            Rectangle { Layout.fillWidth: true; height: 8; radius: 4; color: Theme.control
                Rectangle { width: parent.width * dlg.progress; height: 8; radius: 4; color: Theme.accent } }
            Text { text: Math.round(dlg.progress * 100) + "%"; font.family: Theme.fontMono; font.pixelSize: Theme.textL; color: Theme.textTitle }
        }
        GridLayout {
            columns: 3; columnSpacing: 30
            Repeater { model: [["Frames", dlg.framesText], ["Speed", dlg.speed], ["Time left", dlg.timeLeft]]
                delegate: Column { required property var modelData
                    EdLabel { text: modelData[0] }
                    Text { text: modelData[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textXl; color: Theme.textTitle } } }
        }
        Item { Layout.fillHeight: true }
        Row {
            spacing: 16
            Repeater { model: [["#fc432e", "Red", "must render"], ["#da9f00", "Yellow", "may play"], ["#099d59", "Green", "rendered"], ["#393939", "None", "plays as is"]]
                delegate: Row { required property var modelData; spacing: 6
                    Rectangle { width: 18; height: 4; color: modelData[0]; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: modelData[1] + " · " + modelData[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } } }
        }
    }
}

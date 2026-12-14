import QtQuick
import QtQuick.Layouts

// Short confirmation: title, message, cancel and a (possibly destructive) action.
// Used for "Remove unused media?" and "Delete render files in to out?". Accept runs `command` with `args`.
EdDialog {
    id: dlg
    property string message: ""
    property string command: ""
    property var args: ({})
    property string secondaryText: ""
    property string secondaryCommand: ""
    width: 480; height: 250
    destructive: true
    extraButtons: secondaryText !== "" ? [secondaryText] : []
    onAccepted: if (command !== "") Cmd.run(command, args)
    onExtraClicked: (l) => { if (secondaryCommand !== "") Cmd.run(secondaryCommand, args) }
    Text {
        anchors { fill: parent; margins: 20 }
        wrapMode: Text.WordWrap
        text: dlg.message
        font.family: Theme.fontSans; font.pixelSize: Theme.textL; lineHeight: 1.25
        color: Theme.textBody
    }
}

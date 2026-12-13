import QtQuick
import QtQuick.Controls.Basic

// Search field with a leading magnifier icon.
TextField {
    id: control
    implicitHeight: Theme.controlL
    leftPadding: 32
    rightPadding: 10
    font.family: Theme.fontSans
    font.pixelSize: Theme.textM
    color: Theme.textTitle
    placeholderTextColor: Theme.textDisabled
    selectionColor: Theme.accent
    selectedTextColor: Theme.textOnAccent

    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.pasteboard
        border.width: control.activeFocus ? 2 : 1
        border.color: control.activeFocus ? Theme.accent : Theme.divider
        Icon {
            name: "search"
            size: 14
            color: Theme.textSubdued
            anchors.verticalCenter: parent.verticalCenter
            x: 11
        }
    }
}

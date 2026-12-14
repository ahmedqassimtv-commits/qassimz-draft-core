import QtQuick
import QtQuick.Controls.Basic

// Single-line text field in the interface style.
TextField {
    id: f
    property bool mono: false
    implicitHeight: Theme.controlM
    leftPadding: 10; rightPadding: 10
    font.family: mono ? Theme.fontMono : Theme.fontSans
    font.pixelSize: mono ? Theme.textM : Theme.textL
    color: Theme.textTitle
    placeholderTextColor: Theme.textDisabled
    selectionColor: Theme.accent
    selectedTextColor: Theme.textOnAccent
    verticalAlignment: TextInput.AlignVCenter
    background: Rectangle {
        radius: Theme.radiusM
        color: Theme.pasteboard
        border.width: 1
        border.color: f.activeFocus ? Theme.accent : Theme.dividerSoft
    }
}

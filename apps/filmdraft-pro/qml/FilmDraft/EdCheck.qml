import QtQuick
import QtQuick.Controls.Basic

// Checkbox with label and optional count or hint on the right.
CheckBox {
    id: c
    property string hint: ""
    implicitHeight: 28
    spacing: 10
    padding: 0
    indicator: Rectangle {
        x: 0; y: (c.height - height) / 2
        width: 16; height: 16; radius: 4
        color: c.checked ? Theme.accent : "transparent"
        border.width: c.checked ? 0 : 1.5
        border.color: Theme.textDisabled
        Icon { anchors.centerIn: parent; visible: c.checked; name: "check"; size: 12; color: Theme.textOnAccent; strokeWidth: 2.4 }
    }
    contentItem: Item {
        implicitWidth: lbl.implicitWidth + 26 + (hintText.visible ? hintText.implicitWidth + 12 : 0)
        implicitHeight: 20
        Text {
            id: lbl
            x: 26
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 26 - (hintText.visible ? hintText.implicitWidth + 12 : 0)
            elide: Text.ElideRight
            text: c.text
            font.family: Theme.fontSans; font.pixelSize: Theme.textL
            color: c.enabled ? Theme.textBody : Theme.textDisabled
        }
        Text {
            id: hintText
            visible: c.hint !== ""
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            text: c.hint
            font.family: Theme.fontMono; font.pixelSize: Theme.textS
            color: Theme.textSubdued
        }
    }
}

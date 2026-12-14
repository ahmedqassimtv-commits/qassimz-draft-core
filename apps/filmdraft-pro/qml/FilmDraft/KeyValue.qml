import QtQuick

// A "label · value" row, e.g. Frame size · 3840 × 2160.
Item {
    id: root
    property string k: ""
    property string v: ""
    property bool monoValue: true
    property color valueColor: Theme.textBody
    implicitHeight: 24
    implicitWidth: 260
    Text {
        anchors { left: parent.left; verticalCenter: parent.verticalCenter }
        width: parent.width * 0.45
        elide: Text.ElideRight
        text: root.k
        font.family: Theme.fontSans; font.pixelSize: Theme.textL
        color: Theme.textSubdued
    }
    Text {
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        width: parent.width * 0.55
        horizontalAlignment: Text.AlignRight
        elide: Text.ElideLeft
        text: root.v
        font.family: root.monoValue ? Theme.fontMono : Theme.fontSans
        font.pixelSize: root.monoValue ? Theme.textM : Theme.textL
        color: root.valueColor
    }
}

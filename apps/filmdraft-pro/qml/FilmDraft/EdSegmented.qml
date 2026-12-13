import QtQuick

// Segmented control (workspace tabs, view switches).
// model: list of strings. currentIndex changes on click; listen to activated(index).
Rectangle {
    id: root
    property var model: []
    property int currentIndex: 0
    property int itemHeight: 26
    property int fontSize: Theme.textM
    signal activated(int index)

    implicitWidth: row.implicitWidth + 4
    implicitHeight: itemHeight + 4
    radius: Theme.radiusL
    color: Theme.pasteboard
    border.width: 1
    border.color: Theme.dividerSoft

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 2
        Repeater {
            model: root.model
            delegate: Rectangle {
                id: seg
                required property int index
                required property var modelData
                readonly property bool on: index === root.currentIndex
                width: label.implicitWidth + 24
                height: root.itemHeight
                radius: Theme.radiusM
                color: on ? Theme.controlHigh : "transparent"
                Rectangle {   // top highlight on the selected segment
                    visible: seg.on
                    anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 4; rightMargin: 4 }
                    height: 1
                    color: "#14ffffff"
                }
                Text {
                    id: label
                    anchors.centerIn: parent
                    text: seg.modelData
                    font.family: Theme.fontSans
                    font.pixelSize: root.fontSize
                    color: seg.on || mouse.containsMouse ? Theme.textTitle : Theme.textSubdued
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { root.currentIndex = seg.index; root.activated(seg.index) }
                }
                Accessible.role: Accessible.PageTab
                Accessible.name: seg.modelData
            }
        }
    }
}

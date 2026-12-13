import QtQuick

// Underlined panel tabs (Media · Effects · Captions).
Row {
    id: root
    property var model: []
    property int currentIndex: 0
    signal activated(int index)
    spacing: 14
    height: 36

    Repeater {
        model: root.model
        delegate: Item {
            id: tab
            required property int index
            required property var modelData
            readonly property bool on: index === root.currentIndex
            width: t.implicitWidth
            height: root.height
            Text {
                id: t
                anchors.verticalCenter: parent.verticalCenter
                text: tab.modelData
                font.family: Theme.fontSans
                font.pixelSize: Theme.textL
                font.weight: tab.on ? Font.Medium : Font.Normal
                color: tab.on ? Theme.textTitle : (m.containsMouse ? Theme.textBody : Theme.textSubdued)
            }
            Rectangle {
                visible: tab.on
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 2
                radius: 1
                color: Theme.accent
            }
            MouseArea {
                id: m
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: { root.currentIndex = tab.index; root.activated(tab.index) }
            }
        }
    }
}

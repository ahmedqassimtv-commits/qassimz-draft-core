import QtQuick

// Rounded panel. Put the header in `header` and the body in the default content.
Rectangle {
    id: root
    default property alias content: body.data
    property alias header: headerSlot.data
    property int headerHeight: 28      // the tab strip, as compact as Premiere's

    color: Theme.layer1
    radius: Theme.radiusPanel
    clip: true

    Item {
        id: headerSlot
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: children.length > 0 ? root.headerHeight : 0
    }
    Rectangle {
        visible: headerSlot.height > 0
        anchors { left: parent.left; right: parent.right; top: headerSlot.bottom }
        height: 1
        color: Theme.dividerSoft
    }
    Item {
        id: body
        anchors { left: parent.left; right: parent.right; top: headerSlot.bottom; bottom: parent.bottom; topMargin: headerSlot.height > 0 ? 1 : 0 }
    }
}

import QtQuick
import QtQuick.Controls.Basic

// Media bin: tabs, search, breadcrumb, grid of clips.
// `clips` is any JS array or C++ model with roles: name, meta, duration, label, top, bottom, thumbnail.
EdPanel {
    id: root
    property var clips: []
    property int currentIndex: 0
    property var path: ["Nile Documentary", "Day 2 · Aswan"]
    signal clipOpened(int index)

    header: [
        EdTabs { x: 12; model: ["Media", "Effects", "Captions"] },
        EdIconButton { anchors.right: parent.right; anchors.rightMargin: 6; anchors.verticalCenter: parent.verticalCenter; size: 24; iconName: "more"; tip: "Panel menu" }
    ]

    Column {
        anchors { fill: parent; margins: 10 }
        spacing: 8
        Row {
            width: parent.width
            spacing: 4
            EdSearchField { width: parent.width - 64; placeholderText: "Search media" }
            EdIconButton { iconName: "list"; size: 28; tip: "List view" }
            EdIconButton { iconName: "grid"; size: 28; checkable: true; checked: true; accented: true; tip: "Grid view" }
        }
        Row {
            spacing: 6
            Icon { name: "folder"; size: 14; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
            Repeater {
                model: root.path
                delegate: Row {
                    required property int index
                    required property var modelData
                    spacing: 6
                    Text { visible: index > 0; text: "›"; color: Theme.textDisabled; font.pixelSize: Theme.textM }
                    Text { text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: index === root.path.length - 1 ? Theme.textBody : Theme.textSubdued }
                }
            }
        }
        GridView {
            id: grid
            width: parent.width
            height: parent.height - 76
            clip: true
            cellWidth: Math.floor(width / 2)
            cellHeight: 124
            model: root.clips
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Item {
                required property int index
                required property var modelData
                width: grid.cellWidth
                height: grid.cellHeight
                MediaTile {
                    anchors { fill: parent; leftMargin: 3; rightMargin: 7; topMargin: 3 }
                    name: modelData.name
                    meta: modelData.meta
                    duration: modelData.duration
                    labelColor: modelData.label
                    placeholderTop: modelData.top
                    placeholderBottom: modelData.bottom
                    thumbnail: modelData.thumbnail || ""
                    selected: index === root.currentIndex
                    onClicked: root.currentIndex = index
                    onDoubleClicked: root.clipOpened(index)
                }
            }
        }
    }
}

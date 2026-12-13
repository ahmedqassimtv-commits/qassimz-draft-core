import QtQuick

// One clip in the media bin (grid view).
// Bind `thumbnail` to an Image source from the engine; until then a colour placeholder shows.
Item {
    id: root
    property string name: ""
    property string meta: ""
    property string duration: ""
    property color labelColor: Theme.accent
    property color placeholderTop: "#2a2a3a"
    property color placeholderBottom: "#14141c"
    property url thumbnail: ""
    property bool selected: false
    property bool audio: false
    signal clicked()
    signal doubleClicked()

    implicitWidth: 128
    implicitHeight: 112

    Rectangle {
        id: thumb
        width: parent.width
        height: 72
        radius: Theme.radiusM
        clip: true
        gradient: Gradient {
            GradientStop { position: 0; color: root.placeholderTop }
            GradientStop { position: 1; color: root.placeholderBottom }
        }
        Image { anchors.fill: parent; source: root.thumbnail; fillMode: Image.PreserveAspectCrop; visible: root.thumbnail !== "" }
        Rectangle { x: 6; y: 6; width: 9; height: 9; radius: 2; color: root.labelColor; border.width: 1; border.color: "#66000000" }
        Rectangle {
            anchors { right: parent.right; bottom: parent.bottom; margins: 5 }
            width: dur.implicitWidth + 8
            height: 16
            radius: 3
            color: "#b3000000"
            Text { id: dur; anchors.centerIn: parent; text: root.duration; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textTitle }
        }
    }
    Rectangle {   // selection frame
        anchors.fill: parent
        anchors.margins: -3
        radius: Theme.radiusL
        color: root.selected ? "#294069fd" : "transparent"
        border.width: root.selected ? 1 : 0
        border.color: Theme.accent
        z: -1
    }
    Column {
        anchors { left: parent.left; right: parent.right; top: thumb.bottom; topMargin: 6 }
        spacing: 1
        Text { width: parent.width; text: root.name; elide: Text.ElideRight; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle }
        Text { width: parent.width; text: root.meta; elide: Text.ElideRight; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
    }
    MouseArea { anchors.fill: parent; onClicked: root.clicked(); onDoubleClicked: root.doubleClicked() }
}

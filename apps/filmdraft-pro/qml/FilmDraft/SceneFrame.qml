import QtQuick
import "Scenes.js" as Scenes

// A picture area. Shows `source` (a frame or thumbnail from the engine) when set,
// otherwise a placeholder gradient for the named demo scene.
Rectangle {
    id: root
    property string scene: "felucca"
    property url source: ""
    property color tint: "transparent"      // a quick look preview: colour laid over the placeholder
    property real dim: 0                    // 0..1 darkening, e.g. for "before" halves
    property string label: ""
    readonly property var s: Scenes.get(scene)

    clip: true
    color: "#000000"
    gradient: Gradient {
        GradientStop { position: 0.0; color: root.s[0] }
        GradientStop { position: 0.55; color: root.s[1] }
        GradientStop { position: 1.0; color: root.s[2] }
    }
    Image {
        anchors.fill: parent
        source: root.source
        visible: root.source != ""
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
    }
    Rectangle { anchors.fill: parent; color: root.tint }
    Rectangle { anchors.fill: parent; color: "#000000"; opacity: root.dim }
    Text {
        visible: root.label !== ""
        anchors { left: parent.left; bottom: parent.bottom; margins: 6 }
        text: root.label
        font.family: Theme.fontMono; font.pixelSize: Theme.textXs
        color: "#ffffff"
        style: Text.Raised; styleColor: "#80000000"
    }
}

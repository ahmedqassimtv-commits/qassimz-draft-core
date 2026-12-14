import QtQuick

// One audio level meter bar: green, then yellow above −12 dB, red above −3 dB.
Rectangle {
    id: m
    property real level: 0          // 0..1
    property bool horizontal: false
    implicitWidth: horizontal ? 120 : 6
    implicitHeight: horizontal ? 6 : 120
    radius: 2
    color: Theme.pasteboard
    clip: true
    Rectangle {
        width: m.horizontal ? parent.width * m.level : parent.width
        height: m.horizontal ? parent.height : parent.height * m.level
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        radius: 2
        gradient: Gradient {
            orientation: m.horizontal ? Gradient.Horizontal : Gradient.Vertical
            GradientStop { position: m.horizontal ? 0.0 : 1.0; color: "#18c16e" }
            GradientStop { position: 0.7; color: "#18c16e" }
            GradientStop { position: m.horizontal ? 0.85 : 0.15; color: "#f9ce00" }
            GradientStop { position: m.horizontal ? 1.0 : 0.0; color: "#fc432e" }
        }
    }
    Behavior on level { NumberAnimation { duration: 80 } }
}

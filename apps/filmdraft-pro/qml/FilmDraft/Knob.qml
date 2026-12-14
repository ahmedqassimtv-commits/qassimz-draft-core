import QtQuick
import QtQuick.Shapes

// Pan knob. value −100 (left) … 0 (centre) … +100 (right). Drag up/down or left/right; double-click centres.
Item {
    id: k
    property real value: 0
    property color colour: Theme.accentText
    signal moved(real value)
    implicitWidth: 34; implicitHeight: 34
    readonly property real angle: value / 100 * 2.35

    Rectangle { anchors.fill: parent; radius: width / 2; color: Theme.pasteboard; border.width: 1; border.color: Theme.divider }
    Shape {
        anchors.fill: parent
        ShapePath {
            strokeColor: k.colour; strokeWidth: 2.5; fillColor: "transparent"; capStyle: ShapePath.RoundCap
            PathAngleArc { centerX: 17; centerY: 17; radiusX: 12; radiusY: 12; startAngle: -90; sweepAngle: k.angle * 180 / Math.PI }
        }
    }
    Rectangle {
        width: 2; height: 9; radius: 1
        color: Theme.textTitle
        x: 17 - 1 + 6 * Math.sin(k.angle); y: 17 - 4.5 - 6 * Math.cos(k.angle)
        rotation: k.angle * 180 / Math.PI
    }
    MouseArea {
        anchors.fill: parent
        property real startV: 0; property real startY: 0; property real startX: 0
        onPressed: (m) => { startV = k.value; startY = m.y; startX = m.x }
        onPositionChanged: (m) => { if (!pressed) return; k.value = Math.max(-100, Math.min(100, startV + (m.x - startX) - (m.y - startY))); k.moved(k.value) }
        onDoubleClicked: { k.value = 0; k.moved(0) }
    }
}

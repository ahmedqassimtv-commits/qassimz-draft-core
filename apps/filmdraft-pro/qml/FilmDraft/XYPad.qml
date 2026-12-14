import QtQuick

// Two-way pad (Color workspace): one drag sets two values.
// x and y are 0..1 (0.5 = neutral). Shift locks to the axis moved first.
// While dragging, `dragging` is true so a scope can float over the picture.
Rectangle {
    id: pad
    property string name: ""
    property string xLabel: ""
    property string yLabel: ""
    property string valueText: ""
    property real xValue: 0.5
    property real yValue: 0.5
    property color accent: Theme.accentText
    property bool selected: false
    readonly property bool dragging: area.pressed
    signal moved(real x, real y)
    signal pickedPad()

    implicitWidth: 150
    implicitHeight: 170
    radius: Theme.radiusL
    color: dragging ? Theme.accentSubtle : Theme.layer2
    border.width: selected || dragging ? 2 : 1
    border.color: dragging || selected ? accent : (area.containsMouse ? "#52ffffff" : Theme.divider)

    Text { x: 10; y: 8; text: pad.name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
    Item {
        id: field
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: parent.bottom; margins: 10; topMargin: 32; bottomMargin: 28 }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: area.containsMouse || pad.dragging ? "#52ffffff" : Theme.divider }
        Rectangle { anchors.horizontalCenter: parent.horizontalCenter; height: parent.height; width: 1; color: area.containsMouse || pad.dragging ? "#52ffffff" : Theme.divider }
        Rectangle {   // value dot
            width: pad.dragging ? 16 : 12; height: width; radius: width / 2
            x: pad.xValue * field.width - width / 2
            y: (1 - pad.yValue) * field.height - height / 2
            color: pad.accent
            border.width: 2; border.color: "#ffffff"
        }
        Text { anchors { right: parent.right; bottom: parent.bottom } text: pad.xLabel; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textDisabled }
        Text { anchors { left: parent.left; top: parent.top } text: pad.yLabel; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textDisabled }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            property int lockAxis: 0   // 0 none, 1 x, 2 y
            property real sx: 0; property real sy: 0
            onPressed: (m) => { sx = m.x; sy = m.y; lockAxis = 0; pad.pickedPad(); update(m) }
            onPositionChanged: (m) => { if (pressed) update(m) }
            onDoubleClicked: { pad.xValue = 0.5; pad.yValue = 0.5; pad.moved(0.5, 0.5) }
            function update(m) {
                let x = m.x, y = m.y
                if (m.modifiers & Qt.ShiftModifier) {
                    if (lockAxis === 0 && (Math.abs(x - sx) > 4 || Math.abs(y - sy) > 4)) lockAxis = Math.abs(x - sx) > Math.abs(y - sy) ? 1 : 2
                    if (lockAxis === 1) y = sy; else if (lockAxis === 2) x = sx
                }
                pad.xValue = Math.max(0, Math.min(1, x / width))
                pad.yValue = Math.max(0, Math.min(1, 1 - y / height))
                pad.moved(pad.xValue, pad.yValue)
            }
        }
    }
    Text {
        anchors { left: parent.left; leftMargin: 10; bottom: parent.bottom; bottomMargin: 8 }
        text: pad.valueText
        font.family: Theme.fontMono; font.pixelSize: Theme.textS
        color: pad.dragging ? pad.accent : Theme.textSubdued
    }
}

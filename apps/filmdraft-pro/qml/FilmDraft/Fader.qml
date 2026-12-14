import QtQuick

// Vertical channel fader with two level meters beside it.
// value 0..1 maps to −∞ … +6 dB; levelL/levelR 0..1 come from the engine's meters.
Item {
    id: root
    property real value: 0.7
    property real levelL: 0
    property real levelR: 0
    property color colour: Theme.accent
    property bool muted: false
    signal moved(real value)

    implicitWidth: 56
    implicitHeight: 200

    Rectangle {   // fader track
        id: track
        x: 10; width: 6; radius: 3
        anchors { top: parent.top; bottom: parent.bottom; topMargin: 8; bottomMargin: 8 }
        color: Theme.pasteboard
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: parent.height * root.value; radius: 3; color: root.muted ? Theme.controlHigh : root.colour; opacity: 0.6 }
    }
    Repeater {   // scale ticks
        model: 7
        delegate: Rectangle { required property int index; x: 20; width: 4; height: 1; color: Theme.textDisabled; y: track.y + track.height * index / 6 }
    }
    Rectangle {   // thumb
        id: thumb
        x: 2; width: 22; height: 12; radius: 3
        y: track.y + track.height * (1 - root.value) - height / 2
        color: "#e6e6e6"
        border.width: 1; border.color: "#000000"
        Rectangle { anchors.centerIn: parent; width: 14; height: 1; color: "#333333" }
    }
    MouseArea {
        anchors { left: parent.left; top: track.top; bottom: track.bottom } width: 28
        onPressed: (m) => set(m.y)
        onPositionChanged: (m) => { if (pressed) set(m.y) }
        onDoubleClicked: { root.value = 0.75; root.moved(0.75) }    // 0 dB
        function set(y) { root.value = Math.max(0, Math.min(1, 1 - y / height)); root.moved(root.value) }
    }
    Row {   // meters
        anchors { right: parent.right; top: track.top; bottom: track.bottom }
        spacing: 2
        LevelMeter { height: parent.height; level: root.muted ? 0 : root.levelL }
        LevelMeter { height: parent.height; level: root.muted ? 0 : root.levelR }
    }
}

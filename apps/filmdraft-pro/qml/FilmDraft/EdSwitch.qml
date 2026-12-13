import QtQuick
import QtQuick.Controls.Basic

// Small on/off switch (effect enable, settings).
Switch {
    id: control
    implicitWidth: 28
    implicitHeight: 16
    padding: 0
    indicator: Rectangle {
        width: 28
        height: 16
        radius: 8
        color: control.checked ? Theme.accent : "#444444"
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
        Rectangle {
            width: 10
            height: 10
            radius: 5
            y: 3
            x: control.checked ? parent.width - width - 3 : 3
            color: "#ffffff"
            Behavior on x { NumberAnimation { duration: Theme.durationFast; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: Item {}
}

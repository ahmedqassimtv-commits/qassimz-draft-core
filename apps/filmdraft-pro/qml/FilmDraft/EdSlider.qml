import QtQuick
import QtQuick.Controls.Basic

// Compact horizontal slider used in the inspector.
Slider {
    id: control
    implicitWidth: 120
    implicitHeight: 20
    hoverEnabled: true

    background: Rectangle {
        x: control.leftPadding
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: control.availableWidth
        height: 3
        radius: 1.5
        color: Theme.controlHigh
        Rectangle {
            width: control.visualPosition * parent.width
            height: parent.height
            radius: 1.5
            color: Theme.textSubdued
        }
    }
    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: 12
        height: 12
        radius: 6
        color: control.pressed ? Theme.textTitle : "#e6e6e6"
        border.width: control.hovered ? 2 : 0
        border.color: Theme.accent
    }
}

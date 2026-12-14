import QtQuick
import QtQuick.Controls.Basic

// Text button. variant: "primary" (blue), "secondary" (outlined), "quiet" (no fill), "danger" (red).
Button {
    id: control
    property string variant: "secondary"
    property string iconName: ""
    property int size: Theme.controlM

    implicitHeight: size
    leftPadding: iconName !== "" ? 10 : 12
    rightPadding: 12
    font.family: Theme.fontSans
    font.pixelSize: Theme.textL
    font.weight: variant === "primary" || variant === "danger" ? Font.Medium : Font.Normal
    hoverEnabled: true

    readonly property color fg: !enabled ? Theme.textDisabled
                               : variant === "primary" || variant === "danger" ? Theme.textOnAccent : Theme.textTitle

    contentItem: Row {
        spacing: 6
        Icon {
            visible: control.iconName !== ""
            name: control.iconName
            size: 14
            strokeWidth: 1.75
            color: control.fg
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            text: control.text
            font: control.font
            color: control.fg
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideRight
        }
    }

    background: Rectangle {
        radius: Theme.radiusL
        color: control.variant === "danger" ? (control.hovered ? "#e5321f" : Theme.negative)
               : control.variant === "primary"
               ? (control.down ? Qt.darker(Theme.accentHover, 1.1) : control.hovered ? Theme.accentHover : Theme.accent)
               : control.variant === "quiet"
                 ? (control.hovered ? Theme.hover : "transparent")
                 : (control.hovered ? Theme.hover : "transparent")
        border.width: control.variant === "secondary" ? 1 : 0
        border.color: "#3dffffff"
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
        // thin highlight on top of the primary button
        Rectangle {
            visible: control.variant === "primary"
            anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: parent.radius; rightMargin: parent.radius }
            height: 1
            color: "#33ffffff"
        }
    }
}

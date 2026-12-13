import QtQuick
import QtQuick.Controls.Basic

// Square icon-only button. Set checkable: true for tool toggles.
// "accented" draws the checked state in blue (tools); otherwise checked is grey.
AbstractButton {
    id: control
    property string iconName: "dot"
    property int size: Theme.controlM
    property int iconSize: 16
    property bool accented: false
    property string tip: ""

    implicitWidth: size
    implicitHeight: size
    hoverEnabled: true
    Accessible.name: tip

    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            name: control.iconName
            size: control.iconSize
            color: !control.enabled ? Theme.textDisabled
                   : control.checked ? (control.accented ? Theme.textOnAccent : Theme.textTitle)
                   : control.hovered ? Theme.textTitle : Theme.textSubdued
        }
    }
    background: Rectangle {
        radius: Theme.radiusM
        color: control.checked ? (control.accented ? Theme.accent : Theme.controlHigh)
               : control.hovered ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
    }

    ToolTip.visible: tip !== "" && hovered
    ToolTip.delay: 600
    ToolTip.text: tip
}

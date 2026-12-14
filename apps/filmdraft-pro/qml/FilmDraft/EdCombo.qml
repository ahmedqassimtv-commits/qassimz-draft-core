import QtQuick
import QtQuick.Controls.Basic

// Dropdown field: shows the current value, opens an EdMenu of options.
//   EdCombo { options: ["Performance", "Memory"]; value: "Performance"; onPicked: (v) => ... }
Rectangle {
    id: root
    property var options: []
    property string value: options.length ? options[0] : ""
    property bool mono: false
    signal picked(string value)

    implicitWidth: 200
    implicitHeight: Theme.controlM
    radius: Theme.radiusM
    color: area.containsMouse ? Theme.controlHigh : Theme.control
    border.width: 1; border.color: Theme.dividerSoft

    Text {
        anchors { left: parent.left; leftMargin: 10; right: chev.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
        text: root.value
        elide: Text.ElideRight
        font.family: root.mono ? Theme.fontMono : Theme.fontSans
        font.pixelSize: root.mono ? Theme.textM : Theme.textL
        color: Theme.textBody
    }
    Icon { id: chev; anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } name: "chevronDown"; size: 12; color: Theme.textSubdued }
    MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: menu.popup(root, 0, root.height + 4) }
    EdMenu {
        id: menu
        width: Math.max(root.width, 180)
        items: root.options.map((o) => ({ label: o, radio: true, checked: o === root.value }))
        onChosen: (d) => { root.value = d.label; root.picked(d.label) }
    }
}

import QtQuick
import QtQuick.Controls.Basic

// One row of an EdMenu: check mark or icon, label, shortcut, submenu chevron.
MenuItem {
    id: item
    implicitHeight: 30
    leftPadding: 6; rightPadding: 8
    readonly property string key: action && action.key !== undefined ? action.key : ""
    readonly property string iconName: action && action.iconName !== undefined ? action.iconName : ""
    readonly property bool sub: (action && action.sub === true) || subMenu !== null

    indicator: Item {}
    arrow: Item {}
    contentItem: Item {
        implicitWidth: row.implicitWidth + keyText.implicitWidth + 40
        Row {
            id: row
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            Item {
                width: 16; height: 16
                anchors.verticalCenter: parent.verticalCenter
                Icon { anchors.centerIn: parent; size: 14; visible: item.checkable && item.checked; name: "check"; color: item.highlighted ? Theme.textOnAccent : Theme.accentText }
                Icon { anchors.centerIn: parent; size: 14; visible: !item.checkable && item.iconName !== ""; name: item.iconName || "dot"; color: item.highlighted ? Theme.textOnAccent : Theme.textSubdued }
            }
            Text {
                text: item.text
                anchors.verticalCenter: parent.verticalCenter
                font.family: Theme.fontSans; font.pixelSize: Theme.textL
                color: !item.enabled ? Theme.textDisabled : item.highlighted ? Theme.textOnAccent : Theme.textBody
            }
        }
        Text {
            id: keyText
            anchors { right: parent.right; rightMargin: item.sub ? 18 : 0; verticalCenter: parent.verticalCenter }
            text: item.key
            font.family: Theme.fontMono; font.pixelSize: Theme.textS
            color: item.highlighted ? "#d9e2ff" : Theme.textDisabled
        }
        Icon { visible: item.sub; anchors { right: parent.right; verticalCenter: parent.verticalCenter } size: 12; name: "chevronRight"; color: Theme.textSubdued }
    }
    background: Rectangle {
        implicitWidth: 220
        radius: Theme.radiusM
        color: item.highlighted && item.enabled ? Theme.accent : "transparent"
    }
}

import QtQuick
import QtQuick.Layouts

// Top bar: EffectDraft symbol + FilmDraft Pro, menus, workspace switcher, project status, Export.
Rectangle {
    id: root
    property var menus: ["File", "Edit", "Clip", "Timeline", "Marker", "Effects", "View", "Window", "Help"]
    property var workspaces: ["Edit", "Color", "Audio", "Titles", "Export"]
    property int currentWorkspace: 0
    property string projectName: "Nile Documentary"
    property string saveState: "Saved"
    signal workspaceActivated(int index)
    signal menuActivated(string name)
    signal exportClicked()

    implicitHeight: Theme.headerHeight
    radius: Theme.radiusPanel
    color: Theme.layer1
    Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 10; rightMargin: 10 } height: 1; color: "#0affffff" }

    RowLayout {
        anchors { fill: parent; leftMargin: 10; rightMargin: 8 }
        spacing: 12

        Row {
            spacing: 8
            Layout.alignment: Qt.AlignVCenter
            BrandSymbol { size: 20; anchors.verticalCenter: parent.verticalCenter }
            Text {
                text: "FilmDraft Pro"
                font.family: Theme.fontSans
                font.pixelSize: Theme.textXl
                font.weight: Font.Bold
                color: Theme.textTitle
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        Row {
            spacing: 0
            Repeater {
                // on narrow windows only the first menus show; the rest stay reachable from Window
                model: root.width >= 1180 ? root.menus : root.menus.slice(0, 5)
                delegate: Rectangle {
                    required property var modelData
                    width: menuText.implicitWidth + 16
                    height: 28
                    radius: Theme.radiusM
                    color: mm.containsMouse ? Theme.hover : "transparent"
                    Text {
                        id: menuText
                        anchors.centerIn: parent
                        text: parent.modelData
                        font.family: Theme.fontSans
                        font.pixelSize: Theme.textL
                        color: Theme.textBody
                    }
                    MouseArea { id: mm; anchors.fill: parent; hoverEnabled: true; onClicked: root.menuActivated(parent.modelData) }
                }
            }
        }

        Item { Layout.fillWidth: true }

        EdSegmented {
            model: root.workspaces
            currentIndex: root.currentWorkspace
            onActivated: (i) => { root.currentWorkspace = i; root.workspaceActivated(i) }
        }

        Item { Layout.fillWidth: true }

        Row {
            spacing: 6
            visible: root.width >= 1240          // project status gives way first on narrow windows
            Layout.alignment: Qt.AlignVCenter
            Rectangle { width: 6; height: 6; radius: 3; color: Theme.positive; anchors.verticalCenter: parent.verticalCenter }
            Text {
                text: root.projectName + " · " + root.saveState
                font.family: Theme.fontSans
                font.pixelSize: Theme.textM
                color: Theme.textSubdued
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        EdButton { text: "Export"; variant: "primary"; iconName: "export"; onClicked: root.exportClicked() }
    }
}

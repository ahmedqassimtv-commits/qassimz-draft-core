import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtQuick.Layouts

// Modal dialog frame: title bar, content, footer buttons.
//   EdDialog { title: "New project"; acceptText: "Create project"; onAccepted: ... ; <content> }
// `extraButtons` adds quiet buttons on the left of the footer, e.g. ["Restore defaults"]; they emit extraClicked(label).
Popup {
    id: dlg
    property string title: ""
    property string subtitle: ""
    property string acceptText: "OK"
    property string rejectText: "Cancel"
    property bool acceptEnabled: true
    property bool showFooter: true
    property bool destructive: false
    property var extraButtons: []
    default property alias content: body.data
    signal accepted()
    signal rejected()
    signal extraClicked(string label)

    parent: T.Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    padding: 0
    width: 720
    height: 520
    closePolicy: Popup.CloseOnEscape

    T.Overlay.modal: Rectangle { color: "#99000000" }
    background: Rectangle {
        radius: 12
        color: Theme.layer1
        border.width: 1; border.color: Theme.divider
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durationFast } }

    contentItem: ColumnLayout {
        spacing: 0
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: dlg.subtitle !== "" ? 64 : 52
            Column {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text { text: dlg.title; font.family: Theme.fontSans; font.pixelSize: Theme.titleS; font.weight: Font.DemiBold; color: Theme.textTitle }
                Text { visible: dlg.subtitle !== ""; text: dlg.subtitle; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
            }
            EdIconButton { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } iconName: "close"; tip: "Close"; onClicked: { dlg.rejected(); dlg.close() } }
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.dividerSoft }
        }
        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
        }
        Rectangle {
            visible: dlg.showFooter
            Layout.fillWidth: true
            Layout.preferredHeight: 60
            color: "transparent"
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.dividerSoft }
            Row {
                anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 6
                Repeater {
                    model: dlg.extraButtons
                    delegate: EdButton { required property var modelData; text: modelData; variant: "quiet"; onClicked: dlg.extraClicked(modelData) }
                }
            }
            Row {
                anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 8
                EdButton { text: dlg.rejectText; variant: "secondary"; size: 32; onClicked: { dlg.rejected(); dlg.close() } }
                EdButton { text: dlg.acceptText; variant: dlg.destructive ? "danger" : "primary"; size: 32; enabled: dlg.acceptEnabled; onClicked: { dlg.accepted(); dlg.close() } }
            }
        }
    }
}

import QtQuick
import QtQuick.Layouts

// About FilmDraft Pro.
EdDialog {
    id: dlg
    title: "About FilmDraft Pro"
    width: 480; height: 340
    acceptText: "Close"
    rejectText: "Licences"
    property string version: Qt.application.version !== "" ? Qt.application.version : "dev"
    property string build: ""
    property string engine: "EffectDraft engine"
    onRejected: Cmd.run("help.licences")
    ColumnLayout {
        anchors { fill: parent; margins: 24 }
        spacing: 10
        Row {
            spacing: 14
            ProductSymbol { size: 44; anchors.verticalCenter: parent.verticalCenter }
            Column { anchors.verticalCenter: parent.verticalCenter
                Text { text: "FilmDraft Pro"; font.family: Theme.fontSans; font.pixelSize: Theme.titleM; font.weight: Font.DemiBold; color: Theme.textTitle }
                Text { text: "Version " + dlg.version + (dlg.build !== "" ? " · build " + dlg.build : ""); font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textSubdued } }
        }
        Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: "Video editing, colour, sound, text and titles in one timeline, running on the " + dlg.engine + "."; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody }
        Text { text: "An EffectDraft product"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
        Item { Layout.fillHeight: true }
        Text { text: "Fonts: ZT Nature (Zelowtype) and Vazirmatn (SIL Open Font License 1.1)"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textDisabled }
    }
}

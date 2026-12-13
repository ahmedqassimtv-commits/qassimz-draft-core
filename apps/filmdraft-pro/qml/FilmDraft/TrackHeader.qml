import QtQuick

// Track header: target badge, name, lock / sync / visibility or mute.
Rectangle {
    id: root
    property string trackId: "V1"
    property string name: "Main"
    property bool audio: false
    property bool targeted: false
    property bool locked: false
    property bool synced: true
    property bool hidden: false
    signal targetToggled()

    color: Theme.layer2
    Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.dividerSoft }

    Rectangle {
        id: badge
        x: 8
        anchors.verticalCenter: parent.verticalCenter
        width: 26; height: 20; radius: Theme.radiusS
        color: root.targeted ? Theme.accent : Theme.controlHigh
        Text { anchors.centerIn: parent; text: root.trackId; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; font.weight: Font.Medium; color: root.targeted ? Theme.textOnAccent : Theme.textBody }
        MouseArea { anchors.fill: parent; onClicked: { root.targeted = !root.targeted; root.targetToggled() } }
    }
    Text {
        anchors { left: badge.right; leftMargin: 8; verticalCenter: parent.verticalCenter }
        width: parent.width - 42 - 8 - btns.width - 10
        text: root.name
        elide: Text.ElideRight
        font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody
    }
    Row {
        id: btns
        anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
        spacing: 0
        EdIconButton { size: 20; iconSize: 12; iconName: root.locked ? "lock" : "unlock"; checkable: true; checked: root.locked; onToggled: root.locked = checked; tip: "Lock " + root.trackId }
        EdIconButton { size: 20; iconSize: 12; iconName: "sync"; checkable: true; checked: root.synced; onToggled: root.synced = checked; tip: "Sync lock " + root.trackId }
        EdIconButton { size: 20; iconSize: 12; iconName: root.audio ? "mute" : (root.hidden ? "eyeOff" : "eye"); checkable: true; checked: root.hidden; onToggled: root.hidden = checked; tip: (root.audio ? "Mute " : "Hide ") + root.trackId }
    }
}

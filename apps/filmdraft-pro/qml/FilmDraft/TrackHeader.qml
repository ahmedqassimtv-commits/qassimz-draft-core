import QtQuick

// Track header (Parts 12–14): source patch, target, name, lock, sync lock, and eye (video) or mute + solo (audio).
// Clicking the patch slot connects the Source viewer's track to this track; the target (blue) badge
// decides where paste and edit commands go.
Rectangle {
    id: root
    property string trackId: "V1"
    property string name: "Main"
    property bool audio: false
    property string patch: ""          // source track patched here, e.g. "V1", or ""
    property bool targeted: false
    property bool locked: false
    property bool synced: true
    property bool hidden: false        // video: eye off · audio: muted
    property bool solo: false

    color: Theme.layer2
    Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.dividerSoft }

    Rectangle {   // source patch slot
        id: patchSlot
        x: 6
        anchors.verticalCenter: parent.verticalCenter
        width: 24; height: 18; radius: Theme.radiusS
        color: root.patch !== "" ? Theme.labels.seafoam[0] : "transparent"
        border.width: root.patch !== "" ? 0 : 1; border.color: Theme.dividerSoft
        Text { anchors.centerIn: parent; text: root.patch; font.family: Theme.fontMono; font.pixelSize: 9; color: "#ffffff" }
        MouseArea { anchors.fill: parent; onClicked: { root.patch = root.patch === "" ? root.trackId : ""; Cmd.run("track.patchSource", { track: root.trackId, source: root.patch }) } }
    }
    Rectangle {   // target
        id: badge
        anchors { left: patchSlot.right; leftMargin: 4; verticalCenter: parent.verticalCenter }
        width: 26; height: 20; radius: Theme.radiusS
        color: root.targeted ? Theme.accent : Theme.controlHigh
        Text { anchors.centerIn: parent; text: root.trackId; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; font.weight: Font.Medium; color: root.targeted ? Theme.textOnAccent : Theme.textBody }
        MouseArea { anchors.fill: parent; onClicked: { root.targeted = !root.targeted; Cmd.run("track.setTarget", { track: root.trackId, on: root.targeted }) } }
    }
    Text {
        anchors { left: badge.right; leftMargin: 6; verticalCenter: parent.verticalCenter }
        width: parent.width - badge.x - badge.width - 6 - btns.width - 8
        text: root.name
        elide: Text.ElideRight
        font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody
    }
    Row {
        id: btns
        anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
        spacing: 0
        EdIconButton { size: 20; iconSize: 12; iconName: root.locked ? "lock" : "unlock"; checkable: true; checked: root.locked; tip: "Lock " + root.trackId
            onToggled: { root.locked = checked; Cmd.run("track.setLock", { track: root.trackId, on: checked }) } }
        EdIconButton { size: 20; iconSize: 12; iconName: "sync"; checkable: true; checked: root.synced; tip: "Sync lock " + root.trackId
            onToggled: { root.synced = checked; Cmd.run("track.setSyncLock", { track: root.trackId, on: checked }) } }
        EdIconButton { size: 20; iconSize: 12; iconName: root.audio ? "mute" : (root.hidden ? "eyeOff" : "eye"); checkable: true; checked: root.hidden
            tip: (root.audio ? "Mute " : "Hide ") + root.trackId
            onToggled: { root.hidden = checked; Cmd.run(root.audio ? "track.setMute" : "track.setVisible", { track: root.trackId, on: root.audio ? checked : !checked }) } }
        Rectangle {
            visible: root.audio
            width: 20; height: 20; radius: Theme.radiusS
            color: root.solo ? Theme.notice : "transparent"
            Text { anchors.centerIn: parent; text: "S"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; font.weight: Font.DemiBold; color: root.solo ? "#111111" : Theme.textSubdued }
            MouseArea { anchors.fill: parent; onClicked: { root.solo = !root.solo; Cmd.run("track.setSolo", { track: root.trackId, on: root.solo }) } }
        }
    }
}

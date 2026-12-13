import QtQuick

// Program / Source viewer with transport.
// Put the engine's video item in `videoSurface` (e.g. a VideoOutput or your own QQuickItem).
// Without one, a placeholder frame is drawn so the layout can be checked.
EdPanel {
    id: root
    property alias videoSurface: frameSlot.data
    property string sequenceName: "Rough cut 3"
    property string timecode: "00:01:24:12"
    property string frameRate: "25.00 fps"
    property real aspect: 16 / 9
    property bool playing: false
    property real progress: 0.42           // 0..1, playhead position in the mini scrubber
    property int sourceIndex: 1            // 0 Source, 1 Timeline
    signal playToggled()
    signal stepBack()
    signal stepForward()
    signal goStart()
    signal goEnd()
    signal markIn()
    signal markOut()

    header: [
        Row {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 12
            EdSegmented { model: ["Source", "Timeline"]; currentIndex: root.sourceIndex; onActivated: (i) => root.sourceIndex = i }
            Text { text: root.sequenceName; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
        },
        Row {
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            spacing: 2
            EdButton { visible: root.width >= 520; text: "Fit"; variant: "quiet"; size: 26 }
            EdButton { visible: root.width >= 520; text: "Full"; variant: "quiet"; size: 26 }
            EdIconButton { iconName: "safe"; size: 26; tip: "Safe margins" }
            EdIconButton { iconName: "compare"; size: 26; tip: "Compare" }
            EdIconButton { iconName: "gear"; size: 26; tip: "Viewer settings" }
        }
    ]

    Rectangle {
        id: stage
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: transport.top }
        color: Theme.viewerBack

        Item {
            id: frameBox
            anchors.centerIn: parent
            width: Math.min(parent.width - 32, (parent.height - 32) * root.aspect)
            height: width / root.aspect

            Rectangle {   // placeholder until the engine supplies a frame
                anchors.fill: parent
                visible: frameSlot.children.length === 0
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#2b1d4a" }
                    GradientStop { position: 0.45; color: "#c8571e" }
                    GradientStop { position: 0.62; color: "#3a2347" }
                    GradientStop { position: 1.0; color: "#141026" }
                }
                Text { anchors.centerIn: parent; text: "Video frame"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: "#80ffffff" }
            }
            Item { id: frameSlot; anchors.fill: parent }
        }

        Rectangle {
            x: 14; y: 12
            width: tcLabel.implicitWidth + 12; height: 22; radius: Theme.radiusS
            color: "#a6000000"
            Text { id: tcLabel; anchors.centerIn: parent; text: root.timecode; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textTitle }
        }
        Rectangle {
            anchors { right: parent.right; rightMargin: 14; top: parent.top; topMargin: 12 }
            width: fps.implicitWidth + 26; height: 22; radius: Theme.radiusS
            color: "#a6000000"
            Rectangle { x: 8; anchors.verticalCenter: parent.verticalCenter; width: 6; height: 6; radius: 3; color: Theme.positive }
            Text { id: fps; x: 19; anchors.verticalCenter: parent.verticalCenter; text: root.frameRate; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textTitle }
        }
    }

    Item {
        id: transport
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 52
        Rectangle {   // mini scrubber
            anchors { left: parent.left; right: parent.right; top: parent.top }
            height: 3
            color: Theme.control
            Rectangle { width: parent.width * root.progress; height: parent.height; color: Theme.accent }
            Rectangle { x: parent.width * 0.28; width: parent.width * 0.18; height: parent.height; color: "#524069fd" }
        }
        Text {
            anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter; verticalCenterOffset: 2 }
            text: root.timecode
            font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.accentText
        }
        Row {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: 2
            spacing: 4
            EdIconButton { visible: root.width >= 600; iconName: "markIn"; tip: "Mark in (I)"; onClicked: root.markIn() }
            EdIconButton { visible: root.width >= 600; iconName: "markOut"; tip: "Mark out (O)"; onClicked: root.markOut() }
            EdIconButton { visible: root.width >= 640; iconName: "goIn"; tip: "Go to in" }
            Item { visible: root.width >= 600; width: 8; height: 1 }
            EdIconButton { iconName: "stepBack"; tip: "Go to start"; onClicked: root.goStart() }
            EdIconButton { iconName: "frameBack"; tip: "Back one frame"; onClicked: root.stepBack() }
            EdIconButton {
                iconName: root.playing ? "pause" : "play"
                size: 32; iconSize: 18; checkable: true; accented: true; checked: true
                tip: "Play / pause (Space)"
                onClicked: { checked = true; root.playing = !root.playing; root.playToggled() }
            }
            EdIconButton { iconName: "frameFwd"; tip: "Forward one frame"; onClicked: root.stepForward() }
            EdIconButton { iconName: "stepFwd"; tip: "Go to end"; onClicked: root.goEnd() }
        }
        Row {
            visible: root.width >= 520
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter; verticalCenterOffset: 2 }
            spacing: 2
            EdIconButton { iconName: "insert"; tip: "Insert (,)" }
            EdIconButton { iconName: "overwrite"; tip: "Overwrite (.)" }
            EdIconButton { iconName: "camera"; tip: "Export frame" }
        }
    }
}

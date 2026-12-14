import QtQuick
import QtQuick.Shapes

// One clip on a track. Video clips show a name bar and a thumbnail strip; audio clips show a waveform.
Rectangle {
    id: root
    property string label: ""
    property color bright: Theme.accent
    property color dark: Theme.accentSubtle
    property bool video: true
    property bool selected: false
    property bool hasEffect: false
    property var waveform: []          // 0..1 peaks, from the engine; a demo shape is drawn when empty
    property color thumbTint: "#3a280e"
    property bool enabledClip: true
    signal clicked()
    signal rightClicked()

    radius: Theme.radiusS
    color: root.dark
    clip: true
    border.width: root.selected ? 2 : 0
    border.color: Theme.textTitle

    Rectangle {   // name bar
        id: bar
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 16
        color: root.bright
        Row {
            x: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            Text {
                visible: root.hasEffect
                text: "fx"
                font.family: Theme.fontMono; font.pixelSize: 9; font.weight: Font.Bold
                color: Theme.textTitle
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                text: root.label
                font.family: Theme.fontSans; font.pixelSize: Theme.textS
                color: "#ffffff"
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    Rectangle {   // thumbnail strip (video)
        visible: root.video
        anchors { left: parent.left; top: bar.bottom; bottom: parent.bottom; leftMargin: 2; bottomMargin: 2; topMargin: 2 }
        width: Math.min(parent.width - 4, 48)
        radius: 2
        color: root.thumbTint
    }

    Shape {   // waveform (audio)
        visible: !root.video
        anchors { left: parent.left; right: parent.right; top: bar.bottom; bottom: parent.bottom; margins: 2 }
        // Qt 6.6+: curve renderer for crisp edges. Older Qt: multisampled layer instead.
        Component.onCompleted: if (Shape.CurveRenderer !== undefined) preferredRendererType = Shape.CurveRenderer
        layer.enabled: Shape.CurveRenderer === undefined
        layer.samples: 4
        ShapePath {
            fillColor: root.bright
            strokeColor: "transparent"
            PathSvg {
                path: {
                    const w = Math.max(10, root.width - 4), h = Math.max(6, root.height - 20), mid = h / 2
                    const n = 60
                    let top = "M0 " + mid, bot = ""
                    for (let i = 0; i <= n; i++) {
                        const x = i * w / n
                        const p = root.waveform.length > 0 ? root.waveform[Math.floor(i * (root.waveform.length - 1) / n)]
                                                           : 0.15 + 0.8 * Math.abs(Math.sin(i * 0.9) * Math.cos(i * 0.33 + 1))
                        const a = p * mid
                        top += " L" + x.toFixed(1) + " " + (mid - a).toFixed(1)
                        bot = " L" + x.toFixed(1) + " " + (mid + a).toFixed(1) + bot
                    }
                    return top + " L" + w + " " + mid + bot + " Z"
                }
            }
        }
    }

    opacity: enabledClip ? 1 : 0.45
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: (m) => { root.clicked(); if (m.button === Qt.RightButton) root.rightClicked() } }
}

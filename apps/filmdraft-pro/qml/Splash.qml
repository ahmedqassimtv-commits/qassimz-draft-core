import QtQuick
import QtQuick.Window
import QtQuick.Shapes

// FilmDraft Pro start-up screen (design: Figma "FilmDraft Pro · Splash").
// Kept apart from the interface module on purpose: main.cpp shows it before the interface loads,
// sets `status` and `progress` as start-up goes on, and closes it once the main window is up.
// It uses no Theme, controls or engine, so it appears immediately.
Window {
    id: splash
    width: 750
    height: 500
    flags: Qt.SplashScreen | Qt.FramelessWindowHint
    color: "transparent"
    visible: true
    title: "FilmDraft Pro"

    property string status: "Starting…"
    property real progress: 0.08            // 0..1, set by main.cpp
    property string version: "Version " + (Qt.application.version !== "" ? Qt.application.version : "dev")

    readonly property color amber: "#f0a34a"
    readonly property color violet: "#8067ff"

    Rectangle {
        id: card
        anchors.fill: parent
        radius: 16
        color: "#161616"
        border.color: Qt.rgba(1, 1, 1, 0.08)
        border.width: 1
        clip: true

        // ── product (top left): amber symbol straight on the background, then the name
        Shape {
            id: symbol
            x: 32; y: 32
            width: 240; height: 240
            scale: 56 / 240
            transformOrigin: Item.TopLeft
            layer.enabled: true
            layer.samples: 4
            ShapePath {
                fillColor: splash.amber
                strokeColor: "transparent"
                fillRule: ShapePath.OddEvenFill
                PathSvg { path: "M0 0H240V240H0Z M92 0H120L60 240H32Z M180 0H208L148 240H120Z" }
            }
        }
        Column {
            x: 100; y: 36
            spacing: 2
            Text { text: "FilmDraft Pro"; color: "#f2f2f2"; font.family: "Barlow"; font.weight: Font.DemiBold; font.pixelSize: 24 }
            Text { text: "Video editing"; color: "#afafaf"; font.family: "Barlow"; font.pixelSize: 13 }
        }

        // ── notices and live status
        Column {
            x: 32; y: 160
            width: 240
            spacing: 14
            Text {
                text: "© " + new Date().getFullYear() + " EffectDraft. All rights reserved."
                color: "#8a8a8a"; font.family: "Barlow"; font.pixelSize: 11
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                text: "Powered by the Draft Core engine. For legal notices, go to the About FilmDraft Pro screen."
                color: "#8a8a8a"; font.family: "Barlow"; font.weight: Font.Medium; font.pixelSize: 11
            }
            Text {
                objectName: "statusText"
                width: parent.width
                elide: Text.ElideRight
                text: splash.status
                color: Qt.rgba(0.941, 0.639, 0.290, 0.85)
                font.family: "Azeret Mono"; font.pixelSize: 10
            }
        }

        Text {
            x: 32; y: 418
            text: splash.version
            color: "#6d6d6d"; font.family: "Azeret Mono"; font.pixelSize: 10
        }
        Text {
            x: 32; y: 446
            text: "An EffectDraft product"
            color: "#8a8a8a"; font.family: "Barlow"; font.weight: Font.Medium; font.pixelSize: 13
        }

        // ── artwork (right): dusk over water with the product stripes laid faintly over it
        Rectangle {
            id: art
            x: 320; y: 16
            width: 414; height: 468
            radius: 10
            clip: true
            gradient: Gradient {
                GradientStop { position: 0.00; color: "#0e1330" }
                GradientStop { position: 0.38; color: "#4a2466" }
                GradientStop { position: 0.62; color: "#c8573a" }
                GradientStop { position: 0.72; color: "#f0a34a" }
                GradientStop { position: 0.80; color: "#3a2230" }
                GradientStop { position: 1.00; color: "#120d12" }
            }

            // sun: soft radial glow sitting on the horizon
            Rectangle {
                id: sun
                width: 120; height: 120
                x: 147; y: 268
                radius: width / 2
                color: "transparent"
                Repeater {
                    // stacked discs make a soft glow without a shader or image
                    model: 24
                    Rectangle {
                        readonly property real f: 1 - index / 24
                        width: sun.width * f; height: width
                        radius: width / 2
                        anchors.centerIn: parent
                        color: index < 12 ? Qt.rgba(0.941, 0.639, 0.290, 0.045)
                                         : Qt.rgba(1.0, 0.851, 0.627, 0.08)
                    }
                }
                SequentialAnimation on opacity {
                    loops: Animation.Infinite
                    NumberAnimation { from: 0.85; to: 1.0; duration: 1600; easing.type: Easing.InOutSine }
                    NumberAnimation { from: 1.0; to: 0.85; duration: 1600; easing.type: Easing.InOutSine }
                }
            }

            // product stripes: the symbol's two slanted bars (240-unit box), faint and large
            Shape {
                x: -40; y: -60
                width: 240; height: 240
                scale: 520 / 240
                transformOrigin: Item.TopLeft
                opacity: 0.07
                antialiasing: true
                layer.enabled: true
                layer.samples: 4
                ShapePath {
                    fillColor: "white"
                    strokeColor: "transparent"
                    PathSvg { path: "M92 0H120L60 240H32Z M180 0H208L148 240H120Z" }
                }
            }
        }

        // ── progress bar along the bottom of the artwork
        Rectangle {
            id: barBg
            x: 326; y: 472
            width: 402; height: 6
            radius: 3
            color: Qt.rgba(1, 1, 1, 0.18)
            Rectangle {
                objectName: "progressBar"
                height: parent.height
                radius: 3
                width: Math.max(height, parent.width * Math.min(1, Math.max(0, splash.progress)))
                Behavior on width { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: splash.amber }
                    GradientStop { position: 1.0; color: splash.violet }
                }
            }
        }
    }
}

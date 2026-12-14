import QtQuick
import QtQuick.Shapes

// The FilmDraft Pro product symbol: the 240-unit block cut right through by two beams at 1 : 4,
// leaving frames on a strip. Used inside the application in place of the company mark.
Item {
    id: root
    property real size: 20
    property color color: Theme.productAmber
    implicitWidth: size
    implicitHeight: size

    Shape {
        width: 240; height: 240
        anchors.centerIn: parent
        scale: root.size / 240
        // Qt 6.6+: curve renderer. Older Qt: multisampled layer.
        Component.onCompleted: if (Shape.CurveRenderer !== undefined) preferredRendererType = Shape.CurveRenderer
        layer.enabled: Shape.CurveRenderer === undefined
        layer.samples: 4
        ShapePath {
            fillColor: root.color
            strokeColor: "transparent"
            fillRule: ShapePath.OddEvenFill
            PathSvg { path: "M0 0H240V240H0Z M92 0H120L60 240H32Z M180 0H208L148 240H120Z" }
        }
    }
}

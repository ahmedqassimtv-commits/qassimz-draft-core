import QtQuick
import QtQuick.Shapes

// The EffectDraft symbol (Light Cuts): a 240-unit block cut by two beams at a 1:4 slope.
// Keep it one flat colour. Default is EffectDraft violet.
Item {
    id: root
    property real size: 20
    property color color: Theme.brandViolet
    implicitWidth: size
    implicitHeight: size

    Shape {
        width: 240
        height: 240
        anchors.centerIn: parent
        scale: root.size / 240
        // Qt 6.6+: curve renderer for crisp edges. Older Qt: multisampled layer instead.
        Component.onCompleted: if (Shape.CurveRenderer !== undefined) preferredRendererType = Shape.CurveRenderer
        layer.enabled: Shape.CurveRenderer === undefined
        layer.samples: 4
        ShapePath {
            fillColor: root.color
            strokeColor: "transparent"
            fillRule: ShapePath.OddEvenFill
            PathSvg { path: "M0 0H240V240H0Z M240 56L96 92H240Z M240 148L96 184H240Z" }
        }
    }
}

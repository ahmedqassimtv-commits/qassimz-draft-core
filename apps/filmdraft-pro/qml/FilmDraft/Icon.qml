import QtQuick
import QtQuick.Shapes
import "IconData.js" as IconData

// One interface icon from the 24 px set, drawn as a vector so it is sharp at any size.
// Usage: Icon { name: "play"; size: 18; color: Theme.textTitle }
Item {
    id: root
    property string name: "dot"
    property real size: 20
    property color color: Theme.textBody
    property real strokeWidth: 1.5          // in 24-grid units, like the design
    readonly property bool filled: IconData.filled[name] === true

    onNameChanged: if (name !== "" && IconData.paths[name] === undefined) console.warn("FilmDraft: unknown icon", name)
    implicitWidth: size
    implicitHeight: size

    Shape {
        width: 24
        height: 24
        anchors.centerIn: parent
        scale: root.size / 24
        // Qt 6.6+: curve renderer for crisp edges. Older Qt: multisampled layer instead.
        Component.onCompleted: if (Shape.CurveRenderer !== undefined) preferredRendererType = Shape.CurveRenderer
        layer.enabled: Shape.CurveRenderer === undefined
        layer.samples: 4
        ShapePath {
            strokeColor: root.color
            strokeWidth: root.strokeWidth
            fillColor: root.filled ? root.color : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: IconData.paths[root.name] !== undefined ? IconData.paths[root.name] : IconData.paths["dot"] }
        }
    }
}

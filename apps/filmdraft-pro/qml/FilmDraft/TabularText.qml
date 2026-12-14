import QtQuick

// Text whose digits each sit in a cell of the same width, so a running timecode or counter never shifts
// sideways as its numbers change (the interface font has proportional figures). Other characters keep
// their own width. Use it wherever a number changes while people watch it: playhead, viewer, meters.
Row {
    id: root
    property string text: ""
    property string family: Theme.fontMono
    property int pixelSize: Theme.textM
    property int weight: Font.Normal
    property color color: Theme.textBody
    property bool underline: false

    FontMetrics { id: fm; font.family: root.family; font.pixelSize: root.pixelSize; font.weight: root.weight }
    readonly property real digitWidth: Math.max(fm.advanceWidth("0"), fm.advanceWidth("2"), fm.advanceWidth("4"),
                                                fm.advanceWidth("6"), fm.advanceWidth("8"), fm.advanceWidth("3"))

    Repeater {
        model: root.text.split("")
        Text {
            required property string modelData
            readonly property bool digit: modelData >= "0" && modelData <= "9"
            width: digit ? root.digitWidth : implicitWidth
            horizontalAlignment: Text.AlignHCenter
            text: modelData
            color: root.color
            font.family: root.family; font.pixelSize: root.pixelSize; font.weight: root.weight; font.underline: root.underline
        }
    }
}

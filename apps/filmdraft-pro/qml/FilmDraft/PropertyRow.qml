import QtQuick

// One inspector row: label · slider · value field · keyframe toggle.
Item {
    id: root
    property string label: ""
    property string valueText: ""
    property real value: 0.5            // slider position 0..1
    property bool keyframed: false
    property bool showSlider: true
    signal valueMoved(real v)
    signal keyframeToggled()

    implicitHeight: 28
    width: parent ? parent.width : 280

    Text {
        anchors { left: parent.left; verticalCenter: parent.verticalCenter }
        width: 76
        text: root.label
        elide: Text.ElideRight
        font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued
    }
    EdSlider {
        visible: root.showSlider
        x: 80
        width: parent.width - 80 - 84 - 28
        anchors.verticalCenter: parent.verticalCenter
        value: root.value
        onMoved: root.valueMoved(value)
    }
    Rectangle {
        anchors { right: diamond.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
        width: 84; height: 24; radius: Theme.radiusS
        color: Theme.pasteboard
        border.width: 1; border.color: Theme.dividerSoft
        Text {
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            text: root.valueText
            font.family: Theme.fontMono; font.pixelSize: Theme.textS
            color: root.keyframed ? Theme.accentText : Theme.textBody
        }
    }
    Item {
        id: diamond
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        width: 20; height: 20
        Rectangle {
            anchors.centerIn: parent
            width: 8; height: 8; rotation: 45
            color: root.keyframed ? Theme.accent : "transparent"
            border.width: 1.5; border.color: root.keyframed ? Theme.accent : Theme.textSubdued
        }
        MouseArea { anchors.fill: parent; onClicked: { root.keyframed = !root.keyframed; root.keyframeToggled() } }
    }
}

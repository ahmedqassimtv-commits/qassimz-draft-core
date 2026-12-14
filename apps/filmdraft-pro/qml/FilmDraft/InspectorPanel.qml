import QtQuick
import QtQuick.Controls.Basic

// Inspector for the selected clip: Video / Audio / Info, grouped properties, effects list.
EdPanel {
    id: root
    property string clipName: "Felucca_Wide.mov"
    property string clipMeta: "V1 · 3840×2160 · 25 fps · 00:00:19:14"
    property var groups: [
        { title: "Transform", rows: [
            { label: "Position", value: "1920, 1080", pos: 0.5, key: true },
            { label: "Scale", value: "112.0%", pos: 0.56, key: true },
            { label: "Rotation", value: "0.0°", pos: 0.5, key: false },
            { label: "Anchor", value: "1920, 1080", pos: 0.5, key: false } ] },
        { title: "Opacity", rows: [
            { label: "Opacity", value: "100.0%", pos: 1.0, key: false },
            { label: "Blend", value: "Normal", pos: 0, key: false, noSlider: true } ] },
        { title: "Time", rows: [
            { label: "Speed", value: "100%", pos: 0.25, key: false } ] }
    ]
    property var effects: [ { name: "Colour balance", on: true }, { name: "Gaussian blur", on: false } ]

    header: [ EdTabs { x: 12; model: ["Video", "Audio", "Info"] } ]

    Text {
        visible: root.clipName === ""
        anchors { top: parent.top; topMargin: 18; horizontalCenter: parent.horizontalCenter }
        text: "(no clip selected)"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued
    }
    Flickable {
        visible: root.clipName !== ""
        anchors.fill: parent
        contentHeight: col.implicitHeight + 20
        clip: true
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Column {
            id: col
            x: 12
            width: parent.width - 24
            spacing: 0

            Row {
                height: 56
                spacing: 10
                Rectangle {
                    width: 48; height: 27; radius: 3
                    anchors.verticalCenter: parent.verticalCenter
                    gradient: Gradient { GradientStop { position: 0; color: "#c8571e" } GradientStop { position: 1; color: "#141026" } }
                }
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Text { text: root.clipName; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                    Text { text: root.clipMeta; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                }
            }

            Repeater {
                model: root.groups
                delegate: Column {
                    id: grp
                    required property var modelData
                    property bool open: true
                    width: col.width
                    Rectangle { width: parent.width; height: 1; color: Theme.dividerSoft }
                    Item {
                        width: parent.width; height: 34
                        Icon { name: grp.open ? "chevronDown" : "chevronRight"; size: 12; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                        Text { x: 18; anchors.verticalCenter: parent.verticalCenter; text: grp.modelData.title; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold; color: Theme.textTitle }
                        EdIconButton { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; size: 22; iconSize: 13; iconName: "undo"; tip: "Reset " + grp.modelData.title }
                        MouseArea { anchors { fill: parent; rightMargin: 28 } onClicked: grp.open = !grp.open }
                    }
                    Repeater {
                        model: grp.open ? grp.modelData.rows : []
                        delegate: PropertyRow {
                            required property var modelData
                            width: col.width
                            label: modelData.label
                            valueText: modelData.value
                            value: modelData.pos
                            keyframed: modelData.key
                            showSlider: modelData.noSlider !== true
                        }
                    }
                    Item { width: 1; height: 6 }
                }
            }

            Rectangle { width: parent.width; height: 1; color: Theme.dividerSoft }
            Item {
                width: parent.width; height: 34
                Text { anchors.verticalCenter: parent.verticalCenter; x: 18; text: "Effects"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold; color: Theme.textTitle }
                Icon { name: "chevronDown"; size: 12; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
            }
            Repeater {
                model: root.effects
                delegate: Rectangle {
                    required property var modelData
                    width: col.width; height: 34; radius: Theme.radiusM
                    color: Theme.layer2
                    border.width: 1; border.color: Theme.dividerSoft
                    Icon { x: 10; name: "transform"; size: 14; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                    Text { x: 32; anchors.verticalCenter: parent.verticalCenter; text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                    EdSwitch { anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter } checked: modelData.on }
                }
            }
        }
    }
}

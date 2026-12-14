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
    // Added effects: { name, on, rows } (rows as in groups). Each shows as its own section with an fx switch.
    property var effects: [
        { name: "Colour balance", on: true, rows: [ { label: "Shadows", value: "0.0", pos: 0.5, key: false }, { label: "Highlights", value: "+12.0", pos: 0.62, key: false } ] },
        { name: "Gaussian blur", on: false, rows: [ { label: "Blurriness", value: "24.0", pos: 0.3, key: true }, { label: "Repeat edge pixels", value: "On", pos: 0, key: false, noSlider: true } ] } ]
    // Every section in display order: the fixed ones, then the added effects.
    readonly property var sections: groups.concat(effects.map((e) => ({ title: e.name, on: e.on, rows: e.rows || [], effect: true })))

    header: [ EdTabs { x: 12; model: ["Video", "Audio", "Info"] } ]

    Text {
        visible: root.clipName === ""
        anchors { top: parent.top; topMargin: 18; horizontalCenter: parent.horizontalCenter }
        text: "(no clip selected)"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued
    }
    Flickable {
        interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
        WheelScroll {}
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
                model: root.sections
                delegate: Column {
                    id: grp
                    required property var modelData
                    property bool open: true
                    // fx switch, like Premiere: off = the effect is bypassed and its controls are locked until turned back on
                    property bool on: modelData.on !== false
                    width: col.width
                    Rectangle { width: parent.width; height: 1; color: Theme.dividerSoft }
                    Item {
                        width: parent.width; height: 34
                        Rectangle {
                            id: fx
                            width: 22; height: 18; radius: 3
                            anchors.verticalCenter: parent.verticalCenter
                            color: grp.on ? "transparent" : Theme.layer2
                            border.width: 1; border.color: grp.on ? Theme.accentText : Theme.divider
                            Text { anchors.centerIn: parent; text: "fx"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; font.italic: true; font.weight: Font.DemiBold
                                   color: grp.on ? Theme.accentText : Theme.textDisabled; font.strikeout: !grp.on }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                ToolTip.visible: containsMouse; hoverEnabled: true; ToolTip.text: grp.on ? "Turn " + grp.modelData.title + " off" : "Turn " + grp.modelData.title + " on"
                                onClicked: { grp.on = !grp.on; Cmd.run("effect.toggle", { effect: grp.modelData.title, on: grp.on }) } }
                        }
                        Icon { x: 30; name: grp.open ? "chevronDown" : "chevronRight"; size: 12; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                        Text { x: 46; anchors.verticalCenter: parent.verticalCenter; text: grp.modelData.title; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold
                               color: grp.on ? Theme.textTitle : Theme.textDisabled }
                        EdIconButton { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; size: 22; iconSize: 13; iconName: "undo"; tip: "Reset " + grp.modelData.title; enabled: grp.on }
                        MouseArea { anchors { fill: parent; leftMargin: 28; rightMargin: 28 } onClicked: grp.open = !grp.open }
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
                            enabled: grp.on          // locked while the effect is off
                            opacity: grp.on ? 1 : 0.4
                        }
                    }
                    Item { width: 1; height: 6 }
                }
            }
        }
    }
}

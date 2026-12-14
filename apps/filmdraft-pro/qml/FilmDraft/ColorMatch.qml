import QtQuick
import QtQuick.Layouts

// Match to a reference: reference, current and suggested frames, strength, and the proposed changes
// as normal controls you can switch off. Apply runs color.match { reference, strength, changes, scope }.
Item {
    id: root
    property string strength: "80%"
    property var off: ({})
    property var changes: [["exp", "Exposure", "Light · midtones", "+0.30 EV"], ["temp", "Temperature", "White balance", "+380 K"], ["tint", "Tint", "White balance", "−2"],
                           ["con", "Contrast", "Contrast", "1.06"], ["sat", "Saturation", "Saturation", "+9%"], ["skin", "Keep skin tones", "Skin guard", "On"]]
    readonly property int count: changes.filter((c) => !off[c[0]]).length

    RowLayout {
        anchors { fill: parent; margins: 10 }
        spacing: 12
        Row {
            spacing: 8
            Layout.alignment: Qt.AlignTop
            Repeater {
                model: [["Reference · shot 01", "village", "#28ffb040", "#ffc974"], ["Current · shot 04", "felucca", "#40000000", "#6bc7ff"], ["Suggested result", "felucca", "#18ffb040", Theme.accent]]
                delegate: Column {
                    required property var modelData
                    spacing: 4
                    SceneFrame { width: 200; height: 112; radius: 6; scene: modelData[1]; tint: modelData[2]; border.width: 2; border.color: modelData[3] }
                    Text { text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 4
            RowLayout {
                Text { text: "Suggested changes"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                Text { text: "86% · strong match"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: "#18c16e" }
                Item { Layout.fillWidth: true }
                EdSegmented { model: ["50%", "80%", "100%"]; currentIndex: model.indexOf(root.strength); onActivated: (i) => root.strength = model[i] }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2; columnSpacing: 16; rowSpacing: 0
                Repeater {
                    model: root.changes
                    delegate: EdCheck {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData[1] + "  ·  " + modelData[2]
                        hint: modelData[3]
                        checked: !root.off[modelData[0]]
                        onToggled: { const o = Object.assign({}, root.off); o[modelData[0]] = !checked; root.off = o }
                    }
                }
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                Text { Layout.fillWidth: true; text: "Adds a Match clip operation with " + root.count + " changes. Undo or edit it like any other."; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued; elide: Text.ElideRight }
                EdButton { text: "Match the whole group"; onClicked: Cmd.run("color.match", { scope: "group", strength: root.strength }) }
                EdButton { text: "Apply to shot 04"; variant: "primary"; onClicked: Cmd.run("color.match", { scope: "shot", strength: root.strength, changes: root.changes.filter((c) => !root.off[c[0]]).map((c) => c[0]) }) }
            }
        }
    }
}

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Looks: finished grades built from editable blocks. Pick a look, set its strength, reorder or tune blocks.
// Runs color.applyLook { look, strength, target }, color.reorderBlock, color.saveLook.
Item {
    id: root
    property string cat: "All"
    property string look: "Golden river"
    property real strength: 0.8
    property var looks: [
        ["Golden river", "Warm negative · soft print", "Film emulation", "felucca", "#22ffb040"], ["Daylight 250", "Negative · neutral print", "Film emulation", "village", "transparent"],
        ["Tungsten 500", "Negative · warm print", "Film emulation", "market", "#22ff9020"], ["Reversal 100", "Punchy · deep blues", "Film emulation", "drone", "#202040ff"],
        ["Faded archive", "Lifted blacks · grain", "Creative", "desert", "#40ffffff"], ["Night teal", "Cool shadows · warm skin", "Creative", "night", "#3000c0c0"],
        ["Dust road", "Bleached · warm highs", "Creative", "desert", "#30ffd090"], ["Blue hour", "Cool overall", "Creative", "village", "#384060ff"],
        ["Mono silver", "Neutral black and white", "Black and white", "felucca", "#a0808080"], ["Mono warm", "Toned black and white", "Black and white", "market", "#a0907050"],
        ["Interview skin", "Saved from shot 01", "My looks", "market", "transparent"], ["Title glow", "Saved from shot 02", "My looks", "title", "#20ffffff"] ]
    property var blocks: [["Film negative", [["Stock", "250D"], ["Density", "0.9"]]], ["Warm highlights", [["Amount", "0.12"], ["Range", "0.70 – 1"]]],
                          ["Print", [["Contrast", "1.08"], ["Black lift", "0.02"]]], ["Grain", [["Size", "Fine"], ["Amount", "18%"]]]]
    readonly property var shown: looks.filter((l) => cat === "All" || l[2] === cat)

    RowLayout {
        anchors { fill: parent; margins: 10 }
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 6
            EdSegmented { model: ["All", "Film emulation", "Creative", "Black and white", "My looks"]; currentIndex: model.indexOf(root.cat); onActivated: (i) => root.cat = model[i] }
            GridView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                id: g
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                cellWidth: 150; cellHeight: 112
                model: root.shown
                delegate: Rectangle {
                    required property var modelData
                    width: 142; height: 104; radius: Theme.radiusL
                    color: root.look === modelData[0] ? Theme.accentSubtle : Theme.layer2
                    border.width: 1; border.color: root.look === modelData[0] ? Theme.accent : Theme.dividerSoft
                    SceneFrame { x: 5; y: 5; width: parent.width - 10; height: 60; radius: 5; scene: modelData[3]; tint: modelData[4] }
                    Text { x: 8; y: 70; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; font.weight: Font.Medium; color: Theme.textTitle }
                    Text { x: 8; y: 86; width: parent.width - 12; elide: Text.ElideRight; text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                    MouseArea { anchors.fill: parent; onClicked: { root.look = modelData[0]; Cmd.run("color.previewLook", { look: modelData[0] }) } }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: false; Layout.preferredWidth: 330; Layout.fillHeight: true
            spacing: 6
            RowLayout {
                Text { text: root.look; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                Item { Layout.fillWidth: true }
                Text { text: "Strength " + Math.round(root.strength * 100) + "%"; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textSubdued }
            }
            EdSlider { Layout.fillWidth: true; value: root.strength; onMoved: { root.strength = value; Cmd.run("color.lookStrength", { value: value }) } }
            Text { text: "Blocks · top to bottom · drag to reorder"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: root.blocks
                    delegate: Rectangle {
                        required property var modelData
                        width: 160; height: 40; radius: Theme.radiusM; color: Theme.layer2; border.width: 1; border.color: Theme.dividerSoft
                        Text { x: 8; y: 4; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle }
                        Text { x: 8; y: 21; text: modelData[1].map((p) => p[0] + " " + p[1]).join(" · "); font.family: Theme.fontMono; font.pixelSize: 9; color: Theme.textSubdued }
                    }
                }
            }
            Item { Layout.fillHeight: true }
            RowLayout {
                spacing: 6
                EdButton { text: "Add block"; iconName: "plus"; variant: "quiet"; onClicked: Cmd.run("color.addBlock", { look: root.look }) }
                EdButton { text: "Save as my look…"; onClicked: Cmd.run("color.saveLook", { look: root.look }) }
                EdButton { text: "Apply"; variant: "primary"; onClicked: Cmd.run("color.applyLook", { look: root.look, strength: root.strength, target: "group" }) }
            }
        }
    }
}

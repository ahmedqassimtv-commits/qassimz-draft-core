import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Keyboard shortcuts (Part 16): keyboard map per modifier, colour-coded by scope, a searchable command list,
// and the selected key. Assigning runs shortcuts.assign { key, modifiers, command }; Save as… shortcuts.saveSet.
EdDialog {
    id: dlg
    title: "Keyboard shortcuts"
    subtitle: "FilmDraft Pro default"
    width: 1180; height: 700
    extraButtons: ["Save as…"]
    property string mods: ""
    property string selKey: "I"
    property string search: ""
    readonly property var map: ({
        "": { "`": ["Maximize panel", "a"], "1": ["Workspace 1", "a"], "Q": ["Ripple trim previous", "p"], "W": ["Ripple trim next", "p"], "E": ["Extend edit", "p"], "R": ["Rate stretch", "a"], "T": ["Type tool", "a"],
              "Y": ["Slip", "a"], "U": ["Slide", "a"], "I": ["Mark in", "b"], "O": ["Mark out", "b"], "P": ["Pen", "a"], "A": ["Track select forward", "a"], "S": ["Snap", "p"], "D": ["Select clip at playhead", "p"],
              "H": ["Hand", "a"], "J": ["Shuttle left", "b"], "K": ["Stop", "b"], "L": ["Shuttle right", "b"], ";": ["Lift", "p"], "'": ["Extract", "p"], "Z": ["Zoom", "a"], "X": ["Mark clip", "p"],
              "C": ["Blade", "a"], "V": ["Selection", "a"], "B": ["Ripple edit", "a"], "N": ["Rolling edit", "a"], "M": ["Add marker", "b"], ",": ["Insert", "p"], ".": ["Overwrite", "p"], "Space": ["Play / stop", "b"] },
        "Ctrl": { "Z": ["Undo", "a"], "C": ["Copy", "a"], "V": ["Paste", "a"], "X": ["Cut", "a"], "S": ["Save", "a"], "N": ["New project", "a"], "O": ["Open project", "a"], "I": ["Import", "a"], "M": ["Export media", "a"],
                  "K": ["Add edit", "p"], "D": ["Video transition", "p"], "U": ["Make subclip", "p"], "F": ["Find", "p"], "B": ["New bin", "p"], "A": ["Select all", "a"] },
        "Shift": { "A": ["Track select backward", "a"], "I": ["Go to in", "b"], "O": ["Go to out", "b"], "T": ["Trim mode", "p"], "E": ["Export frame", "p"], "M": ["Next marker", "p"], "1": ["Media panel", "a"], "2": ["Viewer", "a"], "3": ["Timeline", "a"] },
        "Alt": { "I": ["Clear in", "b"], "O": ["Clear out", "b"], "X": ["Clear in and out", "b"] } })
    readonly property var rows: [["`", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "="], ["Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]"],
                                 ["A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'"], ["Z", "X", "C", "V", "B", "N", "M", ",", ".", "/"]]
    readonly property var scopeColour: ({ "a": "#6d4ee4", "p": "#088670", "b": "#e06400" })
    readonly property var cur: (map[mods] || {})[selKey]
    readonly property var commands: {
        const out = []
        for (const m in map) for (const k in map[m]) out.push([map[m][k][0], (m ? m + "+" : "") + k, ({ a: "Application", p: "Panel", b: "Both" })[map[m][k][1]]])
        return out.sort((x, y) => x[0].localeCompare(y[0])).filter((c) => search === "" || c[0].toLowerCase().indexOf(search.toLowerCase()) >= 0)
    }
    onExtraClicked: (l) => Cmd.run("shortcuts.saveSet")

    ColumnLayout {
        anchors { fill: parent; margins: 14 }
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            EdSegmented { model: ["No modifier", "Ctrl", "Shift", "Alt"]; currentIndex: ["", "Ctrl", "Shift", "Alt"].indexOf(dlg.mods); onActivated: (i) => dlg.mods = ["", "Ctrl", "Shift", "Alt"][i] }
            Item { Layout.fillWidth: true }
            Repeater { model: [["#6d4ee4", "Application"], ["#088670", "Panel"], ["#e06400", "Both"], ["#2c2c2c", "Free"]]
                delegate: Row { required property var modelData; spacing: 6
                    Rectangle { width: 14; height: 14; radius: 3; color: modelData[0]; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: modelData[1]; rightPadding: 10; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter } } }
        }
        Column {   // keyboard
            Layout.alignment: Qt.AlignHCenter
            spacing: 6
            Repeater {
                model: dlg.rows
                delegate: Row {
                    required property int index
                    required property var modelData
                    x: index * 22
                    spacing: 6
                    Repeater {
                        model: modelData
                        delegate: Rectangle {
                            required property var modelData
                            readonly property var a: (dlg.map[dlg.mods] || {})[modelData]
                            width: 74; height: 56; radius: Theme.radiusL
                            color: a ? dlg.scopeColour[a[1]] : Theme.control
                            border.width: dlg.selKey === modelData ? 2 : 0; border.color: "#ffffff"
                            Text { x: 6; y: 4; text: modelData; font.family: Theme.fontMono; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: "#ffffff" }
                            Text { x: 6; y: 24; width: parent.width - 10; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight; text: a ? a[0] : ""; font.family: Theme.fontSans; font.pixelSize: 9; lineHeight: 0.9; color: "#ffffff" }
                            MouseArea { anchors.fill: parent; onClicked: dlg.selKey = modelData }
                        }
                    }
                }
            }
            Rectangle {
                x: 140; width: 500; height: 40; radius: Theme.radiusL
                readonly property var a: (dlg.map[dlg.mods] || {})["Space"]
                color: a ? dlg.scopeColour[a[1]] : Theme.control
                Text { anchors.centerIn: parent; text: "Space" + (parent.a ? " · " + parent.a[0] : ""); font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: "#ffffff" }
                MouseArea { anchors.fill: parent; onClicked: dlg.selKey = "Space" }
            }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true; Layout.fillHeight: true
                EdSearchField { Layout.fillWidth: true; placeholderText: "Search commands"; onTextChanged: dlg.search = text }
                ListView {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    Layout.fillWidth: true; Layout.fillHeight: true
                    clip: true
                    model: dlg.commands
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        width: ListView.view.width; height: 26; color: index % 2 ? "#06ffffff" : "transparent"
                        Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                        Text { x: parent.width * 0.55; anchors.verticalCenter: parent.verticalCenter; text: modelData[1]; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.accentText }
                        Text { x: parent.width * 0.78; anchors.verticalCenter: parent.verticalCenter; text: modelData[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                    }
                }
            }
            Rectangle {
                Layout.preferredWidth: 300; Layout.fillHeight: true
                radius: Theme.radiusPanel; color: Theme.layer2
                Column {
                    anchors { fill: parent; margins: 14 }
                    spacing: 8
                    EdLabel { text: "Key" }
                    Text { text: (dlg.mods ? dlg.mods + "+" : "") + dlg.selKey; font.family: Theme.fontMono; font.pixelSize: 26; font.weight: Font.Medium; color: Theme.textTitle }
                    EdLabel { text: "Assigned to" }
                    Text { text: dlg.cur ? dlg.cur[0] : "Free"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; color: dlg.cur ? Theme.textTitle : Theme.textSubdued }
                    Row { spacing: 6
                        EdButton { text: "Clear"; onClicked: Cmd.run("shortcuts.clear", { key: dlg.selKey, modifiers: dlg.mods }) }
                        EdButton { text: "Undo"; variant: "quiet"; onClicked: Cmd.run("shortcuts.undo") } }
                    Text { width: parent.width; wrapMode: Text.WordWrap; text: "Drag a command from the list onto a key to assign it. A panel shortcut only works while that panel is active."; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
                }
            }
        }
    }
}

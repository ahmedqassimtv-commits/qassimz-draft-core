import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Import (Part 4): places, kind filter, file grid with selection, preview, options, target bin.
// The engine fills `places` and `files` (browse results); accept runs media.import { files, bin, options }.
EdDialog {
    id: dlg
    title: "Import"
    width: 1180; height: 720
    acceptText: "Import " + selectedCount + " items"
    acceptEnabled: selectedCount > 0
    property string path: "A7S_CARD (E:) › PRIVATE › Day 2 · Aswan"
    property var places: [
        { name: "Favourites", items: [["folder", "Nile footage", ""], ["folder", "Music library", ""], ["clock", "Recent", ""]] },
        { name: "Devices", items: [["monitor", "Local disk (C:)", "212 GB free"], ["monitor", "Media (D:)", "1.4 TB free"], ["film", "A7S_CARD (E:)", "64 GB"], ["mic", "Recorder (F:)", "32 GB"]] },
        { name: "Cloud", items: [["cloud", "EffectDraft Cloud", ""], ["cloud", "Team share", ""]] } ]
    property string place: "A7S_CARD (E:)"
    property var kinds: ({ "Video": true, "Audio": true, "Stills": true, "Sequences": false })
    property var files: [
        { name: "Aswan_Drone_01.mp4", meta: "3840×2160 · 25 · 2.1 GB", dur: "00:42", scene: "drone", sel: true },
        { name: "Aswan_Drone_02.mp4", meta: "3840×2160 · 25 · 3.4 GB", dur: "01:08", scene: "drone", sel: true },
        { name: "Felucca_Wide.mov", meta: "3840×2160 · 25 · 4.8 GB", dur: "01:15", scene: "felucca", inProject: true },
        { name: "Felucca_Close.mov", meta: "3840×2160 · 25 · 1.9 GB", dur: "00:31", scene: "felucca", sel: true },
        { name: "Market_Interview_A.mov", meta: "1920×1080 · 25 · 6.2 GB", dur: "06:02", scene: "market", inProject: true },
        { name: "Market_Interview_B.mov", meta: "1920×1080 · 25 · 5.1 GB", dur: "04:57", scene: "market" },
        { name: "Nubian_Village.mp4", meta: "3840×2160 · 25 · 2.9 GB", dur: "02:31", scene: "village", inProject: true },
        { name: "Village_Doors.mp4", meta: "3840×2160 · 25 · 0.8 GB", dur: "00:19", scene: "village", sel: true },
        { name: "Desert_Road.mp4", meta: "3840×2160 · 25 · 1.2 GB", dur: "00:28", scene: "desert" },
        { name: "City_Dusk.mov", meta: "3840×2160 · 25 · 2.2 GB", dur: "00:51", scene: "night" },
        { name: "River_Ambience.wav", meta: "48 kHz · Stereo · 34 MB", dur: "03:00", scene: "river" },
        { name: "Felucca_Sail.mov", meta: "3840×2160 · 25 · 1.6 GB", dur: "00:24", scene: "felucca" } ]
    property int previewIndex: 0
    readonly property int selectedCount: files.filter((f) => f.sel).length
    property bool optCopy: false
    property bool optProxies: true
    property bool optBin: true
    property bool optDuplicates: true
    function toggle(i) { const c = files.slice(); c[i] = Object.assign({}, c[i], { sel: !c[i].sel }); files = c; previewIndex = i }
    onAccepted: Cmd.run("media.import", { files: files.filter((f) => f.sel).map((f) => f.name), bin: "Day 2 · Aswan",
                                          copyToProject: optCopy, createProxies: optProxies, keepFolders: optBin, skipDuplicates: optDuplicates })

    RowLayout {
        anchors { fill: parent; margins: 12 }
        spacing: 12
        Rectangle {   // places
            Layout.preferredWidth: 220; Layout.fillHeight: true
            radius: Theme.radiusPanel; color: Theme.layer2
            Column {
                anchors { fill: parent; margins: 8 }
                spacing: 2
                Repeater {
                    model: dlg.places
                    delegate: Column {
                        required property var modelData
                        width: parent.width
                        EdLabel { text: modelData.name; height: 26; verticalAlignment: Text.AlignVCenter; leftPadding: 8 }
                        Repeater {
                            model: modelData.items
                            delegate: Rectangle {
                                required property var modelData
                                readonly property bool on: dlg.place === modelData[1]
                                width: parent.width; height: 32; radius: Theme.radiusM
                                color: on ? Theme.accent : pl.containsMouse ? Theme.hover : "transparent"
                                Row { anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter } spacing: 8
                                    Icon { name: modelData[0]; size: 15; color: on ? "#ffffff" : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                                    Text { text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: on ? "#ffffff" : Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                                Text { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } text: modelData[2]; font.family: Theme.fontMono; font.pixelSize: 9; color: on ? "#ffffff" : Theme.textDisabled }
                                MouseArea { id: pl; anchors.fill: parent; hoverEnabled: true; onClicked: { dlg.place = modelData[1]; Cmd.run("media.browse", { place: modelData[1] }) } }
                            }
                        }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Text { text: dlg.path; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody; Layout.fillWidth: true; elide: Text.ElideMiddle }
                Repeater {
                    model: [["film", "Video"], ["wave", "Audio"], ["image", "Stills"], ["sequence", "Sequences"]]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool on: dlg.kinds[modelData[1]]
                        width: kr.implicitWidth + 16; height: 26; radius: Theme.radiusM
                        color: on ? Theme.controlHigh : "transparent"
                        Row { id: kr; anchors.centerIn: parent; spacing: 6
                            Icon { name: modelData[0]; size: 13; color: on ? Theme.textTitle : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                            Text { text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: on ? Theme.textTitle : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter } }
                        MouseArea { anchors.fill: parent; onClicked: { const k = Object.assign({}, dlg.kinds); k[modelData[1]] = !k[modelData[1]]; dlg.kinds = k } }
                    }
                }
                EdCombo { options: ["Sort: Date shot", "Sort: Name", "Sort: Size", "Sort: Duration"]; implicitWidth: 150 }
            }
            GridView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                id: grid
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                cellWidth: Math.floor(width / Math.max(3, Math.floor(width / 190)))
                cellHeight: cellWidth * 9 / 16 + 46
                model: dlg.files
                ScrollBar.vertical: ScrollBar {}
                delegate: Item {
                    required property int index
                    required property var modelData
                    width: grid.cellWidth; height: grid.cellHeight
                    SceneFrame {
                        id: th
                        x: 4; y: 4; width: parent.width - 8; height: width * 9 / 16
                        radius: Theme.radiusL
                        scene: modelData.scene
                        border.width: modelData.sel ? 2 : 0; border.color: Theme.accent
                        Rectangle { anchors { left: parent.left; top: parent.top; margins: 6 } width: 18; height: 18; radius: 4
                            color: modelData.sel ? Theme.accent : "#66000000"; border.width: modelData.sel ? 0 : 1.5; border.color: "#ffffff"
                            Icon { anchors.centerIn: parent; visible: !!modelData.sel; name: "check"; size: 12; color: "#ffffff" } }
                        Rectangle { visible: !!modelData.inProject; anchors { right: parent.right; top: parent.top; margins: 6 } width: ip.implicitWidth + 10; height: 18; radius: 4; color: "#b3000000"
                            Text { id: ip; anchors.centerIn: parent; text: "In project"; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: "#ffffff" } }
                        Rectangle { anchors { right: parent.right; bottom: parent.bottom; margins: 6 } width: du.implicitWidth + 10; height: 18; radius: 4; color: "#b3000000"
                            Text { id: du; anchors.centerIn: parent; text: modelData.dur; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: "#ffffff" } }
                    }
                    Column {
                        anchors { left: th.left; top: th.bottom; topMargin: 5 }
                        Text { width: th.width; elide: Text.ElideRight; text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle }
                        Text { text: modelData.meta; font.family: Theme.fontMono; font.pixelSize: 9; color: Theme.textSubdued }
                    }
                    MouseArea { anchors.fill: parent; onClicked: dlg.toggle(index) }
                }
            }
            Text { text: dlg.files.length + " items · " + dlg.selectedCount + " selected"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
        }
        Rectangle {   // preview and options
            Layout.preferredWidth: 280; Layout.fillHeight: true
            radius: Theme.radiusPanel; color: Theme.layer2
            Column {
                anchors { fill: parent; margins: 12 }
                spacing: 8
                SceneFrame { width: parent.width; height: width * 9 / 16; radius: Theme.radiusM; scene: dlg.files[dlg.previewIndex].scene }
                Text { text: dlg.files[dlg.previewIndex].name; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                KeyValue { width: parent.width; k: "Duration"; v: dlg.files[dlg.previewIndex].dur }
                KeyValue { width: parent.width; k: "Format"; v: dlg.files[dlg.previewIndex].meta }
                Item { width: 1; height: 6 }
                EdLabel { text: "Options" }
                EdCheck { text: "Copy media to project folder"; checked: dlg.optCopy; onToggled: dlg.optCopy = checked }
                EdCheck { text: "Create proxies"; checked: dlg.optProxies; onToggled: dlg.optProxies = checked }
                EdCheck { text: "Keep folder structure as bins"; checked: dlg.optBin; onToggled: dlg.optBin = checked }
                EdCheck { text: "Skip duplicates"; checked: dlg.optDuplicates; onToggled: dlg.optDuplicates = checked }
                Item { width: 1; height: 6 }
                EdLabel { text: "Add to bin" }
                EdCombo { width: parent.width; options: ["Day 2 · Aswan", "Day 1 · Cairo", "Interviews", "Drone", "New bin…"] }
            }
        }
    }
}

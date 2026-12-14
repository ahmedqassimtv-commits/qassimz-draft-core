import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Media panel (Parts 5 and 6): bins, quick filter, list / icon / freeform views, labels, panel menu.
// bins:  [{ name, depth, n, open, search, id }]   (id: the engine's bin id, "" for the project root)
// clips: [{ id, thumb (image url), name, kind (video|audio|image|timeline), scene, duration, meta, label (colour name), fps, start, end, video, audio, used }]
EdPanel {
    id: root
    property var clips: []
    property var bins: [
        { name: "Nile Documentary", depth: 0, open: true }, { name: "Day 1 · Cairo", depth: 1, n: 24 }, { name: "Day 2 · Aswan", depth: 1, n: 10, open: true },
        { name: "Interviews", depth: 2, n: 6 }, { name: "Drone", depth: 2, n: 3 }, { name: "Music & sound", depth: 1, n: 14 },
        { name: "Graphics", depth: 1, n: 9 }, { name: "Timelines", depth: 1, n: 4 }, { name: "Search: unused clips", depth: 1, n: 17, search: true } ]
    property string currentBin: "Day 2 · Aswan"
    property int currentIndex: 0
    property string view: "icons"        // list | icons | freeform
    property bool showBins: width > 420
    property int tab: 0
    property string filter: ""
    readonly property var shown: clips.filter((c) => filter === "" || c.name.toLowerCase().indexOf(filter.toLowerCase()) >= 0)
    signal clipOpened(var clip)

    function labelColour(n) { return (Theme.labels[n] || Theme.labels.blue)[0] }

    header: [
        EdTabs { x: 12; model: ["Media", "Effects", "Captions"]; currentIndex: root.tab; onActivated: (i) => root.tab = i },
        EdIconButton { anchors.right: parent.right; anchors.rightMargin: 6; anchors.verticalCenter: parent.verticalCenter; size: 24; iconName: "more"; tip: "Panel menu"
            onClicked: panelMenu.popup(this, 0, height) }
    ]
    EdMenu {
        id: panelMenu
        items: [ { label: "Close panel", icon: "close", cmd: "ui.togglePanel", args: { name: "media" } }, { label: "Undock panel", icon: "panel", cmd: "workspace.undockPanel", args: { name: "media" } },
                 { label: "Maximize panel", key: "`", cmd: "workspace.maximizePanel", args: { name: "media" } }, { sep: true }, { head: "View" },
                 { label: "List", icon: "list", key: "Ctrl+Page Up", cmd: "ui.mediaView", args: { view: "list" } },
                 { label: "Icons", icon: "grid", key: "Ctrl+Page Down", cmd: "ui.mediaView", args: { view: "icons" } },
                 { label: "Freeform", icon: "freeform", cmd: "ui.mediaView", args: { view: "freeform" } }, { sep: true },
                 { label: "Thumbnails", check: true, checked: true, cmd: "media.toggleThumbnails" }, { label: "Preview area", check: true, cmd: "media.togglePreviewArea" },
                 { label: "Metadata display…", cmd: "media.metadataDisplay" }, { sep: true },
                 { label: "New bin", icon: "folderPlus", key: "Ctrl+B", cmd: "media.newBin" }, { label: "New search bin…", icon: "search", cmd: "ui.dialog", args: { name: "find" } } ]
        onChosen: (d) => { if (d.cmd === "ui.mediaView") root.view = d.args.view }
    }
    EdMenu {
        id: clipMenu
        items: [ { label: "Open in Source viewer", cmd: "viewer.openSource" }, { label: "Insert", key: ",", cmd: "timeline.insert" }, { label: "Overwrite", key: ".", cmd: "timeline.overwrite" },
                 { sep: true }, { label: "Rename", cmd: "media.rename" }, { label: "Make subclip…", key: "Ctrl+U", cmd: "ui.dialog", args: { name: "subclip" } },
                 { label: "New timeline from clip", cmd: "timeline.newFromClip" }, { sep: true }, { head: "Label" } ]
            .concat(Object.keys(Theme.labels).map((k) => ({ label: k.charAt(0).toUpperCase() + k.slice(1), cmd: "media.setLabel", args: { label: k } })))
            .concat([ { sep: true }, { label: "Reveal in file browser", cmd: "media.revealFile" }, { label: "Properties…", cmd: "media.properties" }, { label: "Clear", key: "Backspace", icon: "trash", cmd: "media.clear" } ])
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {   // bins
            visible: root.showBins && root.tab === 0
            Layout.preferredWidth: 150
            Layout.fillHeight: true
            color: "transparent"
            Rectangle { anchors { right: parent.right; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.dividerSoft }
            Column {
                anchors { fill: parent; margins: 6 }
                spacing: 1
                Repeater {
                    model: root.bins
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool on: root.currentBin === modelData.name
                        width: parent.width; height: 28; radius: Theme.radiusM
                        color: on ? Theme.controlHigh : ba.containsMouse ? Theme.hover : "transparent"
                        Row {
                            x: 4 + modelData.depth * 12
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4
                            Icon { name: modelData.search ? "search" : "folder"; size: 13; color: on || modelData.search ? Theme.accentText : Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                            Text { width: 140 - 30 - modelData.depth * 12 - 20; elide: Text.ElideRight; text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: on ? Theme.textTitle : Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
                        }
                        Text { anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } text: modelData.n || ""; font.family: Theme.fontMono; font.pixelSize: 9; color: Theme.textDisabled }
                        MouseArea { id: ba; anchors.fill: parent; hoverEnabled: true; onClicked: { root.currentBin = modelData.name; Cmd.run("media.openBin", { bin: modelData.name, id: modelData.id || "" }) } }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 8
            spacing: 6
            visible: root.tab === 0
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                EdSearchField { Layout.fillWidth: true; placeholderText: "Search media"; onTextChanged: root.filter = text }
                EdIconButton { iconName: "list"; size: 28; checkable: true; checked: root.view === "list"; tip: "List view (Ctrl+Page Up)"; onClicked: root.view = "list" }
                EdIconButton { iconName: "grid"; size: 28; checkable: true; checked: root.view === "icons"; tip: "Icon view (Ctrl+Page Down)"; onClicked: root.view = "icons" }
                EdIconButton { iconName: "freeform"; size: 28; checkable: true; checked: root.view === "freeform"; tip: "Freeform view"; onClicked: root.view = "freeform" }
            }
            Text {
                text: root.filter === "" ? root.currentBin + " · " + root.clips.length + " items" : "Searching · " + root.shown.length + " of " + root.clips.length + " shown"
                font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: root.filter === "" ? Theme.textSubdued : Theme.accentText
            }
            // an empty project, as in Premiere: "Add your media" with an Import media button
            Rectangle {
                visible: root.clips.length === 0
                Layout.fillWidth: true; Layout.fillHeight: true
                color: "transparent"; border.width: 1; border.color: Theme.divider; radius: Theme.radiusM
                Column {
                    anchors.centerIn: parent
                    spacing: 6
                    Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "import"; size: 30; color: Theme.textSubdued }
                    Item { width: 1; height: 4 }
                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: "Add your media"
                           font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold; color: Theme.textTitle }
                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: "Drag media here or import media to begin"
                           font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                    Item { width: 1; height: 6 }
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: impText.implicitWidth + 30; height: 24; radius: 12
                        color: impArea.pressed ? Theme.accentHover : impArea.containsMouse ? Qt.lighter(Theme.accent, 1.1) : Theme.accent
                        Text { id: impText; anchors.centerIn: parent; text: "Import media"; color: Theme.textOnAccent
                               font.family: Theme.fontSans; font.pixelSize: Theme.textM; font.weight: Font.DemiBold }
                        MouseArea { id: impArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                    onClicked: Cmd.run("ui.dialog", { name: "import" }) }
                    }
                }
                // double-click anywhere in the empty panel imports, like Premiere
                MouseArea { anchors.fill: parent; z: -1; onDoubleClicked: Cmd.run("ui.dialog", { name: "import" }) }
                DropArea {
                    anchors.fill: parent
                    onDropped: (d) => { if (d.hasUrls) Cmd.run("media.import", { files: d.urls.map((u) => u.toString()) }) }
                }
            }
            // icon view
            GridView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                id: grid
                visible: root.view === "icons" && root.clips.length > 0
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                cellWidth: Math.floor(width / Math.max(2, Math.floor(width / 140)))
                cellHeight: cellWidth * 9 / 16 + 44
                model: root.shown
                ScrollBar.vertical: ScrollBar {}
                // a double-click on empty space (not on a clip) imports, like Premiere
                MouseArea { anchors.fill: parent; z: -1; onDoubleClicked: Cmd.run("ui.dialog", { name: "import" }) }
                delegate: Item {
                    required property int index
                    required property var modelData
                    width: grid.cellWidth; height: grid.cellHeight
                    SceneFrame {
                        id: th
                        x: 3; y: 3; width: parent.width - 6; height: width * 9 / 16
                        radius: Theme.radiusM
                        scene: modelData.scene || "felucca"
                        source: modelData.thumb || ""
                        border.width: index === root.currentIndex ? 2 : 0; border.color: Theme.accent
                        Rectangle { anchors { left: parent.left; top: parent.top; margins: 5 } width: 9; height: 9; radius: 2; color: root.labelColour(modelData.label) }
                        Icon { visible: modelData.kind !== "video"; anchors { left: parent.left; bottom: parent.bottom; margins: 5 } size: 13; color: "#ffffff"; name: modelData.kind === "audio" ? "wave" : modelData.kind === "image" ? "image" : "timeline" }
                        Rectangle { anchors { right: parent.right; bottom: parent.bottom; margins: 5 } width: dd.implicitWidth + 8; height: 16; radius: 3; color: "#b3000000"
                            Text { id: dd; anchors.centerIn: parent; text: modelData.duration; font.family: Theme.fontMono; font.pixelSize: 9; color: "#ffffff" } }
                    }
                    Column {
                        anchors { left: th.left; top: th.bottom; topMargin: 4 }
                        Text { width: th.width; elide: Text.ElideRight; text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle }
                        Text { text: modelData.meta; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                    }
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (m) => { root.currentIndex = index; if (m.button === Qt.RightButton) clipMenu.popup() }
                        onDoubleClicked: { root.clipOpened(modelData); Cmd.run("viewer.openSource", { clip: modelData.name }) }
                    }
                }
            }
            // list view
            ListView {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                id: list
                visible: root.view === "list" && root.clips.length > 0
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                model: root.shown
                headerPositioning: ListView.OverlayHeader
                ScrollBar.vertical: ScrollBar {}
                readonly property var cols: [["Name", 0.30], ["Frame rate", 0.10], ["Media start", 0.14], ["Duration", 0.14], ["Video info", 0.17], ["Used", 0.07]]
                header: Rectangle {
                    z: 2; width: list.width; height: 26; color: Theme.layer1
                    Row { anchors.fill: parent
                        Repeater { model: list.cols; delegate: Text { required property var modelData; width: list.width * modelData[1]; leftPadding: 6; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued; verticalAlignment: Text.AlignVCenter; height: 26 } } }
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.dividerSoft }
                }
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: list.width; height: 28
                    color: index === root.currentIndex ? Theme.accentSubtle : index % 2 ? "#06ffffff" : "transparent"
                    Row {
                        anchors.fill: parent
                        Item { width: list.width * 0.30; height: 28
                            Rectangle { x: 6; anchors.verticalCenter: parent.verticalCenter; width: 8; height: 8; radius: 2; color: root.labelColour(modelData.label) }
                            Text { x: 20; width: parent.width - 24; anchors.verticalCenter: parent.verticalCenter; elide: Text.ElideRight; text: modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textTitle } }
                        Repeater {
                            model: [modelData.fps || "—", modelData.start || "—", modelData.duration, modelData.video || "—", String(modelData.used !== undefined ? modelData.used : "—")]
                            delegate: Text { required property int index; required property var modelData
                                width: list.width * list.cols[index + 1][1]; height: 28; leftPadding: 6; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                                text: modelData; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textBody }
                        }
                    }
                    MouseArea { anchors.fill: parent; acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: (m) => { root.currentIndex = index; if (m.button === Qt.RightButton) clipMenu.popup() }
                        onDoubleClicked: Cmd.run("viewer.openSource", { clip: modelData.name }) }
                }
            }
            // freeform view: drag clips anywhere to plan a story
            Flickable {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                id: free
                visible: root.view === "freeform" && root.clips.length > 0
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true
                contentWidth: 900; contentHeight: 700
                Repeater {
                    model: root.shown
                    delegate: SceneFrame {
                        required property int index
                        required property var modelData
                        x: 10 + (index % 3) * 150 + (index % 2) * 20; y: 10 + Math.floor(index / 3) * 110 + (index % 3) * 8
                        width: 130; height: 73; radius: Theme.radiusM
                        scene: modelData.scene || "felucca"
                        source: modelData.thumb || ""
                        label: modelData.name
                        border.width: 1; border.color: Theme.divider
                        MouseArea { anchors.fill: parent; drag.target: parent; onDoubleClicked: Cmd.run("viewer.openSource", { clip: modelData.name }) }
                    }
                }
            }
            RowLayout {   // footer actions
                Layout.fillWidth: true
                spacing: 2
                EdIconButton { size: 26; iconName: "timeline"; tip: "Automate to timeline"; onClicked: Cmd.run("timeline.automateFromBin", { bin: root.currentBin }) }
                EdIconButton { size: 26; iconName: "search"; tip: "Find (Ctrl+F)"; onClicked: Cmd.run("ui.dialog", { name: "find" }) }
                Item { Layout.fillWidth: true }
                EdIconButton { size: 26; iconName: "folderPlus"; tip: "New bin (Ctrl+B)"; onClicked: Cmd.run("media.newBin") }
                EdIconButton { size: 26; iconName: "plus"; tip: "New item"; onClicked: Cmd.run("media.newItem") }
                EdIconButton { size: 26; iconName: "label"; tip: "Label"; onClicked: clipMenu.popup() }
                EdIconButton { size: 26; iconName: "trash"; tip: "Clear (Backspace)"; onClicked: Cmd.run("media.clear") }
            }
        }
        // Effects and Captions tabs: compact lists that hand off to their workspaces
        ListView {
            interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
            WheelScroll {}
            visible: root.tab !== 0
            Layout.fillWidth: true; Layout.fillHeight: true
            Layout.margins: 8
            clip: true
            model: root.tab === 1 ? ["Cross dissolve", "Dip to black", "Gaussian blur", "Sharpen", "Lens distortion", "Color key", "Film grain", "Reduce noise", "Compressor"]
                                  : ["My grandfather taught me this.", "We built it by hand, every plank of acacia,", "the way boats were built on this river", "And the wind decides everything here."]
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width; height: 30; radius: Theme.radiusM
                color: la.containsMouse ? Theme.hover : "transparent"
                Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                MouseArea { id: la; anchors.fill: parent; hoverEnabled: true; onClicked: Cmd.run("ui.workspace", { name: root.tab === 1 ? "Effects" : "Text" }) }
            }
        }
    }
}

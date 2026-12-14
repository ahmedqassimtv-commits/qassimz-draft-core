import QtQuick
import QtQuick.Layouts

// Top bar: FilmDraft Pro symbol and name, the menu bar, workspace switcher, project status, Export.
Rectangle {
    id: root
    property var workspaces: ["Edit", "Color", "Audio", "Text", "Titles", "Effects", "Export"]
    property int currentWorkspace: 0
    property string projectName: "Nile Documentary"
    property string timelineName: "Rough cut 3"
    property string saveState: "Saved"
    signal workspaceActivated(int index)
    signal homeRequested()

    // Menu bar. Items run commands through Cmd; ids starting with "ui." are handled by the interface itself.
    readonly property var menus: [
        { title: "File", items: [
            { label: "New project…", key: "Ctrl+N", icon: "plus", cmd: "ui.dialog", args: { name: "newProject" } },
            { label: "New timeline…", key: "Ctrl+Alt+N", icon: "timeline", cmd: "ui.dialog", args: { name: "newTimeline" } },
            { label: "Open project…", key: "Ctrl+O", icon: "folder", cmd: "project.open" },
            { label: "Home", icon: "home", cmd: "ui.home" },
            { sep: true },
            { label: "Import…", key: "Ctrl+I", icon: "import", cmd: "ui.dialog", args: { name: "import" } },
            { sep: true },
            { label: "Save", key: "Ctrl+S", cmd: "project.save" },
            { label: "Save as…", key: "Ctrl+Shift+S", cmd: "project.saveAs" },
            { label: "Save a copy…", cmd: "project.saveCopy" },
            { sep: true },
            { label: "Export media…", key: "Ctrl+M", icon: "export", cmd: "ui.workspace", args: { name: "Export" } },
            { label: "Export frame", key: "Shift+E", icon: "camera", cmd: "export.frame" },
            { sep: true },
            { label: "Project settings…", cmd: "ui.dialog", args: { name: "projectSettings" } },
            { label: "Close project", key: "Ctrl+Shift+W", cmd: "project.close" },
            { label: "Quit", key: "Ctrl+Q", cmd: "app.quit" } ] },
        { title: "Edit", items: [
            { label: "Undo", key: "Ctrl+Z", icon: "undo", cmd: "edit.undo" },
            { label: "Redo", key: "Ctrl+Shift+Z", icon: "redo", cmd: "edit.redo" },
            { sep: true },
            { label: "Cut", key: "Ctrl+X", cmd: "edit.cut" },
            { label: "Copy", key: "Ctrl+C", icon: "copy", cmd: "edit.copy" },
            { label: "Paste", key: "Ctrl+V", cmd: "edit.paste" },
            { label: "Paste insert", key: "Ctrl+Shift+V", cmd: "edit.pasteInsert" },
            { label: "Paste attributes…", key: "Ctrl+Alt+V", cmd: "edit.pasteAttributes" },
            { label: "Clear", key: "Backspace", cmd: "edit.clear" },
            { label: "Ripple delete", key: "Shift+Delete", cmd: "timeline.rippleDelete" },
            { sep: true },
            { label: "Select all", key: "Ctrl+A", cmd: "edit.selectAll" },
            { label: "Deselect all", key: "Ctrl+Shift+A", cmd: "edit.deselectAll" },
            { label: "Find…", key: "Ctrl+F", icon: "search", cmd: "ui.dialog", args: { name: "find" } },
            { sep: true },
            { label: "Remove unused…", cmd: "ui.dialog", args: { name: "removeUnused" } },
            { label: "Keyboard shortcuts…", key: "Ctrl+Alt+K", icon: "keyboard", cmd: "ui.dialog", args: { name: "shortcuts" } },
            { label: "Preferences…", key: "Ctrl+,", icon: "gear", cmd: "ui.dialog", args: { name: "preferences" } } ] },
        { title: "Clip", items: [
            { label: "Make subclip…", key: "Ctrl+U", cmd: "ui.dialog", args: { name: "subclip" } },
            { label: "Enable", key: "Shift+E", check: true, checked: true, cmd: "clip.toggleEnabled" },
            { label: "Link", key: "Ctrl+L", check: true, checked: true, cmd: "clip.toggleLink" },
            { label: "Group", key: "Ctrl+G", cmd: "clip.group" },
            { label: "Ungroup", key: "Ctrl+Shift+G", cmd: "clip.ungroup" },
            { sep: true },
            { label: "Speed / duration…", key: "Ctrl+R", icon: "rate", cmd: "clip.speed" },
            { label: "Scale to frame size", icon: "fit", cmd: "clip.scaleToFrame" },
            { label: "Set to frame size", icon: "fit", cmd: "clip.setToFrame" },
            { label: "Fill frame", icon: "fill", cmd: "clip.fillFrame" },
            { label: "Reset transform", icon: "transform", cmd: "clip.resetTransform" },
            { sep: true },
            { label: "Replace with clip from Source", cmd: "clip.replaceFromSource" },
            { label: "Reveal in Media", cmd: "clip.revealInMedia" } ] },
        { title: "Timeline", items: [
            { label: "Render in to out", key: "Enter", icon: "render", cmd: "render.inToOut" },
            { label: "Render effects in to out", icon: "render", cmd: "render.effectsInToOut" },
            { label: "Render selection", icon: "render", cmd: "render.selection" },
            { label: "Render audio", icon: "wave", cmd: "render.audio" },
            { label: "Delete render files", icon: "trash", cmd: "render.deleteAll" },
            { label: "Delete render files in to out…", icon: "trash", cmd: "ui.dialog", args: { name: "deleteRender" } },
            { sep: true },
            { label: "Add edit", key: "Ctrl+K", icon: "blade", cmd: "timeline.addEdit" },
            { label: "Apply video transition", key: "Ctrl+D", cmd: "timeline.applyVideoTransition" },
            { label: "Apply audio transition", key: "Ctrl+Shift+D", cmd: "timeline.applyAudioTransition" },
            { label: "Lift", key: ";", icon: "lift", cmd: "timeline.lift" },
            { label: "Extract", key: "'", icon: "extract", cmd: "timeline.extract" },
            { label: "Close gap", icon: "closeGap", cmd: "timeline.closeGap" },
            { sep: true },
            { label: "Trim mode", key: "Shift+T", cmd: "ui.viewerMode", args: { mode: "trim" } },
            { label: "Snap", key: "S", check: true, checked: true, cmd: "timeline.toggleSnap" },
            { label: "Linked selection", check: true, checked: true, cmd: "timeline.toggleLinkedSelection" },
            { sep: true },
            { label: "Simplify timeline…", cmd: "ui.dialog", args: { name: "simplify" } },
            { label: "Timeline settings…", cmd: "ui.dialog", args: { name: "newTimeline" } } ] },
        { title: "Marker", items: [
            { label: "Add marker", key: "M", icon: "marker", cmd: "marker.add" },
            { label: "Go to next marker", key: "Shift+M", cmd: "marker.next" },
            { label: "Go to previous marker", key: "Ctrl+Shift+M", cmd: "marker.previous" },
            { label: "Edit marker…", cmd: "ui.dialog", args: { name: "marker" } },
            { sep: true },
            { label: "Clear selected marker", key: "Ctrl+Alt+M", cmd: "marker.clearSelected" },
            { label: "Clear all markers", key: "Ctrl+Alt+Shift+M", cmd: "marker.clearAll" },
            { sep: true },
            { label: "Ripple timeline markers with edits", check: true, checked: true, cmd: "marker.toggleRipple" },
            { label: "Markers panel", cmd: "ui.bottomPanel", args: { name: "Markers" } } ] },
        { title: "Effects", items: [
            { label: "Effects browser", key: "Shift+7", icon: "transform", cmd: "ui.workspace", args: { name: "Effects" } },
            { label: "Apply default transition", key: "Ctrl+D", cmd: "timeline.applyVideoTransition" },
            { label: "Copy effects", cmd: "effects.copy" },
            { label: "Paste effects", cmd: "effects.paste" },
            { sep: true },
            { label: "Looks…", cmd: "ui.workspace", args: { name: "Color", tab: "Looks" } },
            { label: "Match colour to reference…", cmd: "ui.workspace", args: { name: "Color", tab: "Match" } },
            { label: "Timecode burn-in", cmd: "effects.addTimecodeBurnIn" } ] },
        { title: "View", items: [
            { head: "Playback resolution" },
            { label: "Full", radio: true, cmd: "viewer.playbackResolution", args: { value: "Full" } },
            { label: "1/2", radio: true, checked: true, cmd: "viewer.playbackResolution", args: { value: "1/2" } },
            { label: "1/4", radio: true, cmd: "viewer.playbackResolution", args: { value: "1/4" } },
            { sep: true },
            { label: "Show safe margins", check: true, cmd: "viewer.toggleSafeMargins" },
            { label: "Show rulers", check: true, cmd: "viewer.toggleRulers" },
            { label: "Snap in viewer", check: true, checked: true, cmd: "viewer.toggleSnap" },
            { label: "Show dropped frame indicator", check: true, checked: true, cmd: "viewer.toggleDroppedFrames" },
            { label: "Compare view", icon: "compare", cmd: "ui.viewerMode", args: { mode: "compare" } },
            { sep: true },
            { label: "Show audio waveforms", check: true, checked: true, cmd: "timeline.toggleWaveforms" },
            { label: "Show video thumbnails", check: true, checked: true, cmd: "timeline.toggleThumbnails" },
            { label: "Show render bar", check: true, checked: true, cmd: "timeline.toggleRenderBar" } ] },
        { title: "Window", items: [
            { head: "Workspaces" },
            { label: "Edit", key: "Alt+Shift+1", cmd: "ui.workspace", args: { name: "Edit" } },
            { label: "Color", key: "Alt+Shift+3", cmd: "ui.workspace", args: { name: "Color" } },
            { label: "Audio", key: "Alt+Shift+4", cmd: "ui.workspace", args: { name: "Audio" } },
            { label: "Reset to saved layout", key: "Alt+Shift+0", icon: "undo", cmd: "workspace.reset" },
            { label: "Save as new workspace…", icon: "plus", cmd: "workspace.saveAs" },
            { label: "Lock workspace", icon: "lock", check: true, cmd: "workspace.toggleLock" },
            { sep: true },
            { label: "Media", key: "Shift+1", check: true, checked: true, cmd: "ui.togglePanel", args: { name: "media" } },
            { label: "Viewer", key: "Shift+2", check: true, checked: true, cmd: "ui.togglePanel", args: { name: "viewer" } },
            { label: "Timeline", key: "Shift+3", check: true, checked: true, cmd: "ui.togglePanel", args: { name: "timeline" } },
            { label: "Inspector", key: "Shift+5", check: true, checked: true, cmd: "ui.togglePanel", args: { name: "inspector" } },
            { label: "Tools", check: true, checked: true, cmd: "ui.togglePanel", args: { name: "tools" } },
            { label: "Audio mixer", key: "Shift+6", cmd: "ui.workspace", args: { name: "Audio" } },
            { label: "Markers", cmd: "ui.bottomPanel", args: { name: "Markers" } },
            { label: "Timeline index", cmd: "ui.bottomPanel", args: { name: "Index" } } ] },
        { title: "Help", items: [
            { label: "FilmDraft Pro help", key: "F1", cmd: "help.open" },
            { label: "Keyboard shortcuts", icon: "keyboard", cmd: "ui.dialog", args: { name: "shortcuts" } },
            { label: "What's new", cmd: "help.whatsNew" },
            { sep: true },
            { label: "About FilmDraft Pro", cmd: "ui.dialog", args: { name: "about" } } ] }
    ]

    implicitHeight: Theme.headerHeight
    radius: Theme.radiusPanel
    color: Theme.layer1

    RowLayout {
        anchors { fill: parent; leftMargin: 10; rightMargin: 8 }
        spacing: 10

        Item {   // product symbol and name (Home is in the File menu, not here)
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: brand.implicitWidth
            implicitHeight: 22
            Row {
                id: brand
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                ProductSymbol { size: 16; anchors.verticalCenter: parent.verticalCenter }
                Text {
                    text: "FilmDraft Pro"
                    font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold
                    color: Theme.textTitle
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        Row {
            spacing: 0
            Repeater {
                model: root.width >= 1240 ? root.menus : root.menus.slice(0, 5)
                delegate: Rectangle {
                    id: mb
                    required property var modelData
                    width: menuText.implicitWidth + 12
                    height: 22
                    radius: Theme.radiusM
                    color: menuPopup.visible ? Theme.controlHigh : mm.containsMouse ? Theme.hover : "transparent"
                    Text {
                        id: menuText
                        anchors.centerIn: parent
                        text: mb.modelData.title
                        font.family: Theme.fontSans; font.pixelSize: Theme.textL
                        color: Theme.textBody
                    }
                    MouseArea { id: mm; anchors.fill: parent; hoverEnabled: true; onClicked: menuPopup.popup(mb, 0, mb.height + 4) }
                    EdMenu { id: menuPopup; items: mb.modelData.items; width: 280 }
                }
            }
        }

        Item { Layout.fillWidth: true }

        EdSegmented {
            // Export opens from the blue button on the right, so it is not a tab here too
            model: root.workspaces.filter((w) => w !== "Export")
            enabled: root.projectName !== ""   // workspaces open only with a project
            currentIndex: root.currentWorkspace
            onActivated: (i) => { root.currentWorkspace = i; root.workspaceActivated(i) }
        }

        Item { Layout.fillWidth: true }

        Row {
            spacing: 6
            visible: root.width >= 1240 && root.projectName !== ""
            Layout.alignment: Qt.AlignVCenter
            Rectangle { width: 6; height: 6; radius: 3; color: Theme.positive; anchors.verticalCenter: parent.verticalCenter }
            Text {
                text: root.projectName + " · " + root.saveState
                font.family: Theme.fontSans; font.pixelSize: Theme.textM
                color: Theme.textSubdued
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        EdButton { text: "Export"; variant: "primary"; iconName: "export"; enabled: root.projectName !== ""; onClicked: Cmd.run("ui.workspace", { name: "Export" }) }
    }
}

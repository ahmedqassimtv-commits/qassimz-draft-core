import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import FilmDraft

// FilmDraft Pro main window.
// - Fonts (ZT Nature, Vazirmatn) are registered by main.cpp (or tools/preview.py) before this loads.
// - Every action in the interface calls Cmd.run(id, args). Ids that start with "ui." are handled here
//   (dialogs, workspaces, panels); everything else goes to the engine object exposed as "fdEngine",
//   which must have  Q_INVOKABLE void execute(const QString &id, const QVariantMap &args).
// - The engine pushes state back by setting properties on the objects below (see README, "State").
ApplicationWindow {
    id: window
    width: 1440
    height: 900
    minimumWidth: 1100
    minimumHeight: 720
    visible: true
    color: Theme.pasteboard
    title: (showHome ? "" : appHeader.projectName + " — ") + "FilmDraft Pro"

    property bool showHome: true
    // Like Premiere, the editing workspaces open only with a project. The engine sets this; the sample-data
    // preview tools leave it true.
    property bool hasProject: true
    onHasProjectChanged: if (!hasProject) showHome = true
    readonly property var workspaceNames: ["Edit", "Color", "Audio", "Text", "Titles", "Effects", "Export"]
    // for the engine: window.headerBar.projectName = "...", window.editWorkspace.timeline.playhead = ..., etc.
    property alias headerBar: appHeader
    property alias homeView: homeScreen
    property alias editWorkspace: editWs
    property alias colorWorkspace: colorWs
    property alias audioWorkspace: audioWs
    property alias textWorkspace: textWs
    property alias titlesWorkspace: titlesWs
    property alias effectsWorkspace: effectsWs
    property alias exportWorkspace: exportWs
    property alias newProjectDialog: newProjectDlg

    Component.onCompleted: {
        if (typeof fdEngine !== "undefined" && fdEngine)
            Cmd.target = fdEngine
    }

    function workspace(name, tab) {
        const i = workspaceNames.indexOf(name)
        if (i < 0 || !hasProject) return
        showHome = false
        appHeader.currentWorkspace = i
        if (tab !== undefined) {
            const ws = stack.children[i]
            if (ws && ws.tab !== undefined) ws.tab = tab
        }
    }

    function openDialog(a) {
        switch (a.name) {
        case "newProject": newProjectDlg.open(); break
        case "newTimeline": newTimelineDlg.open(); break
        // A connected engine opens the system file picker; the built-in dialog is the stand-in without one.
        case "import": if (Cmd.target && Cmd.target.nativeImport) Cmd.run("media.import", {}); else importDlg.open(); break
        case "find": findDlg.open(); break
        case "subclip": subclipDlg.open(); break
        case "simplify": simplifyDlg.open(); break
        case "renderProgress": renderDlg.open(); break
        case "preferences": if (a.section) prefsDlg.section = a.section; prefsDlg.open(); break
        case "projectSettings": prefsDlg.section = "Timeline"; prefsDlg.open(); break
        case "shortcuts": shortcutsDlg.open(); break
        case "about": aboutDlg.open(); break
        case "marker": workspace("Edit"); editWs.timeline.bottomTab = 1; break
        case "removeUnused":
            confirm("Remove unused media?", a.count !== undefined ? a.count + " items aren't used in any timeline. The files stay on disk." : "Items that aren't used in any timeline are removed from the project. The files stay on disk.",
                    "Remove", "project.removeUnused", {}, true); break
        case "deleteRender":
            confirm("Delete render files?", "Render files from in to out are deleted. Those sections play from the original media until you render again.",
                    "Delete", "render.deleteFiles", { range: "inOut" }, true); break
        default: console.warn("FilmDraft: no dialog named", a.name)
        }
    }

    function confirm(title, message, acceptText, command, args, destructive) {
        confirmDlg.title = title
        confirmDlg.message = message
        confirmDlg.acceptText = acceptText
        confirmDlg.command = command
        confirmDlg.args = args
        confirmDlg.destructive = destructive
        confirmDlg.open()
    }

    function togglePanel(name) {
        switch (name) {
        case "tools": editWs.showTools = !editWs.showTools; break
        case "media": editWs.showMedia = !editWs.showMedia; break
        case "inspector": editWs.showInspector = !editWs.showInspector; break
        case "viewer": editWs.showViewer = !editWs.showViewer; break
        case "timeline": editWs.showTimeline = !editWs.showTimeline; break
        }
    }

    Connections {
        target: Cmd
        function onIssued(id, a) {
            if (id.indexOf("ui.") !== 0) return
            switch (id) {
            case "ui.dialog": window.openDialog(a); break
            case "ui.workspace": window.workspace(a.name, a.tab); break
            case "ui.home": window.showHome = true; break
            case "ui.viewerMode": window.workspace("Edit"); editWs.viewer.mode = a.mode; break
            case "ui.togglePanel": window.togglePanel(a.name); break
            case "ui.bottomPanel": window.workspace("Edit"); editWs.timeline.bottomTab = Math.max(0, ["Timeline", "Markers", "Index"].indexOf(a.name)); break
            case "ui.mediaView": editWs.media.view = a.view; break
            }
        }
    }

    // ---------- screens ----------
    HomeScreen {
        id: homeScreen
        anchors.fill: parent
        visible: window.showHome
        onOpenProject: (name) => { Cmd.run("project.open", { name: name }); window.workspace("Edit") }
    }

    ColumnLayout {
        anchors.fill: parent
        visible: !window.showHome
        spacing: 0
        AppHeader {
            id: appHeader
            Layout.fillWidth: true
            onWorkspaceActivated: (i) => { appHeader.currentWorkspace = i; Cmd.run("workspace.changed", { name: window.workspaceNames[i] }) }
            onHomeRequested: window.showHome = true
        }
        StackLayout {
            id: stack
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 4
            currentIndex: appHeader.currentWorkspace
            EditWorkspace { id: editWs }
            ColorWorkspace { id: colorWs }
            AudioWorkspace { id: audioWs }
            TextWorkspace { id: textWs }
            TitlesWorkspace { id: titlesWs }
            EffectsWorkspace { id: effectsWs }
            ExportWorkspace { id: exportWs }
        }
    }

    // ---------- dialogs ----------
    NewProjectDialog { id: newProjectDlg; onAccepted: window.workspace("Edit") }
    NewTimelineDialog { id: newTimelineDlg }
    ImportDialog { id: importDlg }
    FindDialog { id: findDlg }
    SubclipDialog { id: subclipDlg }
    SimplifyDialog { id: simplifyDlg }
    RenderProgressDialog { id: renderDlg }
    PreferencesDialog { id: prefsDlg }
    ShortcutsDialog { id: shortcutsDlg }
    AboutDialog { id: aboutDlg }
    ConfirmDialog { id: confirmDlg }

    // ---------- keyboard (default set; the Keyboard shortcuts dialog shows the same map) ----------
    // Single keys are only active in the workspaces, not on Home or while a text field has focus.
    readonly property bool keysLive: !window.showHome && !(activeFocusItem && activeFocusItem.hasOwnProperty("cursorPosition"))
    readonly property var keyMap: [
        ["Space", "transport.togglePlay"], ["J", "transport.shuttle", { dir: -1 }], ["K", "transport.stop"], ["L", "transport.shuttle", { dir: 1 }],
        ["I", "mark.in"], ["O", "mark.out"], ["X", "mark.clip"], ["Shift+I", "transport.goIn"], ["Shift+O", "transport.goOut"],
        ["Alt+I", "mark.clearIn"], ["Alt+O", "mark.clearOut"], ["Alt+X", "mark.clearInOut"], ["M", "marker.add"], ["Shift+M", "marker.next"],
        ["V", "tool.set", { tool: "select" }], ["A", "tool.set", { tool: "trackForward" }], ["Shift+A", "tool.set", { tool: "trackBack" }],
        ["B", "tool.set", { tool: "ripple" }], ["N", "tool.set", { tool: "roll" }], ["R", "tool.set", { tool: "rate" }], ["C", "tool.set", { tool: "razor" }],
        ["Y", "tool.set", { tool: "slip" }], ["U", "tool.set", { tool: "slide" }], ["P", "tool.set", { tool: "pen" }], ["H", "tool.set", { tool: "hand" }],
        ["Z", "tool.set", { tool: "zoom" }], ["T", "tool.set", { tool: "type" }], ["S", "timeline.snap"],
        ["Q", "edit.rippleTrimPrevious"], ["W", "edit.rippleTrimNext"], ["E", "edit.extend"], ["D", "timeline.selectAtPlayhead"],
        [",", "edit.insert"], [".", "edit.overwrite"], [";", "edit.lift"], ["'", "edit.extract"],
        ["Up", "transport.prevEdit"], ["Down", "transport.nextEdit"], ["Left", "transport.step", { frames: -1 }], ["Right", "transport.step", { frames: 1 }],
        ["Shift+Left", "transport.step", { frames: -5 }], ["Shift+Right", "transport.step", { frames: 5 }], ["Delete", "edit.clear"], ["Shift+Delete", "edit.rippleDelete"],
        ["Ctrl+K", "edit.addEdit"], ["Ctrl+D", "transition.addVideo"], ["Ctrl+Shift+D", "transition.addAudio"], ["Shift+T", "ui.viewerMode", { mode: "trim" }],
        ["Shift+E", "export.frame"], ["`", "panel.maximize"], ["Shift+1", "ui.togglePanel", { name: "media" }], ["Shift+2", "ui.togglePanel", { name: "viewer" }], ["Shift+3", "ui.togglePanel", { name: "timeline" }],
        ["=", "timeline.zoomIn"], ["-", "timeline.zoomOut"], ["\\", "timeline.zoomFit"], ["Return", "render.inOut"] ]
    Instantiator {
        model: window.keyMap
        delegate: Shortcut {
            required property var modelData
            sequence: modelData[0]
            enabled: window.keysLive
            context: Qt.ApplicationShortcut
            onActivated: Cmd.run(modelData[1], modelData[2] || {})
        }
    }
    // Application keys work everywhere
    readonly property var appKeys: [
        [StandardKey.New, "ui.dialog", { name: "newProject" }], [StandardKey.Open, "project.openDialog"], [StandardKey.Save, "project.save"], ["Ctrl+Shift+S", "project.saveAs"],
        ["Ctrl+I", "ui.dialog", { name: "import" }], ["Ctrl+M", "ui.workspace", { name: "Export" }], ["Ctrl+N", "ui.dialog", { name: "newTimeline" }],
        [StandardKey.Undo, "edit.undo"], [StandardKey.Redo, "edit.redo"], [StandardKey.Copy, "edit.copy"], [StandardKey.Cut, "edit.cut"], [StandardKey.Paste, "edit.paste"],
        ["Ctrl+Shift+V", "edit.pasteInsert"], ["Ctrl+Alt+V", "edit.pasteAttributes"], [StandardKey.SelectAll, "edit.selectAll"], ["Ctrl+Shift+A", "edit.deselectAll"],
        ["Ctrl+F", "ui.dialog", { name: "find" }], ["Ctrl+U", "ui.dialog", { name: "subclip" }], ["Ctrl+B", "media.newBin"], ["Ctrl+,", "ui.dialog", { name: "preferences" }],
        ["Ctrl+Alt+K", "ui.dialog", { name: "shortcuts" }], ["Ctrl+1", "ui.workspace", { name: "Edit" }], ["Ctrl+2", "ui.workspace", { name: "Color" }], ["Ctrl+3", "ui.workspace", { name: "Audio" }],
        ["Ctrl+4", "ui.workspace", { name: "Text" }], ["Ctrl+5", "ui.workspace", { name: "Titles" }], ["Ctrl+6", "ui.workspace", { name: "Effects" }], ["Ctrl+7", "ui.workspace", { name: "Export" }],
        [StandardKey.FullScreen, "window.fullScreen"] ]
    Instantiator {
        model: window.appKeys
        delegate: Shortcut {
            required property var modelData
            sequences: [modelData[0]]
            context: Qt.ApplicationShortcut
            onActivated: {
                if (modelData[1] === "window.fullScreen") window.visibility = window.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
                Cmd.run(modelData[1], modelData[2] || {})
            }
        }
    }
}

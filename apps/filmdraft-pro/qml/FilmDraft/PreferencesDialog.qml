import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Preferences (Part 17): General, Appearance, Auto save, Media cache, Memory, Timeline.
// Each change runs prefs.set { section, key, value }; Restore defaults runs prefs.restoreDefaults.
EdDialog {
    id: dlg
    title: "Preferences"
    width: 920; height: 620
    extraButtons: ["Restore defaults"]
    property string section: "General"
    readonly property var sections: ({
        "General": ["gear", "What happens when the app starts and how panels behave.", [
            ["select", "At startup", "Show Home", ["Show Home", "Open the last project", "Blank project"]], ["toggle", "Open the last project", false], ["toggle", "Show tool tips", true],
            ["select", "Bins: double-click", "Open in new tab", ["Open in new tab", "Open in place", "Open in new window"]],
            ["select", "Timeline playback auto-scrolling", "Page scroll", ["No scroll", "Page scroll", "Smooth scroll"]], ["toggle", "Check for updates", true]]],
        "Appearance": ["image", "Theme, brightness and highlight colour for every panel.", [
            ["swatch", "Theme", "Darkest", [["Darkest", "#111111"], ["Dark", "#2c2c2c"], ["Light", "#e9e9e9"]]], ["slider", "Brightness", "−15%", 0.35],
            ["slider", "Interactive controls", "62%", 0.62], ["slider", "Focus indicators", "100%", 1.0],
            ["swatch", "Highlight colour", "Blue", [["Blue", "#4069fd"], ["Seafoam", "#088670"], ["Orange", "#e06400"]]], ["toggle", "Reduce motion", false]]],
        "Auto save": ["clock", "Keeps copies of the project while you work.", [
            ["toggle", "Auto save projects", true], ["slider", "Every", "5 min", 0.17], ["slider", "Versions to keep", "20", 0.40],
            ["toggle", "Save the open project to the cloud too", false], ["path", "Auto save folder", "D:\\Projects\\Nile\\Auto-Save", "Change…"]]],
        "Media cache": ["folder", "Peak files and conformed audio are cached for faster playback.", [
            ["path", "Cache location", "C:\\Users\\[YOU]\\AppData\\EffectDraft\\Media Cache", "Browse…"], ["toggle", "Save cache files next to originals when possible", true],
            ["select", "Clean up cache", "Older than 90 days", ["Never", "Older than 30 days", "Older than 90 days", "When over the maximum size"]],
            ["slider", "Maximum size", "120 GB", 0.48], ["path", "Current size", "38.4 GB used", "Delete now"]]],
        "Memory": ["monitor", "How much RAM is kept for other apps and what the engine optimises for.", [
            ["slider", "RAM for other apps", "8 GB of 64 GB", 0.12], ["select", "Optimise rendering for", "Performance", ["Performance", "Memory"]],
            ["toggle", "Use the GPU for effects", true], ["select", "Hardware decoding", "H.264, HEVC, ProRes", ["H.264, HEVC, ProRes", "H.264 and HEVC", "Off"]]]],
        "Timeline": ["timeline", "Defaults for new clips, transitions and track heights.", [
            ["select", "Video transition duration", "1.00 seconds", ["0.50 seconds", "1.00 seconds", "2.00 seconds"]], ["select", "Audio transition duration", "1.00 seconds", ["0.50 seconds", "1.00 seconds", "2.00 seconds"]],
            ["select", "Still image duration", "5.00 seconds", ["3.00 seconds", "5.00 seconds", "10.00 seconds"]], ["toggle", "Snap playhead when snapping is on", true],
            ["toggle", "Show clip mismatch warning", true], ["select", "Default media scaling", "Set to frame size", ["None", "Scale to frame size", "Set to frame size", "Fill frame"]]]] })
    function set(key, value) { Cmd.run("prefs.set", { section: section, key: key, value: value }) }
    onExtraClicked: (l) => Cmd.run("prefs.restoreDefaults", { section: dlg.section })

    RowLayout {
        anchors { fill: parent; margins: 12 }
        spacing: 16
        Column {
            Layout.fillWidth: false; Layout.preferredWidth: 200; Layout.fillHeight: true
            spacing: 2
            Repeater {
                model: Object.keys(dlg.sections)
                delegate: Rectangle {
                    required property var modelData
                    width: 200; height: 34; radius: Theme.radiusL
                    color: dlg.section === modelData ? Theme.controlHigh : na.containsMouse ? Theme.hover : "transparent"
                    Row { x: 10; anchors.verticalCenter: parent.verticalCenter; spacing: 10
                        Icon { name: dlg.sections[modelData][0]; size: 15; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter } }
                    MouseArea { id: na; anchors.fill: parent; hoverEnabled: true; onClicked: dlg.section = modelData }
                }
            }
        }
        Flickable {
            interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
            WheelScroll {}
            Layout.fillWidth: true; Layout.fillHeight: true
            contentHeight: pc.implicitHeight; clip: true
            Column {
                id: pc
                width: parent.width
                spacing: 4
                Text { text: dlg.section; font.family: Theme.fontSans; font.pixelSize: Theme.titleS + 2; font.weight: Font.DemiBold; color: Theme.textTitle }
                Text { text: dlg.sections[dlg.section][1]; bottomPadding: 10; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textSubdued }
                Repeater {
                    model: dlg.sections[dlg.section][2]
                    delegate: Item {
                        id: prow
                        required property var modelData
                        width: pc.width; height: 46
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.dividerSoft }
                        Text { anchors.verticalCenter: parent.verticalCenter; width: parent.width * 0.42; elide: Text.ElideRight; text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody }
                        Item {
                            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                            width: parent.width * 0.55; height: 32
                            EdSwitch { visible: modelData[0] === "toggle"; anchors { right: parent.right; verticalCenter: parent.verticalCenter } checked: modelData[0] === "toggle" && modelData[2]; onToggled: dlg.set(modelData[1], checked) }
                            EdCombo { visible: modelData[0] === "select"; anchors { right: parent.right; verticalCenter: parent.verticalCenter } implicitWidth: 240
                                options: modelData[0] === "select" ? modelData[3] : []; value: modelData[0] === "select" ? modelData[2] : ""; onPicked: (v) => dlg.set(modelData[1], v) }
                            Row { visible: modelData[0] === "slider"; anchors { right: parent.right; verticalCenter: parent.verticalCenter } spacing: 10
                                EdSlider { width: 220; value: modelData[0] === "slider" ? modelData[3] : 0; onMoved: dlg.set(modelData[1], value) }
                                Text { width: 100; text: modelData[0] === "slider" ? modelData[2] : ""; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                            Row { visible: modelData[0] === "path"; anchors { right: parent.right; verticalCenter: parent.verticalCenter } spacing: 8
                                Text { width: 260; elide: Text.ElideMiddle; horizontalAlignment: Text.AlignRight; text: modelData[0] === "path" ? modelData[2] : ""; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                                EdButton { text: modelData[0] === "path" ? modelData[3] : ""; size: 28; onClicked: Cmd.run("prefs.action", { section: dlg.section, key: modelData[1], action: text }) } }
                            Row { visible: modelData[0] === "swatch"; anchors { right: parent.right; verticalCenter: parent.verticalCenter } spacing: 6
                                Repeater { model: modelData[0] === "swatch" ? modelData[3] : []
                                    delegate: Rectangle { required property var modelData; width: sw.implicitWidth + 40; height: 30; radius: Theme.radiusL
                                        readonly property bool on: prow.modelData[2] === modelData[0]
                                        color: on ? Theme.accentSubtle : Theme.layer1; border.width: 1; border.color: on ? Theme.accent : "#29ffffff"
                                        Row { anchors.centerIn: parent; spacing: 8
                                            Rectangle { width: 18; height: 12; radius: 3; color: modelData[1]; border.width: 1; border.color: "#3dffffff"; anchors.verticalCenter: parent.verticalCenter }
                                            Text { id: sw; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody; anchors.verticalCenter: parent.verticalCenter } }
                                        MouseArea { anchors.fill: parent; onClicked: dlg.set(prow.modelData[1], modelData[0]) } } } }
                        }
                    }
                }
            }
        }
    }
}

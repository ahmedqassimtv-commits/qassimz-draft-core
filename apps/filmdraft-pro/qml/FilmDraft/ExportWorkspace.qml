import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Export (Parts 18–23): destinations (several at once), file name and preset, video, bitrate and overlays,
// audio-only formats, animated GIF, preview, range, summary and the queue.
// Export runs export.start { destinations, settings, range }; Send to queue runs export.queue.
Item {
    id: root
    property string dest: "Reels"
    property var dests: [
        { label: "Media file", icon: "film", spec: "H.264 · 3840×2160", on: true }, { label: "YouTube", icon: "monitor", spec: "16:9 · 4K · 25", on: true },
        { label: "Reels", icon: "phone", spec: "9:16 · 1080×1920 · 30", on: true }, { label: "TikTok", icon: "phone", spec: "9:16 · 1080×1920 · 30", on: false },
        { label: "Square feed", icon: "image", spec: "1:1 · 1080 · 30", on: false }, { label: "Audio only", icon: "wave", spec: "WAV · 48 kHz · 24-bit", on: false },
        { label: "Animated GIF", icon: "gif", spec: "640 × 360 · 15 fps", on: false } ]
    property string mode: "VBR 2-pass"
    property string scaling: "Scale to fit"
    property string range: "In to out"
    property string audioFormat: "WAV"
    property var overlays: ({ image: true, name: true, timecode: true, loudness: true })
    property var queue: [["Rough cut 3 · YouTube", "Encoding · 64%", 0.64], ["Rough cut 3 · Media file", "Waiting", 0]]
    readonly property int enabledCount: dests.filter((d) => d.on).length
    readonly property var cur: dests.find((d) => d.label === dest) || dests[0]
    readonly property var audioFormats: ({ "MP3": [".mp3", "Small files for listening and review", [["Sample rate", "48000 Hz"], ["Channels", "Stereo"], ["Bitrate", "320 kbps"], ["Loudness", "−16 LUFS"]], "≈ 58 MB"],
                                            "WAV": [".wav", "Uncompressed, for mixing and delivery", [["Sample rate", "48000 Hz"], ["Channels", "Stereo"], ["Bit depth", "24-bit"], ["Loudness", "Off"]], "≈ 418 MB"],
                                            "AAC": [".m4a", "Compressed, good quality per megabyte", [["Sample rate", "48000 Hz"], ["Channels", "Stereo"], ["Bitrate", "256 kbps"], ["Loudness", "−16 LUFS"]], "≈ 46 MB"],
                                            "AIFF": [".aif", "Uncompressed, preferred by some tools", [["Sample rate", "48000 Hz"], ["Channels", "Stereo"], ["Bit depth", "24-bit"], ["Loudness", "Off"]], "≈ 418 MB"] })
    function toggleDest(i) { const d = dests.slice(); d[i] = Object.assign({}, d[i], { on: !d[i].on }); dests = d }
    function settings() { return { mode: mode, scaling: scaling, overlays: overlays, audioFormat: audioFormat } }

    RowLayout {
        anchors.fill: parent
        spacing: 4
        EdPanel {   // destinations
            Layout.preferredWidth: 290; Layout.fillHeight: true
            header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Destinations"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle } ]
            ColumnLayout {
                anchors { fill: parent; margins: 8 }
                spacing: 2
                Repeater {
                    model: root.dests
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        readonly property bool sel: root.dest === modelData.label
                        Layout.fillWidth: true; height: 52; radius: Theme.radiusL
                        color: sel ? Theme.accentSubtle : da.containsMouse ? Theme.hover : "transparent"
                        MouseArea { id: da; anchors.fill: parent; hoverEnabled: true; onClicked: root.dest = modelData.label }
                        Rectangle { x: 8; anchors.verticalCenter: parent.verticalCenter; width: 30; height: 30; radius: 7; color: sel ? Theme.accent : Theme.controlHigh
                            Icon { anchors.centerIn: parent; name: modelData.icon; size: 15; color: sel ? "#ffffff" : Theme.textBody } }
                        Column { x: 48; anchors.verticalCenter: parent.verticalCenter
                            Text { text: modelData.label; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle }
                            Text { text: modelData.spec; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued } }
                        EdSwitch { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } checked: modelData.on; onToggled: root.toggleDest(index) }
                    }
                }
                Item { Layout.fillHeight: true }
                EdButton { Layout.fillWidth: true; text: "Preset manager…"; variant: "quiet"; onClicked: Cmd.run("export.presetManager") }
            }
        }

        EdPanel {   // settings
            Layout.fillWidth: true; Layout.fillHeight: true
            header: [ Row { x: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 8
                Text { text: "Export"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter }
                Text { text: "Rough cut 3 · 00:01:30:00 in to out"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter } } ]
            Flickable {
                interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                WheelScroll {}
                anchors { fill: parent; margins: 14 }
                contentHeight: xs.implicitHeight; clip: true
                Column {
                    id: xs
                    width: parent.width
                    spacing: 10
                    GridLayout {
                        width: parent.width; columns: 2; columnSpacing: 12; rowSpacing: 4
                        EdLabel { text: "File name" } EdLabel { text: "Preset" }
                        EdTextField { Layout.fillWidth: true; text: "Nile_RoughCut3_" + root.dest.replace(/ /g, "") + (root.dest === "Audio only" ? root.audioFormats[root.audioFormat][0] : root.dest === "Animated GIF" ? ".gif" : ".mp4") }
                        EdCombo { Layout.fillWidth: true; options: [root.cur.label + " · " + root.cur.spec, "Match source · high bitrate", "Custom…"] }
                    }
                    // video destinations
                    Column {
                        visible: root.dest !== "Audio only" && root.dest !== "Animated GIF"
                        width: parent.width
                        spacing: 10
                        Repeater {
                            model: [ { t: "Video", n: "H.264 · High profile" }, { t: "Bitrate", n: root.mode === "CBR" ? "Same bitrate the whole way through" : root.mode === "VBR 2-pass" ? "Best quality for the size · slower" : "Faster · good quality" }, { t: "Overlays", n: "Burned into the exported file" } ]
                            delegate: Rectangle {
                                required property int index
                                required property var modelData
                                width: xs.width; height: grp.implicitHeight + 24; radius: Theme.radiusL; color: Theme.layer2
                                Column {
                                    id: grp
                                    x: 12; y: 12; width: parent.width - 24
                                    spacing: 6
                                    Row { spacing: 8
                                        Text { text: modelData.t; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                                        Text { text: modelData.n; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued; anchors.baseline: parent.children[0].baseline } }
                                    // Video
                                    KeyValue { visible: index === 0; width: parent.width; k: "Frame size"; v: root.cur.spec.split(" · ")[1] || "3840×2160" }
                                    KeyValue { visible: index === 0; width: parent.width; k: "Frame rate"; v: (root.cur.spec.split(" · ")[2] || "25") + " fps" }
                                    RowLayout { visible: index === 0; width: parent.width
                                        Text { text: "Source scaling"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textSubdued; Layout.fillWidth: true }
                                        EdSegmented { model: ["Scale to fit", "Scale to fill", "Stretch"]; currentIndex: model.indexOf(root.scaling); onActivated: (i) => root.scaling = model[i] } }
                                    // Bitrate
                                    RowLayout { visible: index === 1; width: parent.width
                                        Text { text: "Encoding"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textSubdued; Layout.fillWidth: true }
                                        EdSegmented { model: ["VBR 1-pass", "VBR 2-pass", "CBR"]; currentIndex: model.indexOf(root.mode); onActivated: (i) => root.mode = model[i] } }
                                    RowLayout { visible: index === 1; width: parent.width
                                        Text { text: root.mode === "CBR" ? "Bitrate" : "Target bitrate"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textSubdued; Layout.preferredWidth: 140 }
                                        EdSlider { Layout.fillWidth: true; value: 0.32 }
                                        Text { text: "16 Mbps"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.textBody } }
                                    RowLayout { visible: index === 1 && root.mode !== "CBR"; width: parent.width
                                        Text { text: "Maximum bitrate"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textSubdued; Layout.preferredWidth: 140 }
                                        EdSlider { Layout.fillWidth: true; value: 0.48 }
                                        Text { text: "24 Mbps"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.textBody } }
                                    // Overlays
                                    Repeater {
                                        model: index === 2 ? [["image", "Image overlay", "Logo · top right · 25% opacity"], ["name", "Name overlay", "“DRAFT” · centre · 32% opacity"],
                                                              ["timecode", "Timecode overlay", "Timeline timecode · bottom"], ["loudness", "Loudness normalisation", "−14 LUFS · true peak −1 dBTP"]] : []
                                        delegate: RowLayout {
                                            required property var modelData
                                            width: grp.width
                                            Text { text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody; Layout.preferredWidth: 190 }
                                            Text { text: modelData[2]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued; Layout.fillWidth: true; elide: Text.ElideRight }
                                            EdSwitch { checked: !!root.overlays[modelData[0]]; onToggled: { const o = Object.assign({}, root.overlays); o[modelData[0]] = checked; root.overlays = o } }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    // audio only
                    Rectangle {
                        visible: root.dest === "Audio only"
                        width: parent.width; height: 230; radius: Theme.radiusL; color: Theme.layer2
                        Row {
                            anchors { fill: parent; margins: 12 }
                            spacing: 16
                            Column { width: 230; spacing: 4
                                Text { text: "Format"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                                Repeater { model: ["MP3", "WAV", "AAC", "AIFF"]
                                    delegate: Rectangle { required property var modelData; width: 230; height: 40; radius: Theme.radiusM
                                        color: root.audioFormat === modelData ? Theme.accentSubtle : "transparent"
                                        Text { x: 10; y: 4; text: modelData + "  " + root.audioFormats[modelData][0]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: root.audioFormat === modelData ? Theme.accentText : Theme.textTitle }
                                        Text { x: 10; y: 22; text: root.audioFormats[modelData][1]; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textSubdued }
                                        MouseArea { anchors.fill: parent; onClicked: root.audioFormat = modelData } } } }
                            Column { width: parent.width - 246; spacing: 2
                                Repeater { model: root.audioFormats[root.audioFormat][2]; delegate: KeyValue { required property var modelData; width: parent.width; k: modelData[0]; v: modelData[1] } }
                                KeyValue { width: parent.width; k: "Estimated size"; v: root.audioFormats[root.audioFormat][3]; valueColor: Theme.accentText } }
                        }
                    }
                    // animated GIF
                    Rectangle {
                        visible: root.dest === "Animated GIF"
                        width: parent.width; height: 220; radius: Theme.radiusL; color: Theme.layer2
                        Column {
                            anchors { fill: parent; margins: 12 }
                            spacing: 8
                            Text { text: "Animated GIF · felucca_loop.gif"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                            Row { spacing: 4
                                Repeater { model: 6; delegate: SceneFrame { required property int index; width: 70; height: 40; radius: 3; scene: "felucca"; opacity: index === 0 || index === 5 ? 0.45 : 1 } } }
                            Text { text: "In 00:00:24:10 · 3.0 s · Out 00:00:27:10"; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.accentText }
                            Repeater { model: [["Size", "640 × 360"], ["Frame rate", "15 fps"], ["Colours", "128 · dithered"], ["Loop", "Forever"], ["Estimated size", "7.8 MB"]]
                                delegate: KeyValue { required property var modelData; width: 360; k: modelData[0]; v: modelData[1] } }
                        }
                    }
                }
            }
        }

        ColumnLayout {   // preview, range, summary, queue
            Layout.fillWidth: false; Layout.preferredWidth: 340; Layout.fillHeight: true
            spacing: 4
            EdPanel {
                Layout.fillWidth: true; Layout.fillHeight: true
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Preview"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle } ]
                Column {
                    anchors { fill: parent; margins: 12 }
                    spacing: 10
                    Rectangle {
                        width: parent.width; height: 200; radius: Theme.radiusM; color: Theme.viewerBack
                        readonly property bool vertical: root.cur.spec.indexOf("9:16") === 0
                        SceneFrame {
                            anchors.centerIn: parent
                            height: parent.vertical ? 190 : (parent.width - 20) * 9 / 16
                            width: parent.vertical ? 190 * 9 / 16 : parent.width - 20
                            scene: "felucca"
                            Text { visible: !!root.overlays.name; anchors.centerIn: parent; text: "DRAFT"; font.family: Theme.fontSans; font.pixelSize: 26; font.weight: Font.Bold; color: "#52ffffff" }
                            Text { visible: !!root.overlays.timecode; anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 4 } text: "00:01:24:12"; font.family: Theme.fontMono; font.pixelSize: 9; color: "#ffffff" }
                            ProductSymbol { visible: !!root.overlays.image; anchors { right: parent.right; top: parent.top; margins: 6 } size: 14; color: "#ffffff"; opacity: 0.25 }
                        }
                    }
                    EdSegmented { model: ["Entire timeline", "In to out", "Custom"]; currentIndex: model.indexOf(root.range); onActivated: (i) => root.range = model[i] }
                    Repeater { model: [["Duration", "00:01:30:00"], ["Video", root.dest === "Audio only" ? "—" : root.cur.spec], ["Audio", root.dest === "Audio only" ? root.audioFormat + " · 48 kHz" : "AAC 320k · Stereo"],
                                       ["Estimated size", root.mode === "CBR" ? "183 MB" : "176 MB"]]
                        delegate: KeyValue { required property var modelData; width: parent.width; k: modelData[0]; v: modelData[1] } }
                }
            }
            EdPanel {
                Layout.fillWidth: true; Layout.preferredHeight: 150
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Queue (" + root.queue.length + ")"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle } ]
                Column {
                    anchors { fill: parent; margins: 10 }
                    spacing: 8
                    Repeater { model: root.queue
                        delegate: Column { required property var modelData; width: parent.width; spacing: 3
                            Row { width: parent.width
                                Text { width: parent.width * 0.6; elide: Text.ElideRight; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textBody }
                                Text { width: parent.width * 0.4; horizontalAlignment: Text.AlignRight; text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued } }
                            Rectangle { width: parent.width; height: 4; radius: 2; color: Theme.control
                                Rectangle { width: parent.width * modelData[2]; height: 4; radius: 2; color: Theme.accent } } } }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                EdButton { Layout.fillWidth: true; text: "Send to queue"; size: 34; onClicked: Cmd.run("export.queue", { destinations: root.dests.filter((d) => d.on).map((d) => d.label), settings: root.settings(), range: root.range }) }
                EdButton { Layout.fillWidth: true; text: "Export " + root.enabledCount + " files"; variant: "primary"; size: 34; enabled: root.enabledCount > 0
                    onClicked: Cmd.run("export.start", { destinations: root.dests.filter((d) => d.on).map((d) => d.label), settings: root.settings(), range: root.range }) }
            }
        }
    }
}

import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Shapes

// Audio workspace: Sound panel (type, repair or ducking, loudness match), track mixer
// (inserts, pan, fader, meters, mute / solo / record), loudness meter, and the audio tracks.
// Faders run audio.setVolume { track, value }; pan audio.setPan; effects audio.setEffect { id, on }.
Item {
    id: root
    property string type: "Dialogue"
    property var fx: ({ noise: true, rumble: true, hum: false, ess: true, reverb: false, duck: true, bal: false })
    property string target: "-16"
    property int strip: 0
    property string automation: "Read"
    property var strips: [
        { id: "A1", name: "Dialogue", c: "#4e9a17", value: 0.70, pan: -8, l: 0.78, r: 0.74, ins: ["Enhance speech", "Reduce noise", "Loudness"], db: "−3.0" },
        { id: "A2", name: "Ambience", c: "#09838e", value: 0.56, pan: 18, l: 0.46, r: 0.52, ins: ["Reverb · Room"], db: "−14.5" },
        { id: "A3", name: "Music", c: "#ba3cce", value: 0.62, pan: 0, l: 0.60, r: 0.58, ins: ["Ducking", "EQ · Low shelf"], db: "−9.0" },
        { id: "A4", name: "Effects", c: "#e06400", value: 0.66, pan: -30, l: 0.50, r: 0.38, ins: [], db: "−6.5" },
        { id: "MIX", name: "Mix", c: "#dbdbdb", value: 0.75, pan: 0, l: 0.82, r: 0.80, ins: ["Limiter · −1 dBTP", "Loudness"], db: "0.0", master: true } ]
    property var mute: ({})
    property var solo: ({})
    property var arm: ({})
    readonly property bool music: type === "Music"
    readonly property var rows1: music ? [["duck", "Duck under dialogue", "−12 dB", 0.6], ["bal", "Auto-balance with speech", "0.4", 0.4]]
                                      : [["noise", "Reduce noise", "4.2", 0.42], ["rumble", "Reduce rumble", "3.0", 0.30], ["hum", "Remove hum · 50 Hz", "5.0", 0.5], ["ess", "Soften harsh “s”", "2.5", 0.25], ["reverb", "Reduce room echo", "2.0", 0.2]]
    function flip(map, key) { const m = Object.assign({}, map); m[key] = !m[key]; return m }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 4

            EdPanel {   // Sound
                Layout.preferredWidth: 330; Layout.fillHeight: true
                header: [ Row { x: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 6
                    Text { text: "Sound"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                    Text { text: "· 3 clips selected"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued } } ]
                Flickable {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    anchors { fill: parent; margins: 12 }
                    contentHeight: sc.implicitHeight; clip: true
                    Column {
                        id: sc
                        width: parent.width
                        spacing: 10
                        EdSegmented { model: ["Dialogue", "Music", "Effects", "Ambience"]; currentIndex: model.indexOf(root.type); onActivated: (i) => { root.type = model[i]; Cmd.run("audio.setType", { type: root.type }) } }
                        Rectangle {
                            width: parent.width; height: 64; radius: Theme.radiusL; color: Theme.layer2
                            Column { x: 12; anchors.verticalCenter: parent.verticalCenter
                                Text { text: "Loudness"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle }
                                Text { text: "now −21.4 LUFS"; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.notice } }
                            EdButton { anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter } text: "Match to −" + root.target.replace("-", "") + " LUFS"; variant: "primary"; onClicked: Cmd.run("audio.matchLoudness", { target: Number(root.target) }) }
                        }
                        EdLabel { text: root.music ? "Ducking" : "Repair" }
                        Repeater {
                            model: root.rows1
                            delegate: Item {
                                required property var modelData
                                width: sc.width; height: 46
                                EdCheck { width: parent.width; text: modelData[1]; hint: root.fx[modelData[0]] ? modelData[2] : "Off"; checked: !!root.fx[modelData[0]]
                                    onToggled: { root.fx = root.flip(root.fx, modelData[0]); Cmd.run("audio.setEffect", { id: modelData[0], on: checked }) } }
                                EdSlider { y: 26; x: 26; width: parent.width - 26; value: modelData[3]; enabled: !!root.fx[modelData[0]]; onMoved: Cmd.run("audio.setEffectAmount", { id: modelData[0], value: value }) }
                            }
                        }
                        EdLabel { text: "Clarity" }
                        KeyValue { width: parent.width; k: "EQ preset"; v: "Documentary voice"; monoValue: false }
                        KeyValue { width: parent.width; k: "Enhance speech"; v: "60% mix" }
                        Text { width: parent.width; wrapMode: Text.WordWrap
                            text: root.music ? "Music dips by 12 dB whenever a Dialogue clip plays, with 0.8 s fades. Keyframes are written to A3 so you can edit any dip."
                                             : "Changes apply to all 3 selected clips as one Dialogue effect. Turn a step off to hear what it does."
                            font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued }
                    }
                }
            }

            EdPanel {   // mixer
                Layout.fillWidth: true; Layout.fillHeight: true
                header: [
                    Row { x: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 10
                        Text { text: "Track mixer"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter }
                        EdSegmented { model: ["Tracks", "Clips"]; itemHeight: 22; fontSize: Theme.textS } },
                    Row { anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter } spacing: 6
                        Text { text: "Automation"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.textSubdued; anchors.verticalCenter: parent.verticalCenter }
                        EdCombo { implicitWidth: 90; options: ["Off", "Read", "Latch", "Touch", "Write"]; value: root.automation; onPicked: (v) => { root.automation = v; Cmd.run("audio.setAutomation", { mode: v }) } } }
                ]
                Row {
                    anchors { fill: parent; margins: 10 }
                    spacing: 8
                    Repeater {
                        model: root.strips
                        delegate: Rectangle {
                            id: st
                            required property int index
                            required property var modelData
                            width: Math.min(150, (parent.width - 32) / 5); height: parent.height
                            radius: Theme.radiusL
                            color: modelData.master ? "#262626" : Theme.layer2
                            border.width: root.strip === index ? 2 : 1; border.color: root.strip === index ? modelData.c : "#0fffffff"
                            opacity: root.mute[index] ? 0.55 : 1
                            MouseArea { anchors.fill: parent; onClicked: root.strip = index }
                            Column {
                                anchors { fill: parent; margins: 8 }
                                spacing: 6
                                Repeater {   // inserts
                                    model: modelData.ins.concat(["+ Add effect"]).slice(0, 4)
                                    delegate: Rectangle {
                                        required property var modelData
                                        width: parent.width; height: 22; radius: 4
                                        color: modelData.indexOf("+") === 0 ? "transparent" : "#2c2c2c"
                                        border.width: modelData.indexOf("+") === 0 ? 1 : 0; border.color: Theme.dividerSoft
                                        Rectangle { visible: modelData.indexOf("+") !== 0; width: 3; height: parent.height; radius: 1; color: st.modelData.c }
                                        Text { x: 8; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 12; elide: Text.ElideRight; text: modelData; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: modelData.indexOf("+") === 0 ? Theme.textDisabled : Theme.textBody }
                                        MouseArea { anchors.fill: parent; onClicked: Cmd.run(modelData.indexOf("+") === 0 ? "audio.addInsert" : "audio.openInsert", { track: st.modelData.id, name: modelData }) }
                                    }
                                }
                                Row { anchors.horizontalCenter: parent.horizontalCenter; spacing: 6
                                    Knob { value: st.modelData.pan; colour: st.modelData.c; onMoved: (v) => Cmd.run("audio.setPan", { track: st.modelData.id, value: v }) }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: st.modelData.pan === 0 ? "C" : (st.modelData.pan < 0 ? "L" : "R") + Math.abs(st.modelData.pan); font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued } }
                                Fader {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    height: st.height - 8 * 2 - 4 * 28 - 34 - 26 - 28 - 6 * 6
                                    value: st.modelData.value; levelL: st.modelData.l; levelR: st.modelData.r; colour: st.modelData.c; muted: !!root.mute[st.index]
                                    onMoved: (v) => Cmd.run("audio.setVolume", { track: st.modelData.id, value: v })
                                }
                                Text { anchors.horizontalCenter: parent.horizontalCenter; text: st.modelData.db + " dB"; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textBody }
                                Row { anchors.horizontalCenter: parent.horizontalCenter; spacing: 4
                                    Repeater {
                                        model: st.modelData.master ? [["M", "mute", Theme.negative]] : [["M", "mute", Theme.negative], ["S", "solo", Theme.notice], ["R", "arm", Theme.negative]]
                                        delegate: Rectangle {
                                            required property var modelData
                                            readonly property bool on: !!root[modelData[1]][st.index]
                                            width: 24; height: 22; radius: 4; color: on ? modelData[2] : "#2c2c2c"
                                            Text { anchors.centerIn: parent; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; font.weight: Font.DemiBold; color: on ? "#111111" : Theme.textSubdued }
                                            MouseArea { anchors.fill: parent; onClicked: { root[modelData[1]] = root.flip(root[modelData[1]], st.index); Cmd.run("track.set" + modelData[1].charAt(0).toUpperCase() + modelData[1].slice(1), { track: st.modelData.id, on: !!root[modelData[1]][st.index] }) } }
                                        }
                                    }
                                }
                                Rectangle { width: parent.width; height: 26; radius: 4; color: Qt.rgba(0, 0, 0, 0.25)
                                    Row { anchors.centerIn: parent; spacing: 6
                                        Rectangle { width: 8; height: 8; radius: 2; color: st.modelData.c; anchors.verticalCenter: parent.verticalCenter }
                                        Text { text: st.modelData.id + " · " + st.modelData.name; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textTitle } } }
                            }
                        }
                    }
                }
            }

            EdPanel {   // loudness
                Layout.preferredWidth: 300; Layout.fillHeight: true
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Loudness"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle },
                          Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: "00:02:14:08"; font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.accentText } ]
                Column {
                    anchors { fill: parent; margins: 12 }
                    spacing: 10
                    Row { spacing: 4
                        Repeater { model: [["-14", "Streaming"], ["-16", "Web"], ["-23", "Broadcast"]]
                            delegate: Rectangle { required property var modelData; width: 86; height: 40; radius: Theme.radiusM
                                color: root.target === modelData[0] ? Theme.controlHigh : "transparent"; border.width: 1; border.color: Theme.dividerSoft
                                Column { anchors.centerIn: parent
                                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData[0].replace("-", "−"); font.family: Theme.fontMono; font.pixelSize: Theme.textL; color: Theme.textTitle }
                                    Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textXs; color: Theme.textSubdued } }
                                MouseArea { anchors.fill: parent; onClicked: { root.target = modelData[0]; Cmd.run("audio.setLoudnessTarget", { lufs: Number(modelData[0]) }) } } } } }
                    Rectangle {   // history graph with target band
                        width: parent.width; height: 110; radius: Theme.radiusM; color: Theme.pasteboard
                        readonly property real ty: 90 * (Math.abs(Number(root.target)) - 8) / 18
                        Rectangle { y: parent.ty - 6; width: parent.width; height: 12; color: "#264069fd" }
                        Shape {
                            anchors.fill: parent
                            ShapePath { strokeColor: "#dbdbdb"; strokeWidth: 1.2; fillColor: "transparent"
                                PathSvg { path: { let d = ""; for (let i = 0; i <= 70; i++) { const v = -16.2 + 3.2 * Math.sin(i / 5) * Math.cos(i / 13) + (i % 7 === 3 ? 1.6 : 0);
                                    d += (i ? "L" : "M") + (i * 3.9).toFixed(1) + " " + Math.max(6, Math.min(104, 90 * (Math.abs(v) - 8) / 18)).toFixed(1) } return d } } }
                        }
                    }
                    Row { spacing: 8
                        Text { text: "−16.2"; font.family: Theme.fontMono; font.pixelSize: 30; font.weight: Font.Medium; color: Theme.textTitle }
                        Column { anchors.verticalCenter: parent.verticalCenter
                            Text { text: "LUFS integrated"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                            Text { readonly property bool ok: Math.abs(16.2 - Math.abs(Number(root.target))) <= 1
                                text: ok ? "On target" : "Off target by " + Math.abs(16.2 - Math.abs(Number(root.target))).toFixed(1) + " LU"
                                font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: ok ? "#18c16e" : Theme.notice } } }
                    Repeater { model: [["Short-term", "−15.8 LUFS"], ["Momentary", "−14.9 LUFS"], ["True peak", "−1.4 dBTP"], ["Range", "6.1 LU"]]
                        delegate: KeyValue { required property var modelData; width: parent.width; k: modelData[0]; v: modelData[1]; valueColor: modelData[0] === "True peak" ? "#18c16e" : Theme.textBody } }
                    Row { spacing: 3
                        LevelMeter { horizontal: true; width: 270; level: 0.78 } }
                    Row { spacing: 3
                        LevelMeter { horizontal: true; width: 270; level: 0.74 } }
                }
            }
        }
        TimelinePanel {
            Layout.fillWidth: true
            Layout.preferredHeight: 230
            headerWidth: 206
            tracks: [
                { id: "A1", name: "Dialogue", height: 48, audio: true, targeted: true, clips: [ { start: 0.0, length: 0.22, label: "Interview A", color: "celery" }, { start: 0.478, length: 0.30, label: "Interview A", color: "celery" } ] },
                { id: "A2", name: "Ambience", height: 44, audio: true, clips: [ { start: 0.10, length: 0.58, label: "Ambience_River", color: "turquoise" } ] },
                { id: "A3", name: "Music", height: 44, audio: true, clips: [ { start: 0.04, length: 0.86, label: "Score_Theme_v2 · ducked", color: "fuchsia" } ] },
                { id: "A4", name: "Effects", height: 40, audio: true, clips: [ { start: 0.30, length: 0.05, label: "Oars", color: "orange" }, { start: 0.62, length: 0.06, label: "Market crowd", color: "orange" } ] } ]
        }
    }
}

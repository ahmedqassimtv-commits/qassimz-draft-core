import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Text workspace: Transcript (edit by text: select words to cut, remove pauses and filler words)
// and Captions (list, languages, style, reading rules, export), beside the program viewer.
Item {
    id: root
    property string tab: "Transcript"
    property string lang: "English"
    property int currentCaption: 1
    property var paras: [
        { who: "Amira", c: "#4e9a17", tc: "00:00:02:04", words: "Um, my grandfather taught me this. [1.4s] We built it by hand, every plank of acacia, the way boats were built on this river for a thousand years.", fill: [0], sel: [7, 8, 9, 10, 11] },
        { who: "Karim", c: "#09838e", tc: "00:00:14:20", words: "And the wind, you know, decides everything here. You do not fight it, you listen.", fill: [3, 4], sel: [] },
        { who: "Amira", c: "#4e9a17", tc: "00:00:21:11", words: "When the sun drops behind the hills, the water turns gold. [2.1s] That is when we sail home.", fill: [], sel: [] },
        { who: "Karim", c: "#09838e", tc: "00:00:29:02", words: "People come to see the temples. They leave talking about the river, like, every time.", fill: [12], sel: [] } ]
    readonly property var capsEn: ["My grandfather taught me this.", "We built it by hand, every plank of acacia,", "the way boats were built on this river for a thousand years.", "And the wind decides everything here.",
                                   "You do not fight it, you listen.", "When the sun drops behind the hills,", "the water turns gold.", "That is when we sail home."]
    readonly property var capsAr: ["جدّي علّمني ده.", "بنيناها بإيدينا، كل لوح من خشب السنط،", "زي ما المراكب اتبنت على النهر ده من ألف سنة.", "والريح هي اللي بتقرر كل حاجة هنا.",
                                   "مبتحاربهاش، بتسمعها.", "لما الشمس تنزل ورا التلال،", "المية بتبقى دهب.", "ساعتها بنرجع البيت."]
    readonly property var caps: lang === "Arabic" ? capsAr : capsEn
    function tc(i) { const s = 2 + i * 3.4; const f = Math.round((s % 1) * 25); return "00:00:" + String(Math.floor(s)).padStart(2, "0") + ":" + String(f).padStart(2, "0") }

    RowLayout {
        anchors.fill: parent
        spacing: 4
        EdPanel {
            Layout.preferredWidth: Math.max(520, root.width * 0.45); Layout.fillHeight: true
            header: [
                EdTabs { x: 12; model: ["Transcript", "Captions"]; currentIndex: model.indexOf(root.tab); onActivated: (i) => root.tab = model[i] },
                Row { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } spacing: 4
                    visible: root.tab === "Transcript"
                    EdButton { text: "Remove 14 pauses"; size: 26; onClicked: Cmd.run("text.removePauses") }
                    EdButton { text: "Remove 9 filler words"; size: 26; onClicked: Cmd.run("text.removeFillers") } }
            ]
            // transcript
            ColumnLayout {
                visible: root.tab === "Transcript"
                anchors { fill: parent; margins: 14 }
                spacing: 10
                Text { text: "English · 98% confident"; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                Flickable {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    Layout.fillWidth: true; Layout.fillHeight: true
                    contentHeight: tcol.implicitHeight; clip: true
                    Column {
                        id: tcol
                        width: parent.width
                        spacing: 16
                        Repeater {
                            model: root.paras
                            delegate: Row {
                                required property var modelData
                                spacing: 12
                                Column { width: 74
                                    Text { text: modelData.who; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.DemiBold; color: modelData.c }
                                    Text { text: modelData.tc; font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textSubdued } }
                                Flow {
                                    width: tcol.width - 86
                                    spacing: 4
                                    Repeater {
                                        model: modelData.words.split(" ")
                                        delegate: Rectangle {
                                            id: w
                                            required property int index
                                            required property var modelData
                                            readonly property var para: parent.parent.modelData
                                            readonly property bool pause: modelData.indexOf("[") === 0
                                            readonly property bool fill: para.fill.indexOf(index) >= 0
                                            readonly property bool sel: para.sel.indexOf(index) >= 0
                                            width: wt.implicitWidth + (pause ? 12 : 2); height: 22; radius: pause ? 11 : 3
                                            color: pause ? Theme.control : sel ? "#524069fd" : "transparent"
                                            Text { id: wt; anchors.centerIn: parent; text: w.pause ? "⏸ " + modelData.replace(/[\[\]]/g, "") : modelData
                                                font.family: Theme.fontSans; font.pixelSize: w.pause ? Theme.textS : Theme.textXl + 1
                                                font.strikeout: w.fill; color: w.fill ? Theme.textDisabled : w.pause ? Theme.textDisabled : Theme.textTitle }
                                            MouseArea { anchors.fill: parent; onClicked: Cmd.run("playback.goToWord", { speaker: w.para.who, index: w.index }) }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "5 words selected · 1.8 s"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.accentText }
                    Item { Layout.fillWidth: true }
                    EdButton { text: "Insert"; iconName: "insert"; onClicked: Cmd.run("text.insertSelection") }
                    EdButton { text: "Delete"; iconName: "trash"; onClicked: Cmd.run("text.deleteSelection") }
                }
            }
            // captions
            ColumnLayout {
                visible: root.tab === "Captions"
                anchors { fill: parent; margins: 12 }
                spacing: 8
                RowLayout {
                    Text { text: "Track · " + root.lang; font.family: Theme.fontSans; font.pixelSize: Theme.textL; font.weight: Font.Medium; color: Theme.textTitle }
                    Text { text: "24 captions · 2 need attention"; font.family: Theme.fontSans; font.pixelSize: Theme.textM; color: Theme.notice }
                }
                ListView {
                    interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
                    WheelScroll {}
                    Layout.fillWidth: true; Layout.fillHeight: true
                    clip: true; spacing: 2
                    model: root.caps
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        width: ListView.view.width; height: 50; radius: Theme.radiusM
                        color: index === root.currentCaption ? Theme.accentSubtle : Theme.layer2
                        border.width: index === 2 ? 1 : 0; border.color: Theme.notice
                        Text { x: 10; y: 8; text: String(index + 1).padStart(2, "0"); font.family: Theme.fontMono; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                        Column { x: 10; y: 24
                            Text { text: root.tc(index) + " → " + root.tc(index + 1); font.family: Theme.fontMono; font.pixelSize: Theme.textXs; color: Theme.textDisabled } }
                        Text { x: 160; width: parent.width - 170; anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.WordWrap; text: modelData
                            font.family: root.lang === "Arabic" ? Theme.fontArabic : Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle
                            horizontalAlignment: root.lang === "Arabic" ? Text.AlignRight : Text.AlignLeft }
                        MouseArea { anchors.fill: parent; onClicked: root.currentCaption = index }
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: 4
            EdPanel {
                Layout.fillWidth: true; Layout.fillHeight: true
                header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Program · Rough cut 3"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textBody },
                          Text { anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } text: "00:00:06:12"; font.family: Theme.fontMono; font.pixelSize: Theme.textM; color: Theme.accentText } ]
                Rectangle {
                    anchors.fill: parent; color: Theme.viewerBack
                    SceneFrame {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - 24, (parent.height - 24) * 16 / 9); height: width * 9 / 16
                        scene: "felucca"
                        Rectangle {
                            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: parent.height * 0.08 }
                            width: capT.implicitWidth + 24; height: capT.implicitHeight + 10; radius: 4; color: "#b3000000"
                            Text { id: capT; anchors.centerIn: parent; text: root.caps[root.currentCaption]
                                font.family: root.lang === "Arabic" ? Theme.fontArabic : Theme.fontSans; font.pixelSize: 18; color: "#ffffff" }
                        }
                    }
                }
            }
            RowLayout {
                visible: root.tab === "Captions"
                Layout.fillWidth: true; Layout.preferredHeight: 230
                spacing: 4
                EdPanel {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Languages"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle } ]
                    Column {
                        anchors { fill: parent; margins: 10 }
                        spacing: 4
                        Repeater { model: [["English", "Source · 24"], ["Arabic", "Translated · check 2"], ["French", "Translating… 60%"]]
                            delegate: Rectangle { required property var modelData; width: parent.width; height: 30; radius: Theme.radiusM
                                color: root.lang === modelData[0] ? Theme.controlHigh : "transparent"
                                Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: modelData[0]; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle }
                                Text { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } text: modelData[1]; font.family: Theme.fontSans; font.pixelSize: Theme.textS; color: Theme.textSubdued }
                                MouseArea { anchors.fill: parent; onClicked: root.lang = modelData[0] } } }
                        EdButton { text: "Translate to another language"; iconName: "plus"; variant: "quiet"; onClicked: Cmd.run("captions.translate") }
                    }
                }
                EdPanel {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    header: [ Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: "Style and reading rules"; font.family: Theme.fontSans; font.pixelSize: Theme.textL; color: Theme.textTitle } ]
                    Column {
                        anchors { fill: parent; margins: 10 }
                        spacing: 4
                        Row { spacing: 6
                            Repeater { model: ["Clean", "Boxed", "Outline"]
                                delegate: Rectangle { required property int index; required property var modelData; width: 74; height: 40; radius: Theme.radiusM
                                    color: index === 1 ? Theme.accentSubtle : Theme.layer2; border.width: 1; border.color: index === 1 ? Theme.accent : Theme.dividerSoft
                                    Column { anchors.centerIn: parent
                                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: "Aa"; font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.DemiBold; color: Theme.textTitle }
                                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData; font.family: Theme.fontSans; font.pixelSize: 9; color: Theme.textSubdued } }
                                    MouseArea { anchors.fill: parent; onClicked: Cmd.run("captions.setStyle", { style: modelData }) } } } }
                        Repeater { model: [["Max characters per line", "42"], ["Lines per caption", "2"], ["Minimum duration", "1.0 s"], ["Gap between captions", "2 frames"]]
                            delegate: KeyValue { required property var modelData; width: parent.width; k: modelData[0]; v: modelData[1] } }
                        EdButton { text: "Export captions…"; iconName: "export"; onClicked: Cmd.run("captions.export") }
                    }
                }
            }
        }
    }
}

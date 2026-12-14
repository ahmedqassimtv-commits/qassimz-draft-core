import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic

// Home, laid out like Premiere's: New Project / Open Project, Home and Learn on the left; a welcome line and the
// Recent table (name, last opened, size, type) with a filter. No logo, no templates: the engine fills `recent`.
// recent: [{ name, path, when, size, type }]
Rectangle {
    id: root
    color: Theme.layer1
    property string userName: ""
    property int navIndex: 0
    property var nav: [ ["home", "Home"], ["info", "Learn"] ]
    property var recent: []
    property string filter: ""
    readonly property var shown: recent.filter((r) => filter === "" || r.name.toLowerCase().indexOf(filter.toLowerCase()) >= 0)
    signal openProject(string name)

    // ── left column ─────────────────────────────────────────
    Item {
        id: side
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
        width: 220
        Column {
            x: 20; y: 36
            width: side.width - 40
            spacing: 6
            Rectangle {   // New Project: Premiere's blue pill
                width: newText.implicitWidth + 32; height: 30; radius: 15
                color: newArea.pressed ? Theme.accentHover : newArea.containsMouse ? Qt.lighter(Theme.accent, 1.1) : Theme.accent
                Text { id: newText; anchors.centerIn: parent; text: "New Project"; color: Theme.textOnAccent
                       font.family: Theme.fontSans; font.pixelSize: Theme.textXl; font.weight: Font.Medium }
                MouseArea { id: newArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: Cmd.run("ui.dialog", { name: "newProject" }) }
            }
            Rectangle {   // Open Project: plain text button
                width: openText.implicitWidth + 32; height: 30; radius: 15
                color: openArea.containsMouse ? Theme.hover : "transparent"
                Text { id: openText; anchors.centerIn: parent; text: "Open Project"; color: Theme.textBody
                       font.family: Theme.fontSans; font.pixelSize: Theme.textXl }
                MouseArea { id: openArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: Cmd.run("project.openDialog") }
            }
            Item { width: 1; height: 14 }
            Rectangle { width: parent.width; height: 1; color: Theme.divider }
            Item { width: 1; height: 14 }
            Repeater {
                model: root.nav
                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: parent.width; height: 30; radius: Theme.radiusL
                    color: index === root.navIndex ? Theme.controlHigh : navArea.containsMouse ? Theme.hover : "transparent"
                    Row {
                        x: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 10
                        Icon { name: modelData[0]; size: 15; color: Theme.textTitle; anchors.verticalCenter: parent.verticalCenter }
                        Text { text: modelData[1]; color: Theme.textTitle; font.family: Theme.fontSans; font.pixelSize: Theme.textXl
                               anchors.verticalCenter: parent.verticalCenter }
                    }
                    MouseArea { id: navArea; anchors.fill: parent; hoverEnabled: true; onClicked: root.navIndex = index }
                }
            }
        }
    }

    // ── Home: welcome and Recent ────────────────────────────
    Item {
        visible: root.navIndex === 0
        anchors { left: side.right; right: parent.right; top: parent.top; bottom: parent.bottom; leftMargin: 70; rightMargin: 40 }

        Text {
            id: welcome
            anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 70 }
            text: root.userName !== "" ? "Welcome to FilmDraft Pro, " + root.userName : "Welcome to FilmDraft Pro"
            color: Theme.textTitle; font.family: Theme.fontSans; font.pixelSize: Theme.titleM; font.weight: Font.Light
        }
        Text {
            id: recentTitle
            anchors { left: parent.left; top: welcome.bottom; topMargin: 34 }
            text: "Recent"; color: Theme.textTitle; font.family: Theme.fontSans; font.pixelSize: Theme.titleS
        }
        Row {   // filter, right aligned like Premiere's
            id: filterRow
            anchors { right: parent.right; top: recentTitle.bottom; topMargin: 18 }
            spacing: 12
            Text { text: "Filter"; color: Theme.textSubdued; font.family: Theme.fontSans; font.pixelSize: Theme.textL; anchors.verticalCenter: parent.verticalCenter }
            Item {
                width: 190; height: 24
                TextInput {
                    id: filterInput
                    anchors { fill: parent; leftMargin: 8 }
                    verticalAlignment: TextInput.AlignVCenter
                    color: Theme.textBody; font.family: Theme.fontSans; font.pixelSize: Theme.textL
                    onTextChanged: root.filter = text
                    Text { visible: filterInput.text === "" && !filterInput.activeFocus; anchors.verticalCenter: parent.verticalCenter
                           text: "Filter Recent Files"; color: Theme.textDisabled; font: filterInput.font }
                }
                Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1
                            color: filterInput.activeFocus ? Theme.accentText : Theme.divider }
            }
        }

        // table
        readonly property real colRecent: 0.48
        readonly property real colSize: 0.78
        readonly property real colType: 0.84
        Item {
            id: head
            anchors { left: parent.left; right: parent.right; top: filterRow.bottom; topMargin: 14 }
            height: 30
            Repeater {
                model: [["NAME", 0], ["RECENT  ↓", head.parent.colRecent], ["SIZE", head.parent.colSize], ["TYPE", head.parent.colType]]
                Text {
                    required property var modelData
                    x: 18 + (head.width - 18) * modelData[1]
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData[0]; color: Theme.textSubdued; font.family: Theme.fontSans; font.pixelSize: Theme.textXs
                }
            }
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.divider }
        }
        ListView {
            id: rows
            interactive: false; boundsBehavior: Flickable.StopAtBounds   // wheel scrolls, drags never fling (WheelScroll)
            WheelScroll {}
            anchors { left: parent.left; right: parent.right; top: head.bottom; bottom: parent.bottom }
            clip: true
            model: root.shown
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Rectangle {
                required property var modelData
                width: rows.width; height: 60
                color: rowArea.containsMouse ? Theme.hover : "transparent"
                Repeater {
                    model: [[modelData.name, 0, Theme.textL, Theme.textBody],
                            [modelData.when, head.parent.colRecent, Theme.textS, Theme.textSubdued],
                            [modelData.size, head.parent.colSize, Theme.textS, Theme.textSubdued],
                            [modelData.type, head.parent.colType, Theme.textL, Theme.textBody]]
                    Text {
                        required property var modelData
                        x: 18 + (rows.width - 18) * modelData[1]
                        width: (rows.width - 18) * 0.3
                        elide: Text.ElideRight
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData[0] || ""; color: modelData[3]; font.family: Theme.fontSans; font.pixelSize: modelData[2]
                    }
                }
                Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.dividerSoft }
                MouseArea { id: rowArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: root.openProject(modelData.path || modelData.name) }
            }
            Text {
                visible: root.shown.length === 0
                anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 40 }
                text: root.recent.length === 0 ? "Projects you open will appear here." : "No recent files match the filter."
                color: Theme.textSubdued; font.family: Theme.fontSans; font.pixelSize: Theme.textL
            }
        }
    }

    // ── Learn ───────────────────────────────────────────────
    Text {
        visible: root.navIndex === 1
        anchors.centerIn: parent
        text: "Tutorials will appear here."
        color: Theme.textSubdued; font.family: Theme.fontSans; font.pixelSize: Theme.textL
    }
}

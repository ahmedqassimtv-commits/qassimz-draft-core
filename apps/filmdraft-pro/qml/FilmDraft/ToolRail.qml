import QtQuick

// Vertical tool palette (Parts 24–27). currentTool holds the active tool id; choosing runs tool.set { id }.
Rectangle {
    id: root
    property string currentTool: "select"
    property var tools: [
        { id: "select", tip: "Selection (V)" }, { id: "trackFwd", tip: "Track select forward (A)" }, { id: "trackBack", tip: "Track select backward (Shift+A)" },
        { id: "sep" },
        { id: "ripple", tip: "Ripple edit (B)" }, { id: "roll", tip: "Rolling edit (N)" }, { id: "rate", tip: "Rate stretch (R)" },
        { id: "sep" },
        { id: "blade", tip: "Razor (C)" }, { id: "slip", tip: "Slip (Y)" }, { id: "slide", tip: "Slide (U)" },
        { id: "sep" },
        { id: "pen", tip: "Pen (P)" }, { id: "hand", tip: "Hand (H)" }, { id: "zoom", tip: "Zoom (Z)" }, { id: "type", tip: "Type (T)" }
    ]
    signal toolChosen(string id)
    function choose(id) { currentTool = id; toolChosen(id); Cmd.run("tool.set", { id: id }) }

    implicitWidth: 40
    radius: Theme.radiusPanel
    color: Theme.layer2

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 6
        spacing: 2
        Repeater {
            model: root.tools
            delegate: Loader {
                required property var modelData
                sourceComponent: modelData.id === "sep" ? sep : tool
                Component {
                    id: sep
                    Item { width: 28; height: 9; Rectangle { anchors.centerIn: parent; width: 20; height: 1; color: Theme.divider } }
                }
                Component {
                    id: tool
                    EdIconButton {
                        iconName: modelData.id
                        tip: modelData.tip
                        checkable: true
                        accented: true
                        checked: root.currentTool === modelData.id
                        onClicked: root.choose(modelData.id)
                    }
                }
            }
        }
    }
}

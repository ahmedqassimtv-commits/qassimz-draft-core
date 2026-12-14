import QtQuick
import QtQuick.Controls.Basic

// Styled popup menu. Build it from a plain list so menus are data, not markup:
//   EdMenu { items: [ { label: "Undo", key: "Ctrl+Z", cmd: "edit.undo" }, { sep: true },
//                     { head: "View" }, { label: "Icons", check: true, checked: true, cmd: "media.view.icons" } ] }
// Selecting an item runs its command through Cmd, and emits `chosen(item)`.
Menu {
    id: menu
    property var items: []
    signal chosen(var item)

    topPadding: 6; bottomPadding: 6
    leftPadding: 6; rightPadding: 6
    implicitWidth: 260

    background: Rectangle {
        implicitWidth: 240
        radius: Theme.radiusL
        color: "#262626"
        border.width: 1; border.color: Theme.divider
    }
    delegate: EdMenuItem {}

    Instantiator {
        model: menu.items
        delegate: QtObject {
            required property var modelData
            property var obj: null
        }
        onObjectAdded: (i, o) => {
            const d = o.modelData
            let it
            if (d.sep) it = sepComp.createObject(null)
            else if (d.head !== undefined) it = headComp.createObject(null, { text: d.head })
            else it = itemComp.createObject(null, { data_: d })
            o.obj = it
            if (d.sep || d.head !== undefined) menu.insertItem(i, it)
            else menu.insertAction(i, it)
        }
        onObjectRemoved: (i, o) => { if (o.obj) { if (o.obj instanceof Action) menu.removeAction(o.obj); else menu.removeItem(o.obj) } }
    }
    Component { id: sepComp; MenuSeparator {
        contentItem: Rectangle { implicitHeight: 1; color: Theme.divider }
        topPadding: 4; bottomPadding: 4
    } }
    Component { id: headComp; MenuItem {
        enabled: false
        height: 26
        contentItem: Text { text: parent.text; leftPadding: 4; font.family: Theme.fontSans; font.pixelSize: Theme.textS; font.weight: Font.DemiBold; color: Theme.textDisabled; verticalAlignment: Text.AlignVCenter }
        background: Item {}
    } }
    Component { id: itemComp; Action {
        property var data_: ({})
        text: data_.label || ""
        checkable: !!(data_.check || data_.radio)
        checked: !!data_.checked
        enabled: data_.enabled !== false
        shortcut: data_.globalKey || ""
        property string key: data_.key || ""
        property string iconName: data_.icon || ""
        property bool sub: !!data_.sub
        onTriggered: { if (data_.cmd) Cmd.run(data_.cmd, data_.args || {}); menu.chosen(data_) }
    } }
}

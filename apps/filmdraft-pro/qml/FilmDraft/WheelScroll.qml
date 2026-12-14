import QtQuick

// Desktop scrolling for a Flickable, ListView or GridView: the mouse wheel and touchpad scroll it, a mouse drag
// never flings it, and it stops at its ends without bouncing (like Premiere's panels). Put it inside the view
// and set the view to  interactive: false  (a non-interactive view ignores the wheel; this handles it).
WheelHandler {
    readonly property Flickable view: parent && parent.parent instanceof Flickable ? parent.parent : null
    target: null
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    onWheel: (e) => {
        const v = view
        if (!v) return
        // pixelDelta (touchpads) when given, otherwise wheel steps of 120 = 3 lines of about 20 px
        const dy = e.pixelDelta.y !== 0 ? e.pixelDelta.y : e.angleDelta.y / 2
        const dx = e.pixelDelta.x !== 0 ? e.pixelDelta.x : e.angleDelta.x / 2
        const canY = v.contentHeight > v.height + 1, canX = v.contentWidth > v.width + 1
        if (canY && dy !== 0) {
            v.contentY = Math.max(v.originY, Math.min(v.originY + v.contentHeight - v.height, v.contentY - dy))
        } else if (canX && (dx !== 0 || dy !== 0)) {
            const d = dx !== 0 ? dx : dy   // a plain wheel scrolls a sideways-only list sideways
            v.contentX = Math.max(v.originX, Math.min(v.originX + v.contentWidth - v.width, v.contentX - d))
        }
    }
}

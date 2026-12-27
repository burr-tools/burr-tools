import QtQuick
import BurrTools.Ui

// Keeps what the keyboard is on in view of a Flickable: show(item) scrolls just
// far enough, down and across, and with `follow` it does so for whatever inside the Flickable
// takes the keyboard's focus. The mouse scrolls for itself: only Tab and the
// arrows move it. With `rowPrefix` it shows the whole row round the item: the
// nearest ancestor whose objectName begins so.
Item {
    id: root
    required property Flickable view
    property bool follow: false
    property string rowPrefix: ""
    visible: false

    function rowOf(item: Item): Item {
        if (rowPrefix !== "")
            for (let p = item; p !== null && p !== view.contentItem; p = p.parent)
                if (p.objectName.startsWith(rowPrefix))
                    return p
        return item
    }

    function inside(item: Item): bool {
        for (let p = item; p !== null; p = p.parent)
            if (p === view.contentItem)
                return true
        return false
    }

    function show(item: Item): void {
        const at = item.mapToItem(view.contentItem, 0, 0)
        // the view's margins are what its scroll bars cover at the ends
        view.contentY = moved(view.contentY, view.height - view.bottomMargin, view.contentHeight, at.y, item.height)
        view.contentX = moved(view.contentX, view.width - view.rightMargin, view.contentWidth, at.x, item.width)
    }

    // where a view of `size` at `from` goes to show start .. start + length
    function moved(from: real, size: real, whole: real, start: real, length: real): real {
        const margin = 4
        if (whole <= size)
            return from
        // what does not fit shows its beginning
        if (start - margin < from || length + 2 * margin > size)
            return Math.max(0, Math.min(whole - size, start - margin))
        if (start + length + margin > from + size)
            return Math.min(whole - size, start + length + margin - size)
        return from
    }

    Connections {
        target: root.Window
        enabled: root.follow
        function onActiveFocusItemChanged() {
            const item = root.Window.activeFocusItem
            if (item !== null && App.keyboardCues.navigating && root.inside(item))
                root.show(root.rowOf(item))
        }
    }
}

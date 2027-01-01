import QtQuick

// Scrolls a Flickable with the keyboard, for a view that has nothing inside
// to take the focus (text and key badges): press(key) moves it and says
// whether the key was one of its own. `ends`: Home and End too, which a text
// field keeps for its caret.
Item {
    id: root
    required property Flickable view
    readonly property real line: 40
    visible: false

    function press(key: int, ends: bool): bool {
        const page = Math.max(line, view.height - line)
        const last = Math.max(0, view.contentHeight - view.height)
        let to = view.contentY
        if (key === Qt.Key_Down)
            to += line
        else if (key === Qt.Key_Up)
            to -= line
        else if (key === Qt.Key_PageDown)
            to += page
        else if (key === Qt.Key_PageUp)
            to -= page
        else if (ends && key === Qt.Key_Home)
            to = 0
        else if (ends && key === Qt.Key_End)
            to = last
        else
            return false
        view.contentY = Math.max(0, Math.min(last, to))
        return true
    }
}

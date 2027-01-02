pragma ComponentBehavior: Bound

import QtQuick
import BurrTools.Ui

// C10 status bar, as wide as the window: status text (or a flash message),
// the colour of the voxel under the pointer, the cursor readout, and at the
// right end the log's counters -- how many entries of each category this
// session has, which stay, unlike the text -- and the button that opens the
// log above the bar (LogPanel).
// The legacy view toggles moved to the Display menu.
//
// Wireframe (each number marks its code below):
//
//   ┌────────────────────────────────────────────────────────────────────────────┐
//   │ ① Shape S1 has 512 voxels  ② Voxel ■ C3 #… │ ③ x y z │ ④ ▣12 ▣3 ▣0 ▣2 │ ⑤ │
//   └────────────────────────────────────────────────────────────────────────────┘
Rectangle {
    id: root
    height: Theme.statusBar
    color: Theme.panel

    /* the button that shows and hides the log, which the panel gives the keyboard back to */
    readonly property IconButton logButton: toggle

    // to assistive tech: a status bar named by its text without the markup,
    // its last message kept as the description, and each message announced
    // (a flash shows for 2.4 s only; Qt 6.8's announcement reaches screen
    // readers whatever has the focus)
    Accessible.role: Accessible.StatusBar
    Accessible.name: App.status.plainText
    Accessible.description: App.status.lastMessage
    Connections {
        target: App.status
        function onAnnounced(message: string) { root.Accessible.announce(message) }
    }

    Rectangle {
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 1
        color: Theme.line
    }

    Text { // ①
        objectName: "status.text"
        Accessible.ignored: true                   // the bar's name says it
        anchors { left: parent.left; leftMargin: 14; right: voxel.left; rightMargin: 14; verticalCenter: parent.verticalCenter }
        // the emphasised parts (shape id, counts) in text colour, the rest muted
        textFormat: Text.StyledText
        text: App.status.text.replace(/<b>/g, "<b><font color='" + Theme.text + "'>").replace(/<\/b>/g, "</font></b>")
        color: Theme.muted
        font.pixelSize: Math.round(Theme.statusBarFont)    // 11.5 at 12 (Qt < 6.12 truncates)
        elide: Text.ElideRight
    }
    Row { // ②
        id: voxel
        objectName: "status.voxel"
        // left of the cursor's text, which stays where it is when a cell is empty
        anchors { right: cursor.left; rightMargin: shown ? 14 : 0; verticalCenter: parent.verticalCenter }
        readonly property bool shown: App.status.voxelColourName !== ""
        visible: shown
        width: shown ? implicitWidth : 0
        spacing: 6
        // the voxel the pointer is on, not the cell the cursor names: in the
        // 3D view that is where a new voxel would go
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Voxel")
            color: Theme.muted
            font.pixelSize: Math.round(Theme.statusBarFont)
        }
        Rectangle {
            objectName: "status.voxel.swatch"
            anchors.verticalCenter: parent.verticalCenter
            width: 12
            height: 12
            radius: 3
            color: App.status.voxelColour
            border { width: 1; color: Theme.line2 }
            Accessible.ignored: true                 // the name beside it says it
        }
        Text {
            objectName: "status.voxel.name"
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("%1 · %2").arg(App.status.voxelColourName).arg(App.status.voxelColour.toString().toUpperCase())
            color: Theme.text
            font.pixelSize: Math.round(Theme.statusBarFont)
        }
    }
    Text { // ③
        id: cursor
        objectName: "status.cursor"
        anchors { right: log.left; rightMargin: 14; verticalCenter: parent.verticalCenter }
        text: App.status.cursorText
        color: Theme.muted
        font.pixelSize: Math.round(Theme.statusBarFont)    // 11.5 at 12 (Qt < 6.12 truncates)
    }

    Row {
        id: log
        objectName: "status.log"
        anchors { right: parent.right; rightMargin: 6; top: parent.top; topMargin: 1; bottom: parent.bottom }
        spacing: 2
        Accessible.role: Accessible.ToolBar
        Accessible.name: qsTr("Log")

        RovingFocus { id: logKeys }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: parent.height - 8
            color: Theme.line
        }
        Repeater { // ④
            model: App.log.categories
            delegate: LogChip {
                required name
                required countText
                required worst
                required property int index
                required property int key
                required iconName
                required property bool shown          // by the panel's filter
                objectName: "status.log." + index
                height: log.height
                filled: false
                roving: logKeys
                on: App.log.open && !App.log.allCategories && shown
                tip: on ? qsTr("%1: close the log").arg(name) : qsTr("%1: show them in the log").arg(name)
                onClicked: App.log.showCategory(key)
            }
        }
        IconButton { // ⑤
            id: toggle
            objectName: "status.log.toggle"
            height: log.height
            iconName: "console"
            iconSize: 16
            toggle: true
            on: App.log.open
            tip: App.log.open ? qsTr("Hide the log (%1)").arg(App.commands.shortcutText("view.log"))
                              : qsTr("Show the log (%1)").arg(App.commands.shortcutText("view.log"))
            onClicked: App.log.open = !App.log.open
        }
    }
}

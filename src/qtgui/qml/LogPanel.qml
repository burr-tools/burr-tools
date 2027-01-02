pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BurrTools.Ui

// The log: a console that opens from below, over the status bar (Ctrl+J, the
// bar's counters). A record of the session, read only: every edit, undo and
// redo, every solver run, every file read and written, every key and click
// with what it did, and every message and error (App.log). One line an
// entry, newest last; the list stays at its end as lines come until it is
// scrolled up. The selected line's details are beside the list.
//
// Wireframe (each number marks its code below):
//
//   ┌───────────────────────────────────────────────────────────────────┐
//   │ ① [search ] ② [All][▣ Entities 12][▣ Puzzle 3]... ③ [! 2]  ④ [c][i][×] │
//   ├──────────────────────────────────────────────┬────────────────────┤
//   │ ⑤ 12:03:44.512 ▣ S2: +3 voxels at …   Click  │ ⑦ S2: +3 voxels …  │
//   │   12:03:46.020 ▣ Ctrl+Z → no effect   (×2)   │   Time    12:03:44 │
//   │   12:03:51.733 ! Nothing to undo             │   Added   3 voxels │
//   │                                    ⑥ [v]     │   ...              │
//   └──────────────────────────────────────────────┴────────────────────┘
Rectangle {
    id: root
    objectName: "log"
    color: Theme.panel

    readonly property LogController log: App.log
    /* the roles' enum values, read once as ints: a compiled delegate compares
     * an int role with an enum as never equal (MovementsPanel) */
    readonly property int kWarning: LogController.Warning
    readonly property int kError: LogController.Error
    readonly property int kNothing: LogController.Nothing
    // every category's icon, by its number
    readonly property list<string> icons: ["rail-entities", "rail-puzzle", "rail-solver", "log-file", "log-input", "log-messages"]
    // a narrow window: the chips are icons and counts
    readonly property bool named: root.width >= 1080

    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Log")

    // made as it opens: it takes the keyboard
    Component.onCompleted: Qt.callLater(view.forceActiveFocus)

    // its keys before the window's shortcuts
    Keys.onShortcutOverride: (event) => {
        const find = event.key === Qt.Key_F && event.modifiers === Qt.ControlModifier
        event.accepted = find || (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier)
    }
    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) {
            root.log.escape()
            event.accepted = true
        } else if (event.key === Qt.Key_F && event.modifiers === Qt.ControlModifier) {
            search.forceActiveFocus(Qt.ShortcutFocusReason)
            search.selectAll()
            event.accepted = true
        }
    }

    Rectangle {
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 1
        color: Theme.line
    }

    Item {
        id: bar
        objectName: "log.toolbar"
        anchors { left: parent.left; right: parent.right; top: parent.top; topMargin: 1 }
        height: 36

        SearchField { // ①
            id: search
            objectName: "log.search"
            anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
            width: root.named ? 240 : 190
            implicitHeight: 26
            font.pixelSize: Theme.fontSecondary
            placeholderText: qsTr("Search the log")
            Accessible.name: placeholderText
            Accessible.description: qsTr("Every word has to be there; \"in quotes\" as written; -word leaves out")
            BtToolTip { shown: search.hovered; text: search.Accessible.description }
            text: root.log.search
            onTextEdited: root.log.search = search.text
            onTextChanged: if (search.text.length === 0) root.log.search = ""     // SearchField's Esc
            // on to the lines found
            Keys.onDownPressed: view.enter()
            Keys.onReturnPressed: view.enter()
            Keys.onEnterPressed: view.enter()
        }
        // cleared from outside (Esc in the list) the field follows
        Connections {
            target: root.log
            function onFilterChanged() {
                if (search.text !== root.log.search)
                    search.text = root.log.search
            }
        }

        RovingFocus { id: chipKeys }
        Row { // ②
            id: chips
            objectName: "log.categories"
            anchors { left: search.right; leftMargin: 10; verticalCenter: parent.verticalCenter }
            spacing: 4
            Accessible.role: Accessible.ToolBar
            Accessible.name: qsTr("Categories")
            LogChip {
                objectName: "log.category.all"
                iconName: "console"
                name: qsTr("All")
                named: true
                countText: "" + root.log.total
                filled: true
                on: root.log.allCategories
                roving: chipKeys
                tip: qsTr("Show every category")
                onClicked: root.log.pickCategory(-1, false)
            }
            Repeater {
                model: root.log.categories
                delegate: LogChip {
                    id: chip
                    required name
                    required countText
                    required worst
                    required property int index
                    required property int key
                    required iconName
                    required property bool shown
                    objectName: "log.category." + index
                    named: root.named
                    filled: true
                    on: shown && !root.log.allCategories
                    roving: chipKeys
                    tip: qsTr("%1 only; with Ctrl or Shift, beside the others").arg(name)
                    // the modifiers held come with the tap, not with clicked()
                    property bool adding: false
                    TapHandler {
                        acceptedModifiers: Qt.KeyboardModifierMask
                        gesturePolicy: TapHandler.DragThreshold
                        onPressedChanged: if (pressed) chip.adding = (point.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) !== 0
                    }
                    onClicked: {
                        root.log.pickCategory(chip.key, chip.adding)
                        chip.adding = false
                    }
                }
            }
        }
        LogChip { // ③
            objectName: "log.problems"
            anchors { left: chips.right; leftMargin: 10; verticalCenter: parent.verticalCenter }
            iconName: "alert-triangle"
            name: qsTr("Warnings and errors")
            countText: "" + (root.log.warnings + root.log.errors)
            worst: root.log.errors > 0 ? LogController.Error : root.log.warnings > 0 ? LogController.Warning : LogController.Info
            filled: true
            on: root.log.problemsOnly
            tip: qsTr("Warnings and errors only")
            onClicked: root.log.problemsOnly = !root.log.problemsOnly
        }

        Row { // ④
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            spacing: 2
            IconButton {
                objectName: "log.copy"
                iconName: "copy"
                tip: qsTr("Copy the lines shown, with their details")
                enabled: root.log.entries.count > 0
                onClicked: root.log.copyShown()
            }
            IconButton {
                objectName: "log.details.toggle"
                iconName: "panelR"
                toggle: true
                on: root.log.detailsShown
                tip: root.log.detailsShown ? qsTr("Hide the details") : qsTr("Show the details")
                onClicked: root.log.detailsShown = !root.log.detailsShown
            }
            IconButton {
                objectName: "log.close"
                iconName: "close"
                tip: qsTr("Close the log (%1)").arg(App.commands.shortcutText("view.log"))
                onClicked: root.log.open = false
            }
        }
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 1
            color: Theme.line
        }
    }

    TextMetrics {
        id: timeSize
        font.family: Theme.monoFamily
        font.pixelSize: Theme.fontMicro
        text: "00:00:00.000"
    }

    ListView { // ⑤
        id: view
        objectName: "log.list"
        anchors { left: parent.left; right: details.left; top: bar.bottom; bottom: parent.bottom }
        clip: true
        focus: true
        activeFocusOnTab: true
        reuseItems: true
        /* no rows made ahead of the view: they are made asynchronously, and a filter
         * that leaves fewer rows than the one being made has Qt warn (DelegateModel::cancel) */
        cacheBuffer: 0
        boundsBehavior: Flickable.StopAtBounds
        model: root.log.entries
        // the selection is the log's (selectedRow), told by the rows themselves: a
        // current index would be past the rows left for as long as a filter resets them
        currentIndex: -1
        ScrollBar.vertical: ScrollBar { id: scroll }
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Log entries")
        Accessible.description: root.log.selectedText

        // at its end, and staying there as lines come; the user's scrolling alone ends it
        property bool follow: true
        readonly property bool scrolledByHand: view.moving || scroll.pressed
        onContentYChanged: if (view.scrolledByHand) view.follow = view.atYEnd
        onScrolledByHandChanged: if (!view.scrolledByHand) view.follow = view.atYEnd
        function toEnd(): void {
            if (view.follow)
                view.positionViewAtEnd()
        }
        onCountChanged: Qt.callLater(view.toEnd)
        onHeightChanged: Qt.callLater(view.toEnd)
        Component.onCompleted: Qt.callLater(view.toEnd)

        function select(row: int): void {
            const to = Math.max(0, Math.min(view.count - 1, row))
            root.log.selectRow(to)
            view.positionViewAtIndex(to, ListView.Contain)
            view.follow = view.atYEnd
        }
        // from the search: the line selected, else the newest
        function enter(): void {
            view.forceActiveFocus(Qt.TabFocusReason)
            if (root.log.selectedRow < 0 && view.count > 0)
                view.select(view.count - 1)
        }
        function claims(event: KeyEvent): bool {
            if (event.matches(StandardKey.Copy))
                return true
            if ((event.modifiers & ~Qt.KeypadModifier) !== 0)
                return false
            switch (event.key) {
            case Qt.Key_Up: case Qt.Key_Down: case Qt.Key_PageUp: case Qt.Key_PageDown: case Qt.Key_Home: case Qt.Key_End:
                return true
            default:
                return false
            }
        }
        Keys.onShortcutOverride: (event) => event.accepted = view.claims(event)
        Keys.onPressed: (event) => {
            if (!view.claims(event)) {
                event.accepted = false
                return
            }
            event.accepted = true
            if (event.matches(StandardKey.Copy)) {
                root.log.copySelected()
                return
            }
            if (view.count === 0)
                return
            const page = Math.max(1, Math.floor(view.height / Theme.logRow) - 1)
            const at = root.log.selectedRow
            switch (event.key) {
            case Qt.Key_Up:       view.select(at < 0 ? view.count - 1 : at - 1); break
            case Qt.Key_Down:     view.select(at < 0 ? view.count - 1 : at + 1); break
            case Qt.Key_PageUp:   view.select(at < 0 ? view.count - 1 : at - page); break
            case Qt.Key_PageDown: view.select(at < 0 ? view.count - 1 : at + page); break
            case Qt.Key_Home:     view.select(0); break
            case Qt.Key_End:      view.select(view.count - 1); break
            }
        }

        delegate: Item {
            id: row
            required property int index
            required property string time
            required property int category
            required property int level
            required property string message
            required property string source
            required property int effect
            required property string effectText
            required property int repeat
            required property bool undone

            objectName: "log.row." + row.index
            width: view.width
            height: Theme.logRow
            readonly property bool selected: row.index === root.log.selectedRow
            readonly property bool failed: row.level === root.kError
            readonly property bool warned: row.level === root.kWarning

            Accessible.role: Accessible.ListItem
            Accessible.name: (row.failed ? qsTr("Error: ") : row.warned ? qsTr("Warning: ") : "") + row.message
                             + (row.effectText.length > 0 ? ", " + row.effectText : "") + (row.undone ? ", " + qsTr("undone") : "")
            Accessible.selectable: true
            Accessible.selected: row.selected
            Accessible.onPressAction: view.select(row.index)

            Rectangle {
                anchors.fill: parent
                color: row.selected ? Theme.accentSoft : row.failed ? Theme.dangerSoft : rowHover.hovered ? Theme.panel2 : "transparent"
            }
            Rectangle {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 1
                color: Theme.line
                opacity: 0.5
            }
            HoverHandler { id: rowHover }
            TapHandler {
                onTapped: {
                    view.forceActiveFocus(Qt.MouseFocusReason)
                    view.select(row.index)
                }
            }
            RowLayout {
                anchors { fill: parent; leftMargin: 10; rightMargin: 14 }
                spacing: 8
                Text {
                    Layout.preferredWidth: Math.ceil(timeSize.advanceWidth)
                    text: row.time
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font: timeSize.font
                    Accessible.ignored: true
                }
                Icon {
                    name: row.failed || row.warned ? "alert-triangle" : root.icons[row.category]
                    size: 14
                    color: row.failed ? Theme.dangerText : row.warned ? Theme.warn : Theme.muted
                }
                Text {
                    objectName: "message"
                    Layout.fillWidth: true
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: row.message
                    textFormat: Text.PlainText
                    color: row.undone ? Theme.muted : row.failed ? Theme.dangerText : Theme.text
                    font.pixelSize: Theme.fontSecondary
                    font.strikeout: row.undone
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    Accessible.ignored: true
                }
                Text {
                    objectName: "effect"
                    visible: row.effectText.length > 0
                    Layout.fillWidth: true
                    Layout.maximumWidth: Math.ceil(implicitWidth)
                    text: "→ " + row.effectText
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.pixelSize: Theme.fontSecondary
                    font.italic: row.effect === root.kNothing
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    Accessible.ignored: true
                }
                Chip {
                    visible: row.repeat > 1
                    kind: Chip.Weight
                    text: "×" + row.repeat
                }
                Item { Layout.fillWidth: true; Layout.preferredWidth: 0 }
                Text {
                    objectName: "source"
                    visible: row.source.length > 0
                    Layout.maximumWidth: Math.min(Math.ceil(implicitWidth), row.width * 0.3)
                    Layout.preferredWidth: Math.ceil(implicitWidth)
                    text: row.source
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.pixelSize: Theme.fontMicro
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    Accessible.ignored: true
                }
            }
        }

        // nothing passes the filter
        Column {
            parent: view
            anchors.centerIn: parent
            visible: view.count === 0
            spacing: 8
            Text {
                objectName: "log.empty"
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("No entry matches the search and the filters")
                textFormat: Text.PlainText
                color: Theme.muted
                font.pixelSize: Theme.fontBody
            }
            BtButton {
                objectName: "log.showall"
                anchors.horizontalCenter: parent.horizontalCenter
                small: true
                text: qsTr("Show everything")
                onClicked: {
                    root.log.search = ""
                    root.log.problemsOnly = false
                    root.log.pickCategory(-1, false)
                    view.forceActiveFocus()
                }
            }
        }
        // the keyboard's ring, on the list's edge
        Rectangle {
            parent: view
            anchors.fill: parent
            z: 3
            visible: view.activeFocus && App.keyboardCues.navigating
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
        }
    }
    IconButton { // ⑥
        objectName: "log.toend"
        visible: !view.follow && view.count > 0
        anchors { right: view.right; rightMargin: 18; bottom: view.bottom; bottomMargin: 8 }
        iconName: "chevron-down"
        on: true
        tip: qsTr("To the newest entry")
        onClicked: {
            view.follow = true
            view.toEnd()
            view.forceActiveFocus()
        }
    }

    Item { // ⑦
        id: details
        objectName: "log.details"
        anchors { right: parent.right; top: bar.bottom; bottom: parent.bottom }
        width: root.log.detailsShown ? Math.min(Theme.logDetails, root.width * 0.45) : 0
        visible: root.log.detailsShown

        Rectangle {
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
            width: 1
            color: Theme.line
        }
        Text {
            objectName: "log.details.none"
            anchors.centerIn: parent
            visible: !root.log.hasSelection
            width: parent.width - 32
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Select a line to see its details")
            textFormat: Text.PlainText
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
        }
        // the entry's words, selectable
        component Words: TextEdit {
            readOnly: true
            selectByMouse: true
            activeFocusOnPress: true
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            color: Theme.text
            selectionColor: Theme.accent
            selectedTextColor: Theme.onAccent
            font.pixelSize: Theme.fontSecondary
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        Flickable {
            id: detailsFlick
            objectName: "log.details.scroll"
            anchors { fill: parent; leftMargin: 1 }
            visible: root.log.hasSelection
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: detailsColumn.height + 16
            ScrollBar.vertical: ScrollBar {}
            Connections {
                target: root.log
                function onDetailsReset() { detailsFlick.contentY = 0 }
            }
            Column {
                id: detailsColumn
                x: 12
                y: 8
                width: detailsFlick.width - 26
                spacing: 6
                Item {
                    width: parent.width
                    height: Math.max(headline.height, copyOne.height)
                    Words {
                        id: headline
                        objectName: "log.details.text"
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - copyOne.width - 6
                        text: root.log.selectedText
                        font.weight: Font.DemiBold
                    }
                    IconButton {
                        id: copyOne
                        objectName: "log.details.copy"
                        anchors { right: parent.right; top: parent.top }
                        implicitWidth: 24
                        implicitHeight: 24
                        iconName: "copy"
                        iconSize: 15
                        tip: qsTr("Copy this entry with its details")
                        onClicked: root.log.copySelected()
                    }
                }
                Repeater {
                    model: root.log.details
                    delegate: Item {
                        id: line
                        required property int index
                        required property string name
                        required property string value
                        objectName: "log.details.line." + line.index
                        width: detailsColumn.width
                        height: Math.max(lineName.height, lineValue.height)
                        Text {
                            id: lineName
                            width: Math.round(parent.width * 0.34)
                            text: line.name
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            color: Theme.muted
                            font.pixelSize: Theme.fontSecondary
                        }
                        Words {
                            id: lineValue
                            anchors { left: lineName.right; leftMargin: 8; right: parent.right }
                            text: line.value
                        }
                    }
                }
            }
        }
    }
}

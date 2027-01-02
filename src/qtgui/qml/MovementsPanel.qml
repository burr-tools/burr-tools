pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BurrTools.Ui

// C19 §5 the Movements explorer: the lower part of the Solver's right card
// while it is open, under the solutions folded to two rows, for the selected
// solution (App.solver.movements), its disassembly stored or not. The tree's
// rows are states, each a move from its parent: the move first, then
// the pieces. Lines join a state to its moves as in a directory tree, in the
// accent along the stored disassembly's path, if there is one; a loop -- a move back to a
// state already in the tree -- is never expanded, its arrow at the right
// running back to that state. Picking a row moves the pieces there in the
// 3D view; hovering a move below the selected state draws its pieces solid
// and the rest as wireframe.
//
// Wireframe (each number marks its code below):
//
//   ├────────────────────────────────────────────┤
//   │ MOVEMENTS  Assembly #3                ① [×] │
//   │ ② [Analyze][Analyze all][Prune][Deepest] [Rate]
//   │   108 moves, feels like 273     (once rated)
//   │ ③ SOLUTION PATH  4 of 8 moves  24 states · │
//   │   ▓▓▓▓▓▓▓▓░░░░░░░░    (no stored one: said) │
//   ├────────────────────────────────────────────┤
//   │ ④ [v] Assembly #3  6 pieces        ◀──┐    │
//   │   ├─[v] +z 1 ■S5.2                    │    │
//   │   │  ├─[+] +z 3 ■S5.2 removed         │    │
//   │   │  └─ ·  −z 1 ■S5.2  ───────────────┘    │
//   │   └─[+] +x 1 ■S2                           │
//   ├────────────────────────────────────────────┤
//   │ ⑤ Step 1  S5.2 move +z 1.                  │
//   │   Found 2 moves and 1 loop                 │
//   └────────────────────────────────────────────┘
Item {
    id: root
    objectName: "solver.movements"

    readonly property MovementsController mv: App.solver.movements
    /* the row roles' enum values, read once as ints: a compiled delegate
     * compared an int role with MovementsController.Toggle as never equal */
    readonly property int kToggle: MovementsController.Toggle
    readonly property int kLeaf: MovementsController.Leaf
    readonly property int kRoot: MovementsController.Root
    readonly property int kRemoval: MovementsController.Removal
    readonly property int kLoop: MovementsController.Loop
    readonly property int kPart: MovementsController.Part
    /* a column of the tree: its markers' centres, an indent apart, the first
     * one's marker inside the selected row's frame. The indent narrows until
     * the deepest column fits, words and all, but no more than a path of as
     * many rows as show needs: a row is at most a column right of the one
     * above. A deeper tree (a burr's path is dozens of moves) is drawn as
     * wide as it is and goes sideways by itself: `shift` keeps the rows in
     * the middle of the view in the middle of the card, wherever it is
     * scrolled to. */
    readonly property real fullIndent: Math.round(Theme.movementRow * 0.75)
    readonly property real firstColumn: 6 + root.markerSize / 2
    readonly property real lastX: Math.max(root.firstColumn, tree.width - tree.lanesWidth - 120)
    readonly property real indent: Math.max(6, Math.min(root.fullIndent,
        Math.floor((root.lastX - root.firstColumn) / Math.max(1, Math.min(root.mv.maxColumn, root.mv.viewRows)))))
    readonly property real markerSize: Math.round(Theme.movementRow * 0.66)
    readonly property real laneGap: Math.round(Theme.movementRow * 0.3)
    readonly property real shiftTo: Math.round(Math.max(0, Math.min(
        root.firstColumn + root.mv.maxColumn * root.indent - root.lastX,
        root.firstColumn + root.mv.viewColumn * root.indent - (root.firstColumn + root.lastX) / 2)))
    property real shift: root.shiftTo
    Behavior on shift {
        enabled: Theme.durCollapse > 0
        SmoothedAnimation { duration: Theme.durCollapse; velocity: -1 }
    }
    // the part of the rows' lines that is drawn, a step at a time as they go sideways
    readonly property real linesStep: 100
    readonly property real linesFrom: Math.floor(root.shift / root.linesStep) * root.linesStep
    function columnX(column: int): real { return root.firstColumn + column * root.indent }
    /* A click on an action button leaves the keyboard in the tree, where its
     * keys (A, Shift+A, P) work: a button kept it, and P went to the 3D view
     * as Pan. A button Tab reached keeps it. */
    function treeFocusAfterClick(button: Item): void {
        if (!button.activeFocus)
            tree.forceActiveFocus()
    }
    // what the marker does, clicked or by assistive tech's toggle: open or shut a state, or analyze one
    function markerAction(key: int, marker: int): void {
        if (marker === root.kToggle)
            root.mv.toggle(key)
        else if (marker !== root.kLeaf)
            root.mv.analyzeNode(key)
    }
    /* closed from inside: the card gives the keyboard to the button that opens it */
    signal closed()
    function close() {
        // said first: closing destroys the panel
        root.closed()
        App.solver.closeExplorer()
    }
    function claimsKey(event: KeyEvent): bool {
        if ((event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) !== 0)
            return false
        switch (event.key) {
        case Qt.Key_Escape: case Qt.Key_Return: case Qt.Key_Enter: case Qt.Key_Left: case Qt.Key_Right:
        case Qt.Key_Up: case Qt.Key_Down: case Qt.Key_Home: case Qt.Key_End:
            return true
        case Qt.Key_A: case Qt.Key_P:
            return App.settings.singleKeyShortcuts
        default:
            return false
        }
    }
    // made as it opens: it takes the keyboard
    Component.onCompleted: Qt.callLater(tree.forceActiveFocus)

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            objectName: "solver.movements.header"
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 6
            Layout.topMargin: 4
            spacing: 8
            Text {
                objectName: "solver.movements.heading"
                text: qsTr("Movements")
                color: Theme.text
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
                Accessible.role: Accessible.Heading
                Accessible.name: text
            }
            Text {
                objectName: "solver.movements.title"
                Layout.fillWidth: true
                text: root.mv.title
                color: Theme.muted
                font.pixelSize: Theme.fontSecondary
                elide: Text.ElideRight
                textFormat: Text.PlainText
            }
            IconButton { // ①
                objectName: "solver.movements.close"
                iconName: "close"
                tip: qsTr("Close Movements (Esc)")
                onClicked: root.close()
            }
        }

        RowLayout { // ②
            id: actions
            objectName: "solver.movements.actions"
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 4
            spacing: 4
            /* the five fit the narrowest card: the space beside their words
             * is what it leaves (5 gaps, the spacer's two among them), up to a
             * button's usual 12 */
            readonly property real side: Math.max(5, Math.min(12, Math.floor((root.width - 12 - 5 * actions.spacing
                - analyzeButton.wordsWidth - allWords.implicitWidth - pruneButton.wordsWidth
                - deepestButton.wordsWidth - rateButton.wordsWidth) / 10)))
            Text { // measured only: the button's own words change to Stop
                id: allWords
                visible: false
                text: qsTr("Analyze all")
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
            }
            BtButton {
                id: analyzeButton
                objectName: "solver.movements.analyze"
                small: true
                side: actions.side
                minWidth: 0
                primary: true
                text: qsTr("Analyze")
                enabled: root.mv.canAnalyze
                Accessible.description: qsTr("Find every move from the selected state (A)")
                BtToolTip { shown: analyzeButton.hovered || analyzeButton.visualFocus; text: analyzeButton.Accessible.description }
                focusPolicy: Qt.TabFocus
                onClicked: {
                    root.mv.analyze()
                    root.treeFocusAfterClick(analyzeButton)
                }
            }
            BtButton {
                id: allButton
                objectName: "solver.movements.all"
                small: true
                side: actions.side
                // Stop as wide as Analyze all: the others stay where they are
                minWidth: allWords.implicitWidth + 2 * actions.side
                text: root.mv.busy ? qsTr("Stop") : qsTr("Analyze all")
                enabled: root.mv.canAnalyzeAll
                Accessible.description: root.mv.busy ? qsTr("Stop analyzing (Shift+A)")
                                                     : qsTr("Keep analyzing from the selected state until each group has something that comes off, and then its parts; again to go on past that (Shift+A)")
                BtToolTip { shown: allButton.hovered || allButton.visualFocus; text: allButton.Accessible.description }
                focusPolicy: Qt.TabFocus
                onClicked: {
                    root.mv.analyzeAll()
                    root.treeFocusAfterClick(allButton)
                }
            }
            BtButton {
                id: pruneButton
                objectName: "solver.movements.prune"
                small: true
                side: actions.side
                minWidth: 0
                text: qsTr("Prune")
                enabled: root.mv.canPrune
                Accessible.description: qsTr("Keep only the moves on the path from the assembly to the selected state (P)")
                BtToolTip { shown: pruneButton.hovered || pruneButton.visualFocus; text: pruneButton.Accessible.description }
                focusPolicy: Qt.TabFocus
                onClicked: {
                    root.mv.prune()
                    root.treeFocusAfterClick(pruneButton)
                }
            }
            BtButton {
                id: deepestButton
                objectName: "solver.movements.deepest"
                small: true
                side: actions.side
                minWidth: 0
                text: qsTr("Deepest")
                enabled: root.mv.canDeepest
                Accessible.description: qsTr("Keep the solution's path, or without one the longest path without loops, and the moves beside it (Shift+P)")
                BtToolTip { shown: deepestButton.hovered || deepestButton.visualFocus; text: deepestButton.Accessible.description }
                focusPolicy: Qt.TabFocus
                onClicked: {
                    root.mv.deepest()
                    root.treeFocusAfterClick(deepestButton)
                }
            }
            Item { Layout.fillWidth: true }
            BtButton {
                id: rateButton
                objectName: "solver.movements.rate"
                small: true
                side: actions.side
                minWidth: 0
                text: qsTr("Rate")
                enabled: root.mv.canRate
                Accessible.description: qsTr("How hard is it to take apart? Looks at the moves and the wrong ways, for up to 20 seconds")
                BtToolTip { shown: rateButton.hovered || rateButton.visualFocus; text: rateButton.Accessible.description }
                focusPolicy: Qt.TabFocus
                onClicked: {
                    root.mv.rate()
                    root.treeFocusAfterClick(rateButton)
                }
            }
        }

        Text { // what Rate said
            id: rating
            objectName: "solver.movements.rating"
            visible: text.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.bottomMargin: 6
            text: root.mv.ratingText
            color: Theme.text
            font.pixelSize: Theme.fontSecondary
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            Accessible.role: Accessible.StaticText
            Accessible.name: text
            Accessible.description: root.mv.ratingDetail
            HoverHandler { id: ratingHover }
            BtToolTip { shown: ratingHover.hovered; text: root.mv.ratingDetail }
        }

        Item { // ③
            id: meter
            objectName: "solver.movements.meter"
            // no tree yet (its turns prepared): nothing to measure
            visible: root.mv.active
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            implicitHeight: meterWords.implicitHeight + (countsFit ? 0 : meterCounts.implicitHeight + 2) + 11
            // the counts at the right of the row when it has room, on a line of their own when not
            readonly property bool countsFit: meterLabel.implicitWidth + (meterFound.visible ? meterFound.implicitWidth + 6 : 0)
                                              + 12 + meterCounts.implicitWidth <= meter.width
            readonly property bool hasPath: root.mv.pathTotal > 0
            Accessible.role: hasPath ? Accessible.ProgressBar : Accessible.StaticText
            Accessible.name: hasPath ? qsTr("Solution path: %1 of %2 moves found").arg(root.mv.pathFound).arg(root.mv.pathTotal)
                                     : qsTr("No disassembly stored: the tree has no path to follow")
            RowLayout {
                id: meterWords
                anchors { left: parent.left; right: parent.right; top: parent.top }
                spacing: 6
                Text {
                    id: meterLabel
                    objectName: "solver.movements.meter.label"
                    text: meter.hasPath ? qsTr("SOLUTION PATH") : qsTr("NO DISASSEMBLY STORED")
                    color: Theme.muted
                    font.pixelSize: Theme.fontMicro
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.4
                    textFormat: Text.PlainText
                    Accessible.ignored: true
                }
                Text {
                    id: meterFound
                    objectName: "solver.movements.meter.found"
                    visible: meter.hasPath
                    text: qsTr("%1 of %2 moves").arg(root.mv.pathFound).arg(root.mv.pathTotal)
                    color: Theme.accent
                    font.pixelSize: Theme.fontMicro
                    font.weight: Font.Bold
                    textFormat: Text.PlainText
                    Accessible.ignored: true
                }
                Item { Layout.fillWidth: true }
            }
            Text {
                id: meterCounts
                objectName: "solver.movements.meter.counts"
                anchors.right: parent.right
                y: meter.countsFit ? 0 : meterWords.implicitHeight + 2
                width: Math.min(implicitWidth, parent.width)
                text: root.mv.countsText
                color: Theme.muted
                font.pixelSize: Theme.fontMicro
                elide: Text.ElideLeft
                textFormat: Text.PlainText
                Accessible.ignored: true
            }
            Rectangle {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: 2 }
                visible: meter.hasPath
                height: 3
                radius: 1.5
                color: Theme.panel2
                Rectangle {
                    height: parent.height
                    radius: parent.radius
                    width: root.mv.pathTotal > 0 ? parent.width * root.mv.pathFound / root.mv.pathTotal : 0
                    color: Theme.accent
                }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.topMargin: 4; implicitHeight: 1; color: Theme.line }

        ListView { // ④
            id: tree
            objectName: "solver.movements.tree"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            focus: true
            activeFocusOnTab: true
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.mv.rows
            currentIndex: root.mv.selectedRow
            highlightFollowsCurrentItem: false
            ScrollBar.vertical: ScrollBar {}
            Accessible.role: Accessible.Tree
            Accessible.name: qsTr("Movements of %1").arg(root.mv.title)
            Accessible.description: root.mv.selectedSentence
            // the space at the right the loops' arrows take
            readonly property real lanesWidth: root.mv.lanes > 0 ? 6 + root.mv.lanes * root.laneGap : 0
            readonly property bool ring: tree.activeFocus && App.keyboardCues.navigating
            // the rows shown: which column is in the middle follows (root.shift)
            function sayView(scrolled: bool): void {
                root.mv.setView((tree.contentY - tree.originY) / Theme.movementRow, tree.height / Theme.movementRow, scrolled)
            }
            /* rows going by under the pointer are not hovered: each would draw
             * the 3D view again. The one it rests on is, when they stand still. */
            property bool scrolling: false
            property bool showingRow: false      // moved to show the selected row, not by hand
            Timer {
                id: scrollEnd
                interval: 150
                onTriggered: tree.scrolling = false
            }
            onContentYChanged: {
                tree.sayView(!tree.showingRow)
                tree.scrolling = true
                scrollEnd.restart()
            }
            onOriginYChanged: tree.sayView(false)
            onHeightChanged: tree.sayView(false)
            Component.onCompleted: tree.sayView(false)

            Connections {
                target: root.mv
                function onSelectionChanged() {
                    if (root.mv.selectedRow < 0)
                        return
                    tree.showingRow = true
                    tree.positionViewAtIndex(root.mv.selectedRow, ListView.Contain)
                    tree.showingRow = false
                }
            }
            // the tree's keys before the window's shortcuts (Esc, the arrows, A and P)
            Keys.onShortcutOverride: (event) => event.accepted = root.claimsKey(event)
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Escape) {
                    root.close()
                    event.accepted = true
                    return
                }
                if (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
                    return
                event.accepted = root.mv.key(event.key, (event.modifiers & Qt.ShiftModifier) !== 0)
            }
            Rectangle {
                // the keyboard's ring, on the list's edge (the view's, not its content's)
                parent: tree
                anchors.fill: parent
                z: 3
                visible: tree.ring
                color: "transparent"
                border.width: 2
                border.color: Theme.accent
            }

            /* the lit loop's arrow when more loops show than lanes: one arrow in
             * the last lane, drawn over the rows (a child of the content, so it
             * scrolls with them; every row is Theme.movementRow high) */
            Item {
                id: litArrow
                readonly property list<int> rows: root.mv.litArrow
                visible: litArrow.rows.length === 2
                z: 2
                width: tree.width
                readonly property real h: Theme.movementRow
                readonly property real fromY: (litArrow.rows.length === 2 ? litArrow.rows[0] : 0) * litArrow.h + Math.round(litArrow.h / 2)
                readonly property real toY: (litArrow.rows.length === 2 ? litArrow.rows[1] : 0) * litArrow.h + Math.round(litArrow.h / 2)
                readonly property real lx: tree.width - tree.lanesWidth + 4 + (root.mv.lanes - 1) * root.laneGap
                readonly property real armX: tree.width - tree.lanesWidth - 2
                Rectangle {
                    x: litArrow.lx - 1
                    y: Math.min(litArrow.fromY, litArrow.toY) - 1
                    width: 2
                    height: Math.abs(litArrow.toY - litArrow.fromY) + 2
                    color: Theme.accent
                }
                Repeater {
                    model: [litArrow.fromY, litArrow.toY]
                    delegate: Rectangle {
                        required property real modelData
                        x: litArrow.armX
                        y: modelData - 1
                        width: litArrow.lx - litArrow.armX + 1
                        height: 2
                        color: Theme.accent
                    }
                }
                Item {
                    x: litArrow.armX
                    y: litArrow.toY
                    Rectangle { width: 6; height: 2; color: Theme.accent; transformOrigin: Item.Left; rotation: -40 }
                    Rectangle { width: 6; height: 2; color: Theme.accent; transformOrigin: Item.Left; rotation: 40; y: -2 }
                }
            }

            delegate: Item {
                id: row
                required property int index
                required property int key
                required property int level
                required property int column
                required property int kind
                required property int marker
                required property bool expanded
                required property bool onPath
                required property string moveText
                required property int turn
                required property list<string> chipTexts
                required property list<color> chipColors
                required property string tag
                required property string name
                required property list<int> lines
                required property list<int> loops

                objectName: "solver.movements.row." + row.index
                width: tree.width
                height: Theme.movementRow
                readonly property bool selected: row.key === root.mv.selected
                readonly property real markerX: root.columnX(row.column)      // on the strip
                readonly property bool lit: rowHover.hovered && !tree.scrolling
                onLitChanged: {
                    if (row.lit)
                        root.mv.hovered = row.key
                    else if (root.mv.hovered === row.key)
                        root.mv.hovered = -1
                }
                // another row's now, under a pointer that rests
                onKeyChanged: {
                    if (row.lit)
                        root.mv.hovered = row.key
                }
                readonly property real middle: Math.round(row.height / 2)

                Accessible.role: Accessible.TreeItem
                Accessible.name: row.name
                Accessible.selectable: true
                Accessible.selected: row.selected
                // the marker's tooltip, and its action: the marker itself is not a control of its own;
                // the open state in words, as Accessible.expandable and .expanded are Qt 6.12's
                // (CI builds with 6.8, see AccordionSection)
                Accessible.description: row.marker === root.kLeaf ? ""
                                      : row.marker === root.kToggle ? (row.expanded ? qsTr("Expanded. Right or Left opens or shuts it")
                                                                                    : qsTr("Collapsed. Right or Left opens or shuts it"))
                                      : qsTr("Not analyzed yet: Right finds the moves from here")
                Accessible.onPressAction: root.mv.select(row.key)
                Accessible.onToggleAction: root.markerAction(row.key, row.marker)

                Rectangle {
                    objectName: "solver.movements.row." + row.index + ".back"
                    anchors { fill: parent; leftMargin: 2; rightMargin: tree.lanesWidth + 4 }
                    radius: Theme.radiusChip
                    color: row.selected ? Theme.accentSoft : row.lit ? Theme.panel2 : "transparent"
                    border.width: row.selected ? 1 : 0
                    border.color: Theme.accent
                }
                HoverHandler { id: rowHover }
                TapHandler {
                    // a tap on the marker is the marker's only: it opens or
                    // analyzes, and leaves the selection, the scene and the
                    // player as they are
                    function onMarker(p: point): bool {
                        return markerBox.visible && markerBox.contains(markerBox.mapFromItem(row, p.x, p.y))
                    }
                    onTapped: (point) => {
                        if (onMarker(point.position))
                            return
                        root.mv.select(row.key)
                        tree.forceActiveFocus()
                    }
                    onDoubleTapped: (point) => {
                        if (row.kind === root.kLoop && !onMarker(point.position))
                            root.mv.jump(row.key)
                    }
                }

                // what is as wide as the tree: the lines, the marker and the words, sideways together
                Item {
                    x: -root.shift
                    height: row.height
                    MoveLines {
                        height: row.height
                        lines: row.lines
                        seenFrom: root.linesFrom
                        seenTo: root.linesFrom + tree.width + root.linesStep
                        first: root.firstColumn
                        gap: root.indent
                        color: Theme.line2
                        pathColor: Theme.accent
                    }

                    // the marker: a toggle, a button that analyzes, or a dot
                    Rectangle {
                        id: markerBox
                        objectName: "solver.movements.row." + row.index + ".marker"
                        visible: row.marker !== root.kLeaf
                        x: row.markerX - width / 2
                        y: row.middle - height / 2
                        width: root.markerSize
                        height: root.markerSize
                        radius: Theme.radiusChip / 2
                        color: markerTap.hovered ? Theme.accent : Theme.panel
                        border.width: 1.5
                        border.color: markerTap.hovered ? Theme.accent : row.onPath ? Theme.accent : Theme.muted
                        Accessible.ignored: true      // the row says it and does it (toggle action)
                        Icon {
                            objectName: "solver.movements.row." + row.index + ".marker.icon"
                            anchors.centerIn: parent
                            size: parent.width - 4
                            name: row.marker === root.kToggle ? "chevD" : "plus"
                            color: markerTap.hovered ? Theme.onAccent : row.onPath ? Theme.accent : Theme.text
                            rotation: row.marker === root.kToggle && !row.expanded ? -90 : 0
                        }
                        HoverHandler { id: markerTap; cursorShape: Qt.PointingHandCursor }
                        TapHandler {
                            onTapped: {
                                root.markerAction(row.key, row.marker)
                                tree.forceActiveFocus()
                            }
                        }
                        BtToolTip {
                            shown: markerTap.hovered
                            text: row.marker === root.kToggle ? (row.expanded ? qsTr("Collapse") : qsTr("Expand"))
                                                                            : qsTr("Not analyzed yet: find the moves from here")
                        }
                    }
                    Rectangle {
                        objectName: "solver.movements.row." + row.index + ".dot"
                        visible: row.marker === root.kLeaf
                        x: row.markerX - width / 2
                        y: row.middle - height / 2
                        width: Math.round(root.markerSize / 2)
                        height: width
                        radius: width / 2
                        color: row.onPath ? Theme.accent : Theme.line2
                    }

                    // the move, then the pieces
                    Row {
                        x: row.markerX + root.markerSize / 2 + 5
                        height: row.height
                        spacing: 5
                        // a turn's arrow: the bundled fonts have no ↺ ↻
                        Icon {
                            objectName: "solver.movements.row." + row.index + ".turn"
                            visible: row.turn !== MovementsController.NoTurn
                            anchors.verticalCenter: parent.verticalCenter
                            name: row.turn === MovementsController.Clockwise ? "turn-cw" : "turn-ccw"
                            size: 14
                            color: Theme.text
                        }
                        Text {
                            objectName: "solver.movements.row." + row.index + ".move"
                            anchors.verticalCenter: parent.verticalCenter
                            text: row.moveText
                            color: Theme.text
                            font.pixelSize: row.kind === root.kRoot ? Theme.fontBody : Theme.fontSecondary
                            font.family: row.kind === root.kRoot || row.kind === root.kPart
                                         ? Qt.application.font.family : Theme.monoFamily
                            font.weight: row.kind === root.kPart ? Font.Normal : Font.Bold
                            textFormat: Text.PlainText
                            Accessible.ignored: true
                        }
                        Repeater {
                            model: row.chipTexts.length
                            delegate: Row {
                                id: chip
                                required property int index
                                objectName: "solver.movements.row." + row.index + ".chip." + chip.index
                                // the row's middle (a Repeater's delegate has no parent while it is made)
                                y: (row.height - chip.height) / 2
                                spacing: 3
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 9
                                    height: 9
                                    radius: 2
                                    // none for a moment as the row is reused for a move of fewer pieces
                                    color: row.chipColors[chip.index] ?? "transparent"
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: row.chipTexts[chip.index]
                                    color: Theme.text
                                    font.pixelSize: Theme.fontSecondary
                                    font.weight: Font.DemiBold
                                    textFormat: Text.PlainText
                                    Accessible.ignored: true
                                }
                            }
                        }
                        Text {
                            objectName: "solver.movements.row." + row.index + ".tag"
                            visible: row.tag.length > 0
                            anchors.verticalCenter: parent.verticalCenter
                            text: row.tag
                            color: Theme.muted
                            font.pixelSize: Theme.fontMicro
                            font.weight: row.kind === root.kRemoval ? Font.Bold : Font.Normal
                            textFormat: Text.PlainText
                            Accessible.ignored: true
                        }
                    }
                }

                // the loops' arrows, in lanes at the right, the words ending there: faint until lit
                Rectangle {
                    visible: root.mv.lanes > 0
                    x: row.width - tree.lanesWidth - 3
                    y: 1
                    width: tree.lanesWidth + 3
                    height: row.height - 2
                    color: Theme.panel
                }
                MoveLines {
                    x: row.width - tree.lanesWidth - 2
                    height: row.height
                    loops: row.loops
                    first: 6
                    gap: root.laneGap
                    pathColor: Theme.accent
                    litLoop: root.mv.litLoop
                }
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }

        Column { // ⑤
            objectName: "solver.movements.footer"
            Layout.fillWidth: true
            Layout.margins: 10
            Layout.leftMargin: 12
            spacing: 3
            Text {
                objectName: "solver.movements.footer.state"
                visible: root.mv.active
                width: parent.width
                text: Theme.minimal ? root.mv.selectedLabel
                                    : qsTr("%1 · %2").arg(root.mv.selectedLabel).arg(root.mv.selectedSentence)
                color: Theme.text
                font.pixelSize: Theme.fontSecondary
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                textFormat: Text.PlainText
            }
            Text {
                objectName: "solver.movements.footer.note"
                width: parent.width
                visible: text.length > 0
                text: root.mv.note
                color: Theme.accent
                font.pixelSize: Theme.fontSecondary
                font.weight: Font.Medium
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
            }
        }
    }
}

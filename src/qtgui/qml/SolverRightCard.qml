pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BurrTools.Ui

// C20 Solver right card: browse and manage the results, and explore one's
// movements. The player floats over the 3D view (SolverPlayer), the piece
// display ends the left card. The state is SolverController's (App.solver),
// the rules btui::solver's.
//
// Wireframe (each number marks its code below):
//
//   ┌──────────────────────────────────────────┐
//   │ Solutions (5)            ①[List|Slider][◨]│
//   ├──────────────────────────────────────────┤
//   │ ②[Manage ⌄]   [Movements]   [Export STL] │   Movements: the selected solution's
//   ├──────────────────────────────────────────┤
//   │ ③#   LEVEL       MOVES ▼     PCS   DA    │   the headers sort, again reverses
//   │ ④ 3  8.2.1       [███ 11]     6    ✓     │   rows, the height left; the
//   │   1  5.1.1       [██  7 ]     6    ✓     │   selected one ringed
//   │ ⑤5 solutions · ↑↓ solution · ←→ move ...  │
//   │ ⑥ Solution 3  of 5                        │   (Slider view instead of ③–⑤)
//   │   [‹]  ──────●────────  [›]               │
//   │   Sort by [Number|Level|Moves ▼|Pieces]   │   by the slider
//   │   [#3][Level][Moves][Pieces][DA][3/5]     │
//   │ ⑦ No results yet  Press Start ...         │   (no rows: what to do)
//   ├──────────────────────────────────────────┤
//   │ ⑧ Movements  Assembly #3            [×]  │   while open: the rows fold to two
//   │   [Analyze] [Analyze all] [Prune] ...    │   (the Slider view to its slider),
//   │   the tree (MovementsPanel)              │   the tree takes the rest
//   └──────────────────────────────────────────┘
//    ⑨ above ②, while a large file is read:
//      Reading the file…  [█████░░░░░]  37 %
Card {
    id: root
    objectName: "solver.right"
    title: qsTr("Solutions")
    collapseIcon: "panelR"
    collapseObjectName: "solver.right.collapse"
    onCollapseClicked: App.layout.rightCollapsed = true

    // Manage ▸ Remove: Main asks before (PR-32), then App.solver.removeSolutions
    signal removeRequested(int kind)
    signal exportRequested()

    readonly property bool listView: App.solver.view === "list"
    readonly property bool movementsOpen: App.solver.explorer === "movements"
    // density.md §1: Solver sections 9 x 12, Minimal 7 x 10
    readonly property real pad: Theme.solverSectionH
    readonly property real vpad: Theme.solverSectionV
    readonly property list<string> daWords: [ qsTr("stored"), qsTr("level only"), qsTr("cannot be disassembled"), qsTr("not checked") ]
    // the Disassembly tile's shorter words (C20)
    readonly property list<string> daTileWords: [ qsTr("stored"), qsTr("level only"), qsTr("none exists"), qsTr("not checked") ]
    readonly property list<string> keyWords: [ qsTr("Number"), qsTr("Level"), qsTr("Moves"), qsTr("Pieces") ]
    readonly property string keysHelp: qsTr("↑↓ solution · ←→ move · Space play")
    readonly property real flexWidth: list.width - Theme.solverColNumber - Theme.solverColMoves - Theme.solverColPieces - Theme.solverColDa

    // the list and the slider share one key map with the player's seekbar (overview/04 §8)
    function solverKey(context: string, event: KeyEvent): void {
        if ((event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) && context === "list") {
            if (App.solver.canManage)
                root.removeRequested(0)
            event.accepted = true
            return
        }
        event.accepted = App.solver.key(context, event.key, (event.modifiers & Qt.ShiftModifier) !== 0)
        // a selection the keys made is brought into view; one the solver moved is not
        if (event.accepted && context === "list" && App.solver.selectedRow >= 0)
            list.positionViewAtIndex(App.solver.selectedRow, ListView.Contain)
    }

    // the map's keys are this control's while it has the focus, before any
    // window shortcut (the layer keys, Space) takes them; Esc only while it
    // has something to pause, else the window's Esc ladder has it
    function claimsKey(event: KeyEvent): bool {
        if ((event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) !== 0)
            return false
        switch (event.key) {
        case Qt.Key_Space: case Qt.Key_Return: case Qt.Key_Enter: case Qt.Key_Left: case Qt.Key_Right:
        case Qt.Key_Up: case Qt.Key_Down: case Qt.Key_Home: case Qt.Key_End: case Qt.Key_PageUp:
        case Qt.Key_PageDown: case Qt.Key_Delete: case Qt.Key_Backspace:
            return true
        case Qt.Key_Escape:
            return App.solver.playing
        default:
            return false
        }
    }

    // Movements closed from inside: the keyboard back to its button
    function focusMovements(): void {
        // greyed out meanwhile (a search started): the list takes it
        if (!movementsButton.enabled) {
            root.focusList()
            return
        }
        movementsButton.forceActiveFocus(App.keyboardCues.navigating ? Qt.TabFocusReason : Qt.OtherFocusReason)
    }
    // a control that hides or disables under the keyboard hands it to the list
    function focusList(): void {
        if (list.visible)
            list.forceActiveFocus(App.keyboardCues.navigating ? Qt.TabFocusReason : Qt.OtherFocusReason)
    }
    // to Manage, the analysis's Stop while one runs; the list when it cannot take it
    function focusManage(): void {
        if (manageButton.enabled && manageButton.visible)
            manageButton.forceActiveFocus(App.keyboardCues.navigating ? Qt.TabFocusReason : Qt.OtherFocusReason)
        else
            focusList()
    }
    // from Analyse disassembly: hidden, to the list; greyed out, to Manage
    function focusAfterAnalyse(hidden: bool): void {
        if (hidden)
            focusList()
        else
            focusManage()
    }

    // a tile of the Slider view (C20): name over value, the value's tooltip when cut
    component Tile: Rectangle {
        id: tile
        property string name
        property string value
        property string tip                    // more than the value says; else the value when cut short
        implicitHeight: Theme.listRow + 10
        radius: Theme.radiusControl
        color: Theme.panel2
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("%1: %2").arg(name).arg(value)
        Accessible.description: tip
        Column {
            anchors { fill: parent; margins: 6 }
            Text {
                text: tile.name
                color: Theme.muted
                font.pixelSize: Theme.fontMicro
                textFormat: Text.PlainText
                Accessible.ignored: true
            }
            Text {
                id: tileValue
                width: parent.width
                text: tile.value
                color: Theme.text
                font.pixelSize: Theme.fontSecondary
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                textFormat: Text.PlainText
                Accessible.ignored: true
            }
        }
        HoverHandler { id: tileHover }
        BtToolTip {
            shown: tileHover.hovered && (tile.tip !== "" || tileValue.truncated)
            text: tile.tip !== "" ? tile.value + "\n" + tile.tip : tile.value
        }
    }

    // a Manage row that is not a Remove item: no preview, by hover or by keys
    component ManageRow: CheckRow {
        width: parent ? parent.width : implicitWidth
        implicitHeight: Theme.listRow - 4
        onHoveredChanged: if (hovered) App.solver.previewRemove = -1
        onActiveFocusChanged: if (activeFocus) App.solver.previewRemove = -1
    }

    headerExtras: [
        Chip {
            objectName: "solver.count"
            kind: Chip.Count
            text: String(App.solver.shownCount)
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        }
    ]
    headerActions: [
        Segmented { // ①
            objectName: "solver.view"
            options: [ { value: "list", label: qsTr("List") }, { value: "slider", label: qsTr("Slider") } ]
            value: App.solver.view
            Accessible.name: qsTr("Show the solutions as")
            Accessible.description: root.listView ? qsTr("All solutions at a glance") : qsTr("One solution at a time with a slider")
            onActivated: (v) => App.solver.view = v
        }
    ]

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- a large file being read, its solutions coming in: how far --------------------
        RowLayout { // ⑨
            objectName: "solver.loading"
            visible: App.document.reading
            Layout.fillWidth: true
            Layout.leftMargin: root.pad
            Layout.rightMargin: root.pad
            Layout.topMargin: root.vpad
            spacing: 10
            // the words at their width, the bar the rest
            Text {
                objectName: "solver.loading.text"
                text: qsTr("Reading the file…")
                color: Theme.muted
                font.pixelSize: Theme.fontSecondary
                textFormat: Text.PlainText
                Accessible.ignored: true
            }
            ProgressBar {
                id: loadBar
                objectName: "solver.loading.bar"
                // standard input does not say how much there is
                visible: App.document.loadProgress >= 0
                Layout.fillWidth: true
                Layout.minimumWidth: 60
                Layout.preferredHeight: 8
                from: 0
                to: 1
                value: Math.max(0, App.document.loadProgress)
                Accessible.name: qsTr("Reading the file")
                Accessible.description: App.document.loadProgressText
                // as the search's bar (SolverLeftCard)
                background: Rectangle {
                    radius: 4
                    color: Theme.panel2
                    border.width: 1
                    border.color: Theme.controlLine
                }
                contentItem: Item {
                    Rectangle {
                        objectName: "solver.loading.fill"
                        width: loadBar.visualPosition * parent.width
                        height: parent.height
                        radius: 4
                        color: Theme.accent
                    }
                }
            }
            Text {
                objectName: "solver.loading.pct"
                visible: loadBar.visible
                Layout.preferredWidth: 40
                horizontalAlignment: Text.AlignRight
                text: App.document.loadProgressText
                color: Theme.text
                font.pixelSize: Theme.fontSecondary
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
                Accessible.ignored: true
            }
        }

        // --- Manage, Movements, Export -----------------------------------------------------
        RowLayout { // ②
            objectName: "solver.act"
            Layout.fillWidth: true
            Layout.leftMargin: root.pad
            Layout.rightMargin: root.pad
            Layout.topMargin: root.vpad
            Layout.bottomMargin: root.vpad
            spacing: 6
            BtButton {
                id: manageButton
                objectName: "solver.act.manage"
                Layout.fillWidth: true
                small: true
                // while an analysis runs, the way to stop it (as the Run row's Stop)
                text: App.solver.analysing ? App.solver.analysingText : qsTr("Manage")
                enabled: App.solver.canManage || (App.solver.analysing && App.solver.canStop)
                Accessible.name: App.solver.analysing ? qsTr("Stop the analysis") : qsTr("Manage solutions")
                BtToolTip {
                    shown: !App.solver.analysing && !manageMenu.visible && (manageButton.hovered || manageButton.visualFocus)
                    text: qsTr("Manage solutions")
                }
                onClicked: {
                    if (App.solver.analysing)
                        App.solver.stop()
                    else
                        manageMenu.open()
                }
                rightPadding: 26
                Icon {
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    visible: !App.solver.analysing || App.solver.canStop
                    name: App.solver.analysing ? "close" : "chevD"
                    size: 12
                }

                Popup {
                    id: manageMenu
                    objectName: "solver.manage"
                    y: manageButton.height + 4
                    /* its longest item and its legacy abbreviation side by side: wider
                     * than the card, so it opens leftwards from the button's right edge,
                     * over the view, and never past the window's edge */
                    x: manageButton.width - width
                    margins: 4
                    width: 390
                    padding: 4
                    focus: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    background: Rectangle {
                        color: Theme.panel
                        border.color: Theme.line2
                        radius: Theme.radiusPopup
                    }
                    onClosed: {
                        App.solver.previewRemove = -1
                        manageButton.forceActiveFocus(App.keyboardCues.navigating ? Qt.TabFocusReason : Qt.MouseFocusReason)
                    }
                    onOpened: {
                        const first = manageItems.itemAt(0)
                        if (first !== null)
                            first.forceActiveFocus(App.keyboardCues.navigating ? Qt.TabFocusReason : Qt.MouseFocusReason)
                    }
                    contentItem: Column {
                        Keys.onUpPressed: (manageMenu.contentItem.Window.activeFocusItem as Item).nextItemInFocusChain(false).forceActiveFocus(Qt.TabFocusReason)
                        Keys.onDownPressed: (manageMenu.contentItem.Window.activeFocusItem as Item).nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)
                        Text {
                            leftPadding: 8; topPadding: 4; bottomPadding: 2
                            text: qsTr("Remove assemblies")
                            color: Theme.muted
                            font.pixelSize: Theme.fontMicro
                            font.weight: Font.DemiBold
                            font.capitalization: Font.AllUppercase
                            Accessible.ignored: true
                            textFormat: Text.PlainText
                        }
                        Repeater {
                            id: manageItems
                            // btui::RemoveKind: At, Before, After, WithoutDisassembly, All
                            model: [ { kind: 0, label: qsTr("This solution only") },
                                     { kind: 1, label: qsTr("All before this one") },
                                     { kind: 2, label: qsTr("All after this one") },
                                     { kind: 3, label: qsTr("All without a disassembly") },
                                     { kind: 4, label: qsTr("All solutions") } ]
                            delegate: CheckRow {
                                id: removeItem
                                required property var modelData
                                readonly property int kind: modelData.kind
                                /* through what notifies: a method call alone is read once. Only
                                 * while the menu shows: each count walks every solution, and the
                                 * list changes five times a second during a solve */
                                readonly property int count: manageMenu.visible && App.solver.solutions.revision >= 0
                                                             && App.solver.selectedRow >= -1 && App.solver.savedCount >= 0
                                                             ? App.solver.removeCount(kind) : 0
                                objectName: "solver.manage.remove." + kind
                                width: manageMenu.availableWidth
                                implicitHeight: Theme.listRow - 4
                                text: modelData.label
                                enabled: count > 0
                                Accessible.description: count === 1 ? qsTr("Removes 1 solution") : qsTr("Removes %1 solutions").arg(count)
                                // the rows it would take are tinted and struck through
                                onHoveredChanged: {
                                    if (hovered)
                                        App.solver.previewRemove = kind
                                    else if (App.solver.previewRemove === kind)
                                        App.solver.previewRemove = -1
                                }
                                onActiveFocusChanged: if (activeFocus) App.solver.previewRemove = kind
                                onClicked: {
                                    const k = kind
                                    manageMenu.close()
                                    root.removeRequested(k)
                                }
                            }
                        }
                        Rectangle { width: parent.width; height: 1; color: Theme.line }
                        Text {
                            leftPadding: 8; topPadding: 4; bottomPadding: 2
                            text: qsTr("Disassemblies")
                            color: Theme.muted
                            font.pixelSize: Theme.fontMicro
                            font.weight: Font.DemiBold
                            font.capitalization: Font.AllUppercase
                            Accessible.ignored: true
                            textFormat: Text.PlainText
                        }
                        ManageRow {
                            objectName: "solver.manage.deleteCurrent"
                            text: qsTr("Delete the disassembly of this solution")
                            enabled: App.solver.selectedDa === 0
                            Accessible.description: qsTr("Keeps its level")
                            onClicked: { manageMenu.close(); App.solver.deleteDisassembly(false) }
                        }
                        ManageRow {
                            objectName: "solver.manage.deleteAll"
                            text: qsTr("Delete all disassemblies")
                            Accessible.description: qsTr("Keeps the assemblies and their levels")
                            onClicked: { manageMenu.close(); App.solver.deleteDisassembly(true) }
                        }
                        ManageRow {
                            objectName: "solver.manage.analyseCurrent"
                            text: qsTr("Analyse this assembly's disassembly")
                            enabled: App.solver.canAnalyse && App.solver.selectedRow >= 0
                            onClicked: { manageMenu.close(); App.solver.analyse("current") }
                        }
                        ManageRow {
                            objectName: "solver.manage.analyseAll"
                            text: qsTr("Analyse the disassembly of every assembly")
                            enabled: App.solver.canAnalyse
                            onClicked: { manageMenu.close(); App.solver.analyse("all") }
                        }
                        ManageRow {
                            objectName: "solver.manage.analyseMissing"
                            text: qsTr("Analyse only the missing disassemblies")
                            enabled: App.solver.canAnalyse
                            onClicked: { manageMenu.close(); App.solver.analyse("missing") }
                        }
                        ManageRow {
                            id: optimizeRow
                            objectName: "solver.manage.optimize"
                            text: qsTr("Optimize the turns of this disassembly…")
                            // canOptimize notifies with the run; the selection too
                            enabled: App.solver.selectedRow >= -1 && App.solver.canOptimize
                            Accessible.description: optimizeRow.enabled
                                ? qsTr("Measures the play and the bevel its turns need")
                                : qsTr("Needs a selected solution whose disassembly turns pieces")
                            onClicked: { manageMenu.close(); App.solver.optimizeTurns() }
                        }
                    }
                }
            }
            // the button in a frame that sees the pointer: greyed out, the
            // button gets no hover of its own, and the tooltip says why
            Item {
                Layout.fillWidth: true
                implicitWidth: movementsButton.implicitWidth
                implicitHeight: movementsButton.implicitHeight
                HoverHandler { id: movementsHover }
                BtButton {
                    id: movementsButton
                    objectName: "solver.act.movements"
                    anchors.fill: parent
                    small: true
                    text: qsTr("Movements")
                    // open: drawn as the primary button, and checked to assistive tech
                    primary: root.movementsOpen
                    enabled: App.solver.canMovements
                    Accessible.role: Accessible.Button
                    Accessible.checkable: true
                    Accessible.checked: root.movementsOpen
                    Accessible.description: App.solver.canMovements
                        ? qsTr("Explore how the selected solution comes apart, move by move, below the solutions")
                        : qsTr("Needs a selected solution, while no search runs")
                    onClicked: App.solver.toggleExplorer("movements")
                }
                BtToolTip {
                    objectName: "solver.act.movements.tip"
                    shown: movementsHover.hovered || movementsButton.visualFocus
                    text: movementsButton.Accessible.description
                }
            }
            BtButton {
                id: stlButton
                objectName: "solver.act.stl"
                Layout.fillWidth: true
                small: true
                text: qsTr("Export STL")
                Accessible.description: qsTr("Export the selected solution's pieces to STL")
                BtToolTip { shown: stlButton.hovered || stlButton.visualFocus; text: stlButton.Accessible.description }
                enabled: App.solver.savedCount > 0 && App.solver.selectedRow >= 0 && !App.solver.solving
                onClicked: root.exportRequested()
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line }

        // --- the selection area -------------------------------------------------------
        Item {
            id: area
            Layout.fillWidth: true
            /* the height left; while Movements is open, folded to two rows
             * (the Slider view to its title and slider), the tree below
             * taking the rest */
            readonly property bool folded: root.movementsOpen
            readonly property bool sliderShown: !root.listView && App.solver.shownCount > 0
            readonly property real foldedHeight: area.sliderShown ? sliderView.implicitHeight + 2 * root.vpad
                : Math.max(1, Math.min(2, App.solver.shownCount)) * Theme.solverListRow + 2 * root.vpad
            Layout.fillHeight: !area.folded
            Layout.preferredHeight: area.folded ? area.foldedHeight : -1
            Layout.minimumHeight: area.folded ? area.foldedHeight : 0
            Layout.maximumHeight: area.folded ? area.foldedHeight : Number.POSITIVE_INFINITY

            // folded, the selected row in view: as it folds, and as the selection moves
            function keepSelectionShown(): void {
                if (area.folded && list.visible && App.solver.selectedRow >= 0)
                    list.positionViewAtIndex(App.solver.selectedRow, ListView.Contain)
            }
            onFoldedChanged: Qt.callLater(area.keepSelectionShown)
            Connections {
                target: App.solver
                function onSelectionChanged() { area.keepSelectionShown() }
            }

            // the list's sticky header (PR-28): one Tab stop, ← → between the columns
            FocusScope { // ③
                id: listHeader
                objectName: "solver.list.header"
                visible: root.listView && App.solver.shownCount > 0 && !area.folded
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: root.pad; rightMargin: root.pad }
                height: Theme.solverListRow
                activeFocusOnTab: true
                property int current: App.solver.sortKey
                Accessible.role: Accessible.Grouping
                Accessible.name: qsTr("Sort the solutions")
                function usable(k: int): bool { return k === 0 || k === 3 || App.solver.levelSortable }
                function move(by: int): void {
                    for (let k = current + by; k >= 0 && k <= 3; k += by)
                        if (usable(k)) {
                            current = k
                            return
                        }
                }
                Keys.onLeftPressed: move(-1)
                Keys.onRightPressed: move(1)
                Keys.onSpacePressed: App.solver.clickSort(current)
                Keys.onReturnPressed: App.solver.clickSort(current)
                Keys.onEnterPressed: App.solver.clickSort(current)

                Row {
                    anchors.fill: parent
                    Repeater {
                        model: 4
                        delegate: AbstractButton {
                            id: head
                            required property int index
                            readonly property bool active: App.solver.sortKey === index
                            readonly property list<string> labels: [ qsTr("#"), qsTr("Level"), qsTr("Moves"), qsTr("Pcs") ]
                            readonly property list<real> widths: [ Theme.solverColNumber, root.flexWidth, Theme.solverColMoves, Theme.solverColPieces ]
                            objectName: "solver.list.sort." + index
                            width: widths[index]
                            height: listHeader.height
                            hoverEnabled: true
                            focusPolicy: Qt.NoFocus
                            // Level and Moves wait for some disassembly information
                            enabled: listHeader.usable(index)
                            Accessible.role: Accessible.ColumnHeader
                            Accessible.name: qsTr("Sort by %1").arg(root.keyWords[index])
                            Accessible.description: active ? (App.solver.sortDescending ? qsTr("descending") : qsTr("ascending")) : ""
                            onClicked: {
                                listHeader.current = index
                                listHeader.forceActiveFocus(Qt.MouseFocusReason)
                                App.solver.clickSort(index)
                            }
                            background: Rectangle {
                                readonly property bool ring: listHeader.activeFocus && App.keyboardCues.navigating
                                                             && listHeader.current === head.index
                                visible: head.hovered || ring
                                color: head.hovered ? Theme.panel2 : Theme.panel
                                radius: Theme.radiusChip
                                border.width: ring ? 2 : 0
                                border.color: Theme.accent
                            }
                            contentItem: Text {
                                leftPadding: 6
                                text: head.active ? qsTr("%1 %2").arg(head.labels[head.index]).arg(App.solver.sortDescending ? "▼" : "▲")
                                                  : head.labels[head.index]
                                color: head.active ? Theme.accent : Theme.muted
                                opacity: head.enabled ? 1 : 0.5
                                font.pixelSize: Theme.fontMicro
                                font.weight: Font.DemiBold
                                font.capitalization: Font.AllUppercase
                                verticalAlignment: Text.AlignVCenter
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                            }
                        }
                    }
                    Text {
                        width: Theme.solverColDa
                        height: listHeader.height
                        text: qsTr("DA")
                        leftPadding: 6
                        color: Theme.muted
                        font.pixelSize: Theme.fontMicro
                        font.weight: Font.DemiBold
                        verticalAlignment: Text.AlignVCenter
                        Accessible.ignored: true
                        textFormat: Text.PlainText
                    }
                }
            }

            ListView { // ④
                id: list
                objectName: "solver.list"
                visible: root.listView && App.solver.shownCount > 0
                anchors { left: parent.left; right: parent.right
                          top: listHeader.visible ? listHeader.bottom : parent.top; topMargin: listHeader.visible ? 0 : root.vpad
                          bottom: keysHint.visible ? keysHint.top : parent.bottom; bottomMargin: keysHint.visible ? 4 : root.vpad
                          leftMargin: root.pad; rightMargin: root.pad }
                clip: true
                model: App.solver.solutions
                currentIndex: App.solver.selectedRow
                highlightMoveDuration: 0
                // the fold's new height can come after foldedChanged's callLater (Qt 6.8)
                onHeightChanged: area.keepSelectionShown()
                boundsBehavior: Flickable.StopAtBounds
                activeFocusOnTab: true
                keyNavigationEnabled: false
                // the rows keep no state of their own: thousands of them scroll by reusing
                reuseItems: true
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Solutions")
                // the key hint, which Minimal hides (AC-DEN-03)
                Accessible.description: root.keysHelp
                Keys.onShortcutOverride: (event) => event.accepted = root.claimsKey(event)
                Keys.onPressed: (event) => root.solverKey("list", event)

                HoverHandler { id: listHover }
                /* over the list's foot, where Standard's footer is: the list reaches the
                 * card's end, and above, it would cover the sort headers */
                BtToolTip {
                    id: keysTip
                    objectName: "solver.list.keysTip"
                    shown: Theme.minimal && (listHover.hovered || (list.activeFocus && App.keyboardCues.navigating))
                    text: root.keysHelp
                    y: list.height - keysTip.height - 4
                }
                // the keyboard's ring round the whole list, besides the selected row's
                Rectangle {
                    anchors.fill: parent
                    z: 2
                    visible: list.activeFocus && App.keyboardCues.navigating
                    radius: Theme.radiusControl
                    color: "transparent"
                    border.width: 2
                    border.color: Theme.accent
                }

                delegate: Item {
                    id: row
                    required property int index
                    required property int number
                    required property string level
                    required property int moves
                    required property double movesFraction
                    required property int pieces
                    required property int da
                    required property bool willDelete
                    readonly property bool selected: index === App.solver.selectedRow
                    objectName: "solver.list.row." + index
                    width: ListView.view.width
                    height: Theme.solverListRow
                    Accessible.role: Accessible.ListItem
                    Accessible.name: qsTr("Assembly %1, level %2, %3 moves, %4 pieces, disassembly %5")
                                       .arg(number).arg(level.length > 0 ? level : qsTr("unknown"))
                                       .arg(moves >= 0 ? moves : qsTr("unknown")).arg(pieces).arg(root.daWords[da])
                    Accessible.selectable: true
                    Accessible.selected: selected
                    Accessible.onPressAction: App.solver.selectRow(index)
                    // a fill only where there is one to draw (hover, selection, the delete preview)
                    Rectangle {
                        anchors.fill: parent
                        visible: row.willDelete || row.selected || rowHover.hovered
                        radius: Theme.radiusControl
                        color: row.willDelete ? Theme.dangerSoft : row.selected ? Theme.accentSoft : Theme.panel2
                        border.width: row.selected || row.willDelete ? (row.selected && list.activeFocus && App.keyboardCues.navigating ? 2 : 1) : 0
                        border.color: row.willDelete ? Theme.danger : Theme.accent
                    }
                    HoverHandler { id: rowHover }
                    TapHandler {
                        onTapped: {
                            list.forceActiveFocus(Qt.MouseFocusReason)
                            App.solver.selectRow(row.index)
                        }
                        onDoubleTapped: {
                            App.solver.selectRow(row.index)
                            if (App.solver.playerState === SolverController.Playable && !App.solver.playing)
                                App.solver.togglePlay()
                        }
                    }
                    Row {
                        anchors.fill: parent
                        Text {
                            width: Theme.solverColNumber
                            height: parent.height
                            leftPadding: 6
                            text: row.number
                            font.pixelSize: Theme.fontSecondary
                            font.weight: Font.Bold
                            font.strikeout: row.willDelete
                            color: Theme.text
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                            Accessible.ignored: true
                            textFormat: Text.PlainText
                        }
                        Text {
                            id: levelText
                            width: root.flexWidth
                            height: parent.height
                            leftPadding: 6
                            text: row.level.length > 0 ? row.level : "—"
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.fontSecondary
                            font.strikeout: row.willDelete
                            color: Theme.text
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                            textFormat: Text.PlainText
                            Accessible.ignored: true
                            HoverHandler { id: levelHover }
                            // made only while it is wanted: a tooltip per row is a popup per row
                            Loader {
                                active: levelHover.hovered && levelText.truncated
                                sourceComponent: BtToolTip { shown: true; text: row.level }
                            }
                        }
                        Item {
                            width: Theme.solverColMoves
                            height: parent.height
                            Rectangle {
                                anchors { left: parent.left; leftMargin: 4; verticalCenter: parent.verticalCenter }
                                width: (parent.width - 8) * row.movesFraction
                                height: parent.height - 8
                                radius: Theme.radiusChip
                                color: Theme.accentSoft
                                visible: row.moves > 0
                            }
                            Text {
                                anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
                                text: row.moves >= 0 ? row.moves : "—"
                                font.pixelSize: Theme.fontSecondary
                                font.strikeout: row.willDelete
                                color: Theme.text
                                Accessible.ignored: true
                                textFormat: Text.PlainText
                            }
                        }
                        Text {
                            width: Theme.solverColPieces
                            height: parent.height
                            leftPadding: 6
                            text: row.pieces
                            font.pixelSize: Theme.fontSecondary
                            font.strikeout: row.willDelete
                            color: Theme.text
                            verticalAlignment: Text.AlignVCenter
                            Accessible.ignored: true
                            textFormat: Text.PlainText
                        }
                        DaMark {
                            width: Theme.solverColDa
                            height: parent.height
                            da: row.da
                        }
                    }
                }
            }

            Text { // ⑤
                id: keysHint
                objectName: "solver.list.footer"
                visible: root.listView && App.solver.shownCount > 0 && !Theme.minimal && !area.folded
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: root.pad; rightMargin: root.pad
                          bottomMargin: root.vpad }
                text: (App.solver.shownCount === 1 ? qsTr("1 solution") : qsTr("%1 solutions").arg(App.solver.shownCount))
                      + qsTr(" · ") + root.keysHelp
                color: Theme.muted
                font.pixelSize: Theme.fontMicro
                elide: Text.ElideRight
                textFormat: Text.PlainText
                // said by the list (its description) instead
                Accessible.ignored: true
            }

            Column { // ⑥
                id: sliderView
                objectName: "solver.sel"
                visible: !root.listView && App.solver.shownCount > 0
                anchors { left: parent.left; right: parent.right; top: parent.top
                          leftMargin: root.pad; rightMargin: root.pad; topMargin: root.vpad }
                spacing: 8
                Row {
                    spacing: 6
                    Text {
                        id: sliderTitle
                        text: qsTr("Solution %1").arg(App.solver.selectedRow + 1)
                        color: Theme.text
                        font.pixelSize: Theme.fontActionTitle
                        font.weight: Font.Bold
                        textFormat: Text.PlainText
                    }
                    Text {
                        anchors.baseline: sliderTitle.baseline
                        text: App.solver.disassemble ? qsTr("of %1").arg(App.solver.shownCount)
                                                     : qsTr("of %1 assemblies").arg(App.solver.shownCount)
                        color: Theme.muted
                        font.pixelSize: Theme.fontSecondary
                        textFormat: Text.PlainText
                    }
                }
                RowLayout {
                    width: parent.width
                    spacing: 6
                    IconButton {
                        objectName: "solver.slider.prev"
                        iconName: "transport-step-back"
                        tip: qsTr("Previous solution")
                        // a Tab stop, but a click leaves the keyboard where it was (sticky focus)
                        focusPolicy: Qt.TabFocus
                        enabled: App.solver.selectedRow > 0
                        onClicked: App.solver.selectRow(App.solver.selectedRow - 1)
                    }
                    Slider {
                        id: solutionSlider
                        objectName: "solver.slider"
                        Layout.fillWidth: true
                        from: 1
                        to: Math.max(1, App.solver.shownCount)
                        stepSize: 1
                        snapMode: Slider.SnapAlways
                        live: true
                        value: App.solver.selectedRow + 1
                        Accessible.name: qsTr("Solution")
                        Accessible.description: root.keysHelp
                        // scrubbing: the title and tiles at once, the scene once a
                        // frame, the slider stays (AC-C20-02)
                        onMoved: App.solver.scrubTo(Math.round(value) - 1)
                        Keys.priority: Keys.BeforeItem
                        Keys.onShortcutOverride: (event) => event.accepted = root.claimsKey(event)
                        Keys.onPressed: (event) => root.solverKey("slider", event)
                        background: Rectangle {
                            x: solutionSlider.leftPadding
                            y: solutionSlider.topPadding + solutionSlider.availableHeight / 2 - height / 2
                            width: solutionSlider.availableWidth
                            height: 4
                            radius: 2
                            color: Theme.line2
                        }
                        handle: SliderHandle { objectName: "solver.slider.handle"; slider: solutionSlider }
                    }
                    IconButton {
                        objectName: "solver.slider.next"
                        iconName: "transport-step-forward"
                        tip: qsTr("Next solution")
                        focusPolicy: Qt.TabFocus
                        enabled: App.solver.selectedRow < App.solver.shownCount - 1
                        onClicked: App.solver.selectRow(App.solver.selectedRow + 1)
                    }
                }
                // sort by, by the slider it orders (the same state as the list's headers)
                /* "Sort by" before the options where both fit the card, above
                 * them where they do not (the fonts' widths differ by system) */
                GridLayout {
                    objectName: "solver.sort.row"
                    visible: !area.folded
                    width: parent.width
                    columnSpacing: 8
                    rowSpacing: 4
                    columns: sortLabel.implicitWidth + columnSpacing + sortSegment.implicitWidth <= width ? 2 : 1
                    Text {
                        id: sortLabel
                        objectName: "solver.sort.label"
                        Layout.alignment: Qt.AlignVCenter
                        text: qsTr("Sort by")
                        color: Theme.muted
                        font.pixelSize: Theme.fontSecondary
                        textFormat: Text.PlainText
                        Accessible.ignored: true       // the segment carries the name
                    }
                    Segmented {
                        id: sortSegment
                        objectName: "solver.sort"
                        Accessible.name: qsTr("Sort by")
                        Accessible.description: qsTr("Space or Enter on the option on reverses it")
                        value: App.solver.sortKey
                        /* made once: the options depend on the words alone. A new array
                         * would rebuild the buttons at every refresh (5 Hz in a solve),
                         * and a click between press and release would be lost; the sort's
                         * state goes to the typed properties below. Level and Moves wait
                         * for disassembly information, as the list's headers do */
                        options: [0, 1, 2, 3].map((k) => ({ value: k, label: root.keyWords[k] }))
                        disabledMask: App.solver.levelSortable ? 0 : 0b0110   // Level, Moves
                        currentSuffix: App.solver.sortDescending ? "▼" : "▲"
                        currentDescription: App.solver.sortDescending ? qsTr("descending") : qsTr("ascending")
                        onActivated: (v) => App.solver.clickSort(v)
                    }
                }
                // six tiles made once: scrubbing changes their words, not the items
                Grid {
                    objectName: "solver.meta"
                    id: tiles
                    visible: !area.folded
                    width: parent.width
                    columns: 3
                    spacing: 6
                    readonly property real tileWidth: (width - 2 * spacing) / 3
                    Tile { width: tiles.tileWidth; name: qsTr("Assembly"); value: "#" + App.solver.selectedNumber }
                    Tile { width: tiles.tileWidth; name: qsTr("Level"); value: App.solver.selectedLevel }
                    Tile {
                        objectName: "solver.meta.moves"
                        width: tiles.tileWidth
                        name: qsTr("Moves")
                        value: App.solver.selectedMoves
                        tip: App.solver.selectedMovesTip
                    }
                    Tile { width: tiles.tileWidth; name: qsTr("Pieces"); value: String(App.solver.selectedPieces) }
                    Tile { width: tiles.tileWidth; name: qsTr("Disassembly"); value: root.daTileWords[App.solver.selectedDa] }
                    Tile {
                        width: tiles.tileWidth
                        name: qsTr("Position")
                        value: qsTr("%1 / %2").arg(App.solver.selectedRow + 1).arg(App.solver.shownCount)
                    }
                }
            }

            Column { // ⑦
                objectName: "solver.empty"
                visible: App.solver.shownCount === 0
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: root.pad }
                spacing: 6
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: App.solver.emptyTitle
                    color: Theme.text
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Bold
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: App.solver.emptyText
                    color: Theme.muted
                    font.pixelSize: Theme.fontSecondary
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                }
                BtButton {
                    objectName: "solver.empty.showAssemblies"
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: App.solver.emptyState === SolverController.NoneDisassemblable && App.solver.disassemble
                    small: true
                    text: qsTr("Show the assemblies")
                    onClicked: App.solver.showAssemblies()
                    // it goes with what it did: the keyboard moves on to the list
                    onActiveFocusChanged: if (!activeFocus && !visible) Qt.callLater(root.focusList)
                }
            }
        }


        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.line; visible: root.movementsOpen }

        // --- Movements (C19 §5): made as it opens, gone as it closes (the tree empties) ----
        Loader { // ⑧
            objectName: "solver.movements.loader"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.movementsOpen
            active: root.movementsOpen
            sourceComponent: Component {
                MovementsPanel {
                    // the keyboard back to the button that opens it
                    onClosed: Qt.callLater(root.focusMovements)
                }
            }
        }
    }
}

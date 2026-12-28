pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Window
import BurrTools.Ui

// The window: an ordinary window of the platform -- its own title bar,
// caption buttons, moving and resizing -- with the menu bar, workspace rail,
// the three cards of the active workspace, status bar, and the dialogs the
// controllers ask for.
//
// Wireframe (each number marks its code below):
//
//   ┌───────────────────────────────────────────────────────────┐
//   │ ① File  Edit  View  Export  Help                          │
//   ├────┬─────────────┬─────────────────────────┬──────────────┤
//   │ ②  │ ③           │ ④                       │ ⑤            │
//   │Ent │ Shapes      │ 3D view                 │ Voxel editor │
//   │Puz │ (Problems,  │ (ViewportCard)          │ (Selected    │
//   │Sol │  Solver)    │                         │  piece, ...) │
//   ├────┴─────────────┴─────────────────────────┴──────────────┤
//   │ ⑩ the log, while it is open: its top edge dragged         │
//   ├───────────────────────────────────────────────────────────┤
//   │ ⑥ status                                    log's counters │
//   └───────────────────────────────────────────────────────────┘
//   ⑦ until the first frame: this outline, no text
//   ⑧ the dialogs, each made when first opened
//   ⑨ the Solver's right card's left edge, while Movements is open: a line
//     on hover, dragged it widens the card (the left card a rail meanwhile)
//   ⑩ a puzzle dragged over the window: "Open <name>" over all of it
ApplicationWindow {
    id: win
    objectName: "shell.window"

    width: Math.min(1600, Screen.desktopAvailableWidth * 0.92)
    height: Math.min(1000, Screen.desktopAvailableHeight * 0.92)
    // the design's minimum; less on a screen that is smaller (place)
    readonly property int designWidth: 960
    readonly property int designHeight: 640
    minimumWidth: designWidth
    minimumHeight: designHeight
    title: App.document.windowTitle
    color: Theme.bg
    font.pixelSize: Theme.fontBody

    // what the platform does not draw itself (menus without a native
    // implementation, tooltips) takes the theme's colours
    palette {
        window: Theme.panel
        windowText: Theme.text
        base: Theme.panel
        alternateBase: Theme.panel2
        text: Theme.text
        button: Theme.panel
        buttonText: Theme.text
        highlight: Theme.accent
        highlightedText: Theme.onAccent
        toolTipBase: Theme.panel
        toolTipText: Theme.text
        mid: Theme.line2
        light: Theme.panel2
        dark: Theme.line
    }

    // macOS: the system menu bar. Windows and Linux: drawn in the theme, and
    // hidden behind the rail's menu button while View ▸ Show menu bar is off.
    // Made with the workspace, after the first frame (startContent).
    Component { // ①
        id: menuBarComponent
        AppMenuBar {
            visible: !App.commands.menuBarHideable || App.settings.showMenuBar
        }
    }
    Binding { target: App.commands; property: "blocked"; value: win.modalOpen }

    // the window comes back where the user left it (legacy kept windowpos*)
    // if that is still on a screen; else, and on the first start, it is
    // centred on the screen's free area (App.windowPlacement)
    function place() {
        const p = App.windowPlacement(win.designWidth, win.designHeight)
        win.minimumWidth = p.minimumWidth
        win.minimumHeight = p.minimumHeight
        win.x = p.x
        win.y = p.y
        win.width = p.width
        win.height = p.height
        return p
    }
    Component.onCompleted: {
        if (place().maximized)
            win.showMaximized()
        else
            win.show()
    }

    function saveGeometry() {
        if (win.visibility === Window.FullScreen)
            App.settings.saveWindowGeometry(0, 0, 0, 0, win.restoreVisibility === Window.Maximized)
        else
            App.settings.saveWindowGeometry(win.x, win.y, win.width, win.height, win.visibility === Window.Maximized)
    }

    // menus count themselves in here so Esc reaches them before the layout
    property int openPopups: 0

    // Alt reaches the menus by keyboard (KeyboardCues): a tap arms them, an
    // access key opens its menu -- here in the menu bar; where View ▸ Show
    // menu bar hid it, in the rail's menu (WorkspaceRail)
    Connections {
        target: App.keyboardCues
        enabled: win.menuBar !== null && win.menuBar.visible
        function onMenuKeyPressed(index: int) {
            const bar = win.menuBar as MenuBar
            const item = index >= 0 && index < bar.count ? bar.itemAt(index) as MenuBarItem : null
            if (item)
                item.triggered()
        }
    }
    // a dialog is up: the dialogs are made when first opened (showDialog)
    function shown(dialog: Loader): bool { return dialog.status === Loader.Ready && (dialog.item as Dialog).visible }
    readonly property bool modalOpen: shown(newDialog) || shown(commentDialog) || shown(aboutDialog)
                                      || shown(settingsDialog) || shown(dropDialog) || shown(dropNotice)
                                      || shown(convertDialog) || shown(importAssembliesDialog)
                                      || shown(statusDialog) || shown(stlDialog) || shown(puzzleCadDialog)
                                      || shown(vectorDialog) || shown(imageDialog)
                                      || shown(shortcutsDialog) || shown(updateDialog)
                                      || shown(solutionsDialog) || shown(setRangeDialog)
                                      || shown(removeSolutionsDialog)
                                      || shown(colourDialog)      // nothing may renumber the colours meanwhile
                                      || shown(discardDialog) || shown(messageDialog)
                                      || App.nativeDialogs.asking
                                      || shown(internalErrorDialog)
    function showDialog(dialog: Loader) {
        dialog.active = true
        const d = dialog.item as Dialog
        d.open()
    }
    function showFileDialog(dialog: Loader) {
        dialog.active = true
        const d = dialog.item as FileDialog
        d.open()
    }
    property bool quitApproved: false
    property int restoreVisibility: Window.Windowed

    Binding { target: App.layout; property: "windowWidth"; value: scroller.contentWidth }

    /* Collapse and expand keep the keyboard: when a side swaps its card for
     * its rail (or back), focus that was on the button that did it moves to
     * the button that undoes it -- the rail's expand, the card's collapse --
     * so Space toggles again, with a keyboard ring only if there was one. */
    property Item lastToggle: null          // the collapse / expand button focused last
    property bool lastToggleVisual: false
    onActiveFocusItemChanged: {
        const f = activeFocusItem
        if (f === null)
            return
        if (f.objectName.endsWith(".collapse") || f.objectName.endsWith(".rail.expand")) {
            lastToggle = f
            lastToggleVisual = (f as AbstractButton) !== null && (f as AbstractButton).visualFocus
        } else if (f.activeFocusOnTab) {
            lastToggle = null               // the keyboard moved on to something else
        }
    }
    function within(item: Item, slot: Item): bool {
        let p = item.parent
        while (p !== null && p !== slot)
            p = p.parent
        return p !== null
    }
    function keepToggleFocus(slot: Item) {
        const t = lastToggle
        const toggled = t !== null && !t.visible && within(t, slot)
        /* or the focus was elsewhere in the card the swap hid (a shortcut or
         * a menu collapsed it): it would stay on an item no one sees, and
         * Tab would start from there */
        const f = win.activeFocusItem
        const stranded = !toggled && f !== null && !f.visible && within(f, slot)
        if (!toggled && !stranded)
            return                          // not hidden by this swap, or the other side's
        const visual = toggled ? lastToggleVisual : false
        for (let i = 0; i < slot.children.length; i++) {
            const c = slot.children[i]
            if (!c.visible)
                continue
            const rail = c as CollapsedRail
            const loader = c as Loader          // Puzzle's cards, made on its first showing
            const card = (loader !== null ? loader.item : c) as Card
            const target = rail !== null ? rail.expandButton : card !== null ? card.collapseButton : null
            if (target !== null && target.visible) {
                target.forceActiveFocus(visual ? Qt.TabFocusReason : Qt.MouseFocusReason)
                return
            }
        }
    }

    onClosing: (close) => {
        if (!win.quitApproved) {
            close.accepted = false
            App.commands.trigger("file.quit")
        }
    }

    // --- shortcuts, all from the command table ----------------------------

    Instantiator {
        objectName: "shell.shortcuts"
        model: App.commands.shortcuts()
        delegate: Shortcut {
            required property var modelData
            sequences: modelData.sequences
            context: Qt.WindowShortcut
            enabled: !win.modalOpen && (!modelData.singleKey || App.settings.singleKeyShortcuts)
            onActivated: App.commands.trigger(modelData.key)
        }
    }

    // Esc ladder: dialogs and menus close themselves first; then the layout
    Shortcut {
        objectName: "shell.escape"
        sequence: "Esc"
        context: Qt.WindowShortcut
        enabled: !win.modalOpen && win.openPopups === 0
        onActivated: App.layout.escape()
    }

    // --- the first frame, then the workspace -------------------------------

    /* The window comes up with the workspace's outline only -- menu bar, rail,
     * cards and status bar in the theme's colours, no text -- and the
     * workspace is made once that first frame is on screen. Text waits for
     * the font's fallback list, which main.cpp builds on a thread of its own
     * meanwhile (0.15-0.7 s); the outline needs none, so the window shows
     * while the graphics device is still being made, and the workspace then
     * finds the fonts ready. */
    property bool contentStarted: false
    readonly property bool contentReady: workspace.status === Loader.Ready
    function startContent() {
        if (contentStarted)
            return
        // the puzzle named on the command line, so the workspace is made with it
        App.document.loadStartupFiles()
        contentStarted = true
        win.menuBar = menuBarComponent.createObject(win) as MenuBar
    }
    Connections {
        target: win
        enabled: !win.contentStarted
        function onFrameSwapped() { win.startContent() }
    }
    // a window that is never drawn (started minimised) gets its workspace all the same
    Timer {
        interval: 1000
        running: !win.contentStarted
        onTriggered: win.startContent()
    }

    component OutlineCard: Rectangle {
        color: Theme.panel
        radius: Theme.cardRadius
        border.color: Theme.line
        border.width: Theme.minimal ? 0 : 1
    }

    Item { // ⑦
        id: outline
        objectName: "shell.outline"
        anchors.fill: parent
        visible: !win.contentReady

        Rectangle {
            id: outlineMenuBar
            anchors { left: parent.left; right: parent.right; top: parent.top }
            readonly property bool shown: Qt.platform.os !== "osx"
                                          && (!App.commands.menuBarHideable || App.settings.showMenuBar)
            height: shown ? 30 : 0
            visible: shown
            color: Theme.panel
            Rectangle {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 1
                color: Theme.line
            }
        }
        Rectangle {
            id: outlineRail
            anchors { left: parent.left; top: outlineMenuBar.bottom; bottom: outlineStatus.top }
            width: Theme.workspaceRail
            color: Theme.panel
            Rectangle {
                anchors { top: parent.top; bottom: parent.bottom; right: parent.right }
                width: 1
                color: Theme.line
            }
        }
        Rectangle {
            id: outlineStatus
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: Theme.statusBar
            color: Theme.panel
            Rectangle {
                anchors { left: parent.left; right: parent.right; top: parent.top }
                height: 1
                color: Theme.line
            }
        }
        Item {
            anchors { left: outlineRail.right; right: parent.right; top: outlineMenuBar.bottom
                      bottom: outlineStatus.top; margins: Theme.bodyPadding }
            OutlineCard {
                id: outlineLeft
                anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                width: App.layout.leftWidth
            }
            OutlineCard {
                id: outlineRight
                anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                width: App.layout.rightWidth
            }
            OutlineCard {
                // the 3D view's card is the canvas (ViewportCard)
                anchors { left: outlineLeft.right; leftMargin: Theme.cardGap; right: outlineRight.left
                          rightMargin: Theme.cardGap; top: parent.top; bottom: parent.bottom }
                color: Theme.canvas
            }
        }
    }

    // --- layout -----------------------------------------------------------

    /* The workspace fills the window. In one smaller than the design's
     * minimum -- a small screen, or a large scale -- it keeps the least size
     * it can be used at and scrolls: by the bars, by the wheel where nothing
     * else takes it, and after the keyboard's focus. Never by dragging: a
     * drag is the 3D view's and the grid's. */
    Flickable {
        id: scroller
        objectName: "shell.scroller"
        anchors.fill: parent
        interactive: false
        clip: scrollsX || scrollsY
        boundsBehavior: Flickable.StopAtBounds
        readonly property bool scrollsX: contentWidth > width
        readonly property bool scrollsY: contentHeight > height
        contentWidth: Math.max(width, App.layout.leastWidth)
        // the window's height counts the menu bar, the content's does not
        contentHeight: height + Math.max(0, win.designHeight - win.height)
        // room at the ends for the bars, which lie over the content
        rightMargin: scrollsY ? verticalBar.width : 0
        bottomMargin: scrollsX ? horizontalBar.height : 0
        onWidthChanged: returnToBounds()
        onHeightChanged: returnToBounds()
        onContentWidthChanged: returnToBounds()
        onContentHeightChanged: returnToBounds()
        // everything fits across again: back to the start, not left at the vertical bar's room
        onScrollsXChanged: if (!scrollsX) contentX = 0
        ScrollBar.vertical: ScrollBar {
            id: verticalBar
            objectName: "shell.scroller.vertical"
            policy: scroller.scrollsY ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }
        ScrollBar.horizontal: ScrollBar {
            id: horizontalBar
            objectName: "shell.scroller.horizontal"
            policy: scroller.scrollsX ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }
        WheelHandler {
            enabled: scroller.scrollsX || scroller.scrollsY
            acceptedModifiers: Qt.NoModifier
            onWheel: (event) => scroller.scrollBy(-event.angleDelta.x / 2, -event.angleDelta.y / 2)
        }
        function scrollBy(dx: real, dy: real): void {
            contentX = Math.max(0, Math.min(contentWidth + rightMargin - width, contentX + dx))
            contentY = Math.max(0, Math.min(contentHeight + bottomMargin - height, contentY + dy))
        }
        ScrollToFocus { view: scroller; follow: scroller.scrollsX || scroller.scrollsY }

        Loader {
            id: workspace
            objectName: "shell.workspace"
            width: scroller.contentWidth
            height: scroller.contentHeight
            active: win.contentStarted
            sourceComponent: Component {
                Item {
                    WorkspaceRail { // ②
                        id: rail
                        anchors { left: parent.left; top: parent.top; bottom: logSlot.top }
                    }

                    Item {
                        id: mainArea
                        anchors { left: rail.right; right: parent.right; top: parent.top; bottom: logSlot.top }

                        Item {
                            id: body
                            objectName: "workspace"
                            anchors { fill: parent; margins: Theme.bodyPadding }

                            readonly property int ws: App.layout.workspace
                            /* Puzzle's cards are left for later (App.builds): the app opens in
                             * Entities, and they cost its start 35-50 ms (a tile and a chip for
                             * every piece and shape). The queue makes them a second after the
                             * start (after the lists, App's first job), one card at a time, each over several frames (an
                             * asynchronous Loader: a few ms a frame); or at once, when Puzzle
                             * shows first. Then they are kept. The Solver's two follow, the
                             * same way. */
                            readonly property bool puzzleShown: ws === LayoutController.Puzzle
                            readonly property bool solverShown: ws === LayoutController.Solver
                            BuildJob { id: puzzleLeftJob; queue: App.builds; waits: true; needed: body.puzzleShown }
                            BuildJob { id: puzzleRightJob; queue: App.builds; waits: true; needed: body.puzzleShown }
                            BuildJob { id: solverLeftJob; queue: App.builds; waits: true; needed: body.solverShown }
                            BuildJob { id: solverRightJob; queue: App.builds; waits: true; needed: body.solverShown }
                            // the swap's bindings settle first, then the keyboard follows
                            readonly property bool leftRail: App.layout.leftShownAsRail
                            readonly property bool rightRail: App.layout.rightShownAsRail
                            onLeftRailChanged: Qt.callLater(win.keepToggleFocus, leftSlot)
                            onRightRailChanged: Qt.callLater(win.keepToggleFocus, rightSlot)

                            CardSlot { // ③
                                id: leftSlot
                                objectName: "workspace.left"
                                anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                                target: App.layout.leftWidth

                                ShapesCard {
                                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                                    width: leftSlot.cardWidth
                                    visible: body.ws === LayoutController.Entities && !App.layout.leftShownAsRail
                                }
                                Loader {
                                    objectName: "puzzle.left.loader"
                                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                                    width: leftSlot.cardWidth
                                    active: puzzleLeftJob.granted
                                    // shown while loading: made at once (a Loader turned synchronous finishes)
                                    asynchronous: !puzzleLeftJob.needed
                                    onStatusChanged: if (status !== Loader.Loading) puzzleLeftJob.finish()
                                    visible: body.ws === LayoutController.Puzzle && !App.layout.leftShownAsRail
                                    sourceComponent: Component {
                                        PuzzleLeftCard { onSetRangeRequested: win.showDialog(setRangeDialog) }
                                    }
                                }
                                Loader {
                                    objectName: "solver.left.loader"
                                    anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
                                    width: leftSlot.cardWidth
                                    active: solverLeftJob.granted
                                    asynchronous: !solverLeftJob.needed
                                    onStatusChanged: if (status !== Loader.Loading) solverLeftJob.finish()
                                    visible: body.ws === LayoutController.Solver && !App.layout.leftShownAsRail
                                    sourceComponent: Component { SolverLeftCard {} }
                                }
                                CollapsedRail {
                                    objectName: "workspace.left.rail"
                                    anchors.fill: parent
                                    visible: App.layout.leftShownAsRail
                                    expandIcon: "panelL"
                                    expandObjectName: "workspace.left.rail.expand"
                                    title: body.ws === LayoutController.Entities ? qsTr("Shapes")
                                         : body.ws === LayoutController.Puzzle ? qsTr("Problems") : qsTr("Solver")
                                    onExpandClicked: App.layout.leftCollapsed = false
                                    list: [
                                        CollapsedShapes {
                                            anchors.fill: parent
                                            visible: body.ws === LayoutController.Entities
                                        },
                                        CollapsedProblems {
                                            anchors.fill: parent
                                            visible: body.ws === LayoutController.Puzzle
                                        }
                                    ]
                                }
                            }

                            ViewportCard { // ④
                                id: centre
                                anchors { left: leftSlot.right; leftMargin: Theme.cardGap; right: rightSlot.left; rightMargin: Theme.cardGap
                                          top: parent.top; bottom: parent.bottom }
                                // the player's Analyse gave up the keyboard: to the list, or to Manage
                                onSolverFocusAway: (hidden) => {
                                    const card = solverRightLoader.item as SolverRightCard
                                    if (card)
                                        card.focusAfterAnalyse(hidden)
                                }
                            }

                            CardSlot { // ⑤
                                id: rightSlot
                                objectName: "workspace.right"
                                anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                                target: App.layout.rightWidth

                                VoxelEditorCard {
                                    anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                                    width: rightSlot.cardWidth
                                    visible: body.ws === LayoutController.Entities && !App.layout.rightShownAsRail
                                }
                                Loader {
                                    objectName: "puzzle.right.loader"
                                    anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                                    width: rightSlot.cardWidth
                                    active: puzzleRightJob.granted
                                    asynchronous: !puzzleRightJob.needed
                                    onStatusChanged: if (status !== Loader.Loading) puzzleRightJob.finish()
                                    visible: body.ws === LayoutController.Puzzle && !App.layout.rightShownAsRail
                                    sourceComponent: Component { PuzzleRightCard {} }
                                }
                                Loader {
                                    id: solverRightLoader
                                    objectName: "solver.right.loader"
                                    anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                                    width: rightSlot.cardWidth
                                    active: solverRightJob.granted
                                    asynchronous: !solverRightJob.needed
                                    onStatusChanged: if (status !== Loader.Loading) solverRightJob.finish()
                                    visible: body.ws === LayoutController.Solver && !App.layout.rightShownAsRail
                                    sourceComponent: Component {
                                        SolverRightCard {
                                            onRemoveRequested: (kind) => win.askRemoveSolutions(kind)
                                            onExportRequested: {
                                                App.stl.solutionShapes = App.solver.selectedShapes()
                                                App.stl.solutionProblem = App.solver.problem
                                                win.showDialog(stlDialog)
                                            }
                                        }
                                    }
                                }
                                CollapsedRail {
                                    objectName: "workspace.right.rail"
                                    anchors.fill: parent
                                    visible: App.layout.rightShownAsRail
                                    expandIcon: "panelR"
                                    expandObjectName: "workspace.right.rail.expand"
                                    // Puzzle's rail names its sections, not the card (CollapsedSections)
                                    title: body.ws === LayoutController.Entities ? qsTr("Voxel editor")
                                         : body.ws === LayoutController.Puzzle ? "" : qsTr("Solutions")
                                    onExpandClicked: App.layout.rightCollapsed = false
                                    // the drawing colour (C09), Default as the shape's
                                    Rectangle {
                                        objectName: "entities.editor.colour.rail"
                                        visible: body.ws === LayoutController.Entities
                                        width: 28
                                        height: 28
                                        radius: 7
                                        color: App.colours.drawShown.valid ? App.colours.drawShown : Theme.panel2
                                        border.width: 1
                                        border.color: Theme.line2
                                        Accessible.role: Accessible.StaticText
                                        Accessible.name: qsTr("Drawing colour: %1").arg(App.colours.drawName)
                                        HoverHandler { id: railColourHover }
                                        BtToolTip { shown: railColourHover.hovered; text: qsTr("Drawing colour: %1").arg(App.colours.drawName) }
                                    }
                                    list: [
                                        CollapsedSections {
                                            anchors.fill: parent
                                            visible: body.ws === LayoutController.Puzzle
                                        }
                                    ]
                                }
                            }

                            // the right card's edge, in the gap before it
                            Item { // ⑨
                                id: rightEdge
                                objectName: "workspace.right.resize"
                                visible: App.layout.rightResizable
                                x: rightSlot.x - Theme.cardGap / 2 - width / 2
                                width: Theme.cardEdgeHit
                                anchors { top: parent.top; bottom: parent.bottom }
                                z: 1
                                Accessible.ignored: true    // the mouse's; the card's width is no setting
                                property real startWidth: 0
                                // the drag's way left, read through a binding (the handler's own
                                // signal is not named after the property)
                                readonly property real dragX: edgeDrag.activeTranslation.x
                                // once the start is known (set as the drag becomes active)
                                onDragXChanged: if (rightSlot.dragging) App.layout.dragRightWidth(rightEdge.startWidth - rightEdge.dragX)
                                Rectangle {
                                    objectName: "workspace.right.resize.line"
                                    anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; bottom: parent.bottom }
                                    width: Theme.cardEdgeLine
                                    radius: width / 2
                                    color: Theme.accent
                                    opacity: edgeDrag.active ? 1 : edgeHover.hovered ? 0.6 : 0
                                    Behavior on opacity { NumberAnimation { duration: Theme.durSwitch } }
                                }
                                HoverHandler { id: edgeHover; cursorShape: Qt.SplitHCursor }
                                DragHandler {
                                    id: edgeDrag
                                    target: null
                                    yAxis.enabled: false
                                    cursorShape: Qt.SplitHCursor
                                    onActiveChanged: {
                                        rightSlot.dragging = edgeDrag.active
                                        if (edgeDrag.active)
                                            rightEdge.startWidth = App.layout.rightWidth
                                        else
                                            App.layout.keepRightWidth()
                                    }
                                }
                            }
                        }
                    }

                    Item { // ⑩
                        id: logSlot
                        objectName: "shell.log"
                        anchors { left: parent.left; right: parent.right; bottom: statusBar.top }
                        // the workspace keeps enough height to work in, the rail to show its buttons
                        readonly property real most: Math.max(Theme.logMinHeight, statusBar.y - Math.max(300, rail.contentHeight))
                        readonly property real panelHeight: Math.round(logSlot.clamped(App.log.height > 0 ? App.log.height : Theme.logHeight))
                        function clamped(h: real): real { return Math.max(Theme.logMinHeight, Math.min(logSlot.most, h)) }
                        // it slides up over the status bar, and down again
                        property real openness: App.log.open ? 1 : 0
                        Behavior on openness { NumberAnimation { duration: Theme.durCollapse; easing.type: Easing.InOutQuad } }
                        height: Math.round(logSlot.openness * logSlot.panelHeight)
                        clip: logSlot.openness < 1

                        /* It takes the keyboard as it opens; closed, the keyboard goes
                         * back to where it was. */
                        property Item before: null
                        Connections {
                            target: App.log
                            function onOpenChanged() {
                                const f = win.activeFocusItem
                                if (App.log.open)
                                    logSlot.before = f
                                else if (f !== null && win.within(f, logSlot)) {
                                    const to = logSlot.before !== null && logSlot.before.visible ? logSlot.before : statusBar.logButton
                                    to.forceActiveFocus()
                                }
                            }
                        }
                        Loader {
                            objectName: "shell.log.loader"
                            anchors { left: parent.left; right: parent.right; top: parent.top }
                            height: logSlot.panelHeight
                            active: App.log.open || logSlot.openness > 0
                            sourceComponent: Component { LogPanel {} }
                        }
                        Item {
                            id: logEdge
                            objectName: "shell.log.resize"
                            visible: App.log.open
                            y: -height / 2
                            height: Theme.cardEdgeHit
                            anchors { left: parent.left; right: parent.right }
                            z: 1
                            Accessible.ignored: true    // the mouse's; the height is no setting
                            property real startHeight: 0
                            readonly property real dragY: logDrag.activeTranslation.y
                            onDragYChanged: if (logDrag.active) App.log.height = logSlot.clamped(logEdge.startHeight - logEdge.dragY)
                            Rectangle {
                                objectName: "shell.log.resize.line"
                                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
                                height: Theme.cardEdgeLine
                                radius: height / 2
                                color: Theme.accent
                                opacity: logDrag.active ? 1 : logEdgeHover.hovered ? 0.6 : 0
                                Behavior on opacity { NumberAnimation { duration: Theme.durSwitch } }
                            }
                            HoverHandler { id: logEdgeHover; cursorShape: Qt.SplitVCursor }
                            DragHandler {
                                id: logDrag
                                target: null
                                xAxis.enabled: false
                                cursorShape: Qt.SplitVCursor
                                onActiveChanged: if (logDrag.active) logEdge.startHeight = logSlot.panelHeight
                            }
                        }
                    }

                    StatusBar { // ⑥
                        id: statusBar
                        objectName: "status"
                        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                    }
                }
            }
        }
    }

    // --- ⑧ dialogs ---------------------------------------------------------

    // each made when it is first opened (showDialog), not with the window --
    // by file name, so not even its type is loaded before then

    Loader { id: newDialog; active: false; source: "NewFileDialog.qml" }
    Loader { id: commentDialog; active: false; source: "CommentDialog.qml" }
    Loader { id: aboutDialog; active: false; source: "AboutDialog.qml" }
    Loader { id: settingsDialog; active: false; source: "SettingsDialog.qml" }
    Loader { id: convertDialog; active: false; source: "ConvertDialog.qml" }
    Loader { id: importAssembliesDialog; active: false; source: "ImportAssembliesDialog.qml" }
    Loader { id: statusDialog; active: false; source: "StatusDialog.qml" }
    Loader { id: stlDialog; active: false; source: "StlExportDialog.qml" }
    Loader { id: optimizeDialog; active: false; source: "OptimizeTurnsDialog.qml" }
    Loader { id: puzzleCadDialog; active: false; source: "PuzzleCadExportDialog.qml" }
    Loader { id: vectorDialog; active: false; source: "VectorExportDialog.qml" }
    Loader { id: imageDialog; active: false; source: "ImageExportDialog.qml" }
    Loader { id: shortcutsDialog; active: false; source: "KeyboardShortcutsDialog.qml" }
    Loader { id: updateDialog; active: false; source: "UpdateDialog.qml" }
    Loader { id: setRangeDialog; active: false; source: "SetRangeDialog.qml" }
    // an edit would cost solutions: said once a session (DocumentController::mayCostSolutions),
    // or each time a voxel edit's are too big for the undo history (mayDropSolutions)
    Loader {
        id: solutionsDialog
        active: false
        sourceComponent: Component {
            ConfirmDialog {
                objectName: "shell.solutionsDialog"
                property bool answered: false
                onAboutToShow: answered = false
                onConfirmed: { answered = true; App.document.resolveSolutionsWarning(true) }
                onClosed: if (!answered) App.document.resolveSolutionsWarning(false)
            }
        }
    }

    // Puzzle ▸ Movement: less play or bevel drops the disassemblies that turn (PuzzleController::setRotationModel)
    Loader {
        id: rotationDropDialog
        active: false
        sourceComponent: Component {
            ConfirmDialog {
                objectName: "puzzle.rotationDropDialog"
                onConfirmed: App.puzzle.confirmRotationModel()
            }
        }
    }

    // Undo or Redo back to less play or bevel drops the disassemblies that turn (DocumentController::mayDropTurns)
    Loader {
        id: turnsDropDialog
        active: false
        sourceComponent: Component {
            ConfirmDialog {
                objectName: "shell.turnsDropDialog"
                property bool answered: false
                onAboutToShow: answered = false
                onConfirmed: { answered = true; App.document.resolveTurnsDrop(true) }
                onClosed: if (!answered) App.document.resolveTurnsDrop(false)
            }
        }
    }

    // Manage ▸ Remove assemblies (C20, PR-32): solution deletion is not undoable
    Loader {
        id: removeSolutionsDialog
        active: false
        sourceComponent: Component {
            ConfirmDialog {
                objectName: "solver.removeDialog"
                onConfirmed: App.solver.removeSolutions(win.removeKind)
                onClosed: {
                    App.solver.previewRemove = -1
                    // the keyboard back where it was (the list), once the dialog has let go
                    Qt.callLater(win.restoreRemoveFocus)
                }
            }
        }
    }
    property int removeKind: -1
    property Item removeReturnFocus: null
    function restoreRemoveFocus(): void {
        const it = win.removeReturnFocus
        win.removeReturnFocus = null
        if (it !== null && it.visible && it.enabled)
            it.forceActiveFocus(App.keyboardCues.navigating ? Qt.TabFocusReason : Qt.OtherFocusReason)
    }
    function askRemoveSolutions(kind: int): void {
        const n = App.solver.removeCount(kind)
        if (n <= 0)
            return
        removeSolutionsDialog.active = true
        const d = removeSolutionsDialog.item as ConfirmDialog
        win.removeKind = kind
        win.removeReturnFocus = win.activeFocusItem
        App.solver.previewRemove = kind
        d.ask(n === 1 ? qsTr("Delete 1 solution?") : qsTr("Delete %1 solutions?").arg(n),
              qsTr("The selected solutions are removed from the problem. Deleted solutions cannot be restored; solving the problem again finds them."),
              qsTr("Delete"))
    }

    function closeConfirmations() {
        for (const l of [solutionsDialog, removeSolutionsDialog, rotationDropDialog, turnsDropDialog])
            if (shown(l))
                (l.item as Dialog).close()
    }

    // Edit colour (C09)
    Loader {
        id: colourDialog
        active: false
        sourceComponent: Component {
            ColourDialog {
                objectName: "entities.editor.colour.chooser"
                onChosen: (c) => App.colours.chooseColour(c)
                onClosed: App.colours.cancelChoose()        // nothing after chosen()
            }
        }
    }

    Loader {
        id: openDialog
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Open puzzle")
                fileMode: FileDialog.OpenFile
                nameFilters: [ qsTr("Puzzle (*.xmpuzzle)"), qsTr("All files (*)") ]
                currentFolder: App.document.folder
                onAccepted: App.document.openFile(selectedFile)
                onRejected: App.document.cancelFlow()
            }
        }
    }
    Loader {
        id: importDialog
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Import PuzzleSolver3D file")
                fileMode: FileDialog.OpenFile
                nameFilters: [ qsTr("PuzzleSolver3D (*.puz)"), qsTr("All files (*)") ]
                currentFolder: App.document.folder
                onAccepted: App.document.importFile(selectedFile)
                onRejected: App.document.cancelFlow()
            }
        }
    }
    Loader {
        id: saveDialog
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Save puzzle as")
                fileMode: FileDialog.SaveFile
                defaultSuffix: "xmpuzzle"
                nameFilters: [ qsTr("Puzzle (*.xmpuzzle)") ]
                currentFolder: App.document.folder
                onAccepted: App.document.saveAsFile(selectedFile)
                onRejected: App.document.cancelFlow()
            }
        }
    }

    // Unsaved changes and drops are asked with the system's own dialog where it
    // has one (NativeDialogs: Windows, macOS), else with the NoticeDialog. That one
    // holds the question either way, and its signals take the answer. `otherLoses`:
    // the other answer gives something up.
    property NoticeDialog nativeQuestion: null
    function askNatively(d: NoticeDialog, text: string, more: string, accept: string, other: string, otherLoses: bool) {
        if (!App.nativeDialogs.available || App.nativeDialogs.asking) {
            d.open()
            return
        }
        nativeQuestion = d
        App.nativeDialogs.ask(win, text, more, accept, other, otherLoses)
    }
    Connections {
        target: App.nativeDialogs
        function onAnswered(choice: int) {
            if (choice === NativeDialogs.Accept)
                win.nativeQuestion.accepted()
            else if (choice === NativeDialogs.Other)
                win.nativeQuestion.otherChosen()
            else
                win.nativeQuestion.rejected()
        }
        function onFailed() { win.nativeQuestion.open() }
    }

    // unsaved changes: Save, Discard or Cancel (DocumentController.resolveDiscard)
    Loader {
        id: discardDialog
        active: false
        sourceComponent: Component {
            NoticeDialog {
                objectName: "shell.discard.dialog"
                title: qsTr("Unsaved changes")
                text: qsTr("The puzzle has unsaved changes.")
                acceptText: qsTr("Save")
                otherText: qsTr("Don’t save")
                cancelText: qsTr("Cancel")
                onAccepted: App.document.resolveDiscard(DocumentController.Save)
                onOtherChosen: App.document.resolveDiscard(DocumentController.Discard)
                onRejected: App.document.resolveDiscard(DocumentController.Cancel)
            }
        }
    }

    // a puzzle dropped while another is open: here, in a window of its own, or not
    Loader {
        id: dropDialog
        active: false
        sourceComponent: Component {
            NoticeDialog {
                id: dropQuestion
                objectName: "shell.drop.dialog"
                cancelText: qsTr("Cancel")
                // without the other answer (the solver runs), the new window is the only one
                onAccepted: App.document.resolveDrop(dropQuestion.otherText.length > 0 ? DocumentController.OpenHere
                                                                                       : DocumentController.OpenInNewWindow)
                onOtherChosen: App.document.resolveDrop(DocumentController.OpenInNewWindow)
                onRejected: App.document.resolveDrop(DocumentController.KeepDocument)
            }
        }
    }
    // a dropped file that cannot be opened
    Loader {
        id: dropNotice
        active: false
        sourceComponent: Component { NoticeDialog { objectName: "shell.drop.notice" } }
    }
    DropArea { // ⑩
        id: dropArea
        objectName: "shell.drop"
        // the whole window, the menu bar too; it takes drags only, no clicks
        parent: win.contentItem.parent
        anchors.fill: parent
        z: 1000
        enabled: win.contentReady && !win.modalOpen
        property string hint
        onEntered: (drag) => {
            if (drag.urls.length === 0) {
                drag.accepted = false
                return
            }
            const path = drag.urls[0].toString()
            dropArea.hint = drag.urls.length > 1 ? qsTr("Drop one puzzle at a time")
                          : qsTr("Open “%1”").arg(decodeURIComponent(path.substring(path.lastIndexOf("/") + 1)))
        }
        onDropped: (drop) => {
            const files = Array.from(drop.urls)     // a copy: the list goes with the drop
            drop.accept(Qt.CopyAction)      // never moved: the file stays where it is
            win.requestActivate()
            // once the drag is over: the program it came from waits for this handler
            Qt.callLater(() => App.document.dropFiles(files))
        }
        Rectangle {
            objectName: "shell.drop.hint"
            visible: dropArea.containsDrag
            anchors { fill: parent; margins: 6; topMargin: win.contentItem.y + 6 }
            radius: Theme.radiusDialog
            color: Qt.alpha(Theme.panel, 0.85)
            border.width: 2
            border.color: Theme.accent
            Text {
                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.width - 40)
                text: dropArea.hint
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: Theme.text
                font.pixelSize: Theme.fontDialogTitle
                font.weight: Font.Bold
            }
        }
    }

    // Messages wait in a queue and open one at a time, once the window is laid
    // out. A file named on the command line is loaded while the window is
    // still being created: a dialog opened then is centred on a window of no
    // size, at the screen's corner and mostly off it. And one file can raise
    // two (an unfinished search, then its comment), which legacy showed in turn.
    // They also wait for the workspace, so the first frames are the window's.
    property var pendingMessages: []
    function showMessage(title: string, text: string) {
        pendingMessages.push({ title: title, text: text })
        showNextMessage()
    }
    function showNextMessage() {
        if (shown(messageDialog) || pendingMessages.length === 0 || win.Overlay.overlay.width <= 0 || !win.contentReady)
            return
        const m = pendingMessages.shift()
        messageDialog.active = true
        const d = messageDialog.item as NoticeDialog
        d.title = m.title
        d.text = m.text
        d.open()
    }
    Connections {
        target: win.Overlay.overlay
        function onWidthChanged() { win.showNextMessage() }
    }
    // and, after the first frame, not before the workspace is in it; what was left
    // for later (App.builds) begins a second after that
    onContentReadyChanged: {
        showNextMessage()
        if (contentReady)
            App.builds.startAfter(1000)
    }

    Loader {
        id: messageDialog
        active: false
        sourceComponent: Component {
            NoticeDialog {
                objectName: "shell.message"
                // wide enough for the lines puzzle files break their comments into (#240)
                widest: 680
                onClosed: Qt.callLater(win.showNextMessage)
            }
        }
    }

    Loader {
        id: internalErrorDialog
        active: false
        sourceComponent: Component {
            NoticeDialog {
                objectName: "shell.internalError"
                title: qsTr("BurrTools — internal error")
                acceptText: qsTr("Quit")
                // closing it ends the program: not by a click that misses it
                closePolicy: Popup.CloseOnEscape
                onAccepted: { win.quitApproved = true; Qt.quit() }
                onRejected: { win.quitApproved = true; Qt.quit() }
            }
        }
    }

    Connections {
        target: App.document
        function onConfirmDiscardRequested(action: string) {
            discardDialog.active = true
            const d = discardDialog.item as NoticeDialog
            d.informativeText = qsTr("Save before you %1?").arg(action)
            // & marks a button's access key on Windows
            win.askNatively(d, d.text, d.informativeText, qsTr("&Save"), qsTr("Do&n't Save"), true)
        }
        function onDropQuestionRequested(name: string, current: string, unsaved: bool, canOpenHere: bool) {
            dropDialog.active = true
            const d = dropDialog.item as NoticeDialog
            d.title = qsTr("Open “%1”?").arg(name)
            d.otherText = canOpenHere ? qsTr("Open in new window") : ""
            d.text = !canOpenHere ? qsTr("The solver is working on “%1” in this window.").arg(current)
                   : unsaved ? qsTr("“%1”, open in this window, has unsaved changes.").arg(current)
                   : qsTr("“%1” is open in this window.").arg(current)
            d.acceptText = !canOpenHere ? qsTr("Open in new window")
                         : unsaved ? qsTr("Save and open here") : qsTr("Open here")
            const own = qsTr("Open in &new window")
            win.askNatively(d, d.title, d.text,
                            !canOpenHere ? own : unsaved ? qsTr("&Save and open here") : qsTr("&Open here"),
                            canOpenHere ? own : "", false)
        }
        function onDropFailed(title: string, text: string) {
            dropNotice.active = true
            const d = dropNotice.item as NoticeDialog
            d.title = title
            d.text = text
            win.askNatively(d, title, text, "", "", false)
        }
        function onNewFileTypeRequested() { win.showDialog(newDialog) }
        // a question about a row or a colour id is void once those may have changed
        function onDocumentReplaced() { win.closeConfirmations() }
        function onHistoryApplied() { win.closeConfirmations() }
        function onOpenFileRequested() { win.showFileDialog(openDialog) }
        function onImportFileRequested() { win.showFileDialog(importDialog) }
        function onSaveAsRequested() { win.showFileDialog(saveDialog) }
        function onQuitApproved() { win.saveGeometry(); win.quitApproved = true; Qt.quit() }
        function onMessageRequested(title: string, text: string) { win.showMessage(title, text) }
    }
    Connections {
        target: App.solver
        function onMessageRequested(title: string, text: string) { win.showMessage(title, text) }
        function onOptimizeRequested() { win.showDialog(optimizeDialog) }
    }

    Connections {
        target: App.commands
        function onAboutRequested() { win.showDialog(aboutDialog) }
        function onCommentRequested() { win.showDialog(commentDialog) }
        function onSettingsRequested() { win.showDialog(settingsDialog) }
        function onConvertRequested() { win.showDialog(convertDialog) }
        function onImportAssembliesRequested() { win.showDialog(importAssembliesDialog) }
        function onStatusRequested() { win.showDialog(statusDialog) }
        function onStlExportRequested() { win.showDialog(stlDialog) }
        function onPuzzleCadExportRequested() { win.showDialog(puzzleCadDialog) }
        function onVectorExportRequested() { win.showDialog(vectorDialog) }
        function onImageExportRequested() { win.showDialog(imageDialog) }
        function onShortcutsHelpRequested() { win.showDialog(shortcutsDialog) }
        function onFullScreenToggleRequested() {
            if (win.visibility === Window.FullScreen) {
                win.visibility = win.restoreVisibility
            } else {
                win.restoreVisibility = win.visibility
                win.showFullScreen()
            }
        }
    }

    Connections {
        target: App.puzzle
        function onRotationDropRequested(title: string, text: string, confirm: string) {
            // the semicolon: a line that starts with ( goes on from the one before
            rotationDropDialog.active = true;
            (rotationDropDialog.item as ConfirmDialog).ask(title, text, confirm)
        }
    }

    Connections {
        target: App.document
        function onTurnsDropRequested(title: string, text: string, confirm: string) {
            turnsDropDialog.active = true;
            (turnsDropDialog.item as ConfirmDialog).ask(title, text, confirm)
        }
        function onSolutionsWarningRequested(tooBigToKeep: bool) {
            solutionsDialog.active = true
            const d = solutionsDialog.item as ConfirmDialog
            if (tooBigToKeep)
                d.ask(qsTr("Solutions too large to keep for Undo"),
                      qsTr("This edit removes the stored solutions of the problems it touches. Undo usually brings them back, but these are too large to keep in memory, so they are lost, and saving then removes them from the file. Solving the problem again finds them."),
                      qsTr("Continue"))
            else
                d.ask(qsTr("Changes remove stored solutions"),
                      qsTr("This change removes the stored solutions of the problems it touches, and saving then removes them from the file. Solving the problem again finds them; Undo and Redo do not bring them back.\n\nThis warning appears once a session. Later edits, undos and redos like it remove solutions without asking."),
                      qsTr("Continue"))
        }
    }
    Connections {
        target: App.colours
        // the colours changed under the chooser: its answer would go to another
        function onChooserCancelled() {
            if (win.shown(colourDialog))
                (colourDialog.item as ColourDialog).close()
        }
        function onChooserRequested(title: string, initial: color) {
            colourDialog.active = true
            const d = colourDialog.item as ColourDialog
            d.title = title
            d.start(initial)
        }
    }

    // Help > Check for updates and the check at launch (UpdateController)
    Connections {
        target: App.updates
        function onOffer(heading: string, notes: string, url: string, canSkip: bool) {
            updateDialog.active = true
            const d = updateDialog.item as UpdateDialog
            d.show(heading, notes, url, canSkip)
        }
        function onMessage(title: string, text: string) { win.showMessage(title, text) }
    }

    Connections {
        target: App
        function onInternalError(message: string) {
            internalErrorDialog.active = true
            const d = internalErrorDialog.item as NoticeDialog
            d.text = message
            d.open()
        }
    }
}

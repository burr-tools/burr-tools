import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import BurrTools.Test
import BurrTools.Ui

// The shell (C00, C10, C11, C15) checked through the real Main.qml, by the
// spec's object ids (test plan section 1).
TestCase {
    id: tc
    name: "Shell"
    when: windowShown

    Component { id: mainComponent; Main {} }

    property var win

    function init() {
        // any QML warning (a binding error, an undefined name) fails the case --
        // except two the headless platform gives: it renders with the software
        // backend, where the 3D view's QQuickRhiItem cannot draw (rendering is
        // tested separately, with an offscreen QRhi), and on Linux it cannot
        // grab the keyboard for a menu that opens as a window of its own, or tell
        // the window manager a size limit that changes
        failOnWarning(/^(?!No QRhi found for window|This plugin does not support grabbing the keyboard|This plugin does not support propagateSizeHints|QUnifiedTimer::stopAnimationDriver: driver is not running).*/)
        App.layout.workspace = LayoutController.Entities
        App.layout.leftCollapsed = false
        App.layout.rightCollapsed = false
        win = createTemporaryObject(mainComponent, tc)
        verify(win !== null, "Main.qml failed to load")
        win.width = 1600
        win.height = 1000
        waitForRendering(win.contentItem)
        tryVerify(() => win.contentReady, 5000)       // made after the first frame
    }

    function cleanup() {
        App.settings.tooltips = true
        App.settings.density = "standard"
        App.settings.showMenuBar = true
        App.viewport.navMode = "orbit"
        if (App.layout.focus !== LayoutController.FocusNone)
            App.layout.escape()
    }

    function item(name) {
        const o = findChild(win.contentItem, name)
        verify(o !== null, "no item " + name)
        return o
    }

    // the messages a file opens with (its comment) are modal: closed, as a user would first
    function closeMessages() {
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                return
            m.close()
        }
    }

    function openExample(name) {
        App.document.openFile(Qt.resolvedUrl("../../../examples/" + name + ".xmpuzzle"))
        closeMessages()
    }

    function test_menuBarHoldsTheMenusInOrder() {
        // T-C00-1, as menus only (native menu bars hold no direct buttons):
        // headless there is no native bar, so this is the Qt Quick one
        const bar = win.menuBar
        verify(bar !== null)
        const keys = ["file", "edit", "view", "export", "help"]
        compare(bar.count, keys.length)
        for (let i = 0; i < keys.length; i++)
            compare(bar.menuAt(i).objectName, "shell.menu." + keys[i])

        // legacy's top-level buttons are items now, Settings is in File
        const items = (menu) => {
            const out = []
            for (let i = 0; i < menu.count; i++)
                if (menu.itemAt(i).objectName.length > 0)
                    out.push(menu.itemAt(i).objectName)
            return out
        }
        verify(items(bar.menuAt(0)).indexOf("shell.menuitem.settings") >= 0)
        verify(items(bar.menuAt(1)).indexOf("shell.menuitem.editcomment") >= 0)
        // Status is in View, but on macOS in File with Cmd+I, where Mac apps keep Get Info
        verify(items(bar.menuAt(Qt.platform.os === "osx" ? 0 : 2)).indexOf("shell.menuitem.status") >= 0)
        verify(items(bar.menuAt(4)).indexOf("shell.menuitem.about") >= 0)

        // no gear and no file name in the window: the title bar names the file
        compare(findChild(win.contentItem, "shell.settings"), null)
        compare(findChild(win.contentItem, "shell.filename"), null)
    }

    function test_menuItemsRunTheirCommands() {
        const bar = win.menuBar
        const edit = bar.menuAt(1)
        let undo = null
        for (let i = 0; i < edit.count; i++)
            if (edit.itemAt(i).objectName === "shell.menuitem.edit.undo")
                undo = edit.itemAt(i)
        verify(undo !== null)
        verify(!undo.enabled)                      // nothing to undo
        // the item shows its shortcuts; it owns the key only on macOS
        compare(undo.action.shortcutText, Qt.platform.os === "osx" ? "⌘Z" : "Ctrl+Z")
        if (Qt.platform.os !== "osx")
            compare(undo.action.shortcut, "")
        openExample("PelikanBurr")
        App.commands.blocked = true                // as while a dialog is open
        verify(!bar.menuAt(0).itemAt(0).enabled)
        App.commands.blocked = false
        verify(bar.menuAt(0).itemAt(0).enabled)
    }

    // the column animates, not what is in it: the card is laid out once
    function test_aCardKeepsItsWidthWhileItsColumnMoves_data() {
        return [
            { tag: "entities left", ws: LayoutController.Entities, card: "entities.shapes", slot: "workspace.left", left: true },
            { tag: "entities right", ws: LayoutController.Entities, card: "entities.editor", slot: "workspace.right", left: false },
            { tag: "puzzle left", ws: LayoutController.Puzzle, card: "puzzle.left", slot: "workspace.left", left: true },
            { tag: "puzzle right", ws: LayoutController.Puzzle, card: "puzzle.right", slot: "workspace.right", left: false },
        ]
    }
    function test_aCardKeepsItsWidthWhileItsColumnMoves(data) {
        App.layout.workspace = data.ws
        const setCollapsed = (c) => { if (data.left) App.layout.leftCollapsed = c; else App.layout.rightCollapsed = c }
        const slot = item(data.slot)
        setCollapsed(true)
        tryVerify(() => !slot.animating, 2000)
        const rail = slot.width

        setCollapsed(false)
        const card = item(data.card)
        const full = data.left ? App.layout.leftWidth : App.layout.rightWidth
        compare(card.width, full, "at its width from the start")
        let between = 0
        while (slot.animating) {
            if (slot.width > rail + 1 && slot.width < full - 1)
                between++
            compare(card.width, full, "and all the way")
            // against the column's fixed edge: it does not slide
            const x = card.mapToItem(slot, 0, 0).x
            compare(x, data.left ? 0 : slot.width - card.width)
            wait(10)
        }
        verify(between > 0, "the column did animate")
        compare(slot.width, full)
        verify(!slot.clip, "only clipped while moving")
        App.layout.workspace = data.ws
    }

    function test_aColumnSentBackAtOnceLeavesItsCardRight() {
        const slot = item("workspace.right")
        const card = item("entities.editor")
        const width = App.layout.rightWidth
        App.layout.toggleFocus2d()
        App.layout.toggleFocus2d()                       // before the column moved
        tryVerify(() => !slot.animating, 2000)
        compare(slot.width, width)
        compare(card.width, width)
    }

    // the app opens in Entities: Puzzle's cards are left for later (App.builds) --
    // made at once when Puzzle shows first, then kept
    function test_thePuzzleCardsAreMadeWhenPuzzleFirstShows() {
        App.builds.startAfter(60000)                    // held
        wait(50)
        compare(findChild(win.contentItem, "puzzle.left"), null)
        compare(findChild(win.contentItem, "puzzle.right"), null)
        App.layout.workspace = LayoutController.Puzzle
        const left = findChild(win.contentItem, "puzzle.left")
        verify(left !== null, "made in the switch, not a frame later")
        verify(left.visible)
        verify(item("puzzle.right").visible)
        App.layout.workspace = LayoutController.Entities
        waitForRendering(win.contentItem)
        compare(item("puzzle.left"), left, "kept, not made again")
        verify(!left.visible)
    }
    // or, unseen, in the background once the queue starts: a card at a time, each
    // over several frames (an asynchronous Loader), Entities answering meanwhile
    function test_thePuzzleCardsAreMadeInTheBackground() {
        App.builds.startAfter(60000)
        wait(50)
        compare(findChild(win.contentItem, "puzzle.left"), null)
        const leftLoader = item("puzzle.left.loader")
        const rightLoader = item("puzzle.right.loader")
        const order = []
        const onLeft = () => order.push("left " + leftLoader.status)
        const onRight = () => order.push("right " + rightLoader.status)
        leftLoader.statusChanged.connect(onLeft)
        rightLoader.statusChanged.connect(onRight)
        App.builds.startAfter(0)
        tryVerify(() => leftLoader.status === Loader.Ready && rightLoader.status === Loader.Ready, 5000)
        leftLoader.statusChanged.disconnect(onLeft)
        rightLoader.statusChanged.disconnect(onRight)
        // Loading (2), then Ready (1): one card begins after the other is done
        const seen = order.join(", ")
        verify(seen === "left 2, left 1, right 2, right 1" || seen === "right 2, right 1, left 2, left 1", seen)
        compare(App.layout.workspace, LayoutController.Entities)
        verify(!item("puzzle.left").visible)
        tryVerify(() => App.builds.idle, 5000)
        App.layout.workspace = LayoutController.Puzzle
        waitForRendering(win.contentItem)
        verify(item("puzzle.left").visible)
    }

    // the Solver's cards the same way: made when Solver first shows ...
    function test_theSolverCardsAreMadeWhenSolverFirstShows() {
        App.builds.startAfter(60000)                    // held
        wait(50)
        compare(findChild(win.contentItem, "solver.left"), null)
        compare(findChild(win.contentItem, "solver.right"), null)
        App.layout.workspace = LayoutController.Solver
        const left = findChild(win.contentItem, "solver.left")
        verify(left !== null, "made in the switch, not a frame later")
        verify(left.visible)
        verify(item("solver.right").visible)
        App.layout.workspace = LayoutController.Entities
        waitForRendering(win.contentItem)
        compare(item("solver.left"), left, "kept, not made again")
        verify(!left.visible)
    }
    // ... or in the background, after Puzzle's: no Solver card begins before
    // both of Puzzle's are done
    function test_theSolverCardsAreMadeAfterPuzzles() {
        App.builds.startAfter(60000)
        wait(50)
        compare(findChild(win.contentItem, "solver.left"), null)
        const names = ["puzzle.left", "puzzle.right", "solver.left", "solver.right"]
        const loaders = names.map(n => item(n + ".loader"))
        const order = []
        const watchers = loaders.map((l, i) => () => order.push(names[i] + " " + l.status))
        loaders.forEach((l, i) => l.statusChanged.connect(watchers[i]))
        App.builds.startAfter(0)
        tryVerify(() => loaders.every(l => l.status === Loader.Ready), 8000)
        loaders.forEach((l, i) => l.statusChanged.disconnect(watchers[i]))
        const firstSolver = order.findIndex(s => s.startsWith("solver."))
        const puzzleDone = order.filter((s, i) => s.startsWith("puzzle.") && s.endsWith(" 1") && i < firstSolver)
        compare(puzzleDone.length, 2, order.join(", "))
        compare(App.layout.workspace, LayoutController.Entities)
        verify(!item("solver.left").visible)
        tryVerify(() => App.builds.idle, 5000)
    }

    function test_railSwitchesWorkspaces() {
        // T-C15-1/2
        verify(item("rail-entities").selected)
        mouseClick(item("rail-puzzle"))
        compare(App.layout.workspace, LayoutController.Puzzle)
        verify(item("rail-puzzle").selected)
        verify(!item("rail-entities").selected)
        verify(item("puzzle.left").visible)
        verify(!item("entities.shapes").visible)
        mouseClick(item("rail-solver"))
        compare(App.layout.workspace, LayoutController.Solver)
        verify(item("solver.right").visible)
        mouseClick(item("rail-entities"))
        verify(item("entities.shapes").visible)
    }

    function test_collapseAndExpandTheCards() {
        // AC-C11-01/04: rails replace the cards, the centre takes the room
        const centre = item("entities.viewport")
        const before = centre.width
        mouseClick(item("entities.shapes.collapse"))
        verify(App.layout.leftCollapsed)
        tryCompare(item("workspace.left"), "width", 48, 1000)
        verify(item("workspace.left.rail").visible)
        tryVerify(() => centre.width > before + 200, 1000)

        mouseClick(item("workspace.left.rail.expand"))
        verify(!App.layout.leftCollapsed)
        tryCompare(item("workspace.left"), "width", 320, 1000)
    }

    function test_collapseAndExpandKeepTheKeyboardOnTheirButton() {
        // Space on the focused collapse button collapses the card, and the
        // keyboard is then on the rail's expand button: Space again expands
        activate(win)
        const collapse = item("entities.shapes.collapse")
        for (let i = 0; i < 40 && !collapse.activeFocus; i++)
            keyClick(Qt.Key_Tab)
        verify(collapse.activeFocus, "Tab reaches the collapse button")
        keyClick(Qt.Key_Space)
        verify(App.layout.leftCollapsed)
        const expand = item("workspace.left.rail.expand")
        tryVerify(() => expand.activeFocus, 1000)
        verify(expand.visualFocus)                       // still the keyboard's, ring and all
        keyClick(Qt.Key_Space)
        verify(!App.layout.leftCollapsed)
        tryVerify(() => collapse.activeFocus, 1000)
    }

    function test_tabGoesOnFromTheButtonLastClicked() {
        // a mouse click makes the button the keyboard's starting point (no ring)
        activate(win)
        const entities = item("rail-entities")
        const puzzle = item("rail-puzzle")
        mouseClick(entities)
        verify(entities.activeFocus)
        verify(!entities.visualFocus)
        keyClick(Qt.Key_Tab)
        verify(puzzle.activeFocus)
        verify(puzzle.visualFocus)
        // the 3D toolbar is one roving stop whose buttons take no focus on a
        // click (C20 sticky focus): the keyboard stays where it was
        mouseClick(item("entities.viewport.toolbar.pan"))
        verify(puzzle.activeFocus)
        App.viewport.navMode = "orbit"
    }

    function test_theVoxelTypeChipIsNoTabStop() {
        // read-only: Tab passes it by; assistive tech still reads its note
        const chip = item("entities.editor.voxelType")
        verify(!chip.activeFocusOnTab)
        verify(chip.Accessible.description.length > 0)
    }

    function test_theCollapsedShapesCardStillListsTheShapes_data() {
        return [ { tag: "standard", density: "standard" }, { tag: "minimal", density: "minimal" } ]
    }
    function test_theCollapsedShapesCardStillListsTheShapes(data) {
        // the rail keeps a chip per shape -- colour and id -- that selects it
        App.settings.density = data.density
        openExample("PelikanBurr")
        verify(App.shapes.count > 1)
        App.shapes.select(0)
        App.layout.leftCollapsed = true
        // while the column still narrows, the chips already have their own
        // width (they neither stretch nor shrink with the animation)
        tryVerify(() => findChild(win.contentItem, "entities.shapes.rail.chip.0") !== null, 1000)
        const first = item("entities.shapes.rail.chip.0")
        if (item("workspace.left").width > Theme.collapsedRail + 20)
            compare(first.width, Theme.collapsedRail - 14)
        tryCompare(item("workspace.left"), "width", Theme.collapsedRail, 1000)
        const list = item("entities.shapes.rail.list")
        verify(list.visible)
        tryCompare(list, "count", App.shapes.count, 1000)
        waitForRendering(win.contentItem)

        const row = item("entities.shapes.rail.row.1")
        const chip = item("entities.shapes.rail.chip.1")
        const rail = item("workspace.left")
        const r = chip.mapToItem(rail, 0, 0)
        verify(r.x >= 0 && r.x + chip.width <= rail.width, "the chip fits the rail")
        mouseClick(row)
        compare(App.shapes.selected, 1)
        verify(row.selected)
        verify(!item("entities.shapes.rail.row.0").selected)

        // the other workspaces' rails have no shapes
        App.layout.workspace = LayoutController.Puzzle
        verify(!list.visible)
    }

    function test_theShellFollowsTheDensity_data() {
        // density.md section 1 and 2, outside the cards
        return [
            { tag: "standard", density: "standard", button: 28, status: 11.5, toolbar: 44 },
            { tag: "minimal", density: "minimal", button: 26, status: 11, toolbar: 32 },
        ]
    }
    function test_theShellFollowsTheDensity(data) {
        App.settings.density = data.density
        const minimal = data.density === "minimal"
        waitForRendering(win.contentItem)

        // the workspace rail: Minimal turns the caption, reading top to bottom,
        // and the button is as tall as it, inside the 44 dp rail
        for (const n of ["rail-entities", "rail-puzzle", "rail-solver"]) {
            const b = item(n)
            const caption = findChild(b, "caption")
            verify(caption.visible, n)
            compare(caption.rotation, minimal ? 90 : 0, n)
            verify(b.width <= Theme.workspaceRail, n)
            if (minimal)
                verify(b.height >= caption.implicitWidth + 22, n + " holds its caption")
        }
        // the menu button (the menu bar hidden): Minimal shows its icon alone
        App.settings.showMenuBar = false
        const menu = item("rail-menu")
        if (menu.visible) {
            compare(findChild(menu, "caption").visible, !minimal)
            compare(menu.Accessible.name, "Menu")
            compare(menu.tip, "All menus")
        }

        // Shapes' New: "+" alone in Minimal, square; named for assistive tech either way
        const add = item("entities.shapes.new")
        compare(add.text, minimal ? "+" : "+ New")
        if (minimal)
            compare(add.width, add.height)
        compare(add.Accessible.name, "New shape")

        // buttons, the status bar's text, the 3D toolbar
        compare(item("entities.shapes.new").height, 26)              // small in both
        compare(Theme.button, data.button)
        // a font's pixel size is whole: 11.5 is drawn at 12
        compare(item("status.text").font.pixelSize, Math.round(data.status))
        compare(item("status.cursor").font.pixelSize, Math.round(data.status))
        compare(item("entities.viewport.toolbar.orbit").height, data.toolbar)
    }

    function test_columnWidthsAtTheReferenceSize() {
        // T-DEN-2 at Standard density, 1600 dp wide
        tryCompare(item("workspace.left"), "width", 320, 1000)
        tryCompare(item("workspace.right"), "width", 340, 1000)
        tryVerify(() => Math.abs(item("entities.viewport").width - 864) < 1, 1000)
    }

    function test_focusModesUseTheRails() {
        App.layout.toggleFocus3d()
        tryCompare(item("workspace.left"), "width", 48, 1000)
        tryCompare(item("workspace.right"), "width", 48, 1000)
        verify(item("workspace.right.rail").visible)
        verify(App.layout.escape())
        tryCompare(item("workspace.right"), "width", 340, 1000)

        mouseClick(item("entities.editor.focus2d"))
        compare(App.layout.focus, LayoutController.Focus2d)
        // the editor takes 80 % of what the 3D view's 360 dp leave, the view the rest (2026-10-28)
        const share = win.contentItem.width - 60 - 2 * 4 - 2 * 4 - 48 - 360
        tryVerify(() => Math.abs(item("entities.viewport").width - (360 + 0.2 * share)) < 1, 1000)
        tryVerify(() => Math.abs(item("workspace.right").width - 0.8 * share) < 1, 1000)
        App.layout.escape()
    }

    function test_loadingAFileFillsTheShapesListAndStatus() {
        openExample("PelikanBurr")
        compare(App.document.fileName, "PelikanBurr.xmpuzzle")
        // the window title names the document as the platform does
        if (Qt.platform.os === "windows")
            compare(win.title, "PelikanBurr - BurrTools")
        else if (Qt.platform.os === "osx")
            compare(win.title, "PelikanBurr")
        else
            compare(win.title, "PelikanBurr – BurrTools")
        verify(App.shapes.count > 1)
        const list = item("entities.shapes.list")
        tryVerify(() => list.count === App.shapes.count, 1000)
        verify(item("status.text").text.indexOf("S1") >= 0)

        // selecting a row updates the selection and the status sentence
        const row = findChild(list, "entities.shapes.row.1")
        verify(row !== null)
        mouseClick(row)
        compare(App.shapes.selected, 1)
        verify(item("status.text").text.indexOf("S2") >= 0)
    }

    // Tab from the window's start round to it again: every stop, in order
    function tabStops() {
        win.requestActivate()
        tryVerify(() => win.active, 3000)
        win.contentItem.forceActiveFocus()
        const stops = []
        for (let i = 0; i < 80; i++) {
            keyClick(Qt.Key_Tab)
            const f = win.activeFocusItem
            verify(f !== null, "Tab left the focus nowhere after " + stops.map(s => s.name).join(", "))
            // not yet in the chain: the root, or (Qt before 6.12) the focus
            // scope that forceActiveFocus left the focus on (the workspace's
            // Loader), which takes none from Tab
            if (f === win.contentItem || (stops.length === 0 && !f.activeFocusOnTab))
                continue
            if (stops.length > 0 && f === stops[0].item)
                break
            stops.push({ item: f, name: f.objectName })
        }
        return stops
    }

    function test_tabStopsOnlyOnControlsInReadingOrder_data() {
        return [
            { tag: "cards", rails: false, order: [
                "rail-entities", "rail-puzzle", "rail-solver",
                "entities.shapes.new", "entities.shapes.collapse", "entities.shapes.row.0",
                // the inspector: Transform open, its buttons one stop (RovingFocus:
                // the arrows move between them), the others closed
                "entities.inspector.transform.header", "entities.transform.flip.x",
                "entities.inspector.fit.header", "entities.inspector.repair.header",
                "entities.viewport.toolbar", "entities.viewport.surface",
                "entities.editor.focus2d", "entities.editor.collapse",
                // the tool strip and the planes are one stop each; Area a toggle of its own
                "entities.editor.tools.group", "entities.editor.tool.area",
                // Mirror and Span one stop each (← / → between X, Y, Z), then the
                // layer strip, on its current layer's chip (the top one here)
                "entities.editor.mirror.x", "entities.editor.span.x", "entities.editor.layer.8",
                // the planes below the grid (user decision 2026-10-28)
                "entities.editor.grid", "entities.editor.plane.group",
                "entities.editor.size.applyAll",
                "entities.editor.size.x.input", "entities.editor.size.y.input", "entities.editor.size.z.input",
                "entities.editor.colour.info", "entities.editor.colour.add", "entities.editor.colour.more",
                "entities.editor.colour.palette" ] },
            { tag: "rails", rails: true, order: [
                "rail-entities", "rail-puzzle", "rail-solver",
                "workspace.left.rail.expand", "entities.shapes.rail.row.0", "entities.shapes.rail.new",
                "entities.viewport.toolbar", "entities.viewport.surface",
                "workspace.right.rail.expand" ] },
        ]
    }
    function test_tabStopsOnlyOnControlsInReadingOrder(data) {
        // WCAG 2.4.3 / 2.1.1: Tab reaches every control once, in the order the
        // eye reads the window (rail, left card, 3D toolbar, right card), and
        // stops on nothing that does nothing -- no chip, label, read-only voxel
        // type, row action (the list is one stop; its keys and menu have
        // those) or disabled button. The 3D canvas is one (its keys, P5), after
        // the toolbar. A phase that adds a control adds it here, where it belongs.
        openExample("PelikanBurr")
        // the puzzle's comment comes up in a message: out of the way
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
        App.shapes.select(0)
        // the sections' open state persists: set here, whatever ran before
        App.inspector.transformOpen = true
        App.inspector.fitOpen = false
        App.inspector.repairOpen = false
        App.layout.leftCollapsed = data.rails
        App.layout.rightCollapsed = data.rails
        wait(400)                                          // the columns' animation
        const stops = tabStops()
        compare(stops.map(s => s.name), data.order)
        for (const s of stops) {
            verify(s.item.visible && s.item.enabled, s.name + " is a stop but hidden or disabled")
            verify(s.item.Accessible.name.length > 0, s.name + " has no accessible name")
        }
    }

    function test_themeSwitchRecolours() {
        App.settings.theme = "light"
        compare(Theme.dark, false)
        compare(win.color, Theme.bg)
        App.settings.theme = "dark"
        compare(Theme.dark, true)
        compare(win.color, Theme.bg)
        App.settings.theme = "system"
    }

    function test_voxelTypeChipIsReadOnly() {
        // AC-C14-01
        const chip = item("entities.editor.voxelType")
        verify(chip.visible)
        App.document.newDocument(2)
        compare(App.document.gridTypeName, "Spheres")
        App.document.newDocument(0)
    }

    function menuItem(menu, key) {
        for (let i = 0; i < menu.count; i++)
            if (menu.itemAt(i).objectName === "shell.menuitem." + key)
                return menu.itemAt(i)
        return null
    }

    function test_menusShowUpToTwoShortcuts() {
        if (Qt.platform.os === "osx")
            skip("the system menu shows one key equivalent")
        const file = win.menuBar.menuAt(0)
        compare(menuItem(file, "file.open").action.shortcutText, "Ctrl+O / F3")
        compare(menuItem(file, "file.save").action.shortcutText, "Ctrl+S / F2")
        compare(menuItem(file, "file.new").action.shortcutText, "Ctrl+N")
        compare(menuItem(file, "file.convert").action.shortcutText, "")
        const redo = menuItem(win.menuBar.menuAt(1), "edit.redo")
        compare(redo.action.shortcutText, "Ctrl+Shift+Z / Ctrl+Y")
    }

    function test_hidingTheMenuBarMovesTheMenusToTheRail() {
        if (!App.commands.menuBarHideable)
            skip("macOS keeps the system menu bar")
        const toggle = menuItem(win.menuBar.menuAt(2), "view.menuBar")
        verify(toggle !== null)
        verify(toggle.checkable && toggle.checked)
        const railMenu = item("rail-menu")
        verify(!railMenu.visible)

        toggle.action.trigger()
        verify(!App.settings.showMenuBar)
        verify(!win.menuBar.visible)
        tryVerify(() => railMenu.visible, 1000)
        verify(!toggle.checked)

        // the rail's menu holds every top-level menu as a submenu
        const popup = findChild(railMenu, "rail-menu.popup")
        verify(popup !== null)
        waitForRendering(win.contentItem)       // the button has just appeared
        mouseClick(railMenu)
        tryVerify(() => popup.opened, 2000)
        compare(popup.count, 5)
        const keys = ["file", "edit", "view", "export", "help"]
        for (let i = 0; i < keys.length; i++)
            compare(popup.menuAt(i).objectName, "rail-menu." + keys[i])
        // and its items run commands like the bar's
        const showAgain = menuItem(popup.menuAt(2), "view.menuBar")
        verify(showAgain !== null && !showAgain.checked)
        popup.close()
        showAgain.action.trigger()
        verify(App.settings.showMenuBar)
        verify(win.menuBar.visible)
        tryVerify(() => !railMenu.visible, 1000)
    }

    function test_shortcutsWorkWithTheMenuBarHidden() {
        if (!App.commands.menuBarHideable)
            skip("macOS keeps the system menu bar")
        App.settings.showMenuBar = false
        // every key binding is on the window, none on the hidden menu items
        const shortcuts = findChild(win, "shell.shortcuts")
        let save = null
        for (let i = 0; i < shortcuts.count; i++)
            if (shortcuts.objectAt(i).sequences.indexOf("Ctrl+S") >= 0)
                save = shortcuts.objectAt(i)
        verify(save !== null && save.enabled)
        App.settings.showMenuBar = true
    }

    // keys reach the focused window; Main is a window of its own
    function activate(w) {
        w.requestActivate()
        tryVerify(() => w.active, 3000)
    }

    function test_altUnderlinesTheMenuBarAccessKeys() {
        // proposal 1 in the window: the bar's labels underline their access
        // key while the keyboard drives the menus
        if (Qt.platform.os === "osx")
            skip("macOS menus have no access keys")
        if (App.keyboardCues.showAccessKeys)
            skip("this system underlines access keys always")
        activate(win)
        const fileItem = win.menuBar.itemAt(0)
        compare(fileItem.contentItem.text, "File")
        keyPress(Qt.Key_Alt)
        verify(App.keyboardCues.showAccessKeys)
        compare(fileItem.contentItem.text, "<u>F</u>ile")
        keyRelease(Qt.Key_Alt)
        keyClick(Qt.Key_Escape)
        verify(!App.keyboardCues.showAccessKeys)
        compare(fileItem.contentItem.text, "File")
        // the mouse ends it too
        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        mouseClick(item("entities.viewport"), 20, 300)
        verify(!App.keyboardCues.showAccessKeys)
    }

    function test_altOpensTheRailMenuWhileTheMenuBarIsHidden() {
        // View > Show menu bar off: an Alt tap opens the rail's menu (never
        // the menu bar), a menu's access key its submenu; Esc or another tap
        // closes it
        if (!App.commands.menuBarHideable)
            skip("macOS keeps the system menu bar")
        App.settings.showMenuBar = false
        activate(win)
        const railMenu = item("rail-menu")
        tryVerify(() => railMenu.visible, 1000)
        waitForRendering(win.contentItem)
        const popup = findChild(railMenu, "rail-menu.popup")

        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        verify(App.keyboardCues.menuArmed)
        tryVerify(() => popup.opened, 2000)
        verify(!win.menuBar.visible)
        compare(findChild(popup.itemAt(0), "label").text, "<u>F</u>ile")
        // the access key opens that submenu
        keyClick(Qt.Key_X)
        tryVerify(() => popup.menuAt(3).opened, 2000)
        compare(popup.menuAt(3).objectName, "rail-menu.export")
        verify(!win.menuBar.visible)
        popup.menuAt(3).close()
        popup.close()
        tryVerify(() => !popup.visible, 2000)

        // a second tap closes it
        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        tryVerify(() => popup.opened, 2000)
        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        tryVerify(() => !popup.visible, 2000)
        verify(!App.keyboardCues.menuArmed)

        // Alt with the key at once opens the submenu directly
        keyClick(Qt.Key_V, Qt.AltModifier)
        tryVerify(() => popup.menuAt(2).opened, 2000)
        verify(!win.menuBar.visible)
        popup.menuAt(2).close()
        popup.close()
        tryVerify(() => !popup.visible, 2000)

        // Alt held through a click is no tap: nothing opens
        keyPress(Qt.Key_Alt)
        mouseClick(item("entities.viewport"), 20, 300, Qt.LeftButton, Qt.AltModifier)
        keyRelease(Qt.Key_Alt)
        verify(!App.keyboardCues.menuArmed)
        verify(!popup.visible)
    }

    function test_leavingTheRailMenuClosesItsSubmenusToo() {
        // opened by Alt with a submenu open: a second tap, or a click in the
        // window outside them, closes both
        if (!App.commands.menuBarHideable)
            skip("macOS keeps the system menu bar")
        App.settings.showMenuBar = false
        activate(win)
        const railMenu = item("rail-menu")
        tryVerify(() => railMenu.visible, 1000)
        waitForRendering(win.contentItem)
        const popup = findChild(railMenu, "rail-menu.popup")
        const exportMenu = popup.menuAt(3)

        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        keyClick(Qt.Key_X)
        tryVerify(() => exportMenu.opened, 2000)
        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        tryVerify(() => !exportMenu.visible && !popup.visible, 2000)

        keyPress(Qt.Key_Alt)
        keyRelease(Qt.Key_Alt)
        keyClick(Qt.Key_X)
        tryVerify(() => exportMenu.opened, 2000)
        mouseClick(item("entities.viewport"), 300, 400)
        tryVerify(() => !exportMenu.visible && !popup.visible, 2000)
    }

    function test_theWindowOpensWhereItWasLeft() {
        // proposal 3 through Main.qml: a saved place on this screen comes back
        const screen = Qt.application.screens[0]
        App.settings.saveWindowGeometry(screen.virtualX + 10, screen.virtualY + 20, 980, 660, false)
        const w = createTemporaryObject(mainComponent, tc)
        waitForRendering(w.contentItem)
        compare(w.x, screen.virtualX + 10)
        compare(w.y, screen.virtualY + 20)
        compare(w.width, Math.min(980, screen.width))      // the headless screen is 800 wide
        compare(w.height, 660)
        compare(w.visibility, Window.Windowed)
    }

    function test_maximisedComesBackMaximised() {
        App.settings.saveWindowGeometry(0, 0, 0, 0, true)
        const w = createTemporaryObject(mainComponent, tc)
        tryCompare(w, "visibility", Window.Maximized, 2000)
        App.settings.saveWindowGeometry(0, 0, 1000, 700, false)
    }

    function test_fullScreenSavesOnlyWhatItReturnsTo() {
        // leaving full screen returns to the window it came from: saving in
        // full screen keeps the windowed place and records whether that was
        // maximised, never the full-screen size
        App.settings.saveWindowGeometry(30, 40, 990, 670, false)
        win.restoreVisibility = Window.Maximized
        win.showFullScreen()
        tryCompare(win, "visibility", Window.FullScreen, 2000)
        win.saveGeometry()
        const g = App.settings.windowGeometry()
        compare(g.x, 30)
        compare(g.width, 990)
        verify(g.maximized)
        win.showNormal()
        App.settings.saveWindowGeometry(0, 0, 1000, 700, false)
    }

    function test_anOpenMenuTakesEscBeforeTheLayout() {
        // proposal 5: Esc closes the menu and leaves focus mode alone
        App.layout.toggleFocus3d()
        compare(App.layout.focus, LayoutController.Focus3d)
        const esc = findChild(win, "shell.escape")
        verify(esc !== null)
        verify(esc.enabled)

        const menu = win.menuBar.menuAt(0)
        verify(menu.closePolicy & Popup.CloseOnEscape)
        menu.open()
        tryVerify(() => menu.opened, 2000)
        verify(win.openPopups > 0)
        verify(!esc.enabled)                  // the window's Esc waits for the menu

        activate(win)
        keyClick(Qt.Key_Escape)               // reaches whichever window has the keys
        if (menu.visible)
            menu.close()                      // the menu's own window had them: close it as Esc would
        tryVerify(() => !menu.visible, 2000)
        tryVerify(() => esc.enabled, 2000)
        compare(App.layout.focus, LayoutController.Focus3d)     // still focused
        App.layout.escape()
        compare(App.layout.focus, LayoutController.FocusNone)
    }

    // --- tooltips (PR-14) ---------------------------------------------------------

    function test_tooltipsWaitHalfASecondAndFollowTheSetting() {
        const orbit = item("entities.viewport.toolbar.orbit")
        const tip = orbit.toolTip
        const t0 = Date.now()
        mouseMove(orbit, orbit.width / 2, orbit.height / 2)
        verify(orbit.hovered)
        wait(Theme.tooltipDelay / 2)
        // a stalled runner may have let the delay pass: then it is rightly shown
        if (Date.now() - t0 < Theme.tooltipDelay)
            verify(!tip.opened, "shown before the delay")
        tryVerify(() => tip.opened, 2000)
        compare(tip.text, "Orbit: drag to rotate the view (O)")

        // Settings ▸ Show tooltips off hides it and keeps it hidden
        App.settings.tooltips = false
        tryVerify(() => !tip.visible, 1000)
        mouseMove(orbit, 4, 4)
        wait(Theme.tooltipDelay + 200)
        verify(!tip.visible)

        App.settings.tooltips = true
        tryVerify(() => tip.opened, 2000)
        mouseMove(item("status"), 4, 4)
        tryVerify(() => !tip.visible, 1000)
    }

    // --- narrow window, collapse transition (C11) -------------------------------------

    function rectOf(it) {
        const p = it.mapToItem(win.contentItem, 0, 0)
        return { x: p.x, y: p.y, w: it.width, h: it.height }
    }
    function overlaps(a, b) {
        return a.x < b.x + b.w - 0.5 && b.x < a.x + a.w - 0.5 && a.y < b.y + b.h - 0.5 && b.y < a.y + a.h - 0.5
    }
    function within(a, b) {
        return a.x >= b.x - 0.5 && a.y >= b.y - 0.5 && a.x + a.w <= b.x + b.w + 0.5 && a.y + a.h <= b.y + b.h + 0.5
    }

    function test_aSmallScreenReachesEverythingByScrolling_data() {
        // 1366 x 768 at 150 % and 1920 x 1080 at 200 %, less a taskbar and
        // the title bar, the window maximised
        return [ { tag: "150 %", w: 910, h: 432 }, { tag: "200 %", w: 960, h: 460 } ]
    }
    function test_aSmallScreenReachesEverythingByScrolling(data) {
        const view = item("shell.scroller")
        verify(!view.scrollsX && !view.scrollsY, "a large window does not scroll")
        win.minimumWidth = data.w
        win.minimumHeight = data.h
        win.width = data.w
        win.height = data.h
        waitForRendering(win.contentItem)
        compare(view.scrollsX, data.w < 960)
        verify(view.scrollsY)
        // the content is as large as in the design's smallest window
        compare(item("shell.workspace").width, 960)
        compare(item("shell.workspace").height + win.height - view.height, 640)

        // out of sight at first; the bars reach it
        const status = item("status")
        const below = () => status.mapToItem(view, 0, status.height).y - view.height
        verify(below() > 1)
        const bar = item("shell.scroller.vertical")
        verify(bar.visible)
        bar.position = 1 - bar.size
        verify(below() <= 0.5, "the status bar is " + below() + " below the window")
        bar.position = 0

        // the wheel, where nothing else takes it
        const rail = item("rail-puzzle")
        mouseWheel(rail, 4, 4, 0, -4 * 120)
        tryVerify(() => view.contentY > 0, 1000)
        view.contentY = 0

        // Tab brings what it reaches into view
        for (let i = 0; i < 60; i++) {
            keyClick(Qt.Key_Tab)
            const f = win.activeFocusItem
            if (f === null || f.height > view.height - 20 || f.width > view.width - 20)
                continue
            const at = f.mapToItem(view, 0, 0)
            if (!win.within(f, item("shell.workspace")))
                continue
            verify(at.y >= -0.5 && at.y + f.height <= view.height + 0.5, f.objectName + " at " + at.y)
            verify(at.x >= -0.5 && at.x + f.width <= view.width + 0.5, f.objectName + " at x " + at.x)
        }

        // both cards collapsed need less width
        App.layout.leftCollapsed = true
        App.layout.rightCollapsed = true
        tryVerify(() => !view.scrollsX, 1000)
        compare(view.contentX, 0)
    }

    function test_dialogsFitASmallScreen() {
        win.minimumWidth = 910
        win.minimumHeight = 432
        win.width = 910
        win.height = 432
        waitForRendering(win.contentItem)
        openExample("PelikanBurr")
        for (const [command, name] of [["editcomment", "shell.comment.dialog"],
                                       ["settings", "settings.dialog"], ["help.shortcuts", "help.shortcuts.dialog"],
                                       ["about", "shell.about.dialog"], ["export.stl", "export.stl.dialog"],
                                       ["export.vector", "export.vector.dialog"], ["export.image", "export.image.dialog"],
                                       ["status", "tools.status.dialog"], ["file.convert", "tools.convert.dialog"],
                                       ["file.importAssemblies", "tools.import.dialog"]]) {
            App.commands.trigger(command)
            const d = findChild(win, name)
            verify(d !== null, "no dialog " + name + " for " + command)
            tryVerify(() => d.opened, 2000, name)
            verify(d.y >= 0 && d.y + d.height <= win.height + 1, name + ": " + d.y + " + " + d.height)
            verify(d.x >= 0 && d.x + d.width <= win.width + 1, name + ": " + d.x + " + " + d.width)
            d.close()
            tryVerify(() => !d.visible, 2000)
        }
    }

    function test_narrowWindowWithBothCardsCollapsedStaysUsable_data() {
        // AC-C11-04 names the Puzzle tab's cards (spec review 2026-11-14)
        return [
            { tag: "standard", density: "standard", puzzle: false },
            { tag: "minimal", density: "minimal", puzzle: false },
            { tag: "puzzle standard", density: "standard", puzzle: true },
            { tag: "puzzle minimal", density: "minimal", puzzle: true },
        ]
    }
    function test_narrowWindowWithBothCardsCollapsedStaysUsable(data) {
        // T-C11-6 / AC-C11-04: 960 dp wide, both cards collapsed -- toolbar,
        // view cube, hint and status bar remain usable
        App.settings.density = data.density
        openExample("PelikanBurr")
        if (data.puzzle)
            App.layout.workspace = LayoutController.Puzzle
        win.width = 960
        win.height = 640
        compare(win.width, 960)                      // the window's minimum allows it
        App.layout.leftCollapsed = true
        App.layout.rightCollapsed = true
        tryCompare(item("workspace.left"), "width", Theme.collapsedRail, 1000)
        tryCompare(item("workspace.right"), "width", Theme.collapsedRail, 1000)
        waitForRendering(win.contentItem)

        const view = rectOf(item("entities.viewport"))
        const windowRect = { x: 0, y: 0, w: win.contentItem.width, h: win.contentItem.height }

        // the toolbar inside the view, its buttons whole and apart -- shown:
        // Minimal hides it until the pointer comes near (density.md section 3)
        if (Theme.minimal) {
            const vp = item("entities.viewport")
            mouseMove(vp, vp.width / 2, 20)
            tryCompare(item("entities.viewport.toolbar"), "opacity", 1, 2000)
        }
        const bar = rectOf(item("entities.viewport.toolbar"))
        verify(within(bar, view), "toolbar inside the viewport")
        const names = data.puzzle ? ["orbit", "pan", "display", "focus"] : ["orbit", "pan", "edit", "display", "focus"]
        const buttons = names.map(n => item("entities.viewport.toolbar." + n))
        for (let i = 0; i < buttons.length; i++) {
            verify(buttons[i].visible && buttons[i].width >= 30, buttons[i].objectName)
            verify(within(rectOf(buttons[i]), bar), buttons[i].objectName + " inside the toolbar")
            for (let j = i + 1; j < buttons.length; j++)
                verify(!overlaps(rectOf(buttons[i]), rectOf(buttons[j])), buttons[i].objectName + " overlaps " + buttons[j].objectName)
        }

        // the view cube: shown, across the view's width, clear of the toolbar
        const cube = item("entities.viewport.cube")
        verify(cube.visible)
        const c = rectOf(cube)
        verify(c.x >= view.x && c.x + c.w <= view.x + view.w + 0.5, "cube inside the view's width")
        verify(!overlaps(c, bar), "cube clear of the toolbar")

        // the hint (Standard; Minimal moves it into tooltips): whole, clear of both
        const hint = item(data.puzzle ? "puzzle.viewport.hint" : "entities.viewport.hint")
        if (data.puzzle) {
            // the problem's tag: inside the view, clear of the toolbar and cube
            const tag = rectOf(item("puzzle.viewport.tag"))
            verify(within(tag, view), "tag inside the viewport")
            verify(!overlaps(tag, bar) && !overlaps(tag, c), "tag clear of toolbar and cube")
        }
        if (data.density === "standard") {
            // shown, unless the shape reaches its corner (it steps aside then)
            verify(hint.visible || App.viewport.hintCovered)
            const h = rectOf(hint)
            verify(within(h, view), "hint inside the viewport")
            verify(!overlaps(h, bar) && !overlaps(h, c), "hint clear of toolbar and cube")
        } else {
            verify(!hint.visible)
        }

        // the status bar: text and readout apart, inside the window
        const text = rectOf(item("status.text")), cursor = rectOf(item("status.cursor"))
        verify(within(rectOf(item("status")), windowRect))
        verify(text.w > 100, "status text has room: " + text.w)
        verify(text.x + text.w <= cursor.x + 0.5, "status text runs into the readout")

        // the rails' expand buttons are on screen
        for (const n of ["workspace.left.rail.expand", "workspace.right.rail.expand"])
            verify(within(rectOf(item(n)), windowRect), n)

        // and it all still works
        mouseClick(buttons[1])
        compare(App.viewport.navMode, "pan")
        mouseClick(buttons[buttons.length - 1])       // Focus
        compare(App.layout.focus, LayoutController.Focus3d)
        App.layout.escape()
        mouseClick(item("workspace.right.rail.expand"))
        verify(!App.layout.rightCollapsed)
        // collapsing is per workspace: init() opens Entities' cards only
        App.layout.leftCollapsed = false
        App.layout.workspace = LayoutController.Entities
    }

    function test_collapseTakesTwoHundredMillisecondsAndLeavesNothingStale() {
        // AC-C11-07: a 200 ms transition, after which the 3D view has the
        // centre's final size (the redraw itself: test_viewport.cpp)
        compare(Theme.durCollapse, 200)
        const slot = item("workspace.left")
        const centre = item("entities.viewport")
        const surface = item("entities.viewport.surface")
        tryCompare(slot, "width", 320, 1000)
        const start = slot.width, end = Theme.collapsedRail

        const t0 = Date.now()
        App.layout.leftCollapsed = true
        compare(slot.width, start)                   // no jump: it animates
        let partWay = false
        tryVerify(() => {
            if (slot.width < start - 1 && slot.width > end + 1)
                partWay = true
            return slot.width === end
        }, 2000)
        const took = Date.now() - t0
        verify(partWay, "never seen part-way")
        verify(took >= 150, "took only " + took + " ms")

        // the canvas fills the grown centre and the camera projects for it
        compare(surface.width, centre.width)
        compare(surface.height, centre.height)
        compare(App.viewport.viewportSize.width, surface.width)
        compare(App.viewport.viewportSize.height, surface.height)
    }

    function test_theOutlineComesFirstThenTheWorkspace() {
        // a window of its own, looked at before its first frame: only the
        // outline (no text, which would wait for the font fallbacks), no
        // menu bar yet; the workspace is made once a frame is on screen
        const w = createTemporaryObject(mainComponent, tc)
        verify(!w.contentReady)
        verify(findChild(w, "shell.outline").visible)
        compare(w.menuBar, null)
        compare(findChild(w, "workspace"), null)
        tryVerify(() => w.contentReady, 5000)
        verify(!findChild(w, "shell.outline").visible)
        verify(w.menuBar !== null)
        verify(findChild(w, "workspace") !== null)
        // and a dialog only once it is opened
        for (const name of ["settings.dialog", "shell.newfile.dialog", "export.stl.dialog", "shell.message"])
            compare(findChild(w, name), null, name)
    }

    function test_messagesOpenOneAtATime() {
        // one file can raise two messages (an unfinished search, then its
        // comment): they open in turn, the second not over the first
        App.document.messageRequested("First", "one")
        App.document.messageRequested("Second", "two")
        tryVerify(() => findChild(win, "shell.message") !== null, 2000)
        const dialog = findChild(win, "shell.message")
        tryCompare(dialog, "visible", true)
        compare(dialog.title, "First")
        compare(win.pendingMessages.length, 1)
        dialog.close()
        tryCompare(dialog, "title", "Second")
        tryCompare(dialog, "visible", true)
        compare(win.pendingMessages.length, 0)
        dialog.close()
        tryCompare(dialog, "visible", false)
    }

    // --- the document's dialogs (C14 and the Edit / Help items) -----------

    function dialog(name) {
        const d = findChild(win, name)
        verify(d !== null, "no dialog " + name)
        return d
    }

    function test_newFileDialogMakesTheChosenType() {
        App.document.newDocument(0)                // unmodified: no question first
        App.commands.trigger("file.new")
        const d = dialog("shell.newfile.dialog")
        tryCompare(d, "opened", true)
        mouseClick(findChild(d.contentItem, "shell.newfile.type.spheres"))
        compare(d.selectedType, 2)
        mouseClick(findChild(d.footer, "shell.newfile.ok"))
        tryCompare(d, "visible", false)
        compare(App.document.gridTypeName, "Spheres")
        verify(!App.document.flowPending)

        // Cancel keeps the document, and the choice starts at Brick again
        App.commands.trigger("file.new")
        tryCompare(d, "opened", true)
        compare(d.selectedType, 0)
        mouseClick(findChild(d.contentItem, "shell.newfile.type.prism"))
        mouseClick(findChild(d.footer, "shell.newfile.cancel"))
        tryCompare(d, "visible", false)
        compare(App.document.gridTypeName, "Spheres")
        verify(!App.document.flowPending)
        App.document.newDocument(0)
    }

    function test_anInternalErrorIsShownAndHoldsTheWindow() {
        // App::handleInternalError's report: the message (where the rescue
        // file went) in front of everything, the window's commands held
        // until it is closed, which ends the program -- so not closed here
        App.internalError("A check failed.

The puzzle was saved as X.")
        const d = dialog("shell.internalError")
        tryVerify(() => d.visible, 2000)
        compare(d.text, "A check failed.

The puzzle was saved as X.")
        verify(win.modalOpen)
        verify(App.commands.blocked)                    // the window's shortcuts are off behind it
    }

    function test_commentDialogWritesOnlyOnOk() {
        App.document.newDocument(0)
        App.commands.trigger("editcomment")
        const d = dialog("shell.comment.dialog")
        tryCompare(d, "opened", true)
        const text = findChild(d.contentItem, "shell.comment.text")
        compare(text.text, "")
        mouseClick(text)
        keyClick(Qt.Key_H)
        keyClick(Qt.Key_I)
        compare(text.text, "hi")
        mouseClick(findChild(d.footer, "shell.comment.ok"))
        tryCompare(d, "visible", false)
        compare(App.document.comment, "hi")
        verify(App.document.modified)

        // Cancel and Esc throw the edit away; the dialog opens on the saved text
        App.commands.trigger("editcomment")
        tryCompare(d, "opened", true)
        compare(text.text, "hi")
        text.text = "changed"
        mouseClick(findChild(d.footer, "shell.comment.cancel"))
        tryCompare(d, "visible", false)
        compare(App.document.comment, "hi")
        App.commands.trigger("editcomment")
        tryCompare(d, "opened", true)
        compare(text.text, "hi")
        text.text = "changed again"
        keyClick(Qt.Key_Escape)
        tryCompare(d, "visible", false)
        compare(App.document.comment, "hi")
        App.document.newDocument(0)
    }

    function test_aboutNamesTheVersion() {
        App.commands.trigger("about")
        const d = dialog("shell.about.dialog")
        tryCompare(d, "opened", true)
        const text = findChild(d.contentItem, "shell.about.version")
        compare(findChild(d.contentItem, "shell.about.icon").status, Image.Ready)
        verify(App.version.length > 0)
        verify(text.text.indexOf("BurrTools " + App.version) >= 0, text.text)
        mouseClick(findChild(d.footer, "shell.about.close"))
        tryCompare(d, "visible", false)
    }

    // what the GPL asks a program with windows to say (its section 5d)
    function test_aboutHasTheLicencesNotice() {
        App.commands.trigger("about")
        const d = dialog("shell.about.dialog")
        tryCompare(d, "opened", true)
        const notice = findChild(d.contentItem, "shell.about.licence").text
        for (const words of ["© 2003", "the BurrTools contributors", "share", "General Public License", "no warranty"])
            verify(notice.indexOf(words) >= 0, words + ": " + notice)
        d.close()
        tryCompare(d, "visible", false)
    }

    function test_aboutsLinksOpenTheirPages() {
        const pages = [["shell.about.download", "https://burr-tools.github.io/download/"],
                       ["shell.about.licence.link", "https://www.gnu.org/licenses/gpl-3.0.html"],
                       ["shell.about.people.link", "https://github.com/burr-tools/burr-tools/blob/master/COPYRIGHT"],
                       ["shell.about.software.link", "https://github.com/burr-tools/burr-tools/blob/master/THIRD-PARTY.md"]]
        win.requestActivate()
        tryCompare(win, "active", true)
        // a low window: what Tab reaches scrolls into view
        win.minimumHeight = 432
        win.height = 432
        App.commands.trigger("about")
        const d = dialog("shell.about.dialog")
        tryCompare(d, "opened", true)
        tryVerify(() => findChild(d.footer, "shell.about.close").activeFocus, 1000)
        const view = findChild(d, "shell.about.view")
        tryVerify(() => view.contentHeight > view.height, 2000)
        TestLinks.clear()
        for (const [name, page] of pages) {
            const link = findChild(d.contentItem, name)
            compare(link.Accessible.role, Accessible.Link, name)
            for (let i = 0; i < pages.length + 1 && !link.activeFocus; i++)
                keyClick(Qt.Key_Tab)
            verify(link.activeFocus, name)
            tryVerify(() => {
                const y = link.mapToItem(view, 0, 0).y
                return y >= 0 && y + link.height <= view.height + 1
            }, 1000, name)
            keyClick(Qt.Key_Return)         // opens the page, and the dialog stays
            compare(TestLinks.opened[TestLinks.opened.length - 1], page)
            verify(d.opened)
            mouseClick(link)
            compare(TestLinks.opened[TestLinks.opened.length - 1], page)
        }
        compare(TestLinks.opened.length, 2 * pages.length)
        d.close()
        tryCompare(d, "visible", false)
    }

    function test_enterPressesTheFocusedButtonElseTheDefaultOne() {
        App.document.messageRequested("First", "one")
        tryVerify(() => findChild(win, "shell.message") !== null, 2000)
        const m = findChild(win, "shell.message")
        tryCompare(m, "opened", true)
        const ok = findChild(m.footer, "shell.message.accept")
        verify(ok.activeFocus)
        compare(ok.text, "OK")
        verify(!findChild(m.footer, "shell.message.cancel").visible)
        // a screen reader reads what is said with the button it lands on
        compare(ok.Accessible.description, "one")
        keyClick(Qt.Key_Return)
        tryCompare(m, "visible", false)

        // a question: Tab to another button, and Enter presses that one
        App.document.newDocument(0)
        App.document.setComment("unsaved")
        App.commands.trigger("file.new")
        const d = dialog("shell.discard.dialog")
        tryCompare(d, "opened", true)
        verify(findChild(d.footer, "shell.discard.dialog.accept").activeFocus)
        const other = findChild(d.footer, "shell.discard.dialog.other")
        for (let i = 0; i < 4 && !other.activeFocus; i++)
            keyClick(Qt.Key_Tab)
        verify(other.activeFocus)
        verify(other.visualFocus)
        keyClick(Qt.Key_Return)
        const types = dialog("shell.newfile.dialog")
        tryCompare(types, "opened", true)
        keyClick(Qt.Key_Escape)
        tryCompare(types, "visible", false)
        App.document.newDocument(0)
    }

    function test_aLongMessageScrollsInsideTheWindow() {
        win.height = 640
        let text = ""
        for (let i = 0; i < 80; i++)
            text += "line " + i + "\n"
        App.document.messageRequested("Comment", text)
        tryVerify(() => findChild(win, "shell.message") !== null, 2000)
        const m = findChild(win, "shell.message")
        tryCompare(m, "opened", true)
        const view = m.contentItem
        const ok = findChild(m.footer, "shell.message.accept")
        // laid out with the next frame: until then the view's height is below 0
        tryVerify(() => view.height > 100 && view.contentHeight > view.height && ok.activeFocus)
        verify(m.height <= win.height - 32)
        compare(view.contentY, 0)
        keyClick(Qt.Key_Down)
        verify(view.contentY > 0)
        keyClick(Qt.Key_End)
        compare(Math.round(view.contentY), Math.round(view.contentHeight - view.height))
        verify(ok.mapToItem(null, 0, ok.height).y < win.height)
        keyClick(Qt.Key_Escape)
        tryCompare(m, "visible", false)
    }

    function test_aFileDroppedAnywhereOpensOrAsks() {
        const example = (name) => Qt.resolvedUrl("../../../examples/" + name + ".xmpuzzle")
        App.document.newDocument(0)
        const area = findChild(win.contentItem.parent, "shell.drop")
        const hint = findChild(area, "shell.drop.hint")
        compare(area.height, win.height)               // the menu bar too
        verify(!hint.visible)

        // held over the 3D view, then over the menu bar: the window says what it would do
        verify(Snapshots.dragFiles(win.contentItem, [example("DiagonalCube")], 700, 400, false))
        verify(hint.visible)
        compare(area.hint, "Open “DiagonalCube.xmpuzzle”")
        Snapshots.dragAway(win.contentItem)
        verify(!hint.visible)
        verify(Snapshots.dragFiles(win.contentItem, [example("DiagonalCube")], 10, 5, false))
        Snapshots.dragAway(win.contentItem)
        // text is no file
        verify(!Snapshots.dragFiles(win.contentItem, [], 700, 400, false))
        Snapshots.dragAway(win.contentItem)

        // a blank document gives way at once
        verify(Snapshots.dragFiles(win.contentItem, [example("DiagonalCube")], 700, 400, true))
        verify(!hint.visible)
        tryCompare(App.document, "fileName", "DiagonalCube.xmpuzzle")
        closeMessages()

        // over an open one it asks, and nothing more can be dropped meanwhile
        verify(Snapshots.dragFiles(win.contentItem, [example("PelikanBurr")], 100, 500, true))
        tryVerify(() => findChild(win, "shell.drop.dialog") !== null)
        const d = dialog("shell.drop.dialog")
        tryCompare(d, "opened", true)
        verify(win.modalOpen)
        compare(d.title, "Open “PelikanBurr.xmpuzzle”?")
        const here = findChild(d.footer, "shell.drop.dialog.accept")
        compare(here.text, "Open here")
        verify(here.activeFocus)
        verify(findChild(d.footer, "shell.drop.dialog.other").visible)
        verify(!Snapshots.dragFiles(win.contentItem, [example("PelikanBurr")], 700, 400, true))
        keyClick(Qt.Key_Escape)
        tryCompare(d, "visible", false)
        verify(!App.document.flowPending)
        compare(App.document.fileName, "DiagonalCube.xmpuzzle")

        // unsaved changes: saved first
        App.document.setComment("changed")
        verify(Snapshots.dragFiles(win.contentItem, [example("PelikanBurr")], 700, 400, true))
        tryCompare(d, "opened", true)
        compare(here.text, "Save and open here")
        verify(d.text.indexOf("unsaved changes") >= 0)
        mouseClick(findChild(d.footer, "shell.drop.dialog.cancel"))
        tryCompare(d, "visible", false)
        verify(App.document.modified)

        // while the solver runs only a window of its own is offered
        App.document.dropQuestionRequested("a.xmpuzzle", "b.xmpuzzle", false, false)
        tryCompare(d, "opened", true)
        compare(here.text, "Open in new window")
        verify(!findChild(d.footer, "shell.drop.dialog.other").visible)
        keyClick(Qt.Key_Escape)
        tryCompare(d, "visible", false)

        // no puzzle: said why, the document kept
        App.document.newDocument(0)
        verify(Snapshots.dragFiles(win.contentItem, [Qt.resolvedUrl("tst_shell.qml")], 700, 400, true))
        tryVerify(() => findChild(win, "shell.drop.notice") !== null)
        const m = findChild(win, "shell.drop.notice")
        tryCompare(m, "opened", true)
        compare(m.title, "Not a BurrTools puzzle")
        verify(m.text.indexOf("tst_shell.qml") >= 0)
        m.close()
    }

    function test_theUnsavedChangesQuestionPassesItsAnswerOn() {
        App.document.newDocument(0)
        App.document.setComment("unsaved")

        // Cancel: the document stays
        App.commands.trigger("file.new")
        const d = dialog("shell.discard.dialog")
        tryCompare(d, "visible", true)
        verify(d.informativeText.indexOf("create a new puzzle") >= 0)
        verify(win.modalOpen)
        mouseClick(findChild(d.footer, "shell.discard.dialog.cancel"))
        tryCompare(d, "visible", false)
        verify(!App.document.flowPending)
        verify(App.document.modified)

        // Esc is Cancel too
        App.commands.trigger("file.new")
        tryCompare(d, "opened", true)
        keyClick(Qt.Key_Escape)
        tryCompare(d, "visible", false)
        verify(!App.document.flowPending)

        // Don't save goes on to the voxel type
        App.commands.trigger("file.new")
        tryCompare(d, "visible", true)
        mouseClick(findChild(d.footer, "shell.discard.dialog.other"))
        const types = dialog("shell.newfile.dialog")
        tryCompare(types, "opened", true)
        mouseClick(findChild(types.footer, "shell.newfile.ok"))
        tryCompare(types, "visible", false)
        verify(!App.document.modified)
        compare(App.document.comment, "")
    }
}

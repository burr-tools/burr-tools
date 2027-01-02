import QtQuick
import QtQuick.Controls
import QtTest
import BurrTools.Ui

// The log console: the status bar's counters, the panel that opens above it,
// and what keys and clicks leave in it (InputLog), through the real Main.qml.
TestCase {
    id: tc
    name: "Log"
    when: windowShown

    Component { id: mainComponent; Main {} }
    property var win

    // the categories, btui::LogCategory
    readonly property int kEntities: 0
    readonly property int kPuzzle: 1
    readonly property int kSolver: 2
    readonly property int kFile: 3
    readonly property int kInput: 4
    readonly property int kMessages: 5

    function init() {
        failOnWarning(/^(?!No QRhi found for window|This plugin does not support grabbing the keyboard|This plugin does not support propagateSizeHints|QUnifiedTimer::stopAnimationDriver: driver is not running).*/)
        App.layout.workspace = LayoutController.Entities
        App.layout.leftCollapsed = false
        App.layout.rightCollapsed = false
        App.document.newDocument(0)
        App.shapes.addShape()
        App.shapes.select(0)
        win = createTemporaryObject(mainComponent, tc)
        verify(win !== null, "Main.qml failed to load")
        win.width = 1600
        win.height = 1000
        waitForRendering(win.contentItem)
        tryVerify(() => win.contentReady, 5000)
        win.requestActivate()
        tryVerify(() => win.active, 3000)
    }
    function cleanup() {
        App.log.search = ""
        App.log.problemsOnly = false
        App.log.pickCategory(-1, false)
        App.log.selectRow(-1)
        App.log.detailsShown = true
        App.log.height = 0
        App.log.open = false
        App.settings.density = "standard"
        App.settings.tooltips = true
    }

    function item(name) {
        const o = findChild(win.contentItem, name)
        verify(o !== null, "no item " + name)
        return o
    }
    // the panel, open and at its full height
    function openLog() {
        App.log.open = true
        const slot = item("shell.log")
        tryCompare(slot, "openness", 1, 2000)
        const list = item("log.list")
        tryVerify(() => list.activeFocus, 2000)
        return list
    }
    function count(category) { return App.log.categories.value(category, "count") }
    function value(row, role) {
        // read through the list: the roles are the delegate's
        const list = item("log.list")
        list.positionViewAtIndex(row, ListView.Contain)
        const d = list.itemAtIndex(row)
        verify(d !== null, "no row " + row)
        return d[role]
    }
    // the newest entry, its input closed: "text | effect"
    function newest() {
        const n = App.log.entries.count
        if (n === 0)
            return ""
        return value(n - 1, "message") + " | " + value(n - 1, "effectText") + " | " + value(n - 1, "source")
    }
    // the last lines, for a failure's message; none from a closed panel
    function dump(lines) {
        if (findChild(win.contentItem, "log.list") === null)
            return ""
        const out = []
        for (let i = Math.max(0, App.log.entries.count - lines); i < App.log.entries.count; i++)
            out.push(value(i, "message") + " | " + value(i, "effectText"))
        return "\n" + out.join("\n") + "\n"
    }
    // the inputs alone, in an open panel
    function watchInputs() {
        openLog()
        App.log.pickCategory(tc.kInput, false)
    }
    function verifyNewest(pattern) {
        for (let i = 0; i < 40 && !pattern.test(newest()); i++)
            wait(50)
        verify(pattern.test(newest()), newest() + " is not " + pattern)
    }

    // --- where it is ------------------------------------------------------

    function test_theStatusBarIsAsWideAsTheWindow() {
        const bar = item("status"), rail = item("app-rail")
        compare(bar.mapToItem(win.contentItem, 0, 0).x, 0)
        compare(bar.width, win.contentItem.width)
        compare(bar.mapToItem(win.contentItem, 0, bar.height).y, win.contentItem.height)
        // the rail ends where it begins
        compare(rail.mapToItem(win.contentItem, 0, rail.height).y, bar.mapToItem(win.contentItem, 0, 0).y)
        // the counters are at its right end, clear of the text
        const log = item("status.log")
        verify(log.x + log.width <= bar.width && log.x + log.width > bar.width - 20)
        verify(item("status.cursor").x + item("status.cursor").width <= log.x)
        verify(item("status.text").x + item("status.text").width <= item("status.cursor").x)
    }

    function test_thePanelOpensBetweenTheWorkspaceAndTheStatusBar_data() {
        return [ { tag: "standard" }, { tag: "minimal" } ]
    }
    function test_thePanelOpensBetweenTheWorkspaceAndTheStatusBar(data) {
        App.settings.density = data.tag
        const body = item("workspace"), slot = item("shell.log"), bar = item("status")
        const before = body.height
        compare(slot.height, 0)
        verify(findChild(win.contentItem, "log") === null)     // not made before it is opened
        openLog()
        compare(slot.height, Theme.logHeight)
        compare(body.height, before - slot.height)
        compare(slot.mapToItem(win.contentItem, 0, slot.height).y, bar.mapToItem(win.contentItem, 0, 0).y)
        // as wide as the window: the rail ends above it, with its buttons in view
        const rail = item("app-rail"), last = item("rail-solver")
        compare(slot.mapToItem(win.contentItem, 0, 0).x, 0)
        compare(slot.width, win.contentItem.width)
        compare(rail.mapToItem(win.contentItem, 0, rail.height).y, slot.mapToItem(win.contentItem, 0, 0).y)
        compare(item("log.row.0").height, Theme.logRow)
        App.log.height = 5000
        verify(last.mapToItem(rail, 0, last.height).y <= rail.height)
        App.log.open = false
        tryCompare(slot, "height", 0, 2000)
        tryVerify(() => findChild(win.contentItem, "log") === null, 2000)
        compare(body.height, before)
    }

    function test_itsTopEdgeIsDragged() {
        openLog()
        const slot = item("shell.log"), edge = item("shell.log.resize")
        const start = slot.height
        const drag = (dy) => {
            mousePress(edge, 300, edge.height / 2)
            for (let i = 1; i <= 8; i++)
                mouseMove(win.contentItem, edge.mapToItem(win.contentItem, 300, 0).x, at + dy * i / 8, 5)
            mouseRelease(win.contentItem, edge.mapToItem(win.contentItem, 300, 0).x, at + dy)
        }
        let at = edge.mapToItem(win.contentItem, 0, edge.height / 2).y
        drag(-100)
        verify(Math.abs(slot.height - (start + 100)) <= 12, "dragged to " + slot.height + " from " + start)
        // the workspace keeps its part, the panel its least height
        at = edge.mapToItem(win.contentItem, 0, edge.height / 2).y
        drag(-900)
        verify(item("workspace").height >= 280, "the workspace is " + item("workspace").height)
        at = edge.mapToItem(win.contentItem, 0, edge.height / 2).y
        drag(900)
        compare(slot.height, Theme.logMinHeight)
    }

    // --- opening and closing ------------------------------------------------

    function test_theShortcutOpensItAndGivesTheKeyboardBack() {
        const surface = item("entities.viewport.surface")
        surface.forceActiveFocus()
        keyClick(Qt.Key_J, Qt.ControlModifier)
        verify(App.log.open)
        tryVerify(() => findChild(win.contentItem, "log.list") !== null && item("log.list").activeFocus, 2000)
        verify(App.commands.isChecked("view.log"))
        verify(item("status.log.toggle").on)
        keyClick(Qt.Key_J, Qt.ControlModifier)
        verify(!App.log.open)
        verify(surface.activeFocus)
    }

    function test_theCountersCountAndOpenTheirCategory() {
        const counter = item("status.log.0")
        const text = findChild(counter, "count")
        const n = count(tc.kEntities)
        App.shapes.addShape()
        compare(count(tc.kEntities), n + 1)
        compare(text.text, String(n + 1))
        mouseClick(counter)
        verify(App.log.open)
        tryVerify(() => findChild(win.contentItem, "log.list") !== null, 2000)
        const rows = item("log.list").count                 // a repeat is one row, counted each time
        verify(rows > 0 && rows <= n + 1)
        verify(counter.on && !item("status.log.1").on)
        mouseClick(item("status.log.1"))
        verify(App.log.open && item("status.log.1").on && !counter.on)
        mouseClick(item("status.log.1"))
        verify(!App.log.open)
        // the button opens and closes it as it is
        mouseClick(item("status.log.toggle"))
        verify(App.log.open)
        mouseClick(item("status.log.toggle"))
        verify(!App.log.open)
    }

    function test_theStatusStillSaysWhatIsSelected() {
        App.shapes.addShape()
        App.shapes.select(0)
        openLog()
        // the flash about the new shape first, then the selected one again
        tryVerify(() => item("status.text").text.indexOf("S1") >= 0, 5000)
        App.shapes.select(1)
        verify(item("status.text").text.indexOf("S2") >= 0, item("status.text").text)
    }

    // --- the panel ------------------------------------------------------------

    function test_chipsFilterAndCtrlAddsOne() {
        App.shapes.addShape()
        const list = openLog()
        // rows, not counts: what repeated is one row and counted each time
        const all = list.count
        verify(all <= App.log.total)
        mouseClick(item("log.category." + tc.kEntities))
        const entities = list.count
        verify(entities > 0 && entities < all)
        compare(value(0, "category"), tc.kEntities)
        compare(value(entities - 1, "category"), tc.kEntities)
        mouseClick(item("log.category." + tc.kFile), undefined, undefined, Qt.LeftButton, Qt.ControlModifier)
        const both = list.count
        mouseClick(item("log.category." + tc.kFile))
        compare(value(0, "category"), tc.kFile)
        verify(list.count > 0)
        compare(both, entities + list.count)
        mouseClick(item("log.category.all"))
        compare(list.count, all)
        verify(item("log.category.all").on)
    }

    function test_theSearchNarrowsTheListAndEscLeavesInSteps() {
        App.shapes.addShape()
        App.shapes.renameShape(0, "Zebra")
        const list = openLog()
        keyClick(Qt.Key_F, Qt.ControlModifier)
        const search = item("log.search")
        verify(search.activeFocus)
        for (const c of "zebra")
            keyClick(c)
        compare(App.log.search, "zebra")
        // the rename; and the log's own typing leaves nothing
        verify(list.count >= 1 && list.count < App.log.total)
        verify(value(list.count - 1, "message").indexOf("Zebra") >= 0)
        keyClick(Qt.Key_Down)
        verify(list.activeFocus)
        compare(App.log.selectedRow, list.count - 1)
        verify(item("log.details.text").text.indexOf("Zebra") >= 0)

        App.log.pickCategory(tc.kEntities, false)
        keyClick(Qt.Key_Escape)
        compare(App.log.search, "")
        compare(search.text, "")
        verify(!App.log.allCategories)
        keyClick(Qt.Key_Escape)
        verify(App.log.allCategories && App.log.open)
        keyClick(Qt.Key_Escape)
        verify(!App.log.open)
    }

    function test_nothingFoundIsSaidWithAWayBack() {
        const list = openLog()
        App.log.search = "nothing has these words"
        compare(list.count, 0)
        const all = item("log.showall")
        tryVerify(() => all.visible)
        mouseClick(all)
        compare(App.log.search, "")
        verify(list.count > 0)
    }

    function test_theKeysMoveTheSelectionAndCopyIt() {
        for (let i = 0; i < 40; i++)
            App.shapes.addShape()
        const shapes = App.shapes.count
        const list = openLog()
        App.log.pickCategory(tc.kEntities, false)
        keyClick(Qt.Key_End)
        compare(App.log.selectedRow, list.count - 1)
        keyClick(Qt.Key_Up)
        compare(App.log.selectedRow, list.count - 2)
        keyClick(Qt.Key_Home)
        compare(App.log.selectedRow, 0)
        tryCompare(list, "contentY", list.originY)
        keyClick(Qt.Key_PageDown)
        verify(App.log.selectedRow > 2)
        keyClick(Qt.Key_Down)
        const text = App.log.selectedText
        keyClick(Qt.Key_C, Qt.ControlModifier)
        const paste = createTemporaryQmlObject("import QtQuick; TextEdit {}", win.contentItem)
        paste.paste()
        verify(paste.text.indexOf(text) >= 0, paste.text)
        // the shapes are as they were: Ctrl+C was the log's
        compare(App.shapes.count, shapes)
    }

    function test_theListStaysAtItsEndUntilScrolledUp() {
        const list = openLog()
        for (let i = 0; i < 40; i++)
            App.shapes.addShape()
        tryVerify(() => list.atYEnd, 1000)
        verify(!item("log.toend").visible)
        // scrolled up it stays where it is
        mouseWheel(list, 100, 60, 0, 1200)
        tryVerify(() => !list.follow && !list.moving, 3000)
        verify(item("log.toend").visible)
        const y = list.contentY
        App.shapes.addShape()
        wait(50)
        compare(list.contentY, y)
        mouseClick(item("log.toend"))
        tryVerify(() => list.atYEnd, 1000)
        App.shapes.addShape()
        tryVerify(() => list.atYEnd, 1000)
        verify(list.follow)
    }

    function test_aClickShowsTheDetails() {
        App.shapes.addShape()
        const list = openLog()
        App.log.pickCategory(tc.kEntities, false)
        verify(item("log.details.none").visible)
        // the log is the whole run's: long, and scrolled to its end in a moment
        tryVerify(() => findChild(win.contentItem, "log.row." + (list.count - 1)) !== null && list.atYEnd, 2000)
        mouseClick(item("log.row." + (list.count - 1)))
        compare(App.log.selectedRow, list.count - 1)
        verify(!item("log.details.none").visible)
        compare(item("log.details.text").text, value(list.count - 1, "message"))
        verify(App.log.details.count >= 2)
        verify(item("log.details.line.0") !== null)
        const width = list.width
        mouseClick(item("log.details.toggle"))
        verify(!item("log.details").visible)
        verify(list.width > width)
    }

    // --- what keys and clicks leave -------------------------------------------

    function test_undoWithNothingToUndoSaysSo() {
        App.document.newDocument(0)
        watchInputs()
        item("entities.viewport.surface").forceActiveFocus()
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verifyNewest(/Undo \| no effect: nothing to undo \| $/)
        // and with something
        App.shapes.addShape()
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verifyNewest(/^Undo: .*S1.* \|  \| .*Undo$/)
        if (Qt.platform.os === "osx")
            keyClick(Qt.Key_Z, Qt.ControlModifier | Qt.ShiftModifier)
        else
            keyClick(Qt.Key_Y, Qt.ControlModifier)
        verifyNewest(/^Redo: .*S1.* \|  \| .*Redo$/)
        // the edit names the key it came from
        App.log.pickCategory(tc.kEntities, false)
        verify(/Redo$/.test(value(App.log.entries.count - 1, "source")), value(App.log.entries.count - 1, "source"))
    }

    function test_undoAfterRemovedSolutionsSaysTheyStay() {
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
        win.requestActivate()
        tryVerify(() => win.active, 3000)
        App.layout.workspace = LayoutController.Solver
        App.solver.selectProblem(0)
        verify(App.solver.shownCount > 0)
        App.solver.removeSolutions(4)                       // btui::RemoveKind::All
        compare(App.solver.shownCount, 0)
        watchInputs()
        item("entities.viewport.surface").forceActiveFocus()
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verifyNewest(/\| no effect: nothing to undo; .*removed.* is no undo step \| $/)
    }

    function test_thePlayerLeavesNoLine() {
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
        win.requestActivate()
        App.layout.workspace = LayoutController.Solver
        App.solver.disassemble = true
        App.solver.start()
        tryVerify(() => !App.solver.solving, 60000)
        tryVerify(() => App.solver.playerState === SolverController.Playable, 5000)
        openLog()
        wait(200)
        const n = App.log.total
        const quiet = (what) => { wait(120); compare(App.log.total, n, what + dump(3)) }
        for (const name of ["start", "fwd", "fwd", "back", "end", "end", "play", "play"]) {
            mouseClick(item("solver.player." + name))
            quiet(name)
        }
        App.solver.transport("start")
        const seek = item("solver.player.seek")
        mouseClick(seek, seek.width / 2, seek.height / 2)
        verify(App.solver.position > 0)
        quiet("seek")
        seek.forceActiveFocus()
        for (const k of [Qt.Key_Left, Qt.Key_Right, Qt.Key_Space, Qt.Key_Space]) {
            keyClick(k)
            quiet("key " + k)
        }
        App.solver.transport("start")
        App.layout.workspace = LayoutController.Entities
    }

    function test_aClickNamesItsControlAndItsEffect() {
        watchInputs()
        // one line, not the click's and the edit's: found among both
        const n = App.log.total, inputs = count(tc.kInput)
        mouseClick(item("entities.shapes.new"))
        verifyNewest(/^Shape S2 added \|  \| Click on “.*New.*”$/)
        wait(120)
        compare(App.log.total, n + 1)
        compare(count(tc.kInput), inputs + 1)
        App.log.selectRow(App.log.entries.count - 1)
        const names = []
        for (let i = 0; i < App.log.details.count; i++)
            names.push(App.log.details.value(i, "name"))
        const where = names.indexOf("Location")
        verify(where >= 0 && names.indexOf("Added") >= 0, names.join())
        compare(App.log.details.value(where, "value"), "Shapes › New")
        mouseClick(item("entities.editor.mirror.x"))
        verifyNewest(/^Click on “.*” \| Mirror: off → X/)
        mouseClick(item("entities.editor.mirror.x"))
        verifyNewest(/ \| Mirror: X → off/)
    }

    function test_whatOnlyChangesTheWindowLeavesNoLine() {
        openLog()
        App.shapes.addShape()
        wait(200)
        const n = App.log.total
        const quiet = (what) => {
            wait(120)
            compare(App.log.total, n, what + dump(3))
        }
        const click = (name) => { mouseClick(item(name)); quiet(name) }
        const key = (k, m) => { keyClick(k, m === undefined ? Qt.NoModifier : m); quiet("key " + k) }
        // the workspaces, and the one already shown
        click("rail-puzzle")
        tryVerify(() => App.layout.workspace === LayoutController.Puzzle)
        click("rail-puzzle")
        click("rail-solver")
        click("rail-entities")
        // the sidebars, their sections, and the log
        click("entities.shapes.collapse")
        verify(App.layout.leftCollapsed)
        click("workspace.left.rail.expand")
        click("entities.editor.collapse")
        click("workspace.right.rail.expand")
        click("entities.inspector.fit.header")
        click("entities.inspector.fit.header")
        key(Qt.Key_J, Qt.ControlModifier)
        verify(!App.log.open)
        click("status.log.toggle")
        verify(App.log.open)
        // the tools and the mouse's modes, by click and by key
        const surface = item("entities.viewport.surface")
        const tool = App.editor.tool
        click("entities.editor.tool.erase")
        verify(App.editor.tool !== tool)
        click("entities.editor.tool.erase")
        click("entities.editor.tool.area")
        click("entities.editor.tool.area")
        click("entities.viewport.toolbar.pan")
        compare(App.viewport.navMode, "pan")
        click("entities.viewport.toolbar.orbit")
        surface.forceActiveFocus()
        key(Qt.Key_1)
        compare(App.editor.tool, tool)
        // the 3D view zoomed, turned and seen from a side
        const wheel = () => { mouseWheel(surface, surface.width / 2, surface.height / 2, 0, 120); quiet("wheel") }
        wheel()
        wheel()
        mouseDrag(surface, surface.width / 2, surface.height / 2, 60, 30)
        quiet("drag in the 3D view")
        surface.forceActiveFocus()
        key(Qt.Key_Plus)
        key(Qt.Key_Home)
        key(Qt.Key_Home)
        mouseClick(surface, surface.width / 2, surface.height / 2)
        quiet("click in the 3D view")
        // a shape, a layer, a plane and a colour selected, and selected already
        for (const name of ["entities.shapes.row.0", "entities.shapes.row.0", "entities.editor.layer.2",
                            "entities.editor.layer.2", "entities.editor.plane.xz", "entities.editor.plane.xy",
                            "entities.editor.colour.swatch.0"])
            click(name)
        compare(App.shapes.selected, 0)
        // the grid's cursor, and the keyboard focus
        item("entities.editor.grid").forceActiveFocus()
        key(Qt.Key_Right)
        key(Qt.Key_Tab)
        // but a shortcut with no effect still says so, whatever has the focus
        item("rail-puzzle").forceActiveFocus()
        App.document.newDocument(0)
        App.log.pickCategory(tc.kInput, false)
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verifyNewest(/no effect: nothing to undo \| $/)
    }

    function test_whatIsDoneToTheSelectionIsLogged() {
        App.shapes.addShape()
        App.colours.addColour()
        watchInputs()
        const n = App.log.entries.count
        mouseClick(item("entities.shapes.row.0"))
        compare(App.shapes.selected, 0)
        mouseClick(item("entities.editor.colour.swatch.1"))
        compare(App.colours.drawColour, 1)
        wait(120)
        compare(App.log.entries.count, n, dump(3))
        const g = item("entities.editor.grid")
        const p = g.cellCentre(1, 1)
        mouseClick(g, p.x, p.y)
        verifyNewest(/^S1: \+1 fixed voxel \(C1\) at \(1, 1, 0\) \|  \| Click on /)
        // and so is a setting
        const axes = App.viewport.displayAxes
        mouseClick(item("entities.viewport.toolbar.display"))
        const entry = () => findChild(win.contentItem.parent, "entities.viewport.display.axes") || findChild(win, "entities.viewport.display.axes")
        tryVerify(() => entry() !== null && entry().visible)
        wait(150)
        mouseClick(entry())
        verify(App.viewport.displayAxes !== axes)
        verifyNewest(/ \| Axes: /)
        App.viewport.displayAxes = axes
    }

    function test_aStrokeIsOneLine() {
        watchInputs()
        const n = App.log.entries.count
        const g = item("entities.editor.grid")
        const a = g.cellCentre(0, 0), b = g.cellCentre(2, 0)
        mouseDrag(g, a.x, a.y, b.x - a.x, b.y - a.y, Qt.LeftButton, Qt.NoModifier, 20)
        verifyNewest(/^S1: \+3 fixed voxels \(Default\) at \(0, 0, 0\), \(1, 0, 0\), \(2, 0, 0\) \|  \| Drag on “2D grid/)
        compare(App.log.entries.count, n + 1, dump(3))
    }

    function test_aClickNamesItsControlUnderATooltip() {
        // a tooltip shown: the popups' layer is over the whole window, and takes no click
        watchInputs()
        const g = item("entities.editor.grid")
        const p = g.cellCentre(2, 2)
        mouseMove(g, p.x, p.y)
        tryVerify(() => win.contentItem.Overlay.overlay.visible, 3000, "no tooltip came")
        mouseClick(g, p.x, p.y)
        verifyNewest(/^S1: \+1 fixed voxel \(Default\) at \(2, 2, 0\) \|  \| Click on “2D grid/)
        // and with nothing there to press, there is no line
        const n = App.log.total
        mouseMove(g, p.x, p.y)
        const edge = item("shell.log.resize")
        mouseDrag(edge, 300, edge.height / 2, 0, -30)
        wait(120)
        compare(App.log.total, n, dump(2))
    }

    function test_theSameInputAgainIsCounted() {
        App.document.newDocument(0)
        watchInputs()
        item("entities.viewport.surface").forceActiveFocus()
        const press = () => {
            keyClick(Qt.Key_Z, Qt.ControlModifier)
            verifyNewest(/nothing to undo \| $/)
            wait(100)
        }
        press()
        const n = App.log.entries.count
        press()
        press()
        compare(App.log.entries.count, n)
        compare(value(n - 1, "repeat"), 3)
    }

    function test_whatIsTypedIsNotLogged() {
        watchInputs()
        App.layout.workspace = LayoutController.Entities
        const from = App.log.entries.count                  // other tests typed too
        item("entities.shapes.list").forceActiveFocus()
        keyClick(Qt.Key_Return)                             // renames the selected shape
        tryVerify(() => win.activeFocusItem !== null && /labelField$/.test(win.activeFocusItem.objectName), 2000)
        for (const c of "qxz")
            keyClick(c)
        keyClick(Qt.Key_Return)
        verifyNewest(/^S1 “qxz”: named “qxz” \|  \| (Return|Enter|↵) on /)               // the name is what the edit changed
        let typing = 0
        for (let i = from; i < App.log.entries.count; i++) {
            const t = value(i, "message")
            if (t.indexOf("Typing") === 0) {
                typing++
                verify(t.indexOf("qxz") < 0, t)
            }
            verify(!/^[qxzQXZ]\b/.test(t), t)
        }
        compare(typing, 1, dump(12))
    }

    // Pelikan Burr, its messages closed
    function openBurr() {
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
        win.requestActivate()
        tryVerify(() => win.active, 3000)
    }

    // the selected shape's name, being edited
    function renameField() {
        item("entities.shapes.list").forceActiveFocus()
        keyClick(Qt.Key_Return)
        tryVerify(() => win.activeFocusItem !== null && /labelField$/.test(win.activeFocusItem.objectName), 2000)
        return win.activeFocusItem
    }

    function test_theKeysThatEditATextFieldSaySo() {
        const clip = createTemporaryQmlObject("import QtQuick; TextEdit { text: 'qxz' }", win.contentItem)
        clip.selectAll()
        clip.copy()
        watchInputs()
        const field = renameField()
        wait(120)
        keyClick(Qt.Key_A, Qt.ControlModifier)
        keyClick(Qt.Key_V, Qt.ControlModifier)
        compare(field.text, "qxz")
        verifyNewest(/V \| text edited \| $/)
        verify(newest().indexOf("qxz") < 0, newest())
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verify(field.text !== "qxz")
        verifyNewest(/Z \| text edited \| $/)
        // what the field does with a key and keeps its text: no line
        const n = App.log.total
        for (const k of [Qt.Key_A, Qt.Key_C]) {
            keyClick(k, Qt.ControlModifier)
            wait(120)
            compare(App.log.total, n, "key " + k + dump(3))
        }
        // one it does not take is still no shortcut
        keyClick(Qt.Key_F9)
        verifyNewest(/^F9 \| no effect: not a shortcut here \| $/)
        keyClick(Qt.Key_Escape)
    }

    function test_whatIsTypedWhileTheViewTurnsSaysSo() {
        watchInputs()
        renameField()
        wait(120)
        App.commands.trigger("view.top")
        verify(App.viewport.animating)
        keyClick("a")
        verifyNewest(/^Typing in .* \| text edited \| $/)
        keyClick(Qt.Key_Escape)
        tryVerify(() => !App.viewport.animating, 3000)
        App.commands.trigger("view.home")
        tryVerify(() => !App.viewport.animating, 3000)
    }

    function test_theKeysThatScrollADialogLeaveNoLine() {
        openLog()
        App.commands.trigger("settings")
        let d = null
        tryVerify(() => (d = findChild(win, "settings.dialog")) !== null && d.opened, 3000)
        findChild(d.contentItem, "settings.tooltips").forceActiveFocus()
        wait(200)
        const n = App.log.total
        for (const k of [Qt.Key_Down, Qt.Key_PageDown, Qt.Key_Up, Qt.Key_End, Qt.Key_Home]) {
            keyClick(k)
            wait(120)
            compare(App.log.total, n, "key " + k + dump(3))
        }
        // one nothing there has a use for, and one that waits
        App.log.pickCategory(tc.kInput, false)
        keyClick(Qt.Key_F9)
        verifyNewest(/^F9 \| no effect: not a shortcut here \| $/)
        keyClick(Qt.Key_S, Qt.ControlModifier)
        verifyNewest(/S \| no effect: .*waits until the dialog is closed \| $/)
        d.close()
        tryCompare(d, "visible", false)
    }

    function test_aClickInAScrolledWindowNamesItsControl() {
        const view = item("shell.scroller")
        win.minimumWidth = 910
        win.minimumHeight = 432
        win.width = 910
        win.height = 432
        waitForRendering(win.contentItem)
        tryVerify(() => view.scrollsY, 2000)
        view.contentY = 5
        view.contentX = 40
        const button = item("entities.shapes.new")
        const at = button.mapToItem(view, 0, 0)
        verify(at.x >= 0 && at.y >= 0, "in sight, at " + at.x + ", " + at.y)
        mouseClick(button)
        openLog()
        App.log.pickCategory(tc.kEntities, false)
        verifyNewest(/^Shape S2 added \|  \| Click on “.*New.*”$/)
    }

    function test_hidingAPieceLeavesNoLine() {
        openBurr()
        App.layout.workspace = LayoutController.Solver
        openLog()
        const surface = item("entities.viewport.surface")
        wait(200)
        const n = App.log.total
        const quiet = (what) => { wait(120); compare(App.log.total, n, what + dump(3)) }
        mouseClick(surface, surface.width / 2, surface.height / 2, Qt.LeftButton, Qt.ShiftModifier)
        quiet("Shift+click on a piece")
        mouseClick(surface, 3, surface.height / 2, Qt.LeftButton, Qt.ShiftModifier)
        quiet("Shift+click beside them")
        mouseClick(item("solver.pieces.chip." + App.solver.pieces.value(0, "pid")))
        quiet("a piece's chip")
        App.solver.showAllPieces()
        App.layout.workspace = LayoutController.Entities
    }

    function test_theKeysInTheCommentEditSaySo() {
        watchInputs()
        App.commands.trigger("editcomment")
        const d = findChild(win, "shell.comment.dialog")
        tryCompare(d, "opened", true)
        const text = findChild(d.contentItem, "shell.comment.text")
        tryVerify(() => text.activeFocus, 2000)
        keyClick(Qt.Key_X)
        keyClick(Qt.Key_Return)
        compare(text.text, "x\n")
        verifyNewest(/ on .* \| text edited \| $/)
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verify(text.text !== "x\n")
        verifyNewest(/Z \| text edited \| $/)
        const n = App.log.total
        keyClick(Qt.Key_Up)
        wait(120)
        compare(App.log.total, n, dump(3))
        d.reject()
        tryCompare(d, "visible", false)
    }

    function test_optionTypesOnMacOS() {
        if (Qt.platform.os !== "osx")
            skip("Alt+letter is an access key")
        watchInputs()
        const field = renameField()
        keyClick("a")
        wait(120)
        const from = App.log.entries.count
        // "@" with Option, as on a German keyboard; the test's keys carry the key's own character
        keyClick("@", Qt.AltModifier)
        keyClick(Qt.Key_L, Qt.AltModifier)
        keyClick(Qt.Key_L, Qt.AltModifier | Qt.ShiftModifier)
        wait(120)
        for (let i = from - 1; i < App.log.entries.count; i++)
            verify(/^Typing/.test(value(i, "message")), value(i, "message"))
        keyClick(Qt.Key_Escape)
        // where nothing is typed it is a key like another
        item("entities.viewport.surface").forceActiveFocus()
        keyClick(Qt.Key_L, Qt.AltModifier)
        verifyNewest(/L \| no effect: not a shortcut here \| $/)
    }

    function test_theKeysInTheColourRulesLeaveNoLine() {
        for (let i = 0; i < 3; i++)
            App.colours.addColour()
        App.puzzle.newProblem()
        App.puzzle.setSectionOpen("rules", true)            // it is remembered, and closed at first
        App.layout.workspace = LayoutController.Puzzle
        watchInputs()
        item("puzzle.rules.grid").forceActiveFocus()
        wait(120)
        const n = App.log.total
        for (const k of [Qt.Key_Right, Qt.Key_Down, Qt.Key_Left, Qt.Key_Up, Qt.Key_Up]) {
            keyClick(k)
            wait(120)
            compare(App.log.total, n, "key " + k + dump(3))
        }
        // a rule is an edit
        keyClick(Qt.Key_Space)
        verifyNewest(/ \|  \| .* on “Colour rules/)
        compare(App.log.total, n + 1)
    }

    function test_theKeysInTheMovementsTreeLeaveNoLine() {
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
        win.requestActivate()
        tryVerify(() => win.active, 3000)
        App.layout.workspace = LayoutController.Solver
        openLog()
        App.solver.toggleExplorer("movements")
        const mv = App.solver.movements
        tryVerify(() => findChild(win.contentItem, "solver.movements.tree") !== null)
        const tree = item("solver.movements.tree")
        tryVerify(() => tree.activeFocus)
        // what the search finds comes by itself, whatever was pressed
        keyClick(Qt.Key_Right)
        tryVerify(() => !mv.busy && mv.rows.count > 2)
        wait(120)
        verifyNewest(/^Movements: Found .* \|  \| $/)
        const n = App.log.total
        for (const k of [Qt.Key_Down, Qt.Key_Down, Qt.Key_Up, Qt.Key_End, Qt.Key_Down, Qt.Key_Home, Qt.Key_Up, Qt.Key_Left, Qt.Key_Return]) {
            keyClick(k)
            wait(120)
            compare(App.log.total, n, "key " + k + dump(3))
        }
        App.solver.closeExplorer()
        App.layout.workspace = LayoutController.Entities
    }

    function test_aFailedExportKeepsToItsRow() {
        const list = openLog()
        App.images.failed("Could not write the image to\nx001.png\n\nCheck that the path exists and is writable.")
        list.positionViewAtEnd()
        const row = item("log.row." + (list.count - 1))
        const message = findChild(row, "message")
        verify(message.text.indexOf("Image export failed: ") === 0, message.text)
        verify(message.paintedHeight <= row.height, message.paintedHeight + " in " + row.height)
    }

    function test_theLogDoesNotLogItself() {
        const list = openLog()
        wait(100)
        const n = App.log.total
        value(0, "message")                                 // scrolled to
        mouseClick(item("log.row.0"))
        keyClick(Qt.Key_Down)
        mouseWheel(list, 50, 50, 0, -120)
        mouseClick(item("log.category." + tc.kFile))
        wait(350)
        compare(App.log.total, n, dump(5))
    }

    function test_itsControlsHaveNames() {
        openLog()
        for (const name of ["log.search", "log.category.all", "log.category.0", "log.problems", "log.copy",
                            "log.details.toggle", "log.close", "log.list", "status.log.0", "status.log.toggle"])
            verify(item(name).Accessible.name.length > 0, name + " has no accessible name")
    }
}

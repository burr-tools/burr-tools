import QtQuick
import QtQuick.Controls
import QtTest
import BurrTools.Ui
import BurrTools.Test

// The Solver workspace through the real Main.qml: the cards replace the
// placeholders, their fixed heights per density, the list's keys and its
// sticky focus, Manage's preview and confirmation, the piece chips
// (test plan, C19, C20, C21).
TestCase {
    id: tc
    name: "Solver"
    when: windowShown

    Component { id: mainComponent; Main {} }

    property var win

    function init() {
        failOnWarning(/^(?!No QRhi found for window|This plugin does not support grabbing the keyboard|QUnifiedTimer::stopAnimationDriver: driver is not running).*/)
        App.settings.density = "standard"
        App.layout.workspace = LayoutController.Entities
        App.layout.leftCollapsed = false
        App.layout.rightCollapsed = false
        App.document.newDocument(0)
        win = createTemporaryObject(mainComponent, tc)
        verify(win !== null, "Main.qml failed to load")
        win.width = 1600
        win.height = 1000
        waitForRendering(win.contentItem)
        tryVerify(() => win.contentReady, 5000)
        win.requestActivate()
        tryVerify(() => win.active, 3000)
        // Pelikan Burr: one stored solution, found with the disassembly
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m !== null && m.visible)
                m.close()
        }
        App.layout.workspace = LayoutController.Solver
        waitForRendering(win.contentItem)
        // the closed message leaves the window without a focus item
        win.requestActivate()
        tryVerify(() => win.active, 3000)
        win.contentItem.forceActiveFocus()
    }

    function cleanup() {
        App.document.holdLoadingForTesting(false)
        App.document.setStageFromForTesting(5 * 1024 * 1024)
        App.solver.closeExplorer()            // the left card unfolds with it
        App.settings.density = "standard"
        App.solver.view = "list"
        App.solver.xray = true
        App.layout.workspace = LayoutController.Solver
        App.layout.leftCollapsed = false
        App.layout.rightCollapsed = false
        App.layout.workspace = LayoutController.Entities
    }

    function item(name) {
        let o = null
        tryVerify(() => (o = findChild(win.contentItem, name)) !== null, 2000, "no item " + name)
        return o
    }

    // the assemblies of a run without the disassembly check: twelve rows
    function solveAssemblies() {
        App.solver.disassemble = false
        App.solver.start()
        tryVerify(() => !App.solver.solving, 30000)
        compare(App.solver.shownCount, 12)
        waitForRendering(win.contentItem)
    }

    function test_theCardsReplaceThePlaceholders() {
        // AC-C19-01: the sections in their order
        verify(item("solver.left").visible)
        verify(item("solver.right").visible)
        compare(item("solver.right").title, "Solutions")
        const order = ["solver.problem", "solver.mode.asm", "solver.options", "solver.run", "solver.pieces"]
            .map((n) => item(n).mapToItem(item("solver.left"), 0, 0).y)
        for (let i = 1; i < order.length; i++)
            verify(order[i - 1] < order[i], "section " + i + " below the one before")
        verify(item("solver.mode.dis").selected, "the stored results were found with the disassembly")
        // where the pieces may rotate, the disassembly turns them too, and says so
        const dis = item("solver.mode.dis")
        verify(dis.Accessible.description.endsWith("moving pieces along the voxel axes."))
        App.puzzle.setRotation(true)
        tryVerify(() => App.solver.rotates)
        verify(dis.Accessible.description.includes("turning them where they may rotate"))
        App.puzzle.setRotation(false)
        tryVerify(() => !App.solver.rotates)
        verify(!item("solver.options.drop").visible, "Don't keep is in the collapsed Search options")
        compare(item("solver.list").count, 1)
        // no assembler Step (product decision 2026-12-12), no Placements (2026-12-10)
        compare(findChild(win.contentItem, "solver.explorer"), null)
        compare(findChild(win.contentItem, "solver.explorer.step"), null)
        // the right card: Manage, Movements, Export, then the list down to the card's end
        const right = item("solver.right")
        const at = (n) => item(n).mapToItem(right, 0, 0)
        verify(at("solver.act.manage").x < at("solver.act.movements").x)
        verify(at("solver.act.movements").x < at("solver.act.stl").x)
        verify(at("solver.act.manage").y < at("solver.list").y, "the buttons above the list")
        const list = item("solver.list")
        verify(right.mapToItem(null, 0, right.height).y - list.mapToItem(null, 0, list.height).y < 60,
               "the list takes the height left")
        // the player floats at the bottom centre of the 3D view
        const view = item("entities.viewport")
        const player = item("solver.player")
        compare(player.parent, view)
        verify(Math.abs(player.x + player.width / 2 - view.width / 2) <= 1, "centred")
        verify(player.y + player.height <= view.height && player.y > view.height / 2, "at the bottom")
    }

    function test_searchOptionsAreCollapsedAndCountTheirChanges() {
        // AC-C19-03
        const options = item("solver.options")
        verify(!options.open)
        compare(options.summary, "")
        App.solver.thoroughRotation = true
        App.solver.limit = 40
        compare(options.summary, "· 2 changed")
        mouseClick(item("solver.options.header"))
        tryVerify(() => options.open)
        compare(options.summary, "")
        App.solver.resetOptions()
        App.solver.optionsOpen = false
    }

    function test_theFixedHeightsFollowTheDensity_data() {
        // density.md §1 (AC-C20-08)
        return [
            { tag: "standard", density: "standard", player: 72, row: 28 },
            { tag: "minimal", density: "minimal", player: 60, row: 26 },
        ]
    }
    function test_theFixedHeightsFollowTheDensity(data) {
        App.settings.density = data.density
        waitForRendering(win.contentItem)
        compare(item("solver.player").height, data.player)
        compare(item("solver.list.row.0").height, data.row)
        // the player keeps its height without a disassembly to play
        App.solver.deleteDisassembly(false)
        waitForRendering(win.contentItem)
        compare(item("solver.player").height, data.player)
        verify(item("solver.player.message").visible)
        compare(item("solver.list.footer").visible, data.density === "standard")
    }

    function test_theListTakesTheKeysAndKeepsThemOverTheView() {
        // AC-C20-07: a click on a row gives the list the keys; the 3D view's
        // toolbar and the player's transport do not take them away
        solveAssemblies()
        mouseClick(item("solver.list.row.0"))
        const list = item("solver.list")
        tryVerify(() => list.activeFocus)
        keyClick(Qt.Key_Down)
        compare(App.solver.selectedRow, 1)
        keyClick(Qt.Key_PageDown)
        compare(App.solver.selectedRow, 9)
        mouseClick(item("entities.viewport.toolbar.orbit"))
        mouseClick(item("entities.viewport.surface"))
        mouseClick(item("entities.viewport.cube"))
        verify(list.activeFocus, "the list still has the keys")
        keyClick(Qt.Key_Home)
        compare(App.solver.selectedRow, 0)
    }

    function test_deleteAsksAndRemoves() {
        // PR-32: not undoable, so it asks; Del on the list is Manage ▸ At
        solveAssemblies()
        mouseClick(item("solver.list.row.3"))
        keyClick(Qt.Key_Delete)
        let dialog = null
        tryVerify(() => (dialog = findChild(win, "solver.removeDialog")) !== null && dialog.opened, 2000)
        compare(dialog.title, "Delete 1 solution?")
        verify(App.commands.blocked)                     // counted as modal
        compare(App.solver.shownCount, 12)
        mouseClick(findChild(dialog.footer, "solver.removeDialog.confirm"))
        tryVerify(() => !dialog.visible, 1000)
        compare(App.solver.shownCount, 11)
        compare(App.solver.selectedRow, 3)
        // the keys go back to the list the Delete came from
        tryVerify(() => item("solver.list").activeFocus)
    }

    function test_manageItemsFollowTheResults() {
        // a Remove item counts the rows it would take, again after each run: the
        // stored solution alone has nothing before it
        App.solver.selectRow(0)
        mouseClick(item("solver.act.manage"))
        let menu = null
        tryVerify(() => (menu = findChild(win, "solver.manage")) !== null && menu.opened, 2000)
        verify(!findChild(menu.contentItem, "solver.manage.remove.1").enabled)
        menu.close()
        tryVerify(() => !menu.visible)
        solveAssemblies()
        App.solver.selectRow(9)
        mouseClick(item("solver.act.manage"))
        tryVerify(() => menu.opened, 2000)
        tryVerify(() => findChild(menu.contentItem, "solver.manage.remove.1").enabled)
        compare(findChild(menu.contentItem, "solver.manage.remove.4").count, App.solver.savedCount)
        menu.close()
        tryVerify(() => !menu.visible)
        // closed, nothing is counted: each count walks every solution
        compare(findChild(menu.contentItem, "solver.manage.remove.4").count, 0)
    }

    function test_aRunButtonThatGreysOutHandsTheFocusOn() {
        // Start disables itself: the focus goes on to Stop, then to Continue or Start
        App.solver.disassemble = false
        const start = item("solver.run.start")
        mouseClick(start)
        tryVerify(() => !App.solver.solving, 30000)
        const run = ["solver.run.prep", "solver.run.start", "solver.run.cont", "solver.run.stop"].map((n) => item(n))
        tryVerify(() => run.some((b) => b.activeFocus && b.enabled), 2000, "a Run button keeps the keys")
    }

    function test_analyseDisassemblyHandsTheKeyboardOn() {
        // the analysis it starts greys it out: the keys go on to Manage, which
        // stops the analysis then, never to nowhere
        solveAssemblies()
        App.solver.selectRow(0)
        tryCompare(App.solver, "playerState", SolverController.NotChecked)
        const analyse = item("solver.player.analyse")
        verify(analyse.visible && analyse.enabled)
        analyse.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => analyse.activeFocus)
        keyClick(Qt.Key_Space)
        tryVerify(() => item("solver.act.manage").activeFocus, 2000, "Manage has the keys")
        tryVerify(() => !App.solver.analysing, 30000)
        verify(win.activeFocusItem !== null && win.activeFocusItem !== win.contentItem)
    }

    function test_hoveringARemoveItemPreviewsItsRows() {
        // AC-C20-05: the rows a Remove item would take are tinted
        solveAssemblies()
        App.solver.selectRow(9)
        mouseClick(item("solver.act.manage"))
        let menu = null
        tryVerify(() => (menu = findChild(win, "solver.manage")) !== null && menu.opened, 2000)
        const after = findChild(menu.contentItem, "solver.manage.remove.2")
        mouseMove(after, after.width / 2, after.height / 2)
        tryCompare(App.solver, "previewRemove", 2)
        tryVerify(() => App.solver.solutions.value(10, "willDelete") && App.solver.solutions.value(11, "willDelete"))
        verify(!App.solver.solutions.value(9, "willDelete"))
        keyClick(Qt.Key_Escape)
        tryVerify(() => !menu.visible)
        compare(App.solver.previewRemove, -1)
    }

    function test_aChipCyclesItsStateByClick() {
        // AC-C20-06: the state in the look, a click cycles it
        const chip = item("solver.pieces.chip." + App.solver.pieces.value(0, "pid"))
        compare(chip.pieceState, 0)
        mouseClick(chip)
        tryCompare(chip, "pieceState", 1)
        verify(chip.toolTipText.indexOf("wireframe") >= 0)
        mouseClick(chip)
        tryCompare(chip, "pieceState", 2)
        // hidden: the chip at 42 % opacity, in grey (PR-30)
        tryCompare(chip.contentItem, "opacity", 0.42)
        compare((chip.contentItem.children[1] as Text).color, Theme.muted)
        mouseClick(item("solver.showAll"))
        tryCompare(chip, "pieceState", 0)
    }

    // every Text under `it` whose text holds `part` (as tst_puzzle finds them)
    function textsHolding(it, part, out) {
        const kids = it.children
        for (let i = 0; i < kids.length; i++) {
            const k = kids[i]
            if (k.text !== undefined && k.textFormat !== undefined && String(k.text).indexOf(part) >= 0)
                out.push(k)
            textsHolding(k, part, out)
        }
        return out
    }

    function test_theProblemListShowsNamesAsText() {
        // a name someone typed is never markup, in the button or its list
        // the file was opened in Entities: the picker lists its problems all the same
        compare(App.puzzle.problems.count, 1)
        verify(item("solver.problem").enabled)
        App.puzzle.renameProblem(0, "<b>bold</b>")
        tryVerify(() => App.solver.problemLabel.indexOf("<b>") >= 0)
        mouseClick(item("solver.problem"))
        let list = null
        tryVerify(() => (list = findChild(win, "solver.problem.list")) !== null && list.opened, 2000)
        const inList = textsHolding(list.contentItem, "<b>", [])
        const inButton = textsHolding(item("solver.problem"), "<b>", [])
        const found = inList.concat(inButton)
        verify(inList.length >= 1 && inButton.length >= 1,
               "the name shows in the list (" + inList.length + ") and the button (" + inButton.length + ")")
        for (const t of found)
            compare(t.textFormat, Text.PlainText, "rich text: " + t.text)
        // the row of the problem shown takes the keys (once the popup has them)
        tryVerify(() => findChild(list.contentItem, "solver.problem.list.0").activeFocus)
        keyClick(Qt.Key_Escape)
        tryVerify(() => !list.visible)
    }

    function test_theProblemButtonKeepsItsContrastOnHover() {
        // the grey detail line on the hover fill: a fill the theme's contrast
        // test covers (tst_quality), and an edge that is not the fill's colour
        const button = item("solver.problem")
        mouseMove(button, button.width / 2, button.height / 2)
        tryVerify(() => button.hovered)
        const bg = button.background as Rectangle
        verify(Qt.colorEqual(bg.color, Theme.panel) || Qt.colorEqual(bg.color, Theme.panel2), "fill " + bg.color)
        verify(!Qt.colorEqual(bg.border.color, bg.color), "the edge shows")
        mouseMove(win.contentItem, 1, 1)
    }

    function test_aChipCyclesOncePerKeyPress() {
        // a key held down repeats: the chip goes on one step, not round and round
        const chip = item("solver.pieces.chip." + App.solver.pieces.value(0, "pid"))
        compare(chip.pieceState, 0)
        chip.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => chip.activeFocus)
        keyClick(Qt.Key_Space)
        tryCompare(chip, "pieceState", 1)
        for (const key of [Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter])
            for (let i = 0; i < 3; i++)
                TestKeys.pressAutoRepeat(chip, key)
        wait(50)
        compare(chip.pieceState, 1, "the repeats left it as it was")
        mouseClick(item("solver.showAll"))
        tryCompare(chip, "pieceState", 0)
    }

    function test_aDoubleClickOnARowPlaysIt() {
        // AC-C20-01: a double-click plays the solution
        const row = item("solver.list.row.0")
        compare(App.solver.playerState, SolverController.Playable)
        verify(!App.solver.playing)
        // Snapshots.doubleClick: TestCase's own double-click leaves each
        // press a first tap of the row's TapHandler
        Snapshots.doubleClick(row, 20, row.height / 2)
        tryVerify(() => App.solver.playing)
        compare(App.solver.selectedRow, 0)
        App.solver.togglePlay()
    }

    function test_theSliderAndTheSeekbarTakeTheSameKeys() {
        // AC-C20-07, T-C20-8: in the Slider view → steps a move without
        // changing the solution, Space plays, Esc pauses; the seekbar's Home
        // then → → → is Move 3, and Space plays with the focus kept there
        App.solver.view = "slider"
        waitForRendering(win.contentItem)
        compare(App.solver.playerState, SolverController.Playable)
        const slider = item("solver.slider")
        slider.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => slider.activeFocus)
        keyClick(Qt.Key_Right)
        compare(App.solver.position, 1)
        compare(App.solver.selectedRow, 0)
        keyClick(Qt.Key_Space)
        verify(App.solver.playing)
        keyClick(Qt.Key_Escape)
        verify(!App.solver.playing)
        verify(slider.activeFocus)

        const seek = item("solver.player.seek")
        seek.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => seek.activeFocus)
        keyClick(Qt.Key_Home)
        compare(App.solver.position, 0)
        keyClick(Qt.Key_Right)
        keyClick(Qt.Key_Right)
        keyClick(Qt.Key_Right)
        compare(App.solver.position, 3)
        verify(App.solver.moveText.indexOf("3.0") >= 0, App.solver.moveText)
        keyClick(Qt.Key_Space)
        verify(App.solver.playing)
        verify(seek.activeFocus, "the seekbar keeps the keys while it plays")
        keyClick(Qt.Key_Space)
        verify(!App.solver.playing)
    }

    function test_theSliderChangesSolutionByTheKeysAndKeepsThem() {
        // T-C20-8: ↓ is the next solution, the move back at the start; the
        // slider keeps the keys while its title and tiles change (AC-C20-07)
        solveAssemblies()
        App.solver.view = "slider"
        waitForRendering(win.contentItem)
        const slider = item("solver.slider")
        slider.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => slider.activeFocus)
        keyClick(Qt.Key_Down)
        compare(App.solver.selectedRow, 1)
        compare(App.solver.position, 0)
        waitForRendering(win.contentItem)
        verify(slider.activeFocus)
        keyClick(Qt.Key_Down)
        compare(App.solver.selectedRow, 2)
    }

    function test_theListKeepsTheKeysWhileASolveRefillsIt() {
        // AC-C20-07: focus survives the rows the solver adds and replaces
        solveAssemblies()
        mouseClick(item("solver.list.row.2"))
        const list = item("solver.list")
        tryVerify(() => list.activeFocus)
        App.solver.start()
        tryVerify(() => !App.solver.solving, 30000)
        waitForRendering(win.contentItem)
        verify(list.activeFocus, "the list keeps the keys through the refill")
        const was = App.solver.selectedRow
        keyClick(Qt.Key_Down)
        compare(App.solver.selectedRow, was + 1)
    }

    function test_aChipTakesEnterAndTheArrows() {
        // T-C20-8: Enter cycles the focused chip, → moves the focus on
        const first = item("solver.pieces.chip." + App.solver.pieces.value(0, "pid"))
        const second = item("solver.pieces.chip." + App.solver.pieces.value(1, "pid"))
        first.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => first.activeFocus)
        keyClick(Qt.Key_Return)
        tryCompare(first, "pieceState", 1)
        keyClick(Qt.Key_Right)
        verify(second.activeFocus)
        keyClick(Qt.Key_Left)
        verify(first.activeFocus)
        App.solver.showAllPieces()
    }

    function test_theTransportIsOneTabStop() {
        // the five transport buttons are one Tab stop: Tab leaves the group,
        // the arrows move inside it, a click takes no focus (sticky focus)
        const start = item("solver.player.start")
        const back = item("solver.player.back")
        const play = item("solver.player.play")
        const end = item("solver.player.end")
        // Tab enters at Play until another is used (user feedback 2026-12-13)
        compare(play.focusPolicy, Qt.TabFocus)
        compare(start.focusPolicy, Qt.NoFocus)
        start.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => start.activeFocus)
        keyClick(Qt.Key_Right)
        verify(back.activeFocus)
        keyClick(Qt.Key_Right)
        verify(play.activeFocus)
        keyClick(Qt.Key_End)
        verify(end.activeFocus)
        keyClick(Qt.Key_Tab)
        for (const b of [start, back, play, item("solver.player.fwd"), end])
            verify(!b.activeFocus, "Tab went past the transport")
        keyClick(Qt.Key_Backtab)
        verify(end.activeFocus, "Shift+Tab comes back to the one used last")
    }

    function test_theSliderViewHasItsSortByItsSlider() {
        // Slider view: Sort by sits with the slider
        App.solver.view = "slider"
        waitForRendering(win.contentItem)
        const view = item("solver.sel")
        const sort = item("solver.sort")
        verify(sort.visible)
        compare(sort.parent.parent, view)
        // named on screen: before the options where both fit, else above them;
        // the options inside the card either way, in both densities
        const label = item("solver.sort.label")
        verify(label.visible)
        compare(label.text, "Sort by")
        for (const density of ["standard", "minimal"]) {
            App.settings.density = density
            waitForRendering(win.contentItem)
            const l = label.mapToItem(view, 0, 0), o = sort.mapToItem(view, 0, 0)
            verify(sort.mapToItem(view, sort.width, 0).x <= view.width + 0.5, density + ": the options fit the card")
            verify(l.x < o.x || l.y + label.height <= o.y + 0.5, density + ": the label comes first")
        }
        App.settings.density = "standard"
        waitForRendering(win.contentItem)
        const slider = item("solver.slider")
        verify(sort.mapToItem(view, 0, 0).y > slider.mapToItem(view, 0, 0).y, "below the slider")
        verify(sort.mapToItem(view, 0, 0).y < item("solver.meta").mapToItem(view, 0, 0).y, "above the tiles")
        App.solver.view = "list"
        waitForRendering(win.contentItem)
        verify(!sort.visible)
    }

    function test_movementsOpensUnderTheSolutionsFoldedToTwoRows() {
        solveAssemblies()
        App.solver.selectRow(5)
        const button = item("solver.act.movements")
        verify(button.enabled, "a solution without a disassembly opens too")
        compare(button.Accessible.checked, false)
        const list = item("solver.list")
        const tall = list.height
        mouseClick(button)
        const panel = item("solver.movements")
        tryVerify(() => panel.visible)
        verify(button.Accessible.checked)
        // the left card folds to its rail (its collapse flag as it was); the player stays centred in the view
        tryVerify(() => item("workspace.left.rail").visible)
        verify(!App.layout.leftCollapsed)
        const view = item("entities.viewport")
        const player = item("solver.player")
        tryVerify(() => Math.abs(player.mapToItem(view, 0, 0).x + player.width / 2 - view.width / 2) <= 1)
        // the list folds to two rows, the selected one in view; the tree below it
        tryCompare(list, "height", 2 * Theme.solverListRow)
        verify(tall > list.height)
        verify(!item("solver.list.header").visible)
        const sel = item("solver.list.row.5")
        const y = sel.mapToItem(list, 0, 0).y
        verify(y >= -0.5 && y + sel.height <= list.height + 0.5, "the selected row in view: " + y)
        verify(panel.mapToItem(null, 0, 0).y >= list.mapToItem(null, 0, list.height).y, "below the list")
        compare(item("solver.movements.meter.found").visible, false)   // no disassembly: no path
        // another solution picked in the folded list: its tree
        App.solver.selectRow(6)
        tryCompare(item("solver.movements.title"), "text", "Assembly #%1".arg(App.solver.selectedNumber))
        // the close button: the list as it was, the keys back to the button
        mouseClick(item("solver.movements.close"))
        tryVerify(() => !panel.visible || findChild(win.contentItem, "solver.movements") === null)
        compare(App.solver.explorer, "")
        tryCompare(list, "height", tall)
        tryVerify(() => button.activeFocus)
        tryVerify(() => !item("workspace.left.rail").visible)
        verify(item("solver.left").visible, "the left card back")
    }

    function test_theRightCardsEdgeWidensItWhileMovementsIsOpen() {
        const edge = item("workspace.right.resize")
        verify(!edge.visible, "no edge to drag while Movements is shut")
        const slot = item("workspace.right")
        const own = slot.width
        App.solver.toggleExplorer("movements")
        tryVerify(() => edge.visible)
        tryVerify(() => !slot.animating)
        const line = item("workspace.right.resize.line")
        compare(line.opacity, 0)
        // the edge in the gap before the card
        const at = edge.mapToItem(slot, edge.width / 2, 0)
        verify(at.x < 0 && at.x > -Theme.cardGap - 1, "in the gap: " + at.x)
        // a line on hover
        mouseMove(edge, edge.width / 2, edge.height / 2)
        tryVerify(() => line.opacity > 0.5)
        // dragged left, the card widens; the 3D view gives the room, the player centred in it
        const before = slot.width
        mousePress(edge, edge.width / 2, edge.height / 2)
        mouseMove(edge, edge.width / 2 - 40, edge.height / 2, -1, Qt.LeftButton)
        mouseMove(edge, edge.width / 2 - 80, edge.height / 2, -1, Qt.LeftButton)
        mouseRelease(edge, edge.width / 2 - 80, edge.height / 2)
        tryVerify(() => slot.width >= before + 79, 5000, "wider: " + slot.width)
        compare(App.layout.rightWidth, slot.width)
        const view = item("entities.viewport")
        const player = item("solver.player")
        verify(Math.abs(player.mapToItem(view, 0, 0).x + player.width / 2 - view.width / 2) <= 1)
        // never narrower than the card's own width
        const wide = slot.width
        mousePress(edge, edge.width / 2, edge.height / 2)
        mouseMove(edge, edge.width / 2 + 20, edge.height / 2, -1, Qt.LeftButton)
        mouseMove(edge, edge.width / 2 + wide, edge.height / 2, -1, Qt.LeftButton)
        mouseRelease(edge, edge.width / 2 + wide, edge.height / 2)
        tryCompare(slot, "width", own)
        // closed: the card's own width, no edge
        App.solver.closeExplorer()
        tryVerify(() => !edge.visible)
        tryCompare(slot, "width", own)
    }

    function test_thePlayerSaysTheMoveLeftPlaysCentredAndSpeedsRight() {
        const player = item("solver.player")
        tryVerify(() => player.visible && App.solver.playerState === SolverController.Playable)
        const move = item("solver.player.move")
        const play = item("solver.player.play")
        const speed = item("solver.player.speed")
        const start = item("solver.player.start")
        const end = item("solver.player.end")
        const x = (it) => it.mapToItem(player, 0, 0).x
        verify(Math.abs(x(play) + play.width / 2 - player.width / 2) <= 1, "the transport centred")
        verify(Math.abs(x(move) - player.pad) <= 1, "the move at the left edge: " + x(move))
        verify(x(move) + move.width <= x(start) + 0.5, "left of the transport")
        verify(x(speed) >= x(end) + end.width, "the speed at the right")
        verify(Math.abs(x(speed) + speed.width - (player.width - player.pad)) <= 1, "the speed at the right edge")
        // a narrow, flat dropdown; its list as narrow, opening upward over the scene
        verify(speed.width <= 60, "narrow: " + speed.width)
        verify(speed.flat)
        mouseClick(speed)
        tryVerify(() => speed.popup.opened)
        verify(speed.popup.width <= 90, "the list narrow: " + speed.popup.width)
        verify(speed.popup.y < 0, "upward")
        speed.popup.close()
        tryVerify(() => !speed.popup.visible)
    }

    function test_thePlayerStaysPutWhileTheHintFades() {
        // the hint stepped aside in Entities (its two lines), then the Solver
        // opens: the hint is laid out for it while faded out, and the player
        // is where it stays when the hint comes back (user feedback 2026-12-13)
        const hint = item("entities.viewport.hint")
        App.layout.workspace = LayoutController.Entities
        waitForRendering(win.contentItem)
        hint.opacity = 0                      // as when the scene reaches it
        App.layout.workspace = LayoutController.Solver
        const player = item("solver.player")
        tryVerify(() => player.visible)
        waitForRendering(win.contentItem)
        const lines = [item("solver.viewport.hint"), item("entities.viewport.hint.navigation")]
        verify(!item("entities.viewport.hint.tools").visible)
        tryVerify(() => lines[0].visible && hint.height >= lines[0].height + lines[1].height)
        const y = player.y
        hint.opacity = 1                      // the scene leaves it
        waitForRendering(win.contentItem)
        compare(player.y, y)
        hint.opacity = 0
        waitForRendering(win.contentItem)
        compare(player.y, y)
        hint.opacity = Qt.binding(() => App.viewport.hintCovered ? 0 : 1)
    }

    // a deep tree goes sideways by itself (review of #246, 2026-12-22: its rows were off the card)
    function test_aDeepMovementsTreeGoesSidewaysByItself() {
        App.solver.toggleExplorer("movements")
        const panel = item("solver.movements")
        tryVerify(() => panel.visible)
        const tree = item("solver.movements.tree")
        const mv = App.solver.movements
        const row = 24    // Theme.movementRow here
        compare(Theme.movementRow, row)
        // glided to its place
        const settle = (where) => tryVerify(() => panel.shift === panel.shiftTo, 3000, where)
        const xOf = (r) => r.markerX - panel.shift
        const shows = (r, where) => {
            verify(r !== null, where + ": no row")
            const x = xOf(r)
            verify(x >= 0 && x + 60 <= tree.width - tree.lanesWidth, where + ": " + r.objectName + " at " + x)
        }
        compare(panel.shift, 0)
        for (const step of [4, 30, 60, 103]) {
            App.solver.position = step
            wait(60)
            settle("step " + step)
            shows(item("solver.movements.row." + mv.selectedRow), "step " + step)
        }
        verify(mv.maxColumn > 90)
        verify(panel.shift > 0, "gone sideways")
        // wherever it is scrolled to, the rows in the middle are in the middle of the card,
        // and every row is drawn at its own column
        const at = (y) => tree.itemAt(20, tree.contentY + y)
        const centre = (panel.firstColumn + panel.lastX) / 2
        for (const top of [60, 45, 30]) {
            tree.contentY = tree.originY + top * row
            wait(60)
            settle("scrolled to " + top)
            const mid = at(tree.height / 2)
            verify(Math.abs(xOf(mid) - centre) <= 2 * panel.indent, "row " + top + ": " + xOf(mid) + ", " + centre)
            shows(mid, "scrolled to " + top)
            for (const y of [tree.height / 4, tree.height * 3 / 4]) {
                const other = at(y)
                compare(xOf(other) - xOf(mid), (other.column - mid.column) * panel.indent)
                verify(other.column !== mid.column)
            }
        }
        // up again: the assembly at the left
        tree.positionViewAtBeginning()
        wait(60)
        settle("scrolled to the top")
        compare(panel.shift, 0)
        // the assembly's other moves come after the deep path: one that is picked shows at once
        mv.select(0)
        mv.analyze()
        tryVerify(() => !mv.busy && mv.rows.count > 108)
        const last = mv.rows.count - 1
        mv.select(mv.rows.value(last - 3, "key"))
        wait(60)
        settle("a shallow row beside deep ones")
        shows(item("solver.movements.row." + (last - 3)), "a shallow row beside deep ones")
        // and the deep one before it
        const deep = last - 9
        mv.select(mv.rows.value(deep, "key"))
        wait(60)
        settle("a deep row beside shallow ones")
        shows(item("solver.movements.row." + deep), "a deep row beside shallow ones")
    }

    // rows that scroll by under the pointer are not hovered: only the one it rests on
    function test_aScrolledMovementsTreeIsNotHovered() {
        App.solver.toggleExplorer("movements")
        const tree = item("solver.movements.tree")
        const mv = App.solver.movements
        App.solver.position = 60
        tryVerify(() => mv.rows.count > 50)
        tryCompare(tree, "scrolling", false)
        tree.positionViewAtBeginning()
        tryCompare(tree, "scrolling", false)
        mouseMove(tree, 100, 100)
        mouseMove(tree, 102, 100)
        tryVerify(() => mv.hovered >= 0)
        for (let i = 0; i < 6; i++) {
            tree.contentY += 30
            verify(tree.scrolling)
            compare(mv.hovered, -1)
            wait(20)
            compare(mv.hovered, -1)
        }
        tryCompare(tree, "scrolling", false)
        mouseMove(tree, 104, 100)
        tryCompare(mv, "hovered", tree.itemAt(20, tree.contentY + 100).key)
    }

    function test_theMovementsTreeWalksAndCloses() {
        // Placements is gone for good (product decision 2026-12-10)
        compare(findChild(win.contentItem, "solver.explorer.placements"), null)
        const button = item("solver.act.movements")
        verify(button.enabled)
        App.solver.toggleExplorer("movements")
        const panel = item("solver.movements")
        tryVerify(() => panel.visible)
        // the panel in the right card
        const right = item("solver.right")
        const at = panel.mapToItem(right, 0, 0)
        verify(at.x >= 0 && at.x + panel.width <= right.width + 0.5)
        // the tree has the keys, and says what it is
        const tree = item("solver.movements.tree")
        tryVerify(() => tree.activeFocus)
        compare(tree.Accessible.role, Accessible.Tree)
        compare(item("solver.movements.title").text, "Assembly #%1".arg(App.solver.selectedNumber))
        // Right analyzes the assembly; Down goes to its first move, on the path
        keyClick(Qt.Key_Right)
        tryVerify(() => App.solver.movements.rows.count > 2)
        keyClick(Qt.Key_Down)
        compare(App.solver.movements.selectedRow, 1)
        const row = item("solver.movements.row.1")
        compare(row.Accessible.role, Accessible.TreeItem)
        verify(row.Accessible.selected)
        verify(App.solver.movements.rows.value(1, "onPath"))
        verify(App.solver.movements.rows.value(1, "moveText").length > 0)
        compare(item("solver.movements.meter.found").text, "1 of %1 moves".arg(App.solver.movements.pathTotal))
        // the markers: an open state's chevron, a state not analyzed yet its plus
        compare(item("solver.movements.row.0.marker.icon").name, "chevD")
        compare(item("solver.movements.row.0.marker.icon").rotation, 0)
        compare(item("solver.movements.row.1.marker.icon").name, "plus")
        // the marker is the row's to assistive tech: its tooltip the row's description
        compare(item("solver.movements.row.0").Accessible.description, "Expanded. Right or Left opens or shuts it")
        compare(item("solver.movements.row.1").Accessible.description, "Not analyzed yet: Right finds the moves from here")
        verify(item("solver.movements.row.1.marker").Accessible.ignored)
        // the selected row's frame holds its marker, the first column's too
        for (const i of [0, 1]) {
            const marker = item("solver.movements.row." + i + ".marker")
            const back = item("solver.movements.row." + i + ".back")
            const m = marker.mapToItem(back, 0, 0)
            verify(m.x >= 1 && m.x + marker.width <= back.width, "row " + i + ": the marker in the frame")
            verify(m.y >= 0 && m.y + marker.height <= back.height, "row " + i + ": the marker in the frame")
        }
        // a child a column right of its parent
        verify(item("solver.movements.row.1.marker").x > item("solver.movements.row.0.marker").x)
        // a click on a marker opens or analyzes only: the selection stays (review of #246, item 8)
        const marker1 = item("solver.movements.row.1.marker")
        const key1 = App.solver.movements.rows.value(1, "key")
        App.solver.movements.select(0)
        mouseClick(marker1)
        tryVerify(() => App.solver.movements.rows.value(1, "expanded"))
        compare(App.solver.movements.selected, 0)
        verify(App.solver.movements.note.startsWith("Found"))
        // a click on an action button leaves the keys in the tree (item 6)
        App.solver.movements.select(key1)
        mouseClick(item("solver.movements.prune"))
        verify(tree.activeFocus)
        verify(App.solver.movements.note.startsWith("Pruned"))
        // the counts stay on the card, on a line of their own when the row is full (item 5)
        const meter = item("solver.movements.meter")
        const counts = item("solver.movements.meter.counts")
        verify(counts.visible)
        const c = counts.mapToItem(meter, 0, 0)
        verify(c.x >= -0.5 && c.x + counts.width <= meter.width + 0.5, "the counts on the card")
        compare(counts.width, counts.implicitWidth)   // whole, not cut
        // below the row when it is full, beside the words when not
        const words = item("solver.movements.meter.found")
        if (meter.countsFit)
            verify(c.x >= words.mapToItem(meter, 0, 0).x + words.width)
        else
            verify(c.y >= words.mapToItem(meter, 0, 0).y + words.height)
        // a click picks a row; Esc closes, the keys go back to the button
        mouseClick(item("solver.movements.row.0"))
        compare(App.solver.movements.selected, 0)
        tree.forceActiveFocus()
        keyClick(Qt.Key_Escape)
        tryCompare(App.solver, "explorer", "")
        tryVerify(() => button.activeFocus)
    }

    function test_anOptionsTitleFlipsItsSwitch() {
        // a click on a switch row's words is a click on its switch
        mouseClick(item("solver.options.header"))
        tryVerify(() => App.solver.optionsOpen)
        const label = item("solver.options.thorough.label")
        // the section slides open
        tryVerify(() => label.visible)
        wait(Theme.durCollapse + 50)
        const toggle = item("solver.options.thorough.switch")
        // the card scrolled to the row
        const flick = item("solver.left.sections")
        flick.contentY = Math.max(0, Math.min(label.mapToItem(flick.contentItem, 0, 0).y - 40,
                                              flick.contentHeight - flick.height))
        waitForRendering(win.contentItem)
        verify(!App.solver.thoroughRotation)
        mouseClick(label, 4, label.height / 2)
        verify(App.solver.thoroughRotation)
        verify(toggle.checked)
        mouseClick(label, 4, label.height / 2)
        verify(!App.solver.thoroughRotation)
        verify(!toggle.checked)
        App.solver.resetOptions()
        App.solver.optionsOpen = false
    }

    function test_dontKeepTheDisassembliesIsASearchOption() {
        // the first row of Search options since 2026-12-10, a Tab stop there
        // with the disassembly check, greyed out saying why without it
        verify(App.solver.disassemble)
        const dis = item("solver.mode.dis")
        const header = item("solver.options.header")
        const drop = item("solver.options.drop")
        const dropSwitch = item("solver.options.drop.switch")
        const thorough = item("solver.options.thorough.switch")

        // collapsed: the mode card's Tab goes to the section's header
        dis.forceActiveFocus(Qt.TabFocusReason)
        tryVerify(() => dis.activeFocus)
        keyClick(Qt.Key_Tab)
        verify(header.activeFocus, "nothing between What to check and Search options")
        keyClick(Qt.Key_Tab)
        verify(!dropSwitch.activeFocus && !thorough.activeFocus, "a collapsed section's rows are no Tab stops")

        // open: header, Don't keep, Thorough, and back
        mouseClick(header)
        tryVerify(() => App.solver.optionsOpen)
        tryVerify(() => drop.visible)
        wait(Theme.durCollapse + 50)
        verify(drop.mapToItem(header, 0, 0).y > 0, "below the header")
        verify(drop.mapToItem(thorough, 0, 0).y < 0, "above Thorough rotation check")
        header.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        verify(dropSwitch.activeFocus)
        keyClick(Qt.Key_Space)
        verify(App.solver.dropDisassemblies)
        keyClick(Qt.Key_Tab)
        verify(thorough.activeFocus)
        keyClick(Qt.Key_Backtab)
        verify(dropSwitch.activeFocus)
        keyClick(Qt.Key_Backtab)
        verify(header.activeFocus)
        compare(App.solver.changedOptions, 1)

        // Assemblies only: off, greyed out, no Tab stop, the help says why
        App.solver.disassemble = false
        verify(!App.solver.dropDisassemblies, "it goes with the disassembly check")
        verify(!drop.enabled)
        verify(!dropSwitch.checked)
        compare(drop.help, "Needs the disassembly check (Assemblies and disassembly).")
        header.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        verify(thorough.activeFocus, "the greyed-out row is skipped")
        // Minimal hides help, but not why a row is greyed out
        App.settings.density = "minimal"
        waitForRendering(win.contentItem)
        const reason = item("solver.options.drop.help")
        compare(reason.text, drop.help)
        verify(reason.visible, "the reason shows in Minimal")
        verify(!item("solver.options.thorough.help").visible, "an enabled row's help does not")
        App.settings.density = "standard"

        App.solver.disassemble = true
        App.solver.resetOptions()
        App.solver.optionsOpen = false
        compare(App.solver.changedOptions, 0)
    }

    // a tooltip that opens: after the hover delay, with Settings ▸ Show tooltips on
    function tipOpens(name) {
        let tip = null
        tryVerify(() => (tip = findChild(win, name)) !== null, 2000, "no tooltip " + name)
        tryVerify(() => tip.opened, 2000, name + " opens")
        return tip
    }

    function test_minimalsHiddenHelpIsATooltip() {
        // density.md §2, AC-DEN-03: each help text Minimal hides is its control's tooltip
        App.settings.tooltips = true
        App.settings.density = "minimal"
        waitForRendering(win.contentItem)
        const flick = item("solver.left.sections")

        // the radio cards' descriptions
        const asm = item("solver.mode.asm")
        compare(asm.description, "")
        compare(asm.tip, "Find every way the pieces fit the result.")
        const dis = item("solver.mode.dis")
        compare(dis.description, "")
        verify(dis.tip.startsWith("Also check"))
        mouseMove(asm, asm.width / 2, asm.height / 2)
        compare(tipOpens("solver.mode.asm.tip").text, asm.tip)

        // an option's help: over its words, which flip its switch, as over the switch
        mouseClick(item("solver.options.header"))
        tryVerify(() => App.solver.optionsOpen)
        const label = item("solver.options.thorough.label")
        tryVerify(() => label.visible)
        wait(Theme.durCollapse + 50)
        flick.contentY = Math.max(0, Math.min(label.mapToItem(flick.contentItem, 0, 0).y - 40,
                                              flick.contentHeight - flick.height))
        waitForRendering(win.contentItem)
        mouseMove(label, 4, label.height / 2)
        compare(tipOpens("solver.options.thorough.tip").text,
                "More thorough, slower check for duplicate (rotated) solutions.")

        // the Movements button's tooltip
        const movements = item("solver.act.movements")
        verify(movements.enabled)
        mouseMove(movements, movements.width / 2, movements.height / 2)
        compare(tipOpens("solver.act.movements.tip").text,
                "Explore how the selected solution comes apart, move by move, below the solutions")
        // greyed out, it still says why: the frame round it sees the pointer
        mouseMove(win.contentItem, 5, 5)
        tryVerify(() => !findChild(win, "solver.act.movements.tip").opened)
        movements.enabled = false
        mouseMove(movements, movements.width / 2, movements.height / 2)
        tipOpens("solver.act.movements.tip")
        movements.enabled = Qt.binding(() => App.solver.canMovements)

        // the list's keys: over the list's foot, not over its sort headers
        const list = item("solver.list")
        mouseMove(list, list.width / 2, 10)
        const keys = tipOpens("solver.list.keysTip")
        const keysAt = keys.background.mapToItem(list, 0, 0).y
        verify(keysAt > list.height / 2 && keysAt + keys.background.height <= list.height + 0.5, "over the list's foot: " + keysAt)
        mouseMove(win.contentItem, 5, 5)
        tryVerify(() => !keys.visible)

        // Keep every: one text for its help and its tooltip, which the keyboard reaches too
        const keep = item("solver.options.keepEvery")
        compare(keep.tip, "Keep only every n-th solution found; 1 keeps them all")
        item("solver.options.sort").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        verify(item("solver.options.keepEvery.input").activeFocus)
        verify(App.keyboardCues.navigating)
        compare(tipOpens("solver.options.keepEvery.tip").text, keep.tip)
        // typing hides it
        keyClick(Qt.Key_5)
        tryVerify(() => !findChild(win, "solver.options.keepEvery.tip").visible)
        keyClick(Qt.Key_Escape)

        App.solver.resetOptions()
        App.solver.optionsOpen = false
    }

    function test_theManageMenuOpensInsideTheWindow() {
        // wider than the card: it opens leftwards from the button's right edge
        for (const density of ["standard", "minimal"]) {
            App.settings.density = density
            waitForRendering(win.contentItem)
            const button = item("solver.act.manage")
            mouseClick(button)
            let menu = null
            tryVerify(() => (menu = findChild(win, "solver.manage")) !== null && menu.opened, 2000)
            const left = menu.background.mapToItem(null, 0, 0).x
            const right = menu.background.mapToItem(null, menu.background.width, 0).x
            verify(Math.abs(right - button.mapToItem(null, button.width, 0).x) <= 1, density + ": its right edge the button's")
            verify(left >= 0 && right <= win.width, density + ": inside the window, " + left + " to " + right)
            keyClick(Qt.Key_Escape)
            tryVerify(() => !menu.visible)
        }
    }

    function test_theSliderStaysPutWithOneSolution() {
        // Pelikan Burr's one solution: the slider has nowhere to go
        compare(App.solver.shownCount, 1)
        App.solver.view = "slider"
        waitForRendering(win.contentItem)
        const slider = item("solver.slider")
        const handle = item("solver.slider.handle")
        verify(slider.visible)
        const start = handle.x
        mousePress(slider, handle.x + handle.width / 2, slider.height / 2)
        for (let i = 1; i <= 5; i++)
            mouseMove(slider, handle.x + i * slider.width / 8, slider.height / 2)
        compare(handle.x, start)
        mouseRelease(slider, slider.width * 0.7, slider.height / 2)
        compare(handle.x, start)
        compare(App.solver.selectedRow, 0)
        // still a control, whose keys step the moves (test_theSliderAndTheSeekbarTakeTheSameKeys)
        verify(slider.enabled)
        // more than one: it moves
        solveAssemblies()
        mousePress(slider, handle.x + handle.width / 2, slider.height / 2)
        for (let i = 1; i <= 5; i++)
            mouseMove(slider, slider.width * 0.1 + i * slider.width / 8, slider.height / 2)
        verify(handle.x > start)
        mouseRelease(slider, slider.width * 0.7, slider.height / 2)
        verify(App.solver.selectedRow > 0)
    }

    function test_theSliderViewScrubsWithoutANewSlider() {
        // AC-C20-02
        solveAssemblies()
        App.solver.view = "slider"
        waitForRendering(win.contentItem)
        const slider = item("solver.slider")
        verify(slider.visible)
        verify(!item("solver.list").visible)
        slider.value = 6
        slider.moved()
        compare(App.solver.selectedRow, 5)
        compare(item("solver.slider"), slider)
        verify(item("solver.sort").visible)
    }

    function test_theSliderSortKeepsItsButtonsAndSkipsWhatCannotSort() {
        // assemblies alone: Level and Moves cannot sort, so they are greyed out
        // and the arrows go from Number to Pieces, as the list's headers do
        solveAssemblies()
        App.solver.view = "slider"
        waitForRendering(win.contentItem)
        verify(!App.solver.levelSortable)
        const sort = item("solver.sort")
        const number = item("solver.sort.0")
        verify(!item("solver.sort.1").enabled)
        verify(!item("solver.sort.2").enabled)
        verify(item("solver.sort.3").enabled)
        compare(App.solver.sortKey, 0)
        sort.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Right)
        compare(App.solver.sortKey, 3)
        keyClick(Qt.Key_Right)
        compare(App.solver.sortKey, 3, "nothing past Pieces")
        keyClick(Qt.Key_Left)
        compare(App.solver.sortKey, 0)
        // the direction changes the option's words, not the buttons: a new
        // button would lose a click begun on the old one
        compare(number.contentItem.text, "Number ▲")
        keyClick(Qt.Key_Space)
        verify(App.solver.sortDescending)
        compare(number.contentItem.text, "Number ▼")
        App.solver.selectRow(4)
        compare(item("solver.sort.0"), number)
        keyClick(Qt.Key_Space)
        verify(!App.solver.sortDescending)
    }

    function test_theViewTagStopsShortOfTheToolbar() {
        // akoehn on #216: "Solution 1 of 100" ran under the toolbar. It
        // shortens ("Soln 1/12"), then goes to a line of its own, stacked,
        // and where not even that fits beside the toolbar, under it
        solveAssemblies()
        App.solver.selectRow(0)
        const tag = item("solver.viewport.tag")
        const words = item("solver.viewport.tag.solution")
        const toolbar = item("entities.viewport.toolbar")
        const steps = []
        for (const width of [1600, 1280, 1100, 960]) {
            win.width = width
            win.height = 640
            waitForRendering(win.contentItem)
            const right = tag.mapToItem(null, tag.width, 0).x
            const top = tag.mapToItem(null, 0, 0).y
            const toolbarLeft = toolbar.mapToItem(null, 0, 0).x
            const toolbarBottom = toolbar.mapToItem(null, 0, toolbar.height).y
            verify(right <= toolbarLeft || top >= toolbarBottom,
                   width + ": the tag (to " + right + ", from " + top + ") under the toolbar (from "
                   + toolbarLeft + ", to " + toolbarBottom + "); form " + tag.form + ", room " + tag.room)
            // 0 full, 1 short, 2 stacked under the chip, 3 under the toolbar
            steps.push(tag.below ? 3 : tag.form)
            if (tag.form === 2)
                compare(item("solver.viewport.tag.stacked").text, "Solution\n1 of 12")
        }
        compare(steps[0], 0)
        // narrower windows take the narrower forms, in order, never back
        for (let i = 1; i < steps.length; i++)
            verify(steps[i] >= steps[i - 1], steps.join(" "))
        verify(steps[steps.length - 1] > 0, "the narrowest window gives way: " + steps.join(" "))

        // a problem without a name: no "·" before the solution's words
        win.width = 1600
        waitForRendering(win.contentItem)
        compare(words.text, "· Solution 1 of 12")
        App.puzzle.renameProblem(0, "")
        waitForRendering(win.contentItem)
        verify(!item("solver.viewport.tag.name").visible)
        compare(words.text, "Solution 1 of 12")
    }

    function test_theSolverFitsASmallWindow() {
        // akoehn on #216: at 960 x 640 the piece buttons were pushed out of the
        // card. The piece display is the left card's last section, which
        // scrolls; the player stays inside the 3D view, clear of the hint
        win.width = 960
        win.height = 640
        waitForRendering(win.contentItem)
        // Tab from Show all, in the section's title row, to the first chip
        item("solver.showAll").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        const chip = item("solver.pieces.chip." + App.solver.pieces.value(0, "pid"))
        tryVerify(() => chip.activeFocus)
        waitForRendering(win.contentItem)
        const left = item("solver.left")
        const c = chip.mapToItem(left, 0, 0)
        verify(c.y >= 0 && c.y + chip.height <= left.height + 1, "the focused chip scrolled into view: " + c.y)
        const view = item("entities.viewport")
        const player = item("solver.player")
        const p = player.mapToItem(view, 0, 0)
        verify(p.x >= 0 && p.x + player.width <= view.width + 0.5, "the player inside the view")
        const hint = item("entities.viewport.hint")
        if (hint.visible) {
            const h = hint.mapToItem(view, 0, 0)
            verify(p.y + player.height <= h.y + 0.5 || h.x + hint.width <= p.x, "clear of the hint")
        }
        verify(item("solver.list").height >= 3 * Theme.solverListRow - 1, "three rows of the list at least")
    }

    function test_shiftClickHidesAPiece() {
        // legacy's: a look inside the assembly by clicking what is in the way
        solveAssemblies()
        App.solver.selectRow(0)
        App.solver.showAllPieces()
        waitForRendering(win.contentItem)
        const canvas = item("entities.viewport.surface")
        const hidden = () => {
            let n = 0
            for (let i = 0; i < App.solver.pieces.count; i++)
                if (App.solver.pieces.value(i, "pieceState") === 2)
                    n++
            return n
        }
        compare(hidden(), 0)
        mouseClick(canvas, canvas.width / 2, canvas.height / 2)
        compare(hidden(), 0)                         // a plain click does nothing
        mouseClick(canvas, canvas.width / 2, canvas.height / 2, Qt.LeftButton, Qt.ShiftModifier)
        compare(hidden(), 1)
        mouseClick(canvas, 3, canvas.height / 2, Qt.LeftButton, Qt.ShiftModifier)
        compare(hidden(), 1)                         // beside the assembly
        App.solver.showAllPieces()
        compare(hidden(), 0)
    }

    function test_aLargeFileBeingReadSaysSo() {
        // every file stages here, and is put in a step at a time
        App.document.setStageFromForTesting(0)
        App.document.holdLoadingForTesting(true)
        App.document.openFile(Qt.resolvedUrl("../../../examples/SolidSixPieceBurrs.xmpuzzle"))
        const row = item("solver.loading")
        verify(!row.visible, "nothing of it shows yet")
        verify(!item("solver.run.start").enabled)
        verify(!item("solver.act.manage").enabled)
        // the document before has solutions too; new ones show within half a second
        for (let i = 0; i < 40 && !(App.document.reading && App.solver.shownCount > 0); i++) {
            App.document.loadStepForTesting()
            wait(App.document.reading ? 600 : 50)
        }
        verify(App.document.reading && App.solver.shownCount > 0)
        verify(App.document.readOnly)
        tryVerify(() => row.visible, 2000)
        waitForRendering(win.contentItem)
        // the words and the percentage at their widths, the bar all the rest
        const bar = item("solver.loading.bar")
        const words = item("solver.loading.text")
        const pct = item("solver.loading.pct")
        fuzzyCompare(words.width, words.implicitWidth, 1)       // laid out to whole pixels
        fuzzyCompare(bar.width, row.width - words.width - pct.width - 2 * row.spacing, 1)
        verify(bar.width >= 60, "the bar " + bar.width + " of " + row.width)
        verify(item("solver.loading.fill").width <= bar.width)
        // neither a run nor a change of what is there
        for (const name of ["solver.run.prep", "solver.run.start", "solver.run.cont", "solver.run.stop",
                            "solver.act.manage", "solver.act.movements"])
            verify(!item(name).enabled, name)
        // the picker: the problems so far, and that more may follow
        item("solver.problem").clicked()
        let more = null
        tryVerify(() => (more = findChild(win, "solver.problem.list.more")) !== null && more.visible, 2000)
        keyClick(Qt.Key_Escape)
        // so does the Puzzle workspace's list
        App.layout.workspace = LayoutController.Puzzle
        waitForRendering(win.contentItem)
        verify(item("puzzle.problems.more").visible)
        verify(item("status.text").text.includes("read only until all of it is in"))
        App.puzzle.newProblem()
        compare(App.puzzle.problems.count, 1)
        // the end: all of it goes, and the solver may start
        App.document.holdLoadingForTesting(false)
        tryVerify(() => !App.document.readOnly, 10000)
        verify(!item("puzzle.problems.more").visible)
        App.layout.workspace = LayoutController.Solver
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m !== null && m.visible)
                m.close()
        }
        tryVerify(() => !row.visible, 2000)
        verify(item("solver.run.start").enabled)
        verify(item("solver.act.manage").enabled)
    }

    function test_theViewIsReadOnly() {
        // AC-C21-04: no Edit button, the tag, the Display menu's wireframe item
        verify(!item("entities.viewport.toolbar.edit").visible)
        verify(item("solver.viewport.tag").visible)
        mouseClick(item("entities.viewport.toolbar.display"))
        let xray = null
        tryVerify(() => (xray = findChild(win, "solver.viewport.display.xray")) !== null && xray.visible, 2000)
        verify(xray.selected, "Show through solid pieces is on by default")
        verify(!findChild(win, "entities.viewport.display.axes").visible)
        keyClick(Qt.Key_Escape)
    }
}

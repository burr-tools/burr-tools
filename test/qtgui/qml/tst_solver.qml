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
        App.settings.density = "standard"
        App.solver.view = "list"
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
        const order = ["solver.problem", "solver.mode.asm", "solver.options", "solver.run", "solver.explorer"]
            .map((n) => item(n).mapToItem(item("solver.left"), 0, 0).y)
        for (let i = 1; i < order.length; i++)
            verify(order[i - 1] < order[i], "section " + i + " below the one before")
        verify(item("solver.mode.dis").selected, "the stored results were found with the disassembly")
        verify(!item("solver.options.drop").visible, "Don't keep is in the collapsed Search options")
        compare(item("solver.list").count, 1)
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
            { tag: "standard", density: "standard", player: 112, pieces: 104, row: 28 },
            { tag: "minimal", density: "minimal", player: 84, pieces: 76, row: 26 },
        ]
    }
    function test_theFixedHeightsFollowTheDensity(data) {
        App.settings.density = data.density
        waitForRendering(win.contentItem)
        compare(item("solver.player").height, data.player)
        // the piece display at least its own height: it takes what the list leaves
        verify(item("solver.pieces").height >= Theme.cardHeader + data.pieces)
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

    function test_theSliderViewHasItsSortByItsSliderAndOnlyItsHeight() {
        // Slider view: Sort by sits with the slider; the selection area is as
        // tall as it needs, and the piece display takes the rest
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
        verify(item("solver.pieces").height > Theme.cardHeader + Theme.pieceDisplay)
        // in the List view the list keeps ten rows' height, the pieces the rest
        App.solver.view = "list"
        waitForRendering(win.contentItem)
        verify(!sort.visible)
        verify(item("solver.list").height <= 11 * Theme.solverListRow)
        verify(item("solver.pieces").height > Theme.cardHeader + Theme.pieceDisplay)
    }

    function test_theExplorerIsNotInThisVersion() {
        // Movements is off, with no drawer; Step works. Placements is gone
        // for good (product decision 2026-12-10)
        compare(findChild(win.contentItem, "solver.explorer.placements"), null)
        verify(!item("solver.explorer.movements").enabled)
        verify(item("solver.explorer.step").visible)
        compare(findChild(win.contentItem, "solver.drawer"), null)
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

        // the explorer's note, over the greyed-out button
        flick.contentY = flick.contentHeight - flick.height
        waitForRendering(win.contentItem)
        const movements = item("solver.explorer.movements")
        mouseMove(movements, movements.width / 2, movements.height / 2)
        compare(tipOpens("solver.explorer.tip").text,
                "Browsing the movements comes in a later version.")

        // the list's keys: below the list, not over its sort headers
        const list = item("solver.list")
        mouseMove(list, list.width / 2, 10)
        const keys = tipOpens("solver.list.keysTip")
        verify(keys.background.mapToItem(list, 0, 0).y >= list.height, "below the list")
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

    function test_thePieceDisplayStaysWholeInASmallWindow() {
        // akoehn on #216: at 960 x 640 the list pushed the piece buttons out
        // of the card. The list gives way first, down to three rows
        win.width = 960
        win.height = 640
        waitForRendering(win.contentItem)
        const card = item("solver.right")
        const pieces = item("solver.pieces")
        const cardBottom = card.mapToItem(null, 0, card.height).y
        const piecesBottom = pieces.mapToItem(null, 0, pieces.height).y
        verify(piecesBottom <= cardBottom + 1, "the piece display ends at " + piecesBottom + ", the card at " + cardBottom)
        verify(pieces.height >= Theme.cardHeader + Theme.pieceDisplay - 1, "the piece display whole: " + pieces.height)
        verify(item("solver.list").height >= 3 * Theme.solverListRow - 1, "three rows of the list at least")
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

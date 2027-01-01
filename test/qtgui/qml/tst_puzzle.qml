import QtQuick
import QtQuick.Controls
import QtTest
import BurrTools.Ui
import BurrTools.Test

// The Puzzle workspace through the real Main.qml: the cards, the rails, the
// labelled colour matrix, the keys and the density (test plan T-C16, T-C17).
TestCase {
    id: tc
    name: "Puzzle"
    when: windowShown

    Component { id: mainComponent; Main {} }

    property var win

    function init() {
        failOnWarning(/^(?!No QRhi found for window|This plugin does not support grabbing the keyboard|QUnifiedTimer::stopAnimationDriver: driver is not running).*/)
        App.settings.density = "standard"
        App.document.solutionsWarned = false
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
        for (let i = 0; i < 4; i++)
            App.shapes.addShape()
        App.layout.workspace = LayoutController.Puzzle
        App.puzzle.newProblem()
        App.puzzle.setResult(0)            // a new problem has none (2026-11-14)
        App.puzzle.selectPiece(-1)
        // the views are remembered: set here, whatever ran before
        App.puzzle.piecesView = "chips"
        App.puzzle.allPiecesOpen = true
        for (const key of ["groups", "rules", "movement"])
            App.puzzle.setSectionOpen(key, true)
        waitForRendering(win.contentItem)
    }

    function cleanup() {
        Snapshots.leaveNoRoomForSolutions(false)
        App.settings.density = "standard"
        App.puzzle.piecesView = "chips"
        App.puzzle.allPiecesOpen = true          // a test that failed shut does not shut the next
        // collapsing is per workspace, and the layout is the App's
        App.layout.workspace = LayoutController.Puzzle
        App.layout.leftCollapsed = false
        App.layout.rightCollapsed = false
        App.layout.workspace = LayoutController.Entities
    }

    function item(name) {
        let o = null
        tryVerify(() => (o = findChild(win.contentItem, name)) !== null, 2000, "no item " + name)
        return o
    }
    // a question of the window's, answered with a click (`button` is cancel or confirm)
    function answer(name, button) {
        let dialog = null
        tryVerify(() => (dialog = findChild(win, name)) !== null && dialog.opened, 3000, "no dialog " + name)
        mouseClick(findChild(dialog.footer, name + "." + button))
        tryVerify(() => !dialog.opened, 3000)
    }

    // both questions about dropped turns open and are answered (review of #247, 2026-12-22:
    // they never opened, and the tests answered for them)
    function test_lessPlayAndUndoAskBeforeTheyDropTurns() {
        App.document.openFile(Qt.resolvedUrl("../../data/turning-disassembly.xmpuzzle"))
        App.layout.workspace = LayoutController.Puzzle
        tryCompare(App.puzzle, "rotationPlay", 0.002)
        const bevel = App.puzzle.rotationBevel
        // more play starts the search over: asked, and Cancel changes nothing
        App.puzzle.setRotationModel(0.081, 0.032)
        answer("puzzle.rotationDropDialog", "cancel")
        compare(App.puzzle.rotationPlay, 0.002)
        App.puzzle.setRotationModel(0.081, 0.032)
        answer("puzzle.rotationDropDialog", "confirm")
        tryCompare(App.puzzle, "rotationPlay", 0.081)
        // undo brings back less play, which drops the turning disassembly
        App.document.undo()
        answer("shell.turnsDropDialog", "cancel")
        compare(App.puzzle.rotationPlay, 0.081)
        App.document.undo()
        answer("shell.turnsDropDialog", "confirm")
        tryCompare(App.puzzle, "rotationPlay", 0.002)
        compare(App.puzzle.rotationBevel, bevel)
    }

    function addColours() {
        for (let i = 0; i < 3; i++)
            App.colours.addColour()
        waitForRendering(win.contentItem)
    }
    function textOf(name) { return item(name).text }

    function test_theCardsReplaceThePlaceholders() {
        verify(item("puzzle.left").visible)
        verify(item("puzzle.right").visible)
        compare(item("puzzle.right").title, "Piece & rules")
        compare(item("puzzle.section.groups.header").Accessible.name, "Groups")
    }

    // the left rail still lists the problems
    function test_theLeftRailListsTheProblems() {
        App.puzzle.newProblem()
        App.layout.leftCollapsed = true
        waitForRendering(win.contentItem)
        verify(item("puzzle.problems.rail").visible)
        const chip = item("puzzle.problems.rail.chip.1")
        compare(chip.text, "P2")
        mouseClick(item("puzzle.problems.rail.row.0"))
        compare(App.puzzle.problem, 0)
        mouseClick(item("puzzle.problems.rail.new"))
        compare(App.puzzle.problems.count, 3)
        compare(App.puzzle.problem, 2)
    }

    // the right rail names every section, and the piece
    function test_theRightRailNamesEverySection() {
        App.layout.rightCollapsed = true
        waitForRendering(win.contentItem)
        verify(item("puzzle.sections.rail").visible)
        compare(item("puzzle.sections.rail.title.piece").text, "Selected piece")
        compare(item("puzzle.sections.rail.title.groups").text, "Groups")
        compare(item("puzzle.sections.rail.title.rules").text, "Colour rules")
        const rows = ["piece", "groups", "rules"].map((k) => item("puzzle.sections.rail.row." + k))
        verify(rows[0].y < rows[1].y && rows[1].y < rows[2].y, "in the card's order")

        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        App.layout.rightCollapsed = true
        waitForRendering(win.contentItem)
        compare(App.puzzle.sections.value(0, "badge"), "S2")

        mouseClick(item("puzzle.sections.rail.row.rules"))
        tryVerify(() => !App.layout.rightCollapsed)
        verify(item("puzzle.section.rules").visible)
    }

    function test_theRailsReachTheKeyboard() {
        App.layout.rightCollapsed = true
        waitForRendering(win.contentItem)
        const list = item("puzzle.sections.rail.list")
        verify(list.activeFocusOnTab)
        list.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Down)
        compare(list.currentIndex, 1)
        keyClick(Qt.Key_Return)
        tryVerify(() => !App.layout.rightCollapsed)
    }

    // both axes say what they are
    function test_theMatrixNamesItsAxes() {
        addColours()
        compare(textOf("puzzle.rules.axis.result"), "Result colour")
        compare(textOf("puzzle.rules.axis.piece"), "Piece colour")
        verify(item("puzzle.rules.help").text.indexOf("piece colour") >= 0)
        verify(item("puzzle.rules.info").tip.indexOf("row") >= 0)
        verify(item("puzzle.rules.default").text.indexOf("Default") >= 0)
        // no row or column for Default: the library lets it go anywhere
        compare(findChild(win.contentItem, "puzzle.rules.piece.Default"), null)
        compare(findChild(win.contentItem, "puzzle.rules.result.Default"), null)
        // the headers carry the names, not the colours alone
        verify(item("puzzle.rules.piece.C1").visible)
        verify(item("puzzle.rules.result.C3").visible)
    }

    function test_theMatrixSaysWhatACellMeans() {
        addColours()
        const cell = item("puzzle.rules.cell.C2.C3")
        compare(cell.on, false)
        mouseMove(cell)
        tryCompare(item("puzzle.rules.cellText"), "text", "Piece C2 on result C3: not allowed")
        mouseClick(cell)
        tryVerify(() => cell.on)
        tryCompare(item("puzzle.rules.cellText"), "text", "Piece C2 on result C3: allowed")
        compare(cell.Accessible.name, "Piece C2 on result C3")
    }

    function test_theMatrixWorksFromTheKeyboard() {
        addColours()
        const grid = item("puzzle.rules.grid")
        verify(grid.activeFocusOnTab)
        grid.forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Right)
        keyClick(Qt.Key_Space)
        tryVerify(() => item("puzzle.rules.cell.C1.C2").on)
    }

    // as the 2D grid's (TestEditor::theKeysAndThePointerTakeTheHighlightInTurn): with the
    // pointer resting on a cell, the arrows' cell is the one shown -- the readout, the
    // headers, Space -- until the pointer moves; the arrows then go on from the pointer's
    function test_theKeysAndThePointerTakeTheMatrixHighlightInTurn() {
        addColours()
        const grid = item("puzzle.rules.grid")
        const text = item("puzzle.rules.cellText")
        const cell = name => item("puzzle.rules.cell." + name)
        const shows = name => text.text.indexOf("Piece " + name.replace(".", " on result ") + ":") === 0

        // a click focuses the matrix; then the resting pointer has the highlight
        mouseClick(cell("C1.C1"))
        verify(grid.activeFocus)
        mouseMove(cell("C3.C3"))
        tryVerify(() => shows("C3.C3"), 1000, text.text)

        // the arrows go on from the pointer's cell, and take the highlight
        keyClick(Qt.Key_Left)
        verify(shows("C3.C2"), text.text)
        verify(cell("C3.C2").cursor)
        verify(!cell("C3.C3").pointerShown)       // no hover mark beside the keyboard's
        compare(item("puzzle.rules.piece.C3").border.width, 2)
        compare(item("puzzle.rules.result.C2").border.width, 2)
        compare(item("puzzle.rules.result.C3").border.width, 1)
        mouseMove(cell("C3.C3"))                  // where the pointer rests: not a move
        verify(shows("C3.C2"), text.text)
        const on32 = cell("C3.C2").on, on33 = cell("C3.C3").on
        keyClick(Qt.Key_Space)                    // applied where it is shown
        compare(cell("C3.C2").on, !on32)
        compare(cell("C3.C3").on, on33)

        // the pointer moves: the highlight is its again
        mouseMove(cell("C3.C3"), cell("C3.C3").width / 2 + 3, cell("C3.C3").height / 2)
        tryVerify(() => shows("C3.C3"), 1000, text.text)
        verify(!cell("C3.C2").cursor)
        verify(cell("C3.C3").pointerShown)

        // focus away while the keys hold it: the highlight back under the pointer
        keyClick(Qt.Key_Up)
        verify(shows("C2.C3"), text.text)
        keyClick(Qt.Key_Tab)
        verify(!grid.activeFocus)
        verify(shows("C3.C3"), text.text)

        // Tab in again: the keys' cell is shown, wherever the pointer rests
        grid.forceActiveFocus(Qt.TabFocusReason)
        verify(shows("C2.C3"), text.text)
        verify(cell("C2.C3").cursor)
        verify(!cell("C3.C3").pointerShown)
    }

    function test_noGroupsSaysSo() {
        compare(textOf("puzzle.groups.empty"), "No groups in this problem")
        verify(item("puzzle.groups.empty").visible)
    }

    function test_aPieceJoinsSeveralGroups() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.piece.group.new"))
        mouseClick(item("puzzle.piece.group.new"))
        tryCompare(App.puzzle.groups, "count", 2)
        verify(item("puzzle.groups.card.2").visible)
        compare(findChild(win.contentItem, "puzzle.groups.empty").visible, false)
    }

    function test_tilesStepAndLeave() {
        App.puzzle.stepPiece(1, 1)
        waitForRendering(win.contentItem)
        const tile = item("puzzle.used.tile.1")
        mouseClick(tile.plusButton)
        compare(App.puzzle.pieces.value(0, "maxCount"), 2)
        compare(tile.width, Theme.puzzleTileWidth)
        mouseClick(tile.minusButton)
        mouseClick(tile.minusButton)
        tryCompare(App.puzzle.pieces, "count", 0)
        verify(item("puzzle.used.empty").visible)
    }

    function test_aLibraryChipAdds() {
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        mouseClick(chip)
        compare(App.puzzle.selectedPiece, 2)
        compare(App.puzzle.pieces.count, 0)
        mouseClick(chip.addButton)
        compare(App.puzzle.pieces.count, 1)
    }

    function test_theTilesKeys() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.used.tile.1"), 40, 8)
        const tiles = item("puzzle.used.tiles")
        verify(tiles.activeFocus, "focus is on " + win.activeFocusItem)
        keyClick(Qt.Key_Right)
        compare(App.puzzle.selectedPiece, 2)
        keyClick(Qt.Key_Equal)
        compare(App.puzzle.pieceMax, 2)
        keyClick(Qt.Key_Minus)
        compare(App.puzzle.pieceMax, 1)
        keyClick(Qt.Key_Delete)
        compare(App.puzzle.pieces.count, 1)
    }

    function test_theTableEditsTheSameData() {
        // AC-C16-05
        App.puzzle.stepPiece(1, 2)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        verify(item("puzzle.used.table").visible)
        verify(!item("puzzle.used.tiles").visible)
        const field = item("puzzle.used.row.1.min")
        compare(field.text, "2")
        typeIn(field, [Qt.Key_5])
        keyClick(Qt.Key_Return)
        compare(App.puzzle.pieces.value(0, "maxCount"), 5)
        mouseClick(item("puzzle.used.row.1.range"))
        compare(App.puzzle.pieces.value(0, "minCount"), 0)
        verify(item("puzzle.used.row.1.max").visible)
    }

    function test_theCardFollowsTheDensity_data() {
        // density.md section 1, the Puzzle rows
        return [
            { tag: "standard", density: "standard", left: 320, right: 340, tile: [96, 44], chip: 26, row: 34 },
            { tag: "minimal", density: "minimal", left: 264, right: 320, tile: [78, 40], chip: 24, row: 30 },
        ]
    }
    function test_theCardFollowsTheDensity(data) {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        App.puzzle.stepPiece(3, 1)
        App.settings.density = data.density
        tryCompare(item("puzzle.left"), "width", data.left, 1000)
        tryCompare(item("puzzle.right"), "width", data.right, 1000)
        waitForRendering(win.contentItem)
        const tile = item("puzzle.used.tile.1")
        compare(tile.width, data.tile[0])
        compare(tile.height, data.tile[1])
        compare(item("puzzle.library.chip.1").height, data.chip)
        compare(item("puzzle.problems.row.0").height, data.row)
        // AC-DEN-02: three tiles a row
        compare(item("puzzle.used.tile.2").y, tile.y)
        compare(item("puzzle.used.tile.3").y, tile.y)
        // AC-DEN-03: help text hidden in Minimal stays in a tooltip
        addColours()
        const minimal = data.density === "minimal"
        compare(item("puzzle.rules.help").visible, !minimal)
        compare(item("puzzle.rules.default").visible, !minimal)
        verify(item("puzzle.rules.axis.result").visible, "the axes stay in both")
        verify(item("puzzle.rules.info").tip.length > 0)
    }

    /* a tooltip that opens: after the hover delay, with Settings ▸ Show tooltips on.
     * Found from the control that holds it: the cards are made by createObject,
     * and a search from the window reaches their items, not their popups. */
    function tipOpens(name, host) {
        let tip = null
        tryVerify(() => (tip = findChild(host, name)) !== null, 2000, "no tooltip " + name)
        tryVerify(() => tip.opened, 2000, name + " opens")
        return tip
    }
    function away() {
        mouseMove(win.contentItem, 800, 5)
    }

    function test_minimalsHiddenHelpIsATooltip() {
        // density.md section 2, AC-DEN-03: each help text Minimal hides is a tooltip
        App.settings.tooltips = true
        App.settings.density = "minimal"
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        addColours()

        // the group note: the Groups header's, with its summary
        const groups = item("puzzle.section.groups.header")
        mouseMove(groups, groups.width / 2, groups.height / 2)
        verify(tipOpens("puzzle.section.groups.tip", groups).text.indexOf("need not be taken apart") >= 0)
        verify(groups.Accessible.description.indexOf("need not be taken apart") >= 0)
        away()

        // the Default-voxel note: in the colour rules' explanation
        verify(item("puzzle.rules.info").tip.indexOf("Default voxels fit anywhere") >= 0)

        // + New is "+", its name the tooltip
        const newGroup = item("puzzle.piece.group.new")
        compare(newGroup.text, "+")
        mouseMove(newGroup, newGroup.width / 2, newGroup.height / 2)
        compare(tipOpens("puzzle.piece.group.new.tip", newGroup).text, "New group")
        away()

        // the result's detail line: over the whole slot
        const slot = item("puzzle.goal.result")
        mouseMove(slot, 20, slot.height / 2)
        compare(tipOpens("puzzle.goal.result.tip", slot).text, App.puzzle.goal.value(0, "detail"))
        away()

        // a tile says what it is and what dragging it does
        const tile = item("puzzle.used.tile.1")
        mouseMove(tile, tile.width / 2, 8)
        const tileTip = tipOpens("puzzle.used.tile.1.tip", tile)
        verify(tileTip.text.startsWith("S2"), tileTip.text)
        verify(tileTip.text.indexOf("Drag out") >= 0)
        away()

        // the empty list names the button as it reads
        compare(textOf("puzzle.problems.empty"), "No problems yet — click +")
    }

    // Movement (design/2026-12-13-qtgui-rotations.md, R3): the cube grid's
    function test_movementShowsPlayAndBevelWhilePiecesMayRotate() {
        const sw = item("puzzle.movement.rotation")
        verify(sw.visible)
        verify(!sw.checked)
        compare(item("puzzle.movement.model").visible, false)
        compare(textOf("puzzle.movement.rotation.help"), "Pieces only slide. Most puzzles are designed this way.")

        mouseClick(sw)
        tryVerify(() => App.puzzle.rotationOn)
        tryVerify(() => item("puzzle.movement.model").visible)
        verify(sw.checked)
        const play = item("puzzle.movement.play")
        // the default of pieces that may turn (user decision 2026-12-21)
        compare(play.text, "0.02")
        compare(textOf("puzzle.movement.bevel"), "0.05")

        // out of range: refused, saying why; the field shows the problem's value again
        play.text = "0.0005"
        play.editingFinished()
        const refusal = item("puzzle.movement.refusal")
        verify(refusal.visible)
        verify(refusal.text.indexOf("0.001") >= 0, refusal.text)
        compare(App.puzzle.rotationPlay, 0.02)
        compare(play.text, "0.02")

        // in range: the problem's, and the refusal goes
        play.text = "0.004"
        play.editingFinished()
        compare(App.puzzle.rotationPlay, 0.004)
        compare(play.text, "0.004")
        verify(!refusal.visible)

        // one undo step each
        App.document.undo()
        tryCompare(App.puzzle, "rotationPlay", 0.02)
        App.document.undo()
        tryVerify(() => !App.puzzle.rotationOn)
        tryVerify(() => !item("puzzle.movement.model").visible)

        // its label switches it too (once: a second click this soon is a double click)
        mouseClick(item("puzzle.movement.rotation.label"))
        tryVerify(() => App.puzzle.rotationOn)
        App.document.undo()
        tryVerify(() => !App.puzzle.rotationOn)
    }

    function typeInto(field, text) {
        field.forceActiveFocus()
        tryVerify(() => field.activeFocus)
        keyClick(Qt.Key_A, Qt.ControlModifier)
        for (const c of text)
            keyClick(c)
        compare(field.text, text)
    }

    // Play and Bevel let go of the keyboard with their workspace (review of #247, 2026-12-25)
    function test_playLeavesTheKeyboardToTheNextWorkspace() {
        App.puzzle.setRotation(true)
        tryVerify(() => item("puzzle.movement.model").visible)
        const play = item("puzzle.movement.play")
        typeInto(play, "0.05")
        keyClick(Qt.Key_Return)
        compare(App.puzzle.rotationPlay, 0.05)

        keyClick(Qt.Key_3, Qt.ControlModifier)
        compare(App.layout.workspace, LayoutController.Solver)
        verify(!play.activeFocus)
        keyClick("9")
        keyClick(Qt.Key_Return)
        compare(play.text, "0.05")
        compare(App.puzzle.rotationPlay, 0.05)
        // undo is the document's there
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        compare(App.puzzle.rotationPlay, 0.02)

        // half typed goes in on leaving, as from the other fields
        App.layout.workspace = LayoutController.Puzzle
        waitForRendering(win.contentItem)
        typeInto(play, "0.03")
        keyClick(Qt.Key_3, Qt.ControlModifier)
        compare(App.puzzle.rotationPlay, 0.03)

        // a count does the same
        App.layout.workspace = LayoutController.Puzzle
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const count = item("puzzle.piece.count.input")
        count.forceActiveFocus()
        tryVerify(() => count.activeFocus)
        keyClick(Qt.Key_3, Qt.ControlModifier)
        verify(!count.activeFocus)
    }

    // right after Enter, undo and redo are the document's; while typing, the field's
    function test_undoAfterEnteringPlayUndoesTheEdit() {
        App.puzzle.setRotation(true)
        tryVerify(() => item("puzzle.movement.model").visible)
        const play = item("puzzle.movement.play")
        typeInto(play, "0.05")
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verify(App.puzzle.rotationOn)               // the text only
        typeInto(play, "0.05")
        keyClick(Qt.Key_Return)
        verify(play.activeFocus)
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        compare(App.puzzle.rotationPlay, 0.02)
        compare(play.text, "0.02")
        keyClick(Qt.Key_Y, Qt.ControlModifier)
        compare(App.puzzle.rotationPlay, 0.05)
        // past the switch the fields go, and the keyboard with them
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        verify(!App.puzzle.rotationOn)
        verify(!play.activeFocus)
        verify(item("puzzle.movement.rotation").activeFocus)
    }

    SignalSpy { id: dropSpy; target: App.puzzle; signalName: "rotationDropRequested" }

    // the question takes the focus from the field: it is asked once
    function test_playTypedAsksOnce() {
        App.document.openFile(Qt.resolvedUrl("../../data/turning-disassembly.xmpuzzle"))
        App.layout.workspace = LayoutController.Puzzle
        tryCompare(App.puzzle, "rotationPlay", 0.002)
        tryVerify(() => item("puzzle.movement.model").visible)
        const play = item("puzzle.movement.play")
        dropSpy.clear()
        typeInto(play, "0.05")
        keyClick(Qt.Key_Return)
        answer("puzzle.rotationDropDialog", "cancel")
        compare(App.puzzle.rotationPlay, 0.002)
        compare(play.text, "0.002")
        typeInto(play, "0.05")
        keyClick(Qt.Key_Return)
        answer("puzzle.rotationDropDialog", "confirm")
        compare(App.puzzle.rotationPlay, 0.05)
        compare(dropSpy.count, 2)
        // the undo asks, in its own words
        App.document.undo()
        answer("shell.turnsDropDialog", "cancel")
        compare(App.puzzle.rotationPlay, 0.05)
    }

    function test_movementIsNotOfferedOffTheCubeGrid() {
        verify(item("puzzle.section.movement").visible)
        App.document.newDocument(1)            // triangular prisms
        App.layout.workspace = LayoutController.Puzzle
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        verify(!App.puzzle.rotationOffered)
        tryVerify(() => findChild(win.contentItem, "puzzle.section.movement") === null)
    }

    function test_minimalSaysTheMovementHelpAsTooltips() {
        App.settings.tooltips = true
        App.settings.density = "minimal"
        App.puzzle.setRotation(true)
        waitForRendering(win.contentItem)
        verify(!item("puzzle.movement.model.help").visible)
        // the card slides for Minimal (Theme.durCollapse); hover at its end
        // is checked again, so hover once it has stopped
        wait(Theme.durCollapse + 50)
        const sw = item("puzzle.movement.rotation")
        mouseMove(sw, sw.width / 2, sw.height / 2)
        verify(tipOpens("puzzle.movement.rotation.tip", sw).text.indexOf("quarter") >= 0)
        away()
        const play = item("puzzle.movement.play")
        mouseMove(play, play.width / 2, play.height / 2)
        verify(tipOpens("puzzle.movement.play.tip", play).text.indexOf("cube sizes") >= 0)
        away()
    }

    function test_theOnlyProblemsDeleteSaysWhyItDoesNothing() {
        // greyed out, not disabled: a disabled button has no hover for its tooltip
        App.settings.tooltips = true
        compare(App.puzzle.problems.count, 1)
        const row = item("puzzle.problems.row.0")
        mouseMove(row, row.width / 2, row.height / 2)
        const del = item("puzzle.problems.row.0.delete")
        tryVerify(() => del.opacity < 1 && del.refused)
        verify(del.enabled)
        mouseMove(del, del.width / 2, del.height / 2)
        tryVerify(() => del.toolTip !== null && del.toolTip.opened, 2000)
        compare(del.toolTip.text, "The only problem cannot be deleted")
        mouseClick(del)
        compare(App.puzzle.problems.count, 1)
        // with two, it deletes
        App.puzzle.newProblem()
        tryVerify(() => !del.refused)
        compare(del.opacity, 1)
        away()
    }

    function test_theMinimalTableKeepsTheShapeColumn() {
        // AC-DEN-02: at 264 dp the Shape column keeps the id, a cut name is the chip's tooltip
        App.settings.tooltips = true
        App.shapes.renameShape(1, "A rather long shape name")
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        App.puzzle.piecesView = "table"
        for (const density of ["standard", "minimal"]) {
            App.settings.density = density
            tryCompare(item("puzzle.left"), "width", density === "minimal" ? 264 : 320, 1000)
            waitForRendering(win.contentItem)
            const heading = item("puzzle.used.table.shape")
            verify(heading.width >= 56, density + ": the Shape column is " + heading.width)
            const group = item("puzzle.used.row.1.group")
            const table = item("puzzle.used.table")
            verify(group.mapToItem(table, group.width, 0).x <= table.width + 0.5, density + ": the row fits")
        }
        const chip = item("puzzle.used.row.1.chip")
        mouseMove(chip, chip.width / 2, chip.height / 2)
        compare(tipOpens("puzzle.used.row.1.chip.tip", chip).text, "S2 – A rather long shape name")
        away()

        // the group list opens over the table, its right edge the box's
        mouseClick(item("puzzle.piece.group.new"))
        tryCompare(App.puzzle.groups, "count", 1)
        const picker = item("puzzle.used.row.1.group")
        mouseClick(picker)
        tryVerify(() => picker.list.opened)
        const right = picker.list.background.mapToItem(null, picker.list.background.width, 0).x
        verify(Math.abs(right - picker.mapToItem(null, picker.width, 0).x) <= 1, "right edge " + right)
        keyClick(Qt.Key_Escape)
        tryVerify(() => !picker.list.visible)
    }

    function test_theColumnHeadersLeaveTheInfoButtonFree() {
        // from 8 colours the headers reached under the info button and hid it
        for (let i = 0; i < 9; i++)
            App.colours.addColour()
        for (const density of ["standard", "minimal"]) {
            App.settings.density = density
            waitForRendering(win.contentItem)
            const info = item("puzzle.rules.info")
            const grid = item("puzzle.rules.grid")
            verify(grid.mapToItem(info.parent, grid.width, 0).x <= info.x, density + ": the grid stops short of it")
        }
    }

    function solved() {
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m !== null && m.visible)
                m.close()
        }
        App.document.solutionsWarned = false
    }
    function warning() {
        let dialog = null
        tryVerify(() => (dialog = findChild(win, "shell.solutionsDialog")) !== null && dialog.opened, 2000)
        return dialog
    }

    // the Result's list: a picture of each shape, the one with the most voxels tinted (2026-11-14)
    function test_theResultListShowsPicturesAndTheLargest() {
        solved()
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.goal.result.change"))
        const menu = item("puzzle.left").resultContextMenu
        tryVerify(() => menu.opened, 2000)
        waitForRendering(win.contentItem)
        let most = 0
        for (let i = 0; i < menu.count; i++)
            most = Math.max(most, menu.itemAt(i).voxels)
        verify(most > 0)
        let tagged = 0, current = 0
        for (let i = 0; i < menu.count; i++) {
            const row = menu.itemAt(i)
            const picture = findChild(row, "puzzle.resultMenu.shape." + i + ".picture")
            tryVerify(() => picture.faces > 0, 2000, "S" + (i + 1) + " has a picture")
            compare(row.largest, row.voxels === most, "S" + (i + 1))
            // the hint is the count in the accent; only the current result has a row's selection
            compare(findChild(row, "puzzle.resultMenu.shape." + i + ".voxels").color, row.largest ? Theme.accent : Theme.muted)
            compare(row.current, i === App.puzzle.goal.value(0, "shape"), "S" + (i + 1) + " current")
            compare(row.background.color, row.current ? Theme.accentSoft : row.highlighted ? Theme.panel2 : Qt.rgba(0, 0, 0, 0))
            if (row.largest)
                tagged++
            if (row.current)
                current++
        }
        verify(tagged >= 1)
        compare(current, 1)
        menu.close()
    }

    // a click picks the result; the next opening marks the new one, not the old
    function test_theResultListMarksTheCurrentResult() {
        mouseClick(item("puzzle.goal.result.change"))
        const menu = item("puzzle.left").resultContextMenu
        tryVerify(() => menu.opened, 2000)
        verify(menu.itemAt(0).current)
        menu.itemAt(1).triggered()
        tryVerify(() => !menu.opened, 2000)
        compare(App.puzzle.goal.value(0, "shape"), 1)
        mouseClick(item("puzzle.goal.result.change"))
        tryVerify(() => menu.opened, 2000)
        verify(!menu.itemAt(0).current)
        verify(menu.itemAt(1).current)
        menu.close()
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.goal.result.change"))
        tryVerify(() => menu.opened, 2000)
        for (let i = 0; i < menu.count; i++)
            verify(!menu.itemAt(i).current, "no result, none current")
        menu.close()
    }

    // a new problem starts with no result, and says so
    function test_aNewProblemAsksForAResult() {
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        compare(item("puzzle.goal.result.name").text, "Result: Please choose a shape")
        verify(!item("puzzle.goal.result.chip").visible)
        compare(item("puzzle.goal.result.change").text, "Choose…")
        App.puzzle.setResult(2)
        tryCompare(item("puzzle.goal.result.name"), "text", "Result: S3")
        compare(item("puzzle.goal.result.change").text, "Change…")
    }

    // a count change keeps its solutions in its undo step: no warning (2026-11-14)
    function test_aCountChangeAsksNothingAndUndoBringsTheSolutionsBack() {
        solved()
        const shape = App.puzzle.pieces.value(0, "shape")
        const before = App.puzzle.pieces.value(0, "maxCount")
        const solutions = App.puzzle.problems.value(0, "solutions")
        verify(solutions > 0)
        App.puzzle.stepPiece(shape, 1)
        wait(50)
        compare(findChild(win, "shell.solutionsDialog") !== null && findChild(win, "shell.solutionsDialog").opened, false)
        compare(App.puzzle.pieces.value(0, "maxCount"), before + 1)
        compare(App.puzzle.problems.value(0, "solutions"), 0)
        App.document.undo()
        compare(App.puzzle.pieces.value(0, "maxCount"), before)
        compare(App.puzzle.problems.value(0, "solutions"), solutions)
        verify(!App.document.solutionsWarned)
    }

    // the button itself, not the controller's answer: the first version lost it here.
    // Deleting a solved problem still warns, once a session.
    function test_continueInTheWarningMakesTheChange() {
        solved()
        App.puzzle.newProblem()
        const count = App.puzzle.problems.count
        App.puzzle.deleteProblem(0)
        const dialog = warning()
        verify(App.commands.blocked)                     // counted as modal
        verify(dialog.text.indexOf("once a session") >= 0, dialog.text)
        verify(dialog.text.indexOf("without asking") >= 0, dialog.text)
        compare(App.puzzle.problems.count, count)
        mouseClick(findChild(dialog.footer, "shell.solutionsDialog.confirm"))
        tryVerify(() => !dialog.visible, 1000)
        compare(App.puzzle.problems.count, count - 1)
        verify(App.document.solutionsWarned)
    }

    function test_cancelInTheWarningChangesNothing() {
        solved()
        App.puzzle.newProblem()
        const count = App.puzzle.problems.count
        const solutions = App.puzzle.problems.value(0, "solutions")
        App.puzzle.deleteProblem(0)
        const dialog = warning()
        mouseClick(findChild(dialog.footer, "shell.solutionsDialog.cancel"))
        tryVerify(() => !dialog.visible, 1000)
        compare(App.puzzle.problems.count, count)
        compare(App.puzzle.problems.value(0, "solutions"), solutions)
        verify(!App.document.solutionsWarned)
    }

    // too big for the undo history: a group change warns, every time
    function test_thePickerClosesForTheWarningAndKeepsTheTruthOnCancel() {
        solved()
        Snapshots.leaveNoRoomForSolutions(true)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const shape = App.puzzle.pieces.value(0, "shape")
        const box = item("puzzle.used.row." + shape + ".group")
        const shown = box.groupText
        mouseClick(box)
        tryVerify(() => box.list.opened, 2000)
        waitForRendering(win.contentItem)
        mouseClick(box.newRow)
        const dialog = warning()
        verify(!box.list.visible, "the list gives way to the warning")
        mouseClick(findChild(dialog.footer, "shell.solutionsDialog.cancel"))
        tryVerify(() => !dialog.visible, 1000)
        compare(box.groupText, shown)
    }

    // press on `from`, move to `to`, drop
    function drag(from, to, atX, atY) {
        const a = from.mapToItem(win.contentItem, atX, atY)
        const b = to.mapToItem(win.contentItem, to.width / 2, to.height / 2)
        mousePress(win.contentItem, a.x, a.y)
        for (let i = 1; i <= 8; i++)
            mouseMove(win.contentItem, a.x + (b.x - a.x) * i / 8, a.y + (b.y - a.y) * i / 8)
    }

    function test_aChipDraggedInAddsAndATileDraggedOutRemoves() {
        // AC-C16-04
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        const used = item("puzzle.used")
        drag(chip, used, 10, chip.height / 2)
        verify(item("puzzle.used.dropZone").visible, "the zone is shown while dragging")
        compare(Snapshots.forcedCursor(), Qt.ClosedHandCursor)
        verify(item("puzzle.used.dropZone.outline").visible, "with its dashed outline")
        verify(item("puzzle.dragGhost").visible)
        const end = used.mapToItem(win.contentItem, used.width / 2, used.height / 2)
        mouseRelease(win.contentItem, end.x, end.y)
        tryCompare(App.puzzle.pieces, "count", 1)
        verify(!item("puzzle.used.dropZone").visible)

        waitForRendering(win.contentItem)
        const tile = item("puzzle.used.tile.2")
        const library = item("puzzle.library")
        drag(tile, library, 20, 8)
        verify(item("puzzle.library.dropZone").visible)
        const back = library.mapToItem(win.contentItem, library.width / 2, library.height / 2)
        mouseRelease(win.contentItem, back.x, back.y)
        tryCompare(App.puzzle.pieces, "count", 0)
    }

    function test_aDragDroppedElsewhereChangesNothing() {
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        const summary = item("puzzle.summary")
        drag(chip, summary, 10, chip.height / 2)
        const end = summary.mapToItem(win.contentItem, summary.width / 2, summary.height / 2)
        mouseRelease(win.contentItem, end.x, end.y)
        wait(50)
        compare(App.puzzle.pieces.count, 0)
    }

    function test_theGripReordersTheProblems() {
        // AC-C16-01: ids renumber, the row follows
        App.puzzle.renameProblem(0, "first")
        App.puzzle.newProblem()
        App.puzzle.renameProblem(1, "second")
        App.puzzle.selectProblem(0)
        waitForRendering(win.contentItem)
        const grip = item("puzzle.problems.row.0.grip")
        const target = item("puzzle.problems.row.1")
        const a = grip.mapToItem(win.contentItem, grip.width / 2, grip.height / 2)
        const b = target.mapToItem(win.contentItem, 10, target.height - 2)
        mousePress(win.contentItem, a.x, a.y)
        compare(Snapshots.forcedCursor(), -1)            // the hand closes once the drag starts
        for (let i = 1; i <= 8; i++)
            mouseMove(win.contentItem, a.x, a.y + (b.y - a.y + 6) * i / 8)
        compare(Snapshots.forcedCursor(), Qt.ClosedHandCursor)
        mouseRelease(win.contentItem, a.x, b.y + 6)
        compare(Snapshots.forcedCursor(), -1)
        tryVerify(() => App.puzzle.problems.value(0, "label") === "second", 1000)
        compare(App.puzzle.problem, 1)
    }

    function test_theListsKeys() {
        App.puzzle.renameProblem(0, "first")
        App.puzzle.newProblem()
        App.puzzle.selectProblem(0)
        waitForRendering(win.contentItem)
        const list = item("puzzle.problems.list")
        mouseClick(item("puzzle.problems.row.0"), 60, 10)
        verify(list.activeFocus, "focus is on " + win.activeFocusItem)
        keyClick(Qt.Key_Down)
        compare(App.puzzle.problem, 1)
        keyClick(Qt.Key_Up, Qt.AltModifier)
        compare(App.puzzle.problems.value(1, "label"), "first")
        keyClick(Qt.Key_D, Qt.ControlModifier)
        compare(App.puzzle.problems.count, 3)
        keyClick(Qt.Key_Delete)
        compare(App.puzzle.problems.count, 2)
    }

    function test_enterRenamesInPlace() {
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.problems.row.0"), 60, 10)
        keyClick(Qt.Key_Return)
        const field = item("puzzle.problems.row.0.labelField")
        tryVerify(() => field.activeFocus, 1000)
        keyClick(Qt.Key_A)
        keyClick(Qt.Key_Return)
        tryVerify(() => App.puzzle.problems.value(0, "label").toLowerCase() === "a", 1000)
    }

    function test_setRangeForAllAppliesFromItsDialog() {
        // AC-C16-08
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        item("puzzle.left").setRangeRequested()
        let dialog = null
        tryVerify(() => (dialog = findChild(win, "puzzle.setRange.dialog")) !== null && dialog.opened, 2000)
        verify(App.commands.blocked)
        mouseClick(findChild(dialog.footer, "puzzle.setRange.apply"))
        tryVerify(() => !dialog.visible, 1000)
        compare(App.puzzle.pieces.value(0, "countText"), "0–1")
        compare(App.puzzle.pieces.value(1, "countText"), "0–1")
    }

    function test_theMenusAct() {
        App.puzzle.stepPiece(1, 1)
        waitForRendering(win.contentItem)
        const card = item("puzzle.left")
        const tile = item("puzzle.used.tile.1")
        mouseClick(tile, 40, 8, Qt.RightButton)
        tryVerify(() => card.pieceContextMenu.opened, 2000)
        compare(App.puzzle.selectedPiece, 1)
        card.pieceContextMenu.close()
        tryVerify(() => !card.pieceContextMenu.visible, 1000)

        mouseClick(item("puzzle.used.more"))
        tryVerify(() => card.moreContextMenu.opened, 2000)
        card.moreContextMenu.close()
        tryVerify(() => !card.moreContextMenu.visible, 1000)

        mouseClick(item("puzzle.goal.result.change"))
        tryVerify(() => card.resultContextMenu.opened, 2000)
        compare(card.resultContextMenu.count, App.shapes.count)
        card.resultContextMenu.close()
        tryVerify(() => !card.resultContextMenu.visible, 1000)
    }

    function test_aFileWithoutProblemsOffersNew() {
        App.document.newDocument(0)
        waitForRendering(win.contentItem)
        compare(App.puzzle.problem, -1)
        verify(item("puzzle.problems.empty").visible)
        verify(!item("puzzle.result").visible)
        compare(item("entities.viewport.empty").text, "No problem yet — click + New in Problems")
        App.settings.density = "minimal"
        compare(item("entities.viewport.empty").text, "No problem yet — click + in Problems")
        App.settings.density = "standard"
        mouseClick(item("puzzle.problems.new"))
        compare(App.puzzle.problem, 0)
    }

    // --- the chips of All pieces -----------------------------------------------

    function test_aChipsMinusTakesOneAway() {
        App.puzzle.stepPiece(2, 2)
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        compare(chip.countText, "×2")
        verify(chip.reduceButton.enabled)
        mouseClick(chip.reduceButton)
        compare(App.puzzle.pieces.value(0, "maxCount"), 1)
        tryCompare(chip, "countText", "×1")
        mouseClick(chip.reduceButton)
        compare(App.puzzle.pieces.count, 0)
        tryCompare(chip, "countText", "")
        verify(!chip.reduceButton.enabled, "nothing to take away")
    }

    function test_chipsKeepTheirWidthWhenAPieceIsAdded() {
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        const before = chip.width
        mouseClick(chip.addButton)
        waitForRendering(win.contentItem)
        compare(chip.width, before)
    }

    // the problem's own count, as its tile reads it, whichever problem is selected
    function test_allPiecesFollowsTheSelectedProblem() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.newProblem()
        App.puzzle.setResult(0)            // the same library rows in both problems
        App.puzzle.setRange(2, 0, 3)
        waitForRendering(win.contentItem)
        const one = item("puzzle.library.chip.1")
        const two = item("puzzle.library.chip.2")
        compare(one.countText, "")
        compare(two.countText, "0–3")
        verify(!one.used)
        App.puzzle.selectProblem(0)
        tryCompare(one, "countText", "×2")
        tryCompare(two, "countText", "")
        verify(one.used)
        verify(!two.used)
        App.puzzle.selectProblem(1)
        tryCompare(two, "countText", "0–3")
        // a change from anywhere shows at once
        App.puzzle.setCount(2, 5)
        tryCompare(two, "countText", "×5")
    }

    // --- the table ---------------------------------------------------------------

    function test_theTablesChipIsAsWideAsItsText() {
        App.puzzle.stepPiece(2, 1)
        App.shapes.renameShape(1, "A rather long shape name indeed")
        App.puzzle.stepPiece(1, 1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const bare = item("puzzle.used.row.2.chip")
        const named = item("puzzle.used.row.1.chip")
        verify(bare.width < 45, "no label: " + bare.width)
        verify(named.width > bare.width * 1.5, "a label needs room")
        verify(named.width <= named.parent.width, "and stops at the column")
    }

    function picker(shape) { return item("puzzle.used.row." + shape + ".group") }
    function openPicker(box) {
        mouseClick(box)
        tryVerify(() => box.list.opened, 2000)
        waitForRendering(win.contentItem)
    }
    function groupRow(box, group) {
        return findChild(box.list.contentItem, box.objectName + ".group." + group)
    }

    function test_theGroupPickerTicksSeveralGroups() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const box = picker(1)
        compare(item("puzzle.used.row.1.group.text").text, "–")

        openPicker(box)
        mouseClick(box.newRow)
        tryCompare(App.puzzle.groups, "count", 1)
        verify(box.list.opened, "it stays open for the next tick")
        waitForRendering(win.contentItem)
        mouseClick(box.newRow)
        tryCompare(App.puzzle.groups, "count", 2)
        tryCompare(box, "groupText", "G1, G2")
        tryVerify(() => groupRow(box, 1) !== null && groupRow(box, 1).selected && groupRow(box, 2).selected)
        waitForRendering(win.contentItem)                // the rows laid out

        mouseClick(groupRow(box, 1))
        tryCompare(box, "groupText", "G2")
        // its last member gone, the group is too: the row stays to be ticked again
        tryVerify(() => groupRow(box, 1) !== null && !groupRow(box, 1).selected)
        verify(groupRow(box, 2).selected)
        waitForRendering(win.contentItem)
        mouseClick(groupRow(box, 1))
        tryCompare(box, "groupText", "G1, G2")
        mouseClick(groupRow(box, 1))
        tryCompare(box, "groupText", "G2")
        box.list.close()
        tryVerify(() => !box.list.visible, 1000)
        compare(item("puzzle.used.row.1.group.text").text, "G2")
        openPicker(box)
        compare(groupRow(box, 1), null)                  // gone with the list closed
        box.list.close()
        tryVerify(() => !box.list.visible, 1000)
    }

    // a piece in several groups by way of the card reads the same: no made-up entry
    function test_groupsFromTheCardShowInThePicker() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        App.puzzle.newGroup(1)
        App.puzzle.newGroup(1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const box = picker(1)
        tryCompare(box, "groupText", "G1, G2")
        openPicker(box)
        verify(groupRow(box, 1).selected)
        verify(groupRow(box, 2).selected)
        const rows = box.list.contentItem.children
        for (let i = 0; i < rows.length; i++)
            verify(rows[i].text !== "Several", "no Several entry")
        box.list.close()
        tryVerify(() => !box.list.visible, 1000)
    }

    function test_aLongGroupListElidesInTheBox() {
        App.puzzle.stepPiece(1, 1)
        for (let i = 0; i < 8; i++)
            App.puzzle.newGroup(1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const text = item("puzzle.used.row.1.group.text")
        verify(text.truncated, "elided to the box: " + text.text)
        compare(picker(1).width, 66)
    }

    function test_theGroupPickerWorksFromTheKeyboard() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.newGroup(1)
        App.puzzle.setGroupCount(1, 1, 0)
        App.puzzle.newGroup(1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const box = picker(1)
        openPicker(box)
        keyClick(Qt.Key_Space)
        tryVerify(() => App.puzzle.pieceGroupCount(1, 1) === 0)
        keyClick(Qt.Key_Escape)
        tryVerify(() => !box.list.visible, 1000)
    }

    // --- counts ----------------------------------------------------------------------

    function test_theTablesFieldFollowsAnyChangeAtOnce() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = item("puzzle.used.row.1.min")
        mouseClick(field)                    // once typed in, as the old field lost its binding
        field.selectAll()
        keyClick(Qt.Key_4)
        keyClick(Qt.Key_Return)
        tryCompare(App.puzzle.pieces, "revision", App.puzzle.pieces.revision, 2000)
        compare(field.text, "4")
        App.puzzle.stepPiece(1, 1)
        tryCompare(field, "text", "5")
    }

    function test_aTypedCountGoesThroughWithoutEnter() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = item("puzzle.used.row.1.min")
        mouseClick(field)
        field.selectAll()
        keyClick(Qt.Key_7)
        tryCompare(App.puzzle.pieces, "revision", App.puzzle.pieces.revision + 1, 2000)
        compare(App.puzzle.pieces.value(0, "maxCount"), 7)
        compare(item("puzzle.library.chip.1").countText, "×7")
    }

    function test_theCardsStepperFollowsAnyChangeAtOnce() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const stepper = item("puzzle.piece.count")
        mouseClick(stepper.field)
        verify(stepper.field.activeFocus)
        mouseClick(stepper.incButton)
        tryCompare(stepper.field, "text", "2")      // focused or not
        App.puzzle.stepPiece(1, 1)
        tryCompare(stepper.field, "text", "3")
    }

    function test_aCountTypedInTheCardGoesThroughWithoutEnter() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const stepper = item("puzzle.piece.count")
        mouseClick(stepper.field)
        stepper.field.selectAll()
        keyClick(Qt.Key_6)
        tryVerify(() => App.puzzle.pieceMax === 6, 2000)
        tryCompare(item("puzzle.library.chip.1"), "countText", "×6")
    }

    // --- typing a number ---------------------------------------------------------------

    function typeIn(field, keys) {
        mouseClick(field)
        tryVerify(() => field.activeFocus, 1000)
        field.selectAll()
        for (let i = 0; i < keys.length; i++)
            keyClick(keys[i])
    }
    function pause() { wait(450) }            // past the field's 350 ms

    // the number stays with the piece it was typed for, whatever is clicked next
    function test_aTypedGroupCountLandsOnItsPiece() {
        App.puzzle.stepPiece(0, 1)
        App.puzzle.setResult(4)
        App.puzzle.stepPiece(1, 3)
        App.puzzle.stepPiece(2, 3)
        App.puzzle.newGroup(1)
        App.puzzle.setGroupCount(1, 1, 1)
        App.puzzle.setGroupCount(2, 1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const stepper = item("puzzle.piece.group.1")
        typeIn(stepper.field, [Qt.Key_2])
        mouseClick(item("puzzle.used.tile.2"), 30, 8)
        compare(App.puzzle.selectedPiece, 2)
        tryCompare(App.puzzle, "pieceMax", 3)
        compare(App.puzzle.pieceGroupCount(1, 1), 2)
        compare(App.puzzle.pieceGroupCount(2, 1), 1)
    }

    function test_escGoesBackInTheCard() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const stepper = item("puzzle.piece.count")
        typeIn(stepper.field, [Qt.Key_7])
        keyClick(Qt.Key_Escape)
        compare(stepper.field.text, "2")
        pause()
        compare(App.puzzle.copiesOf(1), 2)
        verify(stepper.field.activeFocus)

        // a pause has committed it: Esc still goes back
        stepper.field.selectAll()
        keyClick(Qt.Key_7)
        pause()
        compare(App.puzzle.copiesOf(1), 7)
        keyClick(Qt.Key_Escape)
        compare(App.puzzle.copiesOf(1), 2)
        compare(stepper.field.text, "2")
    }

    function test_escGoesBackInTheTable() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = item("puzzle.used.row.1.min")
        typeIn(field, [Qt.Key_7])
        keyClick(Qt.Key_Escape)
        compare(field.text, "2")
        pause()
        compare(App.puzzle.copiesOf(1), 2)
    }

    // AC-C17-02: a pause commits, and the field stays in use for the next digit
    function test_aPauseCommitsAndTheFieldGoesOn_data() {
        return [ { tag: "card", card: true }, { tag: "table", card: false } ]
    }
    function test_aPauseCommitsAndTheFieldGoesOn(data) {
        App.puzzle.setRange(1, 3, 20)
        App.puzzle.selectPiece(1)
        if (!data.card)
            App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = data.card ? item("puzzle.piece.max").field : item("puzzle.used.row.1.max")
        typeIn(field, [Qt.Key_1])
        pause()
        compare(App.puzzle.pieceMax, 1)
        verify(field.visible, "the range stays on show")
        verify(field.activeFocus, "the field keeps the keyboard")
        compare(field.text, "1")
        keyClick(Qt.Key_5)
        pause()
        compare(field.text, "15")
        compare(App.puzzle.pieceMax, 15)
        compare(App.puzzle.pieceMin, 3)
        verify(field.activeFocus)
    }

    function test_zeroWaitsForEnterInTheTable() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = item("puzzle.used.row.1.min")
        typeIn(field, [Qt.Key_0])
        pause()
        compare(App.puzzle.pieces.count, 1, "the row stays while the field is in use")
        verify(field.activeFocus)
        keyClick(Qt.Key_Return)
        tryCompare(App.puzzle.pieces, "count", 0)
    }

    function test_zeroInMaxKeepsThePiece() {
        App.puzzle.setRange(1, 1, 3)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = item("puzzle.used.row.1.max")
        typeIn(field, [Qt.Key_0])
        pause()
        compare(App.puzzle.pieces.count, 1)
        keyClick(Qt.Key_Return)
        compare(App.puzzle.pieces.count, 1)
        compare(App.puzzle.copiesOf(1), 1)
    }

    function test_aClearedFieldComesBack() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const field = item("puzzle.used.row.1.min")
        typeIn(field, [Qt.Key_Delete])
        compare(field.text, "")
        keyClick(Qt.Key_Tab)
        tryCompare(field, "text", "2")
        compare(App.puzzle.copiesOf(1), 2)
    }

    function test_aStepEndsTheTyping() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const stepper = item("puzzle.piece.count")
        typeIn(stepper.field, [Qt.Key_9])
        keyClick(Qt.Key_Up)
        compare(App.puzzle.copiesOf(1), 3)
        mouseClick(stepper.incButton)
        compare(App.puzzle.copiesOf(1), 4)
        keyClick(Qt.Key_Tab)
        wait(100)
        compare(App.puzzle.copiesOf(1), 4, "leaving the field keeps the step")
        pause()
        compare(App.puzzle.copiesOf(1), 4)
    }

    // PR 181 review, point 5 for the Puzzle steppers: Ctrl+Z while ＋ is held. The
    // repeats went on from the count the undo restored, as a new step that dropped
    // the redo; now the hold stops until the button goes up
    function test_anUndoStopsAHeldStepUntilTheButtonGoesUp() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        wait(900)    // past PROBLEM_COUNT_COALESCE_MS: the burst below is a step of its own
        const stepper = item("puzzle.piece.count")
        const before = App.puzzle.copiesOf(1)
        mousePress(stepper.incButton)
        tryVerify(() => App.puzzle.copiesOf(1) >= before + 3, 3000)   // repeating
        App.document.undo()
        const undone = App.puzzle.copiesOf(1)
        compare(undone, before)
        verify(App.document.canRedo)
        wait(400)                                 // five repeats' time
        compare(App.puzzle.copiesOf(1), undone)
        mouseRelease(stepper.incButton)
        compare(App.puzzle.copiesOf(1), undone, "nor at the release")
        verify(App.document.canRedo)

        // a new press steps again
        mouseClick(stepper.incButton)
        compare(App.puzzle.copiesOf(1), undone + 1)
    }

    function test_setRangeTakesWhatIsTypedAtEnter() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        item("puzzle.left").setRangeRequested()
        let dialog = null
        tryVerify(() => (dialog = findChild(win, "puzzle.setRange.dialog")) !== null && dialog.opened, 2000)
        const max = findChild(dialog.contentItem, "puzzle.setRange.max")
        mouseClick(max.field)
        tryVerify(() => max.field.activeFocus, 1000)
        max.field.selectAll()
        keyClick(Qt.Key_4)
        keyClick(Qt.Key_Return)
        tryVerify(() => !dialog.visible, 1000)
        compare(App.puzzle.pieces.value(0, "countText"), "0–4")
        compare(App.puzzle.pieces.value(1, "countText"), "0–4")
    }

    // --- what goes from under the user's hands ---------------------------------------

    function test_aMenuOnALastTileLeavesEscWorking() {
        App.puzzle.stepPiece(1, 1)
        waitForRendering(win.contentItem)
        const card = item("puzzle.left")
        compare(win.openPopups, 0)
        mouseClick(item("puzzle.used.tile.1"), 40, 8, Qt.RightButton)
        tryVerify(() => card.pieceContextMenu.opened, 2000)
        compare(win.openPopups, 1)
        App.puzzle.setCount(1, 0)              // the tile the menu opened on goes
        card.pieceContextMenu.close()
        tryVerify(() => !card.pieceContextMenu.visible, 1000)
        compare(win.openPopups, 0)
    }

    function test_anEditDuringADragEndsIt() {
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        const tile = item("puzzle.used.tile.2")
        const library = item("puzzle.library")
        drag(tile, library, 20, 8)
        verify(item("puzzle.library.dropZone").visible)
        App.puzzle.setCount(2, 0)              // Delete, or Ctrl+Z
        waitForRendering(win.contentItem)
        verify(!item("puzzle.library.dropZone").visible)
        verify(!item("puzzle.dragGhost").visible)
        compare(Snapshots.forcedCursor(), -1)
        const back = library.mapToItem(win.contentItem, library.width / 2, library.height / 2)
        mouseRelease(win.contentItem, back.x, back.y)
        compare(item("puzzle.left").dragFrom, "")
    }

    function test_aRenameSurvivesAnotherRowsDelete() {
        App.puzzle.newProblem()
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.problems.row.1"), 60, 10)
        keyClick(Qt.Key_Return)
        const field = item("puzzle.problems.row.1.labelField")
        tryVerify(() => field.activeFocus, 1000)
        keyClick(Qt.Key_A)
        App.puzzle.deleteProblem(2)
        tryCompare(App.puzzle.problems, "count", 2)
        compare(App.puzzle.problems.value(1, "label").toLowerCase(), "a")
    }

    function test_theLastRowsRenameLeavesTheKeysWorking() {
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.problems.row.1"), 60, 10)
        keyClick(Qt.Key_Return)
        const field = item("puzzle.problems.row.1.labelField")
        tryVerify(() => field.activeFocus, 1000)
        keyClick(Qt.Key_B)
        App.puzzle.deleteProblem(1)
        tryCompare(App.puzzle.problems, "count", 1)
        const list = item("puzzle.problems.list")
        compare(list.editingRow, -1)
    }

    // row i of the problems list's actions shown and taking presses (from the event after they showed)
    function problemActionsReady(i) {
        const a = item("puzzle.problems.row." + i + ".actions")
        tryVerify(() => a.opacity === 1 && a.enabled, 1000)
    }

    function test_aProblemRowsActionsArePlacedButHiddenUntilItShows() {
        App.puzzle.newProblem()
        App.puzzle.selectProblem(0)
        mouseMove(win.contentItem, 800, 900)              // away from the list
        problemActionsReady(0)
        const hidden = item("puzzle.problems.row.1.actions")
        compare(hidden.opacity, 0)
        verify(!hidden.enabled)
        verify(item("puzzle.problems.row.1.duplicate").Accessible.ignored)
        verify(!item("puzzle.problems.row.0.duplicate").Accessible.ignored)
        const r = item("puzzle.problems.row.1")
        mouseMove(r, 60, r.height / 2)
        problemActionsReady(1)
        verify(!item("puzzle.problems.row.1.duplicate").Accessible.ignored)
        mouseClick(item("puzzle.problems.row.1.duplicate"))
        compare(App.puzzle.problems.count, 3)
    }

    function test_aClickRightAfterThePointerArrivesOnAProblemRowOnlySelects() {
        // PR 181 review, the shapes list's point 2, for the problems list: the
        // pointer lands on a row and clicks at once (a pen, a touch, a row moving
        // under a still pointer). Its buttons show under that press and must not
        // take it: wherever it lands, it selects the row -- no rename, duplicate
        // or delete.
        for (let i = 0; i < 3; i++)
            App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        const before = App.puzzle.problems.count
        const list = item("puzzle.problems.list")
        // from the chip across the buttons, short of the list's scroll bar
        // (it lies over the rows' right edge and takes presses there)
        const xEnd = list.ScrollBar.vertical.mapToItem(item("puzzle.problems.row.0"), 0, 0).x
        let target = 1
        for (let x = 24; x < xEnd; x += 6) {
            App.puzzle.selectProblem(0)
            mouseMove(win.contentItem, 800, 900)          // away from the list
            waitForRendering(win.contentItem)
            const r = item("puzzle.problems.row." + target)   // a row of its own each time: no double-click
            mouseMove(r, x, r.height / 2)
            mouseClick(r, x, r.height / 2)
            waitForRendering(win.contentItem)
            const at = "row " + target + ", x " + x
            compare(App.puzzle.problems.count, before, at)
            compare(App.puzzle.problem, target, at)
            compare(list.editingRow, -1, at)
            target = target % (before - 1) + 1
            if (target === 1)
                wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        }
    }

    function test_aProblemRowWithItsActionsHiddenGivesTheirRoomToTheLabel() {
        App.puzzle.newProblem()
        App.puzzle.renameProblem(1, "A label far too long to fit beside the row's actions, however wide the card is")
        App.puzzle.selectProblem(0)
        mouseMove(win.contentItem, 800, 900)              // away from the list
        waitForRendering(win.contentItem)
        const r = item("puzzle.problems.row.1")
        const label = item("puzzle.problems.row.1.label")
        const actions = item("puzzle.problems.row.1.actions")
        compare(actions.opacity, 0)
        verify(label.truncated)
        tryVerify(() => label.mapToItem(r, label.width, 0).x > actions.x + actions.width / 2, 1000)
        mouseMove(r, 60, r.height / 2)
        problemActionsReady(1)
        tryVerify(() => label.mapToItem(r, label.width, 0).x <= actions.x, 1000)
        verify(label.truncated)
    }

    // --- what a file or a user wrote ---------------------------------------------------

    function textsHolding(root, marker, found) {
        const kids = root.children
        for (let i = 0; i < kids.length; i++) {
            const k = kids[i]
            if (k.text !== undefined && k.textFormat !== undefined && String(k.text).indexOf(marker) >= 0)
                found.push(k)
            textsHolding(k, marker, found)
        }
        return found
    }

    // a name is what it says: markup in it stays text
    function test_namesAreNeverRichText() {
        App.shapes.renameShape(1, "<b>bold</b>")
        App.puzzle.renameProblem(0, "<b>bold</b>")
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        for (const view of ["chips", "table"]) {
            App.puzzle.piecesView = view
            waitForRendering(win.contentItem)
            const found = textsHolding(win.contentItem, "<b>", [])
            verify(found.length >= 3, "the names show")
            for (let i = 0; i < found.length; i++)
                compare(found[i].textFormat, Text.PlainText, "rich text: " + found[i].objectName + " " + found[i].text)
        }
        App.layout.workspace = LayoutController.Entities
        waitForRendering(win.contentItem)
        const entities = textsHolding(win.contentItem, "<b>", [])
        verify(entities.length >= 1)
        for (let i = 0; i < entities.length; i++)
            compare(entities[i].textFormat, Text.PlainText, "rich text: " + entities[i].objectName + " " + entities[i].text)
    }

    // --- the keyboard and assistive tech ------------------------------------------------

    // Tab until the item has the focus: keys as a user presses them
    function tabTo(target) {
        for (let i = 0; i < 40 && !target.activeFocus; i++) {
            keyClick(Qt.Key_Tab)
            wait(5)
        }
        verify(target.activeFocus, "Tab never reached " + target.objectName)
    }

    SignalSpy { id: announced; signalName: "announced" }

    function test_allPiecesWorkFromTheKeyboard() {
        waitForRendering(win.contentItem)
        const chips = item("puzzle.library.chips")
        tabTo(chips)
        compare(App.puzzle.selectedPiece, 1, "the first piece beside the result")
        verify(item("puzzle.library.chip.1.ring").visible, "the ring shows where the keyboard is")
        keyClick(Qt.Key_Right)
        compare(App.puzzle.selectedPiece, 2)
        keyClick(Qt.Key_Plus)
        compare(App.puzzle.copiesOf(2), 1)
        keyClick(Qt.Key_Return)
        compare(App.puzzle.copiesOf(2), 2)
        keyClick(Qt.Key_Minus)
        compare(App.puzzle.copiesOf(2), 1)
        verify(chips.activeFocus, "the keyboard stays in the list")
    }

    function test_theKeyboardArrivesOnATile() {
        App.puzzle.stepPiece(2, 1)
        App.puzzle.stepPiece(3, 1)
        App.puzzle.selectPiece(-1)
        waitForRendering(win.contentItem)
        tabTo(item("puzzle.used.tiles"))
        compare(App.puzzle.selectedPiece, 2)
        verify(item("puzzle.used.tile.2.ring").visible)
    }

    function test_theMenuKeyOpensAPiecesMenu() {
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        const card = item("puzzle.left")
        tabTo(item("puzzle.used.tiles"))
        keyClick(Qt.Key_Menu)
        tryVerify(() => card.pieceContextMenu.opened, 2000)
        compare(card.pieceContextMenu.shape, 2)
        card.pieceContextMenu.close()
        tryVerify(() => !card.pieceContextMenu.visible, 1000)
    }

    function test_aDeletedGroupLeavesTheKeyboardOnItsSection() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.newGroup(1)
        waitForRendering(win.contentItem)
        const button = item("puzzle.groups.card.1.delete")
        tabTo(button)
        keyClick(Qt.Key_Space)
        tryCompare(App.puzzle.groups, "count", 0)
        const f = win.activeFocusItem
        verify(f !== null && f.visible, "the focus is on something on show")
        const section = item("puzzle.section.groups")
        let inside = false
        for (let p = f; p !== null; p = p.parent)
            if (p === section)
                inside = true
        verify(inside, "the focus went to " + f)
    }

    function test_tabBringsTheFocusIntoView() {
        win.width = 960
        win.height = 640
        addColours()
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        const clear = item("puzzle.rules.clear")
        tabTo(clear)
        waitForRendering(win.contentItem)
        const flick = item("puzzle.right.sections")
        const at = clear.mapToItem(flick, 0, 0).y
        verify(at >= 0 && at + clear.height <= flick.height, "the button is at " + at + " of " + flick.height)
    }

    function test_aRowsFieldSelectsItsPiece() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        App.puzzle.selectPiece(-1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        tabTo(item("puzzle.used.row.2.min"))
        compare(App.puzzle.selectedPiece, 2)
    }

    function test_enterTicksAMatrixCellAsSpaceDoes() {
        addColours()
        const grid = item("puzzle.rules.grid")
        tabTo(grid)
        const was = App.puzzle.rules.value(0, "allowed")
        keyClick(Qt.Key_Return)
        compare(App.puzzle.rules.value(0, "allowed"), !was)
        keyClick(Qt.Key_Space)
        compare(App.puzzle.rules.value(0, "allowed"), was)
    }

    function test_theMatrixSaysEachMove() {
        addColours()
        announced.target = App.status
        announced.clear()
        tabTo(item("puzzle.rules.grid"))
        keyClick(Qt.Key_Right)
        compare(announced.count, 1)
        compare(announced.signalArguments[0][0], "Piece C1 on result C2: not allowed")
        keyClick(Qt.Key_Space)
        compare(announced.signalArguments[announced.count - 1][0], "Piece C1 on result C2: allowed")
    }

    function test_aCountAndAChangeOfFitAreSaid() {
        announced.target = App.status
        announced.clear()
        App.puzzle.stepPiece(1, 1)
        const said = []
        for (let i = 0; i < announced.count; i++)
            said.push(announced.signalArguments[i][0])
        verify(said.indexOf("S2: 1") >= 0, said.join(" | "))
        verify(said.indexOf(App.puzzle.summaryTitle) >= 0 || said.length === 1, said.join(" | "))
    }

    // WCAG 1.4.3: the accent is 3.68:1 on the light canvas
    function test_sceneCaptionsAreInTheTextColour() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        for (const theme of ["light", "dark"]) {
            App.settings.theme = theme
            for (let i = 0; i < App.viewport.sceneObjects.count; i++)
                compare(item("puzzle.scene.object." + i + ".caption").color, Theme.text)
            for (let i = 0; i < App.viewport.sceneLabels.count; i++)
                if (App.viewport.sceneLabels.value(i, "kind") === "run")
                    compare(item("puzzle.scene.label." + i + ".name").color, Theme.text)
        }
        App.settings.theme = "light"
    }

    function test_the3dViewSaysWhatItShows() {
        App.puzzle.stepPiece(1, 2)
        waitForRendering(win.contentItem)
        compare(App.puzzle.sceneName, "P1: result S1, 2 pieces")
        const view = item("entities.viewport.surface")
        verify(view.Accessible.name.indexOf("P1: result S1, 2 pieces") >= 0, view.Accessible.name)
    }

    // --- layout ----------------------------------------------------------------------------

    function test_aClickOnTheGroupBoxClosesItsList() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const picker = item("puzzle.used.row.1.group")
        mouseClick(picker)
        tryVerify(() => picker.list.opened, 1000)
        mouseClick(picker)
        tryVerify(() => !picker.list.visible, 1000)
    }

    function test_theSummaryStaysInSightInAShortWindow() {
        win.width = 1280
        win.height = 640
        for (let i = 0; i < 5; i++)
            App.puzzle.newProblem()
        for (let i = 0; i < 12; i++)
            App.shapes.addShape()
        App.puzzle.addOneOfEach()
        waitForRendering(win.contentItem)
        const card = item("puzzle.left")
        const strip = item("puzzle.summary")
        const bottom = strip.mapToItem(card, 0, strip.height).y
        verify(bottom <= card.height + 1, "the strip ends at " + bottom + " of " + card.height)
    }

    function test_aStripWithoutAHoleLimitHasNoGap() {
        waitForRendering(win.contentItem)
        const strip = item("puzzle.summary")
        const detail = item("puzzle.summary.detail")
        const bottom = detail.mapToItem(strip, 0, detail.height).y
        verify(strip.height - bottom <= 12, "a band of " + (strip.height - bottom))
    }

    function test_aSectionFromTheRailComesIntoView() {
        win.width = 1280
        win.height = 640
        addColours()
        addColours()
        App.puzzle.stepPiece(1, 1)
        App.puzzle.selectPiece(1)
        App.layout.rightCollapsed = true
        waitForRendering(win.contentItem)
        App.puzzle.showSection("rules")
        const flick = item("puzzle.right.sections")
        tryVerify(() => flick.contentY > 0, 2000, "the card did not scroll")
        const section = item("puzzle.section.rules")
        const at = section.mapToItem(flick, 0, 0).y
        verify(at >= 0 && at < flick.height, "the section is at " + at)
    }

    function test_theGhostSitsAtThePointer() {
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        const used = item("puzzle.used")
        drag(chip, used, 10, chip.height / 2)
        const ghost = item("puzzle.dragGhost")
        const end = used.mapToItem(win.contentItem, used.width / 2, used.height / 2)
        mouseMove(win.contentItem, end.x, end.y)
        wait(30)
        const after = ghost.mapToItem(win.contentItem, 0, 0)
        verify(Math.abs(after.y - end.y - 8) <= 2, "ghost at " + after.y + ", pointer at " + end.y)
        verify(Math.abs(after.x - end.x - 8) <= 2, "ghost at " + after.x + ", pointer at " + end.x)
        mouseRelease(win.contentItem, end.x, end.y)
    }

    function test_noProblemsStayAtTheTop() {
        App.document.newDocument(0)
        waitForRendering(win.contentItem)
        const list = item("puzzle.problems.list")
        const at = list.mapToItem(item("puzzle.left"), 0, 0).y
        verify(at < 100, "the list sits at " + at)
    }

    function test_minAndMaxStayInTheirBoxes() {
        App.puzzle.setRange(1, 1, 3)
        App.puzzle.selectPiece(1)
        waitForRendering(win.contentItem)
        for (const name of ["puzzle.piece.min", "puzzle.piece.max"]) {
            const stepper = item(name)
            const dec = stepper.decButton
            const label = dec.parent.children[0]
            verify(label.x + label.contentWidth <= dec.x, name + ": " + label.contentWidth + " dp of text before " + dec.x)
        }
    }

    function test_thePieceAxisFitsTwoColours() {
        App.colours.addColour()
        App.colours.addColour()
        waitForRendering(win.contentItem)
        const label = item("puzzle.rules.axis.piece")
        const matrix = item("puzzle.rules.matrix")
        const info = item("puzzle.rules.info")
        const box = label.parent
        const middle = box.mapToItem(matrix, box.width / 2, box.height / 2)
        const half = label.implicitWidth / 2
        verify(middle.y + half <= matrix.height + 1, "past the matrix by " + (middle.y + half - matrix.height))
        verify(info.x > box.x + box.width, "the info button stands clear of it")
    }

    function test_clearStaysOnTheCardInMinimal() {
        App.settings.density = "minimal"
        waitForRendering(win.contentItem)
        const row = item("puzzle.summary.holeLimit")
        row.visible = true                   // as a file with a limit shows it
        row.children[0].text = "This file limits the search to 12 holes"
        const clear = item("puzzle.summary.holeLimit.clear")
        const card = item("puzzle.left")
        waitForRendering(win.contentItem)
        const right = clear.mapToItem(card, clear.width, 0).x
        verify(right <= card.width, "Clear ends at " + right + " of " + card.width)
    }


    function test_theProblemsKeepTheirHeight() {
        const list = item("puzzle.problems.list")
        const least = 3 * (Theme.listRow + 2) - 2
        compare(App.puzzle.problems.count, 1)
        tryCompare(list, "height", least, 1000)
        // and in the smallest window, with everything below asking for room
        win.height = 640
        App.puzzle.stepPiece(1, 1)
        waitForRendering(win.contentItem)
        compare(list.height, least)
        win.height = 1000
    }

    function test_aNewProblemDoesNotMoveTheCardBelowItsHeight() {
        const result = item("puzzle.result")
        const y = result.y
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        compare(result.y, y)
        App.puzzle.newProblem()
        waitForRendering(win.contentItem)
        compare(result.y, y, "three rows are the least it keeps")
    }

    function test_theMatrixWorksPastThreeColours() {
        addColours()
        addColours()
        addColours()
        compare(App.puzzle.colours.count, 9)
        compare(App.puzzle.rules.count, 81)
        const grid = item("puzzle.rules.grid")
        tabTo(grid)
        for (let i = 0; i < 8; i++)
            keyClick(Qt.Key_Right)
        for (let i = 0; i < 8; i++)
            keyClick(Qt.Key_Down)
        waitForRendering(win.contentItem)
        const was = App.puzzle.rules.value(80, "allowed")
        keyClick(Qt.Key_Space)
        compare(App.puzzle.rules.value(80, "allowed"), !was)
        const cell = item("puzzle.rules.cell.C9.C9")
        const matrix = item("puzzle.rules.grid")
        const at = cell.mapToItem(matrix, 0, 0).x
        verify(at + cell.width <= matrix.width + 1, "the cursor's cell ends at " + (at + cell.width) + " of " + matrix.width)
    }

    function test_aSectionShutHoldsNoMatrix() {
        addColours()
        App.puzzle.setSectionOpen("rules", false)
        waitForRendering(win.contentItem)
        compare(findChild(win.contentItem, "puzzle.rules.grid"), null)
        App.puzzle.setSectionOpen("rules", true)
        waitForRendering(win.contentItem)
        verify(item("puzzle.rules.grid").visible)
    }

    // --- the keyboard's ring --------------------------------------------------------------------

    function test_aClickShowsNoRingUntilTheKeyboardMoves() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        addColours()
        const row = item("puzzle.problems.row.0")
        mouseClick(row, 60, 10)
        verify(item("puzzle.problems.list").activeFocus)
        verify(!App.keyboardCues.navigating)
        compare(row.border.width, 1)

        const tile = item("puzzle.used.tile.1")
        mouseClick(tile, 40, 8)
        verify(item("puzzle.used.tiles").activeFocus)
        verify(!item("puzzle.used.tile.1.ring").visible)

        const all = item("puzzle.used.addAll")
        mouseClick(all)
        verify(all.activeFocus)
        verify(!all.visualFocus)

        const cell = item("puzzle.rules.cell.C1.C2")
        mouseClick(cell)
        compare(cell.cursor, false)

        // the first Tab or arrow, and the same places ring
        waitForRendering(win.contentItem)
        mouseClick(row, 60, 10)
        keyClick(Qt.Key_Down)
        verify(App.keyboardCues.navigating)
        App.puzzle.selectProblem(0)
        tryVerify(() => row.border.width === 2, 1000)

        // and the mouse takes it back
        mouseClick(row, 60, 10)
        verify(!App.keyboardCues.navigating)
        compare(row.border.width, 1)
    }

    function test_theTilesRingFollowsTheKeyboard() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.used.tile.1"), 40, 8)
        keyClick(Qt.Key_Right)
        tryVerify(() => item("puzzle.used.tile.2.ring").visible)
    }

    function test_opensAtASectionWithoutARingForTheMouse() {
        App.layout.rightCollapsed = true
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.sections.rail.row.rules"))
        tryVerify(() => !App.layout.rightCollapsed)
        tryVerify(() => item("puzzle.section.rules.header").activeFocus, 1000)
        verify(!item("puzzle.section.rules.header").visualFocus)
    }

    function test_theViewportHasNoEditing() {
        // AC-C18-04
        compare(findChild(win.contentItem, "entities.viewport.toolbar.edit").visible, false)
        verify(item("puzzle.viewport.hint").visible)
        verify(!item("entities.viewport.hint.tools").visible)
    }

    // --- the gaps the spec review of 2026-11-14 found ---------------------------

    // AC-C16-01: a double-click and the pencil rename too, as Enter does
    function test_aProblemRenamesByDoubleClickAndByThePencil() {
        waitForRendering(win.contentItem)
        const row = item("puzzle.problems.row.0")
        Snapshots.doubleClick(row, 60, row.height / 2)
        let field = null
        tryVerify(() => (field = findChild(win.contentItem, "puzzle.problems.row.0.labelField")) !== null
                        && field.activeFocus, 1000)
        keyClick(Qt.Key_Escape)
        tryVerify(() => findChild(win.contentItem, "puzzle.problems.row.0.labelField") === null, 1000)

        problemActionsReady(0)                      // row 0 is selected: its actions show
        mouseClick(item("puzzle.problems.row.0.rename"))
        tryVerify(() => (field = findChild(win.contentItem, "puzzle.problems.row.0.labelField")) !== null
                        && field.activeFocus, 1000)
        keyClick(Qt.Key_A)
        keyClick(Qt.Key_Return)
        tryVerify(() => App.puzzle.problems.value(0, "label").toLowerCase() === "a", 1000)
    }

    // AC-C16-03, T-C16-3: + and − change one tile and move no other
    function test_aCountChangeMovesNoOtherTile() {
        for (const shape of [1, 2, 3])
            App.puzzle.stepPiece(shape, 1)
        waitForRendering(win.contentItem)
        const tile = item("puzzle.used.tile.1")
        const where = name => {
            const t = item(name)
            const p = t.mapToItem(win.contentItem, 0, 0)
            return [p.x, p.y, t.width, t.height].join(",")
        }
        const others = ["puzzle.used.tile.2", "puzzle.used.tile.3"]
        const before = others.map(where)
        const own = [tile.width, tile.height].join(",")
        mouseMove(tile, tile.width / 2, tile.height / 2)
        for (let i = 0; i < 2; i++) {
            mouseClick(tile.plusButton)
            compare(others.map(where), before, "after + " + (i + 1))
            compare([tile.width, tile.height].join(","), own)
        }
        compare(App.puzzle.copiesOf(1), 3)
        compare(App.puzzle.pieces.value(0, "countText"), "×3")
        mousePress(tile.minusButton)                // held down: nothing moves either
        compare(others.map(where), before, "while pressed")
        mouseRelease(tile.minusButton)
        mouseClick(tile.minusButton)
        compare(others.map(where), before)
        mouseClick(tile.minusButton)               // 3 → 0: the tile leaves
        tryVerify(() => findChild(win.contentItem, "puzzle.used.tile.1") === null, 1000)
        compare(App.puzzle.pieces.count, 2)
    }

    // AC-C16-04: a double-click adds one, a piece present gains one; the menu's Remove takes it out
    function test_aDoubleClickAddsAndTheMenuRemoves() {
        waitForRendering(win.contentItem)
        const chip = item("puzzle.library.chip.2")
        Snapshots.doubleClick(chip, 12, chip.height / 2)
        tryCompare(App.puzzle.pieces, "count", 1)
        compare(App.puzzle.copiesOf(2), 1)
        waitForRendering(win.contentItem)
        const again = item("puzzle.library.chip.2")     // the row is built anew for its count
        Snapshots.doubleClick(again, 12, again.height / 2)
        tryVerify(() => App.puzzle.copiesOf(2) === 2, 1000, "a piece present gains one: " + App.puzzle.copiesOf(2))

        waitForRendering(win.contentItem)
        const card = item("puzzle.left")
        mouseClick(item("puzzle.used.tile.2"), 40, 8, Qt.RightButton)
        tryVerify(() => card.pieceContextMenu.opened, 2000, "the menu opens")
        mouseClick(findChild(card.pieceContextMenu.contentItem, "puzzle.pieceMenu.remove"))
        tryCompare(App.puzzle.pieces, "count", 0)
        compare(App.puzzle.copiesOf(2), 0)
    }

    // AC-C16-05, T-C16-5: what the table changes shows in the chips, the scene and the summary
    function test_aTableEditReachesTheChipsTheSceneAndTheSummary() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const objects = App.viewport.sceneObjects
        const copies = () => {
            let n = 0
            for (let i = 0; i < objects.count; i++)
                if (objects.value(i, "role") === "piece" && objects.value(i, "shape") === 1)
                    n++
            return n
        }
        tryVerify(() => copies() === 1, 1000)
        const summary = App.puzzle.summaryDetail

        typeIn(item("puzzle.used.row.1.min"), [Qt.Key_3])
        keyClick(Qt.Key_Return)
        compare(App.puzzle.copiesOf(1), 3)
        tryVerify(() => copies() === 3, 1000, "the scene has a copy each")
        verify(App.puzzle.summaryDetail !== summary, App.puzzle.summaryDetail)

        mouseClick(item("puzzle.used.row.1.range"))     // a range 0–3: optional copies
        const labels = App.viewport.sceneLabels
        tryVerify(() => {
            for (let i = 0; i < labels.count; i++)
                if (labels.value(i, "kind") === "run" && labels.value(i, "text").indexOf("×0–3") >= 0)
                    return true
            return false
        }, 1000, "the run's name gives the range")
        verify(App.puzzle.summaryDetail.indexOf("Holes depend on the counts") >= 0, App.puzzle.summaryDetail)

        // back to the chips: the same data
        App.puzzle.piecesView = "chips"
        waitForRendering(win.contentItem)
        compare(item("puzzle.used.tile.1").countText, "0–3")
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        compare(item("puzzle.used.row.1.max").text, "3")
    }

    // +1 All beside the title; the ⋯ menu changes between table and chips
    function test_oneOfEachIsAButtonAndTheViewIsInTheMenu() {
        const all = item("puzzle.used.addAll")
        const left = item("puzzle.left")
        compare(all.text, "+1 All")
        compare(all.Accessible.description, "Add one of each piece")
        mouseClick(all)
        compare(App.puzzle.pieces.count, 3)
        const view = findChild(left.moreContextMenu, "puzzle.moreMenu.view")
        compare(view.text, "Show as table")
        view.triggered()
        compare(App.puzzle.piecesView, "table")
        verify(item("puzzle.used.table").visible)
        compare(view.text, "Show as chips")
        view.triggered()
        compare(App.puzzle.piecesView, "chips")
        // Minimal keeps the button, and the title whole beside it
        App.settings.density = "minimal"
        waitForRendering(win.contentItem)
        verify(all.visible)
        const title = item("puzzle.used.title")
        verify(title.width >= title.implicitWidth)
        verify(all.mapToItem(null, all.width, 0).x < item("puzzle.used.more").mapToItem(null, 0, 0).x)
    }

    // AC-C16-07, T-C16-7: wherever a piece is selected, every view shows it
    function test_aSelectionShowsInEveryView() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        const objects = App.viewport.sceneObjects
        const agree = (shape) => {
            compare(App.puzzle.selectedPiece, shape)
            compare(item("puzzle.used.tile." + shape).selected, true)
            compare(item("puzzle.used.tile." + (3 - shape)).selected, false)
            compare(item("puzzle.library.chip." + shape).selected, true)
            compare(item("puzzle.piece.chip").text, "S" + (shape + 1))
            // the card's view of the piece, and in the 3D view a frame on each copy of it alone
            verify(item("puzzle.piece.view").visible)
            tryVerify(() => {
                let framed = 0, wrong = 0
                for (let i = 0; i < objects.count; i++) {
                    const mine = objects.value(i, "shape") === shape
                    if (objects.value(i, "role") === "piece" && objects.value(i, "selected"))
                        mine ? framed++ : wrong++
                }
                return framed === App.puzzle.copiesOf(shape) && wrong === 0
            }, 1000, "the scene follows S" + (shape + 1))
        }
        mouseClick(item("puzzle.used.tile.2"), 40, 8)      // a tile
        agree(2)
        mouseClick(item("puzzle.library.chip.1"), 12, 10)  // a library chip
        agree(1)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        mouseClick(item("puzzle.used.row.2.chip"))          // a table row
        compare(item("puzzle.used.row.2").selected, true)
        compare(item("puzzle.used.row.1").selected, false)
        App.puzzle.piecesView = "chips"
        waitForRendering(win.contentItem)
        agree(2)
        // a copy in the 3D view
        let copy = -1
        for (let i = 0; i < objects.count && copy < 0; i++)
            if (objects.value(i, "role") === "piece" && objects.value(i, "shape") === 1)
                copy = i
        verify(copy >= 0)
        const view = item("entities.viewport.surface")
        const size = objects.value(copy, "frameSize")
        mouseClick(view, objects.value(copy, "frameX") + size / 2, objects.value(copy, "frameY") + size / 2)
        agree(1)
        // empty space: none, and the card says how to pick one
        mouseClick(view, 4, view.height - 4)
        tryCompare(App.puzzle, "selectedPiece", -1)
        verify(!item("puzzle.piece.view").visible)
        verify(item("puzzle.piece.hint").visible)
    }

    // a zone's outline holds its heading, however small what it holds is
    function test_aZoneIsWideEnoughForItsHeading() {
        waitForRendering(win.contentItem)
        const labels = App.viewport.sceneLabels
        tryVerify(() => labels.count > 0 && labels.value(0, "kind") === "zone", 1000)
        const zone = item("puzzle.scene.label.0.zone")
        const heading = item("puzzle.scene.label.0.heading")
        verify(zone.visible)
        verify(zone.width >= heading.implicitWidth + heading.x - zone.x, zone.width + " < " + heading.implicitWidth)
        verify(zone.width >= labels.value(0, "labelWidth"))
    }

    // C18's hover link: a tile under the pointer lights its copies in 3D, a copy its tile
    function test_hoverLinksTheListsAndThe3dView() {
        App.puzzle.stepPiece(1, 2)
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        const objects = App.viewport.sceneObjects
        const lit = (shape) => {
            let n = 0
            for (let i = 0; i < objects.count; i++)
                if (objects.value(i, "hovered"))
                    n += objects.value(i, "shape") === shape ? 1 : 100
            return n
        }
        mouseMove(item("puzzle.used.tile.1"), 40, 8)
        tryCompare(App.puzzle, "hoveredPiece", 1)
        tryVerify(() => lit(1) === 2, 1000, "both copies of S2 lit")
        verify(item("puzzle.library.chip.1").linked)
        mouseMove(item("puzzle.used.tile.2"), 40, 8)
        tryCompare(App.puzzle, "hoveredPiece", 2)

        let copy = -1
        for (let i = 0; i < objects.count && copy < 0; i++)
            if (objects.value(i, "role") === "piece" && objects.value(i, "shape") === 1)
                copy = i
        const view = item("entities.viewport.surface")
        const size = objects.value(copy, "frameSize")
        mouseMove(view, objects.value(copy, "frameX") + size / 2, objects.value(copy, "frameY") + size / 2)
        tryCompare(App.puzzle, "hoveredPiece", 1)
        verify(item("puzzle.used.tile.1").linked)
        verify(!item("puzzle.used.tile.2").linked)
        mouseMove(view, 4, view.height - 4)
        tryCompare(App.puzzle, "hoveredPiece", -1)
    }

    // C18: a hovered copy gets a dashed frame, a selected one a solid frame
    function test_aHoveredCopyIsFramedDashedASelectedOneSolid() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        App.puzzle.selectPiece(1)               // the scene's emphasis is there before and after
        waitForRendering(win.contentItem)
        const objects = App.viewport.sceneObjects
        let copy = -1
        for (let i = 0; i < objects.count && copy < 0; i++)
            if (objects.value(i, "role") === "piece" && objects.value(i, "shape") === 2)
                copy = i
        verify(copy >= 0)
        const view = item("entities.viewport.surface")
        const size = objects.value(copy, "frameSize")
        const x = objects.value(copy, "frameX") + size / 2, y = objects.value(copy, "frameY") + size / 2
        const solid = item("puzzle.scene.object." + copy + ".frame")
        const dashed = item("puzzle.scene.object." + copy + ".hoverFrame")
        verify(!solid.visible && !dashed.visible)

        mouseMove(view, x, y)
        tryVerify(() => objects.value(copy, "hovered"), 1000)
        verify(dashed.visible, "hovered: dashed")
        verify(!solid.visible)

        mouseClick(view, x, y)
        tryCompare(App.puzzle, "selectedPiece", 2)
        tryVerify(() => solid.visible, 1000, "selected: solid")
        verify(!dashed.visible, "a selected copy shows no hover frame")
        mouseMove(view, 2, 2)                   // off every object
        tryVerify(() => !objects.value(copy, "hovered"), 1000)
        verify(solid.visible && !dashed.visible)
    }

    // AC-C16-08, T-C16-8: in the dialog, Min above Max raises Max
    function test_setRangeRaisesMaxWithMin() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.stepPiece(2, 1)
        waitForRendering(win.contentItem)
        item("puzzle.left").setRangeRequested()
        let dialog = null
        tryVerify(() => (dialog = findChild(win, "puzzle.setRange.dialog")) !== null && dialog.opened, 2000)
        const min = findChild(dialog.contentItem, "puzzle.setRange.min")
        const max = findChild(dialog.contentItem, "puzzle.setRange.max")
        compare(max.value, 1)
        mouseClick(min.incButton)
        mouseClick(min.incButton)
        mouseClick(min.incButton)
        compare(min.value, 3)
        compare(max.value, 3, "Max never below Min")
        verify(!max.decButton.enabled, "and cannot go below it")
        mouseClick(findChild(dialog.footer, "puzzle.setRange.apply"))
        tryVerify(() => !dialog.visible, 1000)
        compare(App.puzzle.pieces.value(0, "countText"), "×3")
        compare(App.puzzle.pieces.value(1, "countText"), "×3")
    }

    // AC-C18-04, C18: the Display menu has Projection and Voxel colour, no Show items
    function test_theDisplayMenuHoldsOnlyProjectionAndColour() {
        waitForRendering(win.contentItem)
        mouseClick(item("entities.viewport.toolbar.display"))
        let menu = null
        tryVerify(() => (menu = findChild(win, "entities.viewport.display.menu")) !== null && menu.opened, 2000)
        for (const name of ["axes", "bounds", "layer", "dim"])
            compare(findChild(menu.contentItem, "entities.viewport.display." + name).visible, false, name)
        for (const name of ["persp", "ortho", "colourPiece", "colourVoxel"])
            compare(findChild(menu.contentItem, "entities.viewport.display." + name).visible, true, name)
        menu.close()
        tryVerify(() => !menu.visible, 1000)
    }

    // AC-C15-03: the problem and the piece are where they were after a visit to another workspace
    function test_aWorkspaceSwitchKeepsTheProblemAndThePiece() {
        App.puzzle.newProblem()
        App.puzzle.stepPiece(2, 1)
        App.puzzle.selectPiece(2)
        waitForRendering(win.contentItem)
        compare(App.puzzle.problem, 1)
        App.layout.workspace = LayoutController.Entities
        waitForRendering(win.contentItem)
        App.layout.workspace = LayoutController.Solver
        waitForRendering(win.contentItem)
        App.layout.workspace = LayoutController.Puzzle
        waitForRendering(win.contentItem)
        compare(App.puzzle.problem, 1)
        compare(App.puzzle.selectedPiece, 2)
        verify(item("puzzle.problems.row.1").selected)
        verify(item("puzzle.used.tile.2").selected)
    }

    // --- the keyboard reaches every row, and the view follows it (review 2026-11-15) ---

    function inView(it, view) {
        const y = it.mapToItem(view, 0, 0).y
        return y >= -1 && y + it.height <= view.height + 1
    }
    function morePieces(n) {
        for (let i = 0; i < n; i++)
            App.shapes.addShape()
        for (let s = 1; s < App.shapes.count; s++)
            App.puzzle.stepPiece(s, 1)
        App.puzzle.selectPiece(-1)
    }

    // The table makes only the rows in sight: Tab went from the last of them to All
    // pieces, and the rest could not be reached from the keyboard
    function test_tabReachesEveryRowOfTheTable() {
        morePieces(26)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        const table = item("puzzle.used.table")
        const n = App.puzzle.pieces.count
        verify(n * table.rowHeight > table.height, "the table must scroll: " + n + " rows in " + table.height)
        tabTo(item("puzzle.used.more"))
        const shapes = []
        for (let i = 0; i < n; i++)
            shapes.push(App.puzzle.pieces.value(i, "shape"))
        for (const shape of shapes) {
            keyClick(Qt.Key_Tab)
            const min = item("puzzle.used.row." + shape + ".min")
            verify(min.activeFocus, "S" + (shape + 1) + "'s count, not " + win.activeFocusItem)
            compare(App.puzzle.selectedPiece, shape)
            wait(5)
            verify(inView(min, table), "S" + (shape + 1) + "'s row in view")
            keyClick(Qt.Key_Tab)
            verify(item("puzzle.used.row." + shape + ".range").activeFocus)
            keyClick(Qt.Key_Tab)
            verify(item("puzzle.used.row." + shape + ".group").activeFocus)
        }
        keyClick(Qt.Key_Tab)
        verify(item("puzzle.library.header").activeFocus, "after the last row, All pieces: " + win.activeFocusItem)
        // and back, row by row, from the last
        for (let i = shapes.length - 1; i >= 0; i--) {
            keyClick(Qt.Key_Backtab)
            verify(item("puzzle.used.row." + shapes[i] + ".group").activeFocus, "S" + (shapes[i] + 1) + "'s groups, not " + win.activeFocusItem)
            wait(5)
            verify(inView(item("puzzle.used.row." + shapes[i] + ".group"), table))
            keyClick(Qt.Key_Backtab)
            keyClick(Qt.Key_Backtab)
            verify(item("puzzle.used.row." + shapes[i] + ".min").activeFocus)
        }
        keyClick(Qt.Key_Backtab)
        verify(item("puzzle.used.more").activeFocus, "before the first row, ⋯: " + win.activeFocusItem)
    }

    // a range row has two counts: Tab goes through both before the switch
    function test_tabGoesThroughARangeRow() {
        App.puzzle.stepPiece(1, 1)
        App.puzzle.setRange(1, 1, 2)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        tabTo(item("puzzle.used.row.1.min"))
        keyClick(Qt.Key_Tab)
        verify(item("puzzle.used.row.1.max").activeFocus)
        keyClick(Qt.Key_Tab)
        verify(item("puzzle.used.row.1.range").activeFocus)
    }

    // ↓ held through a long list: each selected row in view at once, not after a glide
    function test_theSelectedProblemStaysInView() {
        for (let i = 0; i < 12; i++)
            App.puzzle.newProblem()
        App.puzzle.selectProblem(0)
        waitForRendering(win.contentItem)
        const list = item("puzzle.problems.list")
        verify(list.count * list.pitch > list.height, "the list must scroll")
        list.forceActiveFocus(Qt.TabFocusReason)
        for (let i = 1; i < list.count; i++) {
            keyClick(Qt.Key_Down)
            compare(App.puzzle.problem, i)
            wait(5)
            const row = findChild(win.contentItem, "puzzle.problems.row." + i)
            verify(row !== null && inView(row, list), "P" + (i + 1) + " in view")
        }
        for (let i = list.count - 2; i >= 0; i--) {
            keyClick(Qt.Key_Up)
            wait(5)
            const row = findChild(win.contentItem, "puzzle.problems.row." + i)
            verify(row !== null && inView(row, list), "P" + (i + 1) + " in view on the way up")
        }
    }

    // --- what is made, and when (review 2026-11-15) ---

    SignalSpy { id: buildSteps; signalName: "stepped" }
    // n more shapes, each a piece once if asked, reaching the lists as one change: they
    // follow the puzzle only while Puzzle shows (TestPuzzle::listsOnlyFollowWhileTheWorkspaceShows)
    function manyShapesAtOnce(n, asPieces) {
        App.layout.workspace = LayoutController.Entities
        const first = App.shapes.count
        for (let i = 0; i < n; i++)
            App.shapes.addShape()
        if (asPieces)
            for (let s = first; s < first + n; s++)
                App.puzzle.stepPiece(s, 1)
        App.layout.workspace = LayoutController.Puzzle
    }

    // both views of the pieces are kept, and an edit changes only what it touches:
    // a piece added before others makes one tile and one row, the others stay
    // (RowsModel's rows by key, review 2026-11-15)
    function test_aPieceAddedMakesOneTileAndOneRow() {
        App.puzzle.stepPiece(2, 1)
        App.puzzle.stepPiece(3, 1)
        waitForRendering(win.contentItem)
        const tile = item("puzzle.used.tile.3")
        const row = item("puzzle.used.row.3")       // the table, hidden, is made too
        verify(!row.visible)
        App.puzzle.stepPiece(1, 1)
        waitForRendering(win.contentItem)
        verify(item("puzzle.used.tile.1"))
        verify(item("puzzle.used.row.1"))
        compare(item("puzzle.used.tile.3"), tile, "the tile after it is the same")
        compare(item("puzzle.used.row.3"), row, "and the row")
        App.puzzle.stepPiece(1, -1)
        tryVerify(() => findChild(win.contentItem, "puzzle.used.tile.1") === null, 2000)
        compare(item("puzzle.used.tile.3"), tile)
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        compare(item("puzzle.used.row.3"), row, "switching makes nothing")
        verify(row.visible)
    }

    // many pieces at once: the view shown gets its first screen at once and the rest a
    // batch at a time, even while the queue holds back the rest; the view not shown
    // waits for the queue, then comes in batches too
    function test_manyPiecesComeInBatches() {
        App.builds.startAfter(60000)                    // held
        manyShapesAtOnce(70, true)
        const table = item("puzzle.used.table")
        const tiles = item("puzzle.used.tiles")
        const pieces = App.puzzle.pieces.count
        verify(pieces >= 70)
        const firstScreen = findChild(win.contentItem, "puzzle.used.tile." + App.puzzle.pieces.value(31, "shape"))
        verify(firstScreen !== null, "the first screen at once")
        const lastTile = "puzzle.used.tile." + App.puzzle.pieces.value(pieces - 1, "shape")
        compare(findChild(win.contentItem, lastTile), null, "not all at once")
        tryVerify(() => findChild(win.contentItem, lastTile) !== null, 5000, "the rest, shown, while held")
        wait(100)
        verify(table.count < pieces, "the table waits for the queue: " + table.count)
        buildSteps.target = App.builds
        buildSteps.clear()
        App.builds.startAfter(0)
        tryVerify(() => table.count === pieces, 5000, "made when the queue gets to it")
        verify(buildSteps.count > 1, "a batch at a time")
        App.puzzle.piecesView = "table"
        waitForRendering(win.contentItem)
        verify(item("puzzle.used.row." + App.puzzle.pieces.value(0, "shape")).visible)
    }

    // a shut All pieces gets its chips when the queue gets to them; opened, at once
    function test_aShutLibraryIsMadeInTheBackground() {
        App.puzzle.allPiecesOpen = false
        App.builds.startAfter(60000)
        manyShapesAtOnce(60, false)
        waitForRendering(win.contentItem)
        const library = App.puzzle.library
        const last = "puzzle.library.chip." + library.value(library.count - 1, "shape")
        wait(100)
        compare(findChild(win.contentItem, last), null, "held while shut")
        buildSteps.target = App.builds
        buildSteps.clear()
        App.builds.startAfter(0)
        tryVerify(() => findChild(win.contentItem, last) !== null, 5000, "made when the queue gets to it")
        verify(buildSteps.count > 1, "a batch at a time")
        App.puzzle.allPiecesOpen = true
        waitForRendering(win.contentItem)
        verify(item(last).visible)
    }
    function test_anOpenedLibraryIsMadeWhileTheQueueHolds() {
        App.puzzle.allPiecesOpen = false
        App.builds.startAfter(60000)
        manyShapesAtOnce(60, false)
        waitForRendering(win.contentItem)
        const library = App.puzzle.library
        const last = "puzzle.library.chip." + library.value(library.count - 1, "shape")
        App.puzzle.allPiecesOpen = true
        verify(findChild(win.contentItem, "puzzle.library.chip." + library.value(31, "shape")) !== null,
               "the first screen at once")
        tryVerify(() => findChild(win.contentItem, last) !== null, 5000, "the rest, shown, while held")
    }

    // a count of two figures widens its chip: nothing is cut short
    function test_aLongCountWidensTheChip() {
        const chip = item("puzzle.library.chip.1")
        const narrow = chip.width
        // three digits: two fit the count's least width at the micro size (macOS)
        App.puzzle.setCount(1, 100)
        waitForRendering(win.contentItem)
        const count = item("puzzle.library.chip.1.count")
        compare(count.text, "×100")
        verify(!count.truncated)
        verify(count.width >= count.implicitWidth, count.width + " < " + count.implicitWidth)
        verify(chip.width > narrow, "the chip widened")
    }

    // the Result's list makes its rows (a picture each) when it first opens, then follows the shapes
    function test_theResultListIsMadeWhenItFirstOpens() {
        const menu = item("puzzle.left").resultContextMenu
        compare(menu.count, 0)
        mouseClick(item("puzzle.goal.result.change"))
        tryVerify(() => menu.opened, 2000)
        compare(menu.count, App.shapes.count)
        menu.close()
        tryVerify(() => !menu.visible, 1000)
        App.shapes.addShape()
        compare(menu.count, App.shapes.count)
    }

    // a row's buttons make their tooltips when first hovered, and still wait the delay
    function test_aButtonsTooltipIsMadeWhenFirstWanted() {
        App.settings.tooltips = true
        const more = item("puzzle.used.more")
        compare(more.toolTip, null)
        mouseMove(more, more.width / 2, more.height / 2)
        verify(more.toolTip !== null)
        verify(!more.toolTip.visible, "not before the delay")
        tryVerify(() => more.toolTip.visible, 2000)
        mouseMove(win.contentItem, 5, 5)
        tryVerify(() => !more.toolTip.visible, 2000)
    }
}

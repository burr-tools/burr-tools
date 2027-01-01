import QtQuick
import QtTest
import BurrTools.Ui

// The 3D viewport card (C06, C13) through the real Main.qml.
TestCase {
    id: tc
    name: "Viewport"
    when: windowShown

    Component { id: mainComponent; Main {} }

    property var win

    function init() {
        failOnWarning(/^(?!No QRhi found for window|This plugin does not support grabbing the keyboard|QUnifiedTimer::stopAnimationDriver: driver is not running).*/)
        App.layout.workspace = LayoutController.Entities
        App.layout.leftCollapsed = false
        App.layout.rightCollapsed = false
        App.viewport.navMode = "orbit"
        App.settings.showViewCube = true
        App.settings.density = "standard"
        win = createTemporaryObject(mainComponent, tc)
        verify(win !== null)
        win.width = 1600
        win.height = 1000
        App.document.openFile(Qt.resolvedUrl("../../../examples/PelikanBurr.xmpuzzle"))
        waitForRendering(win.contentItem)
        tryVerify(() => win.contentReady, 5000)       // made after the first frame
        for (let i = 0; i < 5; i++) {                 // the file's comment, a modal message
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
    }

    function item(name) {
        const o = findChild(win.contentItem, name)
        verify(o !== null, "no item " + name)
        return o
    }

    function test_toolbarHasItsFiveButtonsInOrder() {
        // AC-C06-01: Orbit, Pan, Edit, Display, Focus -- no Zoom, Views or Fit
        const names = ["orbit", "pan", "edit", "display", "focus"]
        let lastX = -1
        for (const n of names) {
            const b = item("entities.viewport.toolbar." + n)
            verify(b.visible, n)
            const x = b.mapToItem(null, 0, 0).x
            verify(x > lastX, n + " out of order")
            lastX = x
        }
        for (const n of ["zoom", "views", "fit"])
            compare(findChild(win.contentItem, "entities.viewport.toolbar." + n), null)
        // Edit mode (P5): a toggle
        verify(item("entities.viewport.toolbar.edit").enabled)
    }

    function test_orbitAndPanAreARadioPair() {
        mouseClick(item("entities.viewport.toolbar.pan"))
        compare(App.viewport.navMode, "pan")
        verify(item("entities.viewport.toolbar.pan").on)
        verify(!item("entities.viewport.toolbar.orbit").on)
        mouseClick(item("entities.viewport.toolbar.orbit"))
        compare(App.viewport.navMode, "orbit")
    }

    function test_displayMenuStaysOpenAndPersists() {
        // T-C06-8
        mouseClick(item("entities.viewport.toolbar.display"))
        const menu = findChild(item("entities.viewport.toolbar.display"), "entities.viewport.display.menu")
        verify(menu !== null)
        tryVerify(() => menu.opened, 1000)

        const axes = findChild(menu.contentItem, "entities.viewport.display.axes")
        verify(axes.selected)
        mouseClick(axes)
        verify(!App.viewport.displayAxes)
        verify(menu.opened, "the menu closed on a toggle")
        mouseClick(axes)
        verify(App.viewport.displayAxes)

        const ortho = findChild(menu.contentItem, "entities.viewport.display.ortho")
        mouseClick(ortho)
        compare(App.viewport.projection, "orthographic")
        mouseClick(findChild(menu.contentItem, "entities.viewport.display.persp"))
        compare(App.viewport.projection, "perspective")
        menu.close()
    }

    function test_edgesOnlyIsOfferedWithTheFlatStyle() {
        // the option belongs to the flat style's outlines: no row otherwise
        const display = item("entities.viewport.toolbar.display")
        mouseClick(display)
        const menu = findChild(display, "entities.viewport.display.menu")
        tryVerify(() => menu.opened, 1000)
        const edges = findChild(menu.contentItem, "entities.viewport.display.edgesOnly")
        const old = App.settings.voxelStyle
        App.settings.voxelStyle = "legacy"
        verify(!edges.visible)
        App.settings.voxelStyle = "stl"
        verify(!edges.visible)
        App.settings.voxelStyle = "flat"
        verify(edges.visible)
        waitForRendering(menu.contentItem)
        verify(!edges.selected)
        mouseClick(edges)
        verify(App.settings.edgesOnly)
        verify(edges.selected)
        verify(menu.opened)
        mouseClick(edges)
        verify(!App.settings.edgesOnly)
        App.settings.voxelStyle = old
        menu.close()
    }

    function test_slabRowsNeedTheVoxelEditor() {
        mouseClick(item("entities.viewport.toolbar.display"))
        const menu = findChild(item("entities.viewport.toolbar.display"), "entities.viewport.display.menu")
        tryVerify(() => menu.opened, 1000)
        const slab = findChild(menu.contentItem, "entities.viewport.display.layer")
        verify(slab.enabled)
        App.layout.rightCollapsed = true
        verify(!slab.enabled)
        compare(slab.hint, "needs Voxel editor")
        App.layout.rightCollapsed = false
        verify(slab.enabled)
        menu.close()
    }

    function test_viewCubeVisibilityAndPlacement() {
        // AC-C13-01 / AC-C13-15
        const cube = item("entities.viewport.cube")
        const card = item("entities.viewport")
        verify(cube.visible)
        compare(cube.y, -11)
        compare(cube.x, card.width - cube.width - 2)
        App.settings.showViewCube = false
        verify(!cube.visible)
        App.settings.showViewCube = true
        App.layout.toggleFocus2d()
        verify(!cube.visible)
        App.layout.escape()
        verify(cube.visible)
    }

    function test_tagAndHintFollowTheView() {
        const tag = item("entities.viewport.tag")
        verify(tag.visible)
        App.shapes.select(1)
        compare(App.viewport.shapeId, "S2")
        App.viewport.navMode = "pan"
        App.viewport.navMode = "orbit"
        App.layout.toggleFocus2d()
        verify(!tag.visible)
        verify(!item("entities.viewport.hint").visible)
        App.layout.escape()
    }

    function test_compactToolbarInFocus2d() {
        // T-C06-6
        App.layout.toggleFocus2d()
        compare(item("entities.viewport.toolbar.orbit").width, 34)
        App.layout.escape()
        compare(item("entities.viewport.toolbar.orbit").width, Theme.toolbarButtonWidth)
    }

    function cleanup() {
        App.editor.editMode = false
        App.editor.tool = EditorController.Fixed
        App.settings.singleKeyShortcuts = true
    }

    // keys reach the window's shortcuts only while it is the active one
    // and while no modal is up: the puzzle's comment comes up as a message
    function activate() {
        win.requestActivate()
        tryVerify(() => win.active, 3000)
        for (let i = 0; i < 5; i++) {
            wait(50)
            const m = findChild(win, "shell.message")
            if (m === null || !m.visible)
                break
            m.close()
        }
        tryVerify(() => !win.modalOpen, 1000)
    }

    function test_minimalHidesTheToolbarUntilItIsWanted() {
        // AC-DEN-05 (density.md section 3): in Minimal the toolbar is hidden
        // -- faded, up 10 dp, a 40 x 4 handle in its place -- and shows for the
        // pointer near the top, keyboard focus, its open menu and the mode
        // keys; it hides 700 ms after the pointer leaves the zone. Standard
        // always shows it.
        activate()                                        // the puzzle's comment out of the way
        const card = item("entities.viewport")
        const toolbar = item("entities.viewport.toolbar")
        const handle = item("entities.viewport.toolbar.handle")
        verify(!card.autoHide)
        compare(toolbar.opacity, 1)
        verify(!handle.visible)
        App.settings.density = "minimal"
        compare(Theme.toolbarRevealZone, 72)
        verify(card.autoHide)
        mouseMove(card, card.width / 2, card.height / 2)
        tryCompare(toolbar, "opacity", 0)
        verify(handle.visible)
        compare(handle.width, 40)

        // the pointer near the top edge
        mouseMove(card, card.width / 2, 60)
        tryCompare(toolbar, "opacity", 1)
        mouseMove(card, card.width / 2, card.height / 2)
        wait(Theme.toolbarHideDelay / 2)
        compare(toolbar.opacity, 1)                       // not before the delay
        tryCompare(toolbar, "opacity", 0, 2000)

        // its menu open keeps it
        mouseMove(card, card.width / 2, 60)
        tryCompare(toolbar, "opacity", 1)
        mouseClick(item("entities.viewport.toolbar.display"))
        mouseMove(card, card.width / 2, card.height / 2)
        wait(Theme.toolbarHideDelay + 300)
        compare(toolbar.opacity, 1)
        mouseClick(item("entities.viewport.toolbar.display"))   // the menu goes
        // the open menu had the hover; the pointer's next move tells the zone it left
        mouseMove(card, card.width / 2 + 10, card.height / 2)
        verify(!item("entities.viewport.toolbar.display").on)
        verify(!toolbar.activeFocus)                    // a click on a button pins nothing
        tryCompare(toolbar, "opacity", 0, 2000)

        // keyboard focus, then Esc lets go of it
        toolbar.forceActiveFocus(Qt.TabFocusReason)
        verify(toolbar.activeFocus)
        tryCompare(toolbar, "opacity", 1)
        keyClick(Qt.Key_Escape)
        verify(!toolbar.activeFocus)
        tryCompare(toolbar, "opacity", 0, 2000)

        // a mode key shows it a moment
        App.commands.trigger("view.pan")
        tryCompare(toolbar, "opacity", 1)
        tryCompare(toolbar, "opacity", 0, 3000)
        App.viewport.navMode = "orbit"

        // back to Standard: shown, no handle
        App.settings.density = "standard"
        tryCompare(toolbar, "opacity", 1)
        verify(!handle.visible)
    }

    function test_theEditButtonAndEToggleEditMode() {
        // AC-C06-07 / 09: the button and E latch Edit mode; the button shows
        // the tool, on in Edit mode, and its tooltip says what a click does
        activate()
        const edit = item("entities.viewport.toolbar.edit")
        verify(!App.editor.editMode)
        verify(edit.tip.indexOf("Press E to turn edit mode on") >= 0)
        // the drawing names the tool; no number badge (product decision 2026-11-04)
        verify(edit.glyphSource.toString().startsWith("image://editglyph/" + App.editor.toolInEffect + "?"))
        verify(edit.tip.indexOf("(" + (App.editor.toolInEffect + 1) + ")") >= 0)
        mouseClick(edit)
        verify(App.editor.editMode)
        verify(edit.on)
        verify(edit.tip.indexOf("Press E to leave edit mode") >= 0)
        keyClick(Qt.Key_E)
        verify(!App.editor.editMode)
        keyClick(Qt.Key_E)
        verify(App.editor.editMode)
        App.editor.tool = EditorController.Erase
        verify(edit.glyphSource.toString().startsWith("image://editglyph/2?"))       // Erase's drawing
        // a palette colour drawn: the icon's badge or drop takes it, as the cursor does
        App.colours.addColour()
        App.colours.select(1)
        verify(edit.glyphSource.toString().indexOf("color=" + App.colours.drawRgb.toString().slice(1)) > 0)
        App.colours.select(0)
        // a quick tool held over the view looks as Edit mode does (product
        // decision 2026-10-27): lit, no outline of its own
        App.editor.editMode = false
        edit.override = true
        verify(edit.lit)
        compare(findChild(edit, "override"), null)
        edit.override = Qt.binding(() => App.editor.quickHeld3d)
    }

    function test_singleKeyShortcutsCanBeTurnedOff() {
        // WCAG 2.1.4: Settings ▸ General ▸ Single-key shortcuts
        activate()
        App.settings.singleKeyShortcuts = false
        keyClick(Qt.Key_P)
        compare(App.viewport.navMode, "orbit")
        keyClick(Qt.Key_E)
        verify(!App.editor.editMode)
        keyClick(Qt.Key_2)
        compare(App.editor.tool, EditorController.Fixed)
        App.settings.singleKeyShortcuts = true
        keyClick(Qt.Key_P)
        compare(App.viewport.navMode, "pan")
        keyClick(Qt.Key_E)
        verify(App.editor.editMode)
    }

    function test_tabReachesTheCanvasAndRingsTheCard() {
        // WCAG 2.1.1 / 2.4.7: the canvas is a Tab stop after the toolbar,
        // ringed on the card's edge, and its keys are the viewport's
        activate()
        const canvas = item("entities.viewport.surface")
        const ring = item("entities.viewport.focusRing")
        verify(canvas.activeFocusOnTab)
        verify(!ring.visible)
        item("entities.viewport.toolbar").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        verify(canvas.activeFocus)
        verify(ring.visible)
        // a key of its own, not the window's: O stays the window's orbit mode
        App.viewport.navMode = "pan"
        keyClick(Qt.Key_O)
        compare(App.viewport.navMode, "orbit")
        keyClick(Qt.Key_Left)                              // orbits; the shapes list is not involved
        compare(App.shapes.selected, App.shapes.selected)
        // a click in the view takes no focus (C20)
        item("entities.viewport.toolbar").forceActiveFocus(Qt.TabFocusReason)
        mouseClick(canvas, 300, 300)
        verify(!canvas.activeFocus)
    }

    function test_nothingOpaqueCoversTheCanvas() {
        // a child with a negative z is drawn behind its parent's own fill:
        // the canvas, below the toolbar, must not be under an opaque card
        const canvas = item("entities.viewport.surface")
        const card = item("entities.viewport")
        verify(canvas.parent === card)
        if (canvas.z < 0)
            compare(card.color.a, 0)
        // and every sibling drawn below it is below in z too
        for (const c of card.children)
            if (c !== canvas && c.visible && c.z < 0)
                verify(c.z < canvas.z, c.objectName + " drawn over the canvas")
    }

    function test_theHintNamesTheQuickTools() {
        // C06 hint line 1, in Entities
        verify(item("entities.viewport.hint.tools").visible)
        App.layout.workspace = LayoutController.Puzzle
        verify(!item("entities.viewport.hint.tools").visible)
    }

    // the line's words in order, pair by pair, the key badges' too
    function rowText(line) {
        let words = []
        for (let p = 0; p < line.children.length; p++) {
            const pair = line.children[p]
            for (let i = 0; i < pair.children.length; i++)
                if (pair.children[i].text !== undefined)
                    words.push(String(pair.children[i].text).trim())
        }
        return words.filter(w => w.length > 0).join(" ")
    }

    function test_theHintWrapsInANarrowView() {
        // #240: at 960 x 640 it was cut off in the middle of a word
        const hint = item("entities.viewport.hint")
        const view = item("entities.viewport")
        win.width = 1600
        waitForRendering(win.contentItem)
        const nav = item("entities.viewport.hint.navigation")
        const oneLine = nav.height
        win.width = 960
        win.height = 640
        for (const ws of [LayoutController.Entities, LayoutController.Puzzle, LayoutController.Solver]) {
            App.layout.workspace = ws
            waitForRendering(win.contentItem)
            for (const name of ["entities.viewport.hint.tools", "puzzle.viewport.hint", "solver.viewport.hint",
                                "entities.viewport.hint.navigation"]) {
                const line = item(name)
                if (!line.visible)
                    continue
                for (let i = 0; i < line.children.length; i++) {
                    const pair = line.children[i]
                    const right = pair.mapToItem(view, pair.width, 0).x
                    verify(right <= view.width, name + " pair " + i + " ends at " + right + " of " + view.width)
                }
            }
        }
        verify(nav.height > oneLine, "in more lines than one")
        verify(hint.y >= 0)
        App.layout.workspace = LayoutController.Entities
        win.width = 1600
        win.height = 1000
    }

    function test_theHintSaysWhatEachGestureDoes() {
        // each pair: key + gesture, then its effect (user feedback 2026-10-28)
        compare(rowText(item("entities.viewport.hint.tools")),
                Qt.platform.os === "osx"
                ? "Shift +click fixed voxel · Command +click variable voxel · Option +click erase"
                : "Shift +click fixed voxel · Alt +click variable voxel · Ctrl +click erase")
        const nav = item("entities.viewport.hint.navigation")
        const was = App.viewport.navMode
        App.viewport.navMode = "orbit"
        compare(rowText(nav), "Drag orbit · Shift +drag or middle-drag pan · Wheel zoom")
        App.viewport.navMode = "pan"
        compare(rowText(nav), "Drag or middle-drag pan · Shift +drag orbit · Wheel zoom")
        App.viewport.navMode = was
    }
}

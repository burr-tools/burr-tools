import QtQuick
import QtTest
import BurrTools.Ui

// C12 Settings and C22 Keyboard shortcuts, through the real Main.qml.
TestCase {
    id: tc
    name: "Settings"
    when: windowShown

    Component { id: mainComponent; Main {} }

    property var win

    function init() {
        // see tst_shell.qml for why these two warnings are allowed
        failOnWarning(/^(?!No QRhi found for window|This plugin does not support grabbing the keyboard|QUnifiedTimer::stopAnimationDriver: driver is not running).*/)
        App.settings.restoreAllDefaults()
        win = createTemporaryObject(mainComponent, tc)
        verify(win !== null, "Main.qml failed to load")
        win.width = 1400
        win.height = 900
        waitForRendering(win.contentItem)
        tryVerify(() => win.contentReady, 5000)       // made after the first frame
    }

    function cleanup() {
        for (const name of ["settings.dialog", "help.shortcuts.dialog"]) {
            const d = findChild(win, name)
            if (d && d.visible)
                d.close()
        }
        App.settings.restoreAllDefaults()
    }

    function openSettings() {
        App.commands.trigger("settings")
        const d = findChild(win, "settings.dialog")
        verify(d !== null)
        tryVerify(() => d.opened, 2000)
        waitForRendering(d.contentItem)
        return d
    }

    function inside(dialog, name) {
        const o = findChild(dialog.contentItem, name) || findChild(dialog.header, name)
                  || findChild(dialog.footer, name)
        verify(o !== null, "no item " + name)
        return o
    }

    // a row below the fold: scroll its page just far enough, as a user would --
    // which leaves it at the page's bottom edge, where an idle horizontal
    // scroll bar once took the clicks
    function reveal(item) {
        let f = item.parent
        while (f && !(f instanceof Flickable))
            f = f.parent
        if (!f)
            return
        const y = item.mapToItem(f.contentItem, 0, 0).y
        if (y + item.height > f.contentY + f.height)
            f.contentY = Math.min(y + item.height - f.height, f.contentHeight - f.height)
        if (y < f.contentY)
            f.contentY = y
        waitForRendering(item)
    }

    function test_everyLegacySettingIsOnItsPage() {
        // AC-C12-01: each once, on the spec's page
        const d = openSettings()
        const pages = {
            general: ["density", "theme", "undoDepth", "tooltips", "singleKeyShortcuts"],
            view3d: ["viewCube", "reverseScroll", "rotationMethod", "voxelStyle", "antialiasing"],
            performance: ["workerThreads"]
        }
        for (const page in pages) {
            mouseClick(inside(d, "settings.nav." + page))
            compare(d.page, page)
            waitForRendering(d.contentItem)
            for (const key of pages[page])
                verify(inside(d, "settings.row." + key).visible, key + " on " + page)
        }
    }

    function test_puzzleFilesAreOfferedWhereTheProgramCanOpenThem() {
        // never clicked here: it would change the user's own file types (TestFileType has that)
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.general"))
        waitForRendering(d.contentItem)
        compare(App.settings.openPuzzleFilesOffered, Qt.platform.os !== "osx")
        const row = findChild(d.contentItem, "settings.row.openPuzzleFiles")
        compare(row !== null, App.settings.openPuzzleFilesOffered)
        if (row)
            compare(inside(d, "settings.openPuzzleFiles").checked, App.settings.openPuzzleFiles)

        // what it cannot do is said over the open settings
        App.settings.messageRequested("Puzzle files", "chosen earlier")
        const m = findChild(win, "shell.message")
        tryCompare(m, "opened", true)
        verify(d.visible)
        m.close()
        tryCompare(m, "visible", false)
    }

    function test_controlsApplyAtOnce() {
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.view3d"))
        waitForRendering(d.contentItem)
        const cube = inside(d, "settings.viewCube")
        verify(App.settings.showViewCube)
        reveal(cube)
        mouseClick(cube)
        verify(!App.settings.showViewCube)

        mouseClick(inside(d, "settings.nav.general"))
        waitForRendering(d.contentItem)
        const undo = inside(d, "settings.undoDepth")
        compare(undo.currentText, "50")
        compare(undo.count, 5)                      // 25 50 100 200 500 only
        undo.currentIndex = 2
        undo.activated(2)
        compare(App.settings.undoDepth, 100)

        mouseClick(inside(d, "settings.nav.performance"))
        waitForRendering(d.contentItem)
        const threads = inside(d, "settings.workerThreads")
        compare(threads.to, App.settings.maxWorkerThreads)
        threads.moved(1)
        compare(App.settings.workerThreads, 1)
    }

    function test_voxelStyleIsASegmentedChoice() {
        // legacy's look, Classic, by default; the redesign's flat voxels a click away
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.view3d"))
        waitForRendering(d.contentItem)
        compare(App.settings.voxelStyle, "legacy")
        mouseClick(inside(d, "settings.voxelStyle.flat"))
        compare(App.settings.voxelStyle, "flat")
        mouseClick(inside(d, "settings.voxelStyle.legacy"))
        compare(App.settings.voxelStyle, "legacy")
    }

    function test_shapeColoursAreADropdownChoice() {
        // Okhsl by default; Muted and Legacy in the same list, by their names
        activate()
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.general"))
        waitForRendering(d.contentItem)
        const colours = inside(d, "settings.shapeColours")
        compare(App.settings.shapeColours, "okhsl")
        compare(colours.count, 3)
        compare(colours.currentText, "Okhsl")
        colours.forceActiveFocus()
        tryVerify(() => colours.activeFocus, 2000)
        keyClick(Qt.Key_Down)
        compare(App.settings.shapeColours, "muted")
        compare(colours.currentText, "Muted")
        keyClick(Qt.Key_Down)
        compare(App.settings.shapeColours, "legacy")
        compare(colours.currentText, "Legacy")
        // a change from elsewhere shows in the list
        App.settings.shapeColours = "okhsl"
        compare(colours.currentText, "Okhsl")
    }

    function test_antialiasingIsASegmentedChoice() {
        // 4x by default; off, 2x and 8x on the same row
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.view3d"))
        waitForRendering(d.contentItem)
        compare(App.settings.antialiasing, "4x")
        for (const v of ["8x", "off", "2x", "4x"]) {
            mouseClick(inside(d, "settings.antialiasing." + v))
            compare(App.settings.antialiasing, v)
        }
    }

    function test_resetSectionTouchesOnlyItsPage() {
        // AC-C12-06
        App.settings.reverseScroll = true
        App.settings.tooltips = false
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.view3d"))
        waitForRendering(d.contentItem)
        mouseClick(inside(d, "settings.reset.view3d"))
        verify(!App.settings.reverseScroll)
        verify(!App.settings.tooltips)
        mouseClick(inside(d, "settings.restoreAll"))
        verify(App.settings.tooltips)
    }

    function test_searchFiltersAcrossPagesAndFindsShortcuts() {
        // T-C12-1, AC-C22-02
        const d = openSettings()
        const search = inside(d, "settings.search")
        search.text = "zoom"
        waitForRendering(d.contentItem)
        verify(inside(d, "settings.row.reverseScroll").visible)
        compare(findChild(d.contentItem, "settings.row.antialiasing"), null)
        search.text = "undo"
        waitForRendering(d.contentItem)
        verify(inside(d, "settings.row.undoDepth").visible)
        search.text = "nothing like this"
        waitForRendering(d.contentItem)
        verify(inside(d, "settings.noResults").visible)
        search.text = "settings"                    // a shortcut row: Ctrl+, Settings
        waitForRendering(d.contentItem)
        verify(d.shortcutMatches.length > 0)
        search.text = ""
        waitForRendering(d.contentItem)
        verify(inside(d, "settings.row.density").visible)
    }

    function test_closeButtonAndDone() {
        let d = openSettings()
        mouseClick(inside(d, "settings.close"))
        tryVerify(() => !d.visible, 2000)
        d = openSettings()
        mouseClick(inside(d, "settings.done"))
        tryVerify(() => !d.visible, 2000)
    }

    function test_keyboardShortcutsWindow() {
        // AC-C22-01/02/03
        App.commands.trigger("help.shortcuts")
        const d = findChild(win, "help.shortcuts.dialog")
        tryVerify(() => d.opened, 2000)
        verify(d.groups.length >= 3)
        compare(d.groups[0].title, "Everywhere")
        const settingsRow = d.groups[0].rows.find(r => r.action === "Settings")
        verify(settingsRow !== undefined)
        // the key caps come from the command table
        compare(settingsRow.keys[0].map(p => p.text).join("+"),
                Qt.platform.os === "osx" ? "⌘," : "Ctrl+,")
        // mouse inputs are marked for the dashed style
        verify(d.groups[1].rows[0].keys[0][0].mouse)

        const search = findChild(d.contentItem, "help.shortcuts.search")
        search.text = "zzzz"
        verify(findChild(d.contentItem, "help.shortcuts.empty").visible)
        search.text = ""
        mouseClick(findChild(d.footer, "help.shortcuts.close"))
        tryVerify(() => !d.visible, 2000)
    }

    // keys reach the focused window; Main is a window of its own
    function activate() {
        win.requestActivate()
        tryVerify(() => win.active, 3000)
    }

    function test_searchHasTheFocusAndEscClearsItFirst() {
        // C12: focus in search on open; Esc from the search field clears it,
        // then closes the dialog
        activate()
        const d = openSettings()
        const search = inside(d, "settings.search")
        tryVerify(() => search.activeFocus, 2000)
        keyClick(Qt.Key_U)
        keyClick(Qt.Key_N)
        compare(search.text, "un")
        verify(d.searching)
        keyClick(Qt.Key_Escape)
        compare(search.text, "")
        verify(d.visible)                       // the first Esc only cleared
        keyClick(Qt.Key_Escape)
        tryVerify(() => !d.visible, 2000)
    }

    function flickableOf(item) {
        let f = item
        while (f && !(f instanceof Flickable))
            f = f.parent
        verify(f !== null)
        return f
    }

    function test_tabBringsASettingsRowIntoView() {
        // WCAG 2.1.1, 2.4.7: rows below the fold were focused out of sight
        activate()
        const d = openSettings()
        d.page = "general"
        waitForRendering(d.contentItem)
        const view = flickableOf(inside(d, "settings.row.density"))
        verify(view.contentHeight > view.height, "the page is longer than its view")
        compare(view.contentY, 0)
        const names = ["density", "theme", "shapeColours", "undoDepth", "tooltips", "singleKeyShortcuts", "checkForUpdates"]
        const seen = []
        for (let i = 0; i < 40 && seen.length < names.length; i++) {
            keyClick(Qt.Key_Tab)
            const at = names[seen.length]
            if (!inside(d, "settings." + at).activeFocus)
                continue
            seen.push(at)
            // the row whole, its description too
            const row = inside(d, "settings.row." + at)
            const y = row.mapToItem(view, 0, 0).y
            verify(y >= -1 && y + row.height <= view.height + 1, at + " spans " + y + " .. " + (y + row.height) + " of " + view.height)
        }
        compare(seen.length, names.length, "reached " + seen.join(", "))
        verify(view.contentY > 0)
    }

    function test_theKeysScrollWhatHasNoFocusInside_data() {
        return [ { tag: "settings", command: "settings", dialog: "settings.dialog", search: "settings.search", query: "e" },
                 { tag: "shortcuts", command: "help.shortcuts", dialog: "help.shortcuts.dialog",
                   search: "help.shortcuts.search", query: "" } ]
    }
    function test_theKeysScrollWhatHasNoFocusInside(data) {
        // the shortcuts, in their window and in the settings' search
        activate()
        App.commands.trigger(data.command)
        const d = findChild(win, data.dialog)
        tryVerify(() => d.opened, 2000)
        const search = inside(d, data.search)
        search.text = data.query
        waitForRendering(d.contentItem)
        tryVerify(() => search.activeFocus, 2000)
        const inner = data.tag === "settings" ? inside(d, "settings.row.density") : inside(d, "help.shortcuts.empty")
        const view = flickableOf(inner)
        const last = view.contentHeight - view.height
        verify(last > 0)
        keyClick(Qt.Key_Down)
        verify(view.contentY > 0)
        keyClick(Qt.Key_Up)
        compare(view.contentY, 0)
        for (let i = 0; i < 40 && view.contentY < last; i++)
            keyClick(Qt.Key_PageDown)
        fuzzyCompare(view.contentY, last, 1)
        verify(search.activeFocus)                       // still typing in the field
        for (let i = 0; i < 40 && view.contentY > 0; i++)
            keyClick(Qt.Key_PageUp)
        compare(view.contentY, 0)
    }

    function test_theShortcutListIsATabStop() {
        activate()
        App.commands.trigger("help.shortcuts")
        const d = findChild(win, "help.shortcuts.dialog")
        tryVerify(() => d.opened, 2000)
        waitForRendering(d.contentItem)
        tryVerify(() => inside(d, "help.shortcuts.search").activeFocus, 2000)
        keyClick(Qt.Key_Tab)
        const list = inside(d, "help.shortcuts.list")
        verify(list.activeFocus)
        verify(list.visualFocus)
        const view = flickableOf(inside(d, "help.shortcuts.empty"))
        keyClick(Qt.Key_End)
        fuzzyCompare(view.contentY, view.contentHeight - view.height, 1)
        keyClick(Qt.Key_Home)
        compare(view.contentY, 0)
        keyClick(Qt.Key_Tab)
        verify(findChild(d.footer, "help.shortcuts.close").activeFocus)
    }

    function test_theLastPageIsRemembered() {
        let d = openSettings()
        mouseClick(inside(d, "settings.nav.performance"))
        compare(d.page, "performance")
        d.close()
        tryVerify(() => !d.visible, 2000)
        d = openSettings()
        compare(d.page, "performance")
        verify(inside(d, "settings.row.workerThreads").visible)
        d.page = "general"
    }

    function test_theDropdownStepsWithTheArrowKeys() {
        // PR-19: Up and Down change the value when the dropdown has focus
        activate()
        const d = openSettings()
        const undo = inside(d, "settings.undoDepth")
        undo.forceActiveFocus()
        tryVerify(() => undo.activeFocus, 2000)
        compare(App.settings.undoDepth, 50)
        keyClick(Qt.Key_Down)
        compare(App.settings.undoDepth, 100)
        keyClick(Qt.Key_Down)
        compare(App.settings.undoDepth, 200)
        keyClick(Qt.Key_Up)
        compare(App.settings.undoDepth, 100)
    }

    function test_theSliderStepsWithTheArrowKeys() {
        if (App.settings.maxWorkerThreads < 2)
            skip("one core: nothing to step")
        activate()
        App.settings.workerThreads = 1
        const d = openSettings()
        mouseClick(inside(d, "settings.nav.performance"))
        waitForRendering(d.contentItem)
        const slider = inside(d, "settings.workerThreads.slider")
        slider.forceActiveFocus()
        tryVerify(() => slider.activeFocus, 2000)
        keyClick(Qt.Key_Right)
        compare(App.settings.workerThreads, 2)
        keyClick(Qt.Key_Left)
        compare(App.settings.workerThreads, 1)
        d.page = "general"
    }

    function test_tabGoesSearchNavRowsFooter() {
        // C12: Tab order is search -> nav -> rows (top to bottom) -> footer;
        // the close button is reached with Esc, not Tab
        const d = openSettings()
        const search = inside(d, "settings.search")
        const order = []
        let it = search
        for (let i = 0; i < 60; i++) {
            it = it.nextItemInFocusChain(true)
            if (!it || it === search)
                break
            if (it.objectName.length > 0 && it.visible)
                order.push(it.objectName)
        }
        const pos = (name) => order.indexOf(name)
        verify(pos("settings.nav.general") >= 0, JSON.stringify(order))
        verify(pos("settings.nav.general") < pos("settings.nav.view3d"))
        verify(pos("settings.nav.performance") < pos("settings.density"))
        verify(pos("settings.density") < pos("settings.theme"))
        verify(pos("settings.theme") < pos("settings.undoDepth"))
        verify(pos("settings.undoDepth") < pos("settings.tooltips"))
        verify(pos("settings.tooltips") < pos("settings.restoreAll"))
        verify(pos("settings.restoreAll") < pos("settings.done"))
        compare(pos("settings.close"), -1)
    }
}

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BurrTools.Ui

// C12 Settings (File ▸ Settings…, Ctrl+,; BurrTools ▸ Preferences…, ⌘, on
// macOS): every legacy setting once, grouped into General, 3D view and
// Performance, searchable across pages, each change applied and saved at
// once. Search also lists matching keyboard shortcuts (C22), whose own
// window is Help ▸ Keyboard shortcuts.
//
// Wireframe (each number marks its code below):
//
//   ┌───────────────────────────────────────────────────────────────┐
//   │ ① Settings   [ Search settings        ]                  [×]  │
//   ├──────────────┬────────────────────────────────────────────────┤
//   │ ②            │ ③ General                    [Reset section]   │
//   │ ▌General     │ ④ Interface density   [Standard|Minimal]       │
//   │  3D view     │    Standard is the default. Minimal shows ...  │
//   │  Performance │   Theme               [Light|Dark|System]      │
//   │              │   ...                                          │
//   │              │   3D view ...                                  │
//   │              │ ⑤ Keyboard shortcuts   (when searching)        │
//   │              │ ⑥ No settings match “…”                        │
//   ├──────────────┴────────────────────────────────────────────────┤
//   │ ⑦ Changes apply immediately    [Restore all defaults] [Done]  │
//   └───────────────────────────────────────────────────────────────┘
BtDialog {
    id: root
    objectName: "settings.dialog"
    // the dialog's accessible name; the custom header below shows it
    title: qsTr("Settings")
    defaultButton: doneButton
    enterInFields: false        // the search field, a number typed
    width: Math.min(780, (parent ? parent.width : 800) - 32)
    height: Math.min(580, (parent ? parent.height : 700) - 32)
    padding: 0
    topPadding: 0

    // the page shown, kept for the session (C12: remember the last page)
    property string page: "general"
    property string query: ""
    readonly property bool searching: query.trim().length > 0

    onAboutToShow: search.text = ""
    onOpened: search.forceActiveFocus()

    readonly property list<var> pages: [
        { id: "general", name: qsTr("General"), rows: [
            { key: "density", prop: "density", type: "seg", title: qsTr("Interface density"),
              desc: qsTr("Standard is the default. Minimal shows icons without captions, moves helper text into tooltips and narrows the side cards. Every function stays available in both."),
              opts: [{ value: "standard", label: qsTr("Standard") }, { value: "minimal", label: qsTr("Minimal") }] },
            { key: "theme", prop: "theme", type: "seg", title: qsTr("Theme"),
              desc: qsTr("Light (the default), Dark, or System. System follows the operating system’s light/dark choice when the OS provides one, otherwise Light."),
              opts: [{ value: "light", label: qsTr("Light") }, { value: "dark", label: qsTr("Dark") }, { value: "system", label: qsTr("System") }] },
            { key: "shapeColours", prop: "shapeColours", type: "dropdown", title: qsTr("Shape colours"),
              desc: qsTr("Okhsl (the default) draws every hue at the same apparent brightness, lighter on the dark theme. Muted is softer: BurrTools’ own hues at half their strength, every shape clear of its panel in either theme. Legacy is the bright set BurrTools has always used. Exported images use the Okhsl colours whatever is chosen here."),
              opts: [{ value: "okhsl", label: qsTr("Okhsl") }, { value: "muted", label: qsTr("Muted") }, { value: "legacy", label: qsTr("Legacy") }] },
            { key: "undoDepth", prop: "undoDepth", type: "dropdown", title: qsTr("Undo history depth"),
              desc: qsTr("Number of undo steps kept in memory. Higher values use more RAM for large puzzles."),
              opts: [{ value: 25, label: "25" }, { value: 50, label: "50" }, { value: 100, label: "100" }, { value: 200, label: "200" }, { value: 500, label: "500" }] },
            { key: "tooltips", prop: "tooltips", type: "switch", title: qsTr("Show tooltips"),
              desc: qsTr("Show short help text when the mouse rests on buttons and other controls.") },
            { key: "singleKeyShortcuts", prop: "singleKeyShortcuts", type: "switch", title: qsTr("Single-key shortcuts"),
              desc: qsTr("Letter and number keys without Ctrl or Alt: O and P for orbit and pan, F to fit, E for 3D edit mode, 1–4 for the tools. Turn them off if you type by voice or one key at a time and they get in the way; the buttons and menus do the same.") },
            { key: "checkForUpdates", prop: "checkForUpdates", type: "switch", title: qsTr("Check for updates at launch"),
              desc: qsTr("At most once a day, ask GitHub whether a newer BurrTools release exists and offer its release notes. Help › Check for updates asks at any time.") },
            { key: "openPuzzleFiles", prop: "openPuzzleFiles", type: "switch", title: qsTr("Open puzzle files with BurrTools"),
              desc: qsTr("Puzzle files (.xmpuzzle) open in this copy of BurrTools with a double click, and have its icon. Turn it off before you move or delete the program.") }
        ] },
        { id: "view3d", name: qsTr("3D view"), rows: [
            { key: "viewCube", prop: "showViewCube", type: "switch", title: qsTr("Show view cube"),
              desc: qsTr("Display the 3D orientation cube in the corner of the 3D preview. Click it to snap to a face, edge, or corner view.") },
            { key: "reverseScroll", prop: "reverseScroll", type: "switch", title: qsTr("Reverse scroll zoom direction"),
              desc: qsTr("Reverse the direction of the preview zoom when the mouse wheel is used.") },
            { key: "rotationMethod", prop: "rotationMethod", type: "seg", title: qsTr("Rotation method"),
              desc: qsTr("Drag is the newer click-and-drag rotation. Arc-ball is the original method."),
              opts: [{ value: "drag", label: qsTr("Drag") }, { value: "arcball", label: qsTr("Arc-ball") }] },
            { key: "voxelStyle", prop: "voxelStyle", type: "seg", title: qsTr("Voxel style"),
              desc: qsTr("Classic (the default) is the original look: bevelled voxels in alternating light and dark shades. Flat shows plain faces with a thin outline round every voxel face; Display › Real edges only, in the 3D view, leaves out the lines inside a flat face. STL shows the shape as Export › STL makes it: chamfered edges, no outlines, in the shape's colour, with the variable voxels see-through."),
              opts: [{ value: "legacy", label: qsTr("Classic") }, { value: "flat", label: qsTr("Flat") }, { value: "stl", label: qsTr("STL") }] },
            { key: "antialiasing", prop: "antialiasing", type: "seg", title: qsTr("Anti-aliasing"),
              desc: qsTr("Smooth the edges in the 3D preview. Higher settings look smoother but use more graphics memory; 8× can take several hundred megabytes on large high-resolution screens."),
              opts: [{ value: "off", label: qsTr("Off") }, { value: "2x", label: qsTr("2×") },
                     { value: "4x", label: qsTr("4×") }, { value: "8x", label: qsTr("8×") }] }
        ] },
        { id: "performance", name: qsTr("Performance"), rows: [
            { key: "workerThreads", prop: "workerThreads", type: "slider", title: qsTr("Worker threads"),
              desc: qsTr("Threads used for assembling and disassembling. Both stages share this pool, so raising it speeds up both.") }
        ] }
    ]

    // offered on this system, and found by the search (an empty one finds all)
    function rowMatches(row: var): bool {
        if (row.key === "openPuzzleFiles" && !App.settings.openPuzzleFilesOffered)
            return false
        const q = root.query.trim().toLowerCase()
        return row.title.toLowerCase().indexOf(q) >= 0 || row.desc.toLowerCase().indexOf(q) >= 0
    }

    // the keyboard shortcuts the search also finds
    readonly property var shortcutMatches: {
        if (!searching)
            return []
        const q = query.trim().toLowerCase()
        const out = []
        for (const g of App.commands.shortcutHelp())
            for (const r of g.rows) {
                const keys = r.keys.map(a => a.map(p => p.text).join("+")).join(" / ")
                if (r.action.toLowerCase().indexOf(q) >= 0 || keys.toLowerCase().indexOf(q) >= 0)
                    out.push(r)
            }
        return out
    }

    // --- pieces --------------------------------------------------------------

    component PageTitle: RowLayout {
        id: pageTitle
        property string text
        property string page
        property bool resettable: true
        width: parent ? parent.width : 0
        Text {
            text: pageTitle.text.toUpperCase()
            color: Theme.muted
            font.pixelSize: Theme.fontMicro
            font.weight: Font.DemiBold
            font.letterSpacing: 0.5
            Layout.fillWidth: true
        }
        BtButton {
            visible: pageTitle.resettable
            objectName: "settings.reset." + pageTitle.page
            small: true
            text: qsTr("Reset section")
            onClicked: App.settings.resetSection(pageTitle.page)
        }
    }

    component SettingRow: Item {
        id: settingRow
        property var row
        objectName: "settings.row." + row.key
        width: parent ? parent.width : 0
        implicitHeight: Math.max(texts.implicitHeight, control.implicitHeight) + 28

        ColumnLayout {
            id: texts
            anchors { left: parent.left; right: control.left; rightMargin: 28; verticalCenter: parent.verticalCenter }
            spacing: 2
            Text {
                text: settingRow.row.title
                color: Theme.text
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                text: settingRow.row.desc
                color: Theme.muted
                font.pixelSize: Theme.fontSecondary
                wrapMode: Text.WordWrap
            }
        }
        Loader {
            id: control
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            property var row: settingRow.row
            sourceComponent: row.type === "switch" ? switchControl
                           : row.type === "seg" ? segControl
                           : row.type === "dropdown" ? dropdownControl : sliderControl
        }
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 1
            color: Theme.line
        }
    }

    Component {
        id: switchControl
        BtSwitch {
            objectName: "settings." + parent.row.key
            Accessible.name: parent.row.title
            checked: App.settings[parent.row.prop]
            onToggled: App.settings[parent.row.prop] = checked
        }
    }
    Component {
        id: segControl
        Segmented {
            objectName: "settings." + parent.row.key
            Accessible.name: parent.row.title
            options: parent.row.opts
            value: App.settings[parent.row.prop]
            onActivated: (v) => App.settings[parent.row.prop] = v
        }
    }
    Component {
        id: dropdownControl
        Dropdown {
            objectName: "settings." + parent.row.key
            Accessible.name: parent.row.title
            model: parent.row.opts
            textRole: "label"
            valueRole: "value"
            // once the options are in: indexOfValue() finds nothing before
            currentIndex: count > 0 ? indexOfValue(App.settings[parent.row.prop]) : -1
            onActivated: (i) => App.settings[parent.row.prop] = valueAt(i)
        }
    }
    Component {
        id: sliderControl
        BtSlider {
            objectName: "settings." + parent.row.key
            Accessible.name: parent.row.title
            from: 1
            to: App.settings.maxWorkerThreads
            value: App.settings[parent.row.prop]
            onMoved: (v) => App.settings[parent.row.prop] = v
        }
    }

    // --- frame ------------------------------------------------------------------

    header: Item { // ①
        implicitHeight: 56
        RowLayout {
            anchors { fill: parent; leftMargin: 20; rightMargin: 12 }
            spacing: 16
            Text {
                text: root.title
                color: Theme.text
                font.pixelSize: Theme.fontDialogTitle
                font.weight: Font.Bold
            }
            SearchField {
                id: search
                objectName: "settings.search"
                placeholderText: qsTr("Search settings")
                onTextChanged: root.query = text
                // the page, or what the search found, without leaving the field
                Keys.onPressed: (event) => {
                    if ((event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier && pageKeys.press(event.key, false))
                        event.accepted = true
                }
            }
            Item { Layout.fillWidth: true }
            IconButton {
                objectName: "settings.close"
                // C12 Tab order is search, nav, rows, footer; Esc closes from the keyboard
                focusPolicy: Qt.NoFocus
                iconName: "close"
                tip: qsTr("Close (Esc)")
                onClicked: root.close()
            }
        }
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 1
            color: Theme.line
        }
    }

    // the footer is part of the content, after the page, so Tab runs
    // search -> nav -> rows -> footer (C12); a Dialog footer would come first
    contentItem: ColumnLayout {
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            // the keys the page names and the controls leave
            Keys.onPressed: (event) => {
                if ((event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier && pageKeys.press(event.key, true))
                    event.accepted = true
            }

            ScrollKeys { id: pageKeys; view: pageArea.contentItem as Flickable }
            ScrollToFocus { view: pageArea.contentItem as Flickable; follow: true; rowPrefix: "settings.row." }

            // left navigation
            Rectangle {
                Layout.preferredWidth: 200
                Layout.fillHeight: true
                color: Theme.panel2
                Column { // ②
                    anchors { fill: parent; margins: 10 }
                    spacing: 4
                    Repeater {
                        model: root.pages
                        delegate: AbstractButton {
                            id: navItem
                            required property var modelData
                            readonly property bool current: !root.searching && root.page === modelData.id
                            objectName: "settings.nav." + modelData.id
                            width: parent.width
                            height: 34
                            hoverEnabled: true
                            focusPolicy: Qt.StrongFocus
                            Accessible.role: Accessible.PageTab
                            Accessible.name: modelData.name
                            Accessible.selected: current
                            onClicked: {
                                search.text = ""
                                root.page = modelData.id
                            }
                            background: Rectangle {
                                radius: Theme.radiusControl
                                color: navItem.current ? Theme.panel : (navItem.hovered ? Qt.darker(Theme.panel2, 1.04) : "transparent")
                                border.width: navItem.visualFocus ? 2 : 0
                                border.color: Theme.accent
                            }
                            contentItem: Text {
                                leftPadding: 12
                                verticalAlignment: Text.AlignVCenter
                                text: navItem.modelData.name
                                color: navItem.current ? Theme.text : Theme.muted
                                font.pixelSize: Theme.fontBody
                                font.weight: navItem.current ? Font.DemiBold : Font.Normal
                            }
                        }
                    }
                }
            }

            // the page, or the search results
            ScrollView { // ③
                id: pageArea
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                // nothing to scroll sideways; an idle horizontal bar would still take the
                // clicks in a 10 px strip along the bottom
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                Column {
                    x: 26
                    width: pageArea.availableWidth - 52
                    topPadding: 16
                    bottomPadding: 16
                    spacing: 4

                    Repeater {
                        model: root.pages
                        delegate: Column {
                            id: pageColumn
                            required property var modelData
                            readonly property var shown: root.searching || root.page === modelData.id
                                                        ? modelData.rows.filter(r => root.rowMatches(r)) : []
                            width: parent.width
                            visible: shown.length > 0
                            spacing: 0
                            bottomPadding: 12

                            PageTitle {
                                text: pageColumn.modelData.name
                                page: pageColumn.modelData.id
                                resettable: !root.searching
                            }
                            Repeater {
                                model: pageColumn.shown
                                delegate: SettingRow { // ④
                                    required property var modelData
                                    row: modelData
                                }
                            }
                        }
                    }

                    // matching shortcuts (AC-C22-02)
                    Column { // ⑤
                        width: parent.width
                        visible: root.shortcutMatches.length > 0
                        spacing: 0
                        PageTitle { text: qsTr("Keyboard shortcuts"); resettable: false }
                        Repeater {
                            model: root.shortcutMatches
                            delegate: Item {
                                id: shortcutRow
                                required property var modelData
                                width: parent.width
                                implicitHeight: 40
                                Text {
                                    anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                                    text: shortcutRow.modelData.action
                                    color: Theme.text
                                    font.pixelSize: Theme.fontBody
                                }
                                ShortcutKeys {
                                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                                    keys: shortcutRow.modelData.keys
                                }
                            }
                        }
                    }

                    Text { // ⑥
                        objectName: "settings.noResults"
                        visible: root.searching && root.shortcutMatches.length === 0
                                 && root.pages.every(p => p.rows.filter(r => root.rowMatches(r)).length === 0)
                        text: qsTr("No settings match “%1”").arg(root.query.trim())
                        color: Theme.muted
                        font.pixelSize: Theme.fontBody
                    }
                }
            }
        }

        Item { // ⑦
            Layout.fillWidth: true
            implicitHeight: 56
            Rectangle {
                anchors { left: parent.left; right: parent.right; top: parent.top }
                height: 1
                color: Theme.line
            }
            Text {
                anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
                text: qsTr("Changes apply immediately")
                color: Theme.muted
                font.pixelSize: Theme.fontSecondary
            }
            Row {
                anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
                spacing: 8
                BtButton { objectName: "settings.restoreAll"; text: qsTr("Restore all defaults"); onClicked: App.settings.restoreAllDefaults() }
                BtButton { id: doneButton; objectName: "settings.done"; text: qsTr("Done"); primary: true; onClicked: root.close() }
            }
        }
    }
}

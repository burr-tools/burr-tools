pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// C06 3D viewport card: the canvas, the floating toolbar, the Display
// menu, the view tag, the hint, the empty-shape message and the view cube
// (C13). The canvas edits (P5): a quick tool held, or Edit mode (the Edit
// button, E) -- ViewportController picks the target, EditorController
// applies the tool. Tab reaches the canvas, which then has keys of its own
// (the command table's viewport scope) and a ring on the card's edge.
//
// Wireframe (each number marks its code below):
//
//   ┌───────────────────────────────────────────────────────┐
//   │ ②[S1] Result  ③┌Orbit│Pan│Edit│Display│Focus┐   ④┌──┐ │
//   │                └───────────┬─⑤──────────────┘    └──┘ │
//   │                    ┌───────┴──────┐              cube │
//   │                    │ Display menu │                   │
//   │                    └──────────────┘                   │
//   │        ① the 3D canvas, the whole card                │
//   │        ⑦ No shape — open a puzzle ... (when empty)    │
//   │        ⑩ Puzzle: RESULT and IN THIS PUZZLE zones,     │
//   │          frames, a bracket and name per run of copies │
//   │                                                       │
//   │ ⑥ [Shift] click 1 fixed · [Alt] click 2 variable · …  │
//   │   Drag orbit · [Shift] / middle-drag pan · Wheel zoom │
//   └───────────────────────────────────────────────────────┘
//   ⑧ Minimal: the toolbar hidden, a handle where it is (density.md
//     section 3); the pointer near the top, Tab, its menu or O P E F show it
//   ⑨ Puzzle's view tag: [P1] Small · Result [S5]
//   ⑪ Solver's view tag: [P1] Small · Solution 3 of 5
//   ⑫ Solver: the disassembly player, floating at the bottom centre
//     (SolverPlayer), above the hint where they would meet
Rectangle {
    id: root
    objectName: "entities.viewport"
    /* transparent: the canvas (z -1, after the toolbar in Tab order) is
     * drawn behind this item's own fill, which would hide it; the fill is
     * the child below, behind the canvas */
    color: "transparent"
    radius: Theme.cardRadius
    border.color: Theme.line
    border.width: Theme.minimal ? 0 : 1
    clip: true

    Rectangle {
        objectName: "entities.viewport.fill"
        anchors.fill: parent
        z: -2
        radius: root.radius
        color: Theme.canvas
    }

    // --- Minimal's auto-hiding toolbar (density.md section 3, AC-DEN-05) ---
    readonly property bool autoHide: Theme.toolbarRevealZone > 0
    // the pointer within the reveal zone of the top edge, held for the hide delay after it leaves
    property bool pointerNear: false
    // a mode key (O P E F) shows it a moment
    property bool modeFlash: false
    readonly property bool toolbarShown: !autoHide || pointerNear || modeFlash || toolbar.activeFocus
                                         || toolbarHover.hovered || displayMenu.visible
    // hide later: 700 ms after the pointer leaves the zone, 500 ms after it leaves the view
    function pointerAway(leftView: bool) {
        if (!pointerNear)
            return
        hideTimer.interval = leftView ? Theme.toolbarHideDelay - 200 : Theme.toolbarHideDelay
        hideTimer.restart()
    }
    Timer { id: hideTimer; onTriggered: root.pointerNear = false }
    Timer { id: flashTimer; interval: 1400; onTriggered: root.modeFlash = false }
    /* The reveal zone along the top edge, over the canvas (which takes the
     * hover events below it): a non-blocking HoverHandler, so the canvas
     * still gets hover and presses. Left through the view's own edge, the
     * pointer has left the view: the shorter delay. */
    Item {
        id: revealZone
        objectName: "entities.viewport.revealZone"
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: Theme.toolbarRevealZone
        visible: root.autoHide
        z: 5
        property point last
        HoverHandler {
            id: zoneHover
            blocking: false
            onPointChanged: if (hovered) revealZone.last = point.position
            onHoveredChanged: {
                if (hovered) {
                    hideTimer.stop()
                    root.pointerNear = true
                } else {
                    const p = revealZone.last
                    root.pointerAway(p.y < 4 || p.x < 4 || p.x > revealZone.width - 4)
                }
            }
        }
    }
    // a press in the view lets go of the toolbar's keyboard focus, so it can hide
    PointHandler {
        enabled: root.autoHide
        onActiveChanged: if (active && toolbar.activeFocus && !toolbarHover.hovered) toolbar.focus = false
    }
    Connections {
        target: App.commands
        enabled: root.autoHide
        function onToolbarModeUsed() {
            root.modeFlash = true
            flashTimer.restart()
        }
    }
    // a density switch starts it afresh
    onAutoHideChanged: {
        pointerNear = false
        modeFlash = false
        hideTimer.stop()
        flashTimer.stop()
    }

    readonly property bool entities: App.layout.workspace === LayoutController.Entities
    readonly property bool puzzle: App.layout.workspace === LayoutController.Puzzle
    readonly property bool solver: App.layout.workspace === LayoutController.Solver
    // the player's Analyse gave up the keyboard: Main hands it to the right card
    signal solverFocusAway(bool hidden)
    readonly property bool focus2d: App.layout.focus === LayoutController.Focus2d
    readonly property bool compact: focus2d || Theme.minimal

    // --- the Puzzle scene's frames and captions (C18); clicks go to the canvas ---
    Item { // ⑩
        objectName: "puzzle.scene"
        anchors.fill: parent
        z: -0.5
        visible: root.puzzle
        // the zones, the groups' outlines and the runs' brackets, under the frames
        Repeater {
            model: App.viewport.sceneLabels
            delegate: Item {
                id: label
                required property int index
                required property string kind
                required property string text
                required property string detail
                required property real labelX
                required property real labelY
                required property real labelWidth
                required property real labelHeight
                required property bool selected
                required property bool hovered
                readonly property bool lit: selected || hovered
                objectName: "puzzle.scene.label." + index
                x: labelX
                y: labelY
                width: labelWidth
                height: labelHeight

                // a zone: an outline with its heading inside its top, widened (centred) for the heading
                Rectangle {
                    id: zone
                    objectName: "puzzle.scene.label." + label.index + ".zone"
                    width: Math.max(label.width, heading.implicitWidth + 24)
                    height: label.height
                    x: (label.width - width) / 2
                    visible: label.kind === "zone"
                    color: "transparent"
                    radius: Theme.cardRadius
                    border.width: 1
                    border.color: Theme.line2
                }
                Row {
                    id: heading
                    visible: label.kind === "zone"
                    x: zone.x + 12
                    y: 8
                    spacing: 8
                    Text {
                        objectName: "puzzle.scene.label." + label.index + ".heading"
                        text: label.text
                        textFormat: Text.PlainText
                        Accessible.ignored: true
                        color: Theme.muted
                        font.pixelSize: Theme.fontMicro
                        font.weight: Font.Bold
                        font.letterSpacing: 0.5
                    }
                    Text {
                        objectName: "puzzle.scene.label." + label.index + ".detail"
                        text: label.detail
                        textFormat: Text.PlainText
                        Accessible.ignored: true
                        color: Theme.muted
                        font.pixelSize: Theme.fontMicro
                    }
                }

                // a group: a dashed outline around its members, named in its corner
                DashedFrame {
                    objectName: "puzzle.scene.label." + label.index + ".group"
                    anchors.fill: parent
                    visible: label.kind === "group"
                    color: Theme.muted
                }
                Text {
                    visible: label.kind === "group"
                    x: 8
                    y: 5
                    text: label.text
                    textFormat: Text.PlainText
                    Accessible.ignored: true
                    color: Theme.muted
                    font.pixelSize: Theme.fontMicro
                    font.weight: Font.Bold
                }

                // a run or a stack: a bracket under a shape's copies, its name under that
                Item {
                    id: bracket
                    objectName: "puzzle.scene.label." + label.index + ".bracket"
                    anchors.fill: parent
                    visible: label.kind === "run" || label.kind === "stack"
                    readonly property color ink: label.lit ? Theme.accent : Theme.muted
                    Rectangle { x: 0; width: 1.5; height: bracket.height; color: bracket.ink }
                    Rectangle { x: bracket.width - 1.5; width: 1.5; height: bracket.height; color: bracket.ink }
                    Rectangle { y: bracket.height - 1.5; width: bracket.width; height: 1.5; color: bracket.ink }
                }
                Text {
                    id: runName
                    objectName: "puzzle.scene.label." + label.index + ".name"
                    visible: label.kind === "run" || label.kind === "stack"
                    anchors { horizontalCenter: parent.horizontalCenter; top: parent.bottom; topMargin: 3 }
                    /* a stack's name and, under it, its count: a line each,
                     * in the two lines of room the scene keeps under its row
                     * and the width it keeps in its column, at every zoom
                     * (PuzzleLayout::stackNameDp, stackTextDp) */
                    horizontalAlignment: Text.AlignHCenter
                    text: label.text
                    textFormat: Text.PlainText
                    Accessible.ignored: true
                    // WCAG 1.4.3: names in the text colour; the bracket carries the accent
                    color: Theme.text
                    font.pixelSize: Theme.fontMicro
                    font.weight: label.lit ? Font.Bold : Font.DemiBold
                }
                Text {
                    objectName: "puzzle.scene.label." + label.index + ".count"
                    visible: label.kind === "stack"
                    anchors { horizontalCenter: parent.horizontalCenter; top: runName.bottom }
                    horizontalAlignment: Text.AlignHCenter
                    text: label.detail
                    textFormat: Text.PlainText
                    Accessible.ignored: true
                    color: Theme.text
                    font.pixelSize: Theme.fontMicro
                    font.weight: label.lit ? Font.Bold : Font.DemiBold
                }
            }
        }
        Repeater {
            model: App.viewport.sceneObjects
            delegate: Item {
                id: object
                required property int index
                required property string role
                required property string caption
                required property real frameX
                required property real frameY
                required property real frameSize
                required property bool selected
                required property bool hovered
                required property real frameWidth
                required property real frameHeight
                objectName: "puzzle.scene.object." + index
                x: frameX
                y: frameY
                width: frameWidth
                height: frameHeight

                // C18: every copy of the selected piece in a solid frame; of the hovered one, dashed
                Rectangle {
                    objectName: "puzzle.scene.object." + object.index + ".frame"
                    anchors.fill: parent
                    visible: object.selected
                    color: "transparent"
                    radius: Theme.radiusControl
                    border.width: 2
                    border.color: Theme.accent
                }
                DashedFrame {
                    objectName: "puzzle.scene.object." + object.index + ".hoverFrame"
                    anchors.fill: parent
                    visible: object.hovered && !object.selected
                }
                // a goal's name; a piece's copies are named once, under their run
                Text {
                    objectName: "puzzle.scene.object." + object.index + ".caption"
                    visible: object.caption.length > 0
                    anchors { horizontalCenter: parent.horizontalCenter; top: parent.bottom; topMargin: 4 }
                    text: object.caption
                    textFormat: Text.PlainText
                    Accessible.ignored: true
                    color: Theme.text
                    font.pixelSize: Theme.fontMicro
                    font.weight: Font.Bold
                }
            }
        }
        Text {
            objectName: "puzzle.scene.hidden"
            visible: App.viewport.sceneHidden > 0
            anchors { right: parent.right; bottom: parent.bottom; margins: 14 }
            text: qsTr("%1 more copies are not shown").arg(App.viewport.sceneHidden)
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
        }
    }

    // --- Puzzle's view tag ---
    Row { // ⑨
        objectName: "puzzle.viewport.tag"
        visible: root.puzzle && App.puzzle.problem >= 0
        anchors { left: parent.left; top: parent.top; margins: 14 }
        spacing: 8
        Chip {
            anchors.verticalCenter: parent.verticalCenter
            kind: Chip.Header
            text: App.puzzle.problemIdText
            neutral: true
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: text.length > 0
            text: App.puzzle.problemLabel
            textFormat: Text.PlainText
            color: Theme.text
            font.pixelSize: Theme.fontSecondary
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: App.puzzle.resultIdText.length > 0
            text: qsTr("· Result")
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
        }
        Chip {
            anchors.verticalCenter: parent.verticalCenter
            visible: App.puzzle.resultIdText.length > 0
            kind: Chip.Header
            text: App.puzzle.resultIdText
            fill: App.puzzle.resultColor
            textColor: App.puzzle.resultTextColor
        }
    }

    // --- the Solver's view tag (C21) ---
    /* It stays clear of the toolbar. The problem's name elides at a quarter
     * of the view; where the solution's words still do not fit beside the
     * chip they shorten ("Soln 1/100"), then go to a line of their own under
     * the chip, stacked ("Solution" over "1 of 100"); only then does the name
     * give way. Where not even that fits beside the toolbar, the tag goes
     * under it. Without a name, no "·" before the words. */
    Item { // ⑪
        id: solverTag
        objectName: "solver.viewport.tag"
        visible: root.solver && App.solver.problem >= 0
        anchors { left: parent.left; leftMargin: 14; top: parent.top
                  topMargin: solverTag.below ? toolbar.y + toolbar.height + 6 : 14 }
        width: Math.max(tagRow.width, stackedWords.visible ? stackedWords.width : 0)
        height: tagRow.height + (stackedWords.visible ? stackedWords.height + 2 : 0)
        readonly property real spacing: 8
        readonly property bool named: App.solver.problemLabel.length > 0
        readonly property bool tagged: App.solver.tagText.length > 0
        // the width up to the toolbar, or the view's where it hides itself
        readonly property bool toolbarAside: !root.autoHide && toolbar.visible
        readonly property real besideToolbar: solverTag.toolbarAside ? toolbar.x - 8 - 14 : root.width - 28
        // not even the chip over the stacked words fits beside it: under it
        readonly property bool below: solverTag.toolbarAside && solverTag.tagged
            && solverTag.besideToolbar < Math.max(problemChip.width, stackedMeasure.implicitWidth)
        readonly property real room: solverTag.below ? root.width - 28 : solverTag.besideToolbar
        readonly property real nameWanted: solverTag.named ? Math.min(nameMeasure.implicitWidth, root.width * 0.25) + solverTag.spacing : 0
        readonly property real dotWidth: solverTag.named ? dotMeasure.implicitWidth : 0
        // the first form that fits: 0 full and 1 short beside the chip, 2 stacked under it
        readonly property int form: !solverTag.tagged ? 0
            : problemChip.width + solverTag.nameWanted + solverTag.spacing + solverTag.dotWidth
              + longMeasure.implicitWidth <= solverTag.room ? 0
            : problemChip.width + solverTag.nameWanted + solverTag.spacing + solverTag.dotWidth
              + shortMeasure.implicitWidth <= solverTag.room ? 1 : 2
        // what the words take in the chip's row
        readonly property real wordsWidth: !solverTag.tagged || solverTag.form === 2 ? 0
            : solverTag.spacing + solverTag.dotWidth
              + (solverTag.form === 0 ? longMeasure.implicitWidth : shortMeasure.implicitWidth)
        readonly property real nameWidth: !solverTag.named ? 0
            : Math.max(0, Math.min(solverTag.nameWanted - solverTag.spacing,
                                   solverTag.room - problemChip.width - solverTag.wordsWidth - solverTag.spacing))
        readonly property bool nameShown: solverTag.nameWidth >= 24
        readonly property string dot: solverTag.nameShown ? qsTr("· ") : ""

        Row {
            id: tagRow
            spacing: solverTag.spacing
            Chip {
                id: problemChip
                anchors.verticalCenter: parent.verticalCenter
                kind: Chip.Header
                text: App.solver.problemIdText
                fill: Theme.accent
                textColor: Theme.onAccent
            }
            Text {
                objectName: "solver.viewport.tag.name"
                anchors.verticalCenter: parent.verticalCenter
                visible: solverTag.nameShown
                width: solverTag.nameWidth
                elide: Text.ElideRight
                text: App.solver.problemLabel
                textFormat: Text.PlainText
                color: Theme.text
                font.pixelSize: Theme.fontSecondary
            }
            Text {
                objectName: "solver.viewport.tag.solution"
                anchors.verticalCenter: parent.verticalCenter
                visible: solverTag.tagged && solverTag.form < 2
                text: solverTag.dot + (solverTag.form === 0 ? App.solver.tagText : App.solver.tagShortText)
                textFormat: Text.PlainText
                color: Theme.muted
                font.pixelSize: Theme.fontSecondary
            }
        }
        Text {
            id: stackedWords
            objectName: "solver.viewport.tag.stacked"
            anchors { left: parent.left; top: tagRow.bottom; topMargin: 2 }
            visible: solverTag.tagged && solverTag.form === 2
            text: App.solver.tagStackedText
            textFormat: Text.PlainText
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
        }
    }
    // the forms measured, and the "·"
    Text {
        id: dotMeasure
        visible: false
        text: qsTr("· ")
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSecondary
    }
    Text {
        id: nameMeasure
        visible: false
        text: App.solver.problemLabel
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSecondary
    }
    Text {
        id: longMeasure
        visible: false
        text: App.solver.tagText
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSecondary
    }
    Text {
        id: shortMeasure
        visible: false
        text: App.solver.tagShortText
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSecondary
    }
    Text {
        id: stackedMeasure
        visible: false
        text: App.solver.tagStackedText
        textFormat: Text.PlainText
        font.pixelSize: Theme.fontSecondary
    }

    // --- view tag (top left) ---
    Row { // ②
        objectName: "entities.viewport.tag"
        visible: root.entities && !root.focus2d && App.viewport.hasShape
        anchors { left: parent.left; top: parent.top; margins: 14 }
        spacing: 8
        Rectangle {
            width: Math.max(28, tagId.implicitWidth + 10)
            height: 22
            radius: Theme.radiusChip
            color: App.viewport.shapeColor
            Text {
                id: tagId
                anchors.centerIn: parent
                text: App.viewport.shapeId
                color: App.viewport.shapeTextColor
                font.pixelSize: Theme.fontMicro
                font.weight: Font.Bold
            }
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: App.viewport.shapeLabel
            textFormat: Text.PlainText
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
        }
    }

    // --- floating toolbar (top centre) ---
    Rectangle { // ③
        id: toolbar
        objectName: "entities.viewport.toolbar"
        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        width: buttons.implicitWidth + 6
        height: buttons.implicitHeight + 6
        radius: 10
        color: Theme.panel
        border.color: Theme.line
        // hidden: faded out and up 10 dp (density.md section 3)
        opacity: root.toolbarShown ? 1 : 0
        transform: Translate {
            y: root.toolbarShown ? 0 : -10
            Behavior on y { NumberAnimation { duration: Theme.toolbarFade; easing.type: Easing.OutCubic } }
        }
        Behavior on opacity { NumberAnimation { duration: Theme.toolbarFade; easing.type: Easing.OutCubic } }
        HoverHandler { id: toolbarHover }
        /* the view's top it covers, kept free by the Puzzle scene; none
         * where it hides itself (Minimal) */
        Binding {
            target: App.viewport
            property: "topInset"
            value: root.autoHide || !toolbar.visible ? 0 : toolbar.y + toolbar.height + 4
        }
        // Esc lets go of it (Minimal), before the window's Esc ladder
        Keys.onShortcutOverride: (event) => { if (root.autoHide && event.key === Qt.Key_Escape) event.accepted = true }
        Keys.onEscapePressed: (event) => {
            if (root.autoHide) {
                toolbar.focus = false             // let it hide
                event.accepted = true
            } else {
                event.accepted = false
            }
        }

        /* One roving Tab stop (overview/04 section 5): <- / -> move between
         * the shown buttons, Enter or Space presses the one ringed; the
         * buttons take no focus themselves */
        activeFocusOnTab: true
        property int current: 0
        function shown(): list<Item> {
            const out = []
            for (let i = 0; i < buttons.children.length; i++) {
                const b = buttons.children[i]
                if (b.toolbarButton === true && b.visible)
                    out.push(b)
            }
            return out
        }
        function ringed(b: Item): bool {
            const list = shown()
            return toolbar.activeFocus && App.keyboardCues.navigating && list[Math.min(current, list.length - 1)] === b
        }
        Keys.onLeftPressed: current = Math.max(0, Math.min(current, shown().length - 1) - 1)
        Keys.onRightPressed: current = Math.min(shown().length - 1, current + 1)
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                const list = shown()
                list[Math.min(current, list.length - 1)].clicked()
                event.accepted = true
            }
        }
        Accessible.role: Accessible.ToolBar
        Accessible.name: qsTr("3D view toolbar")

        component Separator: Rectangle {
            width: 1
            height: root.compact ? 20 : 28
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            color: Theme.line
        }

        Row {
            id: buttons
            anchors.centerIn: parent
            spacing: 2

            ToolbarButton {
                objectName: "entities.viewport.toolbar.orbit"
                focusPolicy: Qt.NoFocus
                ring: toolbar.ringed(this)
                toggle: true
                iconName: "orbit"
                caption: qsTr("Orbit")
                tip: qsTr("Orbit: drag to rotate the view (O)")
                compact: root.compact
                on: App.viewport.navMode === "orbit"
                onClicked: App.viewport.navMode = "orbit"
            }
            ToolbarButton {
                objectName: "entities.viewport.toolbar.pan"
                focusPolicy: Qt.NoFocus
                ring: toolbar.ringed(this)
                toggle: true
                iconName: "pan"
                caption: qsTr("Pan")
                tip: qsTr("Pan: drag to move the view (P)")
                compact: root.compact
                on: App.viewport.navMode === "pan"
                onClicked: App.viewport.navMode = "pan"
            }
            Separator { visible: root.entities }
            ToolbarButton {
                objectName: "entities.viewport.toolbar.edit"
                focusPolicy: Qt.NoFocus
                ring: toolbar.ringed(this)
                visible: root.entities
                readonly property var toolNames: [qsTr("Fixed"), qsTr("Variable"), qsTr("Erase"), qsTr("Paint")]
                readonly property string toolName: toolNames[App.editor.toolInEffect]
                readonly property int toolNo: App.editor.toolInEffect + 1
                toggle: true
                // the cursor's own drawing, its badge or drop in the drawing colour
                // (Default: the theme's contrast), as the 3D cursor is (C06); the
                // eraser's and the bucket's lines in the button's tint, as its
                // other icons. No number badge (product decision 2026-11-04):
                // the drawing names the tool, the tooltip its number.
                glyphSource: "image://editglyph/" + App.editor.toolInEffect
                             + "?color=" + (App.colours.drawColour > 0 ? App.colours.drawRgb.toString().replace("#", "").slice(-6) : "")
                             + "&dark=" + (Theme.dark ? 1 : 0)
                             + "&ink=" + tint.toString().replace("#", "").slice(-6)
                caption: qsTr("Edit")
                // C06 Edit button: on in Edit mode; override while a quick tool is held
                on: App.editor.editMode
                override: App.editor.quickHeld3d
                tip: override ? qsTr("Quick tool — %1 (%2).").arg(toolName).arg(toolNo)
                   : App.editor.editMode ? qsTr("Click edits with the active tool. Press E to leave edit mode.")
                   : qsTr("3D edit mode — %1 (%2). Press E to turn edit mode on; or hold Shift/%3/%4 while clicking.")
                         .arg(toolName).arg(toolNo).arg(App.commands.variableKeyName).arg(App.commands.eraseKeyName)
                compact: root.compact
                onClicked: App.editor.toggleEditMode()
            }
            Separator {}
            ToolbarButton {
                id: displayButton
                objectName: "entities.viewport.toolbar.display"
                focusPolicy: Qt.NoFocus
                ring: toolbar.ringed(this)
                toggle: true
                iconName: "eye"
                caption: qsTr("Display")
                tip: qsTr("Display options")
                compact: root.compact
                on: displayMenu.visible
                onClicked: displayMenu.visible ? displayMenu.close() : displayMenu.open()

                DisplayMenu { // ⑤
                    id: displayMenu
                    y: displayButton.height + 8
                    x: displayButton.width / 2 - width / 2
                }
            }
            Separator {}
            ToolbarButton {
                objectName: "entities.viewport.toolbar.focus"
                focusPolicy: Qt.NoFocus
                ring: toolbar.ringed(this)
                toggle: true
                iconName: App.layout.focus === LayoutController.Focus3d ? "unfocus" : "focus"
                caption: App.layout.focus === LayoutController.Focus3d ? qsTr("Exit") : qsTr("Focus")
                tip: qsTr("Focus the 3D view (Ctrl+Shift+F, Esc to exit)")
                compact: root.compact
                on: App.layout.focus === LayoutController.Focus3d
                onClicked: App.layout.toggleFocus3d()
            }
        }
    }

    Rectangle { // ⑧
        objectName: "entities.viewport.toolbar.handle"
        anchors { top: parent.top; topMargin: 4; horizontalCenter: parent.horizontalCenter }
        width: 40
        height: 4
        radius: 2
        color: Theme.muted
        opacity: root.toolbarShown ? 0 : 0.45
        visible: root.autoHide
        Behavior on opacity { NumberAnimation { duration: Theme.toolbarFade } }
    }

    VoxelViewport { // ①
        id: canvas
        objectName: "entities.viewport.surface"
        anchors.fill: parent
        // after the toolbar in Tab order (the spec's: toolbar, then canvas), drawn below everything
        z: -1
        controller: App.viewport
        // to assistive tech: what it shows, and the gestures the hint line (hidden
        // in Minimal and Focus 2D) explains
        Accessible.role: Accessible.Graphic
        Accessible.name: App.layout.workspace === LayoutController.Puzzle && App.puzzle.sceneName.length > 0
                         ? qsTr("3D view of %1").arg(App.puzzle.sceneName)
                         : root.solver ? (App.solver.tagText.length > 0 ? qsTr("3D view of %1 %2").arg(App.solver.problemIdText).arg(App.solver.tagText) : qsTr("3D view"))
                         : App.viewport.hasShape ? qsTr("3D view of %1 %2").arg(App.viewport.shapeId).arg(App.viewport.shapeLabel) : qsTr("3D view")
        Accessible.description: App.viewport.navMode === "orbit"
                                ? qsTr("Drag to orbit, Shift-drag or middle-drag to pan, wheel to zoom. With the view focused: arrows orbit, Shift+arrows pan, + and − zoom. O orbit mode, P pan mode, Home home view, F fit.")
                                : qsTr("Drag to pan, Shift-drag to orbit, middle-drag to pan, wheel to zoom. With the view focused: arrows orbit, Shift+arrows pan, + and − zoom. O orbit mode, P pan mode, Home home view, F fit.")
        // Tab reaches it (a click does not take the focus: C20); its keys are
        // the command table's viewport scope (Help ▸ Keyboard shortcuts)
        tabStop: true
        Keys.onShortcutOverride: (event) => {
            if (App.commands.keyInScope("viewport", event.key, event.modifiers) !== "")
                event.accepted = true
        }
        Keys.onPressed: (event) => {
            const key = App.commands.keyInScope("viewport", event.key, event.modifiers)
            if (key !== "") {
                App.commands.trigger(key)
                event.accepted = true
            }
        }
    }

    // the keyboard's focus on the canvas: a ring on the card's edge
    Rectangle {
        objectName: "entities.viewport.focusRing"
        anchors.fill: parent
        visible: canvas.activeFocus
        color: "transparent"
        radius: root.radius
        border.width: 2
        border.color: Theme.accent
        z: 10
    }

    // --- view cube (top right, C13 placement) ---
    ViewCubeItem { // ④
        id: cube
        objectName: "entities.viewport.cube"
        controller: App.viewport
        // the design's 156 x 170 plus room for the axis labels at the left
        // and bottom (ViewCube::kPadLeft / kPadBottom)
        width: implicitWidth
        height: implicitHeight
        // the visible content 16 dp from the top and right edges; below the
        // toolbar when the card is narrower than 640 dp
        x: root.width - width - 2
        y: root.width < 640 ? 76 : -11
        visible: App.viewport.showViewCube && !root.focus2d
    }

    // --- hint (bottom left) ---
    Column { // ⑥
        id: hint
        objectName: "entities.viewport.hint"
        /* it steps aside where the drawn content reaches it -- zoomed in,
         * panned over it, or a scene that fills the view -- and comes back
         * when the content leaves (user feedback 2026-11-28). By its opacity
         * only: hidden, a positioner is not laid out again, and kept the
         * size of the workspace before, which moved the player once the hint
         * first showed (user feedback 2026-12-13). Faded out, assistive tech
         * does not read it (the view's description says the gestures). */
        visible: !root.focus2d && !Theme.minimal
        opacity: App.viewport.hintCovered ? 0 : 1
        Behavior on opacity { NumberAnimation { duration: Theme.reducedMotion ? 0 : 150 } }
        anchors { left: parent.left; bottom: parent.bottom; margins: 14 }
        spacing: 3
        // where it is, for the view to say whether content reaches it
        Binding {
            target: App.viewport
            property: "hintRect"
            value: Qt.rect(hint.x, hint.y, hint.width, hint.height)
        }

        /* Each pair reads "key + gesture" then what it does, pairs apart by a
         * dot (user feedback 2026-10-28: C06's "Shift click 1 fixed" read as a
         * riddle). All of it muted, the effect told by its weight: quiet
         * beside the scene (user feedback 2026-11-28) */
        component HintText: Text {
            property bool effect: false
            Accessible.ignored: App.viewport.hintCovered
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            color: Theme.muted
            font.pixelSize: Theme.fontMicro
            font.weight: effect ? Font.DemiBold : Font.Normal
        }
        component Dot: HintText { text: "  ·  " }
        component HintKey: KeyBadge { silent: App.viewport.hintCovered }
        // one pair, with the dot after it: kept together where a line breaks
        component Pair: Row { spacing: 4 }
        // the pairs in one line, or in more where the view is too narrow (#240)
        component HintLine: Flow {
            id: line
            spacing: 4
            readonly property real wanted: {
                let w = 0
                for (let i = 0; i < line.children.length; i++)
                    w += (i > 0 ? line.spacing : 0) + line.children[i].implicitWidth
                return Math.ceil(w)
            }
            width: Math.min(wanted, root.width - 28)
        }

        // line 1, fixed: the quick tools (Entities)
        HintLine {
            objectName: "entities.viewport.hint.tools"
            visible: root.entities
            Pair {
                HintKey { text: "Shift" }
                HintText { text: qsTr("+click") }
                HintText { effect: true; text: qsTr("fixed voxel") }
                Dot {}
            }
            Pair {
                HintKey { text: App.commands.variableKeyName }
                HintText { text: qsTr("+click") }
                HintText { effect: true; text: qsTr("variable voxel") }
                Dot {}
            }
            Pair {
                HintKey { text: App.commands.eraseKeyName }
                HintText { text: qsTr("+click") }
                HintText { effect: true; text: qsTr("erase") }
            }
        }
        // line 1 in Puzzle (C18)
        HintLine {
            objectName: "puzzle.viewport.hint"
            visible: root.puzzle
            Pair {
                HintText { text: qsTr("Click a piece") }
                HintText { effect: true; text: qsTr("select it") }
                Dot {}
            }
            Pair {
                HintText { text: qsTr("Click empty space") }
                HintText { effect: true; text: qsTr("deselect") }
                Dot {}
            }
            Pair {
                HintText { text: qsTr("Drag") }
                HintText { effect: true; text: qsTr("rotate every piece in place") }
            }
        }
        // line 1 in the Solver: a look inside the assembly
        HintLine {
            objectName: "solver.viewport.hint"
            visible: root.solver && App.solver.selectedRow >= 0
            Pair {
                HintKey { text: "Shift" }
                HintText { text: qsTr("+click a piece") }
                HintText { effect: true; text: qsTr("hide it") }
            }
        }
        // line 2 follows the navigation mode: what a plain drag does first
        HintLine {
            id: navigationHint
            objectName: "entities.viewport.hint.navigation"
            readonly property bool orbit: App.viewport.navMode === "orbit"
            Pair {
                HintText { text: navigationHint.orbit ? qsTr("Drag") : qsTr("Drag or middle-drag") }
                HintText { effect: true; text: navigationHint.orbit ? qsTr("orbit") : qsTr("pan") }
                Dot {}
            }
            Pair {
                HintKey { text: "Shift" }
                HintText { text: navigationHint.orbit ? qsTr("+drag or middle-drag") : qsTr("+drag") }
                HintText { effect: true; text: navigationHint.orbit ? qsTr("pan") : qsTr("orbit") }
                Dot {}
            }
            Pair {
                HintText { text: qsTr("Wheel") }
                HintText { effect: true; text: qsTr("zoom") }
            }
        }
    }

    // --- the Solver's player (bottom centre) ---
    SolverPlayer { // ⑫
        id: player
        visible: root.solver && App.solver.selectedRow >= 0
        width: Math.min(Theme.playerWidth, root.width - 28)
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        /* above the hint where the two would meet, else level with it: where
         * the hint has its place, shown or faded out -- the player stays put
         * while the hint fades (user feedback 2026-12-13) */
        readonly property bool meetsHint: hint.visible && (root.width - player.width) / 2 < hint.x + hint.width + 8
        anchors.bottomMargin: player.meetsHint ? 14 + hint.height + 8 : 14
        onFocusAway: (hidden) => root.solverFocusAway(hidden)
    }

    // --- empty states ---
    Text { // ⑦
        objectName: "entities.viewport.empty"
        anchors.centerIn: parent
        visible: text.length > 0
        text: root.puzzle ? (App.puzzle.problem < 0 ? (Theme.minimal ? qsTr("No problem yet — click + in Problems") : qsTr("No problem yet — click + New in Problems"))
                             : App.viewport.sceneObjects.count === 0 ? qsTr("Choose a result and add pieces") : "")
             : root.solver ? App.solver.sceneMessage
             : !App.viewport.hasShape ? qsTr("No shape — open a puzzle or add a shape")
             : !App.viewport.emptyShape ? ""
             : App.viewport.editorVisible && App.viewport.displayLayerSlab
               ? qsTr("Empty shape — draw in the Voxel editor, or Shift-click the highlighted layer here")
             : qsTr("Empty shape — Shift-click here (or press E, then click) to place the first voxel at the origin")
        color: Theme.muted
        font.pixelSize: Theme.fontSecondary
    }
}

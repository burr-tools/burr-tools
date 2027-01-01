import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// C06 Display menu: Show, Projection, Voxel colour, Outlines. It stays open while
// options are toggled; every option persists. The layer slab and dimming
// rows need the voxel editor on screen and are disabled without it.
//
// Wireframe (each number marks its code below):
//
//   ┌─────────────────────────────┐
//   │ ① SHOW                      │   Entities only
//   │   ✓ Axes                    │
//   │   ✓ Grid boundary           │
//   │     Active layer slab       │   these two need the
//   │     Dim other layers        │   Voxel editor shown
//   ├─────────────────────────────┤
//   │ ④ WIREFRAME PIECES          │   Solver only (C21)
//   │   ✓ Show through solid pieces│
//   ├─────────────────────────────┤
//   │ ② PROJECTION                │
//   │   ✓ Perspective             │
//   │     Orthographic            │
//   ├─────────────────────────────┤
//   │ ③ VOXEL COLOUR              │
//   │   ✓ Piece colour            │
//   │     Voxel colour            │
//   ├─────────────────────────────┤
//   │ ⑤ OUTLINES                  │   Flat voxel style only
//   │     Real edges only         │
//   └─────────────────────────────┘
Popup {
    id: root
    objectName: "entities.viewport.display.menu"
    padding: 6
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    // only Entities has the Show items (C18, C21)
    property bool showItems: App.layout.workspace === LayoutController.Entities
    // the Solver's wireframe pieces (C21)
    property bool wireItems: App.layout.workspace === LayoutController.Solver

    // the flat voxel style's outlines; the other styles draw none
    property bool outlineItems: App.settings.voxelStyle === "flat"

    onAboutToShow: if (parent && parent.ApplicationWindow.window) parent.ApplicationWindow.window.openPopups++
    onAboutToHide: if (parent && parent.ApplicationWindow.window) parent.ApplicationWindow.window.openPopups--

    /* Keyboard: the menu takes focus when it opens (so Esc closes it) with
     * its first usable row focused; Up / Down move between the rows; closing
     * hands focus back to the Display button. */
    focus: true
    function rows(): list<Item> {
        const out = []
        const kids = root.contentItem.children     // (an id on the content item breaks its layout)
        for (let i = 0; i < kids.length; i++) {
            const c = kids[i] as CheckRow
            if (c !== null && c.visible && c.enabled)
                out.push(c)
        }
        return out
    }
    function step(by: int) {
        const r = rows()
        if (r.length === 0)
            return
        let i = r.findIndex(c => c.activeFocus)
        i = i < 0 ? 0 : (i + by + r.length) % r.length
        r[i].forceActiveFocus(Qt.TabFocusReason)
    }
    onOpened: step(0)
    onClosed: if (parent) (parent as Item).forceActiveFocus()

    background: Rectangle {
        color: Theme.panel
        border.color: Theme.line2
        radius: Theme.radiusPopup
    }

    component Section: Text {
        leftPadding: 10
        topPadding: 6
        bottomPadding: 4
        color: Theme.muted
        font.pixelSize: Theme.fontMicro
        font.weight: Font.DemiBold
        font.letterSpacing: 0.5
    }
    component Divider: Rectangle {
        width: parent ? parent.width : 0
        height: 1
        color: Theme.line
    }

    contentItem: Column {
        Accessible.role: Accessible.PopupMenu
        Accessible.name: qsTr("Display options")
        Keys.onUpPressed: root.step(-1)
        Keys.onDownPressed: root.step(1)
        spacing: 0
        width: 240

        Section { visible: root.showItems; text: qsTr("SHOW") } // ①
        CheckRow {
            objectName: "entities.viewport.display.axes"
            visible: root.showItems
            width: parent.width
            text: qsTr("Axes")
            selected: App.viewport.displayAxes
            onClicked: App.viewport.displayAxes = !App.viewport.displayAxes
        }
        CheckRow {
            objectName: "entities.viewport.display.bounds"
            visible: root.showItems
            width: parent.width
            text: qsTr("Grid boundary")
            selected: App.viewport.displayBounds
            onClicked: App.viewport.displayBounds = !App.viewport.displayBounds
        }
        CheckRow {
            objectName: "entities.viewport.display.layer"
            visible: root.showItems
            width: parent.width
            text: qsTr("Active layer slab")
            selected: App.viewport.displayLayerSlab
            enabled: App.viewport.editorVisible
            hint: enabled ? "" : qsTr("needs Voxel editor")
            onClicked: App.viewport.displayLayerSlab = !App.viewport.displayLayerSlab
        }
        CheckRow {
            objectName: "entities.viewport.display.dim"
            visible: root.showItems
            width: parent.width
            text: qsTr("Dim other layers")
            selected: App.viewport.displayDimOtherLayers
            enabled: App.viewport.editorVisible
            hint: enabled ? "" : qsTr("needs Voxel editor")
            onClicked: App.viewport.displayDimOtherLayers = !App.viewport.displayDimOtherLayers
        }
        Divider { visible: root.showItems }

        Section { visible: root.wireItems; text: qsTr("WIREFRAME PIECES") } // ④
        CheckRow {
            objectName: "solver.viewport.display.xray"
            visible: root.wireItems
            width: parent.width
            text: qsTr("Show through solid pieces")
            selected: App.solver.xray
            onClicked: App.solver.xray = !App.solver.xray
        }
        Divider { visible: root.wireItems }

        Section { text: qsTr("PROJECTION") } // ②
        CheckRow {
            objectName: "entities.viewport.display.persp"
            radio: true
            width: parent.width
            text: qsTr("Perspective")
            selected: App.viewport.projection === "perspective"
            onClicked: App.viewport.projection = "perspective"
        }
        CheckRow {
            objectName: "entities.viewport.display.ortho"
            radio: true
            width: parent.width
            text: qsTr("Orthographic")
            selected: App.viewport.projection === "orthographic"
            onClicked: App.viewport.projection = "orthographic"
        }
        Divider {}

        Section { text: qsTr("VOXEL COLOUR") } // ③
        CheckRow {
            objectName: "entities.viewport.display.colourPiece"
            radio: true
            width: parent.width
            text: qsTr("Piece colour")
            selected: App.viewport.colourView === "piece"
            onClicked: App.viewport.colourView = "piece"
        }
        CheckRow {
            objectName: "entities.viewport.display.colourVoxel"
            radio: true
            width: parent.width
            text: qsTr("Voxel colour")
            selected: App.viewport.colourView === "voxel"
            onClicked: App.viewport.colourView = "voxel"
        }
        Divider { visible: root.outlineItems }

        Section { visible: root.outlineItems; text: qsTr("OUTLINES") } // ⑤
        CheckRow {
            objectName: "entities.viewport.display.edgesOnly"
            visible: root.outlineItems
            width: parent.width
            text: qsTr("Real edges only")
            selected: App.settings.edgesOnly
            onClicked: App.settings.edgesOnly = !App.settings.edgesOnly
        }
    }
}

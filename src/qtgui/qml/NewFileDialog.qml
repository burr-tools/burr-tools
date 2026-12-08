pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BurrTools.Ui

// File ▸ New: the one-time voxel type choice (C14). Driven by
// App.document.newFileGridTypes (gridType_c::offeredForNewPuzzles()), Brick
// preselected. The type is fixed for the life of the file.
//
// Wireframe (each number marks its code below):
//
//   ┌ New puzzle — select the voxel type ─────────────────────┐
//   │ ① ┌─────────────────────────┐                           │
//   │   │ (•) Brick               │   ( ) Triangular Prism    │   a RadioCard per offered grid
//   │   │     Cubes. The classic..│       Triangular prisms.. │
//   │   └─────────────────────────┘                           │
//   │     ( ) Spheres ...             ( ) ...                 │
//   │ ③ Sectors [6]  Rings [2]                                │   for the cylinder only
//   │   Radii   [1, 2, 3            ]                         │
//   ├─────────────────────────────────────────────────────────┤
//   │ ②                                    [Cancel] [Create]  │
//   └─────────────────────────────────────────────────────────┘
BtDialog {
    id: root
    objectName: "shell.newfile.dialog"
    defaultButton: okButton
    title: qsTr("New puzzle — select the voxel type")
    width: 760

    property int selectedType: 0

    // the cylinder's settings, and why they can not be used
    readonly property bool cylinder: selectedKey === "cylinder"
    property string selectedKey
    property int sectors: 6
    readonly property string problem: cylinder ? App.document.cylinderProblem(sectors, radii.text) : ""

    function choose(type: var): void { selectedType = type.id; selectedKey = type.key }

    onAboutToShow: {
        selectedType = 0
        selectedKey = ""
        sectors = 6
        radii.text = "1, 2, 3"
    }
    onRejected: App.document.cancelFlow()
    onAccepted: {
        if (cylinder)
            App.document.newCylinder(sectors, radii.text)
        else
            App.document.newDocument(selectedType)
    }

    contentItem: ColumnLayout {
        spacing: 8
        GridLayout { // ① in two columns, so that the smallest window holds it
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 8
            rowSpacing: 8
            uniformCellWidths: true
            Repeater {
                model: App.document.newFileGridTypes
                delegate: RadioCard {
                    required property var modelData
                    objectName: "shell.newfile.type." + modelData.key
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    text: modelData.name
                    description: modelData.desc
                    selected: root.selectedType === modelData.id
                    onClicked: root.choose(modelData)
                    onDoubleClicked: { root.choose(modelData); if (root.problem === "") root.accept() }
                }
            }
        }
        GridLayout { // ③
            objectName: "shell.newfile.cylinder"
            visible: root.cylinder
            Layout.fillWidth: true
            Layout.leftMargin: 12
            columns: 4
            columnSpacing: 10
            rowSpacing: 8

            Stepper {
                objectName: "shell.newfile.sectors"
                Layout.columnSpan: 2
                axis: qsTr("Sectors")
                value: root.sectors
                from: 2
                to: 96
                onCommitted: (v) => root.sectors = v
            }
            Stepper {
                objectName: "shell.newfile.rings"
                Layout.columnSpan: 2
                axis: qsTr("Rings")
                value: Math.max(1, App.document.ringsOf(radii.text))
                from: 1
                to: 16
                onCommitted: (v) => radii.text = App.document.radiiWithRings(radii.text, v)
            }
            Text { objectName: "shell.newfile.radiiLabel"; text: qsTr("Radii"); color: Theme.text; font.pixelSize: Theme.fontBody }
            DecimalField {
                id: radii
                objectName: "shell.newfile.radii"
                Layout.columnSpan: 3
                Layout.fillWidth: true
                validator: null
                inputMethodHints: Qt.ImhNone
                text: "1, 2, 3"
                Accessible.name: qsTr("Radii")
            }
            Text {
                objectName: "shell.newfile.problem"
                Layout.columnSpan: 4
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: root.problem !== "" ? root.problem
                                          : qsTr("From the inside of the first ring to the outside of the last, in layer heights, with a decimal point (1.5, not 1,5). 0 fills the middle.")
                color: root.problem !== "" ? Theme.danger : Theme.muted
                font.pixelSize: Theme.fontSecondary
            }
        }
    }

    footer: Item { // ②
        implicitHeight: 60
        Row {
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            spacing: 8
            BtButton { objectName: "shell.newfile.cancel"; text: qsTr("Cancel"); onClicked: root.reject() }
            BtButton { id: okButton; objectName: "shell.newfile.ok"; text: qsTr("Create"); primary: true; enabled: root.problem === ""; onClicked: root.accept() }
        }
    }
}

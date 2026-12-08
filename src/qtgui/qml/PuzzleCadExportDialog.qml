pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import BurrTools.Ui

// Export ▸ puzzlecad (legacy puzzleCadExport_c): piece selection, puzzlecad
// parameters (scale, optional inset/bevel with rotation-model defaults,
// auto-layout, unit beveled, detached joints), and an OS save dialog.
//
// Wireframe (each number marks its code below):
//
//   ┌ Export puzzlecad ───────────────────────────────────────┐
//   │ PIECES                                                  │
//   │ ① Mode       [ Problem pieces                     v ]   │
//   │   Problem    [ P1: ...                            v ]   │
//   │   [x] Include duplicate pieces                          │
//   │ PARAMETERS                                              │
//   │ ② Scale (mm) [ 17     ]  [x] Auto                       │
//   │   Inset (mm) [        ]                                 │
//   │   Bevel (mm) [        ]                                 │
//   │ ③ Rotation model defaults: inset ...                    │
//   │ ④ [x] Auto layout ($auto_layout)                        │
//   │   [ ] Unit beveled ($unit_beveled)                      │
//   │   [ ] Detached joints ($detached_joints)                │
//   ├─────────────────────────────────────────────────────────┤
//   │ ⑤                                 [Cancel] [Export…]    │
//   └─────────────────────────────────────────────────────────┘
//   ⑥ the OS save dialog & error message
BtDialog {
    id: root
    objectName: "export.puzzlecad.dialog"
    defaultButton: okButton
    title: qsTr("Export puzzlecad")
    width: 460
    closePolicy: Popup.CloseOnEscape

    readonly property PuzzleCadExportController exporter: App.puzzleCad
    property string errorText: ""

    onAboutToShow: exporter.begin()
    onClosed: exporter.end()

    component SectionTitle: Text {
        Layout.fillWidth: true
        Layout.topMargin: 6
        color: Theme.muted
        font.pixelSize: Theme.fontMicro
        font.weight: Font.Bold
        font.capitalization: Font.AllUppercase
    }

    contentItem: ColumnLayout {
        spacing: 8

        SectionTitle { text: qsTr("Pieces"); Layout.topMargin: 0 }

        GridLayout { // ①
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 12
            rowSpacing: 8

            Text {
                text: qsTr("Selection")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            Dropdown {
                id: modeDropdown
                objectName: "export.puzzlecad.mode"
                Layout.fillWidth: true
                model: [
                    qsTr("Problem pieces"),
                    qsTr("All non-result shapes"),
                    qsTr("All shapes"),
                    qsTr("Single shape")
                ]
                currentIndex: root.exporter.selectionMode
                onActivated: (index) => { root.exporter.selectionMode = index }
            }

            Text {
                visible: root.exporter.selectionMode === 0 && root.exporter.hasProblems
                text: qsTr("Problem")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            Dropdown {
                id: problemDropdown
                objectName: "export.puzzlecad.problem"
                visible: root.exporter.selectionMode === 0 && root.exporter.hasProblems
                Layout.fillWidth: true
                model: root.exporter.problemLabels
                currentIndex: root.exporter.problemIndex
                onActivated: (index) => { root.exporter.problemIndex = index }
            }

            Text {
                visible: root.exporter.selectionMode === 3
                text: qsTr("Shape")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            Dropdown {
                id: shapeDropdown
                objectName: "export.puzzlecad.shape"
                visible: root.exporter.selectionMode === 3
                Layout.fillWidth: true
                model: root.exporter.shapeLabels
                currentIndex: root.exporter.shapeIndex
                onActivated: (index) => { root.exporter.shapeIndex = index }
            }
        }

        BtCheckBox {
            objectName: "export.puzzlecad.duplicates"
            visible: root.exporter.selectionMode === 0 && root.exporter.hasProblems
            text: qsTr("Include duplicate pieces")
            selected: root.exporter.includeDuplicates
            onClicked: root.exporter.includeDuplicates = !root.exporter.includeDuplicates
        }

        SectionTitle { text: qsTr("Parameters") }

        GridLayout { // ②
            Layout.fillWidth: true
            columns: 3
            columnSpacing: 12
            rowSpacing: 8

            Text {
                text: qsTr("Scale (mm)")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            DecimalField {
                objectName: "export.puzzlecad.scale"
                Layout.fillWidth: true
                allowNegative: false
                enabled: !root.exporter.autoScale
                text: root.exporter.scale.toString()
                onCommitted: (value) => { root.exporter.scale = value }
            }
            BtCheckBox {
                objectName: "export.puzzlecad.autoScale"
                text: qsTr("Auto")
                selected: root.exporter.autoScale
                onClicked: root.exporter.autoScale = !root.exporter.autoScale
            }

            Text {
                text: qsTr("Inset (mm)")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            TextField {
                id: insetField
                objectName: "export.puzzlecad.inset"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                implicitHeight: 30
                leftPadding: 10
                rightPadding: 10
                verticalAlignment: TextInput.AlignVCenter
                color: Theme.text
                placeholderTextColor: Theme.muted
                font.pixelSize: Theme.fontBody
                placeholderText: qsTr("Default")
                text: root.exporter.insetText
                onTextEdited: root.exporter.insetText = text
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: Theme.panel
                    border.width: insetField.activeFocus ? 2 : 1
                    border.color: insetField.activeFocus ? Theme.accent : Theme.line2
                }
            }

            Text {
                text: qsTr("Bevel (mm)")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            TextField {
                id: bevelField
                objectName: "export.puzzlecad.bevel"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                implicitHeight: 30
                leftPadding: 10
                rightPadding: 10
                verticalAlignment: TextInput.AlignVCenter
                color: Theme.text
                placeholderTextColor: Theme.muted
                font.pixelSize: Theme.fontBody
                placeholderText: qsTr("Default")
                text: root.exporter.bevelText
                onTextEdited: root.exporter.bevelText = text
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: Theme.panel
                    border.width: bevelField.activeFocus ? 2 : 1
                    border.color: bevelField.activeFocus ? Theme.accent : Theme.line2
                }
            }
        }

        Text { // ③
            objectName: "export.puzzlecad.modelNote"
            visible: root.exporter.modelNote.length > 0
            Layout.fillWidth: true
            text: root.exporter.modelNote
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
            wrapMode: Text.WordWrap
        }

        ColumnLayout { // ④
            Layout.fillWidth: true
            spacing: 4

            BtCheckBox {
                objectName: "export.puzzlecad.autoLayout"
                text: qsTr("Auto layout ($auto_layout)")
                enabled: !root.exporter.isRhombic
                selected: root.exporter.autoLayout
                onClicked: root.exporter.autoLayout = !root.exporter.autoLayout
            }
            BtCheckBox {
                objectName: "export.puzzlecad.unitBeveled"
                text: qsTr("Unit beveled ($unit_beveled)")
                selected: root.exporter.unitBeveled
                onClicked: root.exporter.unitBeveled = !root.exporter.unitBeveled
            }
            BtCheckBox {
                objectName: "export.puzzlecad.detachedJoints"
                text: qsTr("Detached joints ($detached_joints)")
                selected: root.exporter.detachedJoints
                onClicked: root.exporter.detachedJoints = !root.exporter.detachedJoints
            }
        }
    }

    footer: Item { // ⑤
        implicitHeight: 60
        Row {
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            spacing: 8
            BtButton { objectName: "export.puzzlecad.cancel"; text: qsTr("Cancel"); onClicked: root.reject() }
            BtButton {
                id: okButton
                objectName: "export.puzzlecad.export"
                text: qsTr("Export…")
                primary: true
                onClicked: {
                    saveDialog.currentFolder = root.exporter.folder
                    saveDialog.selectedFile = root.exporter.folder + "/" + root.exporter.suggestedName
                    saveDialog.open()
                }
            }
        }
    }

    Connections {
        target: root.exporter
        // picking a row writes currentIndex, which ends its binding
        function onStateChanged() {
            modeDropdown.currentIndex = root.exporter.selectionMode
            problemDropdown.currentIndex = root.exporter.problemIndex
            shapeDropdown.currentIndex = root.exporter.shapeIndex
        }
        function onExported(fileName: string) {
            App.status.flash(qsTr("Exported %1").arg(fileName))
            root.close()
        }
        function onFailed(message: string) {
            root.errorText = message
            failure.open()
        }
    }

    FileDialog { // ⑥
        id: saveDialog
        title: qsTr("Export puzzlecad")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("OpenSCAD files (*.scad)")]
        defaultSuffix: "scad"
        onAccepted: root.exporter.exportTo(selectedFile)
    }

    MessageDialog {
        id: failure
        title: qsTr("Export puzzlecad")
        text: root.errorText
        buttons: MessageDialog.Ok
    }
}

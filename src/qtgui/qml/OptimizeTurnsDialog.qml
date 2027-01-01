import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import BurrTools.Ui

// Manage ▸ Optimize turns (R6 of design/2026-12-13-qtgui-rotations.md;
// legacy optimizeTurnsWindow_c): measures the play and the bevel the
// selected solution's disassembly needs (App.solver.optimize, a worker
// thread), then says them against the problem's, with the margin. It only
// reports: Keep stores the measured play with the solution and gives its
// turns the paths with the most room; the problem's play and bevel stay.
// Cancel, Close and Esc stop a run without waiting and forget a result.
//
// Wireframe (each number marks its code below):
//
//   ┌ Optimize turns ───────────────────────────────────┐
//   │ ① Measuring the play and the bevel each of the 4  │
//   │   turns needs. The planner runs many times ...    │
//   │ ② [━━━━━━━━━━━━              ]  2 of 4 turns      │
//   │ ③ Play: at bevel 0.0300 this disassembly needs …  │
//   │   Bevel: at play 0.0020 it needs …                │
//   ├───────────────────────────────────────────────────┤
//   │ ④                              [Cancel] [Keep]    │
//   └───────────────────────────────────────────────────┘
BtDialog {
    id: root
    objectName: "solver.optimize.dialog"
    title: qsTr("Optimize turns")
    width: 520
    closePolicy: Popup.CloseOnEscape
    defaultButton: optimize.canKeep ? keepButton : closeButton

    readonly property OptimizeController optimize: App.solver.optimize
    property bool kept: false

    onAboutToShow: kept = false
    // Esc, Cancel and Close alike: a run stops, a result is forgotten
    onClosed: if (!kept) optimize.dismiss()

    // the run ended in a result: Keep, or Close, takes the keyboard
    Connections {
        target: root.optimize
        function onChanged() {
            if (root.opened && !root.optimize.running && root.defaultButton !== null
                    && !root.defaultButton.activeFocus)
                root.defaultButton.forceActiveFocus(Qt.TabFocusReason)
        }
    }

    contentItem: ColumnLayout {
        spacing: 12

        Text { // ①
            objectName: "solver.optimize.text"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: Theme.fontBody
            lineHeight: 1.35
            textFormat: Text.PlainText
            text: root.optimize.text
        }

        RowLayout { // ②
            visible: root.optimize.running
            Layout.fillWidth: true
            spacing: 10
            ProgressBar {
                id: bar
                objectName: "solver.optimize.progress"
                Layout.fillWidth: true
                Layout.preferredHeight: 8
                from: 0
                to: 1
                value: root.optimize.progress
                Accessible.name: qsTr("Optimize turns progress")
                Accessible.description: root.optimize.progressText
                background: Rectangle {
                    radius: 4
                    color: Theme.panel2
                    border.width: 1
                    border.color: Theme.controlLine
                }
                contentItem: Item {
                    Rectangle {
                        width: bar.visualPosition * parent.width
                        height: parent.height
                        radius: 4
                        color: Theme.accent
                    }
                }
            }
            Text {
                text: root.optimize.progressText
                color: Theme.muted
                font.pixelSize: Theme.fontSecondary
                textFormat: Text.PlainText
            }
        }

        Text { // ③
            objectName: "solver.optimize.play"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: Theme.fontBody
            lineHeight: 1.35
            textFormat: Text.PlainText
            text: root.optimize.playText
        }
        Text {
            objectName: "solver.optimize.bevel"
            visible: text.length > 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: Theme.fontBody
            lineHeight: 1.35
            textFormat: Text.PlainText
            text: root.optimize.bevelText
        }
    }

    footer: Item { // ④
        implicitHeight: 60
        Row {
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            spacing: 8
            BtButton {
                id: closeButton
                objectName: "solver.optimize.close"
                text: root.optimize.running ? qsTr("Cancel") : qsTr("Close")
                Accessible.description: root.optimize.running ? qsTr("Stops measuring; the disassembly stays as it is")
                                                               : qsTr("The disassembly stays as it is")
                onClicked: root.close()
            }
            BtButton {
                id: keepButton
                objectName: "solver.optimize.keep"
                visible: !root.optimize.running
                enabled: root.optimize.canKeep
                primary: true
                text: qsTr("Keep")
                Accessible.description: qsTr("Store what was measured with the solution, and give its turns the paths with the most room. The problem's play and bevel stay as they are")
                onClicked: {
                    root.kept = true
                    App.solver.keepOptimizedTurns()
                    root.close()
                }
            }
        }
    }
}

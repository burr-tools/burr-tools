pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// C20 the disassembly player (PR-29), floating at the bottom centre of the
// Solver's 3D view over the scene it plays: no frame of its own, the canvas
// showing through. It plays the solution selected in the right card; the
// state is SolverController's (App.solver).
//
// Wireframe (each number marks its code below):
//
//   ┌───────────────────────────────────────────────────────┐
//   │ ②Move 4.2 / 11      ①[⏮][◀][▶][▶|][⏭]          ③1× ⌃ │   one height in every
//   │ ④───────●──────────────────────────────────────────── │   state; the transport
//   └───────────────────────────────────────────────────────┘   one Tab stop
//   ⑤ or, at the same height: "No disassembly stored." [Analyse disassembly]
Item {
    id: root
    objectName: "solver.player"
    height: Theme.player
    readonly property bool playable: App.solver.playerState === SolverController.Playable
    readonly property real pad: Theme.solverSectionH

    /* the Analyse button gave up the keyboard, hidden (the analysis found the
     * moves) or greyed out (it runs): Main hands it to the right card */
    signal focusAway(bool hidden)
    function passFocus(hidden: bool): void { root.focusAway(hidden) }

    // the seekbar's keys, the list's and the slider's map (overview/04 §8)
    function claimsKey(event: KeyEvent): bool {
        if ((event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) !== 0)
            return false
        switch (event.key) {
        case Qt.Key_Space: case Qt.Key_Return: case Qt.Key_Enter: case Qt.Key_Left: case Qt.Key_Right:
        case Qt.Key_Up: case Qt.Key_Down: case Qt.Key_Home: case Qt.Key_End: case Qt.Key_PageUp:
        case Qt.Key_PageDown:
            return true
        case Qt.Key_Escape:
            return App.solver.playing
        default:
            return false
        }
    }

    /* a button of the transport: the group's one Tab stop when it is the one
     * used last (RovingFocus); a click takes no focus */
    component TransportButton: IconButton {
        id: tb
        required property RovingFocus group
        focusPolicy: tb.group.stop === tb || tb.activeFocus ? Qt.TabFocus : Qt.NoFocus
        Component.onCompleted: tb.group.join(tb)
        Component.onDestruction: tb.group.leave(tb)
        onActiveFocusChanged: if (tb.activeFocus) tb.group.current = tb
        Keys.onPressed: (event) => {
            if ((event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier && tb.group.navigate(tb, event.key))
                event.accepted = true
        }
    }

    // the scene shows through; a press here is the player's, not an orbit of the view
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusPopup
        color: Qt.alpha(Theme.canvas, 0.72)
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
    }

    // centred in its fixed height: the room it leaves, as much above as below
    Column {
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter
                  leftMargin: root.pad; rightMargin: root.pad }
        spacing: Theme.minimal ? 2 : 4
        visible: root.playable
        // the move at the left, the transport centred, the speed at the right
        Item {
            width: parent.width
            height: transportRow.height
            Text { // ②
                objectName: "solver.player.move"
                anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                width: Math.max(0, transportRow.x - 8)
                elide: Text.ElideRight
                text: App.solver.moveText
                color: Theme.text
                font.pixelSize: Theme.fontSecondary
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
            }
            Row {
                id: transportRow
                anchors.centerIn: parent
                spacing: 4
                RovingFocus { id: transport; preferred: playButton }   // Tab enters at Play
                TransportButton { // ①
                    objectName: "solver.player.start"; group: transport; iconName: "transport-skip-start"
                    tip: qsTr("Assembled (Shift+←)"); onClicked: App.solver.transport("start")
                }
                TransportButton { objectName: "solver.player.back"; group: transport; iconName: "transport-step-back"; tip: qsTr("One move back (←)"); onClicked: App.solver.transport("back") }
                BtButton {
                    id: playButton
                    objectName: "solver.player.play"
                    primary: true
                    small: true
                    focusPolicy: transport.stop === playButton || activeFocus ? Qt.TabFocus : Qt.NoFocus
                    Component.onCompleted: transport.join(playButton)
                    onActiveFocusChanged: if (activeFocus) transport.current = playButton
                    Keys.onPressed: (event) => {
                        if ((event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier && transport.navigate(playButton, event.key))
                            event.accepted = true
                    }
                    width: Theme.button + 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: ""
                    readonly property string tip: App.solver.playing ? qsTr("Pause (Space)") : qsTr("Play (Space)")
                    Accessible.name: App.solver.playing ? qsTr("Pause") : qsTr("Play")
                    Accessible.description: tip
                    onClicked: App.solver.togglePlay()
                    BtToolTip { shown: playButton.hovered || playButton.visualFocus; text: playButton.tip }
                    Icon {
                        anchors.centerIn: parent
                        name: App.solver.playing ? "transport-pause" : "transport-play"
                        size: 16
                        color: Theme.onAccent
                    }
                }
                TransportButton { objectName: "solver.player.fwd"; group: transport; iconName: "transport-step-forward"; tip: qsTr("One move forward (→)"); onClicked: App.solver.transport("fwd") }
                TransportButton { objectName: "solver.player.end"; group: transport; iconName: "transport-skip-end"; tip: qsTr("Fully disassembled (Shift+→)"); onClicked: App.solver.transport("end") }
            }
            Dropdown { // ③
                objectName: "solver.player.speed"
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                flat: true
                opensUp: true
                implicitWidth: 54
                implicitHeight: 26
                popupWidth: 84
                readonly property list<real> speeds: [ 0.5, 1, 2, 4, 8 ]
                model: [ "0.5×", "1×", "2×", "4×", "8×" ]
                currentIndex: speeds.indexOf(App.solver.speed)
                Accessible.name: qsTr("Playback speed")
                onActivated: (i) => {
                    App.solver.speed = speeds[i]
                    currentIndex = Qt.binding(() => speeds.indexOf(App.solver.speed))
                }
            }
        }
        Slider { // ④
            id: seekbar
            objectName: "solver.player.seek"
            width: parent.width
            from: 0
            to: Math.max(0.05, App.solver.totalMoves)
            stepSize: 0.05
            value: App.solver.position
            live: true
            Accessible.name: qsTr("Move")
            Accessible.description: App.solver.moveText
            onMoved: App.solver.seek(value)
            Keys.priority: Keys.BeforeItem
            Keys.onShortcutOverride: (event) => event.accepted = root.claimsKey(event)
            Keys.onPressed: (event) => event.accepted = App.solver.key("seekbar", event.key, (event.modifiers & Qt.ShiftModifier) !== 0)
            background: Rectangle {
                x: seekbar.leftPadding
                y: seekbar.topPadding + seekbar.availableHeight / 2 - height / 2
                width: seekbar.availableWidth
                height: 4
                radius: 2
                color: Theme.line2
                Rectangle {
                    width: seekbar.visualPosition * parent.width
                    height: parent.height
                    radius: 2
                    color: Theme.accent
                }
            }
            handle: SliderHandle { slider: seekbar; size: 14 }
        }
    }

    // the alternate states, at the same height
    Column { // ⑤
        objectName: "solver.player.message"
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: root.pad }
        visible: !root.playable
        spacing: 4
        Text {
            objectName: "solver.player.message.text"
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
            color: Theme.muted
            font.pixelSize: Theme.fontSecondary
            textFormat: Text.PlainText
            text: {
                switch (App.solver.playerState) {
                case SolverController.NotChecked: return qsTr("Disassembly was not checked for this assembly.")
                case SolverController.LevelOnly: return qsTr("Only the level was kept for this solution — the moves were not stored.")
                case SolverController.NoneStored: return qsTr("No disassembly stored.")
                case SolverController.CannotDisassemble: return qsTr("This assembly cannot be taken apart.")
                case SolverController.NoDisassembler: return qsTr("This voxel type has no disassembler: there are no moves to play.")
                case SolverController.HasTurns: return qsTr("This disassembly turns pieces; the player can't show turns yet.")
                default: return qsTr("Nothing to play yet — run the solver to find assemblies.")
                }
            }
        }
        BtButton {
            objectName: "solver.player.analyse"
            anchors.horizontalCenter: parent.horizontalCenter
            // only where a disassembly could exist (AC-C20-04)
            visible: App.solver.playerState === SolverController.NotChecked
                     || App.solver.playerState === SolverController.LevelOnly
                     || App.solver.playerState === SolverController.NoneStored
            enabled: App.solver.canAnalyse
            small: true
            text: qsTr("Analyse disassembly")
            onClicked: App.solver.analyse("current")
            /* hidden, it hands the keyboard to the list; greyed out by the
             * analysis it starts, to Manage, which stops it then (as the
             * Run row's Start hands it to Stop) */
            onActiveFocusChanged: if (!activeFocus && (!visible || !enabled)) Qt.callLater(root.passFocus, !visible)
        }
    }
}

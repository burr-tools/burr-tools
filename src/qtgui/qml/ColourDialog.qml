import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// Edit colour (C09): the colour itself, by eye (the square: saturation across,
// brightness up; the bar: hue) or as its hex number. Colours in a puzzle have
// no transparency, so there is none here. OK gives it with chosen(); closed in
// any other way nothing happened.
//
// Wireframe (each number marks its code below):
//
//   ┌ Change colour C1 ─────────────────────────┐
//   │ ① ┌─────────────────────────────────────┐ │   arrows move the ring by 1 %,
//   │   │                          ◯          │ │   with Shift by 10 %
//   │   └─────────────────────────────────────┘ │
//   │ ② ═══════════════◯═══════════════════════ │
//   │ ③ Hex [#ef4444]           ④ [before|now]  │
//   ├───────────────────────────────────────────┤
//   │ ⑤                       [Cancel]  [OK]    │
//   └───────────────────────────────────────────┘
BtDialog {
    id: root
    defaultButton: okButton
    initialFocus: square
    width: 380

    signal chosen(color c)

    property color before
    property color now
    // kept beside `now`: grey has no hue of its own and black no saturation
    property real hue: 0
    property real sat: 0
    property real val: 0

    function start(c: color): void {
        root.before = c
        root.hue = 0
        root.take(c)
        hexField.text = c.toString()
        root.open()
    }
    function take(c: color): void {
        root.now = c
        if (c.hsvHue >= 0)
            root.hue = c.hsvHue
        root.sat = c.hsvSaturation
        root.val = c.hsvValue
    }
    function pick(h: real, s: real, v: real): void {
        root.hue = h
        root.sat = Math.max(0, Math.min(1, s))
        root.val = Math.max(0, Math.min(1, v))
        root.now = Qt.hsva(root.hue, root.sat, root.val, 1)
        hexField.text = root.now.toString()
    }

    onAccepted: root.chosen(root.now)

    contentItem: Column {
        spacing: 14
        Item { // ①
            id: square
            objectName: "colour.square"
            width: parent.width
            height: 180
            activeFocusOnTab: true
            Accessible.role: Accessible.Graphic
            Accessible.name: qsTr("Saturation and brightness")
            Accessible.description: qsTr("%1 % and %2 %. The arrow keys change them")
                                    .arg(Math.round(root.sat * 100)).arg(Math.round(root.val * 100))
            Keys.onPressed: (event) => {
                const by = event.modifiers & Qt.ShiftModifier ? 0.1 : 0.01
                if (event.key === Qt.Key_Left)
                    root.pick(root.hue, root.sat - by, root.val)
                else if (event.key === Qt.Key_Right)
                    root.pick(root.hue, root.sat + by, root.val)
                else if (event.key === Qt.Key_Down)
                    root.pick(root.hue, root.sat, root.val - by)
                else if (event.key === Qt.Key_Up)
                    root.pick(root.hue, root.sat, root.val + by)
                else
                    return
                event.accepted = true
            }
            Rectangle { // the keyboard's ring
                anchors { fill: parent; margins: -4 }
                visible: square.activeFocus && App.keyboardCues.navigating
                color: "transparent"
                border.width: 2
                border.color: Theme.accent
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#ffffff" }
                    GradientStop { position: 1; color: Qt.hsva(root.hue, 1, 1, 1) }
                }
            }
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0; color: "#00000000" }
                    GradientStop { position: 1; color: "#ff000000" }
                }
                border.width: 1
                border.color: Theme.line2
            }
            Rectangle {
                x: root.sat * square.width - width / 2
                y: (1 - root.val) * square.height - height / 2
                width: 16
                height: 16
                radius: 8
                color: root.now
                border.width: 2
                border.color: "#ffffff"
                Rectangle { // dark outside the white: seen on every colour
                    anchors { fill: parent; margins: -1 }
                    radius: 9
                    color: "transparent"
                    border.width: 1
                    border.color: "#000000"
                }
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                function at(mouse: MouseEvent): void {
                    root.pick(root.hue, mouse.x / width, 1 - mouse.y / height)
                }
                onPressed: (mouse) => { square.forceActiveFocus(Qt.MouseFocusReason); at(mouse) }
                onPositionChanged: (mouse) => at(mouse)
            }
        }
        Slider { // ②
            id: hueBar
            objectName: "colour.hue"
            width: parent.width
            height: 24
            leftPadding: 0
            rightPadding: 0
            from: 0
            to: 359
            stepSize: 1
            value: root.hue * 360
            Accessible.name: qsTr("Hue")
            onMoved: root.pick(value / 360, root.sat, root.val)
            Keys.onPressed: (event) => {        // the arrows are the slider's own
                const to = event.key === Qt.Key_Home ? 0 : event.key === Qt.Key_End ? 359
                         : event.key === Qt.Key_PageUp ? Math.min(359, value + 30)
                         : event.key === Qt.Key_PageDown ? Math.max(0, value - 30) : -1
                if (to < 0)
                    return
                root.pick(to / 360, root.sat, root.val)
                event.accepted = true
            }
            background: Rectangle {
                y: hueBar.height / 2 - height / 2
                width: hueBar.width
                height: 10
                radius: 5
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#ff0000" }
                    GradientStop { position: 1 / 6; color: "#ffff00" }
                    GradientStop { position: 2 / 6; color: "#00ff00" }
                    GradientStop { position: 3 / 6; color: "#00ffff" }
                    GradientStop { position: 4 / 6; color: "#0000ff" }
                    GradientStop { position: 5 / 6; color: "#ff00ff" }
                    GradientStop { position: 1; color: "#ff0000" }
                }
            }
            handle: SliderHandle { slider: hueBar }
        }
        Item {
            width: parent.width
            height: 32
            Text { // ③
                id: hexLabel
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Hex")
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            TextField {
                id: hexField
                objectName: "colour.hex"
                anchors { left: hexLabel.right; leftMargin: 10; verticalCenter: parent.verticalCenter }
                width: 110
                height: 32
                leftPadding: 10
                verticalAlignment: TextInput.AlignVCenter
                color: Theme.text
                selectionColor: Theme.accent
                selectedTextColor: Theme.onAccent
                font.pixelSize: Theme.fontBody
                selectByMouse: true
                Accessible.name: qsTr("Colour as a hex number")
                validator: RegularExpressionValidator { regularExpression: /#?[0-9a-fA-F]{6}/ }
                onTextEdited: if (acceptableInput) root.take(Qt.color(text.startsWith("#") ? text : "#" + text))
                background: Rectangle {
                    radius: Theme.radiusControl
                    color: Theme.panel
                    border.width: hexField.activeFocus ? 2 : 1
                    border.color: !hexField.acceptableInput ? Theme.danger : hexField.activeFocus ? Theme.accent : Theme.line2
                }
            }
            Row { // ④
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Before %1, now %2").arg(root.before.toString()).arg(root.now.toString())
                Rectangle { width: 44; height: 28; color: root.before; border.width: 1; border.color: Theme.line2 }
                Rectangle { objectName: "colour.now"; width: 44; height: 28; color: root.now; border.width: 1; border.color: Theme.line2 }
            }
        }
    }

    footer: Item { // ⑤
        implicitHeight: 60
        Row {
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            spacing: 8
            BtButton { objectName: "colour.cancel"; text: qsTr("Cancel"); onClicked: root.reject() }
            BtButton {
                id: okButton
                objectName: "colour.ok"
                text: qsTr("OK")
                primary: true
                enabled: hexField.acceptableInput
                onClicked: root.accept()
            }
        }
    }
}

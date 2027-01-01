pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// PR-05 Segmented: one option is on; Left/Right move the selection when the
// control has focus. The option on is drawn as the selected tool and plane
// buttons are -- accent-tinted, with an accent edge and text -- not PR-05's
// panel fill and shadow, which read as hardly different from the track in
// the light theme (user decision 2026-10-28).
//
// The options whose bit is set in `disabledMask` (bit i: option i) are
// greyed out and skipped by the arrows.
// `currentSuffix` follows the label of the option on, and
// `currentDescription` is its accessible description: a state that changes
// often (the Solver's sort direction) without a new `options` array, which
// would rebuild the buttons.
FocusScope {
    id: root
    property var options: []          // [{ value, label }]
    property var value
    property int disabledMask: 0
    property string currentSuffix: ""
    property string currentDescription: ""
    signal activated(var value)

    implicitHeight: Theme.segmentedButton + 4      // the options on a 2 dp padded track
    implicitWidth: row.implicitWidth + 4
    activeFocusOnTab: true
    // one choice of several: a group of radio buttons to assistive tools
    Accessible.role: Accessible.Grouping

    function indexOfValue(): int {
        for (let i = 0; i < options.length; i++)
            if (options[i].value === value) return i
        return -1
    }
    // the next option that can be chosen after `from`, towards `by`: -1 when none
    function nextUsable(from: int, by: int): int {
        if (from < 0)
            return -1
        for (let i = from + by; i >= 0 && i < segments.count; i += by)
            if ((root.disabledMask & (1 << i)) === 0) return i
        return -1
    }
    // the arrows: the next option that can be chosen, that way
    function step(by: int): void {
        const i = nextUsable(indexOfValue(), by)
        if (i >= 0)
            activated(options[i].value)
    }
    Keys.onLeftPressed: step(-1)
    Keys.onRightPressed: step(1)
    // the option on, again: what a second click does (the Solver's sort reverses)
    Keys.onSpacePressed: { if (indexOfValue() >= 0) activated(value) }
    Keys.onReturnPressed: { if (indexOfValue() >= 0) activated(value) }
    Keys.onEnterPressed: { if (indexOfValue() >= 0) activated(value) }

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusControl
        color: Theme.panel2
        border.color: root.activeFocus && App.keyboardCues.navigating ? Theme.accent : Theme.line
        border.width: root.activeFocus && App.keyboardCues.navigating ? 2 : 1
    }
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 0
        Repeater {
            id: segments
            model: root.options
            delegate: AbstractButton {
                id: segment
                required property var modelData
                required property int index
                objectName: root.objectName + "." + modelData.value
                text: modelData.label
                height: 22
                width: segLabel.implicitWidth + 24
                hoverEnabled: true
                focusPolicy: Qt.NoFocus
                // this option alone: the whole control's own state fades it as a whole
                readonly property bool usable: (root.disabledMask & (1 << segment.index)) === 0
                enabled: segment.usable
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.label
                Accessible.description: segment.on ? root.currentDescription : ""
                Accessible.checked: root.value === modelData.value
                onClicked: {
                    root.forceActiveFocus(Qt.MouseFocusReason)      // Tab goes on from here
                    root.activated(modelData.value)
                }
                readonly property bool on: root.value === modelData.value
                background: Rectangle {
                    radius: Theme.radiusChip
                    color: segment.on ? Theme.accentSoft : (segment.hovered ? Theme.panel : "transparent")
                    border.width: segment.on ? 1 : 0
                    border.color: Theme.accent
                }
                contentItem: Text {
                    id: segLabel
                    // the button's typed text, not the untyped option again
                    text: segment.on && root.currentSuffix !== "" ? segment.text + " " + root.currentSuffix : segment.text
                    color: segment.on ? Theme.accent : (segment.hovered ? Theme.text : Theme.muted)
                    opacity: segment.usable ? 1 : 0.5
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontSecondary
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
    opacity: enabled ? 1 : 0.4
}

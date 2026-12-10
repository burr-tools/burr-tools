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
// An option with `enabled: false` is greyed out and skipped by the arrows.
// `onSuffix` follows the label of the option on, and `onDescription` is its
// accessible description: a state that changes often (the Solver's sort
// direction) without a new `options` array, which would rebuild the buttons.
FocusScope {
    id: root
    property var options: []          // [{ value, label, enabled (optional) }]
    property var value
    property string onSuffix: ""
    property string onDescription: ""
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
    // the next option that can be chosen, from the one on: -1 when none
    function nextUsable(by: int): int {
        const from = indexOfValue()
        if (from < 0)
            return -1
        for (let i = from + by; i >= 0 && i < options.length; i += by)
            if (options[i].enabled !== false) return i
        return -1
    }
    Keys.onLeftPressed: { const i = nextUsable(-1); if (i >= 0) activated(options[i].value) }
    Keys.onRightPressed: { const i = nextUsable(1); if (i >= 0) activated(options[i].value) }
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
            model: root.options
            delegate: AbstractButton {
                id: segment
                required property var modelData
                objectName: root.objectName + "." + modelData.value
                text: modelData.label
                height: 22
                width: segLabel.implicitWidth + 24
                hoverEnabled: true
                focusPolicy: Qt.NoFocus
                enabled: modelData.enabled !== false
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.label
                Accessible.description: segment.on ? root.onDescription : ""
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
                    text: segment.on && root.onSuffix !== "" ? segment.modelData.label + " " + root.onSuffix
                                                             : segment.modelData.label
                    color: segment.on ? Theme.accent : (segment.hovered ? Theme.text : Theme.muted)
                    opacity: segment.enabled ? 1 : 0.5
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

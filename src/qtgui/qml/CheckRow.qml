import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// PR-16: a menu row with a 14 dp check column; a radio row draws the same
// check. Rows stay in their menu when clicked (Display menu keep-open rule).
AbstractButton {
    id: root
    property bool selected: false
    property string hint            // shown muted at the right, e.g. why the row is disabled
    property bool radio: false      // one of a set (Projection, Voxel colour): a radio button to assistive tech
    property bool highlighted: false   // the keyboard's row in a list (Dropdown's highlightedIndex)

    implicitHeight: 30
    // wide enough for its label and hint side by side
    implicitWidth: Math.max(230, 30 + label.implicitWidth + (hint.length > 0 ? hintText.implicitWidth + 24 : 8))
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus    // a click too: Tab goes on from what was last used
    Accessible.role: radio ? Accessible.RadioButton : Accessible.CheckBox
    Accessible.checkable: true
    Accessible.checked: selected
    Accessible.name: text
    Accessible.description: hint

    background: Rectangle {
        radius: Theme.radiusChip
        color: (root.hovered || root.highlighted) && root.enabled ? Theme.panel2 : "transparent"
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accent
    }
    contentItem: Item {
        Icon {
            id: tick
            visible: root.selected
            anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
            name: "check"
            size: 14
            color: Theme.accent
        }
        Text {
            id: label
            // up to the hint, never under it
            anchors { left: parent.left; leftMargin: 30; right: hintText.visible ? hintText.left : parent.right
                      rightMargin: hintText.visible ? 16 : 8; verticalCenter: parent.verticalCenter }
            elide: Text.ElideRight
            text: root.text
            // a row may carry a name someone typed (the Solver's problems): never markup
            textFormat: Text.PlainText
            Accessible.ignored: true
            color: Theme.text
            font.pixelSize: Theme.fontBody
        }
        Text {
            id: hintText
            visible: root.hint.length > 0
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            text: root.hint
            textFormat: Text.PlainText
            Accessible.ignored: true
            color: Theme.muted
            font.pixelSize: Theme.fontMicro
        }
    }
    opacity: enabled ? 1 : 0.4
}

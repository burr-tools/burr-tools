import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// One of the log's categories: its icon, its name where there is room, and
// how many entries it has -- a counter in the status bar, a filter in the
// log's panel (`on`: shown). The count takes the colour of the worst entry
// in it: a warning's or an error's, which stays until the program ends.
AbstractButton {
    id: root
    property string iconName
    property string name
    property bool named: false              // the name is shown, not only said
    property string countText
    property int worst: LogController.Info
    property bool on: false
    property bool filled: false             // `on` fills it (a filter); a counter is only text
    property string tip
    property RovingFocus roving: null       // one Tab stop for the group

    readonly property bool failed: root.worst === LogController.Error
    readonly property bool warned: root.worst === LogController.Warning
    readonly property color ink: root.failed ? Theme.dangerText : root.warned ? Theme.warn
                               : root.on ? Theme.accent : root.hovered ? Theme.text : Theme.muted

    implicitHeight: 24
    implicitWidth: content.implicitWidth + 12
    hoverEnabled: true
    focusPolicy: root.roving === null || root.roving.stop === root || root.activeFocus ? Qt.StrongFocus : Qt.ClickFocus
    Component.onCompleted: if (root.roving !== null) root.roving.join(root)
    Component.onDestruction: if (root.roving !== null) root.roving.leave(root)
    onActiveFocusChanged: if (root.activeFocus && root.roving !== null) root.roving.current = root
    Keys.onPressed: (event) => {
        if (root.roving !== null && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier
                && root.roving.navigate(root, event.key))
            event.accepted = true
    }

    Accessible.role: Accessible.Button
    Accessible.name: root.failed ? qsTr("%1: %2 entries, with errors").arg(root.name).arg(root.countText)
                   : root.warned ? qsTr("%1: %2 entries, with warnings").arg(root.name).arg(root.countText)
                                 : qsTr("%1: %2 entries").arg(root.name).arg(root.countText)
    Accessible.description: root.tip
    Accessible.checkable: true
    Accessible.checked: root.on
    BtToolTip { shown: root.hovered || root.visualFocus; text: root.tip }

    background: Rectangle {
        radius: Theme.radiusChip
        color: root.on && root.filled ? Theme.accentSoft : root.hovered ? Theme.panel2 : "transparent"
        border.width: root.visualFocus ? 2 : root.filled ? 1 : 0
        border.color: root.visualFocus || root.on ? Theme.accent : Theme.line
    }
    contentItem: Item {
        Row {
            id: content
            anchors.centerIn: parent
            spacing: 5
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: root.iconName
                size: 15
                color: root.on ? Theme.accent : root.hovered ? Theme.text : Theme.muted
            }
            Text {
                visible: root.named
                anchors.verticalCenter: parent.verticalCenter
                text: root.name
                textFormat: Text.PlainText
                color: root.on ? Theme.accent : Theme.text
                font.pixelSize: Theme.fontSecondary
                Accessible.ignored: true
            }
            Text {
                objectName: "count"
                anchors.verticalCenter: parent.verticalCenter
                text: root.countText
                textFormat: Text.PlainText
                color: root.ink
                font.pixelSize: Theme.fontSecondary
                font.weight: root.failed || root.warned ? Font.Bold : Font.Normal
                Accessible.ignored: true
            }
        }
    }
}

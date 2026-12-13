import QtQuick
import BurrTools.Ui

// PR-15 KeyBadge: a key cap for hints and the shortcuts list.
Rectangle {
    id: root
    property alias text: label.text
    property bool silent: false      // not read by assistive tech (a hint faded out)
    implicitWidth: label.implicitWidth + 8
    implicitHeight: label.implicitHeight + 3
    radius: 4
    color: Theme.panel2
    border.color: Theme.line2
    Text {
        id: label
        Accessible.ignored: root.silent
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -0.5
        color: Theme.text
        font.family: Theme.monoFamily
        font.pixelSize: Theme.fontMicro
    }
    Rectangle {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 1
        color: Theme.line2
    }
}

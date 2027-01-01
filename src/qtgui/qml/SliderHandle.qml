import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

/* A slider's handle (the Solver's solution slider and the player's seekbar):
 * a ring in the accent, the keyboard's ring outside it. With nothing to
 * choose between (one solution: from is to) it stays at the start under a
 * drag, the slider keeping its keys. */
Rectangle {
    id: handle
    property Slider slider
    property real size: 16
    x: handle.slider.leftPadding + (handle.slider.to > handle.slider.from ? handle.slider.visualPosition : 0) * (handle.slider.availableWidth - handle.width)
    y: handle.slider.topPadding + handle.slider.availableHeight / 2 - handle.height / 2
    width: handle.size
    height: handle.size
    radius: handle.size / 2
    color: Theme.panel
    border.width: 2
    border.color: Theme.accent
    Rectangle {
        anchors { fill: parent; margins: -4 }
        visible: handle.slider.visualFocus
        radius: width / 2
        color: "transparent"
        border.width: 2
        border.color: Theme.accent
    }
}

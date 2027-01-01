import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// Something to say or to ask, in the program's own dialog: a
// message (OK), a question with its answers (Save, Don't save, Cancel). The
// accept button is the default, so Enter gives it; Esc, a click beside the
// dialog and Cancel are rejected(). A question before a loss is
// ConfirmDialog, whose default is Cancel.
//
// Its buttons are named after the dialog: <objectName>.accept, .other, .cancel.
//
// Wireframe (each number marks its code below):
//
//   ┌ BurrTools ────────────────────────────────┐
//   │ ① The puzzle has unsaved changes.         │   scrolls when it is long:
//   │ ② Save before you quit?                   │   wheel, arrows, Page Up / Down
//   ├───────────────────────────────────────────┤
//   │ ③ [Don't save]        ④ [Cancel]  ⑤ [Save]│   the ones without a text are not there
//   └───────────────────────────────────────────┘
BtDialog {
    id: root
    property string text
    property string informativeText
    property string acceptText: qsTr("OK")
    property string otherText
    property string cancelText
    property real widest: 520
    signal otherChosen()

    defaultButton: acceptButton
    width: Math.min(root.widest, (parent ? parent.width : 800) - 32,
                    Math.max(440, footerItem.neededWidth, Math.ceil(Math.max(message.implicitWidth, detail.implicitWidth)) + 40))
    height: Math.min(implicitHeight, (parent ? parent.height : 700) - 32)

    contentItem: Flickable {
        id: textView
        objectName: root.objectName + ".view"
        implicitHeight: texts.height
        contentHeight: texts.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: textView.contentHeight > textView.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
        Column {
            id: texts
            width: textView.width - 10
            spacing: 8
            Text { // ①
                id: message
                objectName: root.objectName + ".text"
                width: parent.width
                text: root.text
                textFormat: Text.PlainText      // a puzzle's comment, a file's error
                wrapMode: Text.Wrap
                lineHeight: 1.2
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            Text { // ②
                id: detail
                objectName: root.objectName + ".informativeText"
                visible: text.length > 0
                width: parent.width
                text: root.informativeText
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                lineHeight: 1.2
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
        }
    }
    onAboutToShow: textView.contentY = 0

    footer: Item {
        id: footerItem
        implicitHeight: 60
        readonly property real neededWidth: 60 + answers.width + (otherButton.visible ? otherButton.width : 0)
        ScrollKeys { id: keys; view: textView }
        // the keys the buttons leave
        Keys.onPressed: (event) => {
            if ((event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier && keys.press(event.key, true))
                event.accepted = true
        }
        BtButton { // ③
            id: otherButton
            objectName: root.objectName + ".other"
            anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter }
            visible: text.length > 0
            text: root.otherText
            onClicked: {
                root.close()
                root.otherChosen()
            }
        }
        Row {
            id: answers
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            spacing: 8
            BtButton { // ④
                objectName: root.objectName + ".cancel"
                visible: text.length > 0
                text: root.cancelText
                onClicked: root.reject()
            }
            BtButton { // ⑤
                id: acceptButton
                objectName: root.objectName + ".accept"
                text: root.acceptText
                primary: true
                // it has the focus when the dialog opens: a screen reader reads what is asked with it
                Accessible.description: root.informativeText.length > 0 ? qsTr("%1 %2").arg(root.text).arg(root.informativeText)
                                                                        : root.text
                onClicked: root.accept()
            }
        }
    }
}

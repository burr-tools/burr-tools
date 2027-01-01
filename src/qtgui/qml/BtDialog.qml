import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// PR-12 Dialog: modal, centred over a scrim, radius 14; Esc and a scrim click
// close it; focus stays inside while it is open, starting on its first field
// or default button, and Enter presses the focused button, else the default one.
Dialog {
    id: root
    modal: true
    // keyboard focus moves into the dialog while it is open
    focus: true
    // over the whole window, wherever the dialog was made (Main.qml makes
    // them in Loaders when first opened): its size follows the window's
    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    padding: 20
    topPadding: 16

    /* Keyboard: the control focused when the dialog opens (a dialog's first
     * field; else its default button), and the button Enter presses when none
     * has the focus -- not while a multi-line text field has it, where Enter
     * is a new line, nor in any field where Enter would surprise
     * (enterInFields: false, a search field). The Shortcut sits in the dialog,
     * so it lives only while this is the dialog that is open. */
    property Item initialFocus: null
    property AbstractButton defaultButton: null
    property bool enterInFields: true
    onOpened: takeFocus()
    function takeFocus(): void {
        const f = initialFocus ? initialFocus : defaultButton
        if (f)
            f.forceActiveFocus(Qt.TabFocusReason)
    }
    /* A menu the dialog was opened from hands the focus back once it has faded
     * out, to the window behind: Esc would go nowhere. The dialog takes it
     * again; what lies on the overlay (it, its dropdowns) keeps it. */
    readonly property Window host: contentItem ? contentItem.Window.window : null
    Connections {
        target: root.host
        enabled: root.opened
        function onActiveFocusItemChanged() { Qt.callLater(root.keepFocus) }
    }
    function keepFocus(): void {
        if (!root.opened || !root.host)
            return
        for (let i = root.host.activeFocusItem; i; i = i.parent)
            if (i === root.parent)
                return
        root.takeFocus()
    }
    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: root.opened && root.enterButton() !== null
        onActivated: root.enterButton().clicked()
    }
    function enterButton(): AbstractButton {
        const w = root.contentItem ? root.contentItem.Window.window : null
        const focused = w !== null ? w.activeFocusItem : null
        if ((focused as BtButton) !== null)
            return focused as BtButton
        const typing = (focused as TextEdit) !== null || (!root.enterInFields && (focused as TextInput) !== null)
        const b = root.defaultButton
        return !typing && b !== null && b.enabled && b.visible ? b : null
    }

    Overlay.modal: Rectangle { color: Theme.scrim }

    background: Rectangle {
        color: Theme.panel
        radius: Theme.radiusDialog
        border.color: Theme.line
    }

    header: Item {
        implicitHeight: root.title.length > 0 ? 52 : 0
        Text {
            visible: root.title.length > 0
            anchors { left: parent.left; leftMargin: 20; right: parent.right; rightMargin: 20
                      verticalCenter: parent.verticalCenter; verticalCenterOffset: 4 }
            text: root.title
            textFormat: Text.PlainText      // it can hold a file's name
            elide: Text.ElideRight
            color: Theme.text
            font.pixelSize: Theme.fontDialogTitle
            font.weight: Font.Bold
        }
    }
}

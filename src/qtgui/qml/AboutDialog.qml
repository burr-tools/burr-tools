pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import BurrTools.Ui

// About: the version and where the latest one is, the notice the GPL asks of
// a program with windows (its section 5d: copyright, no warranty, that it may
// be passed on, where the licence is), who made BurrTools, and what it is
// built with. The whole lists are behind the links: COPYRIGHT, THIRD-PARTY.md.
//
// Wireframe (each number marks its code below):
//
//   ┌ About BurrTools ──────────────────────────┐
//   │ ① icon  ② BurrTools 1.0.0                 │   scrolls when the window is low:
//   │         ③ Latest version: burr-tools...   │   wheel, arrows, Page Up / Down
//   │         ④ © 2003–2027 the BurrTools ...   │
//   │           Read the licence                │
//   │         ⑤ Who made it                     │
//   │           Everyone who contributed        │
//   │         ⑥ Help from AI                    │
//   │         ⑦ Built with                      │
//   │           Their licences                  │
//   ├───────────────────────────────────────────┤
//   │ ⑧                                [Close]  │
//   └───────────────────────────────────────────┘
BtDialog {
    id: root
    objectName: "shell.about.dialog"
    defaultButton: okButton
    title: qsTr("About BurrTools")
    width: Math.min(620, (parent ? parent.width : 700) - 32)
    height: Math.min(implicitHeight, (parent ? parent.height : 700) - 32)

    component Heading: Text {
        width: parent ? parent.width : 0
        topPadding: 12
        textFormat: Text.PlainText
        color: Theme.text
        font.pixelSize: Theme.fontBody
        font.weight: Font.Bold
        Accessible.role: Accessible.Heading
    }
    component Words: Text {
        width: parent ? parent.width : 0
        textFormat: Text.PlainText
        wrapMode: Text.WordWrap
        lineHeight: 1.3
        color: Theme.text
        font.pixelSize: Theme.fontBody
    }
    // a web page, opened in the browser: a button, so that Tab reaches it and
    // Enter opens it instead of closing the dialog
    component PageLink: BtButton {
        id: link
        property string page
        implicitWidth: words.implicitWidth
        implicitHeight: Math.max(24, words.implicitHeight)
        Accessible.role: Accessible.Link
        Accessible.description: page
        onClicked: Qt.openUrlExternally(link.page)
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            anchors { fill: parent; leftMargin: -4; rightMargin: -4 }
            visible: link.visualFocus
            radius: Theme.radiusControl
            color: "transparent"
            border.width: 2
            border.color: Theme.accent
        }
        contentItem: Text {
            id: words
            text: link.text
            textFormat: Text.PlainText
            verticalAlignment: Text.AlignVCenter
            color: Theme.accent
            font.pixelSize: Theme.fontBody
            font.underline: true
        }
    }

    contentItem: Flickable {
        id: view
        objectName: "shell.about.view"
        implicitHeight: texts.height
        contentHeight: texts.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: view.contentHeight > view.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
        ScrollToFocus { view: view; follow: true }

        Image { // ①
            objectName: "shell.about.icon"
            source: "qrc:/burrtools/app/burrtools.png"
            width: 64
            height: 64
            mipmap: true
            Accessible.ignored: true
        }
        Column {
            id: texts
            x: 84
            width: view.width - x - 12
            spacing: 2
            Text { // ②
                objectName: "shell.about.version"
                width: parent.width
                text: qsTr("BurrTools %1").arg(App.version)
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: Theme.text
                font.pixelSize: Theme.fontDialogTitle
                font.weight: Font.Bold
            }
            PageLink { // ③
                objectName: "shell.about.download"
                text: qsTr("Latest version: %1").arg("burr-tools.github.io/download")
                page: "https://burr-tools.github.io/download/"
            }
            Words { // ④
                objectName: "shell.about.licence"
                topPadding: 8
                text: qsTr("© 2003–2027 the BurrTools contributors") + "\n" +
                      qsTr("BurrTools is free software: you may use, share and change it under the GNU General " +
                           "Public License, version 3. It comes with no warranty.")
            }
            PageLink {
                objectName: "shell.about.licence.link"
                text: qsTr("Read the licence")
                page: "https://www.gnu.org/licenses/gpl-3.0.html"
            }
            Heading { text: qsTr("Who made it") } // ⑤
            Words {
                objectName: "shell.about.people"
                text: qsTr("Andreas Röver created BurrTools and wrote it for its first ten years. Arne Köhn, " +
                           "Girish Sharma, Tom Burns and Bram Cohen made versions 0.8 and 1.0.") + "\n" +
                      qsTr("With contributions from Derek Bosch, Ronald Kint-Bruynseels, Bryan Turner, Michael Brown " +
                           "and others. The solver builds on ideas by Donald Knuth, Wei-Hwa Huang and Bill Cutler.")
            }
            PageLink {
                objectName: "shell.about.people.link"
                text: qsTr("Everyone who contributed")
                page: "https://github.com/burr-tools/burr-tools/blob/master/COPYRIGHT"
            }
            Heading { text: qsTr("Help from AI") } // ⑥
            Words {
                objectName: "shell.about.ai"
                text: qsTr("Since 2026, Claude, an AI by Anthropic, has helped write much of the code, tests and " +
                           "documentation, directed by the contributors.")
            }
            Heading { text: qsTr("Built with") } // ⑦
            Words {
                objectName: "shell.about.software"
                text: qsTr("Qt 6, Manifold, zlib-ng, pugixml, JSON for Modern C++, gzstream, Pablo Diaz-Gutierrez's " +
                           "half-edge library, Björn Ottosson's Okhsl colours and Microsoft's Selawik typeface.")
            }
            PageLink {
                objectName: "shell.about.software.link"
                text: qsTr("Their licences")
                page: "https://github.com/burr-tools/burr-tools/blob/master/THIRD-PARTY.md"
            }
        }
    }
    onAboutToShow: view.contentY = 0

    footer: Item { // ⑧
        implicitHeight: 60
        ScrollKeys { id: keys; view: view }
        // the keys the button leaves
        Keys.onPressed: (event) => {
            if ((event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier && keys.press(event.key, true))
                event.accepted = true
        }
        BtButton {
            objectName: "shell.about.close"
            anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter }
            text: qsTr("Close")
            id: okButton
            primary: true
            onClicked: root.close()
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic

/* A small modal question or form over the window, in the theme: a title,
 * the content, and the two buttons at the bottom right. */
Dialog {
    id: dialog
    property string acceptText: qsTr("OK")
    property string rejectText: qsTr("Cancel")
    property bool destructive: false
    property bool acceptEnabled: true

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: 360
    padding: 18
    topPadding: 12
    bottomPadding: 16

    background: Rectangle {
        color: Theme.window
        border.color: Theme.borderStrong
        radius: Theme.menuRadius
    }
    header: Text {
        leftPadding: 18
        rightPadding: 18
        topPadding: 16
        text: dialog.title
        elide: Text.ElideRight
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.titleFontSize
        font.weight: Font.DemiBold
    }
    footer: Item {
        implicitHeight: buttons.implicitHeight + 16
        Row {
            id: buttons
            anchors.right: parent.right
            anchors.rightMargin: 18
            spacing: 8
            FluxButton {
                text: dialog.rejectText
                compact: true
                onClicked: dialog.reject()
            }
            FluxButton {
                text: dialog.acceptText
                compact: true
                enabled: dialog.acceptEnabled
                tone: dialog.destructive ? Theme.live : Theme.accent
                toneHover: dialog.destructive ? Theme.liveHover : Theme.accentHover
                textColor: Theme.onAccent
                onClicked: dialog.accept()
            }
        }
    }
}

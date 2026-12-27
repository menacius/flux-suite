import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The bottom bar of every window of its own, in the same place and order:
 * a rule, then what belongs to the window on the left (put it inside), a
 * message in the middle, and on the right Close, or Cancel and Save. */
ColumnLayout {
    id: footer
    /* A warning (or, in `calm`, a note) in the middle. */
    property string message
    property bool calm: false
    /* Save shown: Cancel and Save; else just Close. */
    property string saveText
    property bool saveEnabled: true
    property string closeText: saveText !== "" ? qsTr("Cancel") : qsTr("Close")
    default property alias leading: leadingRow.data
    signal closeClicked()
    signal saveClicked()

    Layout.fillWidth: true
    spacing: 0

    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
    RowLayout {
        Layout.fillWidth: true
        Layout.margins: 10
        spacing: 8
        Row { id: leadingRow; spacing: 8 }
        Text {
            Layout.fillWidth: true
            text: footer.message
            color: footer.calm ? Theme.muted : Theme.warning
            elide: Text.ElideRight
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        FluxButton { text: footer.closeText; onClicked: footer.closeClicked() }
        FluxButton {
            visible: footer.saveText !== ""
            text: footer.saveText
            tone: Theme.accent
            enabled: footer.saveEnabled
            onClicked: footer.saveClicked()
        }
    }
}

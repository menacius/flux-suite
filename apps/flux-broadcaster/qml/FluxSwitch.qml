import QtQuick
import QtQuick.Layouts

/* A labelled on/off switch, with an optional hint under the label. */
RowLayout {
    id: toggle
    property string text
    property string hint
    property bool checked
    signal toggled(bool on)
    Layout.fillWidth: true
    spacing: 12
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Text {
            text: toggle.text
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Text {
            visible: toggle.hint !== ""
            text: toggle.hint
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }
    Rectangle {
        Layout.preferredWidth: 36
        Layout.preferredHeight: 20
        radius: Theme.r(10)
        color: toggle.checked ? Theme.accent : Theme.button
        border.color: toggle.checked ? Theme.accent : Theme.borderStrong
        Relief { sunken: true }
        Rectangle {
            x: toggle.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 14; height: 14; radius: Theme.r(7)
            color: Theme.knob
            Relief {}
            Behavior on x { NumberAnimation { duration: 90 } }
        }
        TapHandler { onTapped: toggle.toggled(!toggle.checked) }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
}

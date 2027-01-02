import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The audio filters of the master: they apply to the whole mix, before the
 * master's fader. */
FluxWindow {
    id: win
    title: qsTr("Master filters")
    width: 760
    height: 480
    minimumWidth: 600
    minimumHeight: 360

    windowContent: ColumnLayout {
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            spacing: 10
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Filters of the master apply to everything the outputs hear, on every track, before the master's fader. They are kept with the profile.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FiltersView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                hasPicture: false
                audioTarget: win.visible ? "audio:master" : ""
            }
        }
        WindowFooter { onCloseClicked: win.close() }
    }
}

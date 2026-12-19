import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A scene's settings, in a window of its own: its name and its filters,
 * applied to the whole scene as drawn (and wherever it is nested). */
FluxWindow {
    id: win
    property int sceneIndex: -1
    property var info: ({})

    title: qsTr("Scene: %1").arg(info.name || "")
    width: 760
    height: 640
    minimumWidth: 600
    minimumHeight: 440

    function edit(index) {
        sceneIndex = index
        refresh()
        open()
    }
    function refresh() { info = sceneIndex >= 0 ? EngineController.sceneInfo(sceneIndex) : ({}) }

    Connections {
        target: EngineController
        function onScenesChanged() { if (win.visible) win.refresh() }
    }
    onInfoChanged: if (visible && info.name === undefined) close()

    windowContent: ColumnLayout {
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                FluxIcon { name: "scene"; size: 18; color: Theme.accentText }
                TextField {
                    id: nameField
                    Layout.fillWidth: true
                    implicitHeight: 28
                    text: win.info.name || ""
                    color: Theme.text
                    selectByMouse: true
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    leftPadding: 8
                    background: Rectangle { color: Theme.input; radius: 4; border.color: nameField.activeFocus ? Theme.accent : Theme.border }
                    onEditingFinished: if (text !== win.info.name) EngineController.renameScene(win.sceneIndex, text)
                }
            }
            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Filters of a scene apply to all of it: in the program, in the preview and where it is a source of another scene.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FiltersView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                videoTarget: win.visible && win.sceneIndex >= 0 ? "scene:" + win.sceneIndex : ""
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            Item { Layout.fillWidth: true }
            FluxButton { text: qsTr("Close"); compact: true; onClicked: win.close() }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The filters of a group of the Sources list: they apply to its sources
 * drawn together, before the group joins the rest of the scene. */
FluxWindow {
    id: win
    property int sceneIndex: -1
    property int group: 0
    property string groupName: ""

    title: qsTr("Group: %1").arg(groupName)
    width: 760
    height: 640
    minimumWidth: 600
    minimumHeight: 440

    function edit(id, name) {
        sceneIndex = EngineController.editIndex
        group = id
        groupName = name
        open()
    }
    /* The group went (ungrouped or removed) or the scene changed. */
    function check() {
        if (!visible)
            return
        const found = EngineController.layerGroups.find(g => g.group === group)
        if (!found || EngineController.editIndex !== sceneIndex)
            close()
        else
            groupName = found.name
    }
    Connections {
        target: EngineController
        function onScenesChanged() { win.check() }
        function onLayersChanged() { win.check() }
    }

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
                text: qsTr("Filters of a group apply to all its sources together, as one picture.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FiltersView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                videoTarget: win.visible && win.sceneIndex >= 0 ? "group:" + win.sceneIndex + ":" + win.group : ""
            }
        }
        WindowFooter { onCloseClicked: win.close() }
    }
}

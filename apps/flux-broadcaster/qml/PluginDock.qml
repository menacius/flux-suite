import QtQuick
import QtQuick.Controls.Basic
import Flux.Broadcaster

/* A plugin's dock: the frame is ours, what is inside is the plugin's QML,
 * with its own object as `backend`. */
Panel {
    id: dock
    required property var info // {plugin, id, title, icon, url, key, settingsKey}
    signal settingsRequested(string key)
    title: info.title
    dockId: info.key
    actions: FluxButton {
        visible: dock.info.settingsKey !== ""
        iconName: "settings"; compact: true; tone: "transparent"
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Settings")
        onClicked: dock.settingsRequested(dock.info.settingsKey)
    }
    /* The plugin's own buttons, if its QML has `titleButtons`. */
    toolbar: Loader { sourceComponent: (loader.item && loader.item.titleButtons) || null }
    Loader {
        id: loader
        anchors.fill: parent
        Component.onCompleted: setSource(dock.info.url,
                                         { backend: EngineController.pluginDockBackend(dock.info.plugin, dock.info.id) })
    }
    Text {
        visible: loader.status === Loader.Error
        anchors.fill: parent
        anchors.margins: 12
        text: qsTr("This plugin's dock could not be loaded.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
    }
}

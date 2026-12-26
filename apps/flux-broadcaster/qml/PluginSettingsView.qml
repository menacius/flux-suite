import QtQuick
import Flux.Broadcaster

/* A plugin's page in Settings: the fields it describes (PluginSettingsPage),
 * or its own QML with its own object as `backend`, loaded when first shown. */
Item {
    id: view
    required property var info // {plugin, id, title, icon, url}
    Loader {
        id: loader
        anchors.fill: parent
        function load() {
            if (status !== Loader.Null || !view.visible)
                return
            if (view.info.url)
                setSource(view.info.url, { backend: EngineController.pluginSettingsBackend(view.info.plugin, view.info.id) })
            else
                sourceComponent = fields
        }
        Component.onCompleted: load()
        Connections {
            target: view
            function onVisibleChanged() { loader.load() }
        }
    }
    Component {
        id: fields
        PluginSettingsPage { info: view.info }
    }
    Text {
        visible: loader.status === Loader.Error
        anchors.fill: parent
        text: qsTr("This plugin's page could not be loaded.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
    }
}

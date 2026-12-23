import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A plugin's page in Settings: the fields it describes, drawn with our own
 * controls. A change goes to the plugin, and the page asks again. */
Flickable {
    id: page
    required property var info // {plugin, id, title}
    property var fields: []
    property string described: ""
    contentWidth: width
    contentHeight: column.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    ScrollBar.vertical: ScrollBar {}

    function refresh() {
        const now = EngineController.pluginSettings(info.plugin, info.id)
        const text = JSON.stringify(now)
        if (text === described)
            return
        described = text
        fields = now
    }
    function change(key, value) {
        EngineController.setPluginSetting(info.plugin, info.id, key, value)
        described = ""
        refresh()
    }
    onVisibleChanged: if (visible) { described = ""; refresh() }
    /* What the plugin learns by itself (devices found, a state). */
    Timer { interval: 1000; repeat: true; running: page.visible; onTriggered: page.refresh() }

    ColumnLayout {
        id: column
        width: page.width - 12
        spacing: 8
        Text {
            text: page.info.title
            color: Theme.bright
            font.family: Theme.fontFamily
            font.pixelSize: Theme.titleFontSize
            font.weight: Font.DemiBold
        }
        Repeater {
            model: page.fields
            delegate: ColumnLayout {
                id: row
                required property var modelData
                readonly property string type: modelData.type
                Layout.fillWidth: true
                spacing: 4

                Text {
                    visible: row.type === "heading" || row.type === "note"
                    Layout.fillWidth: true
                    Layout.topMargin: row.type === "heading" ? 10 : 0
                    text: row.modelData.label
                    color: row.type === "heading" ? Theme.text : Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: row.type === "heading" ? Theme.fontSize : Theme.smallFontSize
                    font.weight: row.type === "heading" ? Font.DemiBold : Font.Normal
                    wrapMode: Text.WordWrap
                }
                SettingRow {
                    visible: row.type === "text" || row.type === "password" || row.type === "choice"
                             || row.type === "toggle" || row.type === "button"
                    label: row.type === "button" || row.type === "toggle" ? "" : row.modelData.label
                    enabled: row.modelData.enabled
                    FormField {
                        visible: row.type === "text" || row.type === "password"
                        Layout.fillWidth: true
                        text: row.modelData.value
                        placeholderText: row.modelData.placeholder
                        echoMode: row.type === "password" ? TextInput.Password : TextInput.Normal
                        onEditingFinished: if (text !== row.modelData.value) page.change(row.modelData.key, text)
                    }
                    FormChoice {
                        visible: row.type === "choice"
                        Layout.fillWidth: true
                        model: row.modelData.choices
                        textRole: "label"
                        currentIndex: row.modelData.choices.findIndex(c => c.value === row.modelData.value)
                        onActivated: index => page.change(row.modelData.key, row.modelData.choices[index].value)
                    }
                    FormCheck {
                        visible: row.type === "toggle"
                        Layout.fillWidth: true
                        text: row.modelData.label
                        checked: row.modelData.value === "1"
                        onToggled: page.change(row.modelData.key, checked ? "1" : "0")
                    }
                    FluxButton {
                        visible: row.type === "button"
                        text: row.modelData.label
                        compact: true
                        onClicked: page.change(row.modelData.key, "")
                    }
                }
            }
        }
    }
}

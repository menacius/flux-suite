import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A plugin's page in Settings: the fields it describes, drawn with our own
 * controls. A change goes to the plugin, and the page asks again. */
Flickable {
    id: page
    required property var info // {plugin, id, title, icon, url}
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
        /* Rows are added and removed at the end only: the others stay. */
        while (rows.count > now.length)
            rows.remove(rows.count - 1)
        while (rows.count < now.length)
            rows.append({})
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
            /* One row per field, kept through a change, and with it the focus
             * and what is being typed. */
            model: ListModel { id: rows }
            delegate: ColumnLayout {
                id: row
                required property int index
                readonly property var modelData: page.fields[index]
                                                 || ({ type: "", key: "", label: "", value: "", placeholder: "",
                                                       choices: [], enabled: false })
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
                        id: valueField
                        visible: row.type === "text" || row.type === "password"
                        Layout.fillWidth: true
                        /* Also when the window loses focus, as to press a
                         * button elsewhere: TextInput says nothing then. */
                        /* A password that is set shows as dots, emptied to type
                         * a new one; left empty, nothing changes. */
                        function commit() {
                            if (row.type === "password" && text === "")
                                return
                            if (visible && text !== row.modelData.value)
                                page.change(row.modelData.key, text)
                        }
                        function show() {
                            if (!activeFocus)
                                text = row.modelData.value
                        }
                        Component.onCompleted: show()
                        Connections {
                            target: row
                            function onModelDataChanged() { valueField.show() }
                        }
                        onActiveFocusChanged: {
                            if (!activeFocus) {
                                commit()
                                show()
                            } else if (row.type === "password") {
                                text = ""
                            }
                        }
                        onAccepted: commit()
                        placeholderText: row.modelData.placeholder
                        echoMode: row.type === "password" ? TextInput.Password : TextInput.Normal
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

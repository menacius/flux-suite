import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The list of browser docks: a name and an address each. */
FluxWindow {
    id: win
    title: qsTr("Browser docks")
    width: 620
    height: 420
    minimumWidth: 460
    minimumHeight: 260
    padding: 14

    readonly property var docks: AppSettings.values.webDocks || []

    function save(list) { AppSettings.setValue("webDocks", list) }
    function change(index, key, value) {
        if (!docks[index] || docks[index][key] === value)
            return
        const list = docks.map(d => Object.assign({}, d))
        list[index][key] = value
        save(list)
    }
    function add() {
        const title = name.text.trim(), url = address.text.trim()
        if (url === "")
            return
        save(docks.concat({ id: Date.now().toString(36), title: title !== "" ? title : url, url: url }))
        name.clear()
        address.clear()
    }

    component Field: TextField {
        implicitHeight: 28
        color: Theme.text
        placeholderTextColor: Theme.disabled
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        leftPadding: 8
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: parent.activeFocus ? Theme.accent : Theme.border }
    }

    windowContent: ColumnLayout {
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: qsTr("A web page as a dock, such as a stream's chat or a control page. Signing in is remembered.")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            wrapMode: Text.WordWrap
        }
        ListView {
            id: rows
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: win.docks.length
            delegate: RowLayout {
                required property int index
                readonly property var entry: win.docks[index] || ({})
                width: rows.width
                spacing: 6
                Field {
                    Layout.preferredWidth: 160
                    text: entry.title || ""
                    onEditingFinished: win.change(index, "title", text.trim())
                }
                Field {
                    Layout.fillWidth: true
                    text: entry.url || ""
                    onEditingFinished: win.change(index, "url", text.trim())
                }
                FluxButton {
                    iconName: "remove"; compact: true
                    ToolTip.visible: hovered; ToolTip.text: qsTr("Remove this dock")
                    onClicked: win.save(win.docks.filter((d, i) => i !== index))
                }
            }
        }
        RowLayout {
            spacing: 6
            Field {
                id: name
                Layout.preferredWidth: 160
                placeholderText: qsTr("Name")
                onAccepted: win.add()
            }
            Field {
                id: address
                Layout.fillWidth: true
                placeholderText: qsTr("Address")
                onAccepted: win.add()
            }
            FluxButton { text: qsTr("Add"); compact: true; enabled: address.text.trim() !== ""; onClicked: win.add() }
        }
    }
}

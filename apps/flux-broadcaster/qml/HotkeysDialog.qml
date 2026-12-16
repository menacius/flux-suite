import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Hotkeys: click a key field and press the new combination; Backspace or
 * Delete clears it, Esc leaves it. Keys used twice show in the warning
 * colour. Kept in layouts.json (DockManager). */
Popup {
    id: dialog
    property DockManager manager
    property string capturing: ""

    modal: true
    focus: true
    width: 520
    height: Math.min(640, parent ? parent.height - 80 : 640)
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? (parent.height - height) / 2 : 0
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle { color: Theme.window; radius: 8; border.color: Theme.borderStrong }
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.35) }
    onClosed: capturing = ""

    /* A key event as a sequence Shortcut accepts, or "" for a lone modifier. */
    function sequenceOf(event) {
        const k = event.key
        let name = ""
        if (k >= Qt.Key_A && k <= Qt.Key_Z) name = String.fromCharCode(k)
        else if (k >= Qt.Key_0 && k <= Qt.Key_9) name = String.fromCharCode(k)
        else if (k >= Qt.Key_F1 && k <= Qt.Key_F24) name = "F" + (k - Qt.Key_F1 + 1)
        else {
            const named = {}
            named[Qt.Key_Space] = "Space"; named[Qt.Key_Return] = "Return"; named[Qt.Key_Enter] = "Enter"
            named[Qt.Key_Tab] = "Tab"; named[Qt.Key_Insert] = "Ins"; named[Qt.Key_Home] = "Home"
            named[Qt.Key_End] = "End"; named[Qt.Key_PageUp] = "PgUp"; named[Qt.Key_PageDown] = "PgDown"
            named[Qt.Key_Left] = "Left"; named[Qt.Key_Right] = "Right"; named[Qt.Key_Up] = "Up"
            named[Qt.Key_Down] = "Down"; named[Qt.Key_Pause] = "Pause"; named[Qt.Key_Minus] = "-"
            named[Qt.Key_Equal] = "="; named[Qt.Key_Comma] = ","; named[Qt.Key_Period] = "."
            named[Qt.Key_Slash] = "/"; named[Qt.Key_Semicolon] = ";"; named[Qt.Key_BracketLeft] = "["
            named[Qt.Key_BracketRight] = "]"
            name = named[k] || ""
        }
        if (!name) return ""
        let mods = ""
        if (event.modifiers & Qt.ControlModifier) mods += "Ctrl+"
        if (event.modifiers & Qt.AltModifier) mods += "Alt+"
        if (event.modifiers & Qt.ShiftModifier) mods += "Shift+"
        if (event.modifiers & Qt.MetaModifier) mods += "Meta+"
        return mods + name
    }

    contentItem: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 14
            Text {
                text: qsTr("Hotkeys")
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: 15
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }
            FluxButton {
                text: qsTr("Reset all")
                compact: true
                onClicked: dialog.manager.resetHotkeys()
            }
            FluxButton {
                text: qsTr("Close")
                compact: true
                onClicked: dialog.close()
            }
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.bottomMargin: 8
            text: qsTr("Click a key and press the new combination. Backspace clears it.")
            color: Theme.muted
            wrapMode: Text.WordWrap
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: dialog.manager ? dialog.manager.hotkeyCommands : []
            ScrollBar.vertical: ScrollBar {}
            readonly property var conflicts: dialog.manager ? (dialog.manager.hotkeys, dialog.manager.hotkeyConflicts()) : ({})
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property string key: dialog.manager.hotkeys[modelData.id] || ""
                readonly property bool changed: key !== (dialog.manager.defaultHotkeys[modelData.id] || "")
                readonly property bool capturing: dialog.capturing === modelData.id
                width: ListView.view.width
                height: 36
                color: index % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 10
                    spacing: 8
                    Text {
                        text: row.modelData.label
                        color: Theme.text
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                    }
                    Rectangle {
                        id: field
                        Layout.preferredWidth: 160
                        Layout.preferredHeight: 26
                        radius: 4
                        color: Theme.input
                        border.color: row.capturing ? Theme.accent
                                    : list.conflicts[row.modelData.id] ? Theme.warning : Theme.border
                        focus: row.capturing
                        Text {
                            anchors.centerIn: parent
                            text: row.capturing ? qsTr("Press keys…") : row.key || qsTr("None")
                            color: row.capturing ? Theme.accentText
                                 : list.conflicts[row.modelData.id] ? Theme.warning
                                 : row.key ? Theme.text : Theme.disabled
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                        }
                        TapHandler {
                            onTapped: { dialog.capturing = row.modelData.id; field.forceActiveFocus() }
                        }
                        Keys.onPressed: (event) => {
                            if (!row.capturing) return
                            event.accepted = true
                            if (event.key === Qt.Key_Escape) { dialog.capturing = ""; return }
                            if (event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) {
                                dialog.manager.setHotkey(row.modelData.id, "")
                                dialog.capturing = ""
                                return
                            }
                            const sequence = dialog.sequenceOf(event)
                            if (!sequence) return
                            dialog.manager.setHotkey(row.modelData.id, sequence)
                            dialog.capturing = ""
                        }
                    }
                    FluxButton {
                        iconName: "refresh"
                        compact: true
                        tone: "transparent"
                        opacity: row.changed ? 1 : 0
                        enabled: row.changed
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Back to %1").arg(dialog.manager.defaultHotkeys[row.modelData.id] || qsTr("none"))
                        onClicked: dialog.manager.setHotkey(row.modelData.id, dialog.manager.defaultHotkeys[row.modelData.id] || "")
                    }
                }
            }
        }
    }
}

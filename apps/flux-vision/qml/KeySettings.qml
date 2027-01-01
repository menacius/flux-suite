import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Settings → Keys, as the Broadcaster's hotkeys: every command under its
 * heading, any number of combinations each, a filter by name and one by key.
 * "+" waits for a combination (Esc leaves it), a click on one removes it. */
ColumnLayout {
    id: page
    property string waiting: ""      // the command waiting for keys; "?": the key filter
    property string keyFilter: ""
    spacing: 8
    readonly property var rows: {
        const text = nameFilter.text.trim().toLowerCase()
        const result = []
        for (const group of Commands.groups) {
            const of = Commands.list.map(c => Commands.byId[c.id]).filter(c => c.group === group.id
                && (!text || (group.name + " " + c.text).toLowerCase().includes(text)) && (!keyFilter || c.keys.includes(keyFilter)))
            if (of.length > 0)
                result.push({ header: true, text: group.name, keys: [] }, ...of)
        }
        return result
    }
    function wait(id) { waiting = id; Commands.capturing = id !== ""; if (id !== "") catcher.forceActiveFocus() }
    onVisibleChanged: if (!visible) wait("")
    Item {
        id: catcher
        onActiveFocusChanged: if (!activeFocus) page.wait("")
        Keys.onShortcutOverride: (event) => event.accepted = page.waiting !== ""
        Keys.onPressed: (event) => {
            if (page.waiting === "") return
            event.accepted = true
            if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) { page.wait(""); return }
            const keys = Editor.keyName(event.key, event.modifiers)
            if (keys === "") return
            const id = page.waiting
            page.wait("")
            if (id === "?") page.keyFilter = keys
            else if (!Commands.byId[id].keys.includes(keys)) Commands.keysChosen(id, Commands.byId[id].keys.concat([keys]))
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        SearchField { id: nameFilter; Layout.fillWidth: true; placeholderText: qsTr("Filter by name") }
        FluxButton {
            compact: true
            iconName: "keyboard"
            text: page.waiting === "?" ? qsTr("Press keys…") : page.keyFilter !== "" ? Commands.pretty(page.keyFilter) : qsTr("Filter by key")
            onClicked: page.keyFilter !== "" ? page.keyFilter = "" : page.wait("?")
        }
    }
    FormHint { Layout.fillWidth: true; text: qsTr("Click a key to remove it. Keys that two commands have are marked: neither works until one lets go.") }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
    Column {
        Layout.fillWidth: true
        Repeater {
            model: page.rows
            delegate: Item {
                id: row
                required property var modelData
                required property int index
                readonly property bool header: modelData.header === true
                width: parent.width
                height: header ? 30 : Math.max(30, chips.implicitHeight + 6)
                Text {
                    visible: row.header
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 4
                    text: row.modelData.text
                    color: Theme.accentText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                    font.weight: Font.Bold
                }
                Rectangle { anchors.fill: parent; visible: !row.header; color: row.index % 2 ? Theme.stripe : "transparent" }
                RowLayout {
                    visible: !row.header
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    spacing: 6
                    VisionLabel { Layout.fillWidth: true; text: row.modelData.text }
                    Flow {
                        id: chips
                        Layout.preferredWidth: 230
                        layoutDirection: Qt.RightToLeft
                        spacing: 4
                        FluxButton {
                            readonly property bool now: !row.header && page.waiting === row.modelData.id
                            compact: true
                            implicitHeight: 22
                            iconName: now ? "" : "add"
                            text: now ? qsTr("Press keys…") : ""
                            onClicked: page.wait(row.modelData.id)
                        }
                        Repeater {
                            model: row.modelData.keys
                            delegate: Rectangle {
                                id: chip
                                required property string modelData
                                readonly property bool clash: Commands.clashes[modelData] === true
                                width: chipText.implicitWidth + 14
                                height: 22
                                radius: Theme.r(4)
                                color: chipHover.hovered ? Theme.hover : Theme.input
                                border.color: clash ? Theme.warning : Theme.border
                                Text {
                                    id: chipText
                                    anchors.centerIn: parent
                                    text: Commands.pretty(chip.modelData)
                                    font.strikeout: chipHover.hovered
                                    color: chip.clash ? Theme.warning : Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                }
                                HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: Commands.keysChosen(row.modelData.id, row.modelData.keys.filter(k => k !== chip.modelData)) }
                            }
                        }
                    }
                    FluxButton {
                        compact: true
                        tone: "transparent"
                        iconName: "refresh"
                        opacity: row.modelData.own ? 1 : 0
                        enabled: opacity > 0
                        ToolTip.visible: hovered; ToolTip.text: qsTr("Back to the standard")
                        onClicked: Commands.keysChosen(row.modelData.id, undefined)
                    }
                }
            }
        }
    }
    Item { Layout.fillHeight: true }
}

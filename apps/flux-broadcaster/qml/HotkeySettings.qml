import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Hotkeys, as in OBS: every action under its heading, any number
 * of combinations each, a filter by name and one by key. "+" waits for a
 * combination (Esc leaves it), a click on one removes it. */
ColumnLayout {
    id: page
    property HotkeyActions actions
    property string capturingId: ""     // the action waiting for a key; "?": the key filter
    property string keyFilter: ""
    spacing: 8

    readonly property var conflicts: actions ? (actions.actions, actions.conflicts()) : ({})
    readonly property var rows: {
        const text = nameFilter.text.trim().toLowerCase()
        const result = []
        if (!visible)
            return result       // nothing to rebuild while another page is up
        let group = null
        for (const action of actions ? actions.actions : []) {
            if (text && (action.group + " " + action.label).toLowerCase().indexOf(text) < 0)
                continue
            if (keyFilter && action.keys.indexOf(keyFilter) < 0)
                continue
            if (action.group !== group) {
                group = action.group
                result.push({ header: true, label: group })
            }
            result.push(action)
        }
        return result
    }
    /* A change rebuilds the rows: stay where the list was. */
    property real keptY: 0
    onRowsChanged: Qt.callLater(() => {
        list.forceLayout()
        list.contentY = list.originY + Math.max(0, Math.min(keptY, list.contentHeight - list.height))
    })

    function capture(id) {
        capturingId = id
        list.forceActiveFocus()
        Hotkeys.startCapture()
    }
    function stopCapture() {
        capturingId = ""
        Hotkeys.cancelCapture()
    }
    onVisibleChanged: if (!visible) stopCapture()

    Connections {
        target: Hotkeys
        function onCaptured(combination) {
            const id = page.capturingId
            page.capturingId = ""
            if (!combination)
                return
            if (id === "?") {
                page.keyFilter = combination
                return
            }
            const action = page.actions.byId[id]
            if (!action || action.keys.indexOf(combination) >= 0)
                return
            /* The interface's window shortcuts take keys, not the mouse or lone modifiers. */
            if (action.shortcut && (/Mouse|Media/.test(combination) || /(Ctrl|Alt|Shift|Meta)$/.test(combination)))
                return
            page.actions.setKeys(action, action.keys.concat(combination))
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text {
            text: qsTr("Hotkeys work")
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
        }
        FormChoice { icons: ["check", "app-window", "minimize"];
            readonly property var values: ["always", "background", "focused"]
            Layout.fillWidth: true
            model: [qsTr("Always"), qsTr("Only while Flux Broadcaster has the focus"),
                    qsTr("Only while another program has the focus")]
            currentIndex: Math.max(0, values.indexOf(AppSettings.values.hotkeyFocus))
            onActivated: (i) => AppSettings.setValue("hotkeyFocus", values[i])
        }
    }
    FluxSwitch {
        text: qsTr("Standard keys also work from other programs")
        hint: qsTr("Off: Space, Enter, Ctrl+1 to Ctrl+9 and the other standard keys act only in the main window. On: they act on the broadcast while you type or work elsewhere. The interface's own keys always stay with the window.")
        checked: AppSettings.values.hotkeyStandardGlobal === true
        onToggled: (on) => AppSettings.setValue("hotkeyStandardGlobal", on)
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        TextField {
            id: nameFilter
            Layout.fillWidth: true
            implicitHeight: 28
            placeholderText: qsTr("Filter by name")
            placeholderTextColor: Theme.disabled
            color: Theme.text
            selectByMouse: true
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            leftPadding: 8
            background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: nameFilter.activeFocus ? Theme.accent : Theme.border }
        }
        FluxButton {
            compact: true
            iconName: "keyboard"
            text: page.capturingId === "?" ? qsTr("Press keys…") : page.keyFilter || qsTr("Filter by key")
            onClicked: page.keyFilter ? page.keyFilter = "" : page.capture("?")
        }
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        text: qsTr("Keys you set also work from other programs. Click a key to remove it. Scenes, sources, keys, graphics and transitions keep theirs with the scene collection, outputs with the profile.")
    }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: page.rows
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        onMovementEnded: page.keptY = contentY - originY
        delegate: Item {
            id: row
            required property var modelData
            required property int index
            readonly property bool header: modelData.header === true
            readonly property bool clash: !header && page.conflicts[modelData.id] === true
            width: ListView.view.width - 12
            height: header ? 30 : Math.max(30, chips.implicitHeight + 6)

            Text {
                visible: row.header
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 4
                text: row.header ? row.modelData.label : ""
                color: Theme.accentText
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
            }
            Rectangle {
                anchors.fill: parent
                visible: !row.header
                color: row.index % 2 ? Theme.stripe : "transparent"
            }
            RowLayout {
                visible: !row.header
                anchors.fill: parent
                anchors.leftMargin: 8
                spacing: 6
                Text {
                    text: row.modelData.label
                    color: Theme.text
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                Flow {
                    id: chips
                    Layout.preferredWidth: 230
                    Layout.alignment: Qt.AlignVCenter
                    layoutDirection: Qt.RightToLeft
                    spacing: 4
                    FluxButton {
                        visible: !row.header
                        compact: true
                        implicitHeight: 22
                        iconName: page.capturingId === row.modelData.id ? "" : "add"
                        text: page.capturingId === row.modelData.id ? qsTr("Press keys…") : ""
                        onClicked: { page.keptY = list.contentY - list.originY; page.capture(row.modelData.id) }
                    }
                    Repeater {
                        model: row.header ? [] : row.modelData.keys
                        delegate: Rectangle {
                            id: chip
                            required property string modelData
                            width: chipText.implicitWidth + 14
                            height: 22
                            radius: Theme.r(4)
                            color: chipHover.hovered ? Theme.hover : Theme.input
                            border.color: row.clash ? Theme.warning : Theme.border
                            Text {
                                id: chipText
                                anchors.centerIn: parent
                                text: chip.modelData
                                font.strikeout: chipHover.hovered
                                color: row.clash ? Theme.warning : Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.smallFontSize
                            }
                            HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: {
                                    page.keptY = list.contentY - list.originY
                                    page.actions.setKeys(row.modelData, row.modelData.keys.filter(k => k !== chip.modelData))
                                }
                            }
                        }
                    }
                }
                FluxButton {
                    compact: true
                    tone: "transparent"
                    iconName: "refresh"
                    opacity: !row.header && row.modelData.stored ? 1 : 0
                    enabled: opacity > 0
                    ToolTip.visible: hovered; ToolTip.text: qsTr("Back to the standard")
                    onClicked: { page.keptY = list.contentY - list.originY; page.actions.reset(row.modelData) }
                }
            }
        }
    }
}

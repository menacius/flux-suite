import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Ctrl+K: every action of the window by name. The commands come from
 * provider() when the palette opens: a list of { label, group, shortcut,
 * icon, enabled, run }. Type to filter (every word must match, accents
 * ignored), arrows to move, Enter to run, Esc to close. */
Popup {
    id: root
    property var provider: function () { return [] }
    property var commands: []
    property var matches: []
    property int current: 0

    modal: true
    focus: true
    width: Math.min(620, parent ? parent.width - 80 : 620)
    height: Math.min(contentColumn.implicitHeight + 2 * padding, parent ? parent.height * 0.7 : 480)
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? Math.max(40, parent.height * 0.12) : 40
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        color: Theme.window
        radius: Theme.r(8)
        border.color: Theme.borderStrong
    }
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.35) }

    function fold(text) {
        let s = String(text || "").toLowerCase()
        try { s = s.normalize("NFD").replace(/[̀-ͯ]/g, "") } catch (e) {}
        return s
    }
    function refilter() {
        const words = fold(search.text).split(/\s+/).filter(w => w.length > 0)
        const scored = []
        for (let i = 0; i < commands.length; ++i) {
            const c = commands[i]
            const label = fold(c.label)
            const haystack = label + " " + fold(c.group)
            let ok = true
            for (const w of words)
                if (haystack.indexOf(w) < 0) { ok = false; break }
            if (!ok) continue
            /* Label prefix first, then label hits, then group hits; keep the
             * provider's order otherwise. */
            let score = i
            if (words.length > 0) {
                if (label.startsWith(words[0])) score -= 20000
                else if (label.indexOf(words[0]) >= 0) score -= 10000
            }
            if (c.enabled === false) score += 40000
            scored.push({ c: c, score: score })
        }
        scored.sort((a, b) => a.score - b.score)
        matches = scored.map(s => s.c)
        current = matches.length > 0 ? 0 : -1
        list.positionViewAtBeginning()
    }
    function runCurrent() {
        if (current < 0 || current >= matches.length) return
        const c = matches[current]
        if (c.enabled === false) return
        close()
        c.run()
    }
    function move(delta) {
        if (matches.length === 0) return
        current = (current + delta + matches.length) % matches.length
        list.positionViewAtIndex(current, ListView.Contain)
    }

    onAboutToShow: {
        commands = provider()
        search.text = ""
        refilter()
        search.forceActiveFocus()
    }

    contentItem: ColumnLayout {
        id: contentColumn
        spacing: 0

        TextField {
            id: search
            Layout.fillWidth: true
            implicitHeight: 46
            leftPadding: 16
            rightPadding: 16
            placeholderText: qsTr("Type a command, scene, output or title")
            placeholderTextColor: Theme.disabled
            color: Theme.bright
            selectedTextColor: Theme.bright
            selectionColor: Theme.selection
            font.family: Theme.fontFamily
            font.pixelSize: Theme.titleFontSize
            background: Item {}
            onTextChanged: root.refilter()
            Keys.onUpPressed: root.move(-1)
            Keys.onDownPressed: root.move(1)
            Keys.onReturnPressed: root.runCurrent()
            Keys.onEnterPressed: root.runCurrent()
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_PageDown) { root.move(8); event.accepted = true }
                else if (event.key === Qt.Key_PageUp) { root.move(-8); event.accepted = true }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 420)
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            clip: true
            model: root.matches
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool chosen: index === root.current
                readonly property bool usable: modelData.enabled !== false
                width: ListView.view.width
                height: 34
                color: chosen ? Theme.selection : "transparent"
                HoverHandler {
                    onHoveredChanged: if (hovered) root.current = row.index
                }
                TapHandler { onTapped: { root.current = row.index; root.runCurrent() } }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 10
                    FluxIcon {
                        name: row.modelData.icon || "settings"
                        size: 16
                        color: !row.usable ? Theme.disabled : row.chosen ? Theme.accentBright : Theme.muted
                    }
                    Text {
                        text: row.modelData.label
                        color: !row.usable ? Theme.disabled : row.chosen ? Theme.bright : Theme.text
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize + 1
                    }
                    Text {
                        text: row.modelData.group || ""
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    /* The hotkey, one key cap per part. */
                    Row {
                        spacing: 3
                        visible: !!row.modelData.shortcut
                        Repeater {
                            model: row.modelData.shortcut ? String(row.modelData.shortcut).split("+") : []
                            delegate: Rectangle {
                                required property string modelData
                                width: Math.max(20, keyText.implicitWidth + 10)
                                height: 20
                                radius: Theme.r(4)
                                color: Theme.raised
                                border.color: Theme.borderStrong
                                Text {
                                    id: keyText
                                    anchors.centerIn: parent
                                    text: modelData
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                }
                            }
                        }
                    }
                }
            }
        }
        Text {
            visible: root.matches.length === 0
            Layout.fillWidth: true
            Layout.margins: 16
            text: qsTr("No matching command")
            color: Theme.muted
            horizontalAlignment: Text.AlignHCenter
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* What the sequence's graphics say, in the order they come: Flux Motion's
 * graphics and the text clips, each changed where it stands. */
Item {
    id: root
    property var texts: []
    /* The one being written in stays, whatever is searched for. */
    property var writing: 0
    readonly property string wanted: search.text.trim().toLowerCase()
    readonly property var shown: wanted === "" ? texts : texts.filter(t => t.id === writing || t.name.toLowerCase().includes(wanted) || has(t))
    readonly property int found: wanted === "" ? 0 : texts.filter(t => !t.locked && has(t)).length
    function has(entry) { return entry.fields.some(f => f.text.toLowerCase().includes(wanted)) }
    function read() { if (visible) texts = Editor.texts() }
    onVisibleChanged: read()
    Component.onCompleted: read()
    Connections {
        target: Editor
        function onSequenceChanged() { root.read() }
        function onMediaChanged() { root.read() }
        function onSelectionChanged() {
            const id = Editor.clip.id, at = root.shown.findIndex(t => t.id === id)
            if (at >= 0 && root.writing !== id) list.positionViewAtIndex(at, ListView.Contain)
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        SearchField { id: search; Layout.fillWidth: true; placeholderText: qsTr("Search the texts") }
        RowLayout {
            visible: root.found > 0
            spacing: 6
            FormField { id: instead; Layout.fillWidth: true; placeholderText: qsTr("Replace with"); onAccepted: replaceAll.clicked() }
            FluxButton { id: replaceAll; compact: true; text: qsTr("Replace all"); onClicked: Editor.replaceTexts(search.text.trim(), instead.text) }
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            boundsBehavior: Flickable.StopAtBounds
            model: root.shown.length
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int index
                readonly property var entry: root.shown[index] || ({ id: 0, name: "", track: "", from: "", to: "", kind: "", fields: [] })
                readonly property bool now: Editor.position >= entry.start && Editor.position < entry.end
                function show() { Editor.showText(entry.id) }
                width: list.width - 8
                height: inside.implicitHeight + 12
                radius: Theme.r(6)
                color: Editor.clip.id === entry.id ? Theme.selection : hover.hovered ? Theme.hover : Theme.raised
                border.color: now ? Theme.accent : Theme.border
                HoverHandler { id: hover }
                TapHandler { onTapped: { list.forceActiveFocus(); row.show() } }
                ColumnLayout {
                    id: inside
                    x: 8; y: 6
                    width: parent.width - 14
                    spacing: 4
                    RowLayout {
                        spacing: 6
                        FluxIcon { name: "source-title"; size: 13; color: row.entry.kind === "text" ? Theme.muted : Theme.accent }
                        VisionLabel { text: row.entry.from + " – " + row.entry.to; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; color: Theme.muted }
                        VisionLabel { Layout.fillWidth: true; Layout.minimumWidth: 0; text: row.entry.name; color: Theme.muted; font.pixelSize: Theme.smallFontSize; horizontalAlignment: Text.AlignRight }
                        VisionLabel { text: row.entry.track; color: Theme.muted; font.pixelSize: Theme.smallFontSize }
                        FluxIcon { visible: !!row.entry.locked; name: "lock"; size: 11; color: Theme.muted }
                        IconToggle {
                            opacity: hover.hovered && !row.entry.locked ? 1 : 0; enabled: opacity > 0; size: 13
                            name: row.entry.kind === "text" ? "fxm-export" : "edit"
                            onClicked: if (row.entry.kind === "text") Editor.textToMotion(row.entry.id); else Editor.editTitle(row.entry.media)
                            ToolTip.visible: hovered; ToolTip.delay: 600
                            ToolTip.text: row.entry.kind === "text" ? qsTr("Make it a Flux Motion graphic") : qsTr("Edit in Flux Motion")
                        }
                    }
                    Repeater {
                        model: row.entry.fields.length
                        delegate: RowLayout {
                            id: line
                            required property int index
                            readonly property var field: row.entry.fields[index] || ({ id: "", name: "", text: "" })
                            spacing: 6
                            Layout.fillWidth: true
                            VisionLabel {
                                visible: row.entry.fields.length > 1
                                Layout.preferredWidth: Math.min(110, inside.width * 0.32)
                                Layout.alignment: Qt.AlignTop
                                Layout.topMargin: 5
                                text: line.field.name; color: Theme.muted; font.pixelSize: Theme.smallFontSize
                            }
                            TextArea {
                                id: words
                                /* Which one this is, for as long as it is written in. */
                                property var clip: 0
                                property string key: ""
                                Layout.fillWidth: true
                                text: line.field.text
                                readOnly: !!row.entry.locked
                                wrapMode: TextArea.Wrap
                                color: readOnly ? Theme.muted : Theme.text
                                selectedTextColor: Theme.bright
                                selectionColor: Theme.selection
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                                selectByMouse: true
                                padding: 5
                                background: Rectangle { radius: Theme.r(4); color: Theme.input; border.color: words.activeFocus ? Theme.accent : Theme.border }
                                function keep() { if (typed.running) { typed.stop(); Editor.setText(clip, key, text) } }
                                Timer { id: typed; interval: 300; onTriggered: Editor.setText(words.clip, words.key, words.text) }
                                onTextChanged: if (activeFocus && clip && text !== line.field.text) typed.restart()
                                onActiveFocusChanged: {
                                    if (activeFocus) {
                                        clip = row.entry.id
                                        key = line.field.id
                                        root.writing = clip
                                        row.show()
                                    } else if (clip) {
                                        keep()
                                        Editor.endStep()
                                        if (root.writing === clip) root.writing = 0
                                        clip = 0
                                        text = Qt.binding(() => line.field.text)
                                    }
                                }
                                Component.onDestruction: if (clip) keep()
                                /* From one to the next, as in a table. */
                                Keys.onTabPressed: nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)
                                Keys.onBacktabPressed: nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
                                Keys.onEscapePressed: focus = false
                            }
                        }
                    }
                }
            }
            VisionLabel {
                visible: list.count === 0
                anchors.centerIn: parent
                width: parent.width - 30
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.muted
                text: root.texts.length > 0 ? qsTr("Nothing found.") : qsTr("The texts of the sequence's graphics and text clips come here, in their order.")
            }
        }
    }
}

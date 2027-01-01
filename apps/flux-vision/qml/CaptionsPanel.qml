import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The sequence's captions: what each says and when; and how they look. */
Item {
    id: root
    property bool styling: false
    signal colorRequested(Item anchor, string value, string title, var done)
    readonly property var captions: Editor.captions
    function edit(id) {
        const at = captions.findIndex(c => c.id === id)
        if (at < 0) return
        list.positionViewAtIndex(at, ListView.Contain)
        const row = list.itemAtIndex(at)
        if (row) row.edit()
    }
    Connections {
        target: Editor
        function onCaptionChanged() {
            const at = root.captions.findIndex(c => c.id === Editor.caption)
            if (at >= 0) list.positionViewAtIndex(at, ListView.Contain)
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        /* How they look */
        ColumnLayout {
            id: look
            visible: root.styling
            Layout.fillWidth: true
            spacing: 6
            readonly property var of: Editor.captionLook
            component Swatch: Rectangle {
                id: swatch
                property string key
                property string title
                implicitWidth: 30; implicitHeight: 24; radius: Theme.r(4)
                color: look.of[key]
                border.color: Theme.borderStrong
                HoverHandler { id: swatchHover; cursorShape: Qt.PointingHandCursor }
                ToolTip.visible: swatchHover.hovered; ToolTip.delay: 600; ToolTip.text: title
                TapHandler { onTapped: root.colorRequested(swatch, String(swatch.color), swatch.title, c => Editor.setCaptionLook(swatch.key, String(c), true)) }
            }
            component Dial: RowLayout {
                id: dial
                property string key
                property string title
                property real from: 0
                property real to: 100
                Layout.fillWidth: true
                spacing: 6
                VisionLabel { text: dial.title; color: Theme.muted; Layout.preferredWidth: 96 }
                FluxSlider {
                    Layout.fillWidth: true
                    from: dial.from; to: dial.to; stepSize: 1
                    value: Number(look.of[dial.key])
                    property bool dragged: false
                    onMoved: { dragged = pressed; Editor.setCaptionLook(dial.key, String(Math.round(value)), pressed) }
                    onPressedChanged: if (!pressed && dragged) { dragged = false; Editor.setCaptionLook(dial.key, String(Math.round(value))) }
                }
                VisionLabel { text: look.of[dial.key]; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; Layout.preferredWidth: 30; horizontalAlignment: Text.AlignRight }
            }
            RowLayout {
                spacing: 6
                FormChoice { id: fonts; Layout.fillWidth: true; iconName: "source-title"; model: Editor.fonts(); currentIndex: model.indexOf(look.of.font); onActivated: (i) => { const name = model[i]; currentIndex = Qt.binding(() => model.indexOf(look.of.font)); Editor.setCaptionLook("font", name) } }
                LetterToggle { letter: "B"; on: look.of.bold === "1"; tip: qsTr("Bold"); onClicked: Editor.setCaptionLook("bold", look.of.bold === "1" ? "0" : "1") }
                LetterToggle { letter: "I"; on: look.of.italic === "1"; tip: qsTr("Italic"); onClicked: Editor.setCaptionLook("italic", look.of.italic === "1" ? "0" : "1") }
                Swatch { key: "color"; title: qsTr("Colour") }
            }
            Dial { key: "size"; title: qsTr("Size"); from: 16; to: 140 }
            RowLayout {
                spacing: 6
                FormCheck { checked: look.of.box === "1"; onClicked: { const on = checked; checked = Qt.binding(() => look.of.box === "1"); Editor.setCaptionLook("box", on ? "1" : "0") } }
                Dial { key: "box_opacity"; title: qsTr("Background") }
                Swatch { key: "box_color"; title: qsTr("Background colour") }
            }
            RowLayout {
                spacing: 6
                Dial { key: "stroke"; title: qsTr("Outline"); to: 20 }
                Swatch { key: "stroke_color"; title: qsTr("Outline colour") }
            }
            Dial { key: "shadow"; title: qsTr("Shadow") }
            SettingChoice {
                Layout.fillWidth: true
                iconName: "center-v"
                options: [{ id: "bottom", label: qsTr("At the bottom") }, { id: "middle", label: qsTr("In the middle") }, { id: "top", label: qsTr("At the top") }]
                value: look.of.place
                onChosen: (id) => Editor.setCaptionLook("place", id)
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            boundsBehavior: Flickable.StopAtBounds
            model: root.captions.length
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int index
                readonly property var caption: root.captions[index] || ({ id: 0, text: "", from: "", to: "", speed: 0 })
                readonly property bool now: Editor.position >= caption.start && Editor.position < caption.end
                function edit() { words.forceActiveFocus(); words.selectAll() }
                width: list.width - 8
                height: inside.implicitHeight + 12
                radius: Theme.r(6)
                color: Editor.caption === caption.id ? Theme.selection : hover.hovered ? Theme.hover : Theme.raised
                border.color: now ? Theme.accent : Theme.border
                HoverHandler { id: hover }
                TapHandler { onTapped: { Editor.caption = row.caption.id; Editor.seek(row.caption.start) } }
                ColumnLayout {
                    id: inside
                    x: 8; y: 6
                    width: parent.width - 14
                    spacing: 4
                    RowLayout {
                        spacing: 4
                        component Time: FormField {
                            property string edge
                            property string shown
                            implicitWidth: 96
                            implicitHeight: 22
                            text: shown
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            onAccepted: { Editor.moveCaption(row.caption.id, edge, text); text = Qt.binding(() => shown); focus = false }
                            onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => shown)
                        }
                        Time { edge: "start"; shown: row.caption.from }
                        VisionLabel { text: "–"; color: Theme.muted }
                        Time { edge: "end"; shown: row.caption.to }
                        Item { Layout.fillWidth: true }
                        /* More than one reads easily. */
                        VisionLabel { visible: row.caption.speed > 20; text: qsTr("%1 letters/s").arg(Math.round(row.caption.speed)); color: Theme.warning; font.pixelSize: Theme.smallFontSize }
                        IconToggle { opacity: hover.hovered && row.index + 1 < list.count ? 1 : 0; enabled: opacity > 0; name: "link"; size: 13; onClicked: Editor.joinCaption(row.caption.id)
                            ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Join with the next caption") }
                        IconToggle { opacity: hover.hovered ? 1 : 0; name: "remove"; size: 13; onClicked: Editor.removeCaption(row.caption.id)
                            ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Remove") }
                    }
                    TextArea {
                        id: words
                        Layout.fillWidth: true
                        text: row.caption.text
                        wrapMode: TextArea.Wrap
                        color: Theme.text
                        selectedTextColor: Theme.bright
                        selectionColor: Theme.selection
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        selectByMouse: true
                        padding: 4
                        background: Rectangle { radius: Theme.r(4); color: words.activeFocus ? Theme.input : "transparent"; border.color: words.activeFocus ? Theme.accent : "transparent" }
                        onTextChanged: if (activeFocus && text !== row.caption.text) Editor.setCaption(row.caption.id, text)
                        onActiveFocusChanged: {
                            if (activeFocus) Editor.caption = row.caption.id
                            else { Editor.endStep(); text = Qt.binding(() => row.caption.text) }
                        }
                        Keys.onEscapePressed: focus = false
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
                text: qsTr("No captions. Add one at the playhead, or import a .srt or .vtt file.")
            }
        }
    }
}

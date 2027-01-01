import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Which of a copied clip's properties the chosen clips take. */
FluxDialog {
    id: dialog
    property var info: ({})
    property var ticked: ({ video: [], audio: [] })
    property bool replace: false
    readonly property var sides: [{ id: "video", name: qsTr("Picture") }, { id: "audio", name: qsTr("Sound") }].filter(s => (info[s.id] || []).length > 0)
    readonly property bool effects: ["video", "audio"].some(s => ticked[s].some(id => id.startsWith("effect:")))
    function show() {
        if (!Editor.canPasteAttributes) { Editor.complainOf(qsTr("Copy a clip, or its properties, first.")); return }
        info = Editor.attributes()
        if (!info.count) { Editor.complainOf(qsTr("Choose the clips that will take them.")); return }
        if (!sides.length) { Editor.complainOf(qsTr("What was copied does not fit the chosen clips.")); return }
        const next = {}
        for (const side of ["video", "audio"]) next[side] = (info[side] || []).filter(r => r.on).map(r => r.id)
        ticked = next
        open()
    }
    function turn(side, id) {
        const next = Object.assign({}, ticked)
        next[side] = next[side].includes(id) ? next[side].filter(i => i !== id) : next[side].concat([id])
        ticked = next
    }
    title: qsTr("Paste properties")
    acceptText: qsTr("Paste")
    width: 440
    acceptEnabled: ticked.video.length + ticked.audio.length > 0
    onAccepted: Editor.pasteAttributes({ video: ticked.video, audio: ticked.audio, replace: replace })
    contentItem: ColumnLayout {
        spacing: 10
        VisionLabel {
            Layout.fillWidth: true
            color: Theme.muted
            text: qsTr("From “%1” to %n clip(s)", "", dialog.info.count || 0).arg(dialog.info.from || "")
        }
        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(rows.implicitHeight, 420)
            contentHeight: rows.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: rows
                width: parent.width
                spacing: 2
                Repeater {
                    model: dialog.sides
                    delegate: ColumnLayout {
                        id: part
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 2
                        VisionLabel { Layout.topMargin: 6; text: part.modelData.name; color: Theme.bright; font.weight: Font.DemiBold }
                        Repeater {
                            model: dialog.info[part.modelData.id] || []
                            delegate: FormCheck {
                                required property var modelData
                                Layout.fillWidth: true
                                implicitHeight: 28
                                text: modelData.name
                                checked: dialog.ticked[part.modelData.id].includes(modelData.id)
                                onClicked: { dialog.turn(part.modelData.id, modelData.id); checked = Qt.binding(() => dialog.ticked[part.modelData.id].includes(modelData.id)) }
                            }
                        }
                    }
                }
            }
        }
        Rectangle { visible: dialog.effects; Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        FluxSwitch {
            visible: dialog.effects
            text: qsTr("In place of the effects that are there")
            checked: dialog.replace
            onToggled: (on) => dialog.replace = on
        }
    }
}

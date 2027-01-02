import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

/* Everything about the chosen clip or transition. */
Item {
    id: root
    signal channelsRequested()
    signal pasteRequested()
    signal colorRequested(Item anchor, string value, string title, var done)
    property var closed: ({})
    function fits(section) {
        const from = Editor.copied[Editor.clip.video ? "video" : "audio"]
        if (!from) return false
        return section.effect > 0 ? from.effects.includes(section.kind)
             : from.keys.length ? section.rows.some(r => from.keys.includes(r.key)) : from.whole
    }

    FileDialog {
        id: fileDialog
        property var param: ({})
        title: param.dialogTitle || qsTr("Choose a file")
        nameFilters: [param.nameFilter || (param.type === "image" ? qsTr("Pictures (*.png *.jpg *.jpeg *.webp *.bmp)") : qsTr("Cube LUTs (*.cube)")), qsTr("All files (*)")]
        onAccepted: Editor.setValue(param.key, decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }
    Column {
        visible: Editor.form.length === 0
        anchors.centerIn: parent
        width: parent.width - 60
        VisionLabel { width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; color: Theme.muted; text: qsTr("Choose a clip or a transition in the timeline.") }
    }
    ColumnLayout {
        visible: Editor.form.length > 0
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            Layout.leftMargin: 12
            spacing: 8
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                VisionLabel { Layout.fillWidth: true; text: Editor.clip.name || ""; color: Theme.bright; font.weight: Font.DemiBold }
                VisionLabel {
                    Layout.fillWidth: true
                    color: Theme.muted
                    font.pixelSize: Theme.smallFontSize
                    text: Editor.clip.transition ? qsTr("Transition")
                        : [Editor.clip.lengthText, Math.abs(Editor.clip.speed - 100) > 0.01 ? Number(Editor.clip.speed).toFixed(0) + "%" : "", Editor.selectedCount > 1 ? qsTr("%n clip(s) chosen", "", Editor.selectedCount) : ""].filter(t => t).join("   ")
                }
            }
            IconButton { visible: !!Editor.clip.id && !Editor.clip.transition; iconName: "copy"; tip: qsTr("Copy the clip's properties"); keys: Commands.shown.copyAttributes; onClicked: Editor.copyAttributes() }
            IconButton { visible: !!Editor.clip.id && !Editor.clip.transition; iconName: "clipboard"; tip: qsTr("Paste properties…"); keys: Commands.shown.pasteAttributes; enabled: Editor.canPasteAttributes; onClicked: root.pasteRequested() }
            IconButton { visible: !!Editor.clip.sound; iconName: "volume"; tip: qsTr("Audio channels…"); keys: Commands.shown.channels; onClicked: root.channelsRequested() }
            FluxButton { visible: Editor.clip.kind === "title"; compact: true; iconName: "edit"; text: qsTr("Flux Motion"); onClicked: Editor.editTitle(Editor.clip.media)
                ToolTip.visible: hovered; ToolTip.text: qsTr("Edit the graphic in Flux Motion. The clip follows when it is saved.") }
        }
        FormTabs {
            visible: !!Editor.clip.picture && !!Editor.clip.sound
            Layout.leftMargin: 8
            controlled: true
            labels: [qsTr("Picture"), qsTr("Sound")]
            current: Editor.clip.video ? 0 : 1
            onPicked: (index) => Editor.showSide(index === 1)
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: groups.implicitHeight + 16
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            property real kept: 0
            onContentYChanged: if (contentHeight > height) kept = contentY
            Column {
                id: groups
                x: 12
                y: 8
                width: flick.width - 28
                spacing: 6
                Repeater {
                    model: Editor.form
                    onModelChanged: Qt.callLater(() => flick.contentY = Math.min(flick.kept, Math.max(0, flick.contentHeight - flick.height)))
                    delegate: Column {
                        id: group
                        required property var modelData
                        required property int index
                        readonly property string name: modelData.title
                        readonly property bool open: !root.closed[name]
                        width: groups.width
                        spacing: 4
                        Rectangle {
                            width: parent.width
                            height: 28
                            radius: Theme.r(4)
                            color: headHover.hovered ? Theme.hover : Theme.raised
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 4
                                spacing: 6
                                Text { text: group.open ? "▾" : "▸"; color: Theme.muted; font.pixelSize: Theme.fontSize }
                                FluxIcon { name: group.modelData.icon; size: 15; color: group.modelData.effect && !group.modelData.enabled ? Theme.disabled : Theme.muted }
                                VisionLabel { Layout.fillWidth: true; text: group.name; font.weight: Font.DemiBold; color: group.modelData.effect && !group.modelData.enabled ? Theme.disabled : Theme.text }
                                Row {
                                    visible: !!Editor.clip.id && !Editor.clip.transition
                                    IconToggle { name: "copy"; size: 13; ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Copy “%1”, for other clips").arg(group.name); onClicked: Editor.copySection(group.index) }
                                    IconToggle { id: paste; readonly property bool fits: root.fits(group.modelData); name: "clipboard"; size: 13; on: fits; ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: fits ? qsTr("Paste here what was copied") : qsTr("Copy the same section of a clip first"); onClicked: if (fits) Editor.pasteSection(group.index) }
                                }
                                Row {
                                    visible: group.modelData.effect > 0
                                    IconToggle { name: "move-up"; size: 13; onClicked: Editor.moveEffect(group.modelData.effect, -1) }
                                    IconToggle { name: "move-down"; size: 13; onClicked: Editor.moveEffect(group.modelData.effect, 1) }
                                    IconToggle { name: "visible"; size: 14; on: !!group.modelData.enabled; onClicked: Editor.toggleEffect(group.modelData.effect) }
                                    IconToggle { name: "remove"; size: 14; onClicked: Editor.removeEffect(group.modelData.effect) }
                                }
                            }
                            HoverHandler { id: headHover }
                            TapHandler { onTapped: { const next = Object.assign({}, root.closed); next[group.name] = group.open; root.closed = next } }
                        }
                        ColumnLayout {
                            visible: group.open
                            width: parent.width
                            spacing: 5
                            Repeater {
                                model: group.open ? group.modelData.rows : []
                                delegate: ParamRow {
                                    required property var modelData
                                    param: modelData
                                    values: Editor.values
                                    keyed: Editor.keyed
                                    Layout.leftMargin: 4
                                    onFileRequested: (param) => { fileDialog.param = param; fileDialog.open() }
                                    onColorRequested: (anchor, value, title, done) => root.colorRequested(anchor, value, title, done)
                                }
                            }
                            Text {
                                id: problem
                                readonly property string file: Editor.values["t:" + group.modelData.effect + ":file"] || group.modelData.shader || ""
                                visible: text !== ""
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: "#ff7a7a"
                                font.family: Theme.monoFamily
                                font.pixelSize: Theme.smallFontSize
                                Timer { interval: 700; repeat: true; running: !!group.modelData.shader && root.visible; onTriggered: problem.text = Editor.shaderError(problem.file) }
                            }
                        }
                    }
                }
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Stream, recording and encoder settings. Encoder settings apply the next
 * time the encoders start (when no output is running). */
Popup {
    id: settingsPopup
    width: 560
    height: Math.min(body.implicitHeight + 32, parent ? parent.height - 80 : 700)
    anchors.centerIn: Overlay.overlay
    padding: 16
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    readonly property var s: OutputController.settings
    readonly property bool locked: OutputController.encoder.active === true

    background: Rectangle { color: Theme.window; radius: 8; border.color: Theme.borderStrong }
    Overlay.modal: Rectangle { color: "#99000000" }

    FolderDialog {
        id: folderDialog
        title: qsTr("Recordings folder")
        onAccepted: OutputController.setSetting("recordFolder", selectedFolder)
    }

    component SectionTitle: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.Bold
        font.letterSpacing: 0.8
        font.capitalization: Font.AllUppercase
        Layout.topMargin: 8
    }
    component Label: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        Layout.preferredWidth: 150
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
        selectByMouse: true
        Layout.fillWidth: true
        background: Rectangle { radius: 4; color: Theme.input; border.color: parent.activeFocus ? Theme.accent : Theme.border }
    }
    component Choice: ComboBox {
        id: combo
        property string settingKey
        property var values: []
        implicitHeight: 28
        Layout.fillWidth: true
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        currentIndex: Math.max(0, values.indexOf(settingsPopup.s[settingKey]))
        onActivated: (i) => OutputController.setSetting(settingKey, values[i])
        background: Rectangle { radius: 4; color: combo.enabled ? Theme.input : Theme.gutter; border.color: combo.activeFocus ? Theme.accent : Theme.border }
        contentItem: Text {
            leftPadding: 8
            text: combo.displayText
            color: combo.enabled ? Theme.text : Theme.disabled
            font: combo.font
            verticalAlignment: Text.AlignVCenter
        }
        delegate: ItemDelegate {
            required property int index
            required property var modelData
            width: combo.width
            text: modelData
            font: combo.font
            highlighted: combo.highlightedIndex === index
            contentItem: Text { text: modelData; color: Theme.text; font: combo.font; verticalAlignment: Text.AlignVCenter }
            background: Rectangle { color: highlighted ? Theme.selection : Theme.raised }
        }
        popup.background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: 4 }
    }

    contentItem: Flickable {
        contentHeight: body.implicitHeight
        clip: true
        ColumnLayout {
            id: body
            width: parent.width
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                Text { text: qsTr("Output settings"); color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 16; font.weight: Font.DemiBold; Layout.fillWidth: true }
                FluxButton { text: qsTr("Done"); compact: true; tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright; onClicked: settingsPopup.close() }
            }

            SectionTitle { text: qsTr("Stream") }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Server") }
                Field {
                    text: settingsPopup.s.streamServer || ""
                    placeholderText: "rtmp://live.twitch.tv/app  ·  rtmps://a.rtmp.youtube.com/live2  ·  srt://host:port"
                    onEditingFinished: OutputController.setSetting("streamServer", text)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Stream key") }
                Field {
                    echoMode: TextInput.Password
                    placeholderText: OutputController.hasStreamKey ? qsTr("Saved (encrypted) — type to replace") : qsTr("From your platform's dashboard")
                    onEditingFinished: if (text !== "") { OutputController.setStreamKey(text); text = "" }
                }
            }

            SectionTitle { text: qsTr("Recording") }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Folder") }
                Field { text: settingsPopup.s.recordFolder || ""; readOnly: true }
                FluxButton { iconName: "folder"; compact: true; onClicked: folderDialog.open() }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Container") }
                Choice {
                    settingKey: "recordFormat"
                    values: ["mkv", "mp4"]
                    model: [qsTr("MKV (survives a crash)"), qsTr("MP4 (fragmented)")]
                }
            }

            SectionTitle { text: qsTr("Video encoder (NVENC)") }
            Text {
                visible: !OutputController.encoderAvailable
                text: OutputController.encoderProblem
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Text {
                visible: settingsPopup.locked
                text: qsTr("The encoder is running: changes apply the next time it starts.")
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Codec") }
                Choice { settingKey: "codec"; values: ["h264", "hevc", "av1"]; model: ["H.264", "HEVC (H.265)", "AV1"] }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Rate control") }
                Choice {
                    settingKey: "rateControl"
                    values: ["cbr", "vbr", "cqp"]
                    model: [qsTr("CBR (streaming)"), qsTr("VBR"), qsTr("Constant quality (recording)")]
                }
            }
            NumberField {
                Layout.fillWidth: true
                visible: settingsPopup.s.rateControl !== "cqp"
                label: qsTr("Bitrate")
                suffix: "kbps"
                value: settingsPopup.s.bitrate || 6000
                onCommitted: (v) => OutputController.setSetting("bitrate", Math.round(v))
            }
            NumberField {
                Layout.fillWidth: true
                visible: settingsPopup.s.rateControl === "cqp"
                label: qsTr("Quality (CQ, lower is better)")
                value: settingsPopup.s.cq || 20
                onCommitted: (v) => OutputController.setSetting("cq", Math.round(v))
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Preset") }
                Choice {
                    settingKey: "preset"
                    values: [1, 2, 3, 4, 5, 6, 7]
                    model: [qsTr("P1 (fastest)"), "P2", "P3", "P4", qsTr("P5 (default)"), "P6", qsTr("P7 (best quality)")]
                }
            }
            NumberField {
                Layout.fillWidth: true
                label: qsTr("Keyframe interval")
                suffix: "s"
                value: settingsPopup.s.keyframeSeconds || 2
                onCommitted: (v) => OutputController.setSetting("keyframeSeconds", v)
            }

            SectionTitle { text: qsTr("Audio encoder (AAC)") }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Bitrate") }
                Choice {
                    settingKey: "audioBitrate"
                    values: [96, 128, 160, 192, 256, 320]
                    model: ["96 kbps", "128 kbps", qsTr("160 kbps (default)"), "192 kbps", "256 kbps", "320 kbps"]
                }
            }
        }
    }
}

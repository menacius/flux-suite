import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The encoding profiles: the built-in ones to look at and copy, the user's
 * own to make, change and remove. A change to a profile does not reach the
 * outputs it was chosen for: they keep the settings they were given. */
FluxWindow {
    id: window
    property string chosen
    title: qsTr("Encoding profiles")
    width: 820
    height: 620
    minimumWidth: 700
    minimumHeight: 460
    padding: 0

    function edit(id) { if (id) chosen = id; open(); showChosen() }
    function showChosen() {
        Qt.callLater(() => {
            const i = window.profiles.findIndex(x => x.id === window.chosen)
            if (i >= 0)
                list.positionViewAtIndex(i, ListView.Contain)
        })
    }
    onChosenChanged: showChosen()

    readonly property var profiles: EncodingProfiles.profiles
    readonly property var p: profiles.find(x => x.id === chosen) || profiles[0] || ({})
    readonly property bool own: p.builtin === false
    function set(key, value) { EncodingProfiles.set(p.id, key, value) }

    component Label: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        Layout.preferredWidth: 150
    }
    component Choice: FormChoice {
        property string settingKey
        property var values: []
        property var current: window.p[settingKey]
        Layout.fillWidth: true
        enabled: window.own
        currentIndex: Math.max(0, values.indexOf(current))
        onActivated: (i) => window.set(settingKey, values[i])
    }

    windowContent: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            ListView {
                id: list
                Layout.preferredWidth: 300
                Layout.fillHeight: true
                Layout.margins: 8
                clip: true
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                /* By count: a change to a profile keeps the list where it is. */
                model: window.profiles.length
                onCountChanged: window.showChosen()
                delegate: Rectangle {
                    id: row
                    required property int index
                    readonly property var modelData: window.profiles[index] || ({})
                    readonly property bool picked: modelData.id === window.p.id
                    width: list.width - 10
                    height: 44
                    radius: Theme.r(4)
                    color: picked ? Theme.selection : rowHover.hovered ? Theme.hover : "transparent"
                    HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: window.chosen = row.modelData.id }
                    Column {
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 2
                        Row {
                            spacing: 6
                            FluxIcon {
                                name: row.modelData.recording ? "record" : "stream"
                                size: 14
                                color: row.picked ? Theme.bright : Theme.muted
                            }
                            Text {
                                text: row.modelData.name
                                color: row.picked ? Theme.bright : Theme.text
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSize
                                font.weight: row.modelData.builtin ? Font.Normal : Font.DemiBold
                            }
                        }
                        Text {
                            width: parent.width
                            text: row.modelData.summary
                            elide: Text.ElideRight
                            color: Theme.muted
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                    }
                }
            }
            Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }

            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: form.implicitHeight + 32
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                ColumnLayout {
                    id: form
                    x: 16
                    y: 16
                    width: parent.width - 32
                    spacing: 8

                    TextField {
                        id: name
                        Layout.fillWidth: true
                        implicitHeight: 30
                        enabled: window.own
                        color: Theme.text
                        selectedTextColor: Theme.bright
                        selectionColor: Theme.selection
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.titleFontSize
                        leftPadding: 8
                        selectByMouse: true
                        background: Rectangle { radius: Theme.r(4); color: Theme.input; border.color: name.activeFocus ? Theme.accent : Theme.border }
                        onEditingFinished: if (window.own) window.set("name", text)
                    }
                    Binding { target: name; property: "text"; value: window.p.name || ""; when: !name.activeFocus }
                    Text {
                        visible: !window.own
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("A built-in profile. Duplicate it to change it.")
                        color: Theme.muted
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }

                    RowLayout {
                        Label { text: qsTr("For") }
                        Choice { iconName: "stream"; settingKey: "recording"; values: [false, true]
                                 model: [qsTr("Streaming"), qsTr("Recording")] }
                    }
                    RowLayout {
                        visible: window.p.recording === false
                        Label { text: qsTr("Platform") }
                        Choice { iconName: "stream"; settingKey: "platform"
                                 values: ["", "youtube", "twitch", "facebook", "kick"]
                                 model: [qsTr("Any"), "YouTube", "Twitch", "Facebook", "Kick"] }
                    }
                    RowLayout {
                        Label { text: qsTr("Size") }
                        Choice { iconName: "fit"; settingKey: "size"
                                 current: window.p.width > 0 ? window.p.width + "x" + window.p.height : ""
                                 values: ["", "3840x2160", "2560x1440", "1920x1080", "1280x720", "854x480", "640x360", "1080x1920", "720x1280"]
                                 model: [qsTr("Same as the source"), "3840×2160", "2560×1440", "1920×1080", "1280×720", "854×480", "640×360", qsTr("1080×1920 (vertical)"), qsTr("720×1280 (vertical)")] }
                    }
                    RowLayout {
                        Label { text: qsTr("Codec") }
                        Choice { iconName: "encode"; settingKey: "codec"; values: ["h264", "hevc", "av1"]; model: ["H.264", "HEVC (H.265)", "AV1"] }
                    }
                    RowLayout {
                        Label { text: qsTr("Colour") }
                        Choice { iconName: "palette"; settingKey: "color"; values: ["sdr", "sdr10", "pq", "hlg"]
                                 model: [qsTr("SDR (Rec.709, 8-bit)"), qsTr("SDR 10-bit"), qsTr("HDR10 (PQ)"), qsTr("HDR HLG")] }
                    }
                    RowLayout {
                        Label { text: qsTr("Rate control") }
                        Choice { iconName: "settings"; settingKey: "rateControl"; values: ["cbr", "vbr", "cqp"]
                                 model: [qsTr("CBR (streaming)"), qsTr("VBR"), qsTr("Constant quality (recording)")] }
                    }
                    NumberField {
                        visible: window.p.rateControl !== "cqp"
                        enabledEdit: window.own
                        label: qsTr("Bitrate"); suffix: "kbps"; from: 500; to: 200000; step: 100
                        value: window.p.bitrate || 6000
                        onCommitted: (v) => window.set("bitrate", Math.round(v))
                    }
                    NumberField {
                        visible: window.p.rateControl !== "cqp"
                        enabledEdit: window.own
                        label: qsTr("Bitrate at 50/60 fps (0: the same)"); suffix: "kbps"; from: 0; to: 200000; step: 100
                        value: window.p.highBitrate || 0
                        onCommitted: (v) => window.set("highBitrate", Math.round(v))
                    }
                    NumberField {
                        visible: window.p.rateControl === "cqp"
                        enabledEdit: window.own
                        label: qsTr("Quality (CQ, lower is better)"); from: 1; to: 51
                        value: window.p.cq || 20
                        onCommitted: (v) => window.set("cq", Math.round(v))
                    }
                    RowLayout {
                        Label { text: qsTr("Preset") }
                        Choice { iconName: "clock"; settingKey: "preset"; values: [1, 2, 3, 4, 5, 6, 7]
                                 model: [qsTr("P1 (fastest)"), "P2", "P3", "P4", qsTr("P5 (default)"), "P6", qsTr("P7 (best quality)")] }
                    }
                    NumberField {
                        enabledEdit: window.own
                        label: qsTr("Keyframe interval"); suffix: "s"; decimals: 1; step: 0.5; from: 0.5; to: 10
                        value: window.p.keyframeSeconds || 2
                        onCommitted: (v) => window.set("keyframeSeconds", v)
                    }
                    RowLayout {
                        Label { text: qsTr("Audio bitrate") }
                        Choice { iconName: "volume"; settingKey: "audioBitrate"; values: [96, 128, 160, 192, 256, 320]
                                 model: ["96 kbps", "128 kbps", "160 kbps", "192 kbps", "256 kbps", "320 kbps"] }
                    }
                }
            }
        }
        WindowFooter {
            onCloseClicked: window.close()
            FluxButton {
                text: qsTr("New")
                iconName: "add"
                onClicked: window.chosen = EncodingProfiles.add(qsTr("My profile"), "", window.p.recording === true)
            }
            FluxButton {
                text: qsTr("Duplicate")
                iconName: "add"
                onClicked: window.chosen = EncodingProfiles.add(window.p.name, window.p.id)
            }
            FluxButton {
                text: qsTr("Remove")
                iconName: "remove"
                enabled: window.own
                onClicked: removeDialog.open()
            }
        }
    }

    FluxDialog {
        id: removeDialog
        title: qsTr("Remove this profile?")
        acceptText: qsTr("Remove")
        destructive: true
        onAccepted: EncodingProfiles.remove(window.p.id)
        contentItem: Text {
            text: qsTr("\"%1\" will be removed. Outputs keep the settings it gave them.").arg(window.p.name || "")
            wrapMode: Text.WordWrap
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
        }
    }
}

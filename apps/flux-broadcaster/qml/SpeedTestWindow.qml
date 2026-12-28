import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The internet speed test, and the encoding profiles the measured upload can
 * carry when the user asks for them. */
FluxWindow {
    id: window
    title: qsTr("Internet speed test")
    width: 560
    height: 600
    minimumWidth: 480
    minimumHeight: 420
    padding: 0

    /* This run's values once it has any, else the last finished test's. */
    readonly property bool fresh: SpeedTest.phase !== "idle"
    readonly property var last: SpeedTest.last
    function shown(now, key) { return fresh ? now : (last[key] !== undefined ? last[key] : -1) }
    readonly property real upload: shown(SpeedTest.uploadKbps, "uploadKbps")
    property var suggestion: null
    property string applied
    function suggest() { suggestion = OutputController.suggestProfiles(upload); applied = "" }
    onAboutToShow: { suggestion = null; applied = "" }
    Connections {
        target: SpeedTest
        function onChanged() { if (SpeedTest.running) window.suggestion = null }
    }

    function mbps(kbps) { return kbps >= 0 ? (kbps / 1000).toFixed(kbps >= 100000 ? 0 : 1) : "—" }
    function ms(value) { return value >= 0 ? value.toFixed(0) : "—" }

    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }
    component Result: Rectangle {
        id: result
        property string label
        property string value
        property string unit
        property bool busy
        Layout.fillWidth: true
        implicitHeight: 74
        radius: Theme.r(6)
        color: Theme.input
        border.color: busy ? Theme.accent : Theme.border
        Column {
            anchors.centerIn: parent
            spacing: 2
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: result.label; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: result.value; color: Theme.bright; font.family: Theme.monoFamily; font.pixelSize: 22; font.weight: Font.DemiBold }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: result.unit; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
        }
    }

    windowContent: ColumnLayout {
        spacing: 0
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: body.implicitHeight + 32
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: body
                x: 16
                y: 16
                width: parent.width - 32
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    uniformCellSizes: true
                    spacing: 8
                    Result {
                        label: qsTr("Upload")
                        unit: "Mb/s"
                        busy: SpeedTest.phase === "upload"
                        value: window.mbps(busy ? SpeedTest.currentKbps : window.upload)
                    }
                    Result {
                        label: qsTr("Download")
                        unit: "Mb/s"
                        busy: SpeedTest.phase === "download"
                        value: window.mbps(busy ? SpeedTest.currentKbps : window.shown(SpeedTest.downloadKbps, "downloadKbps"))
                    }
                    Result {
                        label: qsTr("Latency")
                        unit: qsTr("ms · jitter %1").arg(window.ms(window.shown(SpeedTest.jitterMs, "jitterMs")))
                        busy: SpeedTest.phase === "latency"
                        value: window.ms(window.shown(SpeedTest.latencyMs, "latencyMs"))
                    }
                }
                ProgressBar {
                    id: bar
                    Layout.fillWidth: true
                    visible: SpeedTest.running
                    value: SpeedTest.progress
                    background: Rectangle { implicitHeight: 6; radius: 3; color: Theme.input }
                    contentItem: Item {
                        Rectangle { width: bar.visualPosition * parent.width; height: parent.height; radius: 3; color: Theme.accent }
                    }
                }
                Text {
                    visible: SpeedTest.phase === "failed"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: SpeedTest.error
                    color: Theme.warning
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
                Note {
                    visible: !window.fresh && window.last.at !== undefined
                    text: qsTr("Last test: %1").arg(new Date(window.last.at).toLocaleString(Qt.locale(), Locale.ShortFormat))
                }
                RowLayout {
                    spacing: 8
                    FluxButton {
                        text: SpeedTest.running ? qsTr("Stop") : qsTr("Start test")
                        iconName: SpeedTest.running ? "remove" : "refresh"
                        tone: SpeedTest.running ? Theme.button : Theme.accent
                        enabled: SpeedTest.running || !OutputController.streaming
                        onClicked: SpeedTest.running ? SpeedTest.cancel() : SpeedTest.start()
                    }
                    FluxButton {
                        visible: !SpeedTest.running && window.upload > 0
                        text: qsTr("Suggest encoding profiles")
                        iconName: "encode"
                        onClicked: window.suggest()
                    }
                }
                Note {
                    visible: OutputController.streaming
                    color: Theme.warning
                    text: qsTr("Stop the streams first: the test would take their bandwidth.")
                }
                Note {
                    text: qsTr("The test takes about 20 seconds against speed.cloudflare.com and can transfer a few GB on a fast connection. Your platform's server may be slower than what is measured here.")
                }

                /* Suggestions, when asked for. */
                ColumnLayout {
                    visible: window.suggestion !== null
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
                    Note {
                        readonly property var s: window.suggestion || ({ streams: 0, budgetKbps: 0 })
                        color: Theme.text
                        text: s.streams > 1
                              ? qsTr("For %1 streams at once, each may use up to %2 Mb/s (70 % of the upload, shared).").arg(s.streams).arg(window.mbps(s.budgetKbps))
                              : qsTr("A stream may use up to %1 Mb/s (70 % of the upload).").arg(window.mbps(s.budgetKbps))
                    }
                    Note {
                        visible: window.suggestion !== null && window.suggestion.profiles.length === 0
                        color: Theme.warning
                        text: qsTr("The upload is too slow for any stream profile.")
                    }
                    Repeater {
                        model: window.suggestion ? window.suggestion.profiles : []
                        delegate: Rectangle {
                            id: option
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            implicitHeight: optionRow.implicitHeight + 16
                            radius: Theme.r(6)
                            color: Theme.input
                            border.color: index === 0 ? Theme.accent : Theme.border
                            RowLayout {
                                id: optionRow
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.margins: 8
                                spacing: 8
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: option.modelData.name + (option.index === 0 ? "  · " + qsTr("recommended") : "")
                                        color: Theme.bright
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSize
                                        font.weight: Font.DemiBold
                                    }
                                    Note { text: option.modelData.summary }
                                    Note {
                                        visible: option.modelData.needsFps > 0
                                        color: Theme.warning
                                        text: qsTr("Set the canvas to %1 fps (Settings, Video) for this one.").arg(option.modelData.needsFps)
                                    }
                                }
                                FluxButton {
                                    compact: true
                                    text: window.applied === option.modelData.id ? qsTr("Applied") : qsTr("Apply")
                                    enabled: window.suggestion !== null && window.suggestion.streams > 0
                                    onClicked: if (OutputController.applyProfileToStreams(option.modelData.id) > 0) window.applied = option.modelData.id
                                }
                            }
                        }
                    }
                    Note {
                        visible: window.suggestion !== null
                        text: window.suggestion && window.suggestion.streams > 0
                              ? qsTr("Apply sets the profile on every stream output that starts with Go Live.")
                              : qsTr("No stream output starts with Go Live: add one, or choose the profile in its settings.")
                    }
                }
            }
        }
        WindowFooter { onCloseClicked: window.close() }
    }
}

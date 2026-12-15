import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* One stream or recording: where it goes, its state and numbers, and its
 * own start/stop button. */
Rectangle {
    id: card
    property string kind: "stream"   /* stream | record */
    property string name
    property string target
    property string detail           /* encoder, when idle */
    property string outputState: "off"  /* off, connecting, live, reconnecting, failed */
    property var info: ({})
    signal toggled()
    signal settingsRequested()

    readonly property bool running: outputState !== "off"
    readonly property color stateColor: outputState === "live" ? Theme.live
                                      : outputState === "failed" ? Theme.live
                                      : outputState === "off" ? Theme.muted : Theme.warning

    implicitWidth: 300
    implicitHeight: 104
    radius: Theme.radius
    color: running ? Qt.rgba(0.85, 0.18, 0.13, 0.10) : Theme.raised
    border.color: running ? stateColor : Theme.border

    function stateText() {
        switch (outputState) {
        case "connecting": return qsTr("Connecting")
        case "live": return kind === "stream" ? qsTr("Live") : qsTr("Recording")
        case "reconnecting": return qsTr("Reconnecting")
        case "failed": return qsTr("Failed")
        default: return qsTr("Ready")
        }
    }
    function statsText() {
        if (!running)
            return detail
        const kbps = (info.kbps || 0) + " kbps"
        if (kind === "stream") {
            const pct = Number(info.droppedPercent || 0).toFixed(1)
            return kbps + " · " + qsTr("dropped %1 (%2%)").arg(info.dropped || 0).arg(pct)
        }
        return kbps + " · " + Number(info.megabytes || 0).toFixed(1) + " MB"
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 3

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            FluxIcon { name: card.kind === "stream" ? "stream" : "record"; size: 18; color: card.running ? card.stateColor : Theme.muted }
            Text {
                text: card.name
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Rectangle {
                visible: card.running
                height: 18; width: stateLabel.implicitWidth + 12; radius: 9
                color: card.outputState === "live" ? Theme.live : "transparent"
                border.color: card.stateColor
                Text {
                    id: stateLabel
                    anchors.centerIn: parent
                    text: card.stateText().toUpperCase()
                    color: card.outputState === "live" ? Theme.bright : card.stateColor
                    font.family: Theme.fontFamily
                    font.pixelSize: 9
                    font.weight: Font.Bold
                    font.letterSpacing: 0.6
                }
            }
            IconToggle {
                name: "settings"
                size: 14
                onClicked: card.settingsRequested()
            }
        }
        Text {
            text: card.target
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideMiddle
            Layout.fillWidth: true
        }
        Text {
            visible: card.outputState === "failed" || card.outputState === "reconnecting"
            text: card.info.error || ""
            color: Theme.warning
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Item { Layout.fillHeight: true }
        RowLayout {
            Layout.fillWidth: true
            Text {
                text: card.statsText()
                color: Theme.text
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Text {
                text: card.running ? (card.info.time || "00:00:00") : card.stateText()
                color: card.running ? card.stateColor : Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
            }
            Rectangle {
                width: 24; height: 24; radius: 12
                color: card.running ? Theme.live : startMouse.containsMouse ? Theme.hover : Theme.button
                Rectangle {
                    anchors.centerIn: parent
                    width: card.running ? 8 : 10; height: width
                    radius: card.running ? 1 : 5
                    color: card.running ? Theme.bright : Theme.live
                }
                MouseArea { id: startMouse; anchors.fill: parent; hoverEnabled: true; onClicked: card.toggled() }
            }
        }
    }
}

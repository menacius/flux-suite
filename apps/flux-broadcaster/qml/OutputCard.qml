import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* One stream, recording or replay buffer: where it goes, what it carries,
 * the encode it uses, its state and numbers, and its own start/stop. */
Rectangle {
    id: card
    property var output: ({})   /* from OutputController.outputs */
    property var info: ({})     /* from OutputController.status */
    signal toggled()
    signal settingsRequested()
    signal saveRequested()

    readonly property string kind: output.kind || "stream"
    readonly property string outputState: info.state || "off"
    readonly property bool running: outputState !== "off"
    readonly property color stateColor: outputState === "live" ? (kind === "replay" ? Theme.accentText : Theme.live)
                                      : outputState === "failed" ? Theme.live
                                      : outputState === "off" ? Theme.muted : Theme.warning

    implicitWidth: 300
    implicitHeight: 112
    radius: Theme.radius
    color: running && kind !== "replay" ? Qt.rgba(0.85, 0.18, 0.13, 0.10) : Theme.raised
    border.color: running ? stateColor : Theme.border

    function stateText() {
        switch (outputState) {
        case "connecting": return qsTr("Connecting")
        case "live": return kind === "stream" ? qsTr("Live") : kind === "record" ? qsTr("Recording") : qsTr("Buffering")
        case "reconnecting": return qsTr("Reconnecting")
        case "failed": return qsTr("Failed")
        default: return qsTr("Ready")
        }
    }
    function statsText() {
        if (!running)
            return output.feedLabel || ""
        if (kind === "replay")
            return qsTr("%1 s buffered · %2 MB").arg(Number(info.seconds || 0).toFixed(0)).arg(Number(info.megabytes || 0).toFixed(1))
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
            FluxIcon { name: card.kind === "replay" ? "replay" : card.kind === "record" ? "record" : "stream"; size: 18; color: card.running ? card.stateColor : Theme.muted }
            Text {
                text: card.output.name || ""
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            /* The encode it rides on: the same letter on two cards means one encode. */
            Rectangle {
                visible: (card.info.encode || "") !== ""
                height: 18; width: encodeLabel.implicitWidth + 12; radius: 4
                color: Theme.selection
                ToolTip.visible: encodeMouse.containsMouse
                ToolTip.text: qsTr("Encode %1").arg(card.info.encode || "") + "\n" + (card.info.encodeLabel || "")
                              + (card.info.shared > 1 ? "\n" + qsTr("Shared by %1 outputs").arg(card.info.shared) : "")
                Text {
                    id: encodeLabel
                    anchors.centerIn: parent
                    text: (card.info.encode || "") + (card.info.shared > 1 ? " ×" + card.info.shared : "")
                    color: Theme.accentText
                    font.family: Theme.fontFamily
                    font.pixelSize: 9
                    font.weight: Font.Bold
                }
                MouseArea { id: encodeMouse; anchors.fill: parent; hoverEnabled: true }
            }
            Rectangle {
                visible: card.running
                height: 18; width: stateLabel.implicitWidth + 12; radius: 9
                color: card.outputState === "live" && card.kind !== "replay" ? Theme.live : "transparent"
                border.color: card.stateColor
                Text {
                    id: stateLabel
                    anchors.centerIn: parent
                    text: card.stateText().toUpperCase()
                    color: card.outputState === "live" && card.kind !== "replay" ? Theme.bright : card.stateColor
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
            text: card.info.target || card.output.target || ""
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideMiddle
            Layout.fillWidth: true
        }
        Text {
            visible: text !== ""
            text: card.outputState === "failed" || card.outputState === "reconnecting" ? (card.info.error || "")
                : card.kind === "replay" && (card.info.lastSaved || "") !== "" ? qsTr("Saved %1").arg(card.info.lastSaved) : ""
            color: card.kind === "replay" && card.outputState === "live" ? Theme.accentText : Theme.warning
            font.family: Theme.fontFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
        Item { Layout.fillHeight: true }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text {
                text: card.statsText()
                color: card.running ? Theme.text : Theme.muted
                font.family: card.running ? Theme.monoFamily : Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Text {
                visible: card.kind !== "replay"
                text: card.running ? (card.info.time || "00:00:00") : card.stateText()
                color: card.running ? card.stateColor : Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
            }
            FluxButton {
                visible: card.kind === "replay" && card.running
                text: qsTr("Save")
                compact: true
                tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright
                onClicked: card.saveRequested()
            }
            Rectangle {
                width: 24; height: 24; radius: 12
                color: card.running ? (card.kind === "replay" ? Theme.button : Theme.live) : startMouse.containsMouse ? Theme.hover : Theme.button
                Rectangle {
                    anchors.centerIn: parent
                    width: card.running ? 8 : 10; height: width
                    radius: card.running ? 1 : 5
                    color: card.running ? Theme.bright : card.kind === "replay" ? Theme.accentText : Theme.live
                }
                MouseArea { id: startMouse; anchors.fill: parent; hoverEnabled: true; onClicked: card.toggled() }
            }
        }
    }
}

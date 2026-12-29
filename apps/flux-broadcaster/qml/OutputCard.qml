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
    signal pauseRequested()
    signal enableRequested(bool on)
    readonly property bool usable: output.enabled !== false

    readonly property string kind: output.kind || "stream"
    readonly property string outputState: info.state || "off"
    readonly property bool running: outputState !== "off"
    readonly property color stateColor: outputState === "live" ? (kind === "replay" ? Theme.accentText : Theme.live)
                                      : outputState === "failed" ? Theme.live
                                      : outputState === "off" ? Theme.muted : Theme.warning

    /* Compact: one line while ready; a second one with the numbers while it
     * runs, or the error / last saved replay. */
    readonly property string note: outputState === "failed" || outputState === "reconnecting" ? (info.error || "")
                                  : !usable ? ""
                                  : kind === "replay" && (info.lastSaved || "") !== "" ? qsTr("Saved %1").arg(info.lastSaved) : ""
    readonly property bool twoLines: running || note !== ""
    implicitWidth: 300
    implicitHeight: twoLines ? 52 : 36
    radius: Theme.radius
    color: running && kind !== "replay" ? Qt.rgba(0.85, 0.18, 0.13, 0.10) : Theme.raised
    border.color: running ? stateColor : Theme.border

    function stateText() {
        switch (outputState) {
        case "connecting": return (info.delayLeft || 0) > 0 ? qsTr("Delayed %1 s").arg(info.delayLeft) : qsTr("Connecting")
        case "paused": return qsTr("Paused")
        case "live": return kind === "stream" ? qsTr("Live") : kind === "record" ? qsTr("Recording") : qsTr("Buffering")
        case "reconnecting": return qsTr("Reconnecting")
        case "failed": return qsTr("Failed")
        default: return usable ? qsTr("Ready") : qsTr("Disabled")
        }
    }
    /* The loudness the output carries (its track), short-term LUFS. */
    function lufsText() {
        const v = info.lufsShort
        return v === undefined || v < -69 ? "– LUFS" : Number(v).toFixed(1) + " LUFS"
    }
    function tracksText() {
        const mask = output.audioTracks || 1
        const chosen = [1, 2, 3, 4, 5, 6].filter(t => (mask & (1 << (t - 1))) !== 0)
        return mask === 1 ? "" : " · " + qsTr("Tracks %1").arg(chosen.join(", "))
    }
    function statsText() {
        if (!running)
            return (output.feedLabel || "") + tracksText()
        if (kind === "replay")
            return qsTr("%1 s buffered · %2 MB").arg(Number(info.seconds || 0).toFixed(0)).arg(Number(info.megabytes || 0).toFixed(1)) + " · " + lufsText()
        const kbps = (info.kbps || 0) + " kbps"
        if (kind === "stream") {
            const pct = Number(info.droppedPercent || 0).toFixed(1)
            return kbps + " · " + qsTr("dropped %1 (%2%)").arg(info.dropped || 0).arg(pct) + " · " + lufsText()
        }
        return kbps + " · " + Number(info.megabytes || 0).toFixed(1) + " MB · " + lufsText()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 6
        anchors.topMargin: 5
        anchors.bottomMargin: 5
        spacing: 1

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            spacing: 8
            /* Enabled or not; locked while the output runs. */
            Rectangle {
                Layout.preferredWidth: 28; Layout.preferredHeight: 16; radius: Theme.r(8)
                color: card.usable ? Theme.accent : Theme.button
                border.color: card.usable ? Theme.accent : Theme.borderStrong
                opacity: card.running ? 0.45 : 1
                Rectangle {
                    x: card.usable ? parent.width - width - 2 : 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12; height: 12; radius: Theme.r(6)
                    color: Theme.knob
                }
                ToolTip.visible: enableMouse.containsMouse
                ToolTip.text: card.running ? qsTr("Stop the output to disable it")
                              : card.usable ? qsTr("Disable this output") : qsTr("Enable this output")
                MouseArea {
                    id: enableMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: if (!card.running) card.enableRequested(!card.usable)
                }
            }
            FluxIcon { visible: card.width >= 260; name: card.kind === "replay" ? "replay" : card.kind === "record" ? "record" : "stream"; size: 16; color: card.running ? card.stateColor : Theme.muted }
            Text {
                text: card.output.name || ""
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.maximumWidth: 160
            }
            /* Where it goes and what it carries. */
            Text {
                opacity: card.usable ? 1 : 0.45
                text: [card.info.target || card.output.target || "", card.output.feedLabel || "",
                       card.output.downstreamKeys === false ? qsTr("clean") : ""].filter(t => t !== "").join("  ·  ")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideMiddle
                Layout.fillWidth: true
            }
            /* The encode it rides on: the same letter on two outputs means one encode. */
            Rectangle {
                visible: (card.info.encode || "") !== ""
                Layout.preferredHeight: 18; Layout.preferredWidth: encodeLabel.implicitWidth + 12; radius: Theme.r(4)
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
                    font.pixelSize: Theme.tinyFontSize
                    font.weight: Font.Bold
                }
                MouseArea { id: encodeMouse; anchors.fill: parent; hoverEnabled: true }
            }
            Text {
                visible: !card.running && card.width >= 220
                text: card.stateText()
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
            }
            /* How long it has been running. */
            Rectangle {
                visible: card.running
                Layout.preferredHeight: 22
                Layout.preferredWidth: runningTime.implicitWidth + 14
                radius: Theme.r(4)
                color: Qt.rgba(card.stateColor.r, card.stateColor.g, card.stateColor.b, 0.16)
                border.color: card.stateColor
                ToolTip.visible: timeHover.hovered
                ToolTip.text: qsTr("Running for")
                HoverHandler { id: timeHover }
                Text {
                    id: runningTime
                    anchors.centerIn: parent
                    text: card.info.time || "00:00:00"
                    color: Theme.bright
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.Bold
                }
            }
            FluxButton {
                visible: card.kind === "replay" && card.running
                text: qsTr("Save")
                compact: true
                implicitHeight: 22
                tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.onAccent
                onClicked: card.saveRequested()
            }
            IconToggle {
                visible: card.kind === "record" && card.running
                name: card.outputState === "paused" ? "play" : "pause"
                size: 14
                ToolTip.visible: hovered
                ToolTip.text: card.outputState === "paused" ? qsTr("Resume recording") : qsTr("Pause recording")
                onClicked: card.pauseRequested()
            }
            IconToggle {
                name: "settings"
                size: 14
                onClicked: card.settingsRequested()
            }
            Rectangle {
                Layout.preferredWidth: 22; Layout.preferredHeight: 22; radius: Theme.r(11)
                color: card.running ? (card.kind === "replay" ? Theme.button : Theme.live) : startMouse.containsMouse ? Theme.hover : Theme.button
                ToolTip.visible: startMouse.containsMouse
                ToolTip.text: card.running ? qsTr("Stop") : card.usable ? qsTr("Start") : qsTr("Disabled")
                opacity: card.usable ? 1 : 0.35
                Rectangle {
                    anchors.centerIn: parent
                    width: card.running ? 8 : 10; height: width
                    radius: Theme.r(card.running ? 1 : 5)
                    color: card.running ? (card.kind === "replay" ? Theme.bright : Theme.onAccent) : card.kind === "replay" ? Theme.accentText : Theme.live
                }
                MouseArea { id: startMouse; anchors.fill: parent; hoverEnabled: true; onClicked: if (card.usable) card.toggled() }
            }
        }
        Text {
            visible: card.twoLines
            Layout.fillWidth: true
            Layout.leftMargin: 24
            text: card.note !== "" ? card.note : card.statsText() + (card.running ? "  ·  " + card.stateText() : "")
            color: card.note !== "" ? (card.kind === "replay" && card.outputState === "live" ? Theme.accentText : Theme.warning)
                                     : Theme.text
            font.family: card.note !== "" ? Theme.fontFamily : Theme.monoFamily
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
        }
    }
}

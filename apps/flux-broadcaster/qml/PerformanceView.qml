import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The Performance stats dock: graphs of the program, of the computer and of
 * the stream outputs, the disk, and the running encodes. */
Flickable {
    id: root
    readonly property var v: PerformanceMonitor.values
    /* The time one frame of the main canvas may take. */
    readonly property real budgetMs: EngineController.video.fps > 0 ? 1000 / EngineController.video.fps : 0
    /* The stream outputs since the reset: their state and totals. */
    readonly property var streams: PerformanceMonitor.streams

    contentHeight: column.implicitHeight + 16
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    SpeedTestWindow {
        id: speedTest
        transientParent: root.Window.window
    }

    function openSpeedTest() { speedTest.open() }
    function number(value, digits) { return value !== undefined ? Number(value).toFixed(digits) : "—" }
    function rate(kbps) {
        if (kbps === undefined || kbps < 0) return "—"
        return kbps >= 1000 ? qsTr("%1 Mb/s").arg((kbps / 1000).toFixed(kbps >= 10000 ? 1 : 2))
                            : qsTr("%1 kb/s").arg(Math.round(kbps))
    }
    function duration(seconds) {
        if (seconds === undefined || seconds < 0) return "—"
        const days = Math.floor(seconds / 86400), hours = Math.floor(seconds / 3600) % 24,
              minutes = Math.floor(seconds / 60) % 60
        return days > 0 ? qsTr("%1 d %2 h").arg(days).arg(hours)
             : hours > 0 ? qsTr("%1 h %2 min").arg(hours).arg(minutes) : qsTr("%1 min").arg(minutes)
    }

    component Line: RowLayout {
        property alias label: name.text
        property alias value: amount.text
        property bool warning: false
        property string tip
        Layout.fillWidth: true
        HoverHandler { id: lineHover }
        ToolTip.visible: lineHover.hovered && tip !== ""
        ToolTip.text: tip
        Text { id: name; Layout.fillWidth: true; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize; elide: Text.ElideRight }
        Text { id: amount; color: parent.warning ? Theme.warning : Theme.text; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
    }

    ColumnLayout {
        id: column
        x: 10
        y: 8
        width: root.width - 20
        spacing: 6

        GridLayout {
            Layout.fillWidth: true
            columns: Math.max(1, Math.floor(width / 130))
            columnSpacing: 8
            rowSpacing: 6
            uniformCellWidths: true

            StatTile {
                Layout.fillWidth: true
                label: qsTr("CPU usage")
                format: (x) => root.number(x, 1) + " %"
                value: root.number(root.v.cpu, 1) + " %"
                series: "cpu"
                floor: 10
                tip: qsTr("The share of all the processor's cores of Flux Broadcaster and its Graphics renderer.")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("GPU usage")
                format: (x) => root.number(x, 0) + " %"
                value: root.v.gpu >= 0 ? root.number(root.v.gpu, 0) + " %" : "—"
                series: "gpu"
                ceiling: 100
                tip: qsTr("The GPU's busiest engine, all programs together (as Task Manager shows it).")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Memory usage")
                format: (x) => root.number(x, 0) + " MB"
                value: root.number(root.v.memoryMb, 0) + " MB"
                series: "memoryMb"
                tip: qsTr("The memory of Flux Broadcaster and its Graphics renderer: %1 % of the computer's.").arg(root.number(root.v.memoryPercent, 1))
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("GPU memory")
                format: (x) => root.number(x, 0) + " MB"
                value: root.v.vramMb >= 0 ? root.number(root.v.vramMb, 0) + " MB" : "—"
                series: "vramMb"
                ceiling: root.v.vramTotalMb > 0 ? root.v.vramTotalMb : 0
                tip: qsTr("The video memory Flux Broadcaster and its Graphics renderer hold on the GPU. Windows lets Flux Broadcaster use %1 MB; the card has %2 MB.")
                         .arg(root.number(root.v.vramBudgetMb, 0)).arg(root.number(root.v.vramTotalMb, 0))
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("System CPU")
                format: (x) => root.number(x, 1) + " %"
                value: root.number(root.v.systemCpu, 1) + " %"
                series: "systemCpu"
                ceiling: 100
                tip: qsTr("All the programs on the computer together. A processor near 100 % delays frames and encodes.")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("System memory")
                format: (x) => root.number(x, 0) + " %"
                value: root.number(root.v.systemMemoryPercent, 0) + " %"
                series: "systemMemoryPercent"
                ceiling: 100
                tip: qsTr("All the programs on the computer together; %1 MB free.").arg(root.number(root.v.systemMemoryFreeMb, 0))
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Engine FPS")
                format: (x) => root.number(x, 1) + " fps"
                value: root.number(root.v.fps, 1) + (EngineController.video.fps > 0 ? " / " + EngineController.video.fps : "")
                series: "fps"
                tip: qsTr("Frames the engine draws a second, and the canvas's rate.")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("GPU / frame")
                format: (x) => root.number(x, 2) + " ms"
                value: root.number(root.v.gpuMs, 2) + " ms"
                series: "gpuMs"
                floor: Math.max(0.5, root.budgetMs)
                tip: qsTr("The GPU's time to draw one frame. A frame may take %1 ms; the graph's top is that, at least.").arg(root.number(root.budgetMs, 2))
                     + "\n" + qsTr("Flux Broadcaster %1 ms, Graphics renderer %2 ms.")
                           .arg(root.number((root.v.gpuMs || 0) - (root.v.gpuGraphicsMs || 0), 2)).arg(root.number(root.v.gpuGraphicsMs || 0, 2))
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("CPU / frame")
                format: (x) => root.number(x, 2) + " ms"
                value: root.number(root.v.cpuMs, 2) + " ms"
                series: "cpuMs"
                floor: 0.5
                tip: qsTr("The render thread's time to build and submit one frame (of %1 ms).").arg(root.number(root.budgetMs, 2))
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Missed frames")
                format: (x) => qsTr("%1 missed").arg(x)
                value: (root.v.missed || 0) + " (" + root.number(root.v.missedPercent, 1) + " %)"
                series: "missed"
                tip: qsTr("Frames the engine did not draw in time. The graph shows each second's.")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Skipped frames")
                format: (x) => qsTr("%1 skipped").arg(x)
                value: (root.v.skipped || 0) + " (" + root.number(root.v.skippedPercent, 1) + " %)"
                series: "skipped"
                tip: qsTr("Frames that did not reach the outputs, because the app was late or an encoder could not keep up; the picture before is repeated in their place. Lost on the network: %1.").arg(root.v.dropped || 0)
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Network streaming")
                value: root.streams.length > 0 ? root.rate(root.v.streamKbps) : "—"
                series: "streamKbps"
                capacity: PerformanceMonitor.networkSamples
                floor: 1000
                describe: (ago) => PerformanceMonitor.describeNetwork(ago)
                tip: root.streams.length === 0
                     ? qsTr("No stream output has been on since the stats were reset.")
                     : root.streams.map(s => s.name + ": " + root.rate(s.kbps)
                                        + " · " + qsTr("avg %1").arg(root.rate(s.avgKbps))
                                        + " · " + qsTr("peak %1").arg(root.rate(s.peakKbps))
                                        + (s.targetKbps > 0 ? " · " + qsTr("target %1").arg(root.rate(s.targetKbps)) : "")
                                        + "\n    " + qsTr("dropped %1 (%2 %) · reconnections %3")
                                              .arg(s.dropped).arg(Number(s.droppedPercent).toFixed(2)).arg(s.reconnects)).join("\n")
                       + "\n" + qsTr("The last five minutes, all the stream outputs added up.")
            }
        }

        /* One row per stream that runs: how good its connection is. */
        Repeater {
            model: OutputController.outputs.filter(o => o.kind === "stream")
            delegate: RowLayout {
                id: connection
                required property var modelData
                readonly property var info: OutputController.status[modelData.id] || ({})
                visible: (info.state || "off") !== "off"
                Layout.fillWidth: true
                spacing: 8
                HoverHandler { id: connectionHover }
                ToolTip.visible: connectionHover.hovered
                ToolTip.text: qsTr("Waiting to be sent: %1 % of the limit, at which frames are dropped.").arg(info.congestion || 0)
                              + "\n" + qsTr("dropped %1 (%2 %) · reconnections %3")
                                    .arg(info.dropped || 0).arg(Number(info.droppedPercent || 0).toFixed(2)).arg(info.reconnects || 0)
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Connection") + " · " + connection.modelData.name
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                    elide: Text.ElideRight
                }
                Text {
                    text: bars.label
                    color: bars.level >= 0 && bars.level < 3 ? bars.tone : Theme.text
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.smallFontSize
                }
                SignalBars { id: bars; level: connection.info.quality === undefined ? -1 : connection.info.quality }
            }
        }
        Line {
            label: qsTr("Network adapters (all programs)")
            value: root.v.uploadKbps >= 0
                   ? "↑ " + root.rate(root.v.uploadKbps) + "  ↓ " + root.rate(root.v.downloadKbps) : "—"
            tip: qsTr("What all the computer's network adapters send and receive. Other uploads compete with the stream.")
        }
        Line {
            readonly property var last: SpeedTest.last
            readonly property bool measured: last.uploadKbps !== undefined
            label: qsTr("Internet (last speed test)")
            value: measured ? "↑ " + root.rate(last.uploadKbps) + "  ↓ " + root.rate(last.downloadKbps) : "—"
            tip: measured ? qsTr("What the line carried in the last speed test (the stopwatch button above).")
                          : qsTr("Not measured yet: the stopwatch button above runs a speed test.")
        }
        Line {
            label: qsTr("Running for")
            value: root.duration(root.v.uptimeSeconds)
            tip: qsTr("Since Flux Broadcaster started.")
        }
        Line {
            label: qsTr("Disk space available")
            value: root.v.diskFreeGb >= 0 ? root.number(root.v.diskFreeGb, 1) + " GB" : "—"
            warning: root.v.diskFreeGb >= 0 && root.v.diskFreeGb < 5
            tip: root.v.diskPath || ""
        }
        Line {
            label: qsTr("Disk full in (approx.)")
            value: root.duration(root.v.fullSeconds)
            warning: root.v.fullSeconds >= 0 && root.v.fullSeconds < 600
            tip: root.v.fullEstimated ? qsTr("Estimated from the bit rate of the recording outputs.")
                                      : qsTr("At the rate the running recordings write.")
        }
        /* One row per running encode: what it carries and what it costs. */
        Repeater {
            model: OutputController.encodes
            delegate: Line {
                required property var modelData
                readonly property int skipped: (root.v.encodeSkipped || {})[modelData.letter] || 0
                label: qsTr("Encode %1").arg(modelData.letter) + " · " + modelData.feedLabel
                value: root.number(modelData.encodeMs, 2) + " ms"
                       + (skipped > 0 ? " · " + qsTr("%1 skipped").arg(skipped) : "")
                warning: skipped > 0
                tip: modelData.label + "\n" + modelData.feedLabel + "\n" + modelData.outputs
            }
        }
    }
}

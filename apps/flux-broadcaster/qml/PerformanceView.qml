import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* The Performance dock: graphs, the disk, and the running encodes. */
Flickable {
    id: root
    property real interfaceGpuMs: 0
    property bool sharedDevice: true
    readonly property var v: PerformanceMonitor.values
    readonly property var h: PerformanceMonitor.history

    contentHeight: column.implicitHeight + 16
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    function number(value, digits) { return value !== undefined ? Number(value).toFixed(digits) : "—" }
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

        Text {
            Layout.fillWidth: true
            text: GpuStatus.adapterName
            color: Theme.bright
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSize
            font.weight: Font.DemiBold
            elide: Text.ElideRight
            HoverHandler { id: adapterHover }
            ToolTip.visible: adapterHover.hovered
            ToolTip.text: GpuStatus.capabilities.join(" · ") + "\n"
                          + qsTr("Interface GPU / frame: %1 ms").arg(root.number(root.interfaceGpuMs, 2)) + "\n"
                          + qsTr("Shared D3D12 device: %1").arg(root.sharedDevice ? qsTr("Yes") : qsTr("No")) + "\n"
                          + qsTr("Render passes: %1 / %2").arg(EngineController.stats.executedPasses || 0).arg(EngineController.stats.passes || 0)
        }

        GridLayout {
            Layout.fillWidth: true
            columns: Math.max(1, Math.floor(width / 130))
            columnSpacing: 8
            rowSpacing: 6
            uniformCellWidths: true

            StatTile {
                Layout.fillWidth: true
                label: qsTr("CPU usage")
                value: root.number(root.v.cpu, 1) + " %"
                samples: root.h.cpu || []
                floor: 10
                tip: qsTr("Flux Broadcaster's share of all the processor's cores.")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("GPU usage")
                value: root.v.gpu >= 0 ? root.number(root.v.gpu, 0) + " %" : "—"
                samples: root.h.gpu || []
                ceiling: 100
                tip: qsTr("The GPU's busiest engine, all programs together (as Task Manager shows it).")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Memory usage")
                value: root.number(root.v.memoryMb, 0) + " MB"
                samples: root.h.memoryMb || []
                tip: qsTr("Flux Broadcaster's memory: %1 % of the computer's.").arg(root.number(root.v.memoryPercent, 1))
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Engine FPS")
                value: root.number(root.v.fps, 1)
                samples: root.h.fps || []
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("GPU / frame")
                value: root.number(root.v.gpuMs, 2) + " ms"
                samples: root.h.gpuMs || []
                floor: 0.5
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("CPU / frame")
                value: root.number(root.v.cpuMs, 2) + " ms"
                samples: root.h.cpuMs || []
                floor: 0.5
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Missed frames")
                value: (root.v.missed || 0) + " (" + root.number(root.v.missedPercent, 1) + " %)"
                samples: root.h.missed || []
                warning: (root.h.missed || []).slice(-5).some(n => n > 0)
                tip: qsTr("Frames the engine did not draw in time. The graph shows each second's.")
            }
            StatTile {
                Layout.fillWidth: true
                label: qsTr("Skipped frames")
                value: (root.v.skipped || 0) + " (" + root.number(root.v.skippedPercent, 1) + " %)"
                samples: root.h.skipped || []
                warning: (root.h.skipped || []).slice(-5).some(n => n > 0)
                tip: qsTr("Frames an encoder could not keep up with. Lost on the network: %1.").arg(root.v.dropped || 0)
            }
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
                label: qsTr("Encode %1").arg(modelData.letter) + " · " + modelData.feedLabel
                value: root.number(modelData.encodeMs, 2) + " ms"
                       + (modelData.skipped > 0 ? " · " + qsTr("%1 skipped").arg(modelData.skipped) : "")
                warning: modelData.skipped > 0
                tip: modelData.label + "\n" + modelData.feedLabel + "\n" + modelData.outputs
            }
        }
    }
}

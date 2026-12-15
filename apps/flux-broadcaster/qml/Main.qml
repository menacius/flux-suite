import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Skeleton layout. Scenes, sources and outputs are sample data until the
 * engine provides them; nothing is captured, encoded or sent yet. */
ApplicationWindow {
    id: window
    width: 1600
    height: 900
    minimumWidth: 1100
    minimumHeight: 640
    visible: false   /* main.cpp configures the graphics device, then shows it */
    color: Theme.gutter
    title: "Flux Broadcaster " + fluxVersion + " — Development Version " + fluxDevelopmentVersion

    property real clock: 0
    property bool studioMode: true
    property int currentScene: 0
    property int currentSource: 0
    readonly property bool anyLive: outputs.liveCount > 0

    FrameAnimation {
        running: true
        onTriggered: window.clock += frameTime
    }

    ListModel {
        id: scenes
        ListElement { name: "Opening"; sources: 3 }
        ListElement { name: "Main Camera"; sources: 4 }
        ListElement { name: "Interview — 2 Shot"; sources: 5 }
        ListElement { name: "Screen Share"; sources: 3 }
        ListElement { name: "Break"; sources: 2 }
    }
    ListModel {
        id: sources
        ListElement { name: "Lower Third — Guest"; kind: "Flux Motion"; icon: "scene"; shown: true; locked: false }
        ListElement { name: "Camera 1 — Sony FX3"; kind: "DeckLink"; icon: "source-camera"; shown: true; locked: true }
        ListElement { name: "Desktop 2"; kind: "Display"; icon: "source-display"; shown: false; locked: false }
        ListElement { name: "Background Plate"; kind: "Image"; icon: "source-image"; shown: true; locked: true }
    }
    ListModel {
        id: outputs
        property int liveCount: 0
        ListElement { kind: "stream"; name: "YouTube"; target: "rtmps://a.rtmp.youtube.com/live2"; format: "H.264 NVENC · 1080p60 · 9 Mb/s"; armed: true; running: false; seconds: 0 }
        ListElement { kind: "stream"; name: "TikTok (vertical)"; target: "Canvas 1080×1920 · rtmps"; format: "H.264 NVENC · 1080×1920 · 6 Mb/s"; armed: true; running: false; seconds: 0 }
        ListElement { kind: "stream"; name: "Studio return"; target: "srt://192.168.1.40:9000"; format: "HEVC NVENC · 1080p60 · 12 Mb/s"; armed: false; running: false; seconds: 0 }
        ListElement { kind: "record"; name: "Program master"; target: "D:/Recordings · fragmented MP4"; format: "HEVC 10-bit · CQ 18"; armed: true; running: false; seconds: 0 }
        ListElement { kind: "record"; name: "ISO — Camera 1"; target: "D:/Recordings/ISO"; format: "ProRes 422 HQ"; armed: false; running: false; seconds: 0 }

        function countLive() {
            let n = 0
            for (let i = 0; i < count; ++i)
                if (get(i).running) ++n
            liveCount = n
        }
        function setRunning(index, running) {
            setProperty(index, "running", running)
            if (running) setProperty(index, "seconds", 0)
            countLive()
        }
        /* Go Live and Record start or stop every armed output of that kind. */
        function toggleKind(kind) {
            let anyRunning = false
            for (let i = 0; i < count; ++i)
                if (get(i).kind === kind && get(i).running) anyRunning = true
            for (let i = 0; i < count; ++i) {
                const o = get(i)
                if (o.kind !== kind) continue
                if (anyRunning) setProperty(i, "running", false)
                else if (o.armed) { setProperty(i, "running", true); setProperty(i, "seconds", 0) }
            }
            countLive()
        }
        function kindRunning(kind) {
            for (let i = 0; i < count; ++i)
                if (get(i).kind === kind && get(i).running) return true
            return false
        }
    }
    property bool streaming: false
    property bool recording: false
    Connections {
        target: outputs
        function onLiveCountChanged() {
            window.streaming = outputs.kindRunning("stream")
            window.recording = outputs.kindRunning("record")
        }
    }
    Timer {
        interval: 1000
        repeat: true
        running: window.anyLive
        onTriggered: {
            for (let i = 0; i < outputs.count; ++i)
                if (outputs.get(i).running)
                    outputs.setProperty(i, "seconds", outputs.get(i).seconds + 1)
        }
    }

    function apiName(api) {
        switch (api) {
        case GraphicsInfo.Direct3D12: return "Direct3D 12"
        case GraphicsInfo.Direct3D11: return "Direct3D 11"
        case GraphicsInfo.Vulkan: return "Vulkan"
        case GraphicsInfo.OpenGL: return "OpenGL"
        case GraphicsInfo.Software: return "Software"
        default: return "Unknown"
        }
    }

    /* Top bar */
    header: Rectangle {
        height: 52
        color: Theme.window
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            spacing: 10

            Rectangle {
                width: 28; height: 28; radius: 7
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Theme.accent }
                    GradientStop { position: 1; color: "#7838f5" }
                }
                FluxIcon { anchors.centerIn: parent; name: "stream"; size: 18; color: Theme.bright }
            }
            Column {
                Text { text: "Flux Broadcaster"; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 14; font.weight: Font.Bold }
                Text { text: qsTr("Profile: Studio A · Scene collection: Evening Show"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            }
            Item { Layout.fillWidth: true }

            FluxButton {
                text: qsTr("Studio mode")
                iconName: "studio-mode"
                checkable: true
                checked: window.studioMode
                onToggled: window.studioMode = checked
            }
            Rectangle { width: 1; height: 24; color: Theme.border }
            FluxButton {
                text: window.recording ? qsTr("Stop recording") : qsTr("Record")
                iconName: "record"
                tone: window.recording ? Theme.liveDim : Theme.button
                textColor: window.recording ? Theme.bright : Theme.text
                onClicked: outputs.toggleKind("record")
            }
            FluxButton {
                text: window.streaming ? qsTr("End stream") : qsTr("Go Live")
                iconName: "stream"
                tone: window.streaming ? Theme.live : Theme.accent
                toneHover: window.streaming ? Theme.liveHover : Theme.accentHover
                textColor: Theme.bright
                onClicked: outputs.toggleKind("stream")
            }
            FluxButton { iconName: "settings"; ToolTip.visible: hovered; ToolTip.text: qsTr("Settings") }
        }
    }

    /* Workspace */
    RowLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        /* Left: scenes and sources */
        ColumnLayout {
            Layout.preferredWidth: 260
            Layout.fillWidth: false
            Layout.fillHeight: true
            spacing: 8

            Panel {
                title: qsTr("Scenes")
                Layout.fillWidth: true
                Layout.preferredHeight: 250
                actions: FluxButton { iconName: "add"; compact: true; tone: "transparent" }
                ListView {
                    anchors.fill: parent
                    anchors.margins: 4
                    model: scenes
                    spacing: 2
                    clip: true
                    delegate: SelectableRow {
                        required property int index
                        required property string name
                        required property int sources
                        width: ListView.view.width
                        iconName: "scene"
                        label: name
                        detail: sources
                        selected: index === window.currentScene
                        live: index === 1
                        onClicked: window.currentScene = index
                    }
                }
            }
            Panel {
                title: qsTr("Sources")
                Layout.fillWidth: true
                Layout.fillHeight: true
                actions: FluxButton { iconName: "add"; compact: true; tone: "transparent" }
                ListView {
                    anchors.fill: parent
                    anchors.margins: 4
                    model: sources
                    spacing: 2
                    clip: true
                    delegate: SelectableRow {
                        required property int index
                        required property string name
                        required property string icon
                        required property bool shown
                        required property bool locked
                        width: ListView.view.width
                        iconName: icon
                        label: name
                        selected: index === window.currentSource
                        opacity: shown ? 1 : 0.5
                        onClicked: window.currentSource = index
                        trailing: [
                            FluxIcon { name: "visible"; size: 15; color: shown ? Theme.text : Theme.disabled },
                            FluxIcon { name: "lock"; size: 15; color: locked ? Theme.text : Theme.disabled }
                        ]
                    }
                }
            }
        }

        /* Centre: monitors above, audio and outputs below */
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.window
                radius: Theme.radius
                border.color: Theme.border

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    Monitor {
                        id: previewMonitor
                        visible: window.studioMode
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        label: qsTr("Preview")
                        pattern: 1
                        time: window.clock
                    }
                    ColumnLayout {
                        visible: window.studioMode
                        Layout.fillWidth: false
                        Layout.preferredWidth: 104
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 8
                        FluxButton { text: qsTr("Cut"); Layout.fillWidth: true }
                        FluxButton { text: qsTr("Fade"); iconName: "transition"; Layout.fillWidth: true; tone: Theme.accent; toneHover: Theme.accentHover; textColor: Theme.bright }
                        Text {
                            text: "300 ms"
                            color: Theme.muted
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            Layout.alignment: Qt.AlignHCenter
                        }
                    }
                    Monitor {
                        id: programMonitor
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: 1
                        label: qsTr("Program")
                        onAir: window.anyLive
                        pattern: 0
                        time: window.clock
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: false
                Layout.preferredHeight: 262
                Layout.maximumHeight: 262
                spacing: 8

                Panel {
                    title: qsTr("Audio")
                    Layout.preferredWidth: 340
                    Layout.fillHeight: true
                    Row {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 14
                        Repeater {
                            model: [qsTr("Mic 1"), qsTr("Mic 2"), qsTr("Camera 1"), qsTr("Desktop"), qsTr("Master")]
                            delegate: Column {
                                required property string modelData
                                spacing: 6
                                height: parent.height
                                /* Meter; empty until the audio engine exists. */
                                Rectangle {
                                    width: 14
                                    height: parent.height - 44
                                    radius: 3
                                    color: Theme.input
                                    border.color: Theme.border
                                    anchors.horizontalCenter: parent.horizontalCenter
                                }
                                FluxIcon { name: "audio-input"; size: 15; color: Theme.muted; anchors.horizontalCenter: parent.horizontalCenter }
                                Text { text: modelData; color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: 10; anchors.horizontalCenter: parent.horizontalCenter }
                            }
                        }
                    }
                }
                Panel {
                    title: qsTr("Outputs") + "  ·  " + outputs.liveCount + " " + qsTr("running")
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    actions: FluxButton { iconName: "add"; compact: true; tone: "transparent" }
                    Flickable {
                        anchors.fill: parent
                        anchors.margins: 10
                        contentWidth: outputFlow.width
                        contentHeight: outputFlow.height
                        clip: true
                        Flow {
                            id: outputFlow
                            width: parent.parent.width - 20
                            spacing: 8
                            Repeater {
                                model: outputs
                                delegate: OutputCard {
                                    required property int index
                                    required property var model
                                    kind: model.kind
                                    name: model.name
                                    target: model.target
                                    format: model.format
                                    armed: model.armed
                                    running: model.running
                                    seconds: model.seconds
                                    onToggled: outputs.setRunning(index, !running)
                                    onArmToggled: outputs.setProperty(index, "armed", !armed)
                                }
                            }
                        }
                    }
                }
            }
        }

        /* Right: properties and GPU */
        ColumnLayout {
            Layout.preferredWidth: 300
            Layout.fillWidth: false
            Layout.fillHeight: true
            spacing: 8

            Panel {
                title: qsTr("Properties")
                Layout.fillWidth: true
                Layout.fillHeight: true
                Column {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 10
                    Text {
                        text: sources.get(window.currentSource).name
                        color: Theme.bright
                        font.family: Theme.fontFamily
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                    }
                    Text {
                        text: sources.get(window.currentSource).kind
                        color: Theme.accentText
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                    Repeater {
                        model: [[qsTr("Position"), "0, 0"], [qsTr("Size"), "1920 × 1080"], [qsTr("Rotation"), "0°"],
                                [qsTr("Opacity"), "100%"], [qsTr("Blend"), qsTr("Normal")], [qsTr("Upscaler"), qsTr("Off")]]
                        delegate: RowLayout {
                            required property var modelData
                            width: parent.width
                            Text { text: modelData[0]; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize; Layout.fillWidth: true }
                            Rectangle {
                                width: 130; height: 26; radius: 4
                                color: Theme.input
                                border.color: Theme.border
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: 8
                                    text: modelData[1]
                                    color: Theme.text
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSize
                                }
                            }
                        }
                    }
                }
            }
            Panel {
                title: qsTr("GPU")
                Layout.fillWidth: true
                Layout.preferredHeight: 230
                Column {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 6
                    Text { text: GpuStatus.adapterName; color: Theme.bright; font.family: Theme.fontFamily; font.pixelSize: 13; font.weight: Font.DemiBold; width: parent.width; elide: Text.ElideRight }
                    Text {
                        text: GpuStatus.vendor + " · " + GpuStatus.videoMemory + " · FL " + GpuStatus.featureLevel + " · SM " + GpuStatus.shaderModel
                        color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize
                    }
                    Flow {
                        width: parent.width
                        spacing: 4
                        topPadding: 4
                        Repeater {
                            model: GpuStatus.capabilities
                            delegate: Rectangle {
                                required property string modelData
                                height: 20; width: chip.implicitWidth + 14; radius: 10
                                color: Theme.selection
                                Text { id: chip; anchors.centerIn: parent; text: modelData; color: Theme.accentText; font.family: Theme.fontFamily; font.pixelSize: 10; font.weight: Font.DemiBold }
                            }
                        }
                    }
                    Item { width: 1; height: 6 }
                    Text { text: qsTr("Interface renderer: ") + window.apiName(programMonitor.GraphicsInfo.api); color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
                    Text {
                        text: qsTr("GPU time per frame: ") + (programMonitor.gpuFrameMs > 0 ? programMonitor.gpuFrameMs.toFixed(2) + " ms" : "—")
                        color: Theme.text; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize
                    }
                    Text {
                        text: qsTr("Adapters: ") + GpuStatus.adapters.join(", ")
                        color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: 10
                        width: parent.width; wrapMode: Text.WordWrap
                    }
                }
            }
        }
    }

    /* Status bar */
    footer: Rectangle {
        height: 26
        color: Theme.window
        Rectangle { width: parent.width; height: 1; color: Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 16
            Text { text: window.apiName(programMonitor.GraphicsInfo.api); color: Theme.accentText; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize; font.weight: Font.Bold }
            Text { text: GpuStatus.adapterName; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            Text { text: "GPU " + (programMonitor.gpuFrameMs > 0 ? programMonitor.gpuFrameMs.toFixed(2) + " ms" : "—"); color: Theme.muted; font.family: Theme.monoFamily; font.pixelSize: Theme.smallFontSize }
            Text { text: qsTr("Skeleton: sample scenes and outputs, nothing is captured or sent"); color: Theme.warning; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
            Item { Layout.fillWidth: true }
            Text { text: "Development Version " + fluxDevelopmentVersion; color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.smallFontSize }
        }
    }
}

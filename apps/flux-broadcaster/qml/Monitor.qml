import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* A monitor showing one of the engine's outputs, in the viewed canvas's shape. */
Item {
    id: root
    property string label
    property string sceneName
    property bool onAir: false
    property alias output: video.output
    readonly property alias gpuFrameMs: video.gpuFrameMs
    readonly property alias sharedDevice: video.sharedDevice

    /* The monitor of the scene being edited: its sources are moved and sized
     * on it (PreviewEditor). */
    property bool editable: false
    property var sources

    /* The guides drawn over the picture: several at once, kept for all monitors. */
    readonly property var guides: String(AppSettings.values.previewGuides || "").split(",").filter(g => g !== "")
    /* "preview" or "program": whether this monitor shows the guides is a setting of each. */
    property string guideTarget: "program"
    readonly property bool guidesShown: AppSettings.values[guideTarget === "preview" ? "guidesPreview" : "guidesProgram"] !== false
    GuideCatalog { id: catalog }
    function setGuide(id, on) {
        const next = guides.filter(g => g !== id)
        if (on)
            next.push(id)
        AppSettings.setValue("previewGuides", next.join(","))
    }

    signal projectorRequested()
    function refresh() {
        video.update()
        if (both)
            otherVideo.update()
    }

    /* Main and vertical side by side: the edited canvas is on the monitor
     * itself, the other one is drawn by a projector of the engine beside it.
     * The main canvas stays on the left. */
    readonly property bool both: AppSettings.values.previewBothCanvases === true
                                 && EngineController.canvases.length > 1 && EngineController.viewCanvasIndex < 2
    readonly property int otherIndex: EngineController.viewCanvasIndex === 0 ? 1 : 0
    readonly property var otherCanvas: both ? EngineController.canvases[otherIndex] : null
    readonly property int otherNumber: output === VideoMonitorItem.Preview ? 200000 : 200001
    function pushOther() {
        if (!both || !otherCanvas || !visible || otherFrame.width < 16) {
            EngineController.removeProjector(otherNumber)
            return
        }
        EngineController.setProjector(otherNumber, output === VideoMonitorItem.Preview ? "preview" : "program", 0,
                                      otherCanvas.id, Math.round(otherVideo.width * Screen.devicePixelRatio),
                                      Math.round(otherVideo.height * Screen.devicePixelRatio), 0)
    }
    onBothChanged: Qt.callLater(pushOther)
    onOtherCanvasChanged: Qt.callLater(pushOther)
    onVisibleChanged: Qt.callLater(pushOther)
    Component.onDestruction: EngineController.removeProjector(otherNumber)

    /* The chosen source, for the bar under the picture. */
    readonly property int selSource: sources && sources.layers && sources.current >= 0 && sources.current < sources.layers.length
                                     ? sources.layers[sources.current].source : 0
    property var selInfo: ({})
    function refreshSelected() { selInfo = selSource > 0 ? EngineController.sourceInfo(selSource) : ({}) }
    onSelSourceChanged: refreshSelected()
    Component.onCompleted: refreshSelected()
    Connections {
        target: EngineController
        function onSelectionChanged() { root.refreshSelected() }
    }
    FileDialog {
        id: sourceFileDialog
        title: chooser.kind === "image" ? qsTr("Choose an image") : qsTr("Choose a media file")
        nameFilters: chooser.kind === "image"
            ? [qsTr("Images (*.png *.jpg *.jpeg *.jfif *.bmp *.tif *.tiff *.ico *.heic *.avif *.gif *.webp *.exr)")]
            : [qsTr("Media (*.mp4 *.m4v *.mkv *.mov *.webm *.avi *.ts *.m2ts *.mts *.mxf *.flv *.wmv *.mpg *.mpeg *.ogv *.3gp *.gif *.webp *.mp3 *.wav *.flac *.ogg *.opus *.m4a *.aac *.wma *.aiff *.ac3)"),
               qsTr("All files (*)")]
        onAccepted: chooser.apply(decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
    }

    /* Which guides to show. */
    Popup {
        id: guidesMenu
        parent: guidesButton
        x: parent ? parent.width - width : 0
        y: parent ? parent.height + 2 : 0
        width: 250
        margins: 8
        padding: 8
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { color: Theme.raised; border.color: Theme.borderStrong; radius: Theme.menuRadius }
        contentItem: Column {
            spacing: 2
            Repeater {
                model: catalog.list
                delegate: Column {
                    required property var modelData
                    width: guidesMenu.availableWidth
                    FormLabel { visible: modelData.heading !== undefined; text: modelData.heading || ""; topPadding: 4; bottomPadding: 2 }
                    FormCheck {
                        visible: modelData.id !== undefined
                        height: visible ? implicitHeight : 0
                        width: parent.width
                        text: modelData.label || ""
                        checked: root.guides.indexOf(modelData.id) >= 0
                        onToggled: {
                            root.setGuide(modelData.id, checked)
                            checked = Qt.binding(() => root.guides.indexOf(modelData.id) >= 0)
                        }
                    }
                }
            }
            FormCheck {
                width: guidesMenu.availableWidth
                text: qsTr("Show on this monitor")
                checked: root.guidesShown
                onToggled: {
                    AppSettings.setValue(root.guideTarget === "preview" ? "guidesPreview" : "guidesProgram", checked)
                    checked = Qt.binding(() => root.guidesShown)
                }
            }
            FluxButton {
                text: qsTr("Hide all")
                compact: true
                enabled: root.guides.length > 0
                onClicked: AppSettings.setValue("previewGuides", "")
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Rectangle {
                width: 8; height: 8; radius: Theme.r(4)
                color: root.onAir ? Theme.live : Theme.disabled
            }
            Text {
                text: Theme.capitals(root.sceneName !== "" ? root.label + ":" : root.label)
                color: root.onAir ? Theme.bright : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.Bold
                font.letterSpacing: 0.8
                font.capitalization: Font.AllUppercase
            }
            Text {
                Layout.fillWidth: true
                text: root.sceneName
                color: Theme.bright
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                text: EngineController.canvasLabel
                color: Theme.muted
                font.family: Theme.monoFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton {
                id: guidesButton
                iconName: "view-grid"; compact: true; tone: "transparent"
                textColor: root.guides.length > 0 && root.guidesShown ? Theme.accentText : Theme.muted
                ToolTip.visible: hovered && !guidesMenu.visible; ToolTip.text: qsTr("Guides: safe margins and grids")
                onClicked: guidesMenu.visible ? guidesMenu.close() : guidesMenu.open()
            }
            FluxButton {
                iconName: "screenshot"; compact: true; tone: "transparent"; textColor: Theme.muted
                ToolTip.visible: hovered; ToolTip.text: qsTr("Screenshot")
                onClicked: EngineController.takeScreenshot(root.output === VideoMonitorItem.Preview ? "preview" : "program",
                                                           AppSettings.values.screenshotFolder || "")
            }
            FluxButton {
                iconName: "maximize"; compact: true; tone: "transparent"; textColor: Theme.muted
                ToolTip.visible: hovered; ToolTip.text: qsTr("Screen projector")
                onClicked: root.projectorRequested()
            }
        }

        Item {
            id: stage
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            /* Room around the picture for the handles of what goes past it. */
            readonly property int edge: 10
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: root.projectorRequested()
            }
            Rectangle {
                id: frame
                readonly property real aspect: EngineController.canvasAspect > 0 ? EngineController.canvasAspect : 16 / 9
                readonly property real otherAspect: root.otherCanvas ? root.otherCanvas.width / root.otherCanvas.height : 0
                readonly property real gap: root.both ? stage.edge : 0
                readonly property real fit: Math.max(16, Math.min((parent.width - 2 * stage.edge - gap) / (aspect + otherAspect), parent.height - 2 * stage.edge))
                readonly property real start: (parent.width - fit * (aspect + otherAspect) - gap) / 2
                width: fit * aspect
                height: fit
                x: root.both && EngineController.viewCanvasIndex === 1 ? start + fit * otherAspect + gap : start
                y: (parent.height - height) / 2
                color: "black"
                border.width: 2
                border.color: root.onAir ? Theme.live : Theme.border

                VideoMonitorItem {
                    id: video
                    anchors.fill: parent
                    anchors.margins: 2
                }
                GuidesOverlay {
                    anchors.fill: video
                    visible: root.guidesShown
                    guides: root.guides
                    styles: catalog.styles
                }
                Text {
                    visible: !video.sharedDevice
                    anchors.centerIn: parent
                    width: parent.width - 40
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: qsTr("The interface is not running on the engine's Direct3D 12 device, so the picture cannot be shown.")
                    color: Theme.warning
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
            PreviewEditor {
                id: previewEditor
                anchors.fill: parent
                picture: Qt.rect(frame.x + video.x, frame.y + video.y, video.width, video.height)
                visible: root.editable
                sources: root.sources
                onMenuRequested: previewMenu.popup()
            }
            /* The other canvas, above the editor's handles; a click edits it. */
            Rectangle {
                id: otherFrame
                visible: root.both
                width: frame.fit * frame.otherAspect
                height: frame.fit
                x: EngineController.viewCanvasIndex === 1 ? frame.start : frame.start + frame.width + frame.gap
                y: frame.y
                color: "black"
                border.width: 2
                border.color: root.onAir ? Theme.live : Theme.border
                onWidthChanged: Qt.callLater(root.pushOther)
                onHeightChanged: Qt.callLater(root.pushOther)

                VideoMonitorItem {
                    id: otherVideo
                    anchors.fill: parent
                    anchors.margins: 2
                    /* Always the projector: never an output's picture. */
                    projector: root.otherNumber
                }
                MouseArea {
                    id: otherMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: EngineController.viewCanvas(root.otherIndex)
                    ToolTip.visible: containsMouse; ToolTip.delay: 600
                    ToolTip.text: qsTr("Click to edit this canvas")
                }
            }
            /* Right click beside the sources. */
            FluxMenu {
                id: previewMenu
                component Toggle: FluxMenuItem {
                    property string setting
                    checkable: true
                    checked: AppSettings.values[setting] !== false
                    onTriggered: AppSettings.setValue(setting, !(AppSettings.values[setting] !== false))
                }
                FluxMenuItem {
                    iconName: "lock"; text: qsTr("Lock preview")
                    checkable: true
                    checked: AppSettings.values.previewLocked === true
                    onTriggered: AppSettings.setValue("previewLocked", AppSettings.values.previewLocked !== true)
                }
                Toggle { iconName: "stretch"; text: qsTr("Show distances to the edges"); setting: "previewSpacing" }
                FluxMenuSeparator {}
                Toggle { iconName: "magnet"; text: qsTr("Snapping"); setting: "previewSnap" }
                Toggle { iconName: "fit"; text: qsTr("Snap to the edges of the canvas"); setting: "previewSnapEdges"; enabled: previewEditor.snapping }
                Toggle { iconName: "center"; text: qsTr("Snap to the middles of the canvas"); setting: "previewSnapCenter"; enabled: previewEditor.snapping }
                Toggle { iconName: "stack-2"; text: qsTr("Snap to other sources"); setting: "previewSnapSources"; enabled: previewEditor.snapping }
                FluxMenuSeparator {}
                FluxMenuItem { iconName: "maximize"; text: qsTr("Screen projector"); onTriggered: root.projectorRequested() }
            }
        }

        /* Under the picture, for the chosen source: the tools on the left, then
         * what the source shows (its file, device, graphic or scene), to change
         * without opening its settings. Its room is always there, so that the
         * picture does not move when one is chosen. */
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                spacing: 8
                /* Also for a source without a picture (stopped, or sound only). */
                visible: root.editable && root.selSource > 0
                Row {
                    spacing: 4
                    /* Moving and sizing need a picture on the canvas. */
                    enabled: previewEditor.hasSelection
                    opacity: enabled ? 1 : 0.4
                    FluxButton {
                        compact: true; iconName: "magnet"
                        checked: previewEditor.snapping
                        ToolTip.visible: hovered; ToolTip.delay: 500
                        ToolTip.text: qsTr("Snapping: catch on the canvas and on the other sources (Ctrl: not this time)")
                        onClicked: AppSettings.setValue("previewSnap", !previewEditor.snapping)
                    }
                    FluxButton {
                        compact: true; iconName: "maximize"
                        ToolTip.visible: hovered; ToolTip.delay: 500
                        ToolTip.text: qsTr("Fill screen: cover the whole canvas, keeping the shape")
                        onClicked: EngineController.transformSelected("fill")
                    }
                    FluxButton {
                        compact: true; iconName: "fit"
                        ToolTip.visible: hovered; ToolTip.delay: 500
                        ToolTip.text: qsTr("Fit screen: all of it inside the canvas, keeping the shape")
                        onClicked: EngineController.transformSelected("fit")
                    }
                    FluxButton {
                        compact: true; iconName: "lock"
                        checked: previewEditor.lockAspect
                        ToolTip.visible: hovered; ToolTip.delay: 500
                        ToolTip.text: qsTr("Lock aspect: keep the shape while sizing (Shift: the other way)")
                        onClicked: AppSettings.setValue("previewAspectLock", !previewEditor.lockAspect)
                    }
                    FluxButton {
                        compact: true; iconName: "restart"
                        ToolTip.visible: hovered; ToolTip.delay: 500
                        ToolTip.text: qsTr("Reset: the source's own size, at the top left, without crop or rotation")
                        onClicked: EngineController.transformSelected("reset")
                    }
                }
                Rectangle {
                    visible: chooser.visible
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: 16
                    color: Theme.border
                }
                /* The chosen source's content, as in its settings. */
                RowLayout {
                    id: chooser
                    visible: chooser.mode !== ""
                    Layout.fillWidth: true
                    Layout.maximumWidth: 760
                    Layout.preferredHeight: 28
                    spacing: 6

                    readonly property string kind: root.selInfo.kindId || ""
                    readonly property var settings: root.selInfo.settings || ({})
                    /* "file": a file or address; "list": one of a list. */
                    readonly property string mode: modeOf(kind)
                    function modeOf(k) {
                        return k === "media" || k === "image" || k === "browser" ? "file"
                            : ["camera", "display", "window", "game_capture", "ndi", "audio_input", "audio_output", "audio_app", "title", "scene"].indexOf(k) >= 0 ? "list"
                            : ""
                    }
                    /* Listed at once (windows and NDI take a moment: when asked). */
                    function listsAtOnce(k) { return modeOf(k) === "list" && k !== "window" && k !== "game_capture" && k !== "ndi" }
                    readonly property string key: kind === "camera" || kind === "ndi" || kind.startsWith("audio_") ? "device"
                                                  : kind === "title" || kind === "scene" ? kind
                                                  : kind === "browser" ? "url" : kind === "media" || kind === "image" ? "path" : "target"
                    readonly property string value: String(settings[key] !== undefined ? settings[key] : "")
                    readonly property bool lazy: kind === "window" || kind === "game_capture" || kind === "ndi"
                    property var options: []
                    property var audioInputs: []
                    function loadOptions() {
                        options = kind === "title" ? EngineController.motionTitles.map(t => ({ id: t.id, label: t.label }))
                                                   : EngineController.targets(kind)
                        if (kind === "camera")
                            audioInputs = OutputController.audioDevices("input").slice(1)
                    }
                    /* Devices are listed when the source is chosen, except those
                     * that take a moment to find (windows, NDI): when asked.
                     * From the kind itself: `mode` and `lazy` may not have
                     * followed it yet when this runs. */
                    onKindChanged: {
                        options = []
                        if (listsAtOnce(kind))
                            Qt.callLater(loadOptions)
                    }
                    /* Another source, or its device changed: list again when
                     * the choice is not in the list (plugged in since). */
                    onValueChanged: {
                        if (listsAtOnce(kind) && value !== "" && !options.some(o => String(o.id) === value))
                            Qt.callLater(loadOptions)
                    }
                    Component.onCompleted: if (listsAtOnce(kind)) Qt.callLater(loadOptions)
                    /* The graphics arrive from Flux Motion after a moment. */
                    Connections {
                        target: EngineController
                        function onMotionTitlesChanged() {
                            if (chooser.kind === "title")
                                chooser.loadOptions()
                        }
                    }
                    function apply(id) { set(key, id) }
                    function set(name, id) {
                        const change = {}
                        change[name] = String(id)
                        EngineController.setSourceSettings(root.selSource, change)
                    }

                    /* A file or an address. */
                    TextField {
                        id: pathField
                        visible: chooser.mode === "file"
                        Layout.fillWidth: true
                        implicitHeight: 28
                        readOnly: chooser.kind === "image"
                        color: Theme.text
                        selectedTextColor: Theme.bright
                        selectionColor: Theme.selection
                        selectByMouse: true
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.smallFontSize
                        leftPadding: 8
                        text: chooser.kind === "browser" || /^[a-z][a-z0-9+.-]*:\/\//i.test(chooser.value) && !/^file:/i.test(chooser.value)
                              ? chooser.value : chooser.value.replace(/\//g, "\\")
                        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: pathField.activeFocus ? Theme.accent : Theme.border }
                        ToolTip.visible: hovered && !activeFocus && text !== ""
                        ToolTip.delay: 600
                        ToolTip.text: text
                        onEditingFinished: {
                            let value = text.trim()
                            if (value === "" || value === chooser.value || value === chooser.value.replace(/\//g, "\\"))
                                return
                            if (chooser.kind === "browser" && !/^[a-z][a-z0-9+.-]*:/i.test(value))
                                value = "https://" + value
                            chooser.apply(value)
                        }
                    }
                    FluxButton {
                        visible: chooser.mode === "file" && chooser.kind !== "browser"
                        text: qsTr("Choose…"); compact: true
                        onClicked: sourceFileDialog.open()
                    }

                    /* A device, a graphic or a scene. */
                    SettingChoice {
                        visible: chooser.mode === "list"
                        iconName: root.selInfo.icon || "dots"
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        options: chooser.options
                        value: chooser.value
                        missing: chooser.options.length === 0 && chooser.value === "" ? qsTr("Nothing found")
                                 : chooser.value !== "" ? chooser.value : qsTr("Not available (closed or unplugged)")
                        onPressedChanged: if (pressed && chooser.lazy) chooser.loadOptions()
                        onChosen: (id) => chooser.apply(id)
                    }
                    FluxButton {
                        visible: chooser.mode === "list" && chooser.kind !== "title" && chooser.kind !== "scene"
                        iconName: "refresh"; compact: true
                        ToolTip.visible: hovered; ToolTip.text: qsTr("List again")
                        onClicked: chooser.loadOptions()
                    }
                    /* A camera's sound. */
                    SettingChoice {
                        visible: chooser.kind === "camera"
                        icons: ["audio-input", "volume-muted"]
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        options: [{id: "auto", label: qsTr("Automatic (the camera's microphone or HDMI)")}, {id: "none", label: qsTr("No sound")}]
                                 .concat(chooser.audioInputs.map(d => ({id: d.id, label: d.name})))
                        value: chooser.settings.audio || "auto"
                        missing: qsTr("Device not available")
                        ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("The camera's sound")
                        onChosen: (id) => chooser.set("audio", id)
                    }
                    /* Releases the device, or takes it again. */
                    FluxButton {
                        visible: root.selInfo.device === true
                        text: root.selInfo.running ? qsTr("Stop") : qsTr("Start")
                        iconName: root.selInfo.running ? "remove" : "check"
                        compact: true
                        tone: root.selInfo.running ? Theme.button : Theme.accent
                        toneHover: root.selInfo.running ? Theme.hover : Theme.accentHover
                        textColor: root.selInfo.running ? Theme.text : Theme.onAccent
                        ToolTip.visible: hovered; ToolTip.delay: 500
                        ToolTip.text: root.selInfo.running ? qsTr("Release the device; the source keeps its place in the scenes")
                                                           : qsTr("The device is free for other programs")
                        onClicked: { EngineController.setSourceRunning(root.selSource, !root.selInfo.running); root.refreshSelected() }
                    }
                }
                Item { Layout.fillWidth: true; visible: !chooser.visible }
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The cameras of one virtual set or 3D graphic (EngineController.cameras), in
 * the manner of the scene masks: a tile with a picture for each, which shows
 * the source through it, and a card for one of them: its move, played on its
 * own, and the operator's adjustment of where it stands and of its lens. The
 * card is on the camera last picked; a tile's gear picks one without showing
 * it. In studio mode a tile puts its camera in the preview and the next take
 * puts it on the program, as with scenes. Used by the Cameras & Masks dock and
 * the source's settings. */
ColumnLayout {
    id: controls
    property int source: -1
    /* A graphic without a chosen move follows its own timeline: it has a tile
     * for that. */
    property bool timeline: false
    /* What the tiles are of, the id of the shown one, and pictures by id
     * (else the set's own). */
    property var list: cameras.map(c => ({ id: c.camera, name: c.name }))
    property string shown: (cameras.find(c => c.selected) || ({})).camera || ""
    /* The one the preview has: the shown one until another is chosen. */
    property string previewed: (cameras.find(c => c.previewed) || ({})).camera || ""
    readonly property bool studio: EngineController.studioMode
    readonly property string chosenId: studio ? previewed : shown
    property var previews: ({})
    signal chosen(string id)
    onChosen: (id) => { if (!timeline) EngineController.selectCamera(source, id) }

    /* With one camera there is a choice only beside the timeline. */
    readonly property bool choice: list.length > (timeline ? 0 : 1)
    visible: cameras.length > 0 || choice
    spacing: 8

    readonly property var cameras: EngineController.cameras.filter(c => c.source === source)
    /* The camera the card is on: the shown one until another is picked. */
    property string picked
    readonly property var camera: cameras.find(c => c.camera === picked) || cameras.find(c => c.camera === chosenId)
                                  || cameras.find(c => c.inProgram) || cameras[0] || ({})
    readonly property bool moves: (camera.length || 0) > 0
    readonly property var fields: {
        const map = {}
        for (const field of EngineController.cameraFields())
            map[field.id] = field
        return map
    }
    onSourceChanged: picked = ""

    function act(action, value) { EngineController.cameraControl(source, camera.camera, action, value || 0) }
    function set(field, value) { EngineController.setCameraSetting(source, camera.camera, field, value) }
    function value(field) { return (camera.fields || {})[field] ?? fields[field].base }
    function clock(seconds) { return qsTr("%1 s").arg(Number(seconds).toFixed(1)) }

    /* Where the move is, while it can be seen. */
    property real position: 0
    function locate() { if (camera.camera !== undefined) position = EngineController.cameraPosition(source, camera.camera) }
    onCameraChanged: locate()
    Timer {
        interval: 50
        repeat: true
        running: controls.visible && controls.camera.playing === true
        onTriggered: controls.locate()
    }

    /* ── which camera ── */
    FormHeading { visible: controls.choice; text: Theme.capitals(qsTr("Camera")) }
    Flow {
        id: tiles
        Layout.fillWidth: true
        visible: controls.choice
        spacing: 6
        /* As many to a row as fit, filling it. */
        readonly property int columns: Math.max(2, Math.floor((width + spacing) / (118 + spacing)))
        readonly property int tileWidth: Math.min(168, Math.floor((width - (columns - 1) * spacing) / columns))
        Repeater {
            model: controls.list.length + (controls.timeline ? 1 : 0)
            delegate: Rectangle {
                id: tile
                required property int index
                readonly property bool follow: controls.timeline && index === 0
                readonly property var entry: follow ? ({ id: "", name: qsTr("Follow timeline") })
                                                    : (controls.list[index - (controls.timeline ? 1 : 0)] || ({}))
                readonly property var item: (!follow && controls.cameras.find(c => c.camera === entry.id)) || ({})
                readonly property bool current: controls.chosenId === entry.id
                /* On the program while another waits in the preview. */
                readonly property bool live: controls.studio && !current && controls.shown === entry.id
                readonly property bool edited: !follow && item.camera !== undefined && item.camera === controls.camera.camera
                width: tiles.tileWidth
                height: picture.height + 28
                radius: Theme.r(6)
                color: current ? Theme.selection : hover.hovered ? Theme.hover : Theme.input
                border.color: current ? Theme.accent : live ? Theme.live : hover.hovered ? Theme.borderStrong : Theme.border
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    onTapped: {
                        controls.picked = tile.entry.id
                        controls.chosen(tile.entry.id)
                    }
                }
                Image {
                    id: picture
                    x: 4; y: 4
                    width: parent.width - 8
                    height: Math.round(width * 9 / 16)
                    fillMode: Image.PreserveAspectFit
                    mipmap: true
                    source: controls.previews[tile.entry.id] ? "data:image/png;base64," + controls.previews[tile.entry.id]
                                                             : (tile.item.preview || "")
                }
                FluxIcon {
                    visible: picture.status !== Image.Ready
                    anchors.centerIn: picture
                    name: tile.follow ? "playlist" : "source-camera"
                    size: 22
                    color: Theme.muted
                }
                /* Its card, without showing it. */
                Rectangle {
                    visible: tile.item.camera !== undefined && (hover.hovered || tile.edited)
                    x: parent.width - width - 7; y: 7
                    width: 22; height: 22
                    radius: Theme.r(5)
                    color: tile.edited ? Theme.accent : gear.hovered ? Theme.hover : Theme.raised
                    border.color: tile.edited ? Theme.accent : Theme.borderStrong
                    FluxIcon {
                        anchors.centerIn: parent
                        name: "settings"
                        size: 14
                        color: tile.edited ? Theme.onAccent : Theme.text
                    }
                    HoverHandler { id: gear; cursorShape: Qt.PointingHandCursor }
                    TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: controls.picked = tile.entry.id }
                    ToolTip.visible: gear.hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Adjust this camera without showing it")
                }
                Row {
                    id: caption
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 5
                    spacing: 5
                    Rectangle {
                        visible: tile.item.inProgram === true || tile.item.inPreview === true
                        anchors.verticalCenter: parent.verticalCenter
                        width: 7; height: 7; radius: Theme.r(3.5)
                        color: tile.item.inProgram ? Theme.live : Theme.accent
                    }
                    FluxIcon {
                        visible: tile.item.playing === true
                        anchors.verticalCenter: parent.verticalCenter
                        name: "play"
                        size: 11
                        color: tile.current ? Theme.bright : Theme.muted
                    }
                    Text {
                        width: Math.min(implicitWidth, tile.width - 44)
                        elide: Text.ElideRight
                        text: tile.entry.name || ""
                        color: tile.current ? Theme.bright : Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                    }
                }
            }
        }
    }

    component Value: Text {
        color: Theme.muted
        font.family: Theme.monoFamily
        font.pixelSize: Theme.smallFontSize
    }
    component Caption: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        font.weight: Font.DemiBold
    }
    component Act: FluxButton {
        property string hint
        compact: true
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: hint
        Accessible.name: hint
    }
    component Rule: Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
    component FieldDial: FormDial {
        property string field
        readonly property var info: controls.fields[field]
        label: info.label
        from: info.from; to: info.to; step: info.step; base: info.base
        unit: info.unit; decimals: info.decimals
        value: controls.value(field)
        onTurned: (v) => controls.set(field, v)
    }
    /* Two fields on a pad and a third under them, as a scene mask's. */
    component Pad: RowLayout {
        id: pad
        property string title
        property string across      // fields: to the right, upwards, and the slider's
        property string up
        property string slide
        property bool logarithmic: false
        /* What a pixel of the pad moves. */
        property real scale: 0.01
        readonly property var ax: controls.fields[across]
        readonly property var ay: controls.fields[up]
        readonly property var sl: controls.fields[slide]
        function shown(field) {
            const info = controls.fields[field]
            return controls.value(field).toFixed(info.decimals) + (info.unit === "°" || info.unit === "%" ? "" : " ") + info.unit
        }
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        spacing: 10
        MaskPad {
            Layout.alignment: Qt.AlignTop
            valueX: controls.value(pad.across)
            valueY: -controls.value(pad.up)
            step: pad.scale
            fineStep: pad.scale / 5
            decimals: Math.max(pad.ax.decimals, 1)
            limitX: pad.ax.to
            limitY: pad.ay.to
            onMoved: (x, y) => { controls.set(pad.across, x); controls.set(pad.up, -y) }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignTop
            spacing: 2
            Caption { text: pad.title }
            Value {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: pad.across === "right" ? qsTr("X %1   Y %2").arg(pad.shown(pad.across)).arg(pad.shown(pad.up))
                                             : pad.ax.label + " " + pad.shown(pad.across) + "   " + pad.ay.label + " " + pad.shown(pad.up)
            }
            Value { Layout.fillWidth: true; elide: Text.ElideRight; text: pad.sl.label + " " + pad.shown(pad.slide) }
            FluxSlider {
                Layout.fillWidth: true
                from: pad.logarithmic ? Math.log(pad.sl.from) : pad.sl.from
                to: pad.logarithmic ? Math.log(pad.sl.to) : pad.sl.to
                value: pad.logarithmic ? Math.log(controls.value(pad.slide)) : controls.value(pad.slide)
                onMoved: {
                    const v = pad.logarithmic ? Math.exp(value) : value
                    controls.set(pad.slide, Math.round(v / pad.sl.step) * pad.sl.step)
                }
                Accessible.name: pad.sl.label
            }
            RowLayout {
                spacing: 4
                FluxButton { text: qsTr("Center"); compact: true
                             onClicked: { controls.set(pad.across, pad.ax.base); controls.set(pad.up, pad.ay.base) } }
                FluxButton { text: pad.sl.base + (pad.sl.unit === "%" ? "%" : " " + pad.sl.unit); compact: true
                             onClicked: controls.set(pad.slide, pad.sl.base) }
            }
        }
    }

    /* ── its card ── */
    Rectangle {
        Layout.fillWidth: true
        visible: controls.camera.camera !== undefined
        implicitHeight: content.implicitHeight + 16
        color: Theme.raised
        border.color: Theme.border
        radius: Theme.r(8)

        ColumnLayout {
            id: content
            x: 8; y: 8
            width: parent.width - 16
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: controls.camera.name || ""
                    elide: Text.ElideRight
                    color: Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    visible: controls.camera.inProgram === true || controls.camera.inPreview === true
                    implicitWidth: badge.implicitWidth + 12
                    implicitHeight: 18
                    radius: Theme.r(4)
                    color: controls.camera.inProgram ? Theme.live : Theme.accent
                    Text {
                        id: badge
                        anchors.centerIn: parent
                        text: controls.camera.inProgram ? qsTr("On air") : qsTr("Preview")
                        color: Theme.onAccent
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.smallFontSize
                        font.weight: Font.DemiBold
                    }
                }
                FluxButton {
                    visible: controls.choice && controls.chosenId !== controls.camera.camera
                    compact: true
                    iconName: "eye"
                    text: controls.studio ? qsTr("Preview") : qsTr("Show")
                    onClicked: controls.chosen(controls.camera.camera)
                }
                Act {
                    iconName: "undo"
                    hint: qsTr("Reset the position and lens")
                    enabled: controls.camera.adjusted === true
                    onClicked: EngineController.resetCameraAdjust(controls.source, controls.camera.camera)
                }
            }

            /* The move. */
            FormHint {
                Layout.fillWidth: true
                visible: !controls.moves
                text: qsTr("This camera has no animation: it stands still.")
            }
            RowLayout {
                Layout.fillWidth: true
                visible: controls.moves
                spacing: 4
                Act { iconName: "previous"; hint: qsTr("Back to its start"); onClicked: controls.act("reset") }
                Act { iconName: "arrow-left"; hint: qsTr("Play in reverse"); onClicked: controls.act("reverse")
                      checked: controls.camera.playing === true && controls.camera.backwards === true }
                Act { iconName: controls.camera.playing ? "pause" : "play"
                      hint: controls.camera.playing ? qsTr("Pause") : qsTr("Play")
                      tone: Theme.accent; toneHover: Theme.accentHover
                      onClicked: controls.act("toggle") }
                Act { iconName: "arrow-right"; hint: qsTr("Play forwards"); onClicked: controls.act("forward")
                      checked: controls.camera.playing === true && controls.camera.backwards === false }
                FluxSlider {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 50
                    from: 0
                    to: Math.max(0.1, controls.camera.length || 0)
                    value: controls.position
                    onMoved: { controls.act("seek", value); controls.locate() }
                    Accessible.name: qsTr("Position in the move")
                }
                Value { text: controls.clock(controls.position) + " / " + controls.clock(controls.camera.length || 0) }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: controls.moves
                spacing: 6
                SettingChoice {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 150
                    iconName: "repeat"
                    options: [{ id: "", label: controls.timeline ? qsTr("Follow the graphic's timeline") : qsTr("Stand still"), icon: "none" },
                              { id: "once", label: qsTr("Once"), icon: "next" },
                              { id: "loop", label: qsTr("Loop"), icon: "repeat" },
                              { id: "bounce", label: qsTr("Back and forth"), icon: "arrows-shuffle" }]
                    value: controls.camera.mode || ""
                    onChosen: (id) => controls.set("mode", id)
                    Accessible.name: qsTr("Animation")
                }
                Act {
                    iconName: "flip-h"
                    text: qsTr("Reverse")
                    hint: qsTr("In reverse: from its end to its start")
                    checked: controls.camera.reverse === true
                    onClicked: controls.set("reverse", controls.camera.reverse !== true)
                }
            }
            FormDial {
                visible: controls.moves
                label: qsTr("Speed")
                from: 10; to: 400; step: 5; base: 100; unit: "%"
                value: controls.camera.speed || 100
                onTurned: (v) => controls.set("speed", v)
            }
            FluxSwitch {
                visible: controls.moves && (controls.camera.mode || "") !== ""
                text: qsTr("Start when it comes into the program")
                checked: controls.camera.auto === true
                onToggled: (on) => controls.set("auto", on)
            }
            Rule {}

            /* Where it stands and looks. */
            GridLayout {
                Layout.fillWidth: true
                columns: content.width > 520 ? 2 : 1
                columnSpacing: 16
                rowSpacing: 8
                Pad { title: qsTr("Position"); across: "right"; up: "up"; slide: "forward"; scale: 0.02 }
                Pad { title: qsTr("Direction and zoom"); across: "pan"; up: "tilt"; slide: "zoom"; logarithmic: true; scale: 0.2 }
            }
            FieldDial { field: "blur" }
            FieldDial { field: "focus" }
        }
    }
}

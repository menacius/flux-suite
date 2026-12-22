import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* One title source's own options (EngineController.titleSetups), as the OBS
 * plugin has them: the camera it is shown through, what it does as it comes
 * into and leaves the program, and the scenes its Scene Masks show. Used by
 * the Cameras & Masks dock and the source's settings. */
ColumnLayout {
    id: options
    property var setup: ({})
    property bool behaviour: false // cue and uncue with the program
    spacing: 8

    readonly property var cameras: setup.cameras || []
    readonly property var masks: setup.masks || []
    readonly property var scenes: setup.scenes || []
    readonly property var sceneChoices: [{ id: 0, name: qsTr("None") }].concat(scenes)
    function set(key, value) { EngineController.setTitleOption(setup.source, key, String(value)) }

    /* A frame through each camera, from the renderer. */
    property var previews: ({})
    property string previewTitle: cameras.length > 0 ? (setup.title || "") : ""
    function loadPreviews() {
        if (previewTitle === "") { previews = {}; return }
        const title = previewTitle
        calls.call("camera-previews", [title], (ok, result) => {
            if (ok && title === options.previewTitle) options.previews = result
        })
    }
    onPreviewTitleChanged: loadPreviews()
    Component.onCompleted: loadPreviews()
    GraphicsCalls { id: calls }
    Connections {
        target: EngineController
        function onMotionTitlesChanged() {
            if (EngineController.motionState === "") options.loadPreviews()
        }
    }

    FormHint {
        Layout.fillWidth: true
        visible: options.setup.supported === false
        color: Theme.warning
        text: qsTr("Cameras and Scene Masks need a newer Graphics version: update Graphics.")
    }

    FluxSwitch {
        Layout.fillWidth: true
        visible: options.behaviour
        text: qsTr("Cue the first row when it comes into the program")
        checked: options.setup.cueOnActive === true
        onToggled: (on) => options.set("cueOnActive", on ? 1 : 0)
    }
    FluxSwitch {
        Layout.fillWidth: true
        visible: options.behaviour
        text: qsTr("Uncue before a scene transition: play out, then change scene")
        checked: options.setup.uncueBeforeTransition === true
        onToggled: (on) => options.set("uncueBeforeTransition", on ? 1 : 0)
    }

    /* ── camera ── */
    FormHeading { visible: options.cameras.length > 0; text: qsTr("Camera") }
    Flow {
        Layout.fillWidth: true
        visible: options.cameras.length > 0
        spacing: 6
        Repeater {
            model: options.cameras.length + 1
            delegate: Rectangle {
                id: tile
                required property int index
                readonly property var camera: index === 0 ? ({ id: "", name: qsTr("Follow timeline") })
                                                          : (options.cameras[index - 1] || ({}))
                readonly property bool current: options.setup.camera === camera.id
                width: 104
                height: 78
                radius: Theme.r(6)
                color: current ? Theme.selection : hover.hovered ? Theme.hover : Theme.input
                border.color: current ? Theme.accent : Theme.border
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: options.set("camera", tile.camera.id) }
                Image {
                    x: 4; y: 4
                    width: parent.width - 8
                    height: 54
                    fillMode: Image.PreserveAspectFit
                    source: options.previews[tile.camera.id] ? "data:image/png;base64," + options.previews[tile.camera.id] : ""
                }
                FluxIcon {
                    visible: tile.index === 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 18
                    name: "playlist"
                    size: 22
                    color: Theme.muted
                }
                Text {
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 3
                    x: 4
                    width: parent.width - 8
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: tile.camera.name || ""
                    color: tile.current ? Theme.bright : Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.smallFontSize
                }
            }
        }
    }

    /* ── scene masks ── */
    FormHeading { visible: options.masks.length > 0; text: qsTr("Scene masks") }
    FluxSwitch {
        Layout.fillWidth: true
        visible: options.masks.length > 0
        text: qsTr("Keep the scenes within their mask bounds")
        checked: options.setup.clipMasks !== false
        onToggled: (on) => options.set("clipMasks", on ? 1 : 0)
    }
    Repeater {
        /* By index: the delegate stays while its values change (dragging). */
        model: options.masks.length
        delegate: Rectangle {
            id: card
            required property int index
            readonly property var mask: options.masks[index] || ({})
            readonly property bool assigned: mask.scene > 0
            function set(field, value) { options.set("mask." + mask.id + "." + field, value) }
            Layout.fillWidth: true
            implicitHeight: content.implicitHeight + 16
            color: Theme.raised
            border.color: Theme.border
            radius: Theme.r(8)

            ColumnLayout {
                id: content
                x: 8; y: 8
                width: parent.width - 16
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        Layout.fillWidth: true
                        text: card.mask.name || ""
                        elide: Text.ElideRight
                        color: Theme.text
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        font.weight: Font.DemiBold
                    }
                    FormChoice { iconName: "scene";
                        Layout.preferredWidth: 150
                        model: options.sceneChoices
                        textRole: "name"
                        currentIndex: Math.max(0, options.sceneChoices.findIndex(s => s.id === card.mask.scene))
                        onActivated: (i) => card.set("scene", options.sceneChoices[i].id)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: card.assigned
                    spacing: 10
                    MaskPad {
                        valueX: card.mask.x || 0
                        valueY: card.mask.y || 0
                        onMoved: (x, y) => { card.set("x", x); card.set("y", y) }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: qsTr("X %1   Y %2").arg((card.mask.x || 0).toFixed(1)).arg((card.mask.y || 0).toFixed(1))
                            color: Theme.muted
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        Text {
                            text: qsTr("Zoom %1%").arg(Math.round(card.mask.zoom || 100))
                            color: Theme.muted
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                        /* Logarithmic, 1–800 %: 100 % is easy to hit. */
                        FluxSlider {
                            Layout.fillWidth: true
                            from: 0; to: 1
                            value: Math.log(card.mask.zoom || 100) / Math.log(800)
                            onMoved: card.set("zoom", Math.round(Math.pow(800, value)))
                        }
                        RowLayout {
                            spacing: 4
                            FluxButton { text: qsTr("Center"); compact: true; onClicked: { card.set("x", 0); card.set("y", 0) } }
                            FluxButton { text: qsTr("100%"); compact: true; onClicked: card.set("zoom", 100) }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: card.assigned
                    spacing: 6
                    FormChoice { iconName: "source-camera";
                        id: fit
                        readonly property var choices: [
                            { id: 0, name: qsTr("Fit to the box") }, { id: 1, name: qsTr("Fill horizontally") },
                            { id: 2, name: qsTr("Fill vertically") }, { id: 6, name: qsTr("Fit to the long side") },
                            { id: 7, name: qsTr("Fit to the short side") }, { id: 5, name: qsTr("Stretch") }
                        ]
                        Layout.fillWidth: true
                        model: choices
                        textRole: "name"
                        currentIndex: Math.max(0, choices.findIndex(c => c.id === card.mask.box))
                        onActivated: (i) => card.set("box", choices[i].id)
                    }
                    FormChoice { iconName: "center";
                        Layout.fillWidth: true
                        model: [qsTr("Top left"), qsTr("Top"), qsTr("Top right"), qsTr("Left"), qsTr("Center"),
                                qsTr("Right"), qsTr("Bottom left"), qsTr("Bottom"), qsTr("Bottom right")]
                        currentIndex: card.mask.anchor === undefined ? 4 : card.mask.anchor
                        onActivated: (i) => card.set("anchor", i)
                    }
                }
                FluxSwitch {
                    Layout.fillWidth: true
                    visible: card.assigned
                    text: qsTr("Move the scene with the mask")
                    checked: card.mask.move !== false
                    onToggled: (on) => card.set("move", on ? 1 : 0)
                }
            }
        }
    }
}

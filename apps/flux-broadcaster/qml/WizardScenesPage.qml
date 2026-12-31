import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* A wizard's page: the scenes to begin with, the camera and the screen they
 * show, and the collection of graphics they are dressed in (a series of the
 * template library). prepare() adds the graphics to the scene collection in
 * use, which takes a moment, and then makes the scenes in it, beside any it
 * has. */
ColumnLayout {
    id: page
    /* The collection to be filled has scenes of its own already. */
    property bool existing: false
    property string starter: "empty"
    property string screen: "display:"
    property string camera
    property string camera2
    property bool vertical: false
    property var displays: []
    property var cameras: []
    /* The graphics: the series, those of the library, and what became of them. */
    property string graphics
    property var library: []
    property bool reading: false
    property bool preparing: false
    property string problem
    spacing: 12

    /* Each scene: its layers from the back, [what, x, y, width, height] in
     * parts of the canvas, or [what] for all of it. S the screen, A and B
     * the cameras. The card shows `shown`. */
    readonly property var starters: [
        { id: "empty", name: existing ? qsTr("Keep my scenes") : qsTr("Empty"), scenes: [], uses: "", shown: [],
          text: existing ? qsTr("Nothing is added.") : qsTr("One empty scene, to build as you like.") },
        { id: "screen", name: qsTr("Screen and camera"), uses: "SA",
          text: qsTr("Games, lessons, presentations."),
          shown: [["S"], ["A", 0.72, 0.7, 0.26, 0.26]],
          scenes: [{ name: qsTr("Screen with camera"), layers: [["S"], ["A", 0.72, 0.7, 0.26, 0.26]] },
                   { name: qsTr("Screen"), layers: [["S"]] },
                   { name: qsTr("Camera"), layers: [["A"]] }] },
        { id: "talk", name: qsTr("Talk"), uses: "AS",
          text: qsTr("Camera first, the screen beside it."),
          shown: [["A", 0.02, 0.34, 0.32, 0.32], ["S", 0.36, 0.19, 0.62, 0.62]],
          scenes: [{ name: qsTr("Camera"), layers: [["A"]] },
                   { name: qsTr("Camera beside the screen"), layers: [["A", 0.02, 0.34, 0.32, 0.32], ["S", 0.36, 0.19, 0.62, 0.62]] },
                   { name: qsTr("Screen"), layers: [["S"]] }] },
        { id: "interview", name: qsTr("Two cameras"), uses: "AB",
          text: qsTr("A host and a guest, together and apart."),
          shown: [["A", 0.01, 0.2575, 0.485, 0.485], ["B", 0.505, 0.2575, 0.485, 0.485]],
          scenes: [{ name: qsTr("Both cameras"), layers: [["A", 0.01, 0.2575, 0.485, 0.485], ["B", 0.505, 0.2575, 0.485, 0.485]] },
                   { name: qsTr("Camera 1"), layers: [["A"]] },
                   { name: qsTr("Camera 2"), layers: [["B"]] }] }
    ]
    readonly property var chosen: starters.find(s => s.id === starter) || starters[0]
    readonly property bool usesScreen: chosen.uses.indexOf("S") >= 0
    readonly property bool usesCamera: chosen.uses.indexOf("A") >= 0
    readonly property bool usesSecond: chosen.uses.indexOf("B") >= 0
    readonly property var later: ({ id: "", label: qsTr("Choose later"), icon: "dots" })
    readonly property var screens: [later].concat(displays.map(d => ({ id: "display:" + d.id, label: d.label, icon: "source-display" })))
        .concat([{ id: "game:", label: qsTr("The game in full screen"), icon: "source-game" }])
    readonly property bool hasVertical: existing && EngineController.canvases.length > 1
    readonly property string summary: [chosen.name].concat(usesScreen ? [nameOf(screens, screen)] : [])
        .concat(usesCamera ? [nameOf([later].concat(cameras), camera)] : [])
        .concat(usesSecond ? [nameOf([later].concat(cameras), camera2)] : [])
        .concat(vertical ? [qsTr("vertical canvas")] : []).join(" · ")

    /* ── the collection of graphics ── */
    readonly property var graphicsChoices: {
        const names = [...new Set(library.map(e => e.series))].sort((a, b) => a.localeCompare(b))
        return [{ id: "", label: qsTr("No graphics"), icon: "none" }]
            .concat(names.map(n => ({ id: n, label: n, icon: "source-title" })))
    }
    readonly property var pieces: library.filter(e => e.series === graphics)
    readonly property string graphicsSummary: graphics !== "" ? qsTr("%1 · %2 graphics").arg(graphics).arg(pieces.length)
                                                              : qsTr("No graphics")
    /* What the scenes use of it: a name for the cameras, the programme's mark,
     * a layout whose windows show two scenes, and a full screen to open with. */
    readonly property var plan: {
        const first = (list, wanted) => list.find(wanted) || list[0] || null
        const of = type => pieces.filter(e => e.type === type)
        const names = of("Lower Thirds")
        const holding = of("Holding Screens").concat(of("Full Screen")).filter(e => e.sceneWindows === 0)
        return {
            name: names[0] || null,
            guest: names[1] || names[0] || null,
            mark: of("Bugs")[0] || null,
            opening: first(holding, e => /start|stand by|opening/i.test(e.title)),
            layouts: pieces.filter(e => e.sceneWindows === 2)
        }
    }
    /* The pictures shown: those the scenes use first. */
    readonly property var shownPieces: {
        const used = [plan.opening, plan.name].concat(plan.layouts).concat([plan.mark]).filter(e => e)
        return [...new Set(used.concat(pieces))].slice(0, 4)
    }
    function readGraphics() {
        if (reading)
            return
        reading = true
        problem = ""
        calls.call("templates-list", [], (ok, r) => {
            reading = false
            if (!ok) {
                problem = String(r)
                return
            }
            /* Stingers are not graphics of a scene, and a virtual set is a source of its own. */
            library = (r.entries || []).filter(e => !e.stinger && e.series !== "Virtual Sets")
        })
    }
    /* Graphics start only for whoever comes to this page. */
    onVisibleChanged: if (visible && library.length === 0) readGraphics()
    GraphicsCalls { id: calls }

    /* Adds the collection's graphics, waits until they are listed with their
     * windows, makes the scenes and calls done(). What cannot be added is left
     * out: the scenes are made in any case. */
    property var added: []
    property var then: null
    property string home
    function prepare(done) {
        added = []
        then = done
        home = Workspace.collection
        const wanted = pieces.slice()
        if (wanted.length === 0) {
            finish()
            return
        }
        preparing = true
        let error = ""
        const next = () => {
            if (!preparing)
                return
            const piece = wanted.shift()
            if (piece) {
                calls.call("template-use", [piece.path], (ok, r) => {
                    if (ok)
                        added.push({ piece: piece, id: String(r) })
                    else
                        error = String(r)
                    next()
                })
                patience.restart()
                return
            }
            if (error !== "")
                EngineController.reportError(qsTr("Some graphics were not added: %1").arg(error))
            listing = true
            patience.restart()
            EngineController.refreshMotionTitles()
        }
        next()
    }
    property bool listing: false
    function listed(id) { return EngineController.motionTitles.find(t => t.id === id) }
    Connections {
        target: EngineController
        enabled: page.listing
        function onMotionTitlesChanged() {
            if (page.added.every(a => page.listed(a.id)))
                page.finish()
        }
    }
    Timer {
        id: patience
        interval: 45000
        onTriggered: {
            EngineController.reportError(qsTr("Graphics did not answer: the scenes were made with what was added."))
            page.finish()
        }
    }
    function finish() {
        patience.stop()
        listing = false
        preparing = false
        const done = then
        then = null
        /* Another scene collection was opened meanwhile: not that one. */
        if (Workspace.collection === home)
            build()
        if (done)
            done()
    }

    function nameOf(list, id) { return (list.find(d => d.id === id) || later).label }
    function read() {
        displays = EngineController.targets("display")
        cameras = EngineController.targets("camera")
    }
    function load() {
        read()
        starter = "empty"
        graphics = ""
        library = []
        if (visible)
            readGraphics()
        vertical = false
        screen = displays.length > 0 ? "display:" + displays[0].id : ""
        camera = cameras.length > 0 ? cameras[0].id : ""
        camera2 = cameras.length > 1 ? cameras[1].id : ""
    }

    /* The source of what a layer shows; 0 if it is to be chosen later.
     * A camera opens once: one the collection has already is used again. */
    function add(what, made) {
        const id = what === "S" ? screen : what === "A" ? camera : camera2
        if (id === "")
            return 0
        const key = what === "S" ? id : "camera:" + id
        if (!made[key] && what !== "S") {
            const same = EngineController.existingSources().find(
                e => e.kind === "camera" && (EngineController.sourceInfo(e.source).settings || {}).device === id)
            if (same)
                made[key] = same.source
        }
        if (made[key]) {
            EngineController.addExistingSource(made[key], true)
            return made[key]
        }
        if (what !== "S")
            made[key] = EngineController.addSource("camera", id, nameOf(cameras, id), "", true)
        else if (id === "game:")
            made[key] = EngineController.addSource("game_capture", "", qsTr("Game"), "", true)
        else
            made[key] = EngineController.addSource("display", id.substring(8), nameOf(screens, id), "", true)
        return made[key]
    }
    /* A graphic at the front of the scene being made; its source, or 0. */
    function addGraphic(piece, made) {
        const use = piece ? added.find(a => a.piece.path === piece.path) : null
        const title = use ? listed(use.id) : null
        if (!title)
            return 0
        if (made[use.id])
            EngineController.addExistingSource(made[use.id], true)
        else
            made[use.id] = EngineController.addSource("title", use.id, title.label, "", true)
        return made[use.id]
    }
    function windowsOf(piece) {
        const use = added.find(a => a.piece.path === piece.path)
        const title = use ? listed(use.id) : null
        return title ? (title.meta || {}).masks || [] : []
    }
    /* The layout for a scene of two pictures: one with a window for slides, a
     * game or a screen when it shows one, else one for two people. */
    function layoutFor(scene) {
        const screen = scene.layers.some(l => l[0] === "S")
        return plan.layouts.find(piece => {
            const windows = windowsOf(piece)
            return windows.length === 2 && /content|slide|game|screen|full frame/i.test(windows[0].name) === screen
        }) || null
    }
    function build() {
        /* In studio mode scenes are made on the preview: nothing goes on air. */
        const studio = EngineController.studioMode
        EngineController.studioMode = true
        if (chosen.scenes.length > 0) {
            EngineController.viewCanvas(0)
            const made = {}
            const single = {}
            const dressed = []
            const canvas = EngineController.video
            /* The one empty scene of a new collection becomes the first. */
            const reuse = EngineController.scenes.length === 1 && EngineController.scenes[0].layerCount === 0
            const from = reuse ? 0 : EngineController.scenes.length
            chosen.scenes.forEach((scene, i) => {
                if (i > 0 || !reuse)
                    EngineController.addScene()
                else
                    EngineController.activateScene(0)
                const name = EngineController.freeSourceName(scene.name)
                EngineController.renameScene(EngineController.scenes.length - 1, name)
                const layout = scene.layers.length === 2 ? layoutFor(scene) : null
                if (layout) {
                    dressed.push({ layers: scene.layers, piece: layout, source: addGraphic(layout, made) })
                    addGraphic(plan.mark, made)
                    return
                }
                for (const layer of scene.layers) {
                    if (!add(layer[0], made) || layer.length === 1)
                        continue
                    /* The new layer is the first, and the one selected. */
                    EngineController.setLayerRect(0, layer[1] * canvas.width, layer[2] * canvas.height,
                                                  layer[3] * canvas.width, layer[4] * canvas.height, false, false)
                    EngineController.setSelectedBounds("scale_inner")
                }
                /* In place, and out of sight until cued. */
                if (scene.layers.length === 1 && scene.layers[0][0] !== "S")
                    addGraphic(scene.layers[0][0] === "B" ? plan.guest : plan.name, made)
                addGraphic(plan.mark, made)
                if (scene.layers.length === 1)
                    single[scene.layers[0][0]] = EngineController.scenes[EngineController.scenes.length - 1].id
            })
            if (plan.opening && added.some(a => a.piece.path === plan.opening.path)) {
                EngineController.addScene()
                EngineController.renameScene(EngineController.scenes.length - 1,
                                             EngineController.freeSourceName(qsTr("Opening")))
                /* A full screen comes with its scene. */
                EngineController.setTitleOption(addGraphic(plan.opening, made), "cueOnActive", "1")
            }
            /* The windows show the scenes of one picture, now that they are all
             * made: the first one the screen, or the first of two people. */
            for (const scene of dressed) {
                const windows = windowsOf(scene.piece)
                const order = scene.layers.map(l => l[0]).sort((a, b) => (b === "S") - (a === "S"))
                order.forEach((what, i) => EngineController.setTitleOption(scene.source, "mask." + windows[i].id + ".scene",
                                                                           String(single[what] || 0)))
                EngineController.setTitleOption(scene.source, "cueOnActive", "1")
            }
            EngineController.activateScene(from)
        }
        if (vertical && !hasVertical) {
            EngineController.addCanvas("vertical")
            EngineController.viewCanvas(0)
        }
        EngineController.studioMode = studio
    }

    WizardHeading {
        title: qsTr("Scenes")
        text: page.existing ? qsTr("Scenes to add to the scene collection “%1”.").arg(Workspace.collection)
                            : qsTr("What to begin with. Everything can be changed, and more added, afterwards.")
    }
    Flow {
        id: cards
        Layout.fillWidth: true
        spacing: 10
        Repeater {
            model: page.starters
            delegate: AbstractButton {
                id: card
                required property var modelData
                readonly property bool picked: page.starter === modelData.id
                width: Math.max(140, (cards.width - 30) / 4 - 0.5)
                height: 176
                padding: 8
                hoverEnabled: true
                onClicked: page.starter = modelData.id
                background: Rectangle {
                    radius: Theme.r(8)
                    color: card.picked ? Theme.selection : card.hovered ? Theme.hover : Theme.raised
                    border.color: card.picked || card.visualFocus ? Theme.accent : Theme.border
                }
                contentItem: Column {
                    spacing: 6
                    Rectangle {
                        id: picture
                        width: parent.width
                        height: Math.round(width * 9 / 16)
                        radius: Theme.r(4)
                        color: Theme.gutter
                        clip: true
                        Repeater {
                            model: card.modelData.shown
                            delegate: Rectangle {
                                required property var modelData
                                readonly property bool screen: modelData[0] === "S"
                                x: (modelData[1] || 0) * picture.width
                                y: (modelData[2] || 0) * picture.height
                                width: (modelData[3] || 1) * picture.width
                                height: (modelData[4] || 1) * picture.height
                                radius: Theme.r(3)
                                color: screen ? Theme.button : Theme.accent
                                border.color: Theme.gutter
                                FluxIcon {
                                    anchors.centerIn: parent
                                    name: parent.screen ? "source-display" : "source-camera"
                                    size: Math.max(12, Math.min(24, parent.height * 0.5))
                                    color: parent.screen ? Theme.muted : Theme.onAccent
                                }
                            }
                        }
                        FluxIcon {
                            anchors.centerIn: parent
                            visible: card.modelData.shown.length === 0
                            name: page.existing ? "check" : "scene"
                            size: 24
                            color: Theme.muted
                        }
                    }
                    Text {
                        width: parent.width
                        text: card.modelData.name
                        color: card.picked ? Theme.bright : Theme.text
                        elide: Text.ElideRight
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        font.weight: Font.DemiBold
                    }
                    FormHint { width: parent.width; text: card.modelData.text; maximumLineCount: 3; elide: Text.ElideRight }
                }
            }
        }
    }
    FormLabel { text: qsTr("Collection of graphics") }
    SettingChoice {
        Layout.fillWidth: true
        iconName: "source-title"
        enabled: page.library.length > 0
        options: page.graphicsChoices
        value: page.graphics
        onChosen: (id) => page.graphics = id
    }
    FormHint {
        Layout.fillWidth: true
        color: page.problem !== "" ? Theme.warning : Theme.muted
        text: page.reading ? qsTr("Reading the collections… The first time this takes a little while.")
            : page.problem !== "" ? page.problem
            : page.graphics === "" ? qsTr("The names, titles and layouts of the scenes, all in one style. Without graphics the scenes have only the pictures.")
            : page.chosen.scenes.length > 0 ? qsTr("The scenes get its names, its opening screen and a layout, where it has one that suits; all %1 graphics go to the Graphics dock.").arg(page.pieces.length)
            : qsTr("All %1 graphics go to the Graphics dock, to add to your scenes from there.").arg(page.pieces.length)
    }
    Row {
        id: strip
        visible: page.graphics !== ""
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: strip.visible ? page.shownPieces : []
            delegate: Column {
                id: piece
                required property var modelData
                width: (strip.width - 24) / 4
                spacing: 4
                Rectangle {
                    width: parent.width
                    height: Math.round(width * 9 / 16)
                    radius: Theme.r(4)
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#3a4150" }
                        GradientStop { position: 1; color: "#1c2028" }
                    }
                    Image {
                        anchors.fill: parent
                        source: piece.modelData.picture ? "file:///" + encodeURI(piece.modelData.picture.replace(/\\/g, "/")).replace(/#/g, "%23") : ""
                        sourceSize.width: 480
                        fillMode: Image.PreserveAspectFit
                        mipmap: true
                        asynchronous: true
                    }
                }
                FormHint { width: parent.width; text: piece.modelData.title; wrapMode: Text.NoWrap; elide: Text.ElideRight }
            }
        }
    }
    ColumnLayout {
        visible: page.chosen.scenes.length > 0
        Layout.fillWidth: true
        spacing: 8
        FormHint {
            Layout.fillWidth: true
            text: qsTr("Scenes: %1.").arg(page.chosen.scenes.map(s => s.name).concat(page.plan.opening ? [qsTr("Opening")] : []).join(", "))
        }
        FormLabel { visible: page.usesScreen; text: qsTr("Screen") }
        SettingChoice {
            visible: page.usesScreen
            Layout.fillWidth: true
            iconName: "source-display"
            options: page.screens
            value: page.screen
            onChosen: (id) => page.screen = id
        }
        FormLabel { visible: page.usesCamera; text: page.usesSecond ? qsTr("Camera 1") : qsTr("Camera") }
        SettingChoice {
            visible: page.usesCamera
            Layout.fillWidth: true
            iconName: "source-camera"
            options: [page.later].concat(page.cameras)
            value: page.camera
            onChosen: (id) => page.camera = id
        }
        FormLabel { visible: page.usesSecond; text: qsTr("Camera 2") }
        SettingChoice {
            visible: page.usesSecond
            Layout.fillWidth: true
            iconName: "source-camera"
            options: [page.later].concat(page.cameras)
            value: page.camera2
            onChosen: (id) => page.camera2 = id
        }
        FluxButton { text: qsTr("Look for devices again"); iconName: "refresh"; compact: true; onClicked: page.read() }
    }
    FluxSwitch {
        visible: !page.hasVertical
        text: qsTr("Also a vertical canvas (1080 × 1920)")
        hint: qsTr("The same scenes for TikTok, Shorts and Reels, with a layout of their own where you want one.")
        checked: page.vertical
        onToggled: (on) => page.vertical = on
    }
    Item { Layout.fillHeight: true }
}

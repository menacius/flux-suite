import QtQuick
import QtQuick.Window
import Flux.Broadcaster

/* The multiview: the preview, the program and the scenes at once. Each cell is
 * a projector of the engine; the names, the red and green frames and the
 * clicks are drawn over them. Laid out in a box of the canvas's shape, so that
 * every cell has that shape too. Settings → Projectors → Multiview. */
Item {
    id: view
    /* The engine projectors of the cells count from here. */
    required property int baseNumber
    property int canvas: 0
    property bool live: true
    /* Clicks change the preview and the program. */
    property bool interactive: true
    property bool labels: AppSettings.values.multiviewLabels !== false
    /* 0: the projectors' own rate; else the most the scenes are drawn at. */
    property int rate: 0

    signal otherDoubleClicked()
    /* A press where a click switches nothing: a borderless window moves. */
    signal otherPressed()

    readonly property var values: AppSettings.values
    readonly property string arrangement: values.multiviewLayout || "top8"
    readonly property bool studio: EngineController.studioMode
    readonly property var hiddenNames: {
        try { return JSON.parse(values.multiviewExcluded || "[]") } catch (e) { return [] }
    }
    readonly property var scenes: EngineController.scenes.filter(s => !s.hidden && hiddenNames.indexOf(s.name) < 0)
    readonly property int programScene: Number((EngineController.scenes[EngineController.programIndex] || {}).id || 0)
    readonly property int previewScene: studio
        ? Number((EngineController.scenes[EngineController.previewIndex] || {}).id || 0) : 0

    /* [{ kind, x, y, w, h, slot }] in fractions of the box; slot: the scene. */
    readonly property var cells: {
        const list = []
        const grid = arrangement === "grid4" ? 2 : arrangement === "grid9" ? 3 : arrangement === "grid16" ? 4 : 0
        if (grid > 0) {
            for (let i = 0; i < grid * grid; ++i)
                list.push({ kind: "scene", slot: i, x: (i % grid) / grid, y: Math.floor(i / grid) / grid,
                            w: 1 / grid, h: 1 / grid })
            return list
        }
        const bottom = arrangement === "bottom8"
        list.push({ kind: "preview", slot: -1, x: 0, y: bottom ? 0.5 : 0, w: 0.5, h: 0.5 })
        list.push({ kind: "program", slot: -1, x: 0.5, y: bottom ? 0.5 : 0, w: 0.5, h: 0.5 })
        for (let i = 0; i < 8; ++i)
            list.push({ kind: "scene", slot: i, x: (i % 4) / 4, y: (bottom ? 0 : 0.5) + Math.floor(i / 4) / 4,
                        w: 0.25, h: 0.25 })
        return list
    }

    function refresh() {
        for (let i = 0; i < repeater.count; ++i) {
            const cell = repeater.itemAt(i)
            if (cell) cell.refresh()
        }
    }

    Repeater {
        id: repeater
        model: view.cells.length
        delegate: Item {
            id: cell
            required property int index
            readonly property var place: view.cells[index]
            readonly property bool isScene: place.kind === "scene"
            readonly property var scene: isScene ? view.scenes[place.slot] || null : null
            readonly property int sceneId: scene ? Number(scene.id) : 0
            readonly property int number: view.baseNumber + index
            readonly property bool onProgram: place.kind === "program" || (sceneId !== 0 && sceneId === view.programScene)
            readonly property bool onPreview: place.kind === "preview" || (sceneId !== 0 && sceneId === view.previewScene)
            readonly property bool tally: view.values.multiviewTally !== false

            x: Math.round(place.x * view.width)
            y: Math.round(place.y * view.height)
            width: Math.round((place.x + place.w) * view.width) - x
            height: Math.round((place.y + place.h) * view.height) - y

            function refresh() { if (video.visible) video.update() }
            function push() {
                if (!view.live || (isScene && !scene) || width < 16 || height < 16) {
                    EngineController.removeProjector(number)
                    return
                }
                const limit = isScene ? Number(view.values.multiviewSceneFps || 0) : 0
                const fps = view.rate > 0 ? view.rate
                          : limit > 0 ? limit : Number(view.values.projectorFps || 0)
                EngineController.setProjector(number, place.kind, sceneId, view.canvas,
                                              Math.round(video.width * Screen.devicePixelRatio),
                                              Math.round(video.height * Screen.devicePixelRatio), fps)
            }
            /* Once after all that changed together. */
            function later() { Qt.callLater(cell.push) }
            onPlaceChanged: later()
            onSceneIdChanged: later()
            onWidthChanged: later()
            onHeightChanged: later()
            Component.onCompleted: later()
            Component.onDestruction: EngineController.removeProjector(number)
            Connections {
                target: view
                function onLiveChanged() { cell.later() }
                function onCanvasChanged() { cell.later() }
                function onValuesChanged() { cell.later() }
            }

            Rectangle { anchors.fill: parent; color: "black" }
            VideoMonitorItem {
                id: video
                anchors.fill: parent
                anchors.margins: 2
                projector: cell.number
                visible: view.live && (!cell.isScene || cell.scene !== null)
            }
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                readonly property bool lit: cell.tally && (cell.onProgram || cell.onPreview)
                border.width: lit ? Math.max(2, Math.round(view.height / 270)) : 1
                border.color: !lit ? "#404040" : cell.onProgram ? "#e5383b" : "#2fbf5b"
            }
            Rectangle {
                visible: view.labels && (!cell.isScene || cell.scene !== null)
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Math.round(cell.height * 0.04)
                width: Math.min(parent.width - 8, name.implicitWidth + name.font.pixelSize)
                height: name.implicitHeight + 4
                radius: 3
                color: "#b0000000"
                Text {
                    id: name
                    anchors.centerIn: parent
                    width: parent.width - 6
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: cell.isScene ? (cell.scene ? cell.scene.name : "")
                          : cell.place.kind === "preview" ? qsTr("Preview") : qsTr("Program")
                    color: "white"
                    font.family: Theme.fontFamily
                    font.pixelSize: Math.max(9, Math.round(view.height / (cell.isScene ? 44 : 34)))
                }
            }
            MouseArea {
                anchors.fill: parent
                enabled: view.interactive
                acceptedButtons: Qt.LeftButton
                readonly property bool switches: cell.sceneId !== 0 && view.values.multiviewClick !== false
                cursorShape: switches ? Qt.PointingHandCursor : Qt.ArrowCursor
                onPressed: if (!switches) view.otherPressed()
                onClicked: if (switches) EngineController.activateSceneById(cell.sceneId)
                onDoubleClicked: {
                    if (!switches)
                        view.otherDoubleClicked()
                    else if (view.studio)
                        EngineController.transition()
                }
            }
        }
    }
}

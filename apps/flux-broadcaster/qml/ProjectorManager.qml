import QtQuick
import QtQuick.Controls.Basic
import QtQml.Models
import Flux.Broadcaster

/* The open projectors, and the menu that opens one. */
Item {
    id: manager
    property int nextNumber: 1
    property bool quitting: false
    property bool restored: false

    ListModel { id: projectors }

    function open(kind, sceneId, canvas, screenIndex) {
        projectors.append({ number: nextNumber++, kind: kind, sceneId: sceneId, canvas: canvas,
                            screenIndex: screenIndex })
        store()
    }
    /* Where the projector of this kind (and scene) shall open. */
    function choose(kind, sceneId) {
        menu.kind = kind
        menu.sceneId = sceneId
        menu.popup()
    }
    function indexOf(number) {
        for (let i = 0; i < projectors.count; ++i)
            if (projectors.get(i).number === number) return i
        return -1
    }
    function close(number) {
        const i = indexOf(number)
        if (i >= 0) projectors.remove(i)
        store()
    }
    /* A window changes its kind of showing by being made again. */
    function move(number, screenIndex) {
        const i = indexOf(number)
        if (i < 0) return
        const p = projectors.get(i)
        const kind = p.kind, sceneId = p.sceneId, canvas = p.canvas
        projectors.remove(i)
        open(kind, sceneId, canvas, screenIndex)
    }
    function store() {
        if (quitting || !restored) return
        const list = []
        for (let i = 0; i < projectors.count; ++i) {
            const p = projectors.get(i)
            list.push({ kind: p.kind, sceneId: p.sceneId, canvas: p.canvas, screenIndex: p.screenIndex })
        }
        AppSettings.setValue("projectorsOpen", JSON.stringify(list))
    }
    /* The program closes: they go, and are remembered. */
    function shutdown() {
        store()
        quitting = true
        projectors.clear()
    }
    function restore() {
        restored = true
        if (AppSettings.values.projectorRestore !== true) return
        let list = []
        try { list = JSON.parse(AppSettings.values.projectorsOpen || "[]") } catch (e) {}
        for (const p of list)
            if (p.kind !== "scene" || EngineController.scenes.some(s => Number(s.id) === p.sceneId))
                projectors.append({ number: nextNumber++, kind: p.kind, sceneId: p.sceneId, canvas: p.canvas,
                                    screenIndex: p.screenIndex })
    }
    Component.onCompleted: Qt.callLater(restore)

    /* A removed scene takes its projectors. */
    Connections {
        target: EngineController
        function onScenesChanged() {
            for (let i = projectors.count - 1; i >= 0; --i) {
                const p = projectors.get(i)
                if (p.kind === "scene" && !EngineController.scenes.some(s => Number(s.id) === p.sceneId))
                    projectors.remove(i)
            }
        }
    }

    Instantiator {
        model: projectors
        delegate: ProjectorWindow {
            onCloseRequested: manager.close(number)
            onFullScreenRequested: (screenIndex) => manager.move(number, screenIndex)
        }
    }

    Menu {
        id: menu
        palette { window: Theme.raised; windowText: Theme.text; text: Theme.text; base: Theme.raised
                  light: Theme.hover; midlight: Theme.hover; dark: Theme.borderStrong; mid: Theme.borderStrong }
        property string kind: "program"
        property int sceneId: 0
        implicitWidth: 300
        MenuItem {
            text: qsTr("Projector in a window")
            onTriggered: manager.open(menu.kind, menu.sceneId, EngineController.viewCanvasId(), -1)
        }
        Instantiator {
            model: Qt.application.screens
            delegate: MenuItem {
                required property var modelData
                required property int index
                text: qsTr("Full screen on display %1 (%2 × %3)").arg(index + 1)
                          .arg(Math.round(modelData.width * modelData.devicePixelRatio))
                          .arg(Math.round(modelData.height * modelData.devicePixelRatio))
                onTriggered: manager.open(menu.kind, menu.sceneId, EngineController.viewCanvasId(), index)
            }
            onObjectAdded: (index, object) => menu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => menu.removeItem(object)
        }
    }
}

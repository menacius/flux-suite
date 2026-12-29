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
    /* The displays that show something by themselves (Screens.qml). */
    ListModel { id: assigned }
    /* The displays with the teleprompter. */
    ListModel { id: prompters }

    /* Brings them in line with the assignments, the displays and the scenes;
     * a window that stays as it is is left alone. */
    function sync() {
        if (quitting || !restored) return
        const wanted = []
        const reading = []
        const all = Qt.application.screens
        for (let i = 0; i < all.length; ++i) {
            const a = Screens.assignment(all[i])
            if (!a) continue
            if (a.kind === "teleprompter") {
                reading.push({ screenKey: Screens.key(all[i]), screenIndex: i })
                continue
            }
            let sceneId = 0
            if (a.kind === "scene") {
                const scene = EngineController.scenes.find(s => s.name === a.scene)
                if (!scene) continue
                sceneId = Number(scene.id)
            }
            wanted.push({ screenKey: Screens.key(all[i]), screenIndex: i, kind: a.kind, sceneId: sceneId,
                          canvas: a.canvas || 0 })
        }
        const same = (a, b) => a.screenKey === b.screenKey && a.screenIndex === b.screenIndex && a.kind === b.kind
                               && a.sceneId === b.sceneId && a.canvas === b.canvas
        for (let i = assigned.count - 1; i >= 0; --i)
            if (!wanted.some(w => same(w, assigned.get(i))))
                assigned.remove(i)
        for (const w of wanted) {
            let there = false
            for (let i = 0; i < assigned.count; ++i)
                there = there || same(w, assigned.get(i))
            if (!there)
                assigned.append(Object.assign({ number: nextNumber++ }, w))
        }
        /* The teleprompter's lines are laid out for its display's shape. */
        if (reading.length > 0) {
            const screen = all[reading[0].screenIndex]
            Teleprompter.aspect = screen.width / screen.height
        }
        const stays = (a, b) => a.screenKey === b.screenKey && a.screenIndex === b.screenIndex
        for (let i = prompters.count - 1; i >= 0; --i)
            if (!reading.some(w => stays(w, prompters.get(i))))
                prompters.remove(i)
        for (const w of reading) {
            let there = false
            for (let i = 0; i < prompters.count; ++i)
                there = there || stays(w, prompters.get(i))
            if (!there)
                prompters.append(w)
        }
    }
    /* Closed by hand, or turned into a window: the display is free again. */
    function unassign(screenIndex) {
        const screen = Qt.application.screens[screenIndex]
        if (screen) Screens.assign(screen, "", "", 0)
    }

    /* Full screen is what the display shows (Screens, and so Settings →
     * Projectors, which opens it); a window is kept here. */
    function open(kind, sceneId, canvas, screenIndex) {
        const screen = Qt.application.screens[screenIndex]
        if (screen) {
            const scene = EngineController.scenes.find(s => Number(s.id) === sceneId)
            Screens.assign(screen, kind, kind === "scene" && scene ? scene.name : "", canvas)
            return
        }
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
        assigned.clear()
        prompters.clear()
    }
    function restore() {
        restored = true
        sync()
        if (AppSettings.values.projectorRestore !== true) return
        let list = []
        try { list = JSON.parse(AppSettings.values.projectorsOpen || "[]") } catch (e) {}
        /* Windows only: full screen is each display's own setting (Screens). */
        for (const p of list)
            if (p.screenIndex >= 0) continue
            else if (p.kind !== "scene" || EngineController.scenes.some(s => Number(s.id) === p.sceneId))
                projectors.append({ number: nextNumber++, kind: p.kind, sceneId: p.sceneId, canvas: p.canvas,
                                    screenIndex: p.screenIndex })
    }
    /* No window before the app's own (Main.appReady). */
    property bool ready: false
    Component.onCompleted: Qt.callLater(restore)

    /* A removed scene takes its projectors. */
    Connections {
        target: EngineController
        /* A display keeps its scene by name. */
        function onSceneRenamed(from, to) { Screens.renameScene(from, to) }
        function onScenesChanged() {
            manager.sync()
            for (let i = projectors.count - 1; i >= 0; --i) {
                const p = projectors.get(i)
                if (p.kind === "scene" && !EngineController.scenes.some(s => Number(s.id) === p.sceneId))
                    projectors.remove(i)
            }
        }
    }

    Connections {
        target: Screens
        function onAssignmentsChanged() { Qt.callLater(manager.sync) }
    }
    Connections {
        target: Qt.application
        function onScreensChanged() { Qt.callLater(manager.sync) }
    }
    Instantiator {
        active: manager.ready
        model: assigned
        delegate: ProjectorWindow {
            onCloseRequested: manager.unassign(screenIndex)
            onFullScreenRequested: (to) => {
                const k = kind, s = sceneId, c = canvas, from = screenIndex
                Qt.callLater(() => { manager.unassign(from); manager.open(k, s, c, to) })
            }
        }
    }

    Instantiator {
        active: manager.ready
        model: prompters
        delegate: TeleprompterWindow {
            onCloseRequested: manager.unassign(screenIndex)
        }
    }

    Instantiator {
        active: manager.ready
        model: projectors
        delegate: ProjectorWindow {
            onCloseRequested: manager.close(number)
            onFullScreenRequested: (screenIndex) => manager.move(number, screenIndex)
        }
    }

    FluxMenu {
        id: menu
        property string kind: "program"
        property int sceneId: 0
        implicitWidth: 300
        FluxMenuItem {
            iconName: "app-window"; text: qsTr("Projector in a window")
            onTriggered: manager.open(menu.kind, menu.sceneId, EngineController.viewCanvasId(), -1)
        }
        Instantiator {
            model: Qt.application.screens
            delegate: FluxMenuItem {
                required property var modelData
                required property int index
                iconName: "source-display"; text: qsTr("Full screen on display %1 (%2 × %3)").arg(index + 1)
                          .arg(Math.round(modelData.width * modelData.devicePixelRatio))
                          .arg(Math.round(modelData.height * modelData.devicePixelRatio))
                onTriggered: manager.open(menu.kind, menu.sceneId, EngineController.viewCanvasId(), index)
            }
            onObjectAdded: (index, object) => menu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => menu.removeItem(object)
        }
        FluxMenuSeparator {}
        FluxMenuItem {
            iconName: "view-grid"; text: qsTr("Multiview in a window")
            onTriggered: manager.open("multiview", 0, EngineController.viewCanvasId(), -1)
        }
    }
}

pragma Singleton

import QtQuick
import Flux.Broadcaster

/* The displays, and what each shows by itself: AppSettings projectorScreens,
 * a JSON list of { key, name, kind: "program"|"preview"|"scene"|"teleprompter", scene (its
 * name, so it can be found in any collection), canvas }. */
QtObject {
    id: screens

    readonly property var assignments: {
        try { return JSON.parse(AppSettings.values.projectorScreens || "[]") } catch (e) { return [] }
    }
    readonly property var hiddenTimers: {
        try { return JSON.parse(AppSettings.values.timersHiddenTargets || "[]") } catch (e) { return [] }
    }

    /* A display by its name and place: two of a model share the name. */
    function key(screen) { return screen.name + "@" + screen.virtualX + "," + screen.virtualY }

    /* Its assignment; one kept for a display that has moved still counts,
     * when no other display has its name. */
    function assignment(screen) {
        const all = Qt.application.screens
        const own = assignments.find(a => a.key === key(screen))
        if (own) return own
        if (all.filter(s => s.name === screen.name).length !== 1) return null
        return assignments.find(a => a.name === screen.name && !all.some(s => key(s) === a.key)) || null
    }

    /* kind "": the display shows nothing of ours. */
    function assign(screen, kind, scene, canvas) {
        const old = assignment(screen)
        const next = assignments.filter(a => a !== old && a.key !== key(screen))
        if (kind !== "")
            next.push({ key: key(screen), name: screen.name, kind: kind, scene: scene || "", canvas: canvas || 0 })
        AppSettings.setValue("projectorScreens", JSON.stringify(next))
    }

    function renameScene(from, to) {
        /* The multiview's left out scenes are kept by name too. */
        let out = []
        try { out = JSON.parse(AppSettings.values.multiviewExcluded || "[]") } catch (e) {}
        if (out.indexOf(from) >= 0)
            AppSettings.setValue("multiviewExcluded", JSON.stringify(out.map(n => n === from ? to : n)))
        if (!assignments.some(a => a.kind === "scene" && a.scene === from)) return
        AppSettings.setValue("projectorScreens", JSON.stringify(assignments.map(
            a => a.kind === "scene" && a.scene === from ? Object.assign({}, a, { scene: to }) : a)))
    }

    /* Projector timers on a display (its key) or on projector windows
     * ("windows"). */
    function timersOn(target) { return hiddenTimers.indexOf(target) < 0 }
    function setTimersOn(target, on) {
        const next = hiddenTimers.filter(t => t !== target)
        if (!on) next.push(target)
        AppSettings.setValue("timersHiddenTargets", JSON.stringify(next))
    }
}

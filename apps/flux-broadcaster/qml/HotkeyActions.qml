import QtQuick
import Flux.Broadcaster

/* Every action a hotkey can be set for, as OBS lists them: the broadcast,
 * the outputs, each scene and its sources, sound, media, the downstream
 * keyer and the graphics. It gives Hotkeys the table of combinations and
 * runs what it reports.
 *
 * Where the combinations are kept: the app's (layouts.json, by DockManager),
 * an output's with the output (profile), and those of scenes, sources, keys
 * and graphics with the scene collection.
 *
 * A standard combination works as a window shortcut did: only while the main
 * window is active, unless the user makes the standard ones global too
 * (hotkeyStandardGlobal). One the user sets always works from other
 * programs. */
Item {
    id: root
    property DockManager manager
    property Window window
    /* The interface's own commands (command palette, settings...): window
     * shortcuts, listed with the rest. */
    property var interfaceCommands: []
    signal saveReplaysRequested()

    property var actions: []        // [{ id, group, label, keys, stored, ... }]
    property var byId: ({})
    property var held: ({})         // id -> release()
    readonly property bool standardGlobal: AppSettings.values.hotkeyStandardGlobal === true
    onStandardGlobalChanged: later()

    /* The combinations of an action of the interface or the broadcast. */
    function appKeys(id) {
        const set = manager.hotkeyOverrides[id]
        if (set !== undefined)
            return typeof set === "string" ? (set ? [set] : []) : set
        const standard = manager.defaultHotkeys[id]
        return standard ? [standard] : []
    }
    /* The first one, for tooltips and the palette. */
    function shown(id) {
        const action = byId[id]
        return action && action.keys.length ? action.keys[0] : ""
    }

    function setKeys(action, keys) {
        if (action.store === "app")
            manager.setHotkey(action.id, keys)
        else if (action.store === "output")
            OutputController.setOutputHotkeys(action.output, action.command, keys)
        else
            EngineController.setCollectionHotkey(action.id, keys)
    }
    function reset(action) {
        if (action.store === "app")
            manager.setHotkey(action.id, undefined)
        else if (action.store === "output")
            OutputController.setOutputHotkeys(action.output, action.command, [])
        else
            EngineController.resetCollectionHotkey(action.id)
    }

    /* Actions that share a combination. */
    function conflicts() {
        const seen = {}, clash = {}
        for (const action of actions)
            for (const key of action.keys) {
                if (seen[key] && seen[key] !== action.id) { clash[action.id] = true; clash[seen[key]] = true }
                else seen[key] = action.id
            }
        return clash
    }

    /* The current state of a graphic of the collection's store. */
    function graphic(id) { return EngineController.graphics.find(g => g.id === id) }
    function graphicRow(id, delta) {
        const g = graphic(id)
        if (!g || !g.rows.length)
            return
        const count = g.rows.length
        const onAir = (g.active || g.pending) && g.row >= 0 && g.row < count
        const row = onAir ? (g.row + delta + count) % count : delta < 0 ? count - 1 : 0
        EngineController.cueGraphic(id, row)
    }
    function graphicCamera(id, camera) {
        for (const setup of EngineController.titleSetups)
            if (setup.title === id)
                EngineController.setTitleOption(setup.source, "camera", camera)
    }

    function build() {
        const list = []
        const collection = EngineController.collectionHotkeys
        /* press, and release for the held ones; enabled false: it is listed
         * but does not fire (and leaves the key to the interface). */
        const app = (id, group, label, press, enabled) => {
            list.push({ id: id, group: group, label: label, press: press, store: "app",
                        keys: appKeys(id), stored: manager.hotkeyOverrides[id] !== undefined,
                        anywhere: standardGlobal || manager.hotkeyOverrides[id] !== undefined, enabled: enabled !== false })
        }
        const scoped = (id, group, label, press, release, standard) => {
            const set = collection[id]
            list.push({ id: id, group: group, label: label, press: press, release: release, store: "collection",
                        keys: set !== undefined ? set : standard ? [standard] : [], stored: set !== undefined,
                        anywhere: standardGlobal || set !== undefined, enabled: true })
        }

        const interfaceGroup = qsTr("Interface (this window)")
        for (const c of interfaceCommands) {
            app(c.id, interfaceGroup, c.label, null, false)
            list[list.length - 1].shortcut = true
        }

        const studio = EngineController.studioMode
        const general = qsTr("Broadcast")
        app("live", general, qsTr("Go live / end"), () => OutputController.toggleLive())
        app("liveStart", general, qsTr("Start streaming (Go Live)"), () => { if (!OutputController.live) OutputController.toggleLive() })
        app("liveStop", general, qsTr("Stop streaming (end Go Live)"), () => { if (OutputController.live) OutputController.toggleLive() })
        app("record", general, qsTr("Start / stop recording"), () => OutputController.toggleKind("record"))
        app("recordStart", general, qsTr("Start recording"), () => { if (!OutputController.recording) OutputController.toggleKind("record") })
        app("recordStop", general, qsTr("Stop recording"), () => { if (OutputController.recording) OutputController.toggleKind("record") })
        app("replayToggle", general, qsTr("Start / stop replay buffers"), () => OutputController.toggleKind("replay"))
        app("replay", general, qsTr("Save replay buffers"), () => root.saveReplaysRequested())
        app("stopAll", general, qsTr("Stop every output"), () => OutputController.stopAll())
        app("studio", general, qsTr("Studio mode"), () => EngineController.studioMode = !EngineController.studioMode)
        app("studioOn", general, qsTr("Enter studio mode"), () => EngineController.studioMode = true)
        app("studioOff", general, qsTr("Leave studio mode"), () => EngineController.studioMode = false)
        app("fade", general, qsTr("Transition to program (studio mode)"), () => EngineController.transition(), studio)
        app("cut", general, qsTr("Cut to program (studio mode)"), () => EngineController.cut(), studio)
        app("fadeToBlack", general, qsTr("Fade to black / back"), () => EngineController.fadeToBlack())
        for (const transition of EngineController.transitions) {
            const id = transition.id
            app("transition." + id, general, qsTr("Transition with %1").arg(transition.name), () => {
                EngineController.currentTransition = id
                EngineController.transition()
            }, studio)
        }
        for (const quick of EngineController.quickTransitions) {
            const id = quick.id
            app("quick." + id, general, qsTr("Quick transition: %1").arg(quick.label),
                () => EngineController.quickTransition(id), studio || quick.black)
        }

        for (const output of OutputController.outputs) {
            const group = qsTr("Output: %1").arg(output.name)
            const add = (command, label, press) => {
                const keys = (output.hotkeys || {})[command] || []
                list.push({ id: "output." + output.id + "." + command, group: group, label: label, press: press,
                            store: "output", output: output.id, command: command, keys: keys,
                            stored: keys.length > 0, anywhere: true, enabled: output.enabled })
            }
            const running = () => ((OutputController.status[output.id] || {}).state || "off") !== "off"
            add("toggle", qsTr("Start / stop"), () => OutputController.toggleOutput(output.id))
            add("start", qsTr("Start"), () => { if (!running()) OutputController.toggleOutput(output.id) })
            add("stop", qsTr("Stop"), () => { if (running()) OutputController.toggleOutput(output.id) })
            if (output.kind === "replay")
                add("save", qsTr("Save replay"), () => OutputController.saveReplay(output.id))
        }

        const targets = EngineController.hotkeyTargets()
        for (let i = 0; i < targets.scenes.length; ++i) {
            const scene = targets.scenes[i]
            const group = qsTr("Scene: %1").arg(scene.name)
            /* The first nine: Ctrl+1 to Ctrl+9 (or what was set for them
             * before hotkeys belonged to the scene itself). */
            const legacy = manager.hotkeyOverrides["scene" + (i + 1)]
            const standard = i >= 9 || AppSettings.values.standardHotkeys === false ? ""
                           : legacy !== undefined ? legacy : "Ctrl+" + (i + 1)
            scoped("scene." + scene.id + ".switch", group, qsTr("Switch to scene"),
                   () => EngineController.activateSceneById(scene.id), undefined, standard)
            for (const item of scene.items) {
                scoped("item." + scene.id + "." + item.source + ".show", group, qsTr("Show “%1”").arg(item.name),
                       () => EngineController.setSceneItemVisible(scene.id, item.source, true))
                scoped("item." + scene.id + "." + item.source + ".hide", group, qsTr("Hide “%1”").arg(item.name),
                       () => EngineController.setSceneItemVisible(scene.id, item.source, false))
            }
        }

        const audio = qsTr("Audio")
        for (const channel of OutputController.allChannels()) {
            const id = "audio." + channel.source + "."
            const mute = (on) => OutputController.setChannelMuted(channel.id, on)
            const muted = () => (OutputController.allChannels().find(c => c.id === channel.id) || {}).muted
            scoped(id + "mute", audio, qsTr("%1: mute").arg(channel.name), () => mute(true))
            scoped(id + "unmute", audio, qsTr("%1: unmute").arg(channel.name), () => mute(false))
            scoped(id + "toggle", audio, qsTr("%1: mute / unmute").arg(channel.name), () => mute(!muted()))
            scoped(id + "talk", audio, qsTr("%1: push-to-talk").arg(channel.name), () => mute(false), () => mute(true))
            scoped(id + "cough", audio, qsTr("%1: push-to-mute").arg(channel.name), () => mute(true), () => mute(false))
        }

        const media = qsTr("Media")
        for (const source of targets.media) {
            const id = "media." + source.source + "."
            const control = (action, value) => EngineController.mediaControl(source.source, action, value || 0)
            scoped(id + "play", media, qsTr("%1: play").arg(source.name), () => control("play"))
            scoped(id + "pause", media, qsTr("%1: pause").arg(source.name), () => control("pause"))
            scoped(id + "toggle", media, qsTr("%1: play / pause").arg(source.name),
                   () => control(EngineController.mediaState(source.source).paused ? "play" : "pause"))
            scoped(id + "restart", media, qsTr("%1: restart").arg(source.name), () => control("restart"))
            scoped(id + "stop", media, qsTr("%1: stop").arg(source.name), () => { control("pause"); control("seek", 0) })
        }

        const keyer = qsTr("Downstream Keyer")
        const groups = EngineController.keyGroups
        for (const g of groups) {
            const id = "keygroup." + g.group + "."
            const state = () => (EngineController.keyGroups.find(k => k.group === g.group) || {}).on
            scoped(id + "toggle", keyer, qsTr("%1: on / off").arg(g.name), () => EngineController.setKeyGroupOn(g.group, !state()))
            scoped(id + "on", keyer, qsTr("%1: on").arg(g.name), () => EngineController.setKeyGroupOn(g.group, true))
            scoped(id + "off", keyer, qsTr("%1: off").arg(g.name), () => EngineController.setKeyGroupOn(g.group, false))
        }
        for (const k of EngineController.keys) {
            if (k.group)
                continue
            /* By what it shows: key numbers are not kept. */
            const id = k.kind === "scene" ? "key.scene." + k.scene + "." : "key.source." + k.source + "."
            const state = () => (EngineController.keys.find(x => x.key === k.key) || {}).enabled
            scoped(id + "toggle", keyer, qsTr("%1: on / off").arg(k.name), () => EngineController.setKeyOn(k.key, !state()))
            scoped(id + "on", keyer, qsTr("%1: on").arg(k.name), () => EngineController.setKeyOn(k.key, true))
            scoped(id + "off", keyer, qsTr("%1: off").arg(k.name), () => EngineController.setKeyOn(k.key, false))
        }

        /* Graphics: what the OBS title plugin registers for each one. */
        for (const g of EngineController.graphics) {
            const group = qsTr("Graphics: %1").arg(g.name)
            const id = "title." + g.id + "."
            const last = () => {
                const now = root.graphic(g.id)
                EngineController.cueGraphic(g.id, now && now.rows.length ? Math.max(0, now.row) : -1)
            }
            scoped(id + "cue", group, qsTr("Cue to program"), last)
            scoped(id + "uncue", group, qsTr("Uncue"), () => EngineController.uncueGraphic(g.id))
            if (g.rows.length) {
                scoped(id + "next", group, qsTr("Next cue"), () => root.graphicRow(g.id, 1))
                scoped(id + "previous", group, qsTr("Previous cue"), () => root.graphicRow(g.id, -1))
                for (let row = 0; row < g.rows.length; ++row)
                    scoped(id + "row." + (row + 1), group, qsTr("Cue %1").arg(row + 1),
                           () => EngineController.cueGraphic(g.id, row))
            }
            const setup = EngineController.titleSetups.find(s => s.title === g.id && (s.cameras || []).length >= 2)
            if (setup) {
                scoped(id + "camera.timeline", group, qsTr("Camera: follow the timeline"), () => root.graphicCamera(g.id, ""))
                for (const camera of setup.cameras)
                    scoped(id + "camera." + camera.id, group, qsTr("Camera: %1").arg(camera.name),
                           () => root.graphicCamera(g.id, camera.id))
            }
        }

        const prompter = qsTr("Teleprompter")
        app("prompterPlay", prompter, qsTr("Play / pause"), () => Teleprompter.playPause())
        app("prompterStop", prompter, qsTr("Stop"), () => Teleprompter.stop())
        app("prompterRestart", prompter, qsTr("Start again"), () => Teleprompter.restart())
        app("prompterTop", prompter, qsTr("To the top"), () => Teleprompter.top())
        app("prompterFaster", prompter, qsTr("Faster"), () => Teleprompter.changeSpeed(5))
        app("prompterSlower", prompter, qsTr("Slower"), () => Teleprompter.changeSpeed(-5))
        app("prompterNext", prompter, qsTr("Next marker"), () => Teleprompter.nextMarker())
        app("prompterPrevious", prompter, qsTr("Previous marker"), () => Teleprompter.previousMarker())
        return list
    }

    function rebuild() {
        const list = build()
        const ids = {}
        for (const action of list)
            ids[action.id] = action
        byId = ids
        actions = list
        Hotkeys.setTable(list.filter(a => a.enabled && !a.shortcut && a.keys.length)
                             .map(a => ({ id: a.id, keys: a.keys, anywhere: a.anywhere })))
    }
    function later() { Qt.callLater(rebuild) }

    /* The graphics' cue state changes all the time; the list only with this. */
    readonly property string graphicsShape:
        JSON.stringify(EngineController.graphics.map(g => [g.id, g.name, g.rows.length]))
        + JSON.stringify(EngineController.titleSetups.map(s => [s.title, s.cameras]))
    /* The mixer signals every fader move. */
    property string audioShape
    onGraphicsShapeChanged: later()
    onAudioShapeChanged: later()
    onInterfaceCommandsChanged: later()

    Component.onCompleted: {
        Hotkeys.mainWindow = window
        rebuild()
    }
    Connections {
        target: EngineController
        function onScenesChanged() { root.later() }
        function onStudioModeChanged() { root.later() }
        function onTransitionsChanged() { root.later() }
        function onKeysChanged() { root.later() }
        function onCollectionHotkeysChanged() { root.later() }
    }
    Connections {
        target: OutputController
        function onOutputsChanged() { root.later() }
        function onChannelsChanged() {
            root.audioShape = JSON.stringify(OutputController.allChannels().map(c => [c.id, c.name]))
        }
    }
    Connections {
        target: root.manager
        function onHotkeyOverridesChanged() { root.later() }
    }
    Connections {
        target: Hotkeys
        function onPressed(id) {
            const action = root.byId[id]
            if (!action)
                return
            if (action.release)
                root.held[id] = action.release
            action.press()
        }
        function onReleased(id) {
            /* The one kept at the press: the action may be gone by now. */
            const release = root.held[id]
            if (release) {
                delete root.held[id]
                release()
            }
        }
    }
}

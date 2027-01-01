pragma Singleton
import QtQuick

/* Everything the program does by name: the menus, the keys and their page in
 * the settings read it from here. The keys the user chose are kept with the
 * docks' layout (DockManager). `app` is Main. */
QtObject {
    id: commands
    property var app: null
    /* command -> [combination], of those that are not as they came. */
    property var chosen: ({})
    /* The settings wait for a combination: nothing else takes it. */
    property bool capturing: false
    signal keysChosen(string id, var keys)

    readonly property bool onSource: app !== null && app.onSource
    readonly property var groups: [
        { id: "file", name: qsTr("File") }, { id: "edit", name: qsTr("Edit") }, { id: "clip", name: qsTr("Clip") },
        { id: "sequence", name: qsTr("Sequence") }, { id: "marker", name: qsTr("Markers") }, { id: "play", name: qsTr("Playing") },
        { id: "view", name: qsTr("View") }, { id: "tool", name: qsTr("Tools") }, { id: "camera", name: qsTr("Cameras") }
    ]
    /* stays: a window of docks keeps the focus; repeats: while the key is held. */
    function make(group, id, text, icon, keys, run, more) {
        return Object.assign({ group: group, id: id, text: text, icon: icon, keys: keys, run: run, stays: true, repeats: false }, more || {})
    }
    readonly property var asks: ({ stays: false })
    readonly property var held: ({ repeats: true })
    readonly property var list: [
        make("file", "newProject", qsTr("New project"), "add", ["Ctrl+Alt+N"], () => app.leave(() => Editor.newProject()), asks),
        make("file", "newGraphic", qsTr("New graphic in Flux Motion…"), "source-title", [], () => app.newGraphic(), asks),
        make("file", "newSequence", qsTr("New sequence…"), "playlist", ["Ctrl+N"], () => app.newSequence(), asks),
        make("file", "openProject", qsTr("Open project…"), "folder", ["Ctrl+O"], () => app.openProject(), asks),
        make("file", "startScreen", qsTr("Start screen"), "view-grid", [], () => app.showStart(), asks),
        make("file", "save", qsTr("Save"), "database", ["Ctrl+S"], () => Editor.save()),
        make("file", "saveAs", qsTr("Save as…"), "", ["Ctrl+Shift+S"], () => app.saveAs(), asks),
        make("file", "import", qsTr("Import…"), "file-import", ["Ctrl+I"], () => app.importFiles(), asks),
        make("file", "saveFrame", qsTr("Save this picture…"), "photo", ["Ctrl+Shift+E"], () => app.saveFrame(), asks),
        make("file", "exportXml", qsTr("Export for Premiere or Resolve (XML, EDL)…"), "file-export", [], () => app.exportExchange(), asks),
        make("file", "collect", qsTr("Collect the project's files…"), "folders", [], () => app.collect(), asks),
        make("file", "export", qsTr("Export with Flux Encoder…"), "encode", ["Ctrl+M"], () => Editor.exportSequence()),
        make("file", "settings", qsTr("Settings…"), "settings", ["Ctrl+Alt+K"], () => app.openSettings("general"), asks),
        make("file", "help", qsTr("Keys…"), "keyboard", ["F1"], () => app.openSettings("keys"), asks),

        make("edit", "undo", qsTr("Undo"), "undo", ["Ctrl+Z"], () => Editor.undo(), held),
        make("edit", "redo", qsTr("Redo"), "redo", ["Ctrl+Shift+Z", "Ctrl+Y"], () => Editor.redo(), held),
        make("edit", "cut", qsTr("Cut"), "scissors", ["Ctrl+X"], () => Editor.copy(true)),
        make("edit", "copy", qsTr("Copy"), "copy", ["Ctrl+C"], () => Editor.copy(false)),
        make("edit", "paste", qsTr("Paste"), "clipboard", ["Ctrl+V"], () => Editor.paste(false)),
        make("edit", "pasteInsert", qsTr("Paste and move the rest"), "", ["Ctrl+Shift+V"], () => Editor.paste(true)),
        make("edit", "copyAttributes", qsTr("Copy the clip's properties"), "", ["Ctrl+Alt+Shift+C"], () => Editor.copyAttributes()),
        make("edit", "pasteAttributes", qsTr("Paste properties…"), "clipboard", ["Ctrl+Alt+V"], () => app.pasteAttributes(), asks),
        make("edit", "remove", qsTr("Remove"), "remove", ["Del", "Backspace"], () => app.removeChosen()),
        make("edit", "rippleRemove", qsTr("Remove and close the gap"), "", ["Shift+Del", "Shift+Backspace"], () => Editor.removeSelected(true)),
        make("edit", "selectAll", qsTr("Select all"), "select-all", ["Ctrl+A"], () => app.selectAll()),
        make("edit", "selectNone", qsTr("Select nothing"), "", ["Ctrl+Shift+A"], () => Editor.selectAll("none")),
        make("edit", "selectForward", qsTr("Select from the playhead on"), "", [], () => Editor.selectAll("forward")),
        make("edit", "selectBack", qsTr("Select up to the playhead"), "", [], () => Editor.selectAll("back")),
        make("edit", "selectHere", qsTr("Select the clip at the playhead"), "", ["D"], () => Editor.selectHere()),
        make("edit", "selectNext", qsTr("Select the next clip"), "", ["Ctrl+Down"], () => Editor.selectStep(1), held),
        make("edit", "selectPrevious", qsTr("Select the previous clip"), "", ["Ctrl+Up"], () => Editor.selectStep(-1), held),
        make("edit", "selectLabel", qsTr("Select those with the same label"), "palette", [], () => Editor.selectLabel()),
        make("edit", "find", qsTr("Find in the timeline…"), "search", ["Ctrl+F"], () => app.ask(qsTr("Find in the timeline"), "", text => Editor.findClips(text)), asks),

        make("clip", "speed", qsTr("Speed and duration…"), "clock", ["Ctrl+R"], () => app.speed(), asks),
        make("clip", "freeze", qsTr("Freeze the picture here"), "pause", [], () => Editor.freezeHere()),
        make("clip", "link", qsTr("Link or unlink picture and sound"), "link", ["Ctrl+L"], () => Editor.link(!Editor.clip.linked)),
        make("clip", "enable", qsTr("Enable or disable"), "visible", ["Shift+E"], () => Editor.toggleEnabled()),
        make("clip", "nest", qsTr("Nest…"), "playlist", [], () => app.ask(qsTr("Nest"), qsTr("Nested sequence"), name => Editor.nest(name)), asks),
        make("clip", "fit", qsTr("Fit in the frame"), "fit", [], () => Editor.fitToFrame(false)),
        make("clip", "fill", qsTr("Fill the frame"), "stretch", [], () => Editor.fitToFrame(true)),
        make("clip", "replace", qsTr("Replace with the source monitor's clip"), "refresh", [], () => Editor.replaceWithSource()),
        make("clip", "sync", qsTr("Synchronise by sound"), "audio-tone", [], () => Editor.syncSelected()),
        make("clip", "flatten", qsTr("Multicam to plain clips"), "multiview", [], () => Editor.flatten()),
        make("clip", "gain", qsTr("Gain…"), "volume", ["G"], () => app.gain(), asks),
        make("clip", "channels", qsTr("Audio channels…"), "volume", ["Shift+G"], () => app.channels(onSource && Editor.source.audio ? [Editor.source.id] : []), asks),
        make("clip", "splitChannels", qsTr("A clip for each channel"), "", [], () => Editor.splitChannels()),
        make("clip", "duck", qsTr("Lower the music under speech…"), "audio-tone", [], () => app.duck(), asks),
        make("clip", "shots", qsTr("Find the cuts in the clip…"), "scissors", [], () => app.shots(), asks),
        make("clip", "removeEffects", qsTr("Remove the effects"), "", [], () => Editor.removeAttributes("effects")),
        make("clip", "removeMotion", qsTr("Position and size as they came"), "", [], () => Editor.removeAttributes("motion")),
        make("clip", "removeOpacity", qsTr("Opacity as it came"), "", [], () => Editor.removeAttributes("opacity")),
        make("clip", "removeSound", qsTr("Volume and balance as they came"), "", [], () => Editor.removeAttributes("sound")),
        make("clip", "removeAll", qsTr("All of them"), "", [], () => Editor.removeAttributes("all")),
        make("clip", "trackUp", qsTr("Move the clip a track up"), "", ["Alt+Up"], () => Editor.moveRows(1)),
        make("clip", "trackDown", qsTr("Move the clip a track down"), "", ["Alt+Down"], () => Editor.moveRows(-1)),
        make("clip", "matchFrame", qsTr("The same picture in the source"), "", ["F"], () => Editor.matchFrame()),
        make("clip", "reverseMatch", qsTr("The source's picture in the sequence"), "", ["Shift+R"], () => Editor.reverseMatch()),
        make("clip", "subclip", qsTr("Subclip from the source's in and out…"), "fxm-duplicate", ["Ctrl+U"], () => app.ask(qsTr("Subclip"), Editor.source.name || "", name => Editor.makeSubclip(name)), asks),
        make("clip", "addText", qsTr("Add text"), "source-title", ["Ctrl+T"], () => Editor.addText()),
        make("clip", "textToMotion", qsTr("Text to Flux Motion"), "fxm-export", [], () => Editor.textToMotion()),
        make("clip", "reveal", qsTr("Show in the project"), "search", ["Shift+F"], () => Editor.showInProject()),
        make("clip", "nudgeBack", qsTr("Move the clip a frame back"), "", ["Alt+Left"], () => Editor.nudge(-1), held),
        make("clip", "nudgeOn", qsTr("Move the clip a frame on"), "", ["Alt+Right"], () => Editor.nudge(1), held),
        make("clip", "nudgeBack5", qsTr("Move the clip five frames back"), "", ["Alt+Shift+Left"], () => Editor.nudge(-5), held),
        make("clip", "nudgeOn5", qsTr("Move the clip five frames on"), "", ["Alt+Shift+Right"], () => Editor.nudge(5), held),

        make("sequence", "sequenceSettings", qsTr("Sequence settings…"), "settings", [], () => app.sequenceSettings(), asks),
        make("sequence", "duplicateSequence", qsTr("Duplicate the sequence"), "fxm-duplicate", [], () => Editor.duplicateSequence()),
        make("sequence", "reframe", qsTr("Another shape of the sequence…"), "canvas-vertical", [], () => app.reframe(), asks),
        make("sequence", "insert", qsTr("Insert the source"), "insert", [","], () => Editor.putSource(true)),
        make("sequence", "overwrite", qsTr("Overwrite with the source"), "overwrite", ["."], () => Editor.putSource(false)),
        make("sequence", "razor", qsTr("Cut at the playhead"), "scissors", ["Ctrl+K"], () => Editor.razorHere(false)),
        make("sequence", "razorAll", qsTr("Cut all tracks at the playhead"), "", ["Ctrl+Shift+K"], () => Editor.razorHere(true)),
        make("sequence", "trimStart", qsTr("Trim the start to the playhead"), "", ["Q"], () => Editor.trimHere(true, true)),
        make("sequence", "trimEnd", qsTr("Trim the end to the playhead"), "", ["W"], () => Editor.trimHere(false, true)),
        make("sequence", "extendEdit", qsTr("Extend the edit to the playhead"), "", ["E"], () => Editor.extendEdit()),
        make("sequence", "joinThrough", qsTr("Join cuts that change nothing"), "link", [], () => Editor.joinThrough()),
        make("sequence", "closeGap", qsTr("Close the gap at the playhead"), "", ["Alt+Backspace"], () => Editor.closeGap(0, -1)),
        make("sequence", "closeGaps", qsTr("Close all gaps"), "", [], () => Editor.closeGaps()),
        make("sequence", "nextGap", qsTr("Next gap"), "", ["Shift+;"], () => Editor.goGap(1)),
        make("sequence", "previousGap", qsTr("Previous gap"), "", ["Ctrl+Shift+;"], () => Editor.goGap(-1)),
        make("sequence", "lift", qsTr("Lift from in to out"), "", [";"], () => Editor.lift(false)),
        make("sequence", "extract", qsTr("Extract from in to out"), "", ["'"], () => Editor.lift(true)),
        make("sequence", "videoTransition", qsTr("Default video transition"), "transition", ["Ctrl+D"], () => Editor.addTransition("", false)),
        make("sequence", "audioTransition", qsTr("Default audio transition"), "", ["Ctrl+Shift+D"], () => Editor.addTransition("", true)),
        make("sequence", "transitionsBetween", qsTr("Transitions between the chosen clips"), "", ["Shift+D"], () => Editor.addTransitions()),
        make("sequence", "addCaption", qsTr("Add a caption"), "teleprompter", ["Ctrl+Alt+C"], () => app.addCaption()),
        make("sequence", "splitCaption", qsTr("Split the caption at the playhead"), "scissors", [], () => Editor.splitCaption()),
        make("sequence", "showCaptions", qsTr("Show the captions"), "visible", [], () => Editor.captionsShown = !Editor.captionsShown),
        make("sequence", "importCaptions", qsTr("Import subtitles…"), "file-import", [], () => app.importCaptions(), asks),
        make("sequence", "exportCaptions", qsTr("Export subtitles…"), "file-export", [], () => app.exportCaptions(), asks),
        make("sequence", "record", qsTr("Record a voice over"), "record", ["Shift+Alt+R"], () => Editor.record()),
        make("sequence", "autoCameras", qsTr("Automatic cameras…"), "arrows-shuffle", [], () => app.autoCameras(), asks),
        make("sequence", "montage", qsTr("Automatic montage…"), "scissors", [], () => app.montage([]), asks),
        make("sequence", "silence", qsTr("Remove silence…"), "volume-muted", [], () => app.silence(), asks),
        make("sequence", "beats", qsTr("Markers on the beat"), "star", [], () => Editor.markBeats()),
        make("sequence", "addVideoTrack", qsTr("Add a video track"), "add", [], () => Editor.addTrack(true)),
        make("sequence", "addAudioTrack", qsTr("Add an audio track"), "add", [], () => Editor.addTrack(false)),

        make("marker", "markIn", qsTr("Mark in"), "mark-in", ["I"], () => app.mark("in")),
        make("marker", "markOut", qsTr("Mark out"), "mark-out", ["O"], () => app.mark("out")),
        make("marker", "markClip", qsTr("Mark the clip"), "", ["X"], () => Editor.mark("clip")),
        make("marker", "clearMarks", qsTr("Clear in and out"), "", ["Ctrl+Shift+X"], () => app.mark("clear")),
        make("marker", "clearIn", qsTr("Clear the in"), "", ["Ctrl+Shift+I"], () => app.mark("clearIn")),
        make("marker", "clearOut", qsTr("Clear the out"), "", ["Ctrl+Shift+O"], () => app.mark("clearOut")),
        make("marker", "goIn", qsTr("Go to the in"), "", ["Shift+I"], () => app.goMark(false)),
        make("marker", "goOut", qsTr("Go to the out"), "", ["Shift+O"], () => app.goMark(true)),
        make("marker", "addMarker", qsTr("Add a marker"), "star", ["M"], () => Editor.addMarker()),
        make("marker", "nextMarker", qsTr("Next marker"), "next", ["Shift+M"], () => Editor.goMarker(1)),
        make("marker", "previousMarker", qsTr("Previous marker"), "previous", ["Ctrl+Shift+M"], () => Editor.goMarker(-1)),
        make("marker", "chapters", qsTr("Copy as YouTube chapters"), "copy", [], () => Editor.copyChapters()),
        make("marker", "exportMarkers", qsTr("Export the markers…"), "file-export", [], () => app.exportMarkers(), asks),
        make("marker", "clearMarkers", qsTr("Remove all markers"), "remove", [], () => Editor.removeMarker(0)),

        make("play", "play", qsTr("Play and pause"), "play", ["Space"], () => onSource ? Editor.toggleSource() : Editor.togglePlay()),
        make("play", "backwards", qsTr("Play backwards; again: faster"), "", ["J"], () => Editor.shuttle(-1)),
        make("play", "stop", qsTr("Stop"), "", ["K"], () => Editor.shuttle(0)),
        make("play", "forwards", qsTr("Play forwards; again: faster"), "", ["L"], () => Editor.shuttle(1)),
        make("play", "playAround", qsTr("Play around the playhead"), "", ["Shift+K"], () => Editor.playAround()),
        make("play", "playInOut", qsTr("Play from in to out"), "", ["Ctrl+Shift+Space"], () => Editor.playInOut()),
        make("play", "loop", qsTr("Play again and again"), "repeat", ["Ctrl+Alt+L"], () => Editor.loop = !Editor.loop),
        make("play", "back", qsTr("A frame back"), "previous", ["Left"], () => onSource ? Editor.stepSource(-1) : Editor.step(-1), held),
        make("play", "on", qsTr("A frame on"), "next", ["Right"], () => onSource ? Editor.stepSource(1) : Editor.step(1), held),
        make("play", "back5", qsTr("Five frames back"), "", ["Shift+Left"], () => onSource ? Editor.stepSource(-5) : Editor.step(-5), held),
        make("play", "on5", qsTr("Five frames on"), "", ["Shift+Right"], () => onSource ? Editor.stepSource(5) : Editor.step(5), held),
        make("play", "previousCut", qsTr("Previous cut"), "to-start", ["Up"], () => Editor.goEdit(-1), held),
        make("play", "nextCut", qsTr("Next cut"), "to-end", ["Down"], () => Editor.goEdit(1), held),
        make("play", "start", qsTr("Go to the start"), "", ["Home"], () => Editor.goStart()),
        make("play", "end", qsTr("Go to the end"), "", ["End"], () => Editor.goEnd()),

        make("view", "zoomIn", qsTr("Timeline closer"), "", ["=", "+"], () => app.timeline.zoomBy(1.4), held),
        make("view", "zoomOut", qsTr("Timeline further"), "", ["-"], () => app.timeline.zoomBy(1 / 1.4), held),
        make("view", "zoomFit", qsTr("See all of the timeline"), "", ["\\"], () => app.timeline.fit()),
        make("view", "snap", qsTr("Snap"), "magnet", ["S"], () => Editor.snapping = !Editor.snapping),
        make("view", "linking", qsTr("Choose linked picture and sound together"), "link", ["Shift+L"], () => Editor.linking = !Editor.linking),
        make("view", "proxies", qsTr("Show proxies in place of heavy files"), "database", [], () => Editor.proxies = !Editor.proxies),
        make("view", "keepReference", qsTr("Keep this picture to compare"), "photo", [], () => app.keepReference()),
        make("view", "compare", qsTr("Compare with the kept picture"), "center-h", [], () => app.compare()),
        make("view", "multicamView", qsTr("Cameras of the multicam clip"), "multiview", ["Shift+0"], () => Editor.multicamView = !Editor.multicamView),

        make("tool", "tool-select", qsTr("Selection"), "tool-select", ["V"], () => Editor.tool = "select"),
        make("tool", "tool-track", qsTr("Select everything from here on"), "tool-track", ["A"], () => Editor.tool = "track"),
        make("tool", "tool-trackback", qsTr("Select everything up to here"), "tool-trackback", ["Shift+A"], () => Editor.tool = "trackback"),
        make("tool", "tool-ripple", qsTr("Ripple edit"), "tool-ripple", ["B"], () => Editor.tool = "ripple"),
        make("tool", "tool-roll", qsTr("Rolling edit"), "tool-roll", ["N"], () => Editor.tool = "roll"),
        make("tool", "tool-stretch", qsTr("Rate stretch"), "tool-stretch", ["R"], () => Editor.tool = "stretch"),
        make("tool", "tool-razor", qsTr("Razor"), "scissors", ["C"], () => Editor.tool = "razor"),
        make("tool", "tool-slip", qsTr("Slip"), "tool-slip", ["Y"], () => Editor.tool = "slip"),
        make("tool", "tool-slide", qsTr("Slide"), "tool-slide", ["U"], () => Editor.tool = "slide")
    ].concat(Array.from({ length: 9 }, (x, i) =>
        make("camera", "camera" + (i + 1), qsTr("Camera %1").arg(i + 1), "camera", [String(i + 1)], () => Editor.switchAngle(i))))

    readonly property var byId: {
        const all = {}
        for (const c of list)
            all[c.id] = Object.assign({}, c, { keys: Array.isArray(chosen[c.id]) ? chosen[c.id] : c.keys, standard: c.keys, own: Array.isArray(chosen[c.id]) })
        return all
    }
    /* How a command's first combination reads, for menus and tips. */
    readonly property var shown: {
        const all = {}
        for (const id in byId)
            all[id] = byId[id].keys.length > 0 ? pretty(byId[id].keys[0]) : ""
        return all
    }
    readonly property var tools: list.filter(c => c.group === "tool")
    /* Combinations that two commands have. */
    readonly property var clashes: {
        const seen = {}, twice = {}
        for (const id in byId)
            for (const k of byId[id].keys) {
                if (seen[k]) twice[k] = true
                seen[k] = true
            }
        return twice
    }
    function pretty(keys) {
        const names = { Left: "←", Right: "→", Up: "↑", Down: "↓", Del: qsTr("Delete"), Space: qsTr("Space") }
        return keys.replace(/[^+]+$/, last => names[last] || last)
    }
    function run(id) { const c = byId[id]; if (c) c.run() }
}

"use strict";

/* Writes the plugin's manifest and its SVG images from one list of actions.
 * usage: node tools/make-icons.js   (from plugins/streamdeck) */

const fs = require("node:fs");
const path = require("node:path");

const root = path.join(__dirname, "..", "com.fluxsuite.broadcaster.sdPlugin");
const { svg } = require(path.join(root, "bin", "icons.js"));
const ID = "com.fluxsuite.broadcaster";
const VERSION = "0.8.80.0";

const OFF = "#d8d8dd";
const RED = "#d92d20";
const GREY = "#6c6c74";

/* id, name, tooltip, glyph, [second state: glyph, color, background] */
const actions = [
    ["stream", "Stream", "Start or stop streaming", "stream", ["stream", "#ffffff", RED]],
    ["record", "Record", "Start or stop recording", "record", ["record", "#ffffff", RED]],
    ["replay", "Replay Buffer", "Start or stop the replay buffer", "replay", ["replay", "#ffffff", RED]],
    ["replay-save", "Replay Buffer Save", "Save the running replay buffer", "replay-save"],
    ["output", "Output", "Start or stop one output", "output"],
    ["scene", "Scene", "Switch scene", "scene"],
    ["source", "Source Visibility", "Show or hide a source", "source", ["source-off", GREY]],
    ["filter", "Filter", "Enable or disable a filter", "filter", ["filter-off", GREY]],
    ["mute", "Audio Mixer", "Mute or unmute an audio source", "speaker", ["muted", RED]],
    ["volume", "Audio Mixer Volume", "Set or adjust the volume of an audio source", "volume"],
    ["media", "Media Source Control", "Play, pause, stop or restart a media source", "media"],
    ["playlist", "Playlist", "Move in the files of a media source playlist", "playlist"],
    ["slideshow", "Slideshow", "Move in the images of a slideshow", "slideshow"],
    ["studio", "Studio Mode", "Turn Studio Mode on or off", "studio", ["studio", "#ffffff", "#2f7df6"]],
    ["transition", "Transition", "Take the preview to the program in Studio Mode", "transition"],
    ["scene-transition", "Scene Transition", "Choose the scene transition", "scene-transition"],
    ["collection", "Scene Collection", "Switch scene collection", "collection"],
    ["profile", "Profile", "Switch profile", "profile"],
    ["graphic", "Graphic", "Cue a Flux Motion graphic on or out", "graphic"],
    ["camera", "Virtual Set Camera", "Show a virtual set's camera, or play its move", "camera"],
    ["camera-adjust", "Virtual Set Camera Adjust", "Move a virtual set's camera, or change its lens", "camera-adjust"],
];

fs.mkdirSync(path.join(root, "imgs"), { recursive: true });
const write = (name, text) => fs.writeFileSync(path.join(root, "imgs", `${name}.svg`), text + "\n");

const manifest = {
    $schema: "https://schemas.elgato.com/streamdeck/plugins/manifest.json",
    UUID: ID,
    Name: "Flux Broadcaster",
    Version: VERSION,
    Author: "Flux Suite",
    Description: "Control Flux Broadcaster: scenes, sources, audio, graphics, streaming and recording.",
    Category: "Flux Broadcaster",
    CategoryIcon: "imgs/category",
    Icon: "imgs/plugin",
    URL: "https://github.com/menacius/flux-suite",
    CodePath: "bin/plugin.js",
    PropertyInspectorPath: "ui/inspector.html",
    SDKVersion: 2,
    Software: { MinimumVersion: "7.1" },
    Nodejs: { Version: "24" },
    OS: [{ Platform: "windows", MinimumVersion: "10" }],
    Actions: actions.map(([id, name, tooltip, glyph, second]) => {
        write(`${id}-list`, svg(glyph, "#ffffff"));
        write(`${id}-0`, svg(glyph, OFF, "#1e1e21"));
        const states = [{ Image: `imgs/${id}-0` }];
        if (second) {
            write(`${id}-1`, svg(second[0], second[1], second[2] || "#1e1e21"));
            states.push({ Image: `imgs/${id}-1` });
        }
        const action = {
            UUID: `${ID}.${id}`,
            Name: name,
            Tooltip: tooltip,
            Icon: `imgs/${id}-list`,
            Controllers: ["Keypad"],
            DisableAutomaticStates: true,
            States: states,
        };
        const dial = {
            volume: { Rotate: "Adjust volume", Push: "Mute / unmute", Touch: "Mute / unmute" },
            "camera-adjust": { Rotate: "Adjust", Push: "Reset", Touch: "Reset" },
        }[id];
        if (dial) {
            action.Controllers = ["Keypad", "Encoder"];
            action.Encoder = { layout: "$B1", Icon: `imgs/${id}-list`, TriggerDescription: dial };
        }
        if (id === "replay-save") action.SupportedInMultiActions = true;
        return action;
    }),
};

write("category", svg("stream", "#ffffff"));
fs.writeFileSync(path.join(root, "manifest.json"), JSON.stringify(manifest, null, 2) + "\n");
console.log(`${actions.length} actions`);

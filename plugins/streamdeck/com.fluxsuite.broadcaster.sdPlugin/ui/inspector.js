"use strict";

/* The settings page of every action: its fields, filled with the names the
 * plugin reads from the Broadcaster, and the shared connection settings. */

const select = (key, label, list, extra = {}) => ({ type: "select", key, label, list, ...extra });
const options = (key, label, values) => ({ type: "select", key, label, options: values });
const number = (key, label, placeholder) => ({ type: "number", key, label, placeholder });
const time = { type: "checkbox", key: "showTime", label: "Show time" };
const audio = select("input", "Audio source", "audio");

const moves = options("action", "Action", [["next", "Next"], ["previous", "Previous"], ["playpause", "Play / Pause"],
    ["first", "Back to the first"], ["item", "Go to item"]]);
const item = number("item", "Item number", "For Go to item");

const FIELDS = {
    playlist: [select("input", "Playlist", "playlists"), moves, item],
    slideshow: [select("input", "Slideshow", "slideshows"), moves, item],
    stream: [time],
    record: [time],
    output: [select("output", "Output", "outputs")],
    scene: [select("scene", "Scene", "scenes", { clears: ["input", "camera"] }),
        select("input", "Virtual set", "sceneSets", { empty: "As it is", clears: ["camera"] }),
        select("camera", "Camera", "cameras", { empty: "The one it is on" }),
        options("target", "Target", [["auto", "Automatic (preview in Studio Mode)"], ["program", "Program"], ["preview", "Preview"]])],
    source: [select("scene", "Scene", "scenes", { empty: "The scene on air" }), select("source", "Source", "sources")],
    filter: [select("source", "Source", "filterSources"), select("filter", "Filter", "filters")],
    mute: [audio, options("mode", "Mode", [["toggle", "Toggle mute"], ["talk", "Push to talk"], ["cough", "Push to mute"]])],
    volume: [audio,
        options("mode", "Key does", [["set", "Set the volume"], ["up", "Volume up"], ["down", "Volume down"], ["mute", "Toggle mute"]]),
        number("db", "Set to (dB)", "0"), number("step", "Step (dB)", "2 (dial: 1)")],
    media: [select("input", "Media source", "media"),
        options("action", "Action", [["playpause", "Play / Pause"], ["playstop", "Play / Stop"], ["restart", "Restart"], ["stop", "Stop"]])],
    "scene-transition": [select("transition", "Transition", "transitions"), number("duration", "Duration (ms)", "Keep the same")],
    collection: [select("collection", "Collection", "collections")],
    profile: [select("profile", "Profile", "profiles")],
    camera: [select("input", "Virtual set", "sets", { clears: ["camera"] }), select("camera", "Camera", "cameras", { empty: "The one it is on" }),
        options("action", "Action", [["select", "Show this camera"], ["selectplay", "Show it and play from its start"],
            ["toggle", "Play / Pause"], ["restart", "Play from its start"], ["forward", "Play forwards"],
            ["reverse", "Play in reverse"], ["turn", "Turn around"], ["pause", "Pause"], ["reset", "Back to its start"],
            ["end", "To its end"], ["once", "Animation: once"], ["loop", "Animation: loop"],
            ["bounce", "Animation: back and forth"]]),
        options("target", "Target", [["auto", "Automatic (preview in Studio Mode)"], ["program", "Program"], ["preview", "Preview"]]),
        select("scene", "Show in", "scenes", { empty: "Every scene" }), time],
    "camera-adjust": [select("input", "Virtual set", "sets", { clears: ["camera"] }), select("camera", "Camera", "cameras", { empty: "The one it is on" }),
        select("field", "Adjusts", "cameraFields", { empty: "Depth of field" }),
        options("mode", "Key does", [["up", "More"], ["down", "Less"], ["set", "Set to"], ["reset", "Reset"]]),
        number("value", "Set to", "0"), number("step", "Step", "The field's own")],
    graphic: [select("input", "Graphic", "titles"),
        options("mode", "Action", [["toggle", "Cue / Out"], ["cue", "Cue"], ["out", "Out"]]),
        number("row", "Cue row", "The next one")],
};

let socket;
let uuid;
let kind = "";
let settings = {};
let global = {};
let lists = {};

const send = (message) => socket.send(JSON.stringify(message));
const askLists = () => send({ event: "sendToPlugin", action: actionId, context: uuid, payload: {} });
let actionId = "";

function render() {
    const root = document.getElementById("fields");
    root.textContent = "";
    for (const field of FIELDS[kind] || []) {
        const row = document.createElement("label");
        const name = document.createElement("span");
        name.textContent = field.label;
        let control;
        if (field.type === "select") {
            control = document.createElement("select");
            const items = field.options
                ? field.options.map(([value, label]) => ({ value, label }))
                : [{ value: "", label: field.empty || "Choose…" }, ...(lists[field.list] || [])];
            const saved = settings[field.key];
            /* Keep what is set although it is not there now (not connected). */
            if (saved && !items.some((i) => i.value === saved)) items.push({ value: saved, label: saved });
            for (const item of items) control.add(new Option(item.label, item.value));
            control.value = saved ?? items[0].value;
        } else {
            control = document.createElement("input");
            control.type = field.type;
            if (field.type === "checkbox") control.checked = !!settings[field.key];
            else {
                control.placeholder = field.placeholder || "";
                control.value = settings[field.key] ?? "";
            }
        }
        control.addEventListener("change", () => {
            settings[field.key] = field.type === "checkbox" ? control.checked : control.value;
            /* What was chosen out of the old one is not in the new one. */
            for (const key of field.clears || []) delete settings[key];
            send({ event: "setSettings", context: uuid, payload: settings });
            /* The plugin hears of it, and sends the lists that depend on it. */
            send({ event: "getSettings", context: uuid });
        });
        row.append(name, control);
        root.append(row);
    }
}

for (const input of document.querySelectorAll("[data-global]")) {
    input.addEventListener("change", () => {
        global[input.dataset.global] = input.value.trim();
        send({ event: "setGlobalSettings", context: uuid, payload: global });
        send({ event: "getGlobalSettings", context: uuid });
    });
}

window.connectElgatoStreamDeckSocket = (port, inUuid, registerEvent, info, actionInfo) => {
    uuid = inUuid;
    const action = JSON.parse(actionInfo);
    actionId = action.action;
    kind = actionId.split(".").pop();
    settings = action.payload.settings || {};
    socket = new WebSocket(`ws://127.0.0.1:${port}`);
    socket.addEventListener("open", () => {
        send({ event: registerEvent, uuid });
        send({ event: "getGlobalSettings", context: uuid });
        render();
        askLists();
    });
    socket.addEventListener("message", (message) => {
        const { event, payload } = JSON.parse(message.data);
        if (event === "didReceiveGlobalSettings") {
            global = payload.settings || {};
            for (const input of document.querySelectorAll("[data-global]"))
                if (document.activeElement !== input) input.value = global[input.dataset.global] ?? "";
        } else if (event === "didReceiveSettings") {
            settings = payload.settings || {};
        } else if (event === "sendToPropertyInspector") {
            lists = payload.lists || {};
            document.getElementById("status").textContent = payload.connected ? "Connected." : payload.error || "Not connected.";
            if (!payload.connected) document.getElementById("connection").open = true;
            /* Not under the hand that is typing. */
            if (!document.getElementById("fields").contains(document.activeElement)
                || document.activeElement.tagName === "SELECT") render();
        }
    });
};

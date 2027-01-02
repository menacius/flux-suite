"use strict";

/* What each action shows and does.
 *
 * view(ask, settings) reads the Broadcaster and answers {state, title,
 * image, feedback}; what it leaves out stays as it is. press(ask, settings,
 * desired) acts on a key; desired is the state a multi-action asks for.
 * release() follows the key going up, rotate() a dial.
 *
 * ask(type, data) is a request; inside one round of views the same question
 * is asked once. */

const { keyImage } = require("./icons.js");

const RED = "#d92d20";
const GREEN = "#2e9e5b";
const BLUE = "#2f7df6";
const DIM = "#6c6c74";

function need(value, what) {
    if (value === undefined || value === null || value === "")
        throw new Error(`Choose ${what} in the key's settings.`);
    return value;
}

/* A two-state output: stream, record, replay buffer. */
function outputToggle(get, start, stop) {
    return {
        async view(ask, settings) {
            const status = await ask(get);
            const time = settings.showTime && status.outputActive ? String(status.outputTimecode || "").split(".")[0] : null;
            return { state: status.outputActive ? 1 : 0, title: time };
        },
        async press(ask, settings, desired) {
            const on = desired === undefined ? !(await ask(get)).outputActive : desired === 1;
            if ((await ask(get)).outputActive !== on) await ask(on ? start : stop);
        },
    };
}

/* A choice from a list, lit when it is the current one. */
function choice({ key, what, glyph, list, current, select }) {
    return {
        async view(ask, settings) {
            const name = settings[key];
            if (!name) return { image: keyImage(glyph, { color: DIM }), title: null };
            const on = current(await ask(list)) === name;
            return { image: keyImage(glyph, on ? { color: "#ffffff", border: BLUE } : {}), title: name };
        },
        async press(ask, settings) {
            await select(ask, need(settings[key], what), settings);
        },
    };
}

async function studioMode(ask) {
    return (await ask("GetStudioModeEnabled")).studioModeEnabled;
}

/* The scene item of a source-visibility key: in its scene, or in the one on air. */
async function sceneItem(ask, settings) {
    const source = need(settings.source, "a source");
    const sceneName = settings.scene || (await ask("GetSceneList")).currentProgramSceneName;
    const { sceneItems } = await ask("GetSceneItemList", { sceneName });
    const item = sceneItems.find((i) => i.sourceName === source);
    if (!item) throw new Error(`"${source}" is not in the scene "${sceneName}".`);
    return { sceneName, item };
}

async function filterOf(ask, settings) {
    const sourceName = need(settings.source, "a source");
    const filterName = need(settings.filter, "a filter");
    const { filters } = await ask("GetSourceFilterList", { sourceName });
    const filter = filters.find((f) => f.filterName === filterName);
    if (!filter) throw new Error(`"${sourceName}" has no filter "${filterName}".`);
    return { sourceName, filterName, enabled: filter.filterEnabled };
}

async function titleOf(ask, settings) {
    const name = need(settings.input, "a graphic");
    const title = (await ask("FluxGetTitleList")).titles.find((t) => t.inputName === name);
    if (!title) throw new Error(`There is no graphic "${name}".`);
    return title;
}

/* A camera of a virtual set; without a chosen one, the one its input is on. */
async function cameraOf(ask, settings) {
    const input = need(settings.input, "a virtual set");
    const { cameras, cameraAdjustFields } = await ask("FluxGetCameraList");
    const camera = cameras.find((c) => c.inputName === input && (settings.camera ? c.cameraId === settings.camera : c.cameraSelected));
    if (!camera) throw new Error(`"${input}" has no such camera.`);
    return { camera, fields: cameraAdjustFields };
}
const cameraRef = (camera) => ({ inputUuid: camera.inputUuid, cameraId: camera.cameraId });

async function adjustField(ask, settings) {
    const { camera, fields } = await cameraOf(ask, settings);
    const field = fields.find((f) => f.id === (settings.field || "blur"));
    if (!field) throw new Error("Choose what to adjust in the key's settings.");
    return { camera, field, value: camera.cameraAdjust[field.id] };
}

const SILENT_DB = -100;
const FLOOR_DB = -60;

const volumeText = (db) => (db <= FLOOR_DB - 0.5 ? "-∞ dB" : `${db > 0 ? "+" : ""}${db.toFixed(1)} dB`);

async function changeVolume(ask, settings, delta) {
    const inputName = need(settings.input, "an audio source");
    const { inputVolumeDb } = await ask("GetInputVolume", { inputName });
    let db = Math.max(inputVolumeDb, FLOOR_DB) + delta;
    if (inputVolumeDb < FLOOR_DB && delta < 0) db = SILENT_DB;
    db = db < FLOOR_DB ? SILENT_DB : Math.min(db, 26);
    await ask("SetInputVolume", { inputName, inputVolumeDb: Math.round(db * 10) / 10 });
}

const muteToggle = (ask, settings) => ask("ToggleInputMute", { inputName: need(settings.input, "an audio source") });

const MEDIA = "OBS_WEBSOCKET_MEDIA_INPUT_ACTION_";

/* A playlist (a media source with several files) or a slideshow: move in it.
 * The key shows where it is. */
function sequence(glyph, what) {
    const status = (ask, inputName) => ask("GetMediaInputStatus", { inputName });
    return {
        async view(ask, settings) {
            if (!settings.input) return { image: keyImage(glyph, { color: DIM }), title: null };
            const { mediaState, mediaItemIndex, mediaItemCount } = await status(ask, settings.input);
            const playing = mediaState === "OBS_MEDIA_STATE_PLAYING";
            const where = mediaItemCount ? `${mediaItemIndex + 1}/${mediaItemCount}` : "-";
            /* A key for one item lights when that one is showing. */
            const on = settings.action === "item" && Number(settings.item) === mediaItemIndex + 1;
            return {
                image: keyImage(glyph, on ? { color: "#ffffff", border: BLUE } : playing ? { color: GREEN } : {}),
                title: `${settings.input}\n${where}`,
            };
        },
        async press(ask, settings) {
            const inputName = need(settings.input, what);
            const action = settings.action || "next";
            const trigger = (name) => ask("TriggerMediaInputAction", { inputName, mediaAction: MEDIA + name });
            const select = (mediaItemIndex) => ask("FluxSelectMediaInputItem", { inputName, mediaItemIndex });
            if (action === "next") return trigger("NEXT");
            if (action === "previous") return trigger("PREVIOUS");
            if (action === "first") return select(0);
            /* Items count from 1 on the key, from 0 on the wire. */
            if (action === "item") return select(Math.floor(Number(need(settings.item, "an item number"))) - 1);
            const { mediaState } = await status(ask, inputName);
            if (mediaState === "OBS_MEDIA_STATE_ENDED") return trigger("RESTART");
            return trigger(mediaState === "OBS_MEDIA_STATE_PAUSED" ? "PLAY" : "PAUSE");
        },
    };
}

const ACTIONS = {
    playlist: sequence("playlist", "a playlist"),
    slideshow: sequence("slideshow", "a slideshow"),

    stream: outputToggle("GetStreamStatus", "StartStream", "StopStream"),
    record: outputToggle("GetRecordStatus", "StartRecord", "StopRecord"),
    replay: outputToggle("GetReplayBufferStatus", "StartReplayBuffer", "StopReplayBuffer"),

    "replay-save": {
        confirm: true,
        async press(ask) {
            await ask("SaveReplayBuffer");
        },
    },

    output: {
        async view(ask, settings) {
            if (!settings.output) return { image: keyImage("output", { color: DIM }), title: null };
            const { outputActive } = await ask("GetOutputStatus", { outputName: settings.output });
            const { outputs } = await ask("GetOutputList");
            const output = outputs.find((o) => o.outputId === settings.output);
            return {
                image: keyImage("output", outputActive ? { color: "#ffffff", background: RED } : {}),
                title: output?.outputName ?? null,
            };
        },
        async press(ask, settings, desired) {
            const outputName = need(settings.output, "an output");
            const active = (await ask("GetOutputStatus", { outputName })).outputActive;
            const on = desired === undefined ? !active : desired === 0;
            if (on !== active) await ask(on ? "StartOutput" : "StopOutput", { outputName });
        },
    },

    scene: {
        async view(ask, settings) {
            if (!settings.scene) return { image: keyImage("scene", { color: DIM }), title: null };
            const list = await ask("GetSceneList");
            let program = list.currentProgramSceneName === settings.scene;
            let preview = list.currentPreviewSceneName === settings.scene;
            let title = settings.scene;
            if (settings.input && settings.camera) { /* lit only with its camera */
                const { camera } = await cameraOf(ask, settings);
                program &&= camera.inProgram;
                preview &&= camera.inPreview;
                title += `\n${camera.cameraName}`;
            }
            const look = program ? { color: "#ffffff", border: RED } : preview ? { color: "#ffffff", border: GREEN } : {};
            return { image: keyImage("scene", look), title };
        },
        async press(ask, settings) {
            const sceneName = need(settings.scene, "a scene");
            /* "auto" is the preview in Studio Mode, the program outside it. */
            const to = settings.target || "auto";
            const preview = (to === "auto" || to === "preview") && (await studioMode(ask));
            if (to === "preview" && !preview) throw new Error("Studio mode is off.");
            if (settings.input && settings.camera) {
                const { camera } = await cameraOf(ask, settings);
                await ask("FluxShowSceneCamera", { sceneName, ...cameraRef(camera), cameraTarget: preview ? "preview" : "program" });
                return;
            }
            await ask(preview ? "SetCurrentPreviewScene" : "SetCurrentProgramScene", { sceneName });
        },
    },

    source: {
        async view(ask, settings) {
            const { item } = await sceneItem(ask, settings);
            return { state: item.sceneItemEnabled ? 0 : 1 };
        },
        async press(ask, settings, desired) {
            const { sceneName, item } = await sceneItem(ask, settings);
            await ask("SetSceneItemEnabled", {
                sceneName,
                sceneItemId: item.sceneItemId,
                sceneItemEnabled: desired === undefined ? !item.sceneItemEnabled : desired === 0,
            });
        },
    },

    filter: {
        async view(ask, settings) {
            return { state: (await filterOf(ask, settings)).enabled ? 0 : 1 };
        },
        async press(ask, settings, desired) {
            const { sourceName, filterName, enabled } = await filterOf(ask, settings);
            await ask("SetSourceFilterEnabled", {
                sourceName,
                filterName,
                filterEnabled: desired === undefined ? !enabled : desired === 0,
            });
        },
    },

    mute: {
        async view(ask, settings) {
            const { inputMuted } = await ask("GetInputMute", { inputName: need(settings.input, "an audio source") });
            return { state: inputMuted ? 1 : 0 };
        },
        async press(ask, settings, desired) {
            const inputName = need(settings.input, "an audio source");
            if (settings.mode === "talk" || settings.mode === "cough")
                await ask("SetInputMute", { inputName, inputMuted: settings.mode === "cough" });
            else if (desired === undefined)
                await ask("ToggleInputMute", { inputName });
            else
                await ask("SetInputMute", { inputName, inputMuted: desired === 1 });
        },
        async release(ask, settings) {
            if (settings.mode === "talk" || settings.mode === "cough")
                await ask("SetInputMute", { inputName: need(settings.input, "an audio source"), inputMuted: settings.mode === "talk" });
        },
    },

    volume: {
        async view(ask, settings) {
            const inputName = need(settings.input, "an audio source");
            const { inputVolumeDb: db } = await ask("GetInputVolume", { inputName });
            const { inputMuted } = await ask("GetInputMute", { inputName });
            const text = volumeText(db);
            return {
                title: `${inputName}\n${inputMuted ? "Muted" : text}`,
                image: keyImage(inputMuted ? "muted" : "volume", inputMuted ? { color: RED } : {}),
                feedback: {
                    title: inputName,
                    value: inputMuted ? "Muted" : text,
                    indicator: { value: Math.round(Math.max(0, Math.min(1, (db - FLOOR_DB) / -FLOOR_DB)) * 100) },
                },
            };
        },
        async press(ask, settings) {
            const step = Math.abs(Number(settings.step) || 2);
            if (settings.mode === "up") await changeVolume(ask, settings, step);
            else if (settings.mode === "down") await changeVolume(ask, settings, -step);
            else if (settings.mode === "mute") await muteToggle(ask, settings);
            else
                await ask("SetInputVolume", {
                    inputName: need(settings.input, "an audio source"),
                    inputVolumeDb: Math.max(SILENT_DB, Math.min(26, Number(settings.db) || 0)),
                });
        },
        async rotate(ask, settings, ticks) {
            await changeVolume(ask, settings, ticks * Math.abs(Number(settings.step) || 1));
        },
        async dialPress(ask, settings) {
            await muteToggle(ask, settings);
        },
    },

    media: {
        async view(ask, settings) {
            const { mediaState } = await ask("GetMediaInputStatus", { inputName: need(settings.input, "a media source") });
            const playing = mediaState === "OBS_MEDIA_STATE_PLAYING";
            return { image: keyImage("media", playing ? { color: GREEN } : {}), title: settings.input };
        },
        async press(ask, settings) {
            const inputName = need(settings.input, "a media source");
            const action = settings.action || "playpause";
            const trigger = (name) => ask("TriggerMediaInputAction", { inputName, mediaAction: MEDIA + name });
            if (action === "restart") return trigger("RESTART");
            if (action === "stop") return trigger("STOP");
            const { mediaState } = await ask("GetMediaInputStatus", { inputName });
            if (mediaState === "OBS_MEDIA_STATE_ENDED") return trigger("RESTART");
            if (mediaState !== "OBS_MEDIA_STATE_PLAYING") return trigger("PLAY");
            return trigger(action === "playstop" ? "STOP" : "PAUSE");
        },
    },

    studio: {
        async view(ask) {
            return { state: (await studioMode(ask)) ? 1 : 0 };
        },
        async press(ask, settings, desired) {
            const on = desired === undefined ? !(await studioMode(ask)) : desired === 1;
            await ask("SetStudioModeEnabled", { studioModeEnabled: on });
        },
    },

    transition: {
        async view(ask) {
            return { image: keyImage("transition", (await studioMode(ask)) ? {} : { color: DIM }) };
        },
        async press(ask) {
            await ask("TriggerStudioModeTransition");
        },
    },

    "scene-transition": choice({
        key: "transition",
        what: "a transition",
        glyph: "scene-transition",
        list: "GetSceneTransitionList",
        current: (data) => data.currentSceneTransitionName,
        async select(ask, transitionName, settings) {
            await ask("SetCurrentSceneTransition", { transitionName });
            if (Number(settings.duration) > 0)
                await ask("SetCurrentSceneTransitionDuration", { transitionDuration: Math.min(10000, Number(settings.duration)) });
        },
    }),

    collection: choice({
        key: "collection",
        what: "a scene collection",
        glyph: "collection",
        list: "GetSceneCollectionList",
        current: (data) => data.currentSceneCollectionName,
        select: (ask, sceneCollectionName) => ask("SetCurrentSceneCollection", { sceneCollectionName }),
    }),

    profile: choice({
        key: "profile",
        what: "a profile",
        glyph: "profile",
        list: "GetProfileList",
        current: (data) => data.currentProfileName,
        select: (ask, profileName) => ask("SetCurrentProfile", { profileName }),
    }),

    /* One camera's move, on its own whatever is on air: red while its camera
     * is on the program, green in the preview. */
    camera: {
        async view(ask, settings) {
            if (!settings.input) return { image: keyImage("camera", { color: DIM }), title: null };
            const { camera } = await cameraOf(ask, settings);
            const look = camera.inProgram ? { color: "#ffffff", border: RED }
                : camera.inPreview ? { color: "#ffffff", border: GREEN } : {};
            if (camera.cameraPlaying) look.background = BLUE;
            const state = camera.cameraPlaying ? (camera.cameraBackwards ? "◀ " : "▶ ") : "";
            const time = settings.showTime && camera.cameraLength > 0
                ? `\n${camera.cameraPosition.toFixed(1)} / ${camera.cameraLength.toFixed(1)}` : "";
            return { image: keyImage("camera", look), title: `${state}${camera.cameraName}${time}` };
        },
        async press(ask, settings) {
            const { camera } = await cameraOf(ask, settings);
            const action = settings.action || "select";
            if (action === "select" || action === "selectplay") {
                /* As a scene: "auto" is the preview in Studio Mode, the
                 * program outside it. In one scene there is only that scene. */
                const to = settings.target || "auto";
                await ask("FluxSelectCamera", { ...cameraRef(camera),
                    ...(settings.scene ? { sceneName: settings.scene } : to === "auto" ? {} : { cameraTarget: to }) });
            }
            if (action === "loop" || action === "once" || action === "bounce")
                await ask("FluxAdjustCamera", { ...cameraRef(camera), cameraMode: action });
            else if (action !== "select")
                await ask("FluxControlCamera", { ...cameraRef(camera), cameraAction: action === "selectplay" ? "restart" : action });
        },
    },

    /* A dial, or keys for more and less, on a camera's position or lens. */
    "camera-adjust": {
        async view(ask, settings) {
            if (!settings.input) return { image: keyImage("camera-adjust", { color: DIM }), title: null };
            const { camera, field, value } = await adjustField(ask, settings);
            const decimals = field.step < 0.1 ? 2 : field.step < 1 ? 1 : 0;
            const text = `${value.toFixed(decimals)} ${field.unit}`;
            return {
                title: `${camera.cameraName}\n${field.label}\n${text}`,
                image: keyImage("camera-adjust", value === field.base ? {} : { color: BLUE }),
                feedback: {
                    title: `${camera.cameraName}: ${field.label}`,
                    value: text,
                    indicator: { value: Math.round(((value - field.from) / (field.to - field.from)) * 100) },
                },
            };
        },
        async press(ask, settings) {
            const { camera, field } = await adjustField(ask, settings);
            const step = Math.abs(Number(settings.step) || field.step);
            const mode = settings.mode || "up";
            const by = (change) => ask("FluxAdjustCamera", { ...cameraRef(camera), cameraAdjustBy: { [field.id]: change } });
            if (mode === "up") await by(step);
            else if (mode === "down") await by(-step);
            else {
                const value = mode === "set" ? Number(settings.value) || 0 : field.base;
                await ask("FluxAdjustCamera", { ...cameraRef(camera), cameraAdjust: { [field.id]: value } });
            }
        },
        async rotate(ask, settings, ticks) {
            const { camera, field } = await adjustField(ask, settings);
            const step = Math.abs(Number(settings.step) || field.step);
            await ask("FluxAdjustCamera", { ...cameraRef(camera), cameraAdjustBy: { [field.id]: ticks * step } });
        },
        async dialPress(ask, settings) {
            const { camera, field } = await adjustField(ask, settings);
            await ask("FluxAdjustCamera", { ...cameraRef(camera), cameraAdjust: { [field.id]: field.base } });
        },
    },

    graphic: {
        async view(ask, settings) {
            if (!settings.input) return { image: keyImage("graphic", { color: DIM }), title: null };
            const title = await titleOf(ask, settings);
            const look = !title.active ? {}
                : title.inProgram ? { color: "#ffffff", background: RED } : { color: "#ffffff", border: GREEN };
            return { image: keyImage("graphic", look), title: settings.input };
        },
        async press(ask, settings) {
            const title = await titleOf(ask, settings);
            const mode = settings.mode || "toggle";
            /* Rows count from 1 on the key, from 0 on the wire; none: the next cue. */
            const row = Number(settings.row) >= 1 ? Math.floor(Number(settings.row)) - 1 : undefined;
            const out = mode === "out" || (mode === "toggle" && title.active);
            await ask(out ? "FluxUncueTitle" : "FluxCueTitle", { inputName: settings.input, ...(out ? {} : { row }) });
        },
    },
};

/* The choices of the settings page, for the fields it shows. */
async function lists(ask, settings) {
    const out = {};
    const attempt = async (key, read) => {
        try {
            out[key] = await read();
        } catch {
            out[key] = [];
        }
    };
    const named = (values) => values.map((v) => ({ value: v, label: v }));
    const inputs = async () => (await ask("GetInputList")).inputs;

    await attempt("scenes", async () => named((await ask("GetSceneList")).scenes.map((s) => s.sceneName).reverse()));
    await attempt("sources", async () => {
        const sceneName = settings.scene || (await ask("GetSceneList")).currentProgramSceneName;
        return named([...new Set((await ask("GetSceneItemList", { sceneName })).sceneItems.map((i) => i.sourceName))].reverse());
    });
    await attempt("filterSources", async () =>
        named([...new Set([...(await inputs()).map((i) => i.inputName),
            ...(await ask("GetSceneList")).scenes.map((s) => s.sceneName).reverse()])]));
    await attempt("filters", async () =>
        settings.source ? named((await ask("GetSourceFilterList", { sourceName: settings.source })).filters.map((f) => f.filterName)) : []);
    await attempt("audio", async () => {
        const found = [];
        for (const { inputName } of await inputs()) {
            try {
                await ask("GetInputMute", { inputName });
                found.push(inputName);
            } catch { /* it has no sound */ }
        }
        return named(found);
    });
    await attempt("media", async () => named((await inputs()).filter((i) => i.inputKind === "media").map((i) => i.inputName)));
    await attempt("slideshows", async () => named((await inputs()).filter((i) => i.inputKind === "slideshow").map((i) => i.inputName)));
    await attempt("playlists", async () => {
        const found = [];
        for (const { inputName, inputKind } of await inputs()) {
            if (inputKind !== "media") continue;
            try {
                if ((await ask("GetMediaInputStatus", { inputName })).mediaItemCount > 1) found.push(inputName);
            } catch { /* it cannot be asked now */ }
        }
        return named(found);
    });
    await attempt("titles", async () => named((await ask("FluxGetTitleList")).titles.map((t) => t.inputName)));
    const cameraList = () => ask("FluxGetCameraList");
    await attempt("sets", async () => named([...new Set((await cameraList()).cameras.map((c) => c.inputName))]));
    /* Those a scene shows, itself or through the scenes in it. */
    await attempt("sceneSets", async () => {
        if (!settings.scene) return [];
        const sets = new Set((await cameraList()).cameras.map((c) => c.inputName));
        const scenes = new Set((await ask("GetSceneList")).scenes.map((s) => s.sceneName));
        const found = new Set();
        const seen = new Set([settings.scene]);
        for (const sceneName of seen)
            for (const { sourceName } of (await ask("GetSceneItemList", { sceneName })).sceneItems) {
                if (sets.has(sourceName)) found.add(sourceName);
                else if (scenes.has(sourceName)) seen.add(sourceName);
            }
        return named([...found]);
    });
    await attempt("cameras", async () => (await cameraList()).cameras.filter((c) => c.inputName === settings.input)
        .map((c) => ({ value: c.cameraId, label: c.cameraName })));
    await attempt("cameraFields", async () => (await cameraList()).cameraAdjustFields.map((f) => ({ value: f.id, label: f.label })));
    await attempt("outputs", async () =>
        (await ask("GetOutputList")).outputs.map((o) => ({ value: o.outputId, label: o.outputName })));
    await attempt("transitions", async () => named((await ask("GetSceneTransitionList")).transitions.map((t) => t.transitionName)));
    await attempt("collections", async () => named((await ask("GetSceneCollectionList")).sceneCollections));
    await attempt("profiles", async () => named((await ask("GetProfileList")).profiles));
    return out;
}

module.exports = { ACTIONS, lists };

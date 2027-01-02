"use strict";

/* Runs the plugin as Stream Deck would, against a running Flux Broadcaster,
 * presses its keys and checks what the Broadcaster did.
 *
 * usage: node plugin-test.js <port> <password>
 *
 * Start the app with FLUX_BROADCASTER_REMOTE="<port>;<password>" and a scene
 * collection of its own (FLUX_BROADCASTER_DATA): the test switches scenes,
 * records a few seconds and changes volumes. */

const http = require("node:http");
const path = require("node:path");
const crypto = require("node:crypto");
const { spawn } = require("node:child_process");

const bin = path.join(__dirname, "..", "com.fluxsuite.broadcaster.sdPlugin", "bin");
const { Broadcaster } = require(path.join(bin, "broadcaster.js"));
const [port, password] = process.argv.slice(2);

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
let failures = 0;
function check(what, ok, detail = "") {
    console.log(`${ok ? "PASS" : "FAIL"} ${what}${detail ? `  (${detail})` : ""}`);
    if (!ok) failures++;
}

/* The smallest WebSocket server that serves one Stream Deck plugin. */
function deckServer(onMessage) {
    let socket = null;
    const server = http.createServer();
    server.on("upgrade", (request, s) => {
        const accept = crypto.createHash("sha1")
            .update(request.headers["sec-websocket-key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
        s.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
        socket = s;
        let buffer = Buffer.alloc(0);
        s.on("data", (chunk) => {
            buffer = Buffer.concat([buffer, chunk]);
            for (;;) {
                if (buffer.length < 2) return;
                let length = buffer[1] & 0x7f;
                let at = 2;
                if (length === 126) { if (buffer.length < 4) return; length = buffer.readUInt16BE(2); at = 4; }
                else if (length === 127) { if (buffer.length < 10) return; length = Number(buffer.readBigUInt64BE(2)); at = 10; }
                if (buffer.length < at + 4 + length) return;
                const mask = buffer.subarray(at, at + 4);
                const payload = Buffer.from(buffer.subarray(at + 4, at + 4 + length));
                for (let i = 0; i < payload.length; i++) payload[i] ^= mask[i % 4];
                const opcode = buffer[0] & 0x0f;
                buffer = buffer.subarray(at + 4 + length);
                if (opcode === 1) onMessage(JSON.parse(payload.toString()));
            }
        });
        s.on("error", () => {});
    });
    return {
        listen: () => new Promise((resolve) => server.listen(0, "127.0.0.1", () => resolve(server.address().port))),
        send(message) {
            const payload = Buffer.from(JSON.stringify(message));
            const head = payload.length < 126 ? Buffer.from([0x81, payload.length])
                : Buffer.from([0x81, 126, payload.length >> 8, payload.length & 0xff]);
            socket.write(Buffer.concat([head, payload]));
        },
        close() { socket?.destroy(); server.close(); },
    };
}

async function main() {
    const sent = []; /* what the plugin told Stream Deck */
    const deck = deckServer((m) => sent.push(m));
    const deckPort = await deck.listen();
    const plugin = spawn(process.execPath, [path.join(bin, "plugin.js"), "-port", String(deckPort),
        "-pluginUUID", "test-plugin", "-registerEvent", "registerPlugin", "-info", "{}"], { stdio: "inherit" });

    const app = new Broadcaster();
    app.configure({ port: Number(port), password });
    app.want(true);

    const until = async (what, test, ms = 5000) => {
        const end = Date.now() + ms;
        let last;
        while (Date.now() < end) {
            try {
                last = await test();
                if (last) return check(what, true);
            } catch (error) {
                last = error.message;
            }
            await sleep(50);
        }
        check(what, false, String(last));
    };
    const latest = (context, event) => sent.findLast((m) => m.context === context && m.event === event)?.payload;
    const full = (kind) => `com.fluxsuite.broadcaster.${kind}`;
    const appear = (context, kind, settings = {}, controller = "Keypad") =>
        deck.send({ event: "willAppear", context, action: full(kind), payload: { settings, controller } });
    const key = async (context, kind, extra = {}) => {
        deck.send({ event: "keyDown", context, action: full(kind), payload: extra });
        deck.send({ event: "keyUp", context, action: full(kind), payload: extra });
        await sleep(150);
    };
    const ask = (type, data) => app.request(type, data);

    await until("the test connects to the Broadcaster", () => app.connected);
    await until("the plugin registers", () => sent.some((m) => m.event === "registerPlugin"));
    deck.send({ event: "didReceiveGlobalSettings", payload: { settings: { port: Number(port), password } } });

    const list = await ask("GetSceneList");
    const scenes = list.scenes.map((s) => s.sceneName).reverse();
    const [first, second] = scenes;
    await ask("SetStudioModeEnabled", { studioModeEnabled: false });
    await ask("SetCurrentProgramScene", { sceneName: first });

    /* Scene and studio mode */
    appear("scene", "scene", { scene: second });
    await until("a scene key shows its name", () => latest("scene", "setTitle")?.title === second);
    await key("scene", "scene");
    await until("a scene key switches the program", async () => (await ask("GetCurrentProgramScene")).sceneName === second);

    appear("studio", "studio");
    await until("studio key shows off", () => latest("studio", "setState")?.state === 0);
    await key("studio", "studio");
    await until("studio key turns Studio Mode on", async () => (await ask("GetStudioModeEnabled")).studioModeEnabled);
    await until("and shows on", () => latest("studio", "setState")?.state === 1);
    appear("scene1", "scene", { scene: first });
    await key("scene1", "scene");
    await until("in Studio Mode a scene key sets the preview", async () =>
        (await ask("GetCurrentPreviewScene")).sceneName === first
        && (await ask("GetCurrentProgramScene")).sceneName === second);
    appear("transition", "transition");
    await key("transition", "transition");
    await until("the transition key takes the preview to program",
        async () => (await ask("GetCurrentProgramScene")).sceneName === first);

    appear("kind", "scene-transition", { transition: "Cut" });
    await key("kind", "scene-transition");
    await until("a transition key chooses the transition",
        async () => (await ask("GetCurrentSceneTransition")).transitionName === "Cut");

    /* Source visibility and filter, on the first scene's first source */
    const source = (await ask("GetSceneItemList", { sceneName: first })).sceneItems[0];
    const enabled = async () => (await ask("GetSceneItemList", { sceneName: first })).sceneItems[0].sceneItemEnabled;
    appear("source", "source", { scene: first, source: source.sourceName });
    await until("a source key shows visible", () => latest("source", "setState")?.state === 0);
    await key("source", "source");
    await until("a source key hides the source", async () => !(await enabled()));
    await until("and shows hidden", () => latest("source", "setState")?.state === 1);
    await key("source", "source", { isInMultiAction: true, userDesiredState: 1 });
    await until("a multi-action's Hide keeps it hidden", async () => !(await enabled()));
    await key("source", "source");
    await until("and shows it again", enabled);

    const { filters } = await ask("GetSourceFilterList", { sourceName: source.sourceName });
    check("the collection has a filter to test", filters.length > 0, source.sourceName);
    if (filters.length) {
        const { filterName } = filters[0];
        const on = async () => (await ask("GetSourceFilterList", { sourceName: source.sourceName })).filters[0].filterEnabled;
        appear("filter", "filter", { source: source.sourceName, filter: filterName });
        await until("a filter key shows enabled", () => latest("filter", "setState")?.state === 0);
        await key("filter", "filter");
        await until("a filter key disables the filter", async () => !(await on()));
        await key("filter", "filter");
        await until("and enables it again", on);
    }

    /* Audio */
    const audio = "Desktop audio";
    const muted = async () => (await ask("GetInputMute", { inputName: audio })).inputMuted;
    const volume = async () => (await ask("GetInputVolume", { inputName: audio })).inputVolumeDb;
    await ask("SetInputMute", { inputName: audio, inputMuted: false });
    await ask("SetInputVolume", { inputName: audio, inputVolumeDb: 0 });
    appear("mute", "mute", { input: audio });
    await key("mute", "mute");
    await until("a mixer key mutes", muted);
    await until("and shows muted", () => latest("mute", "setState")?.state === 1);
    await key("mute", "mute");
    await until("and unmutes", async () => !(await muted()));
    appear("talk", "mute", { input: audio, mode: "talk" });
    deck.send({ event: "keyDown", context: "talk", action: full("mute"), payload: {} });
    await until("push to talk: down unmutes", async () => !(await muted()));
    deck.send({ event: "keyUp", context: "talk", action: full("mute"), payload: {} });
    await until("push to talk: up mutes", muted);
    await ask("SetInputMute", { inputName: audio, inputMuted: false });

    appear("set", "volume", { input: audio, mode: "set", db: "-12" });
    await key("set", "volume");
    await until("a volume key sets the volume", async () => Math.abs((await volume()) + 12) < 0.05);
    appear("dial", "volume", { input: audio, step: "3" }, "Encoder");
    await until("a dial shows the level", () => latest("dial", "setFeedback")?.value === "-12.0 dB");
    deck.send({ event: "dialRotate", context: "dial", action: full("volume"), payload: { ticks: 2 } });
    await until("turning the dial changes the volume", async () => Math.abs((await volume()) + 6) < 0.05);
    await until("and its display follows", () => latest("dial", "setFeedback")?.value === "-6.0 dB");
    deck.send({ event: "dialDown", context: "dial", action: full("volume"), payload: {} });
    await until("pressing the dial mutes", muted);
    await ask("SetInputMute", { inputName: audio, inputMuted: false });

    /* Media */
    const media = (await ask("GetInputList")).inputs.find((i) => i.inputKind === "media");
    check("the collection has a media source to test", !!media);
    if (media) {
        const state = async () => (await ask("GetMediaInputStatus", { inputName: media.inputName })).mediaState;
        appear("media", "media", { input: media.inputName });
        await until("media plays", async () => (await state()) === "OBS_MEDIA_STATE_PLAYING", 10000);
        await key("media", "media");
        await until("a media key pauses", async () => (await state()) === "OBS_MEDIA_STATE_PAUSED");
        await key("media", "media");
        await until("and plays again", async () => (await state()) === "OBS_MEDIA_STATE_PLAYING");
    }

    /* Graphics */
    const [title] = (await ask("FluxGetTitleList")).titles;
    if (title) {
        const active = async () =>
            (await ask("FluxGetTitleList")).titles.find((t) => t.inputName === title.inputName).active;
        /* It may be on air already, by its own rule for the program. */
        await ask("FluxUncueTitle", { inputName: title.inputName });
        await until("the graphic starts off air", async () => !(await active()), 10000);
        appear("graphic", "graphic", { input: title.inputName });
        await key("graphic", "graphic");
        await until("a graphic key cues it", active);
        await sleep(1500);
        await key("graphic", "graphic");
        await until("and takes it out", async () => !(await active()), 10000);
    } else {
        console.log("SKIP graphics: the collection has no title source");
    }

    /* Virtual set cameras: two of one set, each on its own */
    const { cameras } = await ask("FluxGetCameraList");
    const movers = cameras.filter((c) => c.cameraLength > 0 && c.inputName === cameras[0].inputName);
    if (movers.length >= 2) {
        const [one, two] = movers;
        const camera = async (which) => (await ask("FluxGetCameraList")).cameras
            .find((c) => c.inputUuid === which.inputUuid && c.cameraId === which.cameraId);
        const settings = (which, extra) => ({ input: which.inputName, camera: which.cameraId, ...extra });
        appear("cam1", "camera", settings(one, { action: "loop" }));
        await until("a camera key shows its name", () => latest("cam1", "setTitle")?.title.includes(one.cameraName));
        await key("cam1", "camera");
        await until("a key sets a camera to loop", async () => (await camera(one)).cameraMode === "loop");
        appear("cam1b", "camera", settings(one, { action: "restart" }));
        await key("cam1b", "camera");
        await until("a key plays a camera", async () => (await camera(one)).cameraPlaying);
        await until("and shows that it moves", () => latest("cam1b", "setTitle")?.title.startsWith("▶"));
        check("the other camera stands still", !(await camera(two)).cameraPlaying);
        appear("cam2", "camera", settings(two, { action: "reverse" }));
        await key("cam2", "camera");
        await until("another camera plays in reverse meanwhile", async () =>
            (await camera(two)).cameraBackwards && (await camera(two)).cameraPlaying && !(await camera(one)).cameraBackwards);
        await ask("SetStudioModeEnabled", { studioModeEnabled: false });
        appear("cam3", "camera", settings(two, { action: "select" }));
        await key("cam3", "camera");
        await until("a key shows the other camera", async () => (await camera(two)).cameraSelected);
        /* Studio Mode: the preview first, then the program. */
        let holds;
        for (const { sceneName } of (await ask("GetSceneList")).scenes)
            if ((await ask("GetSceneItemList", { sceneName })).sceneItems.some((i) => i.sourceName === one.inputName)) holds = sceneName;
        if (holds) {
            await ask("SetCurrentProgramScene", { sceneName: holds });
            await ask("SetStudioModeEnabled", { studioModeEnabled: true });
            await until("the camera is on air", async () => (await camera(two)).inProgram);
            appear("cam4", "camera", settings(one, { action: "select" }));
            await key("cam4", "camera");
            await until("in Studio Mode a camera key sets the preview", async () => {
                const [a, b] = [await camera(one), await camera(two)];
                return a.inPreview && !a.inProgram && b.inProgram && b.cameraSelected;
            });
            await ask("TriggerStudioModeTransition");
            await until("the transition takes the camera to the program", async () =>
                (await camera(one)).inProgram && (await camera(one)).cameraSelected && !(await camera(two)).inProgram);
            appear("cam5", "camera", settings(two, { action: "select", target: "program" }));
            await key("cam5", "camera");
            await until("a key can go straight to the program", async () => (await camera(two)).inProgram);
            /* A scene key with a camera: both together. */
            const other = scenes.find((s) => s !== holds);
            const at = async () => (await ask("GetSceneList"));
            await ask("SetCurrentPreviewScene", { sceneName: other });
            appear("scam1", "scene", { ...settings(one), scene: holds });
            await until("a scene key shows its camera", () => latest("scam1", "setTitle")?.title === `${holds}\n${one.cameraName}`);
            await key("scam1", "scene");
            await until("a scene key puts scene and camera in the preview", async () =>
                (await at()).currentPreviewSceneName === holds && (await camera(one)).inPreview
                && !(await camera(one)).inProgram && (await camera(two)).inProgram);
            await ask("SetStudioModeEnabled", { studioModeEnabled: false });
            await sleep(1500);
            await ask("SetCurrentProgramScene", { sceneName: other });
            await until("the set is off air", async () => !(await camera(two)).inProgram);
            await key("scam1", "scene");
            await until("a scene key puts scene and camera on the program", async () =>
                (await at()).currentProgramSceneName === holds && (await camera(one)).inProgram, 10000);
            check("and never the camera it was on", !(await camera(two)).inProgram);
            const image = (context) => Buffer.from((latest(context, "setImage")?.image || "").split(",").pop(), "base64").toString();
            appear("scam2", "scene", { ...settings(two), scene: holds });
            await sleep(1500);
            check("only the key of the camera on air is framed", image("scam1").includes("#d92d20") && !image("scam2").includes("#d92d20"));
            await key("scam2", "scene");
            await until("the same scene goes to another camera", async () => (await camera(two)).inProgram, 10000);
            deck.send({ event: "propertyInspectorDidAppear", context: "scam1", action: full("scene"), payload: {} });
            await until("the settings page lists the scene's sets and their cameras", () => {
                const lists = sent.findLast((m) => m.event === "sendToPropertyInspector" && m.context === "scam1")?.payload.lists;
                return lists?.sceneSets.some((s) => s.value === one.inputName) && lists.cameras.some((c) => c.value === one.cameraId);
            });
        }
        appear("dof", "camera-adjust", settings(two, { field: "blur" }), "Encoder");
        await until("a dial shows the depth of field", () => /%/.test(latest("dof", "setFeedback")?.value || ""));
        deck.send({ event: "dialRotate", context: "dof", action: full("camera-adjust"), payload: { ticks: 3 } });
        await until("a dial changes the depth of field", async () => (await camera(two)).cameraAdjust.blur === 130);
        check("of its own camera only", (await camera(one)).cameraAdjust.blur === 100);
        deck.send({ event: "dialDown", context: "dof", action: full("camera-adjust"), payload: {} });
        await until("pressing the dial resets it", async () => (await camera(two)).cameraAdjust.blur === 100);
        await ask("FluxControlCamera", { inputUuid: one.inputUuid, cameraId: one.cameraId, cameraAction: "reset" });
        await ask("FluxControlCamera", { inputUuid: two.inputUuid, cameraId: two.cameraId, cameraAction: "reset" });
        await until("both are back", async () => !(await camera(one)).cameraPlaying && !(await camera(two)).cameraPlaying);
    } else {
        console.log("SKIP cameras: the collection has no virtual set");
    }

    /* Outputs */
    appear("record", "record", { showTime: true });
    await until("record key shows stopped", () => latest("record", "setState")?.state === 0);
    await key("record", "record");
    await until("record key starts recording", async () => (await ask("GetRecordStatus")).outputActive);
    await until("and shows recording", () => latest("record", "setState")?.state === 1);
    await until("with the time", () => /^\d\d:\d\d:\d\d$/.test(latest("record", "setTitle")?.title || ""));
    await key("record", "record");
    await until("and stops", async () => !(await ask("GetRecordStatus")).outputActive);

    const output = (await ask("GetOutputList")).outputs.find((o) => o.outputKind === "record");
    appear("output", "output", { output: output.outputId });
    await key("output", "output");
    await until("an output key starts its output",
        async () => (await ask("GetOutputStatus", { outputName: output.outputId })).outputActive);
    await sleep(1000);
    await key("output", "output");
    await until("and stops it",
        async () => !(await ask("GetOutputStatus", { outputName: output.outputId })).outputActive);

    appear("save", "replay-save");
    await key("save", "replay-save");
    await until("saving with no replay buffer raises the alert", () => sent.some((m) => m.context === "save" && m.event === "showAlert"));

    appear("profile", "profile", { profile: (await ask("GetProfileList")).currentProfileName });
    await until("a profile key is lit for the current one", () => !!latest("profile", "setImage"));

    /* The settings page's lists */
    deck.send({ event: "sendToPlugin", context: "source", action: full("source"), payload: {} });
    await until("the settings page gets its lists", () => {
        const data = sent.findLast((m) => m.event === "sendToPropertyInspector")?.payload;
        return data?.connected && data.lists.scenes.length >= 2 && data.lists.audio.length >= 2
            && data.lists.sources.length >= 1 && data.lists.transitions.length >= 2;
    });

    /* A page whose question was lost still gets them. */
    const before = sent.length;
    deck.send({ event: "propertyInspectorDidAppear", context: "scene", action: full("scene") });
    await until("a settings page that asks nothing gets its lists", () =>
        sent.slice(before).some((m) => m.event === "sendToPropertyInspector" && m.context === "scene"
            && m.payload.connected && m.payload.lists.scenes.length >= 2));

    plugin.kill();
    app.want(false);
    deck.close();
    console.log(failures ? `${failures} FAILED` : "ALL PASSED");
    process.exit(failures ? 1 : 0);
}

main().catch((error) => {
    console.error(error);
    process.exit(1);
});

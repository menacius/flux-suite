"use strict";

/* The Stream Deck side: Stream Deck starts this with the port of its socket,
 * and the keys and dials on screen are kept in step with the Broadcaster. */

const { Broadcaster } = require("./broadcaster.js");
const { ACTIONS, lists } = require("./actions.js");

const PREFIX = "com.fluxsuite.broadcaster.";
const POLL_MS = 1000; /* timers, and what sends no event */

const args = {};
for (let i = 2; i + 1 < process.argv.length; i += 2) args[process.argv[i].replace(/^-/, "")] = process.argv[i + 1];

const deck = new WebSocket(`ws://127.0.0.1:${args.port}`);
const broadcaster = new Broadcaster();
/* context -> {kind, settings, controller, shown: what was last sent} */
const keys = new Map();
let inspector = null; /* {context, action} of the open settings page */

const send = (message) => {
    if (deck.readyState === WebSocket.OPEN) deck.send(JSON.stringify(message));
};
const log = (message) => send({ event: "logMessage", payload: { message } });

/* One round of views asks each question once. */
function asker() {
    const asked = new Map();
    return (type, data) => {
        if (!/^(Flux)?Get/.test(type)) {
            asked.clear();
            return broadcaster.request(type, data);
        }
        const key = type + JSON.stringify(data || {});
        if (!asked.has(key)) asked.set(key, broadcaster.request(type, data));
        return asked.get(key);
    };
}

/* Sends what changed since the last time. */
function show(context, key, view) {
    const changed = (name, value) => {
        const json = JSON.stringify(value ?? null);
        if (key.shown[name] === json) return false;
        key.shown[name] = json;
        return true;
    };
    if (key.controller === "Encoder") {
        if (view.feedback && changed("feedback", view.feedback))
            send({ event: "setFeedback", context, payload: view.feedback });
        return;
    }
    if (view.state !== undefined && changed("state", view.state))
        send({ event: "setState", context, payload: { state: view.state } });
    if (view.image !== undefined && changed("image", view.image))
        send({ event: "setImage", context, payload: { image: view.image } });
    /* A null title gives the key its own back. */
    if (view.title !== undefined && changed("title", view.title))
        send({ event: "setTitle", context, payload: view.title === null ? {} : { title: view.title } });
}

async function refresh(context, key, ask) {
    const action = ACTIONS[key.kind];
    if (!action?.view) return;
    let view;
    try {
        view = await action.view(ask, key.settings);
    } catch {
        /* Not connected, not set up, or what it points at is gone. */
        view = key.controller === "Encoder"
            ? { feedback: { title: broadcaster.connected ? "Not set up" : "Offline", value: "–", indicator: { value: 0 } } }
            : {};
    }
    if (keys.get(context) === key) show(context, key, view);
}

let running = false;
let again = false;
let scheduled = null;

async function refreshAll() {
    if (running) {
        again = true;
        return;
    }
    running = true;
    do {
        again = false;
        const ask = asker();
        await Promise.all([...keys].map(([context, key]) => refresh(context, key, ask)));
    } while (again);
    running = false;
}

function schedule() {
    scheduled ??= setTimeout(() => {
        scheduled = null;
        refreshAll();
    }, 40);
}

async function act(context, key, method, ...extra) {
    const action = ACTIONS[key.kind];
    if (!action?.[method]) return;
    try {
        await action[method](asker(), key.settings, ...extra);
        if (action.confirm && method === "press") send({ event: "showOk", context });
    } catch (error) {
        log(`${key.kind}: ${error.message}`);
        send({ event: "showAlert", context });
    }
    /* Stream Deck may have changed the key's state itself: say it again. */
    delete key.shown.state;
    schedule();
}

async function informInspector() {
    if (!inspector) return;
    const { context, action } = inspector;
    const data = broadcaster.connected ? await lists(asker(), keys.get(context)?.settings || {}) : {};
    send({
        event: "sendToPropertyInspector",
        context,
        action,
        payload: { connected: broadcaster.connected, error: broadcaster.error, lists: data },
    });
}

/* A key pressed and released at once must still do both in that order. */
const queues = new Map();
function inOrder(context, task) {
    const next = (queues.get(context) || Promise.resolve()).then(task);
    queues.set(context, next);
    return next;
}

broadcaster.on("status", () => {
    for (const key of keys.values()) key.shown = {};
    schedule();
    informInspector();
});
broadcaster.on("event", schedule);
setInterval(() => {
    if (broadcaster.connected && keys.size) refreshAll();
}, POLL_MS);

deck.addEventListener("open", () => {
    send({ event: args.registerEvent, uuid: args.pluginUUID });
    send({ event: "getGlobalSettings", context: args.pluginUUID });
});
deck.addEventListener("close", () => process.exit(0));
deck.addEventListener("message", (message) => {
    const { event, action, context, payload = {} } = JSON.parse(String(message.data));
    const key = keys.get(context);
    switch (event) {
    case "didReceiveGlobalSettings":
        broadcaster.configure(payload.settings);
        broadcaster.want(keys.size > 0 || inspector !== null);
        break;
    case "willAppear":
        keys.set(context, {
            kind: action.slice(PREFIX.length),
            settings: payload.settings || {},
            controller: payload.controller,
            shown: {},
        });
        broadcaster.want(true);
        schedule();
        break;
    case "willDisappear":
        keys.delete(context);
        queues.delete(context);
        break;
    case "didReceiveSettings":
        if (!key) break;
        key.settings = payload.settings || {};
        key.shown = {};
        /* The title of a choice that was cleared goes with it. */
        send({ event: "setTitle", context, payload: {} });
        schedule();
        informInspector();
        break;
    case "keyDown":
        if (key) inOrder(context, () => act(context, key, "press",
            payload.isInMultiAction ? payload.userDesiredState : undefined));
        break;
    case "keyUp":
        if (key) inOrder(context, () => act(context, key, "release"));
        break;
    case "dialRotate":
        if (key) inOrder(context, () => act(context, key, "rotate", payload.ticks));
        break;
    case "dialDown":
    case "touchTap":
        if (key) inOrder(context, () => act(context, key, "dialPress"));
        break;
    case "propertyInspectorDidAppear":
        inspector = { context, action };
        broadcaster.want(true);
        /* Stream Deck 8 can lose what the page asks as it opens: answer
         * without being asked. */
        informInspector();
        break;
    case "propertyInspectorDidDisappear":
        if (inspector?.context === context) inspector = null;
        break;
    case "sendToPlugin":
        inspector = { context, action };
        informInspector();
        break;
    case "systemDidWakeUp":
        broadcaster.want(false);
        broadcaster.want(true);
        break;
    default:
        break;
    }
});

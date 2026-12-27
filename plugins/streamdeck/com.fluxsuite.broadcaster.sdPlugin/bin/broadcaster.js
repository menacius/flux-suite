"use strict";

/* The connection to Flux Broadcaster's remote control (the obs-websocket 5
 * protocol). It stays connected, or keeps trying, while it is wanted. */

const crypto = require("node:crypto");
const fs = require("node:fs");
const path = require("node:path");
const { EventEmitter } = require("node:events");

const RETRY_MS = 3000;
const REQUEST_TIMEOUT_MS = 5000;

const sha256 = (text) => crypto.createHash("sha256").update(text, "utf8").digest("base64");

/* What the Broadcaster on this computer saved: its port and password, so
 * that nothing has to be typed when both run here. */
function localSettings() {
    try {
        const file = path.join(process.env.APPDATA || "", "Flux Suite", "Flux Broadcaster", "settings.json");
        return JSON.parse(fs.readFileSync(file, "utf8").replace(/^\uFEFF/, ""));
    } catch {
        return {};
    }
}

function target(settings) {
    const host = String(settings.host || "").trim() || "127.0.0.1";
    const local = ["127.0.0.1", "localhost", "::1"].includes(host);
    const saved = local ? localSettings() : {};
    return {
        url: `ws://${host.includes(":") ? `[${host}]` : host}:${Number(settings.port) || saved.remotePort || 4455}`,
        password: String(settings.password || saved.remotePassword || ""),
    };
}

class Broadcaster extends EventEmitter {
    constructor() {
        super();
        this.settings = {};
        this.socket = null;
        this.connected = false;
        this.wanted = false;
        this.error = "";
        this.pending = new Map();
        this.nextId = 1;
        this.timer = null;
    }

    configure(settings) {
        const changed = JSON.stringify(settings || {}) !== JSON.stringify(this.settings);
        this.settings = settings || {};
        if (changed && this.wanted) {
            this.drop();
            this.open();
        }
    }

    want(on) {
        this.wanted = on;
        if (!on) {
            this.drop();
        } else if (!this.socket && !this.timer) {
            this.open();
        }
    }

    drop() {
        clearTimeout(this.timer);
        this.timer = null;
        const socket = this.socket;
        this.socket = null;
        if (socket) {
            try { socket.close(); } catch { /* it was not open yet */ }
        }
        this.lost("");
    }

    lost(error) {
        for (const request of this.pending.values()) {
            clearTimeout(request.timer);
            request.reject(new Error("Disconnected from Flux Broadcaster."));
        }
        this.pending.clear();
        const changed = this.connected || this.error !== error;
        this.connected = false;
        this.error = error;
        if (changed) this.emit("status");
    }

    open() {
        const { url, password } = target(this.settings);
        let socket;
        try {
            socket = new WebSocket(url, "obswebsocket.json");
        } catch (error) {
            this.lost(String(error.message || error));
            return;
        }
        this.socket = socket;
        socket.addEventListener("message", (event) => {
            if (this.socket === socket) this.receive(String(event.data), password);
        });
        socket.addEventListener("error", () => { /* "close" follows */ });
        socket.addEventListener("close", (event) => {
            if (this.socket !== socket) return;
            this.socket = null;
            this.lost(event.code === 4009 ? "The password is wrong."
                : "Flux Broadcaster is not running, or its remote control is off.");
            if (this.wanted) {
                this.timer = setTimeout(() => {
                    this.timer = null;
                    this.open();
                }, RETRY_MS);
            }
        });
    }

    send(op, d) {
        this.socket.send(JSON.stringify({ op, d }));
    }

    receive(text, password) {
        let message;
        try {
            message = JSON.parse(text);
        } catch {
            return;
        }
        const d = message.d || {};
        if (message.op === 0) {
            const identify = { rpcVersion: 1, eventSubscriptions: 2047 };
            if (d.authentication) {
                const { challenge, salt } = d.authentication;
                identify.authentication = sha256(sha256(password + salt) + challenge);
            }
            this.send(1, identify);
        } else if (message.op === 2) {
            this.connected = true;
            this.error = "";
            this.emit("status");
        } else if (message.op === 5) {
            this.emit("event", d.eventType, d.eventData || {});
        } else if (message.op === 7) {
            const request = this.pending.get(d.requestId);
            if (!request) return;
            this.pending.delete(d.requestId);
            clearTimeout(request.timer);
            if (d.requestStatus?.result) {
                request.resolve(d.responseData || {});
            } else {
                const error = new Error(d.requestStatus?.comment || `${d.requestType} failed.`);
                error.code = d.requestStatus?.code;
                request.reject(error);
            }
        }
    }

    request(requestType, requestData) {
        return new Promise((resolve, reject) => {
            if (!this.connected) {
                reject(new Error(this.error || "Not connected to Flux Broadcaster."));
                return;
            }
            const requestId = String(this.nextId++);
            const timer = setTimeout(() => {
                this.pending.delete(requestId);
                reject(new Error(`${requestType} got no answer.`));
            }, REQUEST_TIMEOUT_MS);
            this.pending.set(requestId, { resolve, reject, timer });
            this.send(6, { requestType, requestId, requestData });
        });
    }
}

module.exports = { Broadcaster };

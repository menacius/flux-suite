"""Tests the remote API (obs-websocket 5 protocol) against a running Flux Broadcaster.

usage: remote-api-test.py <port> <password>

Start the app with FLUX_BROADCASTER_REMOTE="<port>;<password>" and a scene
collection that has a media source and a record output (see the README's
testing notes). Standard library only: the WebSocket client is written here.
"""
import base64, hashlib, json, os, socket, struct, sys, time

PORT, PASSWORD = int(sys.argv[1]), sys.argv[2]
failures = 0


def check(what, ok, detail=""):
    global failures
    print(("PASS " if ok else "FAIL ") + what + (f"  ({detail})" if detail else ""))
    if not ok:
        failures += 1


class Client:
    def __init__(self, protocol="obswebsocket.json"):
        self.s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        request = (f"GET / HTTP/1.1\r\nHost: 127.0.0.1:{PORT}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                   f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n")
        if protocol:
            request += f"Sec-WebSocket-Protocol: {protocol}\r\n"
        self.s.sendall((request + "\r\n").encode())
        head = b""
        while b"\r\n\r\n" not in head:
            head += self.s.recv(1)
        self.head = head.decode()
        accept = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
        assert "101" in self.head.split("\r\n")[0], self.head
        assert accept in self.head, "bad Sec-WebSocket-Accept"
        self.buffer = b""
        self.events = []
        self.closed = None

    def frame(self, opcode, payload, fin=True):
        mask = os.urandom(4)
        header = bytes([(0x80 if fin else 0) | opcode])
        n = len(payload)
        if n < 126:
            header += bytes([0x80 | n])
        elif n < 65536:
            header += bytes([0x80 | 126]) + struct.pack(">H", n)
        else:
            header += bytes([0x80 | 127]) + struct.pack(">Q", n)
        self.s.sendall(header + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))

    def send(self, op, d):
        self.frame(1, json.dumps({"op": op, "d": d}).encode())

    def read_frame(self, timeout=5):
        self.s.settimeout(timeout)
        def need(n):
            while len(self.buffer) < n:
                chunk = self.s.recv(65536)
                if not chunk:
                    raise ConnectionError("closed")
                self.buffer += chunk
        need(2)
        b0, b1 = self.buffer[0], self.buffer[1]
        n, at = b1 & 0x7F, 2
        if n == 126:
            need(4); n = struct.unpack(">H", self.buffer[2:4])[0]; at = 4
        elif n == 127:
            need(10); n = struct.unpack(">Q", self.buffer[2:10])[0]; at = 10
        need(at + n)
        payload = self.buffer[at:at + n]
        self.buffer = self.buffer[at + n:]
        return b0 & 0x0F, payload

    def recv(self, timeout=5):
        """The next JSON message; events are kept aside unless asked for."""
        while True:
            opcode, payload = self.read_frame(timeout)
            if opcode == 8:
                self.closed = (struct.unpack(">H", payload[:2])[0] if len(payload) >= 2 else None, payload[2:].decode())
                return None
            if opcode == 1:
                return json.loads(payload)

    def wait(self, op, timeout=5):
        end = time.time() + timeout
        while time.time() < end:
            m = self.recv(max(0.05, end - time.time()))
            if m is None:
                return None
            if m["op"] == 5:
                self.events.append(m["d"])
                if op == 5:
                    return m
                continue
            if m["op"] == op:
                return m
        return None

    def request(self, rtype, data=None, rid=None):
        rid = rid or f"r{time.time_ns()}"
        d = {"requestType": rtype, "requestId": rid}
        if data is not None:
            d["requestData"] = data
        self.send(6, d)
        m = self.wait(7)
        assert m and m["d"]["requestId"] == rid, m
        return m["d"]

    def event(self, etype, timeout=3):
        end = time.time() + timeout
        while True:
            for e in self.events:
                if e["eventType"] == etype:
                    self.events.remove(e)
                    return e
            if time.time() >= end:
                return None
            try:
                self.wait(5, max(0.05, end - time.time()))
            except socket.timeout:
                return None

    def identify(self, password=PASSWORD, events=None):
        hello = self.wait(0)
        d = {"rpcVersion": 1}
        auth = hello["d"].get("authentication")
        if auth:
            secret = base64.b64encode(hashlib.sha256((password + auth["salt"]).encode()).digest()).decode()
            d["authentication"] = base64.b64encode(hashlib.sha256((secret + auth["challenge"]).encode()).digest()).decode()
        if events is not None:
            d["eventSubscriptions"] = events
        self.send(1, d)
        return hello, self.wait(2)


def ok(response):
    return response["requestStatus"]["result"]


# ---- transport and handshake ----
c = Client()
check("handshake names the JSON subprotocol", "Sec-WebSocket-Protocol: obswebsocket.json" in c.head)
hello, identified = c.identify()
check("Hello asks for authentication", "authentication" in hello["d"], json.dumps(hello["d"])[:120])
check("Identified, RPC 1", identified and identified["d"]["negotiatedRpcVersion"] == 1)

bad = Client(protocol=None)
bad.identify(password="wrong")
check("a wrong password closes with 4009", bad.closed and bad.closed[0] == 4009, str(bad.closed))

early = Client()
early.wait(0)
early.send(6, {"requestType": "GetVersion", "requestId": "x"})
early.recv()
check("a request before Identify closes with 4007", early.closed and early.closed[0] == 4007, str(early.closed))

c.frame(9, b"hi")
opcode, payload = c.read_frame()
check("ping gets a pong", opcode == 10 and payload == b"hi")

msg = json.dumps({"op": 6, "d": {"requestType": "GetVersion", "requestId": "frag"}}).encode()
c.frame(1, msg[:10], fin=False)
c.frame(0, msg[10:20], fin=False)
c.frame(0, msg[20:], fin=True)
m = c.wait(7)
check("a fragmented message arrives whole", m and m["d"]["requestId"] == "frag" and ok(m["d"]))
version = m["d"]["responseData"]
check("GetVersion lists its requests", "SetCurrentProgramScene" in version["availableRequests"],
      f'{len(version["availableRequests"])} requests')

big = c.request("BroadcastCustomEvent", {"eventData": {"blob": "x" * 200000}})
check("a 200 kB message (64-bit length)", ok(big))
check("CustomEvent comes back", c.event("CustomEvent") is not None)

# ---- requests ----
r = c.request("NoSuchRequest")
check("an unknown request is 204", r["requestStatus"]["code"] == 204)

scenes = c.request("GetSceneList")["responseData"]
check("GetSceneList", len(scenes["scenes"]) >= 1, scenes["currentProgramSceneName"])
r = c.request("CreateScene", {"sceneName": "Remote A"})
check("CreateScene", ok(r) and "sceneUuid" in r.get("responseData", {}))
check("SceneCreated event", c.event("SceneCreated") is not None)
r = c.request("CreateScene", {"sceneName": "Remote A"})
check("CreateScene with a taken name is 601", r["requestStatus"]["code"] == 601)

studio = c.request("GetStudioModeEnabled")["responseData"]["studioModeEnabled"]
if studio:
    c.request("SetStudioModeEnabled", {"studioModeEnabled": False})
    check("StudioModeStateChanged event", c.event("StudioModeStateChanged") is not None)
r = c.request("SetCurrentProgramScene", {"sceneName": "Remote A"})
e = c.event("CurrentProgramSceneChanged")
check("SetCurrentProgramScene + event", ok(r) and e and e["eventData"]["sceneName"] == "Remote A")
r = c.request("GetCurrentProgramScene")["responseData"]
check("GetCurrentProgramScene", r["sceneName"] == "Remote A" and r["currentProgramSceneName"] == "Remote A")
r = c.request("SetCurrentPreviewScene", {"sceneName": "Test"})
check("SetCurrentPreviewScene outside studio mode is 506", r["requestStatus"]["code"] == 506)
c.request("SetStudioModeEnabled", {"studioModeEnabled": True})
r = c.request("SetCurrentPreviewScene", {"sceneName": "Test"})
check("SetCurrentPreviewScene + event", ok(r) and c.event("CurrentPreviewSceneChanged") is not None)
c.request("SetCurrentSceneTransition", {"transitionName": "Cut"})
r = c.request("TriggerStudioModeTransition")
e = c.event("CurrentProgramSceneChanged")
check("TriggerStudioModeTransition (Cut)", ok(r) and e and e["eventData"]["sceneName"] == "Test")
c.request("SetCurrentSceneTransition", {"transitionName": "Fade"})
current = c.request("GetCurrentSceneTransition")["responseData"].get("transitionDuration") or 0
r = c.request("SetCurrentSceneTransitionDuration", {"transitionDuration": 500 if current == 450 else 450})
check("SetCurrentSceneTransitionDuration + event", ok(r) and c.event("CurrentSceneTransitionDurationChanged") is not None)
kinds = [t["transitionName"] for t in c.request("GetSceneTransitionList")["responseData"]["transitions"]]
check("GetSceneTransitionList", kinds[:2] == ["Cut", "Fade"], ", ".join(kinds))
c.request("SetCurrentSceneTransition", {"transitionName": "Cut"})
check("CurrentSceneTransitionChanged event", c.event("CurrentSceneTransitionChanged") is not None
      and c.request("GetCurrentSceneTransition")["responseData"]["transitionName"] == "Cut")
c.request("SetCurrentSceneTransition", {"transitionName": "Fade"})
c.event("SceneTransitionStarted", timeout=0.2), c.event("SceneTransitionEnded", timeout=0.2)
c.request("SetCurrentPreviewScene", {"sceneName": "Remote A"})
start = time.time()
c.request("TriggerStudioModeTransition")
started = c.event("SceneTransitionStarted")
ended = c.event("SceneTransitionEnded")
took = time.time() - start
check("SceneTransitionStarted, then Ended after its duration", started and ended and 0.35 < took < 1.0, f"{took * 1000:.0f} ms")
c.request("SetCurrentSceneTransition", {"transitionName": "Fade"})
c.request("SetStudioModeEnabled", {"studioModeEnabled": False})
r = c.request("SetSceneName", {"sceneName": "Remote A", "newSceneName": "Remote B"})
check("SetSceneName + event", ok(r) and c.event("SceneNameChanged") is not None)
r = c.request("RemoveScene", {"sceneName": "Remote B"})
check("RemoveScene + event", ok(r) and c.event("SceneRemoved") is not None)

items = c.request("GetSceneItemList", {"sceneName": "Test"})["responseData"]["sceneItems"]
check("GetSceneItemList", len(items) == 1, items[0]["sourceName"] if items else "")
item = items[0]["sceneItemId"]
r = c.request("GetSceneItemId", {"sceneName": "Test", "sourceName": items[0]["sourceName"]})
check("GetSceneItemId", ok(r) and r["responseData"]["sceneItemId"] == item)
r = c.request("SetSceneItemEnabled", {"sceneName": "Test", "sceneItemId": item, "sceneItemEnabled": False})
e = c.event("SceneItemEnableStateChanged")
check("SetSceneItemEnabled + event", ok(r) and e and e["eventData"]["sceneItemEnabled"] is False)
check("GetSceneItemEnabled", c.request("GetSceneItemEnabled", {"sceneName": "Test", "sceneItemId": item})["responseData"]["sceneItemEnabled"] is False)
c.request("SetSceneItemEnabled", {"sceneName": "Test", "sceneItemId": item, "sceneItemEnabled": True})
r = c.request("SetSceneItemEnabled", {"sceneName": "Test", "sceneItemId": 99999, "sceneItemEnabled": True})
check("an unknown scene item is 600", r["requestStatus"]["code"] == 600)

inputs = c.request("GetInputList")["responseData"]["inputs"]
media = next((i for i in inputs if i["inputKind"] == "media"), None)
check("GetInputList has the media source", media is not None, ", ".join(i["inputName"] for i in inputs))
name = media["inputName"]
r = c.request("SetInputMute", {"inputName": name, "inputMuted": True})
e = c.event("InputMuteStateChanged")
check("SetInputMute + event", ok(r) and e and e["eventData"]["inputMuted"] is True)
r = c.request("ToggleInputMute", {"inputUuid": media["inputUuid"]})
check("ToggleInputMute by UUID", ok(r) and r["responseData"]["inputMuted"] is False)
r = c.request("SetInputVolume", {"inputName": name, "inputVolumeDb": -6})
e = c.event("InputVolumeChanged")
v = c.request("GetInputVolume", {"inputName": name})["responseData"]
check("SetInputVolume + event", ok(r) and e and abs(v["inputVolumeDb"] + 6) < 1e-6 and abs(v["inputVolumeMul"] - 0.501187) < 1e-4, str(v))
c.request("SetInputVolume", {"inputName": name, "inputVolumeMul": 1.0})
r = c.request("SetInputAudioTracks", {"inputName": name, "inputAudioTracks": {"6": False}})
t = c.request("GetInputAudioTracks", {"inputName": name})["responseData"]["inputAudioTracks"]
check("SetInputAudioTracks", ok(r) and t["6"] is False and t["1"] is True, str(t))
c.request("SetInputAudioTracks", {"inputName": name, "inputAudioTracks": {"6": True}})
r = c.request("SetInputAudioSyncOffset", {"inputName": name, "inputAudioSyncOffset": 40})
check("SetInputAudioSyncOffset", ok(r) and c.request("GetInputAudioSyncOffset", {"inputName": name})["responseData"]["inputAudioSyncOffset"] == 40)
c.request("SetInputAudioSyncOffset", {"inputName": name, "inputAudioSyncOffset": 0})

r = c.request("SetInputAudioBalance", {"inputName": name, "inputAudioBalance": 0.25})
b = c.request("GetInputAudioBalance", {"inputName": name})["responseData"]["inputAudioBalance"]
check("SetInputAudioBalance", ok(r) and abs(b - 0.25) < 0.01, str(b))
c.request("SetInputAudioBalance", {"inputName": name, "inputAudioBalance": 0.5})

s = c.request("GetMediaInputStatus", {"inputName": name})["responseData"]
check("GetMediaInputStatus playing", s["mediaState"] == "OBS_MEDIA_STATE_PLAYING", str(s))
c.request("TriggerMediaInputAction", {"inputName": name, "mediaAction": "OBS_WEBSOCKET_MEDIA_INPUT_ACTION_PAUSE"})
time.sleep(0.3)
s = c.request("GetMediaInputStatus", {"inputName": name})["responseData"]
check("TriggerMediaInputAction pause", s["mediaState"] == "OBS_MEDIA_STATE_PAUSED", str(s))
c.request("SetMediaInputCursor", {"inputName": name, "mediaCursor": 2000})
c.request("TriggerMediaInputAction", {"inputName": name, "mediaAction": "OBS_WEBSOCKET_MEDIA_INPUT_ACTION_PLAY"})
time.sleep(0.5)
s = c.request("GetMediaInputStatus", {"inputName": name})["responseData"]
check("SetMediaInputCursor and play", s["mediaState"] == "OBS_MEDIA_STATE_PLAYING" and 2000 <= s["mediaCursor"] < 4000, str(s))

# ---- cameras of virtual sets ----
cams = c.request("FluxGetCameraList")["responseData"]
movers = [x for x in cams["cameras"] if x["cameraLength"] > 0]
movers = [x for x in movers if x["inputUuid"] == movers[0]["inputUuid"]]
if len(movers) >= 2:
    def camera(which):
        return next(x for x in c.request("FluxGetCameraList")["responseData"]["cameras"]
                    if (x["inputUuid"], x["cameraId"]) == (which["inputUuid"], which["cameraId"]))
    ref = [{"inputUuid": x["inputUuid"], "cameraId": x["cameraId"]} for x in movers[:2]]
    for i in (0, 1):
        c.request("FluxControlCamera", {**ref[i], "cameraAction": "reset"})
    c.event("FluxCameraStateChanged", timeout=0.5)
    c.events = []
    r = c.request("FluxAdjustCamera", {**ref[0], "cameraMode": "loop", "cameraSpeed": 200})
    r2 = c.request("FluxControlCamera", {**ref[0], "cameraAction": "restart"})
    e = c.event("FluxCameraStateChanged")
    check("FluxControlCamera plays a camera + event", ok(r) and ok(r2) and e and e["eventData"]["cameraId"] == ref[0]["cameraId"])
    c.request("FluxControlCamera", {**ref[1], "cameraAction": "end"})
    c.request("FluxControlCamera", {**ref[1], "cameraAction": "reverse"})
    time.sleep(1.0)
    one, two = camera(movers[0]), camera(movers[1])
    check("two cameras of a set at once, one in reverse",
          one["cameraPlaying"] and not one["cameraBackwards"] and two["cameraPlaying"] and two["cameraBackwards"],
          f'{one["cameraPosition"]:.2f} s of {one["cameraLength"]}, {two["cameraPosition"]:.2f} s of {two["cameraLength"]}')
    check("double speed", 1.7 < one["cameraPosition"] < 3.0, f'{one["cameraPosition"]:.2f}')
    r = c.request("FluxControlCamera", {**ref[0], "cameraAction": "pause"})
    held = camera(movers[0])["cameraPosition"]
    time.sleep(0.4)
    check("a paused camera stays", abs(camera(movers[0])["cameraPosition"] - held) < 1e-6)
    r = c.request("FluxAdjustCamera", {**ref[1], "cameraAdjust": {"blur": 0, "right": 0.5}, "cameraAdjustBy": {"up": 0.25}})
    a = camera(movers[1])["cameraAdjust"]
    check("FluxAdjustCamera", ok(r) and a["blur"] == 0 and abs(a["right"] - 0.5) < 1e-6 and abs(a["up"] - 0.25) < 1e-6
          and camera(movers[0])["cameraAdjust"]["blur"] == 100, str(a))
    r = c.request("FluxAdjustCamera", {**ref[1], "cameraAdjust": {"nose": 1}})
    check("an unknown field is refused", r["requestStatus"]["code"] == 400)
    c.request("FluxAdjustCamera", {**ref[1], "cameraAdjustReset": True})
    check("cameraAdjustReset", camera(movers[1])["cameraAdjust"]["blur"] == 100)
    c.request("SetStudioModeEnabled", {"studioModeEnabled": False})
    r = c.request("FluxSelectCamera", ref[1])
    check("FluxSelectCamera", ok(r) and camera(movers[1])["cameraSelected"] and not camera(movers[0])["cameraSelected"])
    holds = [s["sceneName"] for s in c.request("GetSceneList")["responseData"]["scenes"]
             if any(i["sourceName"] == movers[0]["inputName"] for i in
                    c.request("GetSceneItemList", {"sceneName": s["sceneName"]})["responseData"]["sceneItems"])]
    if holds:
        c.request("SetStudioModeEnabled", {"studioModeEnabled": True})
        c.request("SetCurrentProgramScene", {"sceneName": holds[0]})
        time.sleep(1)
        r = c.request("FluxSelectCamera", ref[0])
        one, two = camera(movers[0]), camera(movers[1])
        check("studio mode: a camera goes to the preview",
              ok(r) and one["cameraPreviewed"] and one["inPreview"] and not one["inProgram"] and not one["cameraSelected"]
              and two["inProgram"] and two["cameraSelected"])
        c.request("TriggerStudioModeTransition")
        time.sleep(2)
        one, two = camera(movers[0]), camera(movers[1])
        check("and with the transition to the program", one["inProgram"] and one["cameraSelected"] and not two["inProgram"])
        check("the camera that left is in the preview", two["cameraPreviewed"] and two["inPreview"])
        r = c.request("FluxSelectCamera", {**ref[1], "cameraTarget": "program"})
        time.sleep(1)
        check("cameraTarget program", ok(r) and camera(movers[1])["inProgram"])
        c.request("SetStudioModeEnabled", {"studioModeEnabled": False})
        r = c.request("FluxSelectCamera", {**ref[0], "cameraTarget": "preview"})
        check("cameraTarget preview needs studio mode", r["requestStatus"]["code"] == 506)
    for i in (0, 1):
        c.request("FluxControlCamera", {**ref[i], "cameraAction": "reset"})
    c.request("FluxAdjustCamera", {**ref[0], "cameraMode": "once", "cameraSpeed": 100})
else:
    print("SKIP cameras: the collection has no virtual set")

# ---- batch ----
start = time.time()
c.send(8, {"requestId": "b1", "executionType": 0, "requests": [
    {"requestType": "GetVersion", "requestId": "one"},
    {"requestType": "Sleep", "requestData": {"sleepMillis": 300}},
    {"requestType": "GetStudioModeEnabled", "requestId": "two"}]})
b = c.wait(9)
took = time.time() - start
check("batch with Sleep 300 ms", b and len(b["d"]["results"]) == 3 and all(x["requestStatus"]["result"] for x in b["d"]["results"])
      and 0.28 < took < 1.0, f"{took * 1000:.0f} ms")
c.send(8, {"requestId": "b2", "haltOnFailure": True, "requests": [
    {"requestType": "NoSuchRequest"}, {"requestType": "GetVersion"}]})
b = c.wait(9)
check("haltOnFailure stops the batch", b and len(b["d"]["results"]) == 1)

# ---- outputs ----
r = c.request("StopRecord")
check("StopRecord when not recording is 501", r["requestStatus"]["code"] == 501)
r = c.request("StartRecord")
e = c.event("RecordStateChanged")
check("StartRecord + event", ok(r) and e and e["eventData"]["outputActive"] is True, r["requestStatus"].get("comment", ""))
time.sleep(2.5)
s = c.request("GetRecordStatus")["responseData"]
check("GetRecordStatus", s["outputActive"] and s["outputDuration"] > 1500 and s["outputBytes"] > 0, str(s))
outs = c.request("GetOutputList")["responseData"]["outputs"]
check("GetOutputList", len(outs) >= 1 and any(o["outputActive"] for o in outs))
r = c.request("StopRecord")
e = c.event("RecordStateChanged")
check("StopRecord + event", ok(r) and e and e["eventData"]["outputActive"] is False)
stats = c.request("GetStats")["responseData"]
check("GetStats", stats["activeFps"] > 0 and stats["memoryUsage"] > 0, f'{stats["activeFps"]:.1f} fps, {stats["memoryUsage"]:.0f} MB')

# ---- meters ----
m = Client()
m.identify(events=(1 << 16))
e = m.event("InputVolumeMeters", timeout=2)
check("InputVolumeMeters (bit 16)", e is not None and len(e["eventData"]["inputs"]) >= 1)

print("ALL PASSED" if failures == 0 else f"{failures} FAILED")
sys.exit(1 if failures else 0)

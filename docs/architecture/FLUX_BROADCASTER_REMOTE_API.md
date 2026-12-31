# Flux Broadcaster remote control API

Flux Broadcaster speaks the **obs-websocket 5** protocol (RPC version 1). Tools
written for OBS can drive it without changes: Elgato Stream Deck, Bitfocus
Companion, Touch Portal, and libraries such as `obs-websocket-js` and
`obsws-python`. This page lists what is supported and where it differs from OBS.

## Turning it on

Settings → Remote control:

| Setting | Default | Notes |
| --- | --- | --- |
| Enable | off | The server listens on every network interface while it is on. |
| Port | 4455 | The same default as OBS. |
| Authentication | on | A random password is made on first use. Show, Copy and New are next to it. |

The page shows the addresses to connect to (`ws://<address>:<port>`) and how
many clients are connected. For tests, `FLUX_BROADCASTER_REMOTE="port;password"`
starts the server with that port and password (an empty password turns
authentication off) and overrides the settings.

## Protocol

- WebSocket (RFC 6455) with the subprotocol `obswebsocket.json`. Only JSON is
  supported: MessagePack (`obswebsocket.msgpack`) is not offered.
- Ops: Hello (0), Identify (1), Identified (2), Reidentify (3), Event (5),
  Request (6), RequestResponse (7), RequestBatch (8), RequestBatchResponse (9).
- Authentication is the obs-websocket scheme:
  `base64(sha256(base64(sha256(password + salt)) + challenge))`.
- `eventSubscriptions` works as in OBS: the default is every non-high-volume
  category; `InputVolumeMeters` (bit 16) has to be asked for.
- Request batches support `haltOnFailure` and execution types 0 (serial
  realtime, `Sleep` with `sleepMillis`) and 1 (serial frame, `Sleep` with
  `sleepFrames`). Type 2 (parallel) is accepted but runs the requests in
  order, and `Sleep` in it returns 206.
- Messages are limited to 16 MiB. Close codes are the obs-websocket ones
  (4009 authentication failed, 4006 unknown op code, 4007 not identified, and
  so on).
- `GetVersion` returns `obsWebSocketVersion` `5.5.0`, the list of available
  requests, `application: "Flux Broadcaster"` and `fluxBroadcasterVersion`.

## Names and identifiers

| OBS concept | In Flux Broadcaster |
| --- | --- |
| Scene | A scene of the current collection. `sceneUuid` is a stable UUID (version 5) made from the scene's id. |
| Input | A source. `inputUuid` comes from the source's id, so it survives restarts and renames. |
| Scene item | A layer. `sceneItemId` is the layer's id. |
| Output | An output from the Outputs dock. `outputName` accepts its name or its id. |
| Transition | `Cut`, `Fade`, `Fade to Black`, `Wipe` and `Slide`; all but `Cut` share one duration. |
| Scene collection, profile | The same as in OBS. Switching is refused while an output is running. |

Inputs can be named by `inputName` or `inputUuid`, scenes by `sceneName` or
`sceneUuid`, as in OBS.

## Requests

**General:** GetVersion, GetStats, BroadcastCustomEvent, GetHotkeyList, Sleep,
CallVendorRequest.

**Config:** GetSceneCollectionList, SetCurrentSceneCollection, GetProfileList,
SetCurrentProfile, GetVideoSettings.

**Scenes:** GetSceneList, GetCurrentProgramScene, SetCurrentProgramScene,
GetCurrentPreviewScene, SetCurrentPreviewScene, CreateScene, RemoveScene,
SetSceneName.

**Inputs:** GetInputList, GetInputKindList, GetSpecialInputs, SetInputName,
GetInputMute, SetInputMute, ToggleInputMute, GetInputVolume, SetInputVolume,
GetInputAudioBalance, SetInputAudioBalance (0 left, 0.5 centre, 1 right),
GetInputAudioSyncOffset, SetInputAudioSyncOffset, GetInputAudioMonitorType,
SetInputAudioMonitorType, GetInputAudioTracks, SetInputAudioTracks.

**Transitions:** GetTransitionKindList, GetSceneTransitionList,
GetCurrentSceneTransition, SetCurrentSceneTransition,
SetCurrentSceneTransitionDuration, TriggerStudioModeTransition.

**Scene items:** GetSceneItemList, GetSceneItemId, GetSceneItemEnabled,
SetSceneItemEnabled, GetSceneItemLocked, SetSceneItemLocked, GetSceneItemIndex.

**Filters:** GetSourceFilterList, SetSourceFilterEnabled (`sourceName` is a scene or an input;
an input lists its video and audio filters together).

**Outputs:** GetOutputList, GetOutputStatus, StartOutput, StopOutput,
ToggleOutput.

**Stream:** GetStreamStatus, StartStream, StopStream, ToggleStream.

**Record:** GetRecordStatus, StartRecord, StopRecord, ToggleRecord,
PauseRecord, ResumeRecord, ToggleRecordPause.

**Virtual camera:** GetVirtualCamStatus, StartVirtualCam, StopVirtualCam,
ToggleVirtualCam.

**Replay buffer:** GetReplayBufferStatus, StartReplayBuffer, StopReplayBuffer,
ToggleReplayBuffer, SaveReplayBuffer, GetLastReplayBufferReplay.

**Media inputs:** GetMediaInputStatus, SetMediaInputCursor,
OffsetMediaInputCursor, TriggerMediaInputAction, FluxSelectMediaInputItem
(`mediaItemIndex`, from 0: an item of a playlist or slideshow).
`GetMediaInputStatus` also returns `mediaItemIndex` and `mediaItemCount`.

**UI:** GetStudioModeEnabled, SetStudioModeEnabled.

An unknown request returns 204, as in OBS.

### Differences from OBS

- **Several outputs of a kind.** Flux Broadcaster can have many stream,
  record and replay outputs. `StartStream`, `StopStream`, `StartRecord` and
  the others act on *every* output of that kind. The `Get…Status` requests
  report them together: active if any is active, the longest duration and the
  sum of bytes and frames. `StartOutput` and the other output requests act on
  one output.
- **Input kinds** are Flux Broadcaster's: `display`, `window`, `game_capture`,
  `camera`,
  `image`, `color`, `title`, `audio_input`, `audio_output`, `audio_app`,
  `media`, `ndi`, `browser`, `whip`, `plugin`.
- **Special inputs** are the global audio sources (Settings → Audio):
  `desktop1`/`desktop2` are audio output captures, `mic1`…`mic4` audio inputs.
- **Audio tracks** are 1–6 (OBS has 6 as well). Audio requests on a source
  without sound return 604 (invalid resource state).
- **Stats:** `cpuUsage` is 0 (not measured). `renderTotalFrames` and
  `renderSkippedFrames` come from the engine, `outputTotalFrames` and
  `outputSkippedFrames` from every output together.
- `averageFrameRenderTime` of `GetStats` is the GPU's time per frame, the
  Graphics renderer's included.
- **Filters:** only listing them and turning them on and off. Creating,
  removing, renaming, reordering and changing their settings is not
  implemented.
- `GetHotkeyList` returns an empty list.
- Not implemented: input settings and properties (`GetInputSettings` and so
  on), scene item transforms, screenshots, projectors, and any request not
  listed above. They return 204.

### Flux Broadcaster requests

| Request | Request fields | Response |
| --- | --- | --- |
| `FluxGetTitleList` | none | `titles`: for each Flux Motion title source, `inputName`, `inputUuid`, `active` (cued), `inProgram`, `status`. |
| `FluxCueTitle` | `inputName` or `inputUuid`; optional `row` (number) | Cues the title, or a row of its live text. |
| `FluxUncueTitle` | `inputName` or `inputUuid` | Plays the title's outro. |
| `FluxGetCameraList` | optional `inputName` or `inputUuid` | `cameras` of the virtual sets and 3D graphics (below), and `cameraAdjustFields`: `id`, `label`, `unit`, `from`, `to`, `base`, `step` of what can be adjusted. |
| `FluxSelectCamera` | input, camera; optional `cameraTarget` (`preview`, `program`), or `sceneName` or `sceneUuid` | The camera the input is shown through, everywhere or in that scene only. Without a scene, where the scene shown has a camera of its own for the input, it is that one that changes. In studio mode it goes to the preview, and to the program with the next `TriggerStudioModeTransition`, unless `cameraTarget` is `program`. Without a camera: the graphic's own timeline, or (with a scene) the input's camera. |
| `FluxShowSceneCamera` | `sceneName` or `sceneUuid`, input, camera; optional `cameraTarget` (`preview`, `program`) | The scene and the camera of a set in it, together: into the preview in studio mode (unless `cameraTarget` is `program`), else to the program with its transition. The scene that leaves keeps its camera until it is gone. 600 when the scene does not show the input. |
| `FluxControlCamera` | input, camera, `cameraAction`; `cameraPosition` (seconds) for `seek` | Plays that camera's move, whichever camera is on air. Actions: `play` (on from where it is held), `forward`, `reverse`, `turn`, `restart`, `pause`, `toggle`, `end`, `reset`, `seek`. |
| `FluxAdjustCamera` | input, camera, and any of `cameraMode` (`still`, `once`, `loop`, `bounce`), `cameraReverse`, `cameraSpeed` (percent), `cameraAutoStart`, `cameraAdjust` ({field: value}), `cameraAdjustBy` ({field: change}), `cameraAdjustReset` | Its settings. Values are kept within the field's range. |

A source that is not a Flux Motion title returns 604.

A camera is named by `cameraName` or `cameraId`, together with its input;
without either, a request means the camera the input is on. A camera object
has `inputName`, `inputUuid`, `cameraName`, `cameraId`, `cameraLength`
(seconds of its move; 0: it stands still), `cameraPosition`, `cameraSelected`
(the input is on it), `cameraPreviewed` (the one it goes to the program with
at the next transition; the same without another chosen), `inProgram`, `inPreview`, `cameraPlaying`,
`cameraBackwards`, `cameraEnded`, `cameraMode`, `cameraReverse`,
`cameraSpeed`, `cameraAutoStart` and `cameraAdjust` with the fields `right`,
`up`, `forward` (metres), `pan`, `tilt` (degrees), `zoom`, `blur` (the depth
of field, percent of the camera's own) and `focus` (metres). An input without
cameras, or a camera without a move, returns 604; an unknown camera 600.

### Vendor requests (plugins)

`CallVendorRequest` passes `requestType` and `requestData` to the plugin that
registered `vendorName` (see the
[plugin SDK](../../apps/flux-broadcaster/sdk/README.md)). The response has
`vendorName`, `requestType` and the plugin's `responseData`. An unknown
vendor returns 600 (resource not found), and a request the plugin refuses
returns 702 with the plugin's comment.

## Events

| Category (bit) | Events |
| --- | --- |
| General (1) | ExitStarted, CustomEvent |
| Scenes (4) | SceneCreated, SceneRemoved, SceneNameChanged, SceneListChanged, CurrentProgramSceneChanged, CurrentPreviewSceneChanged |
| Inputs (8) | InputMuteStateChanged, InputVolumeChanged, FluxCameraStateChanged (a camera object: it started, stopped, was adjusted, or came on or off air) |
| Transitions (16) | CurrentSceneTransitionChanged, CurrentSceneTransitionDurationChanged, SceneTransitionStarted, SceneTransitionEnded |
| Outputs (64) | StreamStateChanged, RecordStateChanged, VirtualcamStateChanged, ReplayBufferStateChanged, ReplayBufferSaved |
| Scene items (128) | SceneItemEnableStateChanged, SceneItemLockStateChanged |
| UI (1024) | StudioModeStateChanged |
| Vendors (512) | VendorEvent, sent by plugins |
| InputVolumeMeters (65536) | Peak and magnitude per channel of every source with sound, about 20 times a second |

Events are found by comparing the app's state each time it changes, so a
change made in the app and one made through the API look the same to a client.
Stream, record and replay state events use the obs-websocket output states
(`OBS_WEBSOCKET_OUTPUT_STARTED`, `…_STOPPED`, and so on).

## Testing

`apps/flux-broadcaster/tests/remote-api-test.py` (Python standard library
only) connects, authenticates and checks requests, virtual set cameras (when
the collection has one), a batch with
`Sleep`, events, errors and authentication failure.

```
"Flux Broadcaster.exe"   (with FLUX_BROADCASTER_REMOTE="4466;secret123")
python apps/flux-broadcaster/tests/remote-api-test.py 4466 secret123
```

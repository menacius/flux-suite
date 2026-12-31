# Flux Broadcaster developer guide

How to extend and control Flux Broadcaster. Written for plugin API version 1,
as of Flux Broadcaster 0.9.0.

There are two interfaces. Choose by where your code runs:

| You want to | Use | Runs |
| --- | --- | --- |
| Add filters, sources, docks, settings pages, hotkeys or automations; capture video and audio | [Plugin SDK](#part-1-plugin-sdk) | Inside Flux Broadcaster, as a DLL |
| Switch scenes, start outputs, mute inputs, cue graphics from another program or device | [Remote control API](#part-2-remote-control-api) | Anywhere on the network |

A third, small one is the [custom shader filter](#part-3-custom-shader-filter):
a video effect in one HLSL file, with nothing to compile.

---

# Part 1: Plugin SDK

A plugin is a 64-bit Windows DLL with a plain C interface, so it can be written
in C, C++, Rust or anything else that exports C functions. The whole interface
is one header, [include/flux-broadcaster-plugin.h](include/flux-broadcaster-plugin.h).
[examples/example-plugin.c](examples/example-plugin.c) is a complete plugin with
an audio filter, a source, remote requests and Scene Automations.

## 1.1 Your first plugin

This is a complete audio filter with one setting:

```c
#include "flux-broadcaster-plugin.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const FluxParam params[] = {
    /* key, label, min, max, step, default, unit */
    {"gain", "Gain", -30.0, 30.0, 0.5, 0.0, "dB"},
};

typedef struct { float factor; } Gain;

static void *gain_create(void *plugin_data, const double *values)
{
    Gain *g = (Gain *)malloc(sizeof(Gain));
    (void)plugin_data;
    if (g)
        g->factor = (float)pow(10.0, values[0] / 20.0);
    return g;
}

static void gain_destroy(void *instance)
{
    free(instance);
}

static void gain_process(void *instance, float *samples, uint32_t frames)
{
    const float factor = ((Gain *)instance)->factor;
    uint32_t i;
    for (i = 0; i < frames * 2; ++i) /* interleaved stereo */
        samples[i] *= factor;
}

FLUX_PLUGIN_EXPORT int flux_plugin_load(const FluxHost *host, void **plugin_data)
{
    FluxAudioFilterInfo info;
    if (host->api_version < FLUX_PLUGIN_API_VERSION)
        return 0;
    *plugin_data = NULL;

    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    info.id = "com.example.gain";
    info.label = "Example gain";
    info.params = params;
    info.param_count = 1;
    info.create = gain_create;
    info.destroy = gain_destroy;
    info.process = gain_process;
    if (!host->register_audio_filter(host, &info))
        return 0;

    host->log(host, FLUX_LOG_INFO, "Gain ready");
    return FLUX_PLUGIN_API_VERSION;
}

FLUX_PLUGIN_EXPORT void flux_plugin_unload(void *plugin_data)
{
    (void)plugin_data;
}
```

## 1.2 Build

From a Visual Studio x64 Native Tools command prompt, in the `sdk` folder:

```bat
cl /LD /O2 /I include my-plugin.c /Fe:my-plugin.dll
```

Or with CMake:

```cmake
cmake_minimum_required(VERSION 3.24)
project(my-plugin LANGUAGES C)
add_library(my-plugin MODULE my-plugin.c)
target_include_directories(my-plugin PRIVATE path/to/sdk/include)
```

## 1.3 Install and debug

1. Open **Settings → Plugins → Open the plugins folder** and copy the DLL there.
   The `plugins` folder next to `Flux Broadcaster.exe` works too.
2. Restart Flux Broadcaster.
3. The Plugins page lists what loaded and what each plugin offers. If a plugin
   did not load, the page says why.

Things to know:

- The file name without `.dll` is the plugin's name. Two plugins cannot have the
  same one.
- DLLs that your plugin depends on can sit beside it.
- `host->log` writes to the Plugins page and to
  `%TEMP%\flux-broadcaster-plugins.log`.
- A plugin the user turns off is not loaded at all from the next start.

## 1.4 Lifecycle and rules

The DLL exports two functions:

```c
int  flux_plugin_load(const FluxHost *host, void **plugin_data);
void flux_plugin_unload(void *plugin_data);
```

- In `flux_plugin_load`, register everything, keep the `host` pointer (valid
  until unload) and return `FLUX_PLUGIN_API_VERSION`. Any other value refuses the
  load and removes what was registered.
- Whatever you store in `*plugin_data` comes back to the callbacks.
- Plugins load before the scene collection and stay loaded until the program
  ends.
- Set the `size` field of every structure to `sizeof` that structure.
- Strings are UTF-8. Ids, labels and parameter tables must stay valid until
  unload.
- Use stable, reverse-domain ids (`com.example.tremolo`). They are saved in
  scene collections.
- Never let a C++ exception cross the interface.
- `register_*` functions return 1 on success and 0 if the id is taken or the
  structure is not valid.

Data formats: audio is 48 kHz stereo interleaved 32-bit float. Pictures are
8-bit BGRA (straight alpha), BGRX or NV12 (BT.709 limited range). Times are in
seconds on the media clock, `host->now(host)`.

## 1.5 Compatibility

New host functions are added at the end of `FluxHost`. Before using one added
after version 1 of the structure, check that the application has it:

```c
#include <stddef.h>

#define HOST_HAS(host, member) \
    ((host)->size >= offsetof(FluxHost, member) + sizeof (host)->member)

if (HOST_HAS(host, register_action))
    host->register_action(host, &action);
```

| Added in | Members |
| --- | --- |
| 0.8.71 | `register_dock`, `capture_start`, `capture_stop`, `list`, `add_source`, `register_settings_page`, `show_settings_page`, `FluxSourceInfo.create_with_settings` |
| 0.8.72 | `set_dock_badge` |
| 0.8.73 | `language` |
| 0.8.76 | `register_video_filter` |
| 0.8.80 | `describe_plugin`, `list_actions`, `run_action`, `list_states`, `state`, `register_automation`, `automation_changed`, `collection`, `data_folder`, `FluxSettingsPageInfo.qml_url` |
| 0.8.90 | `register_action` |

## 1.6 When each function may be called

| Where | Functions |
| --- | --- |
| Only during `flux_plugin_load` | every `register_*`, `describe_plugin`, `language` (ask once here) |
| Interface thread, after the interface is up | `capture_start`, `capture_stop`, `list`, `add_source`, `show_settings_page`, `set_dock_badge`, `list_actions`, `run_action`, `list_states`, `state`, `automation_changed`, `collection`, `data_folder` |
| Any thread | `push_video`, `push_audio` |

## 1.7 Audio filters

Fill a `FluxAudioFilterInfo` and call `register_audio_filter`. The filter
appears in a source's Filters page next to the built-in ones.

- `params` become number fields. `create` receives one value per parameter, in
  the same order, already kept within `min` and `max`.
- `create` may be called on any thread. Return `NULL` on failure.
- `process` works in place on the audio thread. It must not block.

## 1.8 Sources

Fill a `FluxSourceInfo` and call `register_source`. The source appears in Add
Source.

- `create` receives a `FluxSourceHandle`. Push pictures and sound to it from a
  thread of your own.
- `destroy` **must stop pushing before it returns**.
- Set `has_audio = 1` to get a mixer channel.
- Use `create_with_settings` instead of `create` if you need text settings, such
  as an address or a user name.

```c
FluxVideoFrame f;
memset(&f, 0, sizeof f);
f.size = sizeof f;
f.format = FLUX_PIXEL_BGRA;
f.width = width;
f.height = height;
f.planes[0] = pixels;
f.strides[0] = width * 4;      /* bytes per row */
f.time = -1;                   /* show as soon as possible */
host->push_video(source, &f);  /* the frame is copied */

host->push_audio(source, samples, frames, -1); /* -1: follow the previous block */
host->set_status(source, "Connected");
```

Pictures can be up to 8192 × 8192. NV12 needs an even width and height.

`add_source` puts one of your own source kinds in the current scene (the preview
in studio mode). A source with the same kind and settings is used again.

```c
FluxSetting settings[] = {{"url", "rtsp://camera.local/live"}};
host->add_source(host, "com.example.camera", "Camera", settings, 1);
```

## 1.9 Video filters

A video filter hides parts of a picture. The plugin decides **where**, the
application draws **what**, so no GPU code is needed. It works on sources,
scenes and groups.

| Callback | Purpose |
| --- | --- |
| `create`, `destroy`, `set` | Instance and its settings |
| `wants_picture` | Longer side, in pixels, of the picture you want now; 0 for none |
| `picture` | A small BGRA copy, one or two frames late |
| `regions` | Up to `FLUX_MAX_REGIONS` rectangles in 0..1 coordinates, each pixelated or blurred |
| `pick` (optional) | The user clicked a region |
| `status` (optional) | A short text for the Filters page |

None of these may block. Do slow work, such as running a model, on your own
thread, and give the regions some margin because the picture arrives late.

Flags:

- `FLUX_VIDEO_FILTER_PICKABLE`: the Filters page shows the regions to click.
- `FLUX_VIDEO_FILTER_PRIVATE`: the filter protects something private. If the
  plugin is later missing, the whole picture is pixelated.

## 1.10 Plugin identity

`describe_plugin` sets the name, icon, version, author and description shown in
Settings → Plugins and in Add Source. The icon is one of the application's icon
names or the `qrc:/...` path of an SVG. It is drawn in the theme's colours, so
only its shape counts. A plugin without Qt can put `<dll name>.svg` beside the
DLL.

## 1.11 Settings pages

The plugin lists fields and the application draws them:

```c
static void describe(void *data, void *page,
                     void (*add)(void *page, const FluxField *field))
{
    FluxField f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.type = FLUX_FIELD_TEXT;
    f.key = "server";
    f.label = "Server";
    f.value = "example.org";
    add(page, &f);
}

static void change(void *data, const char *key, const char *value)
{
    /* save it; a pressed button arrives with value "" */
}

FluxSettingsPageInfo page;
memset(&page, 0, sizeof page);
page.size = sizeof page;
page.id = "example";
page.title = "Example";
page.describe = describe;
page.change = change;
host->register_settings_page(host, &page);
```

Field types: heading, note, text, password, choice, toggle (`"0"` or `"1"`) and
button. `describe` is called again while the page shows, so keep it cheap.
**Never return a stored password as a field's value.**

Save your data in the folder that `data_folder` returns.

## 1.12 Docks and QML pages

A dock, or a settings page set through `qml_url`, is drawn by your own QML.
This needs C++ and **the same Qt version as the application** (Qt 6.8.3, MSVC
2022 x64 for this release).

```c
static void *backend(void *data) { return static_cast<QObject *>(data); }

FluxDockInfo dock{};
dock.size = sizeof dock;
dock.id = "panel";
dock.title = "My panel";
dock.qml_url = "qrc:/my-plugin/Dock.qml";
dock.backend = backend;   // the same QObject every time, owned by the plugin
host->register_dock(host, &dock);
```

```qml
import QtQuick

Item {
    property var backend: null                // the plugin's QObject
    property Component titleButtons: null     // optional, for the dock's title bar
}
```

The QML may `import Flux.Broadcaster` to use the application's theme and
controls. That module is not a stable interface.

`set_dock_badge` puts a coloured dot on the dock's tab:

```c
host->set_dock_badge(host, "panel", FLUX_BADGE_LIVE, FLUX_BADGE_NONE);
```

## 1.13 Translation

`language` returns `"en"` or `"el"`. It does not change until the application
closes. Ask once in `flux_plugin_load`, before registering anything with a
title. A Qt plugin installs a `QTranslator` there.

## 1.14 Hotkeys

`register_action` adds a command of your own to Settings → Hotkeys, under the
plugin's name. Control surfaces get it from `list_actions` too.

```c
static void run(void *data, const char *id, int pressed) { /* 1 down, 0 up */ }

FluxActionInfo a;
memset(&a, 0, sizeof a);
a.size = sizeof a;
a.id = "next";
a.label = "Next item";
a.default_keys = "PgDown"; /* or NULL; active while the main window is */
a.run = run;
a.holds = 0;               /* 1: also call run when the key is let go */
host->register_action(host, &a);
```

## 1.15 Actions and states

For control surfaces and anything that drives the application.

`list_actions` returns everything Settings → Hotkeys lists, and `run_action`
runs one by id. Always send the press and the release:

```c
host->run_action(host, "record", 1);
host->run_action(host, "record", 0);
```

`list_states` and `state` tell what is true now. `state` returns 1, 0, or -1
when there is no such state. It is cheap enough to poll the few states you show,
about ten times a second. `FluxAction.state` names the state that belongs to an
action, for a light on a button.

Common ids (the lists are the authority; `<x>` stands for an internal number or
id):

| Action | State | Meaning |
| --- | --- | --- |
| `live` | `live` | Go Live / end |
| `record` | `recording` | Start / stop recording |
| `replayToggle`, `replay` | `replay` | Run / save the replay buffers |
| `studio` | `studio` | Studio mode |
| `cut`, `fade`, `fadeToBlack` | `transitioning`, `black` | Transitions |
| `scene.<id>.switch` | `scene.<id>.program`, `scene.<id>.preview` | A scene |
| `audio.<source>.toggle`, `.talk`, `.cough` | `audio.<source>.muted` | Mute, push-to-talk, push-to-mute |
| `output.<id>.toggle` | `output.<id>` | One output |
| `media.<source>.toggle` | `media.<source>.playing` | Media |
| `title.<id>.cue` | `graphic.<id>` | A graphic |
| `macro.<id>.run` | `macro.<id>` | A Scene Automation |
| `plugin:<dll name>/<id>` | | A plugin's own command |

Ids that contain a scene, source or macro belong to one scene collection. Get
its name with `collection` and save your bindings per collection.

## 1.16 Scene Automations

`register_automation` adds a type of condition or action to Scene Automations.

- `describe` (required) lists its fields. Text, choice, toggle, number, colour
  and note fields are available.
- A condition gives `test`, which returns 1 while it is true. It is asked four
  times a second.
- An action gives `run`, which must not block.
- Call `automation_changed` when a condition may have changed, so that a short
  event is not missed.

All these calls are on the interface thread. If the plugin is not loaded, its
saved settings are kept and its conditions are never true.

## 1.17 Captures

A capture gives the plugin the Program, the Preview, a scene or a source, to
send somewhere else.

```c
static void on_video(void *ctx, const FluxVideoFrame *frame) { /* NV12 */ }
static void on_audio(void *ctx, const float *samples, uint32_t frames, double time) {}

FluxCaptureInfo c;
memset(&c, 0, sizeof c);
c.size = sizeof c;
c.video_from = FLUX_CAPTURE_PROGRAM;
c.audio_from = FLUX_CAPTURE_PROGRAM;
c.max_width = 1280;
c.max_height = 720;
c.fps = 30;                  /* 0: every frame */
c.exclude_own_audio = 1;     /* mix-minus */
c.video = on_video;
c.audio = on_audio;
FluxCapture *capture = host->capture_start(host, &c);
/* ... */
host->capture_stop(host, capture); /* no callback runs after this */
```

- For a scene or source, set `video_id` / `audio_id` to an id from `list`.
- `list` never returns the calling plugin's own sources.
- The video callback runs on a thread of the capture; copy the frame if you need
  it after returning. The audio callback runs on the mixer thread and must not
  block.
- Stop your captures before the application quits.

## 1.18 Remote requests from a plugin

`register_vendor` lets remote clients call your plugin (see
[2.6](#26-calling-plugins)).

```c
static int handle(void *data, const char *type, const char *json, void *responder,
                  void (*respond)(void *responder, const char *response_json),
                  const char **comment)
{
    if (strcmp(type, "Ping") == 0) {
        respond(responder, "{\"pong\": true}"); /* at most once, before returning */
        return 1;
    }
    *comment = "Unknown request";
    return 0;
}

host->register_vendor(host, "example", handle);
host->emit_vendor_event(host, "example", "Announced", "{\"n\": 1}");
```

---

# Part 2: Remote control API

Flux Broadcaster speaks the **obs-websocket 5** protocol (RPC version 1), so
Elgato Stream Deck, Bitfocus Companion, Touch Portal, `obs-websocket-js` and
`obsws-python` work with it. It does not implement every OBS request.

## 2.1 Turn it on

**Settings → Remote control**: enable it. The default port is 4455 and
authentication is on, with a generated password. The page shows the address to
connect to.

The server listens on every network interface while it is on. Keep
authentication on, and do not forward the port to the internet.

## 2.2 Connect

With JavaScript (`npm install obs-websocket-js`), in an ES module:

```js
import OBSWebSocket from 'obs-websocket-js';

const obs = new OBSWebSocket();
await obs.connect('ws://127.0.0.1:4455', process.env.FLUX_PASSWORD);

const { scenes } = await obs.call('GetSceneList');
console.log(scenes.map(s => s.sceneName));

await obs.call('SetCurrentProgramScene', { sceneName: 'Studio' });
await obs.call('ToggleRecord');
await obs.call('FluxCueTitle', { inputName: 'Lower third', row: 0 });

obs.on('CurrentProgramSceneChanged', e => console.log('On air:', e.sceneName));
```

The raw protocol, for other languages:

1. Open `ws://<address>:<port>` with the subprotocol `obswebsocket.json`. Only
   JSON is supported.
2. The server sends Hello (op 0). With authentication on, it has a `salt` and a
   `challenge`.
3. Send Identify (op 1) with `rpcVersion: 1` and
   `authentication = base64(sha256(base64(sha256(password + salt)) + challenge))`.
4. After Identified (op 2), send requests:

```json
{"op": 6, "d": {"requestType": "GetSceneList", "requestId": "1"}}
```

The answer is op 7, with `requestStatus` (`result`, `code`, and sometimes
`comment`) and, when there is data, `responseData`.

## 2.3 Request batches

Send op 8 with `requestId` and `requests`, and optionally `haltOnFailure` and
`executionType`: 0 for serial real time (`Sleep` takes `sleepMillis`, up to
50000) or 1 for serial frame (`Sleep` takes `sleepFrames`, up to 10000).
Type 2 (parallel) runs the requests in order and does not allow `Sleep`.

```json
{"op": 8, "d": {"requestId": "b1", "executionType": 0, "requests": [
  {"requestType": "SetCurrentProgramScene", "requestData": {"sceneName": "Intro"}},
  {"requestType": "Sleep", "requestData": {"sleepMillis": 5000}},
  {"requestType": "SetCurrentProgramScene", "requestData": {"sceneName": "Studio"}}
]}}
```

## 2.4 Standard requests

Name scenes with `sceneName` or `sceneUuid`, and inputs with `inputName` or
`inputUuid`. UUIDs survive restarts.

| Group | Requests |
| --- | --- |
| General | `GetVersion`, `GetStats`, `BroadcastCustomEvent` (`eventData`), `GetHotkeyList` (returns an empty list), `Sleep` (batches only), `CallVendorRequest` |
| Config | `GetSceneCollectionList`, `SetCurrentSceneCollection`, `GetProfileList`, `SetCurrentProfile`, `GetVideoSettings` |
| Scenes | `GetSceneList`, `GetCurrentProgramScene`, `SetCurrentProgramScene`, `GetCurrentPreviewScene`, `SetCurrentPreviewScene`, `CreateScene`, `RemoveScene`, `SetSceneName` (`newSceneName`) |
| Inputs | `GetInputList` (optional `inputKind`), `GetInputKindList`, `GetSpecialInputs`, `SetInputName` (`newInputName`) |
| Input audio | `GetInputMute`, `SetInputMute` (`inputMuted`), `ToggleInputMute`, `GetInputVolume`, `SetInputVolume` (`inputVolumeDb` -100..26, or `inputVolumeMul` 0..20), `Get/SetInputAudioBalance` (0..1), `Get/SetInputAudioSyncOffset` (-950..20000 ms), `Get/SetInputAudioMonitorType`, `Get/SetInputAudioTracks` (`"1"`..`"6"`) |
| Transitions | `GetTransitionKindList`, `GetSceneTransitionList`, `GetCurrentSceneTransition`, `SetCurrentSceneTransition` (`transitionName`), `SetCurrentSceneTransitionDuration` (0..10000 ms), `TriggerStudioModeTransition` |
| Scene items | `GetSceneItemList`, `GetSceneItemId` (`sourceName`), `GetSceneItemEnabled`, `SetSceneItemEnabled`, `GetSceneItemLocked`, `SetSceneItemLocked`, `GetSceneItemIndex` (all take a scene; the last five also `sceneItemId`) |
| Filters | `GetSourceFilterList`, `SetSourceFilterEnabled` (`sourceName` is a scene or input; `filterName`, `filterEnabled`) |
| Outputs | `GetOutputList`, `GetOutputStatus`, `StartOutput`, `StopOutput`, `ToggleOutput` (`outputName` is a name or id) |
| Stream | `GetStreamStatus`, `StartStream`, `StopStream`, `ToggleStream` |
| Record | `GetRecordStatus`, `StartRecord`, `StopRecord`, `ToggleRecord`, `PauseRecord`, `ResumeRecord`, `ToggleRecordPause` |
| Virtual camera | `GetVirtualCamStatus`, `StartVirtualCam`, `StopVirtualCam`, `ToggleVirtualCam` |
| Replay buffer | `GetReplayBufferStatus`, `StartReplayBuffer`, `StopReplayBuffer`, `ToggleReplayBuffer`, `SaveReplayBuffer`, `GetLastReplayBufferReplay` |
| Media | `GetMediaInputStatus`, `SetMediaInputCursor` (`mediaCursor`), `OffsetMediaInputCursor` (`mediaCursorOffset`), `TriggerMediaInputAction` (`mediaAction`) |
| UI | `GetStudioModeEnabled`, `SetStudioModeEnabled` |

Differences from OBS:

- There can be several stream, record and replay outputs. The Stream, Record and
  Replay requests act on **all** outputs of that kind. "Stream" means the outputs
  that start with Go Live. Use `StartOutput` and friends for a single one.
- Input kinds are `display`, `window`, `camera`, `image`, `color`, `title`,
  `game_capture`, `audio_input`, `audio_output`, `audio_app`, `media`, `ndi`, `browser`, `whip`
  and `plugin`.
- Scene and profile collections cannot be switched while an output runs.
- `cpuUsage` in `GetStats` is always 0.
- Input settings, scene item transforms, screenshots and projectors are not
  implemented.

## 2.5 Flux Broadcaster requests

### Media lists

| Request | Fields |
| --- | --- |
| `FluxSelectMediaInputItem` | input, `mediaItemIndex` (from 0) |

`GetMediaInputStatus` also returns `mediaItemIndex` and `mediaItemCount` for
playlists and slideshows.

### Graphics (Flux Motion titles)

| Request | Fields | Result |
| --- | --- | --- |
| `FluxGetTitleList` | none | `titles`: `inputName`, `inputUuid`, `active`, `inProgram`, `status` |
| `FluxCueTitle` | input; optional `row` | Cues the graphic, or a row of its live text |
| `FluxUncueTitle` | input | Plays the outro |

### Cameras of virtual sets and 3D graphics

A camera is named by `cameraName` or `cameraId` together with its input. Without
either, the request means the camera the input is on.

| Request | Fields | Result |
| --- | --- | --- |
| `FluxGetCameraList` | optional input | `cameras` and `cameraAdjustFields` (`id`, `label`, `unit`, `from`, `to`, `base`, `step`) |
| `FluxSelectCamera` | input, camera; optional `cameraTarget` (`preview` or `program`), or a scene | Switches camera, everywhere or in that scene only. In studio mode it goes to the preview unless `cameraTarget` is `program` |
| `FluxShowSceneCamera` | scene, input, camera; optional `cameraTarget` | Switches to a scene and a camera in it together, as `FluxSelectCamera` chooses between preview and program |
| `FluxControlCamera` | input, camera, `cameraAction`; `cameraPosition` (seconds) for `seek` | Plays the camera's move: `play`, `forward`, `reverse`, `turn`, `restart`, `pause`, `toggle`, `end`, `reset`, `seek` |
| `FluxAdjustCamera` | input, camera, and any of `cameraMode` (`still`, `once`, `loop`, `bounce`), `cameraReverse`, `cameraSpeed` (percent), `cameraAutoStart`, `cameraAdjust` (`{field: value}`), `cameraAdjustBy` (`{field: change}`), `cameraAdjustReset` | Changes its settings |

```js
await obs.call('FluxSelectCamera', { inputName: 'Virtual set', cameraName: 'Wide' });
await obs.call('FluxAdjustCamera', { inputName: 'Virtual set', cameraAdjustBy: { zoom: 5 } });
```

The full list of camera object fields is in the
[remote API reference](../../../docs/architecture/FLUX_BROADCASTER_REMOTE_API.md).

## 2.6 Calling plugins

`CallVendorRequest` reaches a plugin that registered a vendor:

```js
const answer = await obs.call('CallVendorRequest', {
  vendorName: 'example', requestType: 'Ping', requestData: {}
});
console.log(answer.responseData); // { pong: true, ... }
```

## 2.7 Events

Choose categories with `eventSubscriptions` in Identify. By default you get all
of them except `InputVolumeMeters`.

| Bit | Category | Events |
| --- | --- | --- |
| 1 | General | `ExitStarted`, `CustomEvent` |
| 4 | Scenes | `SceneCreated`, `SceneRemoved`, `SceneNameChanged`, `SceneListChanged`, `CurrentProgramSceneChanged`, `CurrentPreviewSceneChanged` |
| 8 | Inputs | `InputMuteStateChanged`, `InputVolumeChanged`, `FluxCameraStateChanged` |
| 16 | Transitions | `CurrentSceneTransitionChanged`, `CurrentSceneTransitionDurationChanged`, `SceneTransitionStarted`, `SceneTransitionEnded` |
| 64 | Outputs | `VirtualcamStateChanged`, `StreamStateChanged`, `RecordStateChanged`, `ReplayBufferStateChanged`, `ReplayBufferSaved` |
| 128 | Scene items | `SceneItemEnableStateChanged`, `SceneItemLockStateChanged` |
| 512 | Vendors | `VendorEvent` (`vendorName`, `eventType`, `eventData`) |
| 1024 | UI | `StudioModeStateChanged` |
| 65536 | Meters | `InputVolumeMeters`, about 20 times a second |

## 2.8 Errors

| Code | Meaning |
| --- | --- |
| 100 | Success |
| 204 | Unknown or unsupported request |
| 600 | No such scene, input, output, camera or vendor |
| 604 | The resource cannot do that (for example, audio on an input without sound) |
| 702 | The request failed; for a vendor request, the plugin refused it |

The other codes and the WebSocket close codes are those of obs-websocket 5 (for
example, 4009 means authentication failed).

## 2.9 Testing

Set `FLUX_BROADCASTER_REMOTE` to `port;password` before starting the
application. It overrides the settings, and an empty password turns
authentication off. Then run the test script from the repository root:

```powershell
python apps/flux-broadcaster/tests/remote-api-test.py 4466 secret123
```

---

# Part 3: Custom shader filter

Add the **Custom shader** filter and choose an `.hlsl` file. Saving the file in
an editor applies it at once. Define one function:

```hlsl
float4 effect(float2 uv)
{
    float4 c = sample_image(uv);          // linear light, straight alpha
    float grey = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
    c.rgb = lerp(c.rgb, grey.xxx, params.x);  // slider 1: amount of grey
    return c;
}
```

| Name | Meaning |
| --- | --- |
| `sample_image(uv)` | The picture at `uv` |
| `time` | Seconds |
| `width`, `height` | Size in pixels |
| `params` | The filter's four sliders, 0..1 |

See [examples/effect-shader.hlsl](examples/effect-shader.hlsl).

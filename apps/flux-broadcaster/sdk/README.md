# Flux Broadcaster plugin SDK

New here? Start with the [developer guide](GUIDE.md), which also covers the remote control API.

A plugin is a Windows DLL with a plain C interface. It can add:

- **audio filters**, listed in a source's Filters page next to the built-in ones;
- **video filters** that hide regions of a picture, in the Filters page of sources, scenes and groups (from 0.8.76);
- **sources**: pictures (BGRA, BGRX or NV12) and sound (48 kHz stereo float) that the plugin makes or receives, pushed from its own thread;
- **remote control requests**: obs-websocket's `CallVendorRequest`, and `VendorEvent` events back to the clients;
- **docks** among the application's own, and **pages in Settings** (from 0.8.71);
- **captures** of the Program, Preview, a scene or a source (NV12 picture, 48 kHz sound), lists of scenes and sources, and new sources in the current scene (from 0.8.71).

The whole interface is one header, [include/flux-broadcaster-plugin.h](include/flux-broadcaster-plugin.h). Its comments are the reference. [examples/example-plugin.c](examples/example-plugin.c) has one of each: a Tremolo filter, a Plasma source (moving colour and a beep each second), and the `example` vendor's `Ping` and `Announce` requests.

## Added in 0.8.71

The new host functions are at the end of `FluxHost`. A plugin that needs them checks `host->size` before anything else and refuses to load on an older application.

- `register_dock`: the dock's content is a QML file of the plugin's (usually in its own `qrc:`), and it gets the plugin's `QObject` as the property `backend`. The dock is placed, tabbed, hidden and saved in layouts like the built-in ones. Such a plugin is C++ and must be built with the same Qt as the application; its QML may `import Flux.Broadcaster` to use the theme and controls, which are not a stable interface.
- `set_dock_badge` (from 0.8.72; check that `host->size` covers it): a dot on the dock's tab, in one of the theme's colours, or changing between two. The user chooses its corner and whether it also shows while the dock is in front (Settings > Appearance). A dock that is not one of several tabs has no tab, so no dot.
- `language` (from 0.8.73; check that `host->size` covers it): "en" or "el", the language of the interface (Settings > General). Ask once in `flux_plugin_load` and translate your titles and texts yourself; a Qt plugin installs a `QTranslator` with its own `.qm` there.
- `register_settings_page` and `show_settings_page`: the plugin describes fields and the application draws them with its own controls. Never hand a stored password back as a field's value.
- `capture_start`, `capture_stop`, `list`, `add_source`, and `FluxSourceInfo.create_with_settings` for a source that is added with values already set.

These need only the C interface, except a dock's QML.

## Added in 0.8.76

`register_video_filter` (check that `host->size` covers it). The plugin decides *where*, the application draws *what*: the plugin receives a smaller BGRA copy of the picture, looks at it on its own thread, and returns rectangles in 0..1 coordinates to pixelate or blur. No D3D12 code is needed.

- `params` describes the settings (numbers, choices, switches and headings) and the application draws them with its own controls.
- `wants_picture`, `picture` and `regions` are called on the video thread and must return at once. The picture arrives one or two frames late, so give the regions some margin.
- `FLUX_VIDEO_FILTER_PICKABLE`: the Filters page shows the regions as boxes to click, and `pick` receives the click.
- `FLUX_VIDEO_FILTER_PRIVATE`: the filter hides something that must not be shown. While its plugin is missing, the application pixelates the whole picture.

## Added in 0.8.80

`describe_plugin` (check that `host->size` covers it): the plugin's name, icon, version, author and a sentence about it, for Settings → Plugins. A plugin that registers sources is a kind of its own in Add Source, with this name and icon, and its sources and Settings pages have the same icon. The icon is one of the application's names or the `qrc:/...` of an SVG; only its shape counts, because it is drawn in the theme's colours. A plugin without Qt can put `<name of the DLL>.svg` beside its DLL instead. Older plugins need no change: their name and icon are those of their first dock.

The user can turn a plugin off in Settings → Plugins. Its DLL is then not loaded at all from the next start.

For control surfaces and anything else that drives the application (check that `host->size` covers what you use):

- `list_actions` and `run_action`: everything Settings → Hotkeys lists, by an id that may be saved, pressed and released. `FluxAction.state` names the state that shows it, for a light on a button.
- `list_states` and `state`: what is true now, such as `recording`, `scene.3.program` or `audio.5.muted`. Cheap enough to ask for the few you show ten times a second.
- `register_automation`: a type of condition or action of your own in Scene Automations. `describe` gives its fields (the new `FLUX_FIELD_NUMBER` and `FLUX_FIELD_COLOR` too), `test` answers for a condition and `run` does an action. Call `automation_changed` when a condition may have changed, or a short press is missed. A macro keeps the settings of a plugin that is not loaded; its condition is then never true.
- `collection`: the current scene collection. Ids with a scene, source or macro in them mean something in their collection only, so save them by collection.
- `data_folder`: a folder of the plugin's own for its settings.
- `FluxSettingsPageInfo.qml_url` and `backend`: a Settings page in QML of the plugin's, for a plugin built with the same Qt, as with a dock.

All of them are for the interface thread. The Logitech G plugin (`flux-broadcaster-logitech`) uses every one.

## Added in 0.8.90

`register_action` (check that `host->size` covers it): a command of your own, listed in Settings → Hotkeys under the plugin's name. `default_keys` (for example `PgDown`) are its keys until the user sets others, and act while the main window is active. Control surfaces get the command from `list_actions` too.

## Build a plugin

Any compiler that makes a 64-bit Windows DLL will do. With Visual Studio's command prompt:

```bat
cl /LD /O2 /I include examples\example-plugin.c /Fe:flux-example-plugin.dll
```

With CMake:

```cmake
add_library(my-plugin MODULE my-plugin.c)
target_include_directories(my-plugin PRIVATE path/to/sdk/include)
```

## Install a plugin

Put the DLL in the `plugins` folder of Flux Broadcaster's data folder: Settings → Plugins → **Open the plugins folder**. You can also put it in the `plugins` folder next to `Flux Broadcaster.exe`. Restart Flux Broadcaster. The Plugins page lists what loaded and what each plugin offers. If a plugin did not load, the page says why.

The plugin's own DLLs can sit beside it: Windows looks in the plugin's folder first.

## Rules

- Export `flux_plugin_load` and `flux_plugin_unload` (`FLUX_PLUGIN_EXPORT`).
- Register in `flux_plugin_load`, then return `FLUX_PLUGIN_API_VERSION`. Any other return value refuses the load, and the host takes back whatever was registered.
- Give every structure's `size` field `sizeof` that structure. Later API versions add fields at the end, and plugins built against an older header keep working.
- Ids are reverse-domain and stable (`com.example.tremolo`), because they are saved in scene collections. A source whose plugin is missing stays in the collection and says the plugin is not installed or is turned off.
- A video filter's callbacks run on the video thread; do slow work on a thread of your own.
- Audio `process` runs on the audio thread and must not block. Source `destroy` must stop pushing before it returns.
- Never let a C++ exception cross the interface.
- Log with `host->log`. Lines go to `%TEMP%\flux-broadcaster-plugins.log` and to the Plugins page.

## Remote control

With remote control on (Settings → Remote control), clients reach a plugin's requests like this:

```json
{"op": 6, "d": {"requestType": "CallVendorRequest", "requestId": "1",
  "requestData": {"vendorName": "example", "requestType": "Ping", "requestData": {}}}}
```

Events from `emit_vendor_event` arrive as `VendorEvent` (`{vendorName, eventType, eventData}`) to clients subscribed to vendor events (bit 9, 512).

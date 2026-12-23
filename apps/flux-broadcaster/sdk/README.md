# Flux Broadcaster plugin SDK

A plugin is a Windows DLL with a plain C interface. It can add:

- **audio filters**, listed in a source's Filters page next to the built-in ones;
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
- Ids are reverse-domain and stable (`com.example.tremolo`), because they are saved in scene collections. A source whose plugin is missing stays in the collection and says the plugin is not installed.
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

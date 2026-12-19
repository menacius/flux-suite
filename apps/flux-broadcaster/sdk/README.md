# Flux Broadcaster plugin SDK

A plugin is a Windows DLL with a plain C interface. It can add:

- **audio filters**, listed in a source's Filters page next to the built-in ones;
- **sources**: pictures (BGRA, BGRX or NV12) and sound (48 kHz stereo float) that the plugin makes or receives, pushed from its own thread;
- **remote control requests**: obs-websocket's `CallVendorRequest`, and `VendorEvent` events back to the clients.

The whole interface is one header, [include/flux-broadcaster-plugin.h](include/flux-broadcaster-plugin.h). Its comments are the reference. [examples/example-plugin.c](examples/example-plugin.c) has one of each: a Tremolo filter, a Plasma source (moving colour and a beep each second), and the `example` vendor's `Ping` and `Announce` requests.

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

# Flux Broadcaster

Live production and streaming for Flux Suite: scenes and sources like OBS, on a
DX12 engine, with Flux Motion built in and any number of simultaneous streams
and recordings.

The plan is in [docs/architecture/FLUX_BROADCASTER_PLAN.md](../../docs/architecture/FLUX_BROADCASTER_PLAN.md).

## Status

Phase 0 (skeleton): Qt Quick window on Direct3D 12, GPU-drawn preview and
program monitors (test pattern), GPU capability detection, and the layout with
sample scenes and outputs. Nothing is captured, encoded or sent yet.

## Build (Windows)

Needs Qt 6.7 or newer (MSVC 2022 x64) with Qt Quick and Qt Quick Controls.

```powershell
cmake --preset broadcaster-windows -DCMAKE_PREFIX_PATH=C:/path/to/Qt/6.8.3/msvc2022_64
cmake --build --preset broadcaster-windows
& "out/build/broadcaster-windows/apps/flux-broadcaster/RelWithDebInfo/Flux Broadcaster.exe"
```

`FLUX_BROADCASTER_RHI=vulkan` (or `d3d11`, `opengl`) picks another graphics
backend for the interface.

## Layout

| Path | Contents |
| --- | --- |
| `src/engine` | The engine, plain C++ with no Qt: GPU device, and later render graph, sources, encoders, outputs |
| `src/ui` | C++ types exposed to QML (monitors, status) |
| `src/app` | Entry point |
| `qml` | The interface |
| `shaders` | GLSL sources and baked `.qsb` copies |
| `resources/icons` | Tabler icons (MIT), recoloured in QML |

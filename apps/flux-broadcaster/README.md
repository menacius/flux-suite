# Flux Broadcaster

Live production and streaming for Flux Suite: scenes and sources like OBS, on a
DX12 engine, with Flux Motion built in and any number of simultaneous streams
and recordings.

The plan is in [docs/architecture/FLUX_BROADCASTER_PLAN.md](../../docs/architecture/FLUX_BROADCASTER_PLAN.md).

## Status

Phase 1 (engine), Development Version 2. A D3D12 engine on its own render
thread shares the device with Qt Quick. It has a render graph (culling,
automatic barriers, pooled textures), scenes with layers (transform, rotation,
crop, opacity), studio mode with cut and fade, and these sources: display and
window capture (Windows Graphics Capture), camera (Media Foundation, NV12),
image, test pattern and colour. The scene collection is saved as JSON.
A 1080p60 program uses about 0.05 ms of GPU time per frame.

Audio and outputs are still sample data; encoding and streaming start in
phase 2.

Environment variables for development: `FLUX_BROADCASTER_D3D12_DEBUG=1`
(debug layer), `FLUX_BROADCASTER_ADAPTER` (adapter index),
`FLUX_BROADCASTER_COLLECTION` (scene collection file).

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

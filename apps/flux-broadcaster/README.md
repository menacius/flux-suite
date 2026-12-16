# Flux Broadcaster

Live production and streaming for Flux Suite: scenes and sources like OBS, on a
DX12 engine, with Flux Motion built in and any number of simultaneous streams
and recordings.

The plan is in [docs/architecture/FLUX_BROADCASTER_PLAN.md](../../docs/architecture/FLUX_BROADCASTER_PLAN.md).

## Status

Phases 3 (multiple outputs, canvases, HLS) and 4 (Flux Motion titles: tick-aligned cues, cue rows, title sound, live store reload) done; phase 5 colour and HDR done; phase 6 in progress. Development Version 18.

Engine (phase 1): a D3D12 engine on its own render thread shares the device
with Qt Quick. It has a render graph (culling, automatic barriers, pooled
textures), scenes with layers (transform, rotation, crop, opacity), studio
mode with cut and fade, and these sources: display and window capture
(Windows Graphics Capture), camera (Media Foundation, NV12), image, test
pattern and colour. A 1080p60 program uses about 0.05 ms of GPU time per frame.

Outputs (phase 2):
- NVENC (H.264, HEVC, AV1) reads the program directly on the GPU: the engine
  converts it into the encoder's textures, and NVENC waits on the engine's
  fence. CBR, VBR or constant quality, presets P1 to P7. AV1 does not work
  yet: NVENC rejects locking its bitstream with D3D12 input.
- Colour (phase 5): scenes are composited in linear light (FP16, Rec.709
  primaries, 1.0 = SDR white). Each output picks SDR Rec.709 8-bit (NV12),
  SDR 10-bit, HDR10 (PQ) or HLG (Rec.2100, P010, Main10; HEVC or AV1). SDR
  white is 203 nits in HDR (ITU-R BT.2408). The monitors show 8-bit sRGB.
  Display and window capture on a display in HDR mode is linear FP16, scaled
  so the desktop's SDR white is the canvas's SDR white. The source setting
  `captureFormat` (auto, sdr, fp16) forces a format for tests.
- One stream (RTMP/RTMPS as FLV, or SRT as MPEG-TS) and one recording (MKV or
  fragmented MP4) at the same time, from the same encode. A stream
  reconnects on its own and drops video up to the next keyframe when the
  network falls more than 3 s behind.
- Audio mixer: desktop audio (WASAPI loopback, kept running with a silent
  stream so its time line never stops), microphones and a test tone,
  48 kHz stereo, with meters, faders in dB and mute; AAC-LC.
- Sync: video and audio are stamped on one clock (QPC). Device clock drift
  is corrected one sample at a time.
- Settings are in `outputs.json` next to the scene collection; the stream key
  is encrypted with Windows DPAPI.

Interface (phase 6, in progress):
- The Titles dock follows the Flux Motion dock in OBS: the title sources with
  their thumbnails (the screenshot stored with each title) and a search field,
  then the selected title's live text cues, one row per cue and one column per
  exposed value. Each row has its cue button; double-click a row to take it,
  or step through the rows. Cue states use the OBS dock's colours: red on
  air, green queued, yellow while the outro plays, with the time left. The
  dock stacks its two sections when tall and puts them side by side in the
  bottom row; the boundary between the monitors and the bottom row drags.
- Command palette (Ctrl+K, or "Commands" in the header): every action by
  name, including each scene, output, title and cue row, with its hotkey.
  Hotkeys: Ctrl+1 to Ctrl+9 scenes, Space/Enter fade/cut in studio mode,
  Ctrl+Shift+M studio mode, Ctrl+Shift+L go live, Ctrl+Shift+R record,
  Ctrl+Shift+B save replays, Ctrl+N add source, Ctrl+Shift+N add scene.
- Docks: every panel has a title bar to drag it by and a menu (⋮). Drop it
  on the left, right or bottom area, between other docks, or on the middle
  of a dock to make tabs. Tabs show text, an icon or both, and sit on any
  side (right-click a tab). The Layout button in the header shows or hides
  docks, saves the layout as a named profile, applies or deletes profiles,
  resets it, and edits the hotkeys (click a field and press the keys;
  Backspace clears it, conflicts are marked). Layouts, profiles and hotkeys
  are in `layouts.json` next to the collection (`FLUX_BROADCASTER_LAYOUTS`
  overrides the path).
- Scenes dock views (its view button): a list, a list with thumbnails, or a
  grid, with a size slider. While thumbnails are shown, the engine draws one
  scene every fourth frame in turn at up to 320 px, reads it back, and the
  interface shows it through `image://scenes/<id>`.
- The app icon is the Flux Suite icon in orange, and orange is the default
  theme's accent (`kBroadcasterAccent` in `flux-theme-tokens.h`).

Environment variables for development:
- `FLUX_BROADCASTER_D3D12_DEBUG=1`: D3D12 debug layer.
- `FLUX_BROADCASTER_ADAPTER`: GPU adapter index.
- `FLUX_BROADCASTER_COLLECTION`, `FLUX_BROADCASTER_OUTPUTS`: the scene
  collection and output settings files.
- `FLUX_BROADCASTER_TEST_OUTPUT="<ids or kinds, or all>;<start s>;<length s>[;quit]"`:
  starts outputs automatically and stops them.
- `FLUX_BROADCASTER_START_MINIMIZED=1`: starts minimised, for long
  unattended runs.
- `FLUX_BROADCASTER_ENGINE_STATS=1`: prints frames, average and maximum GPU
  time per frame and late frames at exit.
- `FLUX_BROADCASTER_AUDIO_STATS=1`: prints each audio input's timing at exit
  (sample rate against the media clock, drift corrections, jumps).
- `FLUX_BROADCASTER_TEST_REPLAY_SAVE_AT=<seconds>`: saves every replay buffer then.
- `FLUX_BROADCASTER_CAMERA_LOG=<folder>`: writes `camera-N.csv` per camera with
  the driver timestamp, arrival and engine tick of every frame, for measuring
  cadence and sync between devices.
- `FLUX_BROADCASTER_MOTION_RENDERER=<path>`: the `flux-motion-renderer.exe` that
  runs Flux Motion titles (default: the Flux Suite install). Its log goes to
  `%TEMP%\flux-broadcaster-motion.log`.
- `FLUX_BROADCASTER_MOTION_CONFIG=<folder>`: a Flux Motion title store of its own
  instead of the editor's (tests). A title source's `title` setting may also be a
  `.fxm`/`.fxmt` file, imported into the store when shown.
- `FLUX_BROADCASTER_TEST_CUE="cue@<s>,uncue@<s>,..."`: cues or uncues every title
  source at those times; stderr shows when each result reached the program.

To check sync, put the test pattern in program and add the test tone: the
pattern flashes a white square during the first 100 ms of every second, the
same moment the tone beeps.

## Build (Windows)

Needs Qt 6.7 or newer (MSVC 2022 x64) with Qt Quick and Qt Quick Controls,
and the OBS dependency package (obs-deps, Windows x64) for FFmpeg and the
NVENC headers. NVENC needs an NVIDIA GPU with a driver for NVENC API 13.

```powershell
cmake --preset broadcaster-windows -DCMAKE_PREFIX_PATH=C:/path/to/Qt/6.8.3/msvc2022_64 `
      -DFLUX_BROADCASTER_DEPS=C:/path/to/obs-deps
cmake --build --preset broadcaster-windows
& "out/build/broadcaster-windows/apps/flux-broadcaster/RelWithDebInfo/Flux Broadcaster.exe"
```

WHIP streams need an FFmpeg built with OpenSSL. The obs-deps FFmpeg uses Schannel, and its DTLS handshake fails against WebRTC servers. To build one:

1. Run `scripts/build-ffmpeg-openssl.sh` in WSL or on Linux. It needs MinGW-w64, NASM and the autotools. It makes FFmpeg 8.1.4 with OpenSSL, Opus and SRT built into its DLLs.
2. Configure with `-DFLUX_BROADCASTER_FFMPEG=<its bin/include/lib folder>`.

The NVENC headers still come from `FLUX_BROADCASTER_DEPS`.

`FLUX_BROADCASTER_RHI=vulkan` (or `d3d11`, `opengl`) picks another graphics
backend for the interface.

## Layout

| Path | Contents |
| --- | --- |
| `src/engine` | The engine, plain C++ with no Qt: GPU device, render graph, compositor, scenes |
| `src/engine/sources` | Capture, camera, image and generated sources |
| `src/engine/media` | Media clock, NVENC, audio capture and mixer, AAC, muxers, output manager |
| `src/engine/shaders` | HLSL for the compositor and the NV12 conversion (compiled by fxc) |
| `src/ui` | C++ types exposed to QML (engine, outputs, monitors, GPU status) |
| `src/app` | Entry point |
| `qml` | The interface |
| `shaders` | GLSL for the interface's monitors and baked `.qsb` copies |
| `resources/icons` | Tabler icons (MIT), recoloured in QML |

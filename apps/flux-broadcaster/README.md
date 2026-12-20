# Flux Broadcaster

Live production and streaming for Flux Suite: scenes and sources like OBS, on a
DX12 engine, with Flux Motion built in and any number of simultaneous streams
and recordings.

The plan is in [docs/architecture/FLUX_BROADCASTER_PLAN.md](../../docs/architecture/FLUX_BROADCASTER_PLAN.md).

## Status

Phases 3 (multiple outputs, canvases, HLS) and 4 (Flux Motion titles: tick-aligned cues, cue rows, title sound, live store reload) done; phase 5 colour and HDR and FSR 1 upscaling done (Maxine and Vulkan wait for their SDKs); phase 6 (docks, palette, remote control API, plugin SDK, installer) done. Version 2027 - v.0.5.0-alpha, Development Version 23.

Engine (phase 1): a D3D12 engine on its own render thread shares the device
with Qt Quick. It has a render graph (culling, automatic barriers, pooled
textures), scenes with layers (transform, rotation, crop, opacity), studio
mode with transitions, and these sources: display and window capture
(Windows Graphics Capture), camera (Media Foundation, NV12), image, test
pattern and colour. A 1080p60 program uses about 0.05 ms of GPU time per frame.

Outputs (phase 2):
- NVENC (H.264, HEVC, AV1) reads the program directly on the GPU: the engine
  converts it into the encoder's textures, and NVENC waits on the engine's
  fence. CBR, VBR or constant quality, presets P1 to P7. AV1
  goes through shared D3D11 textures, because NVENC returns an empty
  bitstream for AV1 with D3D12 input.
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
- Audio is in the sources, as in OBS: audio input (microphone, line in) and
  audio output capture (desktop sound, WASAPI loopback kept running with a
  silent stream so its time line never stops) are sources added like any
  other, heard while they are in the program. Desktop audio and Mic/Aux are
  global (in every scene; Settings → Audio adds and removes them). Sources
  with a picture and sound are in the mixer too: a camera (its own
  microphone or HDMI sound, another input, or none), a window (its program's
  sound alone, by process loopback) and a Flux Motion title (its sound).
  The mixer shows every source with sound: meter, fader in dB, mute; the
  gear opens the source's Audio page (sync offset, monitoring, filters). The
  master shows the loudness (EBU R 128: momentary, short-term, integrated
  LUFS; click to reset). 48 kHz stereo, AAC-LC.
- Filters, as in OBS, in a source's settings (Filters and Audio pages) and a
  scene's (Filters… in the scene menu, or the gear in the Scenes dock). The
  Filters tab has the Video Filters and Audio Filters lists on the left (only
  those the source has), and the picture and the selected filter's values on
  the right:
  video filters (colour correction, chroma key, colour key, sharpen, blur,
  LUT) run on the GPU in order, on the source wherever it is drawn or on the
  whole scene after its layers; audio filters (gain, noise gate, compressor,
  limiter, expander, three-band equaliser, invert polarity) run before the
  fader. Add, turn off, reorder, rename; double-click a slider for its
  default.
- Colours are chosen with Flux Motion's colour picker, in the Broadcaster's
  theme: saturation/brightness field, hue and opacity strips, before/after
  chip, hex, RGB or HSB numbers, recent colours and the Open Color library.
- Audio monitoring, as in OBS: each channel is off, "monitor only" (not in
  the outputs) or "monitor and output", after its fader and mute, played on
  a chosen playback device (the headphones buttons in the mixer). Desktop
  audio captured from the monitoring device itself is not monitored. The
  master strip also monitors the master (every channel, as the outputs hear
  them) and the preview (in studio mode, the titles of the preview scene).
- Sync: video and audio are stamped on one clock (QPC). Device clock drift
  is corrected one sample at a time.
- Settings (the gear in the header, Ctrl+, or the palette): ask before
  closing while an output runs, open maximised, how often scene thumbnails
  are drawn again (live, 1 s, 5 s, 30 s; refresh now), the folder for new
  recording and replay outputs (`settings.json` in the data folder); the
  main canvas size and frame rate (not while an output runs); the
  monitoring device and the master and preview monitors; studio mode and
  the transition; hotkeys and layout; reloading the Flux Motion titles; version
  and the data folder. Settings, an output's settings, a source's settings
  and the hotkeys are windows of their own: the program keeps running and
  can be used behind them.
- Sources: Properties shows the selected source alone, live, above its
  transform. A source's settings (double-click it, its gear, or Settings in
  Properties) show it too, rename it and change what it shows: the display,
  window or camera (with stop, start and restart: a stopped device is
  released and stays stopped in the collection), the cursor and capture
  format, a camera's delay, an image's file, a colour.
- Scene collections (scenes and sources, `collections/<name>.json`) and
  profiles (outputs, audio channels and the monitoring device,
  `profiles/<name>.json`), as in OBS: the two selectors under the name in the
  header switch, create, duplicate, rename, remove (to the recycle bin),
  import and export them; not while an output runs. `workspace.json` keeps
  which are in use. The first run copies the old `scene-collection.json` and
  `outputs.json` in as "Untitled". Stream keys are encrypted with Windows
  DPAPI.
- Media sources play a file (MP4, MKV, MOV, WebM and others; loop, pause,
  seek) or a network stream (SRT, RTMP, RTSP, UDP, HTTP and HLS; it opens
  again when it drops), decoded on the GPU when the codec allows. NDI 6
  sources are found on the network; the NDI runtime is loaded when first
  needed (`NDI_RUNTIME_DIR_V6`).
  A media file source starts at once, when its scene enters the program, or
  after the transition to the program; until then it waits on its first
  picture. Files are read into memory first (the default; can be turned off).
  As in OBS, it can restart when it becomes active (on by default; off: it
  goes on from where it was) and close its file while neither the program nor
  the preview shows it.
- Browser sources show a web page (alerts, overlays, chat) with transparency,
  custom CSS and sound in the mixer, drawn by the Edge WebView2 runtime that
  Windows 11 has. "Open in a window…" is for signing in. In the mixer, the
  page is also heard on this computer.
- WHIP input sources receive WebRTC from OBS, a browser or a phone (H.264 or
  HEVC, Opus) at `http://<this computer>:8190/whip/<name>`, with a bearer
  token. The source's settings show the address to copy. Windows Firewall
  must allow the program in. There is no STUN or TURN: it is for the local
  network or a reachable address.
- ASIO drivers are in the list of an audio input's devices; choose a pair of
  inputs or a single one. An ASIO device is opened once and shared by the
  sources that use it.
- Mono and pan, for each source with sound: on its Audio page and in the
  mixer. A mono channel stays mono whatever its filters do; pan stays active
  and weighs how much each side of the input counts in the mono sound. The
  meter of a mono channel has one bar, also when the sound itself has one
  channel (a mono file or microphone, a single ASIO input).
- The mixer leaves out sources with no sound: a media file without it, and a
  title, NDI or WHIP source until it has sent some.
- A media source's loop, restart, close, preload, hardware decoding and start
  settings apply while it plays, without going back to the start of the file.
- Screen projectors of the program, the preview and any scene: the button or a
  right click on a monitor, or a scene's menu; full screen on a display or in a
  window. Settings → Projectors: resolution, frame rate, always on top, mouse
  pointer, window without a title bar, reopening at the next start.
- Performance dock: graphs of CPU, GPU and memory use, engine rate, GPU and
  CPU time per frame, missed and skipped frames; free disk space and how long
  it lasts at the recording rate.
- Transitions (studio mode): cut, crossfade, fade to black, wipe and slide,
  with a duration. The sound of the two scenes fades or crosses in step with
  the picture. With Swap on (the switch above the transition buttons), the
  old program goes to the preview when the transition ends.
- Audio tracks: each source with sound goes to any of tracks 1–6 (its Audio
  page), and each recording or stream output takes one track. Outputs show
  their short-term loudness (LUFS). Noise suppression (RNNoise or Speex) is
  an audio filter.
- Scaling (Properties → Scaling): a layer drawn larger than its source can
  use FSR 1 (EASU and RCAS, with a sharpness setting) instead of bilinear.
  On a 1080p image in a 4K canvas it measured 34.6 dB PSNR against 33.0 dB
  for bilinear, for about 0.3 ms more GPU time per frame.
- Remote control (Settings → Remote control, off by default): the
  obs-websocket 5 protocol on port 4455 with a password, so Stream Deck,
  Companion and OBS scripts work. The requests are listed in
  [FLUX_BROADCASTER_REMOTE_API.md](../../docs/architecture/FLUX_BROADCASTER_REMOTE_API.md).
- Plugins: DLLs in `plugins/` next to the program or in the data folder add
  audio filters, sources and remote-control vendor requests through a C
  interface. See [sdk/README.md](sdk/README.md); Settings → Plugins lists
  what loaded.

Interface (phase 6):
- The Graphics dock has the buttons, order and menus of the Flux Motion dock
  in OBS (`views.graphics` in layouts.json). Titles: search, list or icon view
  (with a tile size), then Add (blank, from the template library, import) |
  Duplicate, Delete (several with Ctrl/Shift) ... visible titles only | Edit
  Details, Export (also into the template library), Edit, Add to scene; the
  right click menu matches. Live Text Cues: one row per cue with its cue button
  (again: uncue), a check box and the values (double-click to edit), then Add,
  Delete, Data sources (import, append, export, table mapping, variables), Move
  up and down | Playlist, countdown, Persistence ... Settings (collapse titles,
  uncue before transition, lines per row, select row before cue, cue preview,
  columns window) and external data. As in OBS, holding (or right clicking)
  Playlist, Persistence or the external data button opens its menu. It has no
  other buttons; OBS's "titles and graphics" heading and version line are left
  out. Store edits go through the title server, so they need this version of
  Flux Motion's renderer. A click edits a cell and a right click opens the OBS
  cell menu (clipboard, variables, data binding). Column widths are dragged at
  the header border and kept per title; the divider between titles and live
  text is kept too.
- A title source has the OBS source's own options, in its settings window:
  cue the first row once the transition into the program has ended (the title
  is off until then and is taken off after it leaves), uncue before a scene
  transition (the change waits for the outro), the camera it is shown through,
  and the scenes its Scene Masks show (position, zoom, fit, anchor, move with
  the mask, keep within bounds).
- The Cameras & Masks dock (a tab beside Performance by default) has the
  cameras and masks of every title source, with a frame through each camera.
  A mask shows a Broadcaster scene: the engine composites it on the main
  canvas into textures shared with the title server, so its sources run, and
  are heard, while the title is cued on the program. It needs Flux Motion's
  renderer of this version (protocol 4).
- Command palette (Ctrl+K, or "Commands" in the header): every action by
  name, including each scene, output, title and cue row, with its hotkey.
  Hotkeys: Ctrl+1 to Ctrl+9 scenes, Space/Enter transition/cut in studio mode,
  Ctrl+Shift+M studio mode, Ctrl+Shift+L go live, Ctrl+Shift+R record,
  Ctrl+Shift+B save replays, Ctrl+N add source, Ctrl+Shift+N add scene.
- Docks: every panel has a title bar to drag it by and a menu (⋮). Drop it
  on the left, right or bottom area, between other docks, on the middle
  of a dock to make tabs, or on a dock's edge across the area to stack them:
  one under the other in the bottom area, side by side in the left and right
  ones (the dock menu has Under… / Beside… and Out of the stack). Tabs show text, an icon or both, and sit on any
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
- `FLUX_BROADCASTER_COLLECTION`, `FLUX_BROADCASTER_OUTPUTS`: pin the scene
  collection and the profile to one file (they cannot be switched then).
- `FLUX_BROADCASTER_DATA`: another folder for collections, profiles,
  `workspace.json` and `settings.json`.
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
- `FLUX_BROADCASTER_TEST_GRAPHICS=<data|mapping|variables|templates|live|preview>[:<title>]`:
  opens that Graphics dock window (or the live text window, or the cue preview)
  for the named title, or the first one, once the titles have loaded.
- `FLUX_BROADCASTER_REMOTE="<port>;<password>"`: starts the remote control
  server with that port and password (empty: no authentication), whatever the
  settings say. `tests/remote-api-test.py <port> <password>` checks it;
  it needs a collection with a scene "Test" that has one layer, a media
  source, and a record output.
- `FLUX_TEST_MEDIA=<video with sound>` and `FLUX_TEST_ASIO=<part of a driver's
  name>` turn on the media and ASIO checks of `flux-broadcaster-tests.exe`.
- Plugin loading is logged to `%TEMP%\flux-broadcaster-plugins.log`.

To check sync, put the test pattern in program and add the test tone: the
pattern flashes a white square during the first 100 ms of every second, the
same moment the tone beeps.

## Build (Windows)

Needs Qt 6.7 or newer (MSVC 2022 x64) with Qt Quick and Qt Quick Controls,
and the OBS dependency package (obs-deps, Windows x64) for FFmpeg, the
NVENC headers and libdatachannel. Browser sources need the
Microsoft.Web.WebView2 NuGet package: in the NuGet cache, or in the folder
`FLUX_WEBVIEW2_ROOT` names. NVENC needs an NVIDIA GPU with a driver for NVENC API 13.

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

To package it for the Flux Suite installer, run `package-windows.ps1`. It
builds, then puts the program, its Qt runtime, the Visual C++ runtime, the
DirectX shader compiler, the FFmpeg DLLs and the SDK in
`out/dist/windows-x64/Flux Broadcaster`, zips them, and prints the SHA-256
and size for `apps/flux-suite-installer/resources/manifest.json`.

## Layout

| Path | Contents |
| --- | --- |
| `src/engine` | The engine, plain C++ with no Qt: GPU device, render graph, compositor, scenes |
| `src/engine/sources` | Capture, camera, image, media, browser, NDI, WHIP, title and generated sources |
| `src/engine/media` | Media clock, NVENC, audio capture (WASAPI, ASIO) and mixer, AAC, muxers, output manager |
| `src/engine/shaders` | HLSL for the compositor and the NV12 conversion (compiled by fxc) |
| `src/ui` | C++ types exposed to QML (engine, outputs, monitors, GPU status) |
| `src/remote` | WebSocket server and the obs-websocket 5 remote control API |
| `src/engine/plugins` | Plugin loader |
| `sdk` | Plugin SDK: header, example plugin, documentation |
| `src/app` | Entry point |
| `qml` | The interface |
| `shaders` | GLSL for the interface's monitors and baked `.qsb` copies |
| `resources/icons` | Tabler icons (MIT), recoloured in QML |

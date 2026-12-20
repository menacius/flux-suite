# What's new since v0.8.60-alpha

## Flux Broadcaster 2027 - v.0.8.60-alpha — Development Version 24

This release adds a new application to Flux Suite, **Flux Broadcaster**, and a
**Stream Deck plugin** for it. Flux Broadcaster is for Windows. It is alpha
software: test it before you use it in a critical production.

## Before you install

- Graphics in Flux Broadcaster need Flux Motion Development Version 593. Update
  Flux Motion and the OBS plugin together with Flux Broadcaster.
- Update Flux Suite (the installer) to v.0.8.61-alpha first. An older installer
  cannot install the Stream Deck plugin correctly.
- Quit Stream Deck before you install, update or remove the Stream Deck plugin.

## New: Flux Broadcaster

Live production and streaming: scenes and sources that work like in OBS Studio,
on a Direct3D 12 engine, with Flux Motion graphics built in.

### Scenes and sources

- Scenes, layers, groups, scene collections and profiles.
- Sources: display, window and camera capture, image, media files and network
  streams, browser, NDI, WHIP input, colour, test pattern, audio input
  (including ASIO), audio output capture and Flux Motion graphics.
- Preview editing: move, size and crop; snapping to the edges and middles of
  the canvas; fill, fit, aspect lock and reset.
- Video filters (colour correction, chroma key, colour key, sharpen, blur, LUT)
  and FSR 1 upscaling per layer.
- A vertical canvas beside the main one.

### Transitions and keys

- Studio Mode with Cut, Transition, T-bar, quick transitions and Swap.
- Cut, Fade, Fade to Color, Swipe, Slide, Luma Wipe and Stinger transitions,
  with per-scene overrides.
- A Downstream Keyer for graphics and scenes, with groups that can follow
  scenes. Its Transitions row sets which keys stay over scene transitions and
  which lie under them.

### Graphics

- Graphics and Live Text Cues docks: cue, take out, playlist, persistence, data
  sources, variables and a template library.
- Cameras and Masks, with masks that show Broadcaster scenes.
- A separate graphics store for each scene collection.

### Audio

- A mixer with faders, mute, mono, pan and EBU R 128 loudness.
- Audio filters: gain, noise gate, compressor, limiter, expander, equaliser,
  polarity invert and noise suppression (RNNoise or Speex).
- Monitoring on up to four playback devices, and six audio tracks.

### Streaming and recording

- Any number of streams and recordings at the same time: RTMP/RTMPS, SRT, WHIP
  and HLS streaming, MKV or fragmented MP4 recording, ISO recording and replay
  buffer.
- NVIDIA NVENC encoding: H.264, HEVC and AV1.
- SDR 8-bit and 10-bit, HDR10 and HLG outputs.

### Production tools

- Screen projectors for program, preview and scenes, with optional timers.
- A built-in teleprompter.
- A Performance dock with graphs.
- Dockable panels with saved layouts, a command palette (Ctrl+K) and editable
  hotkeys.
- Remote control compatible with obs-websocket 5, including source filters.
- A C plugin SDK for audio filters, sources and remote-control requests.

## New: Flux Broadcaster for Stream Deck

- Needs Stream Deck 7.1 or later.
- Actions: Stream, Record, Replay Buffer, Replay Buffer Save, Output, Scene,
  Source Visibility, Filter, Audio Mixer, Audio Mixer Volume (also on dials),
  Media Source Control, Studio Mode, Transition, Scene Transition, Scene
  Collection, Profile and Graphic.
- To use it, turn on **Settings → Remote control** in Flux Broadcaster. On the
  same computer, the plugin reads the port and password by itself.

## Flux Suite installer

- Version 2027 - v.0.8.61-alpha.
- Flux Broadcaster and its Stream Deck plugin are in the catalog.
- The Stream Deck plugin is installed for the current user.
- Products made for one operating system are hidden on the others.

## Flux Motion — Development Version 593

- Each take or uncue of a live text cue is sent to Cuer, when Cuer is installed,
  with the title, source, row and column text.
- The Flux Motion renderer can serve graphics to Flux Broadcaster.
- Title files can be replaced safely while another Flux application reads them.

Flux Encoder is unchanged.

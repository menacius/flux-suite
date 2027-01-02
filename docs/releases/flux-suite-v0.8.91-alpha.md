# Flux Suite v0.8.91-alpha: what's new

Changes since v0.8.90-alpha of 28 December 2026. In Greek:
[flux-suite-v0.8.91-alpha-el.md](flux-suite-v0.8.91-alpha-el.md).

| Application | Before | Now |
|---|---|---|
| Flux Broadcaster | 2027 - v0.8.90-alpha | 2027 - v0.8.91-alpha |
| Flux Motion, OBS plugin, Stream Deck, Encoder, Installer | | Unchanged |

Flux Suite is alpha software: test it before you use it in a critical
production.

## Flux Broadcaster

### Virtual camera

- The program as the camera **Flux Broadcaster Virtual Camera**, with the
  master sound as **Flux Broadcaster Virtual Camera Audio**.
- Zoom, Teams, Discord and browsers only take a Windows microphone: for them,
  send the sound to a virtual audio cable (Settings → Audio → Virtual camera
  sound).

### Game capture

- A Game Capture source for any full-screen application or a chosen window,
  with the game's sound. OBS Studio does not have to be installed.

### Multiview and screenshots

- A multiview of the preview, the program and the scenes, on a display or in a
  window (Settings → Projectors → Multiview).
- Screenshots of the program or the preview, with a button or a hotkey.

### Recording

- A recording can be paused and resumed in the same file.
- Several audio tracks in one recording or SRT stream.
- Files split by length or size, and MKV to MP4 remux.
- File names from a template, with fields of graphics.

### Streaming

- A stream can be delayed.

### Media

- Subtitles for media sources, from files and from the tracks inside the video,
  text and picture ones.
- A playlist can be advanced by hand, with hotkeys.
- An automation condition for any media in a scene.

### Moving from OBS Studio

- "Import from OBS Studio…" in the workspace menu brings scenes, profiles,
  graphics and variables.

### Interface and development

- Dock windows can follow full screen.
- A developer guide for plugins and the remote control API (`sdk/GUIDE.md`).

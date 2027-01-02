# Flux Suite v0.9.0: what's new

Changes since [v0.9.0-alpha](flux-suite-v0.9.0-alpha.md). In Greek:
[flux-suite-v0.9.0-el.md](flux-suite-v0.9.0-el.md).

| Application | Before | Now |
|---|---|---|
| Flux Broadcaster | 2027 - v0.9.0-alpha | 2027 - v0.9.0 |
| Flux Broadcaster for Stream Deck | 2027 - v0.9.0-alpha | 2027 - v0.9.0 |
| Flux Encoder | 2027 - v.0.8.50-alpha | 2027 - v0.9.0 |
| Flux Motion | 2027 - v0.9.0-alpha | 2027 - v0.9.0 |
| Flux Motion Plugin for OBS | 2027 - v0.8.90-alpha | 2027 - v0.9.0 |
| Flux Vision | New | 2027 - v0.9.0 |
| Flux Suite Installer | 2027 - v.0.8.61-alpha | 2027 - v0.9.0 |

Flux Vision needs Flux Motion for graphics and virtual sets, and Flux Encoder
for export: update all of them together. Test the suite before you use it in a
critical production.

## Flux Vision

- A new application: a video editor with video and audio tracks, effects,
  transitions, captions, markers and plugins.
- Multicam clips open as a timeline of their own, with a track for each camera.
- Automatic cameras cut by who speaks, by the music, at a steady pace, or to the
  cameras that stand still.
- Graphics and virtual sets of Flux Motion are clips; their texts can be edited
  in the Texts panel.
- VST3 effects, and sound through Windows, WASAPI or ASIO.
- The razor shows with a line where it will cut and which clips, the linked ones
  too. With Shift it shows the cut on all the tracks.
- Exports through Flux Encoder, in HDR as well.

## Flux Encoder

- New look, like the other applications, with one Settings window.
- Exports the projects of Flux Vision.
- Settings choose the encoder that new items of the queue start with.

## Flux Motion

- New look, like the other applications, with one Settings window.
- The start window lists the recent projects and can search them.

## Flux Motion Plugin for OBS

- The ten template collections and the four virtual sets that came to Flux Motion
  with v0.9.0-alpha.

## Flux Broadcaster

- What is running (shaders, downloads, remuxing, speed test) shows at the right of
  the status bar; a click opens a list with the time left.
- Remuxing to MP4 can be stopped.
- The window opens on the display it was on the last time.

## Flux Suite Installer

- Flux Vision is in the list, and its projects open with a double click.
- The applications are in alphabetical order.

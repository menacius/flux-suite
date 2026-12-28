# Flux Suite v0.8.90-alpha: what's new

Changes since v0.8.80-alpha of 27 December 2026. In Greek:
[flux-suite-v0.8.90-alpha-el.md](flux-suite-v0.8.90-alpha-el.md).

| Application | Before | Now |
|---|---|---|
| Flux Broadcaster | 2027 - v0.8.80-alpha | 2027 - v0.8.90-alpha |
| Flux Motion | 2027 - v0.8.80-alpha (Development Version 595) | 2027 - v0.8.90-alpha (Development Version 596) |
| Flux Motion Plugin for OBS | 2027 - v0.8.80-alpha (Development Version 595) | 2027 - v0.8.90-alpha (Development Version 596) |
| Flux Broadcaster for Stream Deck | 2027 - v0.8.80-alpha | 2027 - v0.8.90-alpha |
| Flux Encoder | 2027 - v.0.8.50-alpha | Unchanged |
| Flux Suite Installer | 2027 - v.0.8.61-alpha | Unchanged |

Flux Suite is alpha software: test it before you use it in a critical
production.

## Before you update

- Update Flux Broadcaster, Flux Motion and the OBS plugin together.

## Flux Broadcaster

### Outputs

- Each output chooses its video encoder (NVENC, Media Foundation or x264) and
  the graphics card it encodes on.
- Encoding profiles for YouTube, Twitch, Facebook, Kick, vertical video and
  recording, and your own.
- An internet speed test in Performance stats, which suggests stream settings.
- A setting that keeps the computer awake.

### Sources and transitions

- Media sources play a playlist or a section of a file (In and Out), prepared
  in a section window while the show is on air.
- Camera settings as in OBS: driver windows, resolution, rate, format, colour
  and flip.
- Every transition but Cut has an audio fade style. Media plays until the
  transition is over.

### Interface

- Docks open in windows of their own.
- Online themes and plugins, from a signed list; raised buttons in themes, and
  themes chosen from a list.
- Virtual set graphics have their own category in Add Source.
- Performance stats keep warnings visible in their graphs.
- Plugins can have hotkeys of their own. The new Presentation plugin (Online
  plugins) plays PowerPoint, Impress and PDF files.

### Performance and fixes

- Fewer lost and repeated frames: the output no longer waits for the windows
  or for the disk, and reports the frames it had to repeat.
- Faster start, and less work for views that are shown nowhere.
- A setting for the ray tracing passes per frame (1 to 4).
- A graphic whose virtual set cannot be ray traced says which layer stops it.
- Camera and scene mask frame pacing.

## Flux Motion

- IES profiles for Point and Spot lights, with a preview in Light Properties.
- Responsive graphics: a 16:9 and a 9:16 design with shared cues.
- Shaders that compile for the first time show their progress, in the
  background.
- The 3D preference for supersampling no longer applies to live output, so
  rasterized virtual sets use far less of the GPU; screen-space reflections
  draw fewer streaks.
- The mouse wheel over the layer list no longer changes a layer's matte.

## Flux Motion Plugin for OBS

- IES lights and responsive 16:9 / 9:16 titles from Flux Motion.
- Graphics no longer freeze while the log file is written.
- Less processor work for scene masks, and even frame pacing.

## Flux Broadcaster for Stream Deck

- No changes in how it works; the version follows the suite.

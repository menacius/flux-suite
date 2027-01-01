# Flux Vision

The video editor of Flux Suite: sequences with video and audio tracks, the 2D
graphics and virtual sets of Flux Motion as clips, multicam, automatic cameras
and montage, effects, transitions and plugins. It exports through Flux Encoder.

## Building

```
cmake --preset vision-windows
cmake --build --preset vision-windows
```

It uses the engine of Flux Broadcaster (`flux-broadcaster-engine`), the ray
traced sets (`flux-render`), and Broadcaster's QML controls and themes, copied
at configure (the lists in `CMakeLists.txt`). Graphics are drawn by
`flux-motion-renderer`, found next to an installed Flux Motion or through
`FLUX_VISION_MOTION_RENDERER`. Tests: `flux-vision-{model,audio,motion,render}-tests`.

## Multicam clips

Choose the recordings in the project, right-click, **Multicam clip…**. A
double click on the clip in the timeline (or **Edit the multicam's timeline**)
opens it as a timeline of its own:

- each camera is a video track, and its sound an audio track, in step;
- moving, trimming, cutting, effects, transitions and levels there show in every
  shot of that camera, wherever the clip is used;
- a file put on a new track is one more camera (with the sound linked to it); a
  track removed is one less, and the other shots keep their camera;
- renaming a track renames the camera;
- hiding, muting and solo are only for looking and listening in that timeline;
- the cross on its tab goes back to the sequence.

With the cameras shown (Shift+0), a click on one there chooses its clip.

## Docks and keys

The docks are Flux Broadcaster's own (`DockManager.qml` and the files around it):
drag a tab to move, stack, tab or float it, keep layouts under **Layout**, lock them.
Captions, markers, history and scopes start hidden. Every command's keys are
under Settings > Keys.

## Captions, text and other programs

- **Text** is a clip drawn here; captions are a band of the sequence above its
  tracks, read from and written to SRT and VTT, and drawn in the export.
- A sequence goes to other editors as Final Cut Pro 7 XML or an EDL: cuts, levels
  and places, not effects.
- **Proxies** are smaller copies for editing; the export always uses the originals.

## Plugins

A plugin is a folder with a `plugin.json` in `plugins` of the data folder
(Settings > Plugins opens it), or a DLL made with the Flux Broadcaster plugin SDK
that offers video or audio filters. `plugins/flux-extras` is a full example.

```json
{
  "name": "My plugin", "version": "1.0", "author": "Me", "description": "…",
  "transitions": [{ "id": "ink", "name": "Ink", "shader": "ink.hlsl", "params": [
    { "key": "size", "label": "Drop size", "min": 1, "max": 20, "step": 0.5, "value": 6 }] }],
  "effects": [{ "id": "old-film", "name": "Old film", "shader": "old-film.hlsl", "params": [
    { "label": "Grain", "min": 0, "max": 1, "step": 0.01, "value": 0.4 }] }]
}
```

A parameter's `type` is `number` (the default) or `color` (`"value": "#ff8000"`),
and it may have a `unit`. Projects keep a plugin's things by folder name and `id`:
do not change them later.

### Transitions of your own

The shader has one function, the picture at `uv` when it is `t` (0 to 1) through:

```hlsl
float4 transition(float2 uv, float t) { return lerp(from(uv), to(uv), t); }
```

Colours are linear and premultiplied. There are: `from(uv)`, `to(uv)`,
`over(a, b)` (b over a), `blend(a, b, t)` (as the eye mixes), `hash(v)`, `aspect`,
`size` (pixels), `seconds` (the transition's length), and the parameters in order
as `p[0].x`, `p[0].y` … `p[2].w`. At `t` 0 it has to be `from`, at 1 `to`.

### Effects of your own

```hlsl
float4 effect(float2 uv) { return sample_image(uv) * float4(params.xxx, 1); }
```

`sample_image(uv)`, `width`, `height`, `time` (seconds, the same in every export)
and up to four parameters from 0 to 1 as `params.x` … `params.w`: Flux Broadcaster's custom
shader, so an effect works there too.

## For the project's files

`.fxvp` is JSON. Files next to the project are also kept by their relative place, so
a folder moved whole still opens. A copy for after a crash is written to
`recovery.fxvp` in the data folder.

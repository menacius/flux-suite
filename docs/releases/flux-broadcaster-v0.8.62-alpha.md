# What's new since Flux Broadcaster v.0.8.61-alpha

## Flux Broadcaster 2027 - v.0.8.62-alpha

Flux Broadcaster is alpha software: test it before you use it in a critical
production. From this release its version has no Development Version.

## Before you install

- Update Flux Motion and the OBS plugin to Development Version 594 together
  with Flux Broadcaster. Graphics also work with an older Flux Motion, without
  the improvements listed under Flux Motion below.

## Graphics

- Graphics play smoothly. The Flux Motion renderer now follows the canvas
  frame rate even when the rate was not known yet as it started (it stayed at
  60 fps on a 25 fps canvas).
- Each graphic is shown one frame after the renderer draws it. Before, a
  picture that arrived a few milliseconds late was replaced by the previous
  one, which showed as a stutter that no counter reported. Cues reach the
  program 40 ms later at 25 fps, and the graphic's sound is delayed as much.
- The Sources dock shows graphics that arrive late ("Graphics late: …").
  Each late or repeated picture is logged in
  `%TEMP%\flux-broadcaster-title-timing.log`, with a summary every 10 seconds.
- Editing a graphic opens Flux Motion at the canvas format. Graphics can be
  dragged from the Graphics dock onto the Sources dock.
- Live text shows the values of variables in italics. A title that changed
  after it went on air blinks a reload button.

## Scenes and sources

- Scenes as sources: drag a scene from the Scenes dock into another scene.
- Groups in the Sources dock can have filters of their own, applied to their
  sources drawn together.
- Image slideshow source: the images of a list or a folder, in order or
  shuffled.
- OpenEXR images.
- Media files decoded on the GPU are shown without a round trip through the
  CPU.
- Cameras, NDI and network streams play without judder. The Sources dock
  shows a source that delivers fewer frames than its mode, loses pictures or
  delivers them unevenly.
- Chroma key: spill suppression, solidify, edge colouring and a matte view.
  The black and white clip are range sliders.

## Monitors and interface

- Safe-margin and grid guides on the Preview and Program monitors, chosen and
  styled under Settings → Guides.
- An eyedropper in the colour picker takes a colour from anywhere on the
  screens.
- Under the monitors, the chosen source's file, device, graphic or scene can
  be changed without opening its settings.
- Each canvas is composited once for the outputs that scale it down, and the
  interface draws on its own GPU queue.

## Flux Motion — Development Version 594

- Extruded 3D Clock text builds the geometry of every digit ahead, starting
  with its first picture. The first second changes after a cue no longer
  hold up a frame.
- The renderer serving Flux Broadcaster sends rows changed on air on their
  own, draws only the graphics shown, and logs frames it submits late.

Flux Encoder, the Stream Deck plugin and the Flux Suite installer are
unchanged.

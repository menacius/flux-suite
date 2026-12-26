# Flux Suite v0.8.80-alpha: what's new

Changes since the versions published on software.omniatv.com on 22 December
2026. In Greek: [flux-suite-v0.8.80-alpha-el.md](flux-suite-v0.8.80-alpha-el.md).

| Application | Before | Now |
|---|---|---|
| Flux Broadcaster | 2027 - v.0.8.62-alpha | 2027 - v0.8.80-alpha |
| Flux Motion | 2027 - v.0.8.60-alpha (Development Version 594) | 2027 - v0.8.80-alpha (Development Version 595) |
| Flux Motion Plugin for OBS | 2027 - v.0.8.60-alpha (Development Version 594) | 2027 - v0.8.80-alpha (Development Version 595) |
| Flux Broadcaster for Stream Deck | 2027 - v.0.8.60-alpha | 2027 - v0.8.80-alpha |
| Flux Encoder | 2027 - v.0.8.50-alpha | Unchanged |
| Flux Suite Installer | 2027 - v.0.8.61-alpha | Unchanged |

Flux Suite is alpha software: test it before you use it in a critical
production.

## Before you update

- Update Flux Broadcaster and Flux Motion together: the way they talk to each
  other has changed.
- Ray traced virtual sets need a card with DXR 1.1 (RTX, RX 6000 or Arc).
  Without one, the sets of graphics are drawn the older way. The Virtual Set
  source always needs such a card.
- FSR ships with the applications. DLSS and Ray Reconstruction do not, because
  of NVIDIA's license.
- Sources and scenes now have unique names. In older collections, duplicates
  become "name 2".

## Flux Broadcaster

### Virtual sets

- New Virtual Set source: 3D studios with ray tracing, with soft shadows,
  reflections, bounced light and depth of field. Two sets: Newsroom and News
  Studio.
- Each presenter place and the set's screen show a scene, with a shadow, a
  floor reflection, light wrap and a colour match. The Newsroom's curved wall
  takes a live picture too.
- Cameras are chosen from tiles with a picture. In Studio Mode they go to the
  Preview first, and to the Program with Cut, Transition or the T-bar.
- Each camera has a move of its own (once, loop, back and forth, reverse) and
  its own position, zoom, depth of field and focus.
- A scene can show the source through a camera of its own.
- New Settings > 3D page: ray tracing, upscaling with FSR 3.1 or DLSS, and Ray
  Reconstruction.

### Effects and filters

- New blur, of better quality.
- New effects: shadow, glow and outline, shape mask, colour grade, 3D
  transform, bloom, denoise, a mask from another source, and your own HLSL
  shader.
- Stylised effects: emboss, edges, pixelate, posterize, cartoon, oil paint,
  vignette, chromatic aberration, film grain, old screen, glitch, wave and
  mirror.
- Sharpen also has an adaptive method, without halos.
- Chroma key: a smoothness setting for the matte.
- Blending modes for each source in each scene: Normal, Additive, Subtract,
  Screen, Multiply, Lighten and Darken.

### Transitions

- Timing, sound mixes and settings as in OBS, with its 34 Luma Wipe images.
- Stinger: track matte, preload to RAM, more audio fades, and an editor with a
  preview and a time line.
- Transition table: the transition and its duration by the scene or camera that
  leaves and the one that comes.
- Each layer of the downstream keyer has its own transition and duration.

### Sources, scenes and Preview

- New Add Source window (Ctrl+N), with a preview while the pointer is over a
  source. As in OBS, a source is shared by every scene that has it.
- The Preview works as in OBS: rotation, seven bounding box types, box
  selection, snapping to other sources too, and a lock.
- Scenes can be hidden and marked with a colour. Scenes, sources and keyer
  layers are reordered by dragging and renamed in place.
- Optionally, hidden sources are closed, which frees CPU and GPU.
- Media files can start at the transition point, stop by the same rule, and
  play only their picture or only their sound.
- Device names of your own in Settings > Devices.

### Scene Automations

- Many new conditions, among them: program running, date, timer, mouse,
  displays, clipboard, file, folder, audio level, graphic on air, virtual set
  camera, performance and variables.
- New actions, among them: filters, volume, keyer, graphics, run a program, web
  request, write a file, another macro, and five actions for virtual sets.
- Scene and source actions choose their transition.

### Streaming and performance

- Every running output shows how long it has run, and the Go Live icon shows
  the quality of the connection.
- Settings > Connection: whether, when and how often a stream reconnects, also
  when the connection stays poor.
- Performance: a network graph, network adapters, GPU memory, and GPU time with
  the graphics included.

### Appearance and language

- Greek, in Settings > General > Language.
- Dark, Light, System or your own JSON themes, and an interface size of 80 to
  200 %.
- Windows can be maximised.
- The template library shows templates in motion.

### Plugins and remote control

- Plugins can add docks, settings pages, video filters, actions and automation
  types. Each plugin has a switch in Settings > Plugins.
- The remote API controls slideshows and virtual set cameras.
- New Android app for the teleprompter, in English and Greek. It is in the
  source code (`apps/flux-teleprompter-remote`), not in the installer.

### Fixes

- A camera's sound is no longer hoarse.
- No frames are missed when a hidden media file is shown again.
- In Scene Automations, delete and move act on the row you chose, and a macro
  goes on after its own scene switch.
- Play right after a seek in a paused file works.

## Flux Motion

### Virtual sets and live pictures

- The virtual sets are rebuilt with realistic rooms, furniture and materials,
  and Virtual News Studio is new.
- Ray tracing with a better denoiser, FSR 3.1 or DLSS and Ray Reconstruction,
  in Preferences > 3D.
- Live scenes on the surfaces of 3D models, and a new Curved Screen object.
  They work without ray tracing too.
- The curved walls of Virtual Newsroom, News Studio and Talk Lounge take a live
  scene.
- Scene masks are sharper in close shots.

### Editing in 3D

- Lights, cameras and empties are drawn on the canvas as 3D objects, with a
  gizmo as in Blender.
- Navigating in the Active Camera view moves the camera itself, with undo and
  keyframes. New Navigate tool (N), Fly/Walk (Shift+N) and "Camera to This
  View".
- A model's materials can be edited one by one.

### Files and Blender

- .fxmp packages keep the materials, textures and fonts of their models.
  Importing packages with files on Windows is fixed.
- Blender scenes follow sharp edges and Smooth by Angle, with more accurate
  emission, textures and colours.

### Fixes

- A mask no longer keeps a frozen picture after its scene is removed.
- An emptied text no longer switches off ray tracing.
- Fewer late frames when a graphic goes on air in Broadcaster.

## Flux Motion Plugin for OBS

- Live scenes on the surfaces of 3D models, chosen from the source's
  properties, the Cameras and Masks dock and the joystick controls.
- The new virtual sets, ray tracing, and the fixes for frozen pictures and
  emptied texts, as in Flux Motion.

## Flux Broadcaster for Stream Deck

- New keys: Playlist, Slideshow, Virtual Set Camera and Virtual Set Camera
  Adjust (also for dials).
- The settings page no longer stays on "Connecting..." in Stream Deck 8.

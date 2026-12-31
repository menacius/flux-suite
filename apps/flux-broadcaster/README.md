# Flux Broadcaster

Live production and streaming for Flux Suite: scenes and sources like OBS, on a
DX12 engine, with Flux Motion built in and any number of simultaneous streams
and recordings.

The plan is in [docs/architecture/FLUX_BROADCASTER_PLAN.md](../../docs/architecture/FLUX_BROADCASTER_PLAN.md).

## Status

Phases 3 (multiple outputs, canvases, HLS) and 4 (Flux Motion titles: tick-aligned cues, cue rows, title sound, live store reload) done; phase 5 colour and HDR and FSR 1 upscaling done (Maxine and Vulkan wait for their SDKs); phase 6 (docks, palette, remote control API, plugin SDK, installer) done. Version 2027 - v0.9.0-alpha.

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
  The mixer shows every source with sound: meter, fader in dB (both from
  +12 to -60 dB, at the same heights), mute; the
  gear opens the source's Audio page (sync offset, monitoring, filters). The
  master shows the loudness (EBU R 128: momentary, short-term, integrated
  LUFS; click to reset). A channel that peaked shows its highest
  level in red until it is clicked, or until the time set in Settings →
  Audio has passed. 48 kHz stereo, AAC-LC.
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
- The master has audio filters too (its gear in the mixer): on everything the
  outputs hear, on every track, before the master's fader. They are kept with
  the profile. The monitored master is heard through them.
- Colours are chosen with Flux Motion's colour picker, in the Broadcaster's
  theme: saturation/brightness field, hue and opacity strips, before/after
  chip, hex, RGB or HSB numbers, recent colours and the Open Color library.
- Audio monitoring, as in OBS: each channel is off, "monitor only" (not in
  the outputs) or "monitor and output", after its fader and mute. Up to four
  playback devices, named in the mixer's headphones menu (or Settings →
  Audio) and kept with the profile; each source chooses which of them it
  plays on (its audio settings, or its headphones in the mixer), the first
  one unless chosen otherwise. Desktop audio is not played back into the
  device it is captured from. The master strip also monitors the master
  (every channel, as the outputs hear them) and the preview (in studio mode,
  the titles of the preview scene), both on the first device.
- Sync: video and audio are stamped on one clock (QPC). Device clock drift
  is corrected one sample at a time.
- Settings (the gear in the header, Ctrl+, or the palette): ask before
  closing while an output runs, open maximised, how often scene thumbnails
  are drawn again (live, 1 s, 5 s, 30 s; refresh now), unloading hidden
  sources (a source whose layers are all hidden is closed and opened again
  when shown; graphics, nested scenes, sound sources and what the keyer or a
  stinger uses stay open), the folder for new
  recording and replay outputs (`settings.json` in the data folder); the
  main canvas size and frame rate (not while an output runs); the
  monitoring device and the master and preview monitors; studio mode and
  the transition; hotkeys and layout; reloading the Flux Motion titles; version
  and the data folder. Settings, an output's settings, a source's settings
  and the hotkeys are windows of their own: the program keeps running and
  can be used behind them. They can be maximised, and open again as they were
  closed.
- Add Source (Ctrl+N, or + in the Sources dock) is a window like the template
  library: the kinds of source on the left, the sources there are in the middle,
  and on the right the new source's name and file, or the
  scenes the chosen one is in. A source is one thing in every scene that has it,
  as in OBS: adding it again, or a graphic or scene that is a source already,
  makes no copy. Sources and scenes share their names, and no two have the same
  (older collections get "name 2").
- Both windows have the docks' view button: a list, a list with thumbnails or a
  grid, and the size. A source moves while the mouse is over it (a file that
  waits for the program plays meanwhile, unless it is on air), and so does a
  graphic or a template: a Flux Motion renderer of its own draws it, apart from
  the one that draws the graphics on air.
- Sources: Properties shows the selected source alone, live, above its
  transform. A source's settings (double-click it, its gear, or Settings in
  Properties) show it too, rename it and change what it shows: the display,
  window or camera (with stop, start and restart: a stopped device is
  released and stays stopped in the collection), the cursor and capture
  format, an image's file, a colour. A camera's are OBS's: the driver's own
  windows (Configure video, Configure crossbar), the resolution, rate and
  format it opens in (automatic, or chosen among the modes it has), colour
  space and range, flip, its delay, whether it keeps in step with the other
  cameras, and closing it while nothing shows it.
- A media source plays a file, a section of it (from an In to an Out), or a
  playlist of files and sections: drag to put them in order, drop files from
  Explorer among them, double-click to play one now; also in the source's card
  in Media Controls, where each card also shows the section that plays and
  opens its source's properties. The scissors open the section window: the file is opened
  a second time there, with its own timeline, frame steps and sound on the
  monitoring device only, so a section is prepared while the show is on air.
  A change of the list or of a section never interrupts what plays: a section
  that has the place playing in it applies at once, another on air from the
  next pass (off air at once), and an item taken off the list while on air
  plays out first. In the collection a section is the settings `in` and `out`
  (seconds, `out` 0: the end), and in `playlist` a line of path, in and out
  with tabs between them.
- Scene collections (scenes and sources, `collections/<name>.json`) and
  profiles (canvas size and frame rate, outputs, audio channels, the
  monitoring device and the accounts,
  `profiles/<name>.json`), as in OBS: the two selectors under the name in the
  header switch, create, duplicate, rename, remove (to the recycle bin),
  import and export them; not while an output runs. `workspace.json` keeps
  which are in use. The first run copies the old `scene-collection.json` and
  `outputs.json` in as "Untitled". Stream keys are encrypted with Windows
  DPAPI.
- A graphic with a virtual set that one of its layers keeps off the ray tracer
  (a matte, an effect, transparency) says which one and why, in Sources and in
  its settings, and Flux Motion's editor in its status bar: the whole set is
  rasterized then, many times as heavy for the GPU.
- The first time shaders compile (graphics, custom shaders), the status bar shows
  which one of how many and the percentage. The output does not wait for them.
- Lights with IES profiles made in Flux Motion shine by them in graphics and
  their virtual sets. The profile is in the title: nothing to install or find.
- Virtual Set sources are 3D studios ray traced on the engine's device
  (`packages/flux-render`, DXR 1.1: an RTX, RX 6000 or Arc card): soft shadows,
  two bounces of global illumination, reflections and a studio lens (depth of
  field, a slight glow). The source's Camera
  setting moves between the set's presets; a still shot converges and then
  costs little. Each presenter place and the wall screen of the set can show a
  scene (for example a camera with its chroma key filter), with a soft shadow,
  a floor reflection, light wrap, contact shadow and a colour match to the
  set's lamps. There are two sets: Newsroom (dark, with an LED video wall) and News
  Studio (daylight, with a panorama window).
  `FLUX_BROADCASTER_VIRTUAL_SETS` names another folder for the models.
- Settings, 3D sets how ray traced sets (the source and those of Graphics)
  are drawn. Upscaling draws them with fewer pixels and brings them to full size
  with AMD FSR 3.1 (any card) or NVIDIA DLSS (RTX), from Full size to Ultra
  performance; live pictures stay at full size, and once the camera rests the
  picture sharpens to full detail. Ray Reconstruction (RTX) leaves the noise of
  the ray tracer to DLSS while the camera moves; without it the app's own
  denoiser does that. FSR ships with the app. DLSS does not, because of its
  license: it is there only in a build made beside the DLSS SDK
  (`FLUX_DLSS_ROOT`).
- A set's cameras are tiles with a picture, in its settings and in the Cameras &
  Masks dock: a click shows the set through one, its gear opens its card without
  showing it. In studio mode the click puts the camera in the preview, as a
  scene's does, and Cut, Transition or the T-bar takes it to the program with
  the chosen transition (also between two cameras of the scene on air); with
  Swap on, the camera that left waits in the preview.
- Cameras of virtual sets and 3D graphics play their own moves, each on its own
  clock whichever camera is on air: once, in a loop or back and forth, forwards
  or in reverse, at any speed, started by hand or when the camera comes into
  the program. Position (left/right, up/down, forward), pan, tilt, zoom, depth
  of field and focus are adjusted per camera on top of the move and saved with
  the source. They are in the source's settings, the Cameras & Masks dock,
  Hotkeys, Scene Automations (below),
  the remote control API and the Stream Deck plugin. A scene can show a source
  through a camera of its own ("Camera in this scene" in the Sources dock).
  Every camera of a set draws from one copy of its models and textures; a
  camera has only its own picture and history. Sets are loaded when the
  collection opens, also those of scenes not shown, with at least two cameras
  each drawn ahead (more where the card has memory to spare, none where it is
  short), so that a camera's first opening costs no frame. A pick in a scene
  that has a camera of its own changes that scene's camera.
- GPU / frame in the Performance dock is the time of the Broadcaster and of the
  Graphics renderer together; its tooltip has each.
- Media sources play a file (MP4, MKV, MOV, WebM and others; loop, pause,
  seek) or a network stream (SRT, RTMP, RTSP, UDP, HTTP and HLS; it opens
  again when it drops), decoded on the GPU when the codec allows. NDI 6
  sources are found on the network; the NDI runtime is loaded when first
  needed (`NDI_RUNTIME_DIR_V6`).
  A media file source starts at once, when its scene enters the program, at
  the transition point (a stinger's, a fade to colour's full colour, else
  halfway), or after the transition to the program; until then it waits on its
  first picture. When it leaves, it plays until the transition is over. Files are read into memory first (the default; can be turned off).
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
  pointer, window without a title bar, reopening projector windows at the next start.
- Multiview: the preview, the program and the scenes on a display or in a
  window (Settings → Projectors → Multiview: layout, frame rate of the scenes,
  names, on-air frames, which scenes). A click on a scene switches to it.
- Screenshots of the program or the preview: the button over each monitor or a
  hotkey. PNG at the canvas's size, in Pictures/Flux Broadcaster unless another
  folder is chosen (Settings → General).
- Several audio tracks in one recording, replay or SRT stream: each chosen
  mixer track is a sound stream of its own (RTMP and WHIP carry one).
- Recordings split by length or size, with nothing lost between the files;
  MKV to MP4 remux, automatic or for chosen files.
- Browser sources can be clicked and typed into (Interact), and any web page
  can be a dock of the window (Layout → Browser docks).
- A window for the collection's missing files: find them one by one or in a
  folder, or remove their mentions.
- Safe mode: without plugins, VST3 effects and browser docks. Offered after
  the program did not close properly, in Settings, or with `--safe-mode`.
- RIST, sending (a stream output, with AES encryption) and receiving (a
  media source with a rist:// address).
- NVIDIA noise and room echo removal as an audio filter, on an RTX GPU with
  NVIDIA's Audio Effects redistributable installed (not shipped with us).
- NVIDIA video filters, on an RTX GPU with NVIDIA's Video Effects
  redistributable installed (not shipped with us): background removal or blur
  (from 512 × 288), artifact reduction, video noise removal and super
  resolution. The filtered picture runs a few frames behind.
- Date and time in the status bar (Settings), always or only in full screen.
- Layer scale filtering: point, bicubic, Lanczos and area besides bilinear
  and FSR 1.
- Stream delay, up to 900 s.
- VST3 effects as audio filters, with their own windows (the SDK in
  `Deps/vst3sdk`, or `FLUX_VST3_SDK`; VST2 is not supported).
- Sidechain: the compressor, expander, noise gate and VST3 effects can listen
  to another source (music ducking under a microphone).
- Media playback speed, 10 to 400%, with or without the pitch kept, and frame
  blending between a file's pictures.
- File names from a template: date, time, output, scene, collection, profile,
  resolution, part number and the fields of graphics (`{Graphic.Field}`); a
  `/` makes a folder.
- Performance stats dock: graphs of CPU, GPU, memory and GPU memory use, the
  program's and the computer's, engine rate against the canvas's, GPU and CPU
  time per frame against the frame's budget, missed and skipped frames; a
  network streaming graph of the last five minutes (each stream output's bit
  rate and target, the computer's whole upload, frames dropped on the network,
  reconnections; hover for a second's values); a moment that was a warning or
  over the limit stays yellow or red in its graph; the network adapters' upload
  and download; how long the program has run; free disk space and how long it
  lasts at the recording rate.
- Transitions, as in OBS (dock "Scene Transitions"): a list you add to, remove
  from, rename and set up — Cut, Fade, Fade to Color, Swipe, Slide, Luma Wipe
  (OBS's 34 wipe images, softness, invert) and Stinger, with OBS's settings,
  defaults, timing and sound mixes (durations 50 to 20000 ms). A stinger is a video
  over the change (stretched over the canvas), with its transition point (ms or
  frame), audio transition In (ms after its start by which the old
  sound is silent) and Out (ms before its video's end from which the new one
  comes in; 0: by the point), monitoring and volume; transparency works with ProRes 4444, QuickTime
  Animation or PNG in a .mov (the FFmpeg in use has no libvpx, so a .webm
  shows without it). As in OBS, a stinger can have a track matte (side by side,
  stacked or mask only, invertible) and can be preloaded to RAM (decoded). Studio mode has
  Cut, Transition, the T-bar, quick transitions and Swap; a scene can override
  the transition (its right-click menu). Fade to black is a quick transition
  and a hotkey. The transition table (the dock's table button or the
  scene collections' menu, as OBS's Transition Table plugin) sets the transition and its duration by the scene
  that leaves and the one that comes, and the same between the cameras of each
  virtual set or graphic with cameras: the exact pair first, then from it to
  any, then from any to it (for a scene, its override), then the transition in
  use. Between scenes, their own rule goes before the cameras'. Quick
  transitions and Cut do not ask it. It is kept with the scene collection and
  has hotkeys for on and off. Every transition but Cut has an audio fade
  style: fade out then in, fade out then cut, cut then fade in, or crossfade.
  Sources that both scenes have keep their sound as it is, except in a stinger
  with an audio transition In or Out.
- Sources, as in OBS: create new or add an existing one; Ctrl and Shift
  selection, dragging, groups, colours, show and hide transitions, copy and
  paste (reference or duplicate, transform, filters), the Transform menu, and
  moving, sizing, turning (the round handle) and cropping (Alt) on the preview,
  with OBS's keys: dragging from an empty place chooses what the box touches, a
  second click goes to the source underneath, and handles past the canvas can be
  reached. Bounding boxes (Properties, or the source's menu) are OBS's seven,
  with the source's place in the box and cropping to it; without one, a source
  that changes size keeps its scale. Under the picture, for the
  chosen source: snapping (to the canvas and to other sources; a right click
  beside the sources chooses which, hides the distances to the edges or locks the
  preview), fill, fit, lock aspect and reset. There is no undo.
- Audio tracks: each source with sound goes to any of tracks 1–6 (its Audio
  page), and each recording or stream output takes one track. Outputs show
  their short-term loudness (LUFS). Noise suppression (RNNoise or Speex) is
  an audio filter.
- Blending modes (a source's right-click menu, its Settings window, or
  Properties): Normal, Additive, Subtract, Screen, Multiply, Lighten and
  Darken, as OBS's, per source in each scene, mixed in linear light.
- Scaling (Properties → Scaling): a layer drawn larger than its source can
  use FSR 1 (EASU and RCAS, with a sharpness setting) instead of bilinear.
  On a 1080p image in a 4K canvas it measured 34.6 dB PSNR against 33.0 dB
  for bilinear, for about 0.3 ms more GPU time per frame.
- Remote control (Settings → Remote control, off by default): the
  obs-websocket 5 protocol on port 4455 with a password, so Stream Deck,
  Companion and OBS scripts work. The requests are listed in
  [FLUX_BROADCASTER_REMOTE_API.md](../../docs/architecture/FLUX_BROADCASTER_REMOTE_API.md).
- Stream Deck: the [Flux Broadcaster plugin](../../plugins/streamdeck/README.md)
  (in the Flux Suite installer) has keys and dials for all of the above.
- Scene Automations have an action for each thing done with a virtual set (a
  Virtual Set source or a graphic in 3D): change camera (at once, with a
  transition, in the preview or only in one scene; also the next or previous),
  move the camera, movement settings, framing and lens, pictures and set. A
  line under each says what it does. Macros with the older single "Virtual set
  camera" action are read as these.
- Plugins: DLLs in `plugins/` next to the program or in the data folder add
  filters, sources, docks and remote-control vendor requests through a C
  interface. See [sdk/README.md](sdk/README.md). Settings → Plugins lists them
  with a switch each: one that is off is not loaded from the next start
  (settings.json, `pluginsDisabled`). A plugin with sources is a kind of its
  own in Add Source, with its name and icon.

Interface (phase 6):
- The Graphics and Live Text Cues docks have their buttons in the header, in
  the Scenes dock's order. Graphics: View (list, thumbnails, grid and size;
  `views.graphics` in layouts.json), visible titles only, Delete, Add; search
  and the list below; everything else in a title's context menu. Live Text
  Cues: Move up and down, Import (data, export, external data, variables),
  Settings, Delete, Add; one row per cue with its cue button (again: uncue), a
  check box and the values (double-click to edit); Playlist, countdown and
  Persistence under them (hold or right click for their menus). Store edits go through the title server, so they need this version of
  Flux Motion's renderer. A click edits a cell and a right click opens the OBS
  cell menu (clipboard, variables, data binding). Column widths are dragged at
  the header border and kept per title.
- Downstream Keyer: graphics and scenes held over the program, through its
  transitions (its "Transitions" row, always on, is where the scene
  transitions are: move it to choose which keys stay over them and which lie
  under, changing with the scenes), on the program of every canvas and its outputs; the preview does
  not show them. + adds one, its switch puts it on air with a fade (the time is under
  the list), the first of the list is on top. A keyed graphic is a title
  source of its own: switching it on cues it, switching it off lets it play
  out first. A keyed scene is drawn layer by layer over the program (with the
  filters of its sources, not the scene's own). Scene keys that were on come
  back on; graphics wait to be switched on.
  Keys can be put in groups (+ → New group): a group goes on and off as one,
  by its switch or with the scenes assigned to it (the scene button on its
  header): on when one of them goes to the program, off when the program
  leaves them. A scene or graphic that two groups hold stays on screen
  between them.
- Each scene collection has its own graphics, live text cues, variables and
  data sources: a Flux Motion store of its own (`titleScope` in the
  collection). Collections from before take a copy of the shared store the
  first time they open; a new one starts empty, and a duplicate gets a copy.
  The editor opened from the Broadcaster edits the collection's store; one
  started by itself does not (move titles with export and import).
- Settings → Projectors shows the displays found, with a live picture of each; a display can show the
  program, the preview or a scene, full screen, at once and at every start.
- Teleprompter (the OBS O-Prompter plugin, built in): its dock has a live
  view, play and pause, a progress bar with the markers ("#marker Name"
  lines), speed and text size, and the script (write, import, save, load from
  an Etherpad or text address). Settings → Teleprompter has the look, mirror
  and flip for autocue glass, a progress bar and an overlay on the screen,
  the pause while a microphone is off, and a remote control on the network
  (off by default; the Remote for Flux Broadcaster Teleprompter app for
  Android, in `apps/flux-teleprompter-remote`; TCP 4457 and UDP 4458).
  A display shows it from Settings → Projectors; hotkeys can be set for it.
  The script is each scene collection's own; the settings are the app's
  (teleprompter.json).
- Projector timers (Settings → Projectors → Timers, off by default; the OBS
  Overtime plugin, built in): streaming and recording time and a media file's
  elapsed and remaining time, drawn over projectors, never on the program or
  an output, with end-of-file and periodic warnings. The files timed are those
  with "Time on projectors" on in their source settings.
- A title source has the OBS source's own options, in its settings window:
  cue the first row once the transition into the program has ended (the title
  is off until then and is taken off after it leaves), uncue before a scene
  transition (the change waits for the outro), the camera it is shown through,
  and the scenes its Scene Masks show (position, zoom, fit, anchor, move with
  the mask, keep within bounds).
- The Cameras & Masks dock (a tab beside Performance by default) has the
  cameras and masks of every title source, and the cameras of Virtual Set
  sources, with a frame through each camera and its controls.
  A mask shows a Broadcaster scene: the engine composites it on the main
  canvas into textures shared with the title server, so its sources run, and
  are heard, while the title is cued on the program. It needs Flux Motion's
  renderer of this version (protocol 4).
- Command palette (Ctrl+K, or "Commands" in the header): every action by
  name, including each scene, output, title and cue row, with its hotkey.
- Hotkeys (Settings → Hotkeys and layout), as in OBS: any number of
  combinations per action, filters by name and by key, push-to-talk and
  push-to-mute, and a choice of when they work (always, only with the
  Broadcaster focused, only with another program focused). There are actions
  for the broadcast and each transition, each output, each scene and the
  showing and hiding of its sources, sound, media, the downstream keyer, the
  teleprompter and each graphic (cue, uncue, next, previous, each cue row,
  cameras). Keys may be mouse buttons 3 to 5, the numeric pad or modifiers
  alone. Combinations the user sets work from other programs too; the standard
  ones only in the main window, unless "Standard keys also work from other
  programs" is on (off by default): Ctrl+1 to Ctrl+9 scenes, Space/Enter
  transition/cut in studio mode, Ctrl+Shift+M studio mode, Ctrl+Shift+L go
  live, Ctrl+Shift+R record, Ctrl+Shift+B save replays, Ctrl+N add source,
  Ctrl+Shift+N add scene. Those of scenes, sources, transitions, keys and
  graphics are kept with the scene collection, those of outputs with the profile, the rest in
  `layouts.json`.
- Each output can be disabled (the switch on its card): nothing starts it. A
  canvas output can leave out the downstream keys ("Downstream keys in the
  picture" in its settings): a clean stream, recording or replay, composited
  and encoded on its own. The keys' sound stays in its audio track.
- Docks: every panel has a title bar to drag it by and a close button (×). Drop it
  on the left, right or bottom area, between other docks, on the middle
  of a dock to make tabs, or on a dock's edge across the area to stack them:
  one under the other in the bottom area, side by side in the left and right
  ones. Drag a tab along its tabs to change their order. Tabs show text, an icon
  or both, and sit on any side (right-click a tab, which also detaches it or takes
  it out of a stack). Lock Layout, in the Layout menu, hides the close buttons
  and stops dragging; sizes can still be changed. The Layout button in the header shows or hides
  docks, saves the layout as a named profile, applies or deletes profiles,
  resets it, and opens the hotkeys. Layouts, profiles and the app's hotkeys
  are in `layouts.json` next to the collection (`FLUX_BROADCASTER_LAYOUTS`
  overrides the path).
- Scenes dock views (its view button): a list, a list with thumbnails, or a
  grid, with a size slider. While thumbnails are shown, the engine draws one
  scene every fourth frame in turn at up to 320 px, reads it back, and the
  interface shows it through `image://scenes/<id>`.
- The app icon is the Flux Suite icon in blue, and blue is the default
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
  cadence and sync between devices; its header lists the modes the device offers
  and the one chosen. Live sources (cameras, NDI, network streams) smooth their
  frame times to the even grid the source runs at (`frame-cadence.h`), so the
  picture changes at a steady cadence. Each is also judged over the last 5 s
  (`frame-health.h`): a rate below what its mode claims, lost pictures or
  silence show in red or yellow next to the source, and as a `[health]` line on
  stderr when the level changes.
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
  name>` turn on the media and ASIO checks of `flux-broadcaster-tests.exe`;
  `FLUX_TEST_RAMP` and `FLUX_TEST_COVER` (30 s files whose sound is t / 40, the
  second a sound file with a cover) those of sections and playlists,
  `FLUX_TEST_SILENT_CAMERA` (a virtual camera's name) that a camera without
  pictures closes. Parts of test names as arguments run only those.
- Plugin loading is logged to `%TEMP%\flux-broadcaster-plugins.log`.

To check sync, put the test pattern in program and add the test tone: the
pattern flashes a white square during the first 100 ms of every second, the
same moment the tone beeps.

## Wizards

On a new install the setup wizard opens with the window: language and theme,
canvas and frame rate, stream (platform, key, and an encoding chosen by a
speed test), recording, sound, and the scenes to begin with. It works on the
scene collection and the profile in use, and applies everything at its last
step; "Skip the wizard", or closing its window, leaves them as they are.
Settings > General runs it again (`setupPending` in `settings.json` is what
opens it at the start).

The scenes can be dressed in a collection of graphics, a series of the template
library: all its graphics go to the Graphics dock, a scene with one camera gets
its lower third, one with two pictures its layout with their scenes in the
windows (when the collection has one that suits), and its holding or full screen
becomes a scene of its own. Names and marks stay out of sight until cued;
layouts and full screens come with their scene. Stingers and virtual sets are
not part of it.

"New..." in the menus of the scene collection and the profile opens a wizard
too. Skipping that one makes an empty collection, or a profile with the usual
outputs, under the name given; closing its window makes nothing. The parts are
`qml/Wizard*.qml`, shared by `SetupWizard`, `CollectionWizard` and
`ProfileWizard`.

## Themes and interface size

Settings > Appearance picks the theme (System, Dark, Light or one of your own)
and the size of the interface (80–200 %, on top of Windows' display scale; it
applies from the next start, through `QT_SCALE_FACTOR` unless that is already
set).

A theme of your own is a JSON file in `<data folder>/themes` (`name.json`, or
`name/theme.json` with an icon folder beside it). It needs only what differs
from the theme it `extends` (`dark`, `light` or `user:<file name>`);
"Make a copy to edit" writes one with every value. The app reads it again as
soon as it is saved.

```json
{
    "name": "Violet",
    "extends": "light",
    "dark": false,
    "colors": { "accent": "#7c3aed", "accentHover": "#6d28d9", "selection": "#ede4fd" },
    "fonts": { "family": "Segoe UI", "mono": "Cascadia Mono", "size": 13, "small": 12 },
    "shape": { "roundness": 0.5 },
    "icons": { "folder": "icons", "stroke": 1.5 }
}
```

`colors` takes the names of `qml/Theme.qml` (every one is in
`resources/themes/dark.json`); `shape.roundness` multiplies every corner (0
square, 1 as built in); `icons.folder` holds SVG files that replace the
built-in icons of the same name (`resources/icons`), and `icons.stroke` is the
width of their lines (built in: 2). See `src/ui/theme-manager.h`.

## Online themes and plugins

Settings > Appearance > Online themes and Settings > Plugins > Online plugins
download, update and remove what Flux Suite publishes. The list is signed with
the update feed's key and each package is checked against its SHA-256. A theme
is ready at once; a plugin is put in place at the next start. Publishing and
testing a list: `infrastructure/content-catalog/README.md`.

## Virtual camera

The **Virtual Camera** button in the header (also a hotkey, the command palette
and the remote API) offers the program to Zoom, Teams, Discord, browsers and
other programs as the camera **Flux Broadcaster Virtual Camera**. It is a
DirectShow camera (`flux-virtualcam.dll`), registered for the current user the
first time it starts, without administrator rights. It offers NV12 and YUY2 at
the canvas's size, 1280×720 and 640×360. It shows grey while the Broadcaster is
not sending.

Its sound is the master, as the outputs hear it: a second DirectShow device,
**Flux Broadcaster Virtual Camera Audio**. Zoom, Teams, Discord and browsers
only take a Windows microphone, so for them install a virtual audio cable,
choose its input in Settings → Audio → Virtual camera sound, and pick its
output as the microphone there.

32-bit programs cannot open the camera, and the Windows Camera app, which does
not read DirectShow cameras, does not list it.

## Pausing a recording

**Pause** beside Record (or on a recording's card, a hotkey or the remote API)
holds every recording; **Resume** goes on in the same file. What happens in
between is left out, and the file's duration does not count it. Recording
resumes at the next keyframe, so it can take up to one keyframe interval.
Streams and replay buffers go on as before.

## Game capture

The **Game Capture** source takes a game's frames from inside it, as OBS does:
any application that is full screen in front, or a chosen window. Direct3D 9
to 12, OpenGL and Vulkan go through OBS's hook. The game's sound can come with it.

OBS Studio does not have to be installed: the Broadcaster ships OBS's signed
hook, injector and offset programs (GPL-2.0 or later), which anti-cheat systems
know, in `game-capture` beside the program. Where OBS Studio is not installed,
their Vulkan layer is registered for the current user. The build takes them
from `FLUX_GAME_CAPTURE_FILES` (by default `Deps/obs-game-capture`). The mouse
pointer is not drawn into the picture. A game run as administrator needs the
Broadcaster run as administrator too. Tested with Direct3D 11 and OpenGL.

## Video encoders and graphics cards

Each output chooses its video encoder and the graphics card it encodes on, in
its settings. Automatic uses NVENC on the card that renders, then the other
hardware encoders, then x264.

- NVENC: H.264, HEVC, AV1. On the rendering card no frame leaves the GPU.
- Through Windows (Media Foundation): the hardware encoder of an AMD, Intel or
  NVIDIA card.
- x264: H.264, 8-bit SDR, on the processor.

Encoding on another card than the rendering one copies each frame through
system memory, on a copy queue and a thread of the encoder's own.

## Windows of docks

A dock opens in a window of its own from the Layout menu (also from its tab's
menu and the command palette), or by dragging it outside every window. The
window opens over the main one; its place is kept with the layout. Closing it
takes its docks back. It draws with a graphics device of its own.

## Encoding profiles and the speed test

An output's settings offer encoding profiles: built-in ones for YouTube,
Twitch, Facebook, Kick, vertical video and recording, and the user's own
("Save as…" keeps an output's settings, "Manage…" makes, copies, changes and
removes them; `encoding-profiles.json` in the data folder). Choosing one copies
its size, codec, rate control, preset, keyframe interval and audio bitrate
into the output. The frame rate stays the canvas's: a profile has a bitrate
for up to 30 fps and one for 50/60, and an output still as its profile made it
follows the canvas when its rate changes.

The Performance stats have a "Speed test" button: latency, download and upload
against speed.cloudflare.com (only made-up bytes are sent; never beside a
stream). On request it suggests stream profiles that fit 70 % of the upload,
shared between the streams that start with Go Live, and applies one to them.

## Build (Windows)

Needs Qt 6.7 or newer (MSVC 2022 x64) with Qt Quick and Qt Quick Controls,
and the OBS dependency package (obs-deps, Windows x64) for FFmpeg, the
NVENC headers and libdatachannel. Browser sources need the
Microsoft.Web.WebView2 NuGet package: in the NuGet cache, or in the folder
`FLUX_WEBVIEW2_ROOT` names. NVENC needs an NVIDIA GPU with a driver for NVENC API 13.
FSR upscaling needs the AMD FidelityFX SDK 1.1.4 in the folder
`FLUX_FIDELITYFX_ROOT` names (packaging fails without it); DLSS, optional and
never packaged, the NVIDIA DLSS SDK in `FLUX_DLSS_ROOT`.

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

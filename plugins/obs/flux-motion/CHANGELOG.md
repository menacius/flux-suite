# 2027 - v0.8.90-alpha — Development Version 596

- IES profiles for Point and Spot lights: graphics made in Flux Motion shine by
  them in OBS too. The profile is saved in the title.
- Responsive graphics: a title with a 16:9 and a 9:16 design shares its cues.
- The log file is written by a thread of its own, so graphics no longer freeze
  while the disk is busy.
- Less processor work for scene mask layers, and even frame pacing for cameras
  and scene masks.

# 2027 - v0.8.80-alpha — Development Version 595

- Live scenes on the surfaces of 3D models: a material of a model, or a Curved
  Screen, shows a scene as a scene mask does. It works with ray tracing and
  without it, and the floor reflects it.
- The properties of the source, the Cameras and Masks dock and the joystick
  controls list these surfaces beside the scene masks.
- Only the live picture is drawn in every frame, not the whole set.
- A scene mask or surface no longer keeps a frozen picture after its scene is
  removed.
- An emptied text no longer switches off ray tracing for the cameras where it
  stands between parts of the set.
- A ray traced set that moved is ray traced again once it rests.

# 2027 - v.0.8.60-alpha — Development Version 589

- Cameras and Masks: show the graphic through any camera, or follow the
  timeline. Camera hotkeys and refreshable camera previews.
- 3D Objects, Blender scenes, Flux Flare, baked ambient occlusion and virtual sets
  render in OBS as in the Editor.
- Release summary of Development Versions 536 to 589: cue reload and outro
  fixes, cue motion windows and dock changes. See docs/releases/v0.8.60-alpha.md.

# 2027 - v.0.8.50-alpha — Development Version 568

- Blender scenes: lights that a scene shows only through a mask, such as lit
  windows, stay inside the mask. The alpha channel of a texture is ignored
  unless the material uses it, as in Blender.
- 3D models whose textures repeat (UVs outside the image) are no longer
  partly see-through.
- Imported Blender cameras keep their lens shift.

# 2027 - v.0.8.50-alpha — Development Version 567

- Blender models render in OBS as in the editor, with modifiers applied, text
  objects and the fuller material reading.

# 2027 - v.0.8.50-alpha — Development Version 566

- Custom 3D models from Blender scenes (.blend), whole or one object, render
  in OBS too.

# 2027 - v.0.8.50-alpha — Development Version 552

- Multi-material 3D models and the Clock Language setting of the editor render
  in OBS too. A Clock on Automatic uses the language of the computer running
  OBS.

# 2027 - v.0.8.50-alpha — Development Version 551

- The outro of an on-air cue now plays the version that went on air. Changes
  made meanwhile arrive with the cue that follows, also when a row hands over to
  another row.
- New cue icons: play for cueing, restart for reloading a changed cue.

# 2027 - v.0.8.50-alpha — Development Version 550

- A live text cue whose title changed while on air now blinks with a reload
  icon instead of the arrow. Clicking it, or cueing the title again, uncues and
  re-cues the row with the changes: titles with an outro play it and the intro
  again, with Background Persistence only the text goes out and comes back, and
  other playback modes restart.
- The 3D model, material and Alpha Shadows changes of the editor (Material
  Alpha and IOR, Accepts Lights, model materials) render in OBS too.

# 2027 - v.0.8.50-alpha — Development Version 538

- An edit now re-renders only the cached frames it can change. A change to a
  layer affects the frames where that layer takes part, and a change to a
  keyframe affects the frames around it. Title-wide changes (background, size,
  lights and environment settings) still re-render the whole timeline.
- Undo and redo reuse frames that were already cached.
- Fixed cached animation freezing on layers that do not start at 0 s: identical
  frames were detected using timeline time instead of layer time.
- The existing frame cache is rebuilt once after updating.

# 2027 - v.0.8.50-alpha — Development Version 537

- Layer and effect blending modes now cover the full standard set, grouped as
  Normal, Darken, Lighten, Contrast, Comparative and Component; layers also have
  the Alpha group (stencil, silhouette and alpha add). The old layer "Color"
  mode rendered as Hue, so projects that used it now show "Hue".
- Effects that composite over the layer have a Blending Mode list under
  Compositing. Effects drawn outside the layer, such as Drop Shadow, Long
  Shadow, Glow, Outline and Background Color, do not have one yet.
- Angle fields have a rotary dial. Drag to turn, hold Shift to snap to 15
  degrees.
- Cache rendering pauses while you drag objects on the canvas.
- Effects & Presets folders have their own icons, and panel names use "&".
- A 3D scene mask that accepts lights is now lit by the scene also when the
  scene is fixed to the screen instead of moving with the mask.

# 2027 - v.0.8.50-alpha — Development Version 536

- With the cache on, adjustment layers, blend modes and effects that affect
  layers behind now work on the layers below them inside the graphic. They no
  longer reach what is behind the graphic, and these graphics now play from the
  cache.
- Fixed the empty frame in looping playback with the cache on. Frames rendered
  while a shader was still compiling were cached with layers missing.

# 2027 - v.0.8.50-alpha — Development Version 535

- The built-in 3D object styles now use physically based materials: plastics,
  rubber, clay and stone keep a standard 4% reflectance and differ only in
  roughness, and Gold, Silver, Copper, Chrome and Gold Coin are fully metallic
  with measured metal colours. Library thumbnails light them with a key light
  from the upper left and a neutral environment, brighter for metals. Metals need an environment or ambient light in the title to
  show their colour.
- Underline, strikethrough and manual kerning now show in the Editor preview the
  same way they render in OBS. The Editor and the OBS source share one copy of
  the text, gradient, background, shadow and size code.
- Cue hotkeys use the same code path as cueing from the dock.
- Every label, tooltip, menu and message in the Editor and the dock is now in
  the language file, including the layout, text animator, auto-styling and data
  windows. Labels use Title Case and "…" consistently. File-type filters keep
  lowercase extensions so files show on Linux too.
- The interface colours come from one shared set of theme tokens. Corner radii
  and font sizes follow one scale, the welcome screen matches the installer, and
  export and progress dialogs use standard button boxes (Enter and Esc work, and
  button order follows the platform).
- Removed 19 unused icons.
- Faster regular-expression handling: constant patterns are compiled once.

# 2026 - v.0.8.45-alpha — Development Version 500

- Fixed the freeze with large external data sources (tens of thousands of
  values, such as a multi-megabyte JSON list). A refresh is now one
  notification, and windows no longer copy or list the whole source.
- Field lists show up to 500 values and previews up to 200 rows. The new
  **Find a field** box in the Data window reaches any other value, and a field
  path can still be typed in the other pickers.
- A table creates at most 500 cue rows. Use its start row, or a variable linked
  to a table row, for the rest.

# 2026 - v.0.8.45-alpha — Development Version 499

- New **Data** window in the dock: drop a CSV, JSON or text file or paste a web
  or WebSocket address, preview the data, and link fields to layers by dragging
  or choosing them, with one-click format presets. All previous options remain
  under **Advanced**.
- Variables can read their value from a data source, either a field or a table
  column whose row another variable chooses. The authored value is the fallback.
- When a variable changes while its title is on air, it can wait for the next
  cue, uncue and cue again automatically, or change immediately. The behaviour is
  set globally and can be overridden per variable.

# 2026 - v.0.8.45-alpha — Development Version 498

- External data sources are now shared by every title of a scene collection.
  Existing titles are migrated on first load; identical sources are merged and
  the previous title store is kept as `.pre-shared-sources.bak`.
- API tokens and request headers are no longer written into titles, projects or
  exported files. They are stored per user on this computer and must be entered
  again after moving a title to another one.
- Exported titles and projects carry only the sources they use.
- Removing a source that other titles use asks for confirmation.

# 2026 - v.0.8.45-alpha — Development Version 497

- External data file sources that refresh continuously now follow file changes
  without a polling interval.
- CSV files separated by semicolons, tabs or pipes are detected automatically;
  byte order marks, UTF-16 and system code page files are read correctly, and
  decimal commas convert to numeric fields in semicolon files.
- Unchanged files, HTTP responses (including ETag revalidation) and WebSocket
  messages are no longer reparsed, and unchanged sources are no longer
  reconnected when titles are saved.

# 2026 - v.0.8.45-alpha — Development Version 496

- The Text Styles library ships with built-in broadcast, editorial, display and
  minimal styles.
- Applying a text style keeps the middle colours of a multi-colour gradient.
- Text style thumbnails show every gradient stop and a stroke in proportion.

# 2026 - v.0.8.45-alpha — Development Version 495

- The Object Styles library ships with built-in 2D and 3D styles.

# 2026 - v.0.8.45-alpha — Development Version 494

- Libraries has a new Object Styles tab. Add Object Style saves the fill, stroke,
  material and geometry options and effect stack of the selected object; its
  thumbnail is a circle for a 2D object and a disc tilted 22.5 degrees for a 3D one.

# 2026 - v.0.8.45-alpha — Development Version 493

- The empty titles area hint shows the Add icon in place of the word "Add".

# 2026 - v.0.8.45-alpha — Development Version 492

- The "Use Add to create..." hint of an empty OBS dock is shown in the empty
  titles area instead of the status line.

# 2026 - v.0.8.45-alpha — Development Version 491

- The Cue Preview panel no longer holds the OBS dock at 400 px or more: its
  canvas can shrink, and Cancel and Take have a row of their own.

# 2026 - v.0.8.45-alpha — Development Version 490

- The zoom sliders in the OBS dock and the Templates Library now look like the
  editor's.
- The OBS dock can be made narrower: the version line and the section title are
  clipped instead of holding its width.

# 2026 - v.0.8.45-alpha — Development Version 489

- Dock tiles show only the name, and scene window tiles no longer carry a type
  icon.
- The OBS dock's zoom slider sits beside the status line, which is now left
  aligned.
- The Templates Library shows the same type icons and has its zoom slider in
  the footer beside the template count.

# 2026 - v.0.8.45-alpha — Development Version 488

- Titles with scene masks now show their scene windows and a "Scene windows"
  badge on thumbnails, in the Project dock and in the OBS dock.
- The OBS dock's Titles and Graphics list now matches the Project dock: tiles
  with name and type, a size slider, search, and the view button beside it.

# 2026 - v.0.8.45-alpha — Development Version 487

- The editor's Project dock now works like the Text Styles library: thumbnail
  tiles with the graphic type, a size slider and the shared footer bar.
- Added a list view to the Project dock; the chosen view is remembered.
- Project items show each title's preview and type badge as the OBS dock does.

# 2026 - v.0.8.45-alpha — Development Version 486

- Updated the native contract tests to the current source layout and removed
  checks pinned to old release numbers.

# 2026 - v.0.8.45-alpha — Development Version 485

- Fixed the Scene Mask dock UI test not compiling (missing Qt Svg).
- Updated the Phase 10 and 12 boundary tests to the current source layout.

# 2026 - v.0.8.45-alpha — Development Version 484

- Contract tests read the Development Version from VERSION.txt, and the
  Phase 13 boundary test looks for the title-source modules in the shared
  package instead of crashing on a missing folder.

# 2026 - v.0.8.45-alpha — Development Version 483

- Fixed titles with 3D layers never presenting their GPU prerender: playback
  reported the frame ready and then drew the whole title live.

# 2026 - v.0.8.45-alpha — Development Version 482

- A hidden adjustment, blend-mode or affect-layers-behind layer no longer
  keeps the whole title off the prerender cache.

# 2026 - v.0.8.45-alpha — Development Version 481

- Real-time vector Motion Blur for flat, unlit layers that move, rotate or
  scale at an even rate: the layer is drawn once and integrated along its
  motion vectors. Other cases, including 3D layers on the depth pass, keep
  drawing every sample.
- Reduced canvas preview resolution now also reduces Motion Blur samples.
- Choosing a canvas quality now turns Adaptive Rendering on, and Auto reacts
  more reliably to frames that run over budget.
- Playback now uses prerendered frames for titles with animated positions,
  and hashes the title content less often.

# 2026 - v.0.8.45-alpha — Development Version 480

- Added extrusion direction, a separate Bevel switch, custom bevel profiles,
  material image/normal maps, Self Shadow and Shade Type to the shared renderer.
- Added adjustable 3D antialiasing and optional Ambient Occlusion. Motion Blur
  preserves extrusion, bevels, lighting, intersections and moving shadows.
- Fixed track mattes remaining empty on stationary, uncued graphics.
- Looping assets can start when shown and restart on Program activation
  without a cue; disable Start loop when shown for the previous behaviour.
- Variables now have scene-collection and global scopes, with search,
  duplicate, scope changes, token copying and JSON import/export.
- Renaming or duplicating an OBS scene collection carries its titles,
  graphics and collection variables with it.
- Updated shared authoring controls, gradient effects and title-type icons.
- See the [complete changelog since v0.8.40](../../../docs/releases/v0.8.45-alpha.md)
  for compatibility notes and the comparison baseline.

# 2026 - v0.8.40-alpha — Development Version 480

- Bevelled and extruded solids use indexed meshes: about a third of the
  vertices to upload and shade, and cheaper wall shading, with the same look.
- Roughness now controls highlights as well as reflection blur. The separate
  Shininess setting, which hid it, is gone; older titles are converted.
- The "In Reflections" switch is gone: it only muted the layer's own
  Reflection. Older titles that had it off load with Reflection at 0.
- Material controls that have no effect, for example on layers that do not
  accept lights, are disabled.
- On the canvas, a manipulation point under a guide now takes the click; the
  guide can still be dragged anywhere else along its length.

# 2026 - v0.8.40-alpha — Development Version 479

- Bevel has its own on/off switch; its settings show only while it is on.
- The Faceted switch is replaced by Shade Type in Material Options: Smooth,
  Auto Smooth or Flat.
- Bevelled text renders much faster: lighter meshes, glyphs built on all
  cores, and no rebuild when the same text is repainted.
- Closed small gaps left in some bevel meshes.

# 2026 - v0.8.40-alpha — Development Version 478

- Fixed glyphs with enclosed counters, such as 0, 6, 8 and 9, getting a much
  narrower bevel than the other characters.
- The material preview is brighter.

# 2026 - v0.8.40-alpha — Development Version 477

- Extrusion Direction is now a row of buttons: Backward, Center, Forward.
- Bevel profiles are chosen with icon buttons: Chamfer, Round, Cove, Chiseled
  and Custom.
- Custom bevels have a profile editor: add and drag points, make them sharp or
  smooth, zoom, flip, pick a built-in profile or save your own presets, and
  choose how Bevel Segments are spread along the profile.

# 2026 - v0.8.40-alpha — Development Version 476

- Bevels no longer produce spikes, torn faces or stray lines when they are
  wider than the strokes they run along; thin parts end in a clean ridge.
- Fixed the sides of extruded text and shapes looking semi-transparent.
- The cube of the material preview is as large as the sphere.

# 2026 - v0.8.40-alpha — Development Version 475

- Extrusion has a Direction option: Front to Back (as before), From Center,
  or Back to Front.
- Material Options of a 3D layer show a material preview on a sphere, cube or
  flat card, over the canvas background colours. Drag the grip below it to
  change its height.

# 2026 - v0.8.40-alpha — Development Version 462

- Fixed track mattes staying empty on a graphic that does not move, such as an
  uncued title: a layer or Asset masked by a shape could remain invisible until
  it was cued.

# 2026 - v0.8.40-alpha — Development Version 461

- Renaming or duplicating a scene collection in OBS now carries its titles,
  graphics and collection variables with it.
- Looping assets start playing when the graphic appears, and restart when it
  goes to Program, without needing a cue. Turn off Start loop when shown on
  an Asset Layer to keep the previous behaviour.

# 2026 - v0.8.40-alpha — Development Version 460

- Variables now belong to the current scene collection. Any variable can be
  made global to share it between scene collections; a collection variable
  overrides a global one with the same name. Existing variables stay global.
- Redesigned the Variables window: scope filters, search, duplicate, change
  scope, copy token and inline validation.
- Variables can be exported to and imported from JSON files.
- New Variable... in a Live Text Cue asks for the scope.

# 2026 - v0.8.40-alpha — Development Version 459

- Added Faceted (flat) shading with a Facet Angle to 3D Geometry, and a
  Chiseled bevel profile whose flat slopes meet in a ridge.
- Added Self Shadow to Material Options.
- Diffuse, Specular, Shininess, Metallic and Roughness accept image maps, and
  Material Options gained a Normal Map with a strength control (OpenGL, +Y up).
- Added Ambient Occlusion (intensity and radius) to Preferences, off by default.
- Added 3D Antialiasing quality to Preferences: Off, 2x2 (default), 3x3, 4x4.
- Fixed diffuse lighting: surfaces now shade by their angle to the light
  instead of switching between fully lit and unlit. Existing lit 3D titles
  look different, darker where light arrives at a slant.
- Existing prerender caches are rebuilt once.

# 2026 - v0.8.40-alpha — Development Version 456

- Fixed Motion Blur on 3D layers: they stay in the depth pass, so extrusion,
  bevels, intersections, lighting and antialiasing are kept while blurring.
  Shadows cast by a moving solid blur with it.
- Fixed layer styles changing size in the motion trail of OBS output when the
  layer's artwork animates during the shutter.
- Motion Blur now also applies to Clock layers. Existing prerender caches are
  rebuilt once.

# 2026 - v0.8.40-alpha — Development Version 455

- Added antialiasing to 3D layers: the depth pass renders at 2x2 supersampling,
  smoothing plane edges, extrusion walls, bevels and intersections in the live
  source and the Editor. Existing prerender caches are rebuilt once.

# 2026 - v0.8.40-alpha — Development Version 454

- Conical gradients on shapes, strokes and backgrounds now render as conical
  instead of linear, matching text.

# 2026 - v0.8.40-alpha — Development Version 453

- Fixed gradients on text: intermediate colour stops are no longer dropped.
- Animated text now draws Reflect and Repeat spread, Radial focal point,
  Conical gradients and fades to transparency like static text.
- Editing only the intermediate stops of a text gradient now refreshes cached
  frames. Existing prerender caches are rebuilt once.

# 2026 - v0.8.40-alpha — Development Version 452

- Replaced the built-in templates with 31 new ones in five series, including
  TV Panel layouts that use Scene Masks and an Events set.
- Redesigned the Templates Library with search, series, favorites and previews.
- Added a library of 89 gradients with categories in the Fill/Stroke popup.
- Titles using the new responsive layout follow cue rows and external data in
  the live source.
- Added word spacing and variable insertion while editing Live Text Cue cells.
- The dock uses the Tabler icon set, and its title and the log line show the
  Development Version.
- See the [complete changelog since v0.8.30](https://github.com/menacius/flux-suite/blob/v0.8.40-alpha/docs/releases/v0.8.40-alpha.md)
  for the full list and compatibility notes.

# 2026 - v0.8.21-alpha

See the [complete changelog since v0.8.20](https://github.com/menacius/flux-suite/blob/v0.8.21-alpha/docs/releases/v0.8.21-alpha.md)
for grouped release notes, installer changes and validation support.

- Restore loading on OBS Studio 33.0.1 by replacing removed image-file API
  imports with Qt image decoding and stable OBS texture uploads. Package Windows
  plugin binaries beside the data folder for the OBS 33 plugin manager.

- Share each Flux source's completed video frame between Studio Preview,
  Program and projectors, while keeping duplicate sources independent.
  Retain per-view backdrop compositing and live inputs on held titles.
- Keep all scene-mask mattes resident together and preflight fallback paths
  before capturing scenes that would be discarded.

- Place the native Cue/Uncue properties buttons side by side with the
  Settings buttons label on the left, retaining their automation callbacks.

- Add an opt-in Uncue before scene transition toggle to every Flux source.
  The global preference now acts as a master switch for opted-in sources.

- Double-clicking a live cue word now grants editing focus before selecting
  the word; typing replaces it immediately and normal commit behavior applies.
  Retain hotkey and externally managed read-only field protection.

- Restrict Pending to the edited live text cue row already on Program; other
  rows/titles and uncued edits do not trigger the indicator. Compare the held
  and authored graph with the same stable cue row applied.
- Use the literal Pending rail label with older installed locale files.

- Fix uncue-before-transition for titles in nested scenes shared by both
  Program scenes; observe newly assigned private output transitions.
- Keep GPU presentations and cache identities resident while changing
  scene-mask position/zoom instead of rebuilding the complete title graph.
- Alternate pending cue indicators red/yellow, retaining a constant Pending
  label in the collapsed Titles and Graphics rail.

- Reuse the Titles and Graphics caret painting for all scene-mask panels.
- Add a persistent, opt-in uncue-before-transition preference, waiting for
  outgoing outros, including shared titles, and retaining the native transition.
- Expose source-local Cue/Uncue properties buttons for Advanced Scene Switcher
  and a public OBS procedure API for native plugin integrations.

- Added persistent right-side collapse carets for Preview/Monitor sections and
  individual scene-mask control cards.
- Persisted dock layout after floating moves/resizes and tab/split changes;
  prevented startup restoration and dock teardown from overwriting saved state.
- Restored the Titles and Graphics collapsed state across OBS sessions and
  added a synchronized toggle to the dock Settings menu.
- Preserved cue transport across title-library reloads and kept unchanged
  scene-mask media references alive while titles are edited.
- Hold edited Program titles until the next uncue/cue and blink the cue
  indicator red once per second while authored changes are pending.
- Use one GPU session for a shared Preview/Program source; separate sessions
  follow OBS's native Duplicate Sources behavior.
- Show off-air scene masks at pause/cue-end, start their animation on Program
  activation, and mirror Program in Preview when the same source is on air.
- Cache animation analysis, avoid audio transport work for silent/hidden
  sources, and retain the GPU graph on unrelated title-store revisions.
- Defer hidden-source GPU preparation until the source is actually shown.
  This fixes the repeated first-frame work reproduced with CECL Card while
  the same source rendered normally when visible in Preview or Program.
- Skip destination capture/compositing for hidden, out-of-range or fully
  transparent adjustment/blend layers, including on held uncued frames.

# 2026 - v0.8.20-alpha

- Added the Scene Masks dock with automatic Preview/Program population,
  joystick positioning and W–T zoom controls.
- Prevented Preview-only mask scenes from activating nested video playback;
  Program activation now follows the media source's configured behavior.
- Made dock hotkey persistence update-safe through OBS change notifications and
  an atomic plugin-config backup.
- Kept active cues intact while mask position and zoom are adjusted live.
- Added compact Preview/Monitor sections and adjustable Smooth Motion for
  joystick, zoom, Center and Reset operations.
- Added joystick/dial controls with optional numeric entry in source
  properties and synchronized their clamped values with the dock.
- Added optional cover-style bounds enforcement so every transformed scene
  fully covers its mask without empty space.
- Removed the redundant per-mask Crop when out of mask box setting.

# 2026 - v0.8.19-3

- Restored Broadcast Graphics Live-compatible temporal Motion Blur sampling
  density while keeping its sample budget bounded.
- Removed synchronous title-store loading and disk-cache indexing from OBS
  module startup.
- Preserved resident GPU frames across ordinary scene changes.
- Added bounded temporal Motion Blur for Adjustment Layers and optimized
  scaling-layer sampling.
- Kept active Live Text cues on air while their list data is edited.

# 2026 - v0.8.19-2-alpha

- Fixed project loading when `.fxmproj` files or their parent folders contain
  Greek or other non-ASCII characters on Windows.
- Fixed Unicode-path filesystem metadata and dependency-free WAV reads in the
  OBS audio runtime.
- Retained the existing project schema and title selection behavior.

# 2026 - v0.8.19-alpha

- Kept new OBS-created titles on the active OBS resolution and frame-rate
  defaults without showing the standalone New Title format dialog.
- Fixed first-frame Text rendering and prerender readiness when the GPU text
  shader is being initialized while caching is active.
- Made Play after rendering gate transport until the current title timeline is
  fully cached and reduced the Playback and Cache dock to Clear All Cache and
  Cache Entire Timeline actions without Live Text Cue diagnostics.
- Enabled caching/prerendering by default when the shared preference does not
  yet exist on first installation; an explicitly saved enabled/disabled choice
  remains unchanged on upgrade.
- Added the native Chart Layer runtime shared with Flux Motion, including seven
  chart types, existing-provider field mappings, multi-series data, animation,
  per-value/external-field colors and shared Flux gradient fills.
- Unified external data-source settings and field mapping with the standalone
  editor, and added OBS-dock exposure for selected Static Data values while
  preserving values that remain authored in the graphic.
- Made Static Data chart frames deterministic for prerender/precache and added
  chart values, colors and gradients to cache identity.
- Extended shared renderer diagnostics with requested and actual render-target
  dimensions and preview-quality state, while retaining full-quality OBS source
  and final/cache output behavior.
- Made reduced editor quality scale the actual 3D shadow targets, including
  point-light atlases, without changing authored full-quality shadow settings.

# 2026 - v0.8.18-alpha

- Migrated the compositor source of truth to Flux Suite Common Files; the OBS
  deliverable now contains host integration and adapter code only.
- Centralized Vector Motion Blur temporal sample policy with the standalone
  application and reduced avoidable compatibility sampling work.
- Preserved OBS real-time caps, GPU-resident transform sampling, correct
  camera/parent motion, frame-rate-derived shutters and normalized
  premultiplied exposure.

# 2026 - v0.8.17-alpha

- Moved logging controls from the editor into OBS plugin preferences.
- Added editor loading progress for new and opened titles.

# 2027 - v0.9.0

- Flux Vision, the video editor, is in the catalog, and its projects (`.fxvp`)
  open with a double click.
- Apps are listed in alphabetical order.

# 2027 - v.0.8.61-alpha

- Flux Broadcaster and the Flux Broadcaster Stream Deck plugin are in the
  catalog. The plugin is installed for the current user; quit Stream Deck
  before installing, updating or removing it.
- Products made for one operating system are hidden on the others.

# 2027 - v.0.8.60-alpha

- The status text on each app card (Successfully updated, Failed to update,
  Installed) is a link that opens the installation log. The log can be copied,
  and every run is saved in `%LOCALAPPDATA%\Flux Suite\logs`.
- Each card shows install progress: download size, hash check, file count while
  extracting. This includes the OBS plugin, which installs through a separate
  administrator process.
- Installing an older release from the app menu now installs that release. The
  administrator process used to install the latest one instead.
- Replacing an installed folder is retried for a few seconds. If a file is still
  open, the log says so instead of only reporting "Access denied".
- The extraction step no longer inherits PowerShell 7 module paths.
- The top of the window shows "Installing" while an install is running.
- Flux Suite uses a red accent with warm neutrals. Shorter wording on the
  header and app descriptions.

# 2027 - v.0.8.50-alpha

- All interface text is in the new language file (`resources/locale/en-US.ini`).
- The installer and the Flux Motion welcome screen share one set of colour
  tokens. Dialogs use standard button boxes.
- The window and the executable show the version from `VERSION.txt` instead of
  a stale built-in number.

# 2026 - v0.8.21-alpha

- Updated Windows OBS plugin packaging metadata for DLLs beside the data folder.
- Recognized previous Flux Motion and Broadcast Graphics Live plugin layouts
  during installation detection and upgrades.
- See the [complete changelog since v0.8.20](https://github.com/menacius/flux-suite/blob/v0.8.21-alpha/docs/releases/v0.8.21-alpha.md).

# 2026 - v0.8.20-alpha

- Published the new OBS Scene Masks dock with compact Preview/Monitor sections,
  joystick positioning, W–T zoom and adjustable smooth motion.
- Added matching joystick/dial and numeric Scene Mask controls to source
  properties while keeping live cues active during every transform change.
- Added optional cover-style bounds enforcement so transformed scenes always
  fill their mask without exposing empty space.
- Kept Preview-only nested videos from starting until Program activation and
  preserved configured OBS media playback behavior.
- Made OBS dock shortcuts durable across plugin updates.
- Retained the unchanged v0.8.18-alpha Flux Encoder package.

# 2026 - v0.8.19-3

- Republished Flux Motion with restored BGL-compatible Motion Blur, measured
  editor FPS and unified image, SVG, PSD, XCF, video and audio importing through
  File Import, drag-and-drop and clipboard paste.
- Removed an avoidable whole-media-file RAM read and excluded debug image-format
  binaries from the Flux Motion editor package.
- Published the Flux Motion startup, timeline, Motion Blur, stroke, scene
  switching and Live Text Cue fixes.
- Made the captured production dock workspace the default for new Flux Motion
  installations.
- Retained the unchanged v0.8.18-alpha Flux Encoder package.

# 2026 - v0.8.19-2-alpha

- Published Unicode-safe Windows file access for Flux Motion and the Flux
  Motion Plugin for OBS.
- Updated the signed update catalog, application packages and bootstrap setup
  to the v0.8.19-2-alpha release identity.
- Retained the unchanged v0.8.18-alpha Flux Encoder package.

# 2026 - v0.8.19-alpha

- Kept each product's latest changelog link visible after installation and
  updates complete.
- Published the v0.8.19 Motion editor and OBS plugin packages while retaining
  the unchanged v0.8.18 Encoder package in the product catalog.
- Added product release notes for native Chart layers, consistent external and
  Static Data controls, per-value colors, shared gradients and deterministic
  chart caching.
- Added release notes for adaptive playback performance, the in-window Welcome
  popup, first-install precaching, standalone title setup, cache/text/canvas
  reliability and the simplified Playback and Cache dock.
- Synchronized the installer, setup, signed-feed and website release metadata
  with the current v0.8.19 alpha version.

# 2026 - v0.8.18-alpha

- Added maintainable, application-specific changelog records to the product
  manifest and readable per-application Changelog dialogs for available updates.
- Changes Install All to Update All whenever installed applications have
  updates and excludes already-current applications from that operation.
- Added explicit Ready, Queued, Currently updating, Successfully updated and
  Failed to update states across sequential multi-application updates.
- Synchronized installer, setup, resource and package metadata for v0.8.18-alpha.

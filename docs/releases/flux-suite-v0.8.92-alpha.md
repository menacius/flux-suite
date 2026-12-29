# Flux Suite v0.8.92-alpha: what's new

Changes since [v0.8.91-alpha](flux-suite-v0.8.91-alpha.md). In Greek:
[flux-suite-v0.8.92-alpha-el.md](flux-suite-v0.8.92-alpha-el.md).

| Application | Before | Now |
|---|---|---|
| Flux Broadcaster | 2027 - v0.8.91-alpha | 2027 - v0.8.92-alpha |
| Flux Motion, OBS plugin, Stream Deck, Encoder, Installer | | Unchanged |

Flux Suite is alpha software: test it before you use it in a critical
production.

## Flux Broadcaster

### Audio

- VST3 effects as audio filters, with their own windows. VST2 is not
  supported. A plugin that crashes while it runs takes Flux Broadcaster with
  it.
- Sidechain for the compressor, expander, noise gate and VST3 effects.

### Media

- Playback speed from 10 to 400%, with the pitch of the sound kept or not.
- Frame blending between the pictures of a file.
- A window for the collection's missing files: find them one by one or in a
  folder, or remove their mentions.

### Audio and picture

- NVIDIA noise and echo removal as an audio filter, on an RTX card with
  NVIDIA's Audio Effects SDK installed (not distributed with us).
- NVIDIA video filters, on an RTX card with NVIDIA's Video Effects SDK
  installed (not distributed with us): background removal or blur, artifact
  reduction, video noise removal and super resolution.
- A source's shadow, glow, outline, blur and 3D transform are drawn beyond
  the source's box instead of being cut at its edges.
- Scale filters for layers: point, bicubic, Lanczos and area besides bilinear
  and FSR 1.

### Streams

- RIST: sending (with AES encryption) and receiving.

### Interface

- Clicking and typing inside a browser source (Interact).
- Web pages as docks (Layout → Browser docks).
- Safe mode, without plugins, VST3 effects and browser docks.
- Date and time in the status bar, always or only in full screen.

# Flux Suite v0.9.0-alpha: what's new

Changes since [v0.8.93-alpha](flux-suite-v0.8.93-alpha.md). In Greek:
[flux-suite-v0.9.0-alpha-el.md](flux-suite-v0.9.0-alpha-el.md).

| Application | Before | Now |
|---|---|---|
| Flux Broadcaster | 2027 - v0.8.93-alpha | 2027 - v0.9.0-alpha |
| Flux Motion | 2027 - v0.8.90-alpha | 2027 - v0.9.0-alpha |
| Flux Broadcaster for Stream Deck | 2027 - v0.8.90-alpha | 2027 - v0.9.0-alpha |
| OBS plugin, Encoder, Installer | | Unchanged |

Flux Suite is alpha software: test it before you use it in a critical
production.

## Flux Broadcaster

### Wizards

- On a new install a setup wizard asks for the language, theme, video, stream,
  recording, sound and first scenes. Settings → General runs it again.
- New scene collections and new profiles are made with a wizard too.
- Every wizard can be skipped.
- Scenes can start from a screen and a camera, a talk or two cameras, made with
  the names, layouts and opening screen of a collection of graphics. The
  graphics need Flux Motion installed.
- A new scene collection keeps the canvas size and frame rate of the profile.
- A new profile no longer adds desktop audio and a microphone to the scene
  collection by itself.

### Accounts

- Accounts belong to the profile, as the canvas size and frame rate do.
- Sign-in to Facebook Pages and to Instagram professional accounts, for now with
  a Meta application of your own.

### Sound

- The mixer's meters have a scale from +12 to -60 dB, the highest peak in
  numbers and a clip lamp; Settings → Audio can clear the peaks after a time.
- A source can be hidden in the mixer, from its right-click menu.
- Audio filters on the master.
- A stinger has separate times for when the old sound goes out and the new one
  comes in.

### Media and sources

- Fixed: media files were decoded by the processor in v0.8.92 and v0.8.93; the
  graphics card decodes them again.
- Media Controls show the section of the file that plays, and open the source's
  properties.
- At the start sources are loaded behind the splash screen and play once the
  window is open.

### Remote control

- `FluxShowSceneCamera` shows a scene together with a camera of the virtual set
  in it.

## Flux Motion

- Eight new template collections after kinds of television programmes: Evening
  News, Morning Show, Debate Night, Investigation, Sports Studio, Quiz Show,
  Talent Show and Cooking Show, each with six graphics and a stinger.
- Two more collections, Gaming and Retro, each with seven graphics and a stinger.
- The template collections were drawn again, with larger type and plainer shapes.
- Two virtual sets for news and current affairs: Virtual News Centre and Virtual
  Current Affairs.
- Two virtual sets for podcasts: Virtual Solo Podcast and Virtual Podcast with
  Guests.
- Gradients on wide or tall shapes export to Motion Graphics Templates as they
  are drawn in Flux Motion.

## Stream Deck

- The Scene key can bring a scene together with a camera of its virtual set, in
  the same transition. It needs Flux Broadcaster 0.9.0.

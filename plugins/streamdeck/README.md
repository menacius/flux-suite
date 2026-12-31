# Flux Broadcaster for Stream Deck

Keys and dials for Flux Broadcaster, working as the OBS Studio plugin of
Stream Deck does. Needs Stream Deck 7.1 or later (it brings the Node.js the
plugin runs on) and Windows.

## Setting up

1. Install it with the Flux Suite installer (quit Stream Deck first).
2. In Flux Broadcaster turn on **Settings → Remote control**.
3. Drag actions from the **Flux Broadcaster** category onto keys or dials.

On the same computer nothing else is needed: the plugin reads the port and
password the Broadcaster saved. For another computer, enter host, port and
password under *Connection to Flux Broadcaster* in any action's settings.

## Actions

| Action | Does |
| --- | --- |
| Stream, Record, Replay Buffer | Start and stop; Stream and Record can show the time. |
| Replay Buffer Save | Saves the running replay buffer. |
| Output | Starts and stops one output of the Outputs dock. |
| Scene | Switches to a scene: the preview in Studio Mode, else the program (or always one of them). With a **Virtual set** and **Camera** chosen, the scene comes with that camera, in the same transition, and the key is framed only while the scene is on that camera (needs a Flux Broadcaster later than 0.8.93). Framed red on program, green on preview. |
| Source Visibility | Shows or hides a source of a scene, or of the scene on air. |
| Filter | Enables or disables a filter of a source or scene. |
| Audio Mixer | Mute, push to talk or push to mute. |
| Audio Mixer Volume | Sets or steps the volume; on a dial, turn for volume and press for mute. |
| Media Source Control | Play/pause, play/stop, restart, stop. |
| Playlist, Slideshow | Next, previous, play/pause, back to the first, or go to one item of a media source's playlist or of an image slideshow. The key shows the place (3/12). |
| Studio Mode, Transition, Scene Transition | As their names say. |
| Scene Collection, Profile | Switches to one (not while an output runs). |
| Graphic | Cues a Flux Motion graphic on or out, or one row of its live text. |
| Virtual Set Camera | Shows a camera of a virtual set or 3D graphic (everywhere, or in one scene), or plays that camera's move: play, pause, reverse, from the start, loop. In Studio Mode the camera goes to the preview first and on air with the next transition, as a scene does (Target chooses otherwise). Each camera plays on its own. The border is red on the program and green in the preview; the key is blue while the camera moves. |
| Virtual Set Camera Adjust | A dial or keys for a camera's position, zoom, depth of field or focus. Pressing the dial resets it. |

Of the OBS plugin's actions there is no Virtual Camera, Record Pause, Chapter
Marker or Screenshot: the Broadcaster has nothing for them yet.

## Working on it

Plain JavaScript without dependencies, in `com.fluxsuite.broadcaster.sdPlugin`.

- `node tools/make-icons.js` writes `manifest.json` and the SVG images.
- `node tests/plugin-test.js <port> <password>` runs the plugin as Stream Deck
  would against a running Broadcaster (start it with
  `FLUX_BROADCASTER_REMOTE` and a data folder of its own).
- `package-windows.ps1` makes the ZIP for the installer.

# What's new since Flux Broadcaster v.0.8.62-alpha

## Flux Broadcaster 2027 - v.0.8.70-alpha

Flux Broadcaster is alpha software: test it before you use it in a critical
production.

## Themes

- Settings > Appearance chooses the theme: Dark (as before), Light, System
  (Light or Dark, as Windows is set) or one of your own. The change shows at
  once, in every window.
- A theme of your own is a JSON file in the `themes` folder of the data
  folder (`%APPDATA%\Flux Suite\Flux Broadcaster\themes`). It sets the
  colours, the fonts and their sizes, the roundness of every corner (0 makes
  everything square, switches and slider handles included) and the icons: a
  folder of SVG files that replace the built-in icons of the same name, and
  the width of their lines. It needs only what differs from the theme it
  extends.
- "Make a copy to edit" writes a theme with every value in it and opens the
  folder. A theme is read again as soon as its file is saved; a value that
  cannot be used is named under the theme's name, and the rest still applies.
- On Windows 11 the title bars of the main window and of the other windows
  take the theme's colours (by default its window colour; a theme can set
  `titleBar`, `titleText` and `titleBorder`).
- What Qt draws by itself (tooltips, scroll bars) follows the theme.

## Interface size

- Settings > Appearance sets the size of the whole interface, from 80 to
  200 %, on top of the display scale of Windows. It applies the next time
  Flux Broadcaster opens. When `QT_SCALE_FACTOR` is set, that decides the
  size instead.

# UI and branding icons

All monochrome UI SVGs in this directory come from one set, [Tabler Icons](https://tabler.io/icons) (24 px grid, 2 px stroke, MIT license, see `TABLER-LICENSE.txt`). Each file names its Tabler icon and where it was fetched from (opensvg.dev or the official `@tabler/icons` npm package) in a comment. File names are the application's own, so code refers to a role rather than to a glyph.

The exception is the paragraph set Tabler has no glyphs for: `text-justify-*`, `align-justify*` and `text-verticalalign-*`. These are drawn for Flux Motion on the same grid and stroke as Tabler's `align-left`, and say so in their comment.

`variable-font.svg` is also drawn for Flux Motion, as Tabler has no variable-font glyph.

The title type icons, `title-type-{graphic,mask,text,stinger}.svg`, are supplied Flux Motion artwork (64 px grid, filled), recolored like the rest; `title-type-virtual-set.svg` is drawn to match them.

The timeline icons (layer switches, `layer-dimension-*`, matte modes, `play`, `pause`, keyframe and frame stepping) are likewise supplied Flux Motion artwork.

To add or change an icon, take the SVG from the Tabler set (for example through https://opensvg.dev/) instead of drawing one. Keep `currentColor`: the icon helper replaces it with the active palette color and also derives the disabled rendering.

Branding assets are intentionally not recolored:

- The About dialog and startup splash are painted by `packages/flux-common/Shared/flux-brand-card.h` from `flux-motion-icon.svg` and the build version.
- `flux-motion-icon.svg` — supplied application/window icon used by the editor and plugin-owned dialogs. The artwork is used as-is.
- `../fonts/Satoshi-Medium.otf` — bundled font used by the About dialog and splash text.

# Online themes and plugins

The list Flux Broadcaster shows under Settings > Appearance > Online themes and
Settings > Plugins > Online plugins (`apps/flux-broadcaster/src/ui/content-store.h`).

## Where it is

    https://software.omniatv.com/flux-suite/content/catalog.json
    https://software.omniatv.com/flux-suite/content/catalog.json.sig

While there is no file there, the app says nothing is offered yet.

## The list

```json
{
  "schema": 1,
  "items": [
    {
      "type": "theme",
      "id": "midnight",
      "name": "Midnight",
      "version": "1.0.0",
      "author": "Flux Suite",
      "description": "A darker theme with a violet accent.",
      "url": "themes/midnight-1.0.0.zip",
      "sha256": "<64 hex digits of the package>",
      "size": 1234
    }
  ]
}
```

- `type`: `theme` or `plugin`.
- `id`: lower case letters, digits, `.`, `_`, `-`; it names the theme's folder.
- `url`: relative to the list, or a full HTTPS address under
  `https://software.omniatv.com/flux-suite/`.
- `version`: any text; a different one than the installed is offered as an update.

## Packages

- A theme: a zip with `theme.json` at its top (icon folder beside it), or the
  theme's JSON file alone.
- A plugin: a zip with the DLL at its top (and its `.svg` and other files), or
  the DLL alone. It is put in `<data>/plugins` at the next start of the app.

## Publishing

`items.json` lists what is published (themes in `themes/`, made by
`mk_themes.py`; plugins from their repositories' builds). Build the plugins,
raise the version of what changed, then:

    pwsh infrastructure/content-catalog/publish-content.ps1 -Upload

By hand: sign the list with the update feed's key, then upload both files and the
packages:

    apps/flux-suite-installer/tools/sign-update-feed.ps1 -ManifestPath catalog.json

The app takes nothing whose signature or SHA-256 does not match.

## Trying a list before it is published

Set `FLUX_CONTENT_CATALOG` to a local `catalog.json` whose packages are beside
it, and start the app. It needs no signature; only local files are accepted.

# Changelog

Component release histories remain in each application's or plugin's own
`CHANGELOG.md`. This file records repository-wide structural changes.

## Unreleased

- Added shared theme tokens (`packages/flux-common/Shared/flux-theme-tokens.h`),
  shared layer-evaluation code for the Editor and the OBS source, and a shared
  locale reader for applications that run outside OBS.
- Application version numbers, including Windows resource versions, are read
  from each component's `VERSION.txt`.
- Consolidated Flux applications, the OBS plugin, and common code into a
  scalable monorepo.
- Introduced independent component version files.
- Standardized the repository license as GPL-3.0-or-later.

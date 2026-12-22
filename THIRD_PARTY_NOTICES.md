# Third-Party Notices

Flux Suite uses third-party libraries and assets that retain their original
licenses. The bundled Satoshi font license is stored at
`packages/flux-common/resources/fonts/Satoshi-LICENSE.txt`.

Dependencies obtained through Qt, OBS Studio, FFmpeg, vcpkg, CMake, or system
package managers are not relicensed by this repository. Binary distributions
must include the notices required by the exact dependency versions they ship.

The user interface icons of Flux Motion and Flux Broadcaster are from Tabler Icons
(https://tabler.io/icons), copyright (c) 2020-2026 Paweł Kuna, MIT License.
The license text is in `LICENSES/Tabler-Icons-MIT.txt` and ships with the icons
as `apps/flux-motion/data/icons/TABLER-LICENSE.txt`.

Flux Motion reads compressed Blender scenes with zlib 1.3.1
(https://zlib.net), copyright (C) Jean-loup Gailly and Mark Adler,
zlib License, and Zstandard 1.5.6 (https://facebook.github.io/zstd/),
copyright (c) Meta Platforms, Inc. and affiliates, BSD 3-Clause License. Both
are built from source into the Editor, the renderer and the OBS plugin. Their
license texts are in `LICENSES/zlib-License.txt` and
`LICENSES/zstd-BSD-3-Clause.txt`.

The Mirror, Array, Solidify and text layout code that reads Blender scenes
follows the implementation in Blender (https://projects.blender.org),
copyright the Blender Authors, GPL-2.0-or-later, used here under
GPL-3.0-or-later. Subdivision Surface is evaluated with OpenSubdiv 3.6.0
(https://github.com/PixarAnimationStudios/OpenSubdiv), copyright Pixar,
Tomorrow Open Source Technology License 1.0; its license and notice are in
`LICENSES/OpenSubdiv-License.txt` and `LICENSES/OpenSubdiv-NOTICE.txt`.

Flux Broadcaster receives WebRTC with libdatachannel 0.24.2
(https://github.com/paullouisageneau/libdatachannel), copyright (c) Paul-Louis
Ageneau, Mozilla Public License 2.0, shipped unmodified as `datachannel.dll`;
its source code is at that address. The DLL contains libjuice (MPL 2.0) and
plog (MPL 2.0, copyright (c) 2016 Sergey Podobry), libsrtp (BSD 3-Clause,
copyright (c) Cisco Systems, Inc.), usrsctp (BSD 3-Clause, copyright (c)
Randall Stewart and Michael Tuexen), nlohmann/json (MIT, copyright (c) Niels
Lohmann) and Mbed TLS (copyright the Mbed TLS Contributors). The license texts are
`LICENSES/MPL-2.0.txt`, `LICENSES/libsrtp-BSD-3-Clause.txt`,
`LICENSES/usrsctp-BSD-3-Clause.txt`, `LICENSES/nlohmann-json-MIT.txt` and
`LICENSES/mbedTLS-License.txt`.

The Luma Wipe transition of Flux Broadcaster uses the wipe images of OBS
Studio 32.1.2 (https://obsproject.com, `plugins/obs-transitions/data/luma_wipes`),
copyright the OBS Project contributors, GPL-2.0-or-later, used here under
GPL-3.0-or-later. They are in `apps/flux-broadcaster/resources/luma_wipes`,
unchanged, and are built into the program. Its transitions follow the shaders
and timing of OBS Studio's obs-transitions plugin, under the same license.

Its browser sources use the loader of the Microsoft WebView2 SDK, copyright
(C) Microsoft Corporation, under the license in
`LICENSES/WebView2-SDK-License.txt`. The WebView2 runtime itself is part of
Windows and is not distributed here.

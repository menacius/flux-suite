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

The social network logos of Flux Broadcaster's Accounts
(`apps/flux-broadcaster/resources/icons/brand-*.svg`) are from Simple Icons
(https://simpleicons.org), CC0 1.0. The logos are trademarks of their owners.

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

Flux Broadcaster's game capture speaks the protocol of the graphics hook of
OBS Studio (https://github.com/obsproject/obs-studio), GPL-2.0-or-later, used
here under GPL-3.0-or-later, and runs that project's hook, injector and offset
programs. The package ships those files unmodified, from OBS Studio 33.0.3, in
`game-capture`; their source code is at that address, at tag `33.0.3`
(`game-capture/SOURCE.txt`).

Flux Broadcaster sends and receives RIST with librist
(https://code.videolan.org/rist/librist), copyright (c) the librist authors,
BSD 2-Clause License, shipped as built by obs-deps
(https://github.com/obsproject/obs-deps) in `librist.dll`. Its license text is
in `LICENSES/librist-BSD-2-Clause.txt`.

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

Flux Broadcaster can encode H.264 on the processor with x264 (core 164,
https://code.videolan.org/videolan/x264), copyright (C) 2003-2025 x264 project,
GNU General Public License version 2 or later, shipped as built by obs-deps
(https://github.com/obsproject/obs-deps) in `libx264-164.dll`; used here under
`LICENSES/GPL-3.0-or-later.txt`.

Ray traced virtual sets can be upscaled by AMD FSR 3.1, from the AMD FidelityFX
SDK 1.1.4 (https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK),
copyright (C) 2024 Advanced Micro Devices, Inc., MIT License, shipped unmodified
as `amd_fidelityfx_dx12.dll`. Its license text is in
`LICENSES/FidelityFX-SDK-MIT.txt`.

NVIDIA DLSS (Ray Reconstruction and Super Resolution) is under NVIDIA's own
license, which does not go together with the GPL. Flux Suite uses it only
through a separate, optional module (`packages/flux-render/reconstruction`) that
is built where the DLSS SDK is. Neither that module nor NVIDIA's DLLs are part
of any package of Flux Suite.

The Luma Wipe transition of Flux Broadcaster uses the wipe images of OBS
Studio 32.1.2 (https://obsproject.com, `plugins/obs-transitions/data/luma_wipes`),
copyright the OBS Project contributors, GPL-2.0-or-later, used here under
GPL-3.0-or-later. They are in `apps/flux-broadcaster/resources/luma_wipes`,
unchanged, and are built into the program. Its transitions follow the shaders
and timing of OBS Studio's obs-transitions plugin, under the same license.

The virtual sets of Flux Motion and Flux Broadcaster
(`apps/flux-motion/data/virtual-sets`) use textures of ambientCG
(https://ambientcg.com) and textures, models and the view outside the news
studio's window of Poly Haven (https://polyhaven.com), all CC0 1.0; the map on
the newsroom's video wall is made from NASA's Blue Marble imagery. The scripts in
`apps/flux-motion/tools/virtual_sets` name each of them.

Flux Broadcaster's browser sources use the loader of the Microsoft WebView2 SDK, copyright
(C) Microsoft Corporation, under the license in
`LICENSES/WebView2-SDK-License.txt`. The WebView2 runtime itself is part of
Windows and is not distributed here.

Flux Broadcaster hosts VST3 effects with Steinberg's VST 3 SDK 3.8.1
(https://github.com/steinbergmedia/vst3sdk), copyright (c) Steinberg Media
Technologies GmbH, MIT License (`LICENSES/VST3-SDK-MIT.txt`). VST is a
trademark of Steinberg Media Technologies GmbH.

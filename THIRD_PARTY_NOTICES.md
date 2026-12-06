# Third-party notices

Open-rFactor is licensed under the GNU General Public License, version 3 or (at your option) any later version
(`GPL-3.0-or-later`, [LICENSE](LICENSE)), with the additional terms of its section 7 written in [NOTICE](NOTICE) (the
project's mention, modified versions marked as such); those terms are not added to the components below. Files written
for the project carry the line `SPDX-License-Identifier: GPL-3.0-or-later`. This file lists everything else the repository contains or the builds use,
with its licence as verified at its source, and its compatibility with GPL-3.0.

The game itself (rFactor 1, its executable, its files and its mods) is **not** part of this project and is never
distributed with it.

## In this repository

| Component | Files | Licence (verified at) | With GPL-3.0 |
|---|---|---|---|
| dr_mp3 0.7.4, David Reid (based on minimp3) | `game/third_party/dr_mp3.h`, `dr_mp3.c`, `dr_mp3-LICENSE.txt` (the licence of the file's end) | public domain (Unlicense) or MIT-0, at the user's choice (the file's end; github.com/mackron/dr_libs `LICENSE`) | compatible |
| cgltf 1.14, Johannes Kuhlmann (the animated pit crew's glTF reader, `crew.c`) | `game/third_party/cgltf.h`, `cgltf.c` (the implementation, built once), `cgltf-LICENSE.txt` | MIT (the notice at the end of `cgltf.h`; github.com/jkuhlmann/cgltf `LICENSE`) | compatible; the VPK and the PC folder carry `licenses/cgltf-LICENSE.txt` |
| MakeHuman assets of the crew's mechanic: body, proxy, skin map, shoes and rig weights (MakeHuman Team), "Crude gloves" (Joel Palmius), "Motorcycle Helmet" (culturalibre, after kveidem) | the same models | CC0 1.0 (the assets' MakeHuman community pages and files) | compatible |
| "Elvs Male Coveralls 1", Elvaerwyn (MakeHuman community): the mechanic's coveralls | the same models | CC-BY, Creative Commons Attribution (the asset's files: "license: CC-BY"); the credit line of `packs/pitcrew/LICENSE.md` and each set's `CREDITS.txt` goes with it | data shipped beside the program, not linked into it; see "Open points" |
| LZMA SDK 26.06, Igor Pavlov (the 7z reader of the mod archives, `game/modarc.c`; port choice `~Mod Archives`) | `game/third_party/lzma/`: the C files of its 7z decoder (`7zArcIn.c`, `7zDec.c`, `7zBuf.c`, `7zCrc.c`, `7zCrcOpt.c`, `7zStream.c`, `LzmaDec.c`, `Lzma2Dec.c`, `Bcj2.c`, `Bra.c`, `Bra86.c`, `BraIA64.c`, `Delta.c`, `CpuArch.c` and their headers), unchanged, from the SDK's `lzma2606.7z` (github.com/ip7z/7zip release 26.06, linked from www.7-zip.org/sdk.html; SHA-256 `1d9da340870b12712e9068be178a4436fbad785486b62aed6e2aa88ea1e3bb65`); `LZMA-SDK-LICENSE.txt` (the licence of its `DOC/lzma-sdk.txt`) | public domain ("LZMA SDK is written and placed in the public domain by Igor Pavlov"; "LZMA SDK code is compatible with open source licenses, for example, you can include it to GNU GPL or GNU LGPL code": the SDK's `DOC/lzma-sdk.txt`) | compatible; the VPK and the PC folder carry `licenses/LZMA-SDK-LICENSE.txt`. RAR archives are not read: the UnRAR source's licence forbids using it to recreate the RAR compression and is not compatible with the GPL |
| Monocypher 4.0.3, Loup Vaillant, Michael Savage, Fabio Scotoni (the multiplayer's password channel, `game/netauth.c`: X25519, BLAKE2b, Argon2id, XChaCha20-Poly1305, and HMAC-SHA-512 from its optional file; docs/MULTIPLAYER.md, step 3; Ed25519 for the launcher's signed updates, `platforms/pc/launcher/update.c`, and the maintainers' tool `tools/orf_sign`) | `game/third_party/monocypher/`: `monocypher.c`, `monocypher.h` and the optional `monocypher-ed25519.c`, `monocypher-ed25519.h`, unchanged, from the release `monocypher-4.0.3.tar.gz` of monocypher.org/download (SHA-512 checked against the release's `.sha512` file; SHA-256 `8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66`); `monocypher-LICENCE.md` (its `LICENCE.md`) | dual: BSD-2-Clause or CC0-1.0 at the user's choice (its `LICENCE.md`); the project takes BSD-2-Clause | compatible; the VPK and the PC folder carry `licenses/Monocypher-LICENCE.txt`. Chosen over libsodium (ISC, also audited) for its size (two C files, no allocation, no build of its own on the Vita and Android) and its audit (Cure53, 2020) |
| musl 1.2 mathematical functions (as shipped with zig 0.16), from FreeBSD msun / Sun fdlibm and Arm optimized-routines | `game/simmath.c` (adapted: names, float and double paths, no FMA paths); musl's `COPYRIGHT` as `game/third_party/musl-COPYRIGHT.txt` | MIT (musl: Rich Felker et al.; Arm Limited) and Sun's fdlibm permission notice ("Permission to use, copy, modify, and distribute this software is freely granted, provided that this notice is preserved"); every notice is kept in the file | compatible |
| DirectXTex block compression (BC.cpp), Microsoft | `game/d3dxdxt.c`, `game/d3dxdxt_core.h` (the encoder follows it, with the differences of D3DX measured as a black box); its licence as `game/third_party/DirectXTex-LICENSE.txt` | MIT (github.com/microsoft/DirectXTex `LICENSE`, text below) | compatible; these files are `GPL-3.0-or-later AND MIT` |
| GT7 tone mapping, Polyphony Digital Inc.: its sample implementation `gt7_tone_mapping.cpp` 1.0 (2025-08-10), published with the talk "Driving Toward Reality: Physically Based Tone Mapping and Perceptual Fidelity in Gran Turismo 7" (SIGGRAPH 2025, Physically Based Shading course; the PC's port choice `~Tone Mapping`) | `platforms/pc/src/vulkan/vk_tone.c` (its curve, its ICtCp and Jzazbz conversions and its SDR mode, written in GLSL), `platforms/pc/src/vulkan/GT7-tone-mapping-LICENSE.txt` | MIT ("Copyright (c) 2025 Polyphony Digital Inc.": the sample's header, blog.selfshadow.com/publications/s2025-shading-course/pdi/supplemental/gt7_tone_mapping.cpp; the same notice in the ReShade port github.com/aletschfirn/gt7tonemapper) | compatible; `vk_tone.c` is `GPL-3.0-or-later AND MIT`; the PC folder carries `licenses/GT7-tone-mapping-LICENSE.txt` |
| stb_truetype 1.28, Sean Barrett and its contributors (the menu themes' fonts, `game/themefont.c`; port choice `~Menu Theme`) | `game/third_party/stb_truetype.h` unchanged (github.com/nothings/stb at commit `9f755b604db3492df2cbeb39bf84b81e3e3932e3`, the file's SHA-256 `428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f`), `stb_truetype.c` (its implementation, built once), `stb_truetype-LICENSE.txt` (the licence of the file's end) | public domain (Unlicense) or MIT, at the user's choice (the file's end) | compatible; the VPK and the PC folder carry `licenses/stb_truetype-LICENSE.txt` |

The telemetry plugin for the real game (`tools/telemetry/`) is built against `rf1_plugin.hpp`, a description of the
game's plugin interface written for the project (GPL-3.0-or-later): the plugin SDK's own headers are not in the
repository and are not needed.
The project's logo, the site and its pictures are not in this repository and not under its licence.

## Fetched or linked by the builds (not in this repository)

| Component | Used by | Licence (verified at) | With GPL-3.0 |
|---|---|---|---|
| FFmpeg 7.1.5: libavformat, libavcodec, libavutil (Bink demuxer and decoders only) | downloaded by `cmake/ffmpeg.cmake` (official archive, SHA-256 checked), linked statically into the VPK and `rfpc.exe` | LGPL-2.1-or-later (the release's `LICENSE.md` and `COPYING.LGPLv2.1`; configure reports "License: LGPL version 2.1 or later"; never built with `--enable-gpl` or `--enable-nonfree`) | compatible; the VPK carries FFmpeg's notice and `COPYING.LGPLv2.1` in `licenses/` |
| zlib | VitaSDK package on the Vita; zlib 1.3.2 on the PC | zlib licence (zlib `README` / `LICENSE`) | compatible |

Build tools, not distributed with the program: CMake (BSD-3-Clause), Ninja (Apache-2.0), zig (MIT), Python, Git for
Windows' `sh` (runs FFmpeg's configure). Python tools of `tools/` use Pillow (MIT-CMU) and NumPy (BSD-3-Clause) on the
developer's machine only.

## Fetched, linked or shipped by the PC build

| Component | Used by | Licence (verified at) | With GPL-3.0 |
|---|---|---|---|
| SDL 3.4.18 | fetched by `platforms/pc/CMakeLists.txt` (release archive, SHA-256 checked), linked statically into `rfpc.exe`: window, keyboard, mouse, menu pad, XInput pads, sound output, Vulkan loader opening | zlib licence (the release's `LICENSE.txt`) | compatible |
| zlib 1.3.2 | fetched by `platforms/pc/CMakeLists.txt` (SHA-256 checked), compiled into `rfpc.exe` | zlib licence (the release's `LICENSE`) | compatible |
| Lua 5.4.8, Lua.org, PUC-Rio (the menu themes' scripts, `game/theme.c`; port choice `~Menu Theme`) | fetched by `cmake/lua.cmake` (lua.org's `lua-5.4.8.tar.gz`, SHA-256 checked: lua.org's own sum), its core and its base, string, table, math and utf8 libraries compiled into `rfpc.exe` and the VPK (no io, os, package, debug) | MIT (the notice at the end of `lua.h`) | compatible; the VPK and the PC folder carry `licenses/Lua-LICENSE.txt` (the notice, written by the build) |
| Barlow, Barlow Condensed (Jeremy Tribby) and JetBrains Mono (JetBrains): the fonts of the menu theme Pit Wall | fetched by `cmake/themes.cmake` from `themes/pitwall/FONTS.txt` (google/fonts at commit `6cdf01867df0813c2390f90dff7dc66c87f14cf7`, JetBrains Mono's tag `v2.304`; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/pitwall/fonts/` with their licences (`Barlow-OFL.txt`, `BarlowCondensed-OFL.txt`, `JetBrainsMono-OFL.txt`) | SIL Open Font License 1.1 (each family's `OFL.txt`) | compatible: fonts shipped beside the program, not linked into it |
| Inter (The Inter Project Authors) and Space Grotesk (The Space Grotesk Project Authors): the fonts of the menu theme Paddock | fetched by `cmake/themes.cmake` from `themes/paddock/FONTS.txt` (Inter's repository at its tag `v3.19`, commit `5fa70f6e8c0ecad97544e19aba2d5062aa8c3e7a`; Space Grotesk's at its tag `2.0.0`, commit `7220f5d04813fe83babe76d4fd23e02275021280`; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/paddock/fonts/` with their licences (`Inter-LICENSE.txt`, `SpaceGrotesk-OFL.txt`) | SIL Open Font License 1.1 | compatible: fonts shipped beside the program, not linked into it |
| Chakra Petch (Cadson Demak), IBM Plex Sans and IBM Plex Mono (IBM Corp., Reserved Font Name "Plex"): the fonts of the menu theme Timing Board | fetched by `cmake/themes.cmake` from `themes/timing/FONTS.txt` (google/fonts at commit `6cdf01867df0813c2390f90dff7dc66c87f14cf7`, IBM/plex at its release `v6.4.0`; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/timing/fonts/` with their licences (`ChakraPetch-OFL.txt`, `IBMPlex-OFL.txt`) | SIL Open Font License 1.1 | compatible: fonts shipped beside the program, not linked into it, unmodified |
| IBM Plex Sans and IBM Plex Mono (IBM Corp., Reserved Font Name "Plex"): the fonts of the menu theme Desk | fetched by `cmake/themes.cmake` from `themes/desk/FONTS.txt` (IBM/plex at the tag `v6.4.0`, its "complete" TrueType files; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/desk/fonts/` with their licence (`IBMPlex-OFL.txt`) | SIL Open Font License 1.1 (`LICENSE.txt` of IBM/plex) | compatible: fonts shipped beside the program, not linked into it, unmodified |
| Titillium Web (Accademia di Belle Arti di Urbino and its students): the font of the menu theme Retro 98 | fetched by `cmake/themes.cmake` from `themes/retro/FONTS.txt` (google/fonts at commit `6cdf01867df0813c2390f90dff7dc66c87f14cf7`; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/retro/fonts/` with its licence (`TitilliumWeb-OFL.txt`) | SIL Open Font License 1.1 (the family's `OFL.txt`) | compatible: fonts shipped beside the program, not linked into it |
| Inter Tight (The Inter Project Authors) and JetBrains Mono (JetBrains): the fonts of the menu theme Engineer | fetched by `cmake/themes.cmake` from `themes/engineer/FONTS.txt` (googlefonts/inter-gf-tight at commit `c194f94c60b569b47876811321f5ef1f0c2614a2`, JetBrains Mono's tag `v2.304`; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/engineer/fonts/` with their licences (`InterTight-OFL.txt`, `JetBrainsMono-OFL.txt`) | SIL Open Font License 1.1 (each family's `OFL.txt`) | compatible: fonts shipped beside the program, not linked into it |
| Saira Condensed, Saira Semi Condensed (The Saira Project Authors) and Share Tech Mono (Carrois Type Design): the fonts of the menu theme Telemetry | fetched by `cmake/themes.cmake` from `themes/telemetry/FONTS.txt` (google/fonts at commit `6cdf01867df0813c2390f90dff7dc66c87f14cf7`; Saira Condensed ExtraBold Italic from github.com/Omnibus-Type/Saira at commit `c9d45ed2d56abb57e97c615cb89d0b9c9319e848`; each file's SHA-256 checked), shipped beside the program and in the VPK in `themes/telemetry/fonts/` with their licences (`SairaCondensed-OFL.txt`, `SairaSemiCondensed-OFL.txt`, `SairaCondensedItalic-OFL.txt`, `ShareTechMono-OFL.txt`) | SIL Open Font License 1.1 (each family's `OFL.txt`) | compatible: fonts shipped beside the program, not linked into it |
| FFmpeg 7.1.5 (Bink demuxer and decoders only) | fetched and built by `cmake/ffmpeg.cmake`, linked statically | LGPL-2.1-or-later (never `--enable-gpl` or `--enable-nonfree`; see above) | compatible; `licenses/` beside the program carries its notice and `COPYING.LGPLv2.1` |
| Vulkan headers (Vulkan SDK 1.4.363.1) | compile time only (`VULKAN_SDK/Include`) | `Apache-2.0 OR MIT` (SPDX line of `vulkan_core.h`; github.com/KhronosGroup/Vulkan-Headers `LICENSE.md`) | compatible (Apache-2.0 is compatible with GPL-3.0; MIT too) |
| glslang (Vulkan SDK 1.4.363.1: `Bin/glslang.dll`, `Include/glslang`) | the DLL is copied beside `rfpc.exe` and loaded at run time; its C interface header at compile time | BSD-3-Clause for its core, with BSD-2-Clause, MIT, Apache-2.0 and NVIDIA / Khronos permissive notices for parts, and GPL-3.0 with the Bison exception for the parser skeleton (github.com/KhronosGroup/glslang `LICENSE.txt`; the header's BSD-2-Clause notice) | compatible |
| Vulkan loader (`vulkan-1.dll`) | the system's (installed with the GPU driver), opened by SDL at run time | not distributed | system library |
| DirectInput 8 (`dinput8.dll`), XInput, Win32 (`user32`, `gdi32`, `shell32`, `winmm`) and the UCRT | the system's, linked through the import libraries of mingw-w64 that zig provides (`dinput8`, `dxguid`...) | Windows system components, not distributed (GPL-3.0's System Libraries); mingw-w64's headers and import libraries: ZPL 2.1, public domain and some LGPL (Wine) headers (zig's `lib/libc/mingw/COPYING`, the headers' notices) | compatible |
| mingw-w64 CRT start-up code, zig's compiler_rt and LLVM's libunwind | linked by zig cc into `rfpc.exe` and `Open-rFactor.exe` | mingw-w64: ZPL 2.1 / public domain (zig's `lib/libc/mingw/COPYING`); compiler_rt: MIT (zig's `LICENSE`); libunwind: Apache-2.0 WITH LLVM-exception (zig's `lib/libunwind/LICENSE.TXT`) | compatible |

## Shipped with the program: `licenses/`

Both builds put beside the program (`licenses/` of the PC folder, `app0:licenses/` in the VPK) the program's licence
and the notice and licence of every component linked into it or shipped beside it, each taken from the component's own
files (`cmake/notices.cmake`, `cmake/notices.py`):

| File | What | Builds |
|---|---|---|
| `Open-rFactor-LICENSE.txt` | the program's licence, GPL-3.0 (also the text the LGPL-3.0 builds on) | both |
| `Open-rFactor-NOTICE.txt` | the additional terms of its section 7 (`NOTICE`) | both |
| `THIRD_PARTY_NOTICES.md` | this file | both |
| `FFmpeg-NOTICE.txt`, `COPYING.LGPLv2.1` | FFmpeg: what of it is linked, how, where its source is, how to link again; the LGPL 2.1 (also SceShaccCgExt's licence) | both |
| `cgltf-LICENSE.txt`, `dr_mp3-LICENSE.txt`, `DirectXTex-LICENSE.txt`, `musl-COPYRIGHT.txt` | the code of `game/third_party` and `game/simmath.c` | both |
| `SDL3-LICENSE.txt`, `zlib-LICENSE.txt` | from their fetched sources | PC |
| `mingw-w64-COPYING.txt`, `zig-LICENSE.txt`, `libunwind-LICENSE.txt` | zig's runtime pieces, from zig's own files | PC |
| `glslang-NOTICES.txt` | glslang.dll: its licences named, the notices of the Vulkan SDK's glslang headers | PC |

The packs go with their own licence files: the pit crew pack (`packs/pitcrew/`: a mechanic made of MakeHuman assets
CC0 1.0 and CC-BY) as `pitcrew/`, with `pitcrew/LICENSE.md` and each set's `CREDITS.txt`; the weather's sounds as
`weather/`, with `weather/LICENSE.md`; the steering of the game's cars as `steeringpack/` (PC; the project's own files,
GPL-3.0-or-later, figures of real cars cited from the pages its `README.md` lists), with its `LICENSE.md`; the
steering wheel bases as `wheels/` (PC; the project's own files, GPL-3.0-or-later: the figures their makers publish and
USB identities, cited from the pages its `README.md` lists; no code of any driver, no maker's library), with its
`LICENSE.md`. Validation layers of the Vulkan SDK are used in Debug builds only and never
shipped.



## Open points

- **The coveralls' CC-BY version**: the asset's files say "CC-BY" without a version; confirm it on its MakeHuman
  community page (CC BY 4.0 is one-way compatible with GPL-3.0; the models are shipped as separate data in any case) and
  write it in `packs/pitcrew/LICENSE.md`.
- **A text the building machine does not hold**: glslang's complete `LICENSE.txt` (the Vulkan SDK ships the DLL and
  the headers' notices, not that file): `glslang-NOTICES.txt` names its licences and where their texts are. Adding the
  text itself takes one download, at a fixed version and checked by its hash, like the other dependencies.

## DirectXTex licence

```
MIT License

Copyright (c) Microsoft Corporation.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE
```

The musl, Arm and fdlibm notices are kept in `game/simmath.c`; dr_mp3's licence is at the end of
`game/third_party/dr_mp3.h`.

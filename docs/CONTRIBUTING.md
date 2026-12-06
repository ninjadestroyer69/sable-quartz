# Contributing to Open-rFactor

Thank you for your interest. For now Open-rFactor takes **no pull requests**: its author writes the engine, and this
repository receives one commit for each version (tagged `v<version>`), with the programs on the
[Releases](https://github.com/retromodding90/Open-rFactor/releases) page. A pull request is closed without a review.

What helps:

- **Report a problem** in an issue ([README](../README.md), "A problem? Open an issue"): a **bug**, with the version,
  your `log.txt` and your machine; or a **difference with the real game**, with evidence from the real game (a video,
  telemetry, a screenshot) and what the port does instead. Never attach a file of the game, nor anything taken from one.
- **Report a security flaw privately**, never in an issue: [SECURITY.md](../SECURITY.md).
- **Fork it**: the engine is GPL-3.0-or-later with the additional terms of [NOTICE](../NOTICE): keep the mention
  "Open-rFactor, by retromodding90" and the address of this repository, and mark your version as modified
  (`game/project.h`). The manuals in `docs/` explain each part.

## Building and checking

[README.md](../README.md), "Build rfpc from source", builds `rfpc.exe`. Before changing the game's behaviour in a fork, the
physics bench (`tools/simtest/README.md`) and the smoke run (`tools/smoke.py`) give the references to compare with: the
same inputs give the same race, down to the byte, with any number of worker threads.

### The checks GitHub runs

GitHub runs them without any file of the game and without any secret (`.github/workflows/`):

- **Build check** (`build-check.yml`, Linux, every change): `tools/check_build.py` compiles the common code and the
  harness with zig cc, the Python tools compile, and `tools/doc_refs.py` finds every reference to the manuals' headings.
- **PC build** (`build-pc.yml`, Windows, when a change touches what the PC build reads): `tools/ci_pc.py` builds
  `rfpc.exe` as `platforms/pc/build_pc.ps1` does, with zig cc, Ninja and CMake at fixed versions, SDL3, zlib and FFmpeg
  checked by their SHA-256, and the Vulkan SDK's headers and `glslang.dll` at the SDK's version. Any warning fails it.
  The same on a Windows machine: `python -I tools/ci_pc.py vulkan-sdk <dir>`, then
  `python -I tools/ci_pc.py build --vulkan-sdk <dir>`.

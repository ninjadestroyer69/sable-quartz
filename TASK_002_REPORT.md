# Open-rFactor TASK 002 — Android Scaffold Verification & Native ARM64 Build Preparation

**Date:** 2026-12-06 (local)  
**Mode:** Investigation/preparation only. **No source implementation started. No packages installed. No build executed.**

## 1) Strict project protection (VERIFIED)

- **Repository (actual):** `/data/data/com.termux/files/home/src/Open-rFactor-main` (`pwd`, `ls` showed `game/ platforms/ cmake/ docs/ ...`).
- **Git status:** not a git repo (`git status` => `fatal: not a git repository` at filesystem boundary). Evidence: command output captured.
- **Existing Android/Termux scaffolding inventory (VERIFIED):**
  - `platforms/android/CMakeLists.txt` (5802 bytes)
  - `platforms/android/src/platform/android_compat.h` (997 bytes)
  - `platforms/android/src/platform/pc_compat_android.h` (890 bytes)
  - `platforms/android/src/platform/plat_android.c` (10279 bytes)
  - `platforms/android/src/gfx/` empty
  - `platforms/android/cmake/` empty
  - `platforms/termux/` exists but empty (no files)
- **Files created during previous attempts (VERIFIED):** the 4 files above only under `platforms/android/`; no other modified tracked files (repo is not git, but diff against pre-task backup shows no changes in `game/`, `platforms/pc/`, `cmake/`).
- **Timestamped backup created before any modification (VERIFIED):**
  - `cp -a /home/src/Open-rFactor-main /home/src/Open-rFactor-main.pre_task002_20261206-075836`
  - Backup path exists (`ls -ld` confirmed).
- **Safety checks after task (VERIFIED):** `diff -rq` between backup and working tree for `game/`, `platforms/pc/`, `cmake/` => no differences.

## 2) Existing Android scaffold verification

| Path | Status | Evidence / Notes |
|---|---|---|
| `platforms/android/CMakeLists.txt` | **EXPERIMENTAL / INCOMPLETE** | References missing files (`plat_android_fs/net/input.c`, `src/gfx/gfx_pc.c`, missing PC vulkan sources like `vk_draw.c`, `vk_target.c`, `vk_shadow.c`, `vk_sky.c`, `vk_tex_decode.c`, `vk_tex_upload.c`). Also reuses PC vulkan sources with Windows deps. Not build-ready. |
| `platforms/android/src/platform/plat_android.c` | **EXPERIMENTAL / PARTIAL** | Implements 30/124 declared `plat_*` functions (scripted name match vs `game/plat.h`). Covers basic lifecycle/log/thread/clock/audio stubs; missing FS/input/net/joy/ffb/text/surface/memory APIs. Uses SDL3; contains assumptions (fixed audio block size). |
| `platforms/android/src/platform/android_compat.h` | **EXPERIMENTAL** | Win32/POSIX shim; includes unsafe stubs (`_wfopen` returns NULL). Useful only as temporary reference. |
| `platforms/android/src/platform/pc_compat_android.h` | **EXPERIMENTAL** | Declares `pc_*` helpers used by reused PC gfx code. |
| `platforms/android/src/gfx/` | **MISSING** | Empty directory. |
| `platforms/android/cmake/` | **MISSING** | Empty directory. |
| `platforms/termux/` | **EMPTY SCAFFOLD** | Directory only, no files. |
| Android build scripts / Gradle / NDK glue | **MISSING** | No Gradle, no AndroidManifest, no JNI/NativeActivity glue. |

**Assessment:** Earlier scratch scaffold is **not safe to build as-is**. It is useful only as a reference for intent (Termux+SDL3+CMake direction). It should be **replaced/restructured in a later approved task** (Task 003+) with minimal, verified files; keep backup. Do not delete existing PC code.

## 3) Shared engine verification (VERIFIED)

- **Interfaces present:** `game/plat.h` (674 lines), `game/gfx.h` (1093 lines), `game/jobs.h` (44 lines).
- **Entry point:** `game/main.c` defines `int main(void)` at line 8820.
- **Shared source list (recalculated from `cmake/sources.cmake`):** `RFV_SOURCES_COMMON=201` entries, `RFV_SOURCES_VIDEO=1` (`game/bink.c`), `RFV_SOURCES_VIDEO_NONE=1` (`game/bink_none.c`), cartool/dedicated public = 1 each.
- **Null renderer exists:** `platforms/pc/src/gfx/gfx_null.c` (14384 bytes).
- **PC gfx glue:** `platforms/pc/src/gfx/gfx_pc.c` selects Vulkan or null; depends on `pc_*` settings/log/window helpers (evidence: `pc_setting*`, `pc_log`, `pc_window*` references).
- **Vulkan renderer deps (VERIFIED):** `platforms/pc/src/vulkan/*.c,h` (14 files present). `vk_core.c` includes `SDL3/SDL_vulkan.h` and Win32 headers (`windows.h`, `vulkan/vulkan_win32.h`) and uses Win32 fullscreen exclusive (`VK_EXT_full_screen_exclusive`, HWND). `vk_mem.c` and `vk_prog.c` also include `windows.h`.
- **Build-system reuse:** `RFV_SOURCES_COMMON` + `RFV_SOURCES_VIDEO_NONE` are reusable for an Android native build **in principle** (DOCUMENTED/INFERRED), but only after a complete `plat.h` implementation and platform/gfx wiring are provided.

## 4) Termux build environment verification

### Commands / versions (VERIFIED)
- `uname -m`: `aarch64`
- `clang --version`: `clang version 21.1.8` (Target `aarch64-unknown-linux-android24`)
- `cmake --version`: `cmake version 4.5.1`
- `ninja --version`: `1.13.2`
- `python --version`: `Python 3.14.10`
- `pkg-config --version`: `0.29.2`
- `pkg-config --modversion sdl3`: `3.4.22`
- `pkg-config --modversion zlib`: `1.4`
- Vulkan headers/libs present: `/usr/include/vulkan/vulkan_android.h` exists; `/usr/lib/libvulkan.so*` and `libvulkan_lvp.so` present. Packages: `vulkan-headers 1.4.370`, `vulkan-loader-generic 1.4.370`, `mesa-vulkan-icd-swrast 26.3.1`.
- FFmpeg dev packages: **not found** by pkg-config (`libavformat/libavcodec/libavutil/libswresample` missing).

### APK toolchain (VERIFIED missing)
- `aapt/aapt2/apksigner/zipalign/adb/gradle/javac/java/ndk-build`: **missing** (command check).
- Android SDK: **missing** (`~/android-sdk` not present).
- Google Android NDK: **missing** (no NDK toolchain; Termux has `ndk-sysroot 30` for native compilation only).

### Distinction (VERIFIED)
- **A. Native Termux ARM64 compilation:** **POSSIBLE/READY for toolchain** (clang/cmake/ninja/sdl3/zlib present). Output would be ELF/native binary (Termux), not APK.
- **B. Native Android APK compilation:** **BLOCKED** (missing SDK/NDK/Java/Gradle/signing/packaging pipeline and Android app glue).

## 5) Minimal first native build (preparation, not executed)

**Smallest realistic first target (DOCUMENTED):** Termux ARM64 native ELF, headless/null renderer, no FFmpeg, no DInput/XInput, no Win32/Vita platform code.

### Required arrangement
- Sources: `RFV_SOURCES_COMMON` (201) + `RFV_SOURCES_VIDEO_NONE` (1) + cartool/dedicated public stubs as currently used by PC CMake (verify necessity) + new Android platform `.c` files.
- Renderer: `platforms/pc/src/gfx/gfx_null.c` (+ minimal gfx wrapper without PC Win32 assumptions) for Milestone 1.
- Platform: new POSIX/SDL3 `plat_android_fs.c`, `plat_android_net.c`, `plat_android_input.c`, and complete `plat_android.c`.
- Libs: `SDL3`, `zlib`, `pthread`, `m`, `dl`; Vulkan not required for null-renderer milestone.
- Defines: `RF_ANDROID=1` (new), keep PC defines untouched; avoid `-include pc_compat.h` Windows shim except temporary isolated experiments.

### Missing platform symbols (VERIFIED by script)
- Declared in `game/plat.h`: **124 functions**.
- Defined in current `platforms/android/src/platform/plat_android.c`: **30**.
- Missing: **94** (see `TASK_002_MISSING_SYMBOLS.md`).

### Can existing engine compile with this arrangement now?
- **No (BLOCKED/VERIFIED by audit):** scaffold is incomplete (missing 94 plat symbols and missing platform source files referenced by CMake). Build was **not run**.

## 6) Game data access (VERIFIED read-only check)

- Path checked: `/storage/emulated/0/Download/CHTProject-2025/`
- Exists and contains expected rFactor data markers: `Config.ini`, `GameData/`, `UIData/`, `UserData/`, `rFm/`-style install structure; `UIData/UI.osc` present (`UI.OSC=yes`).
- **Treatment:** read-only. No files modified/copied/deleted.
- **Port data strategy (DOCUMENTED):** pass game root via env/config (e.g. `RF_GAME_ROOT=/storage/emulated/0/Download/CHTProject-2025`), keep writable own data under app-private/run dir (Termux: `~/.openrfactor/run`), never write into game data.

## 7) Vulkan preparation (VERIFIED inspection)

- **Win32-only in `vk_core.c`:** `windows.h`, `vulkan/vulkan_win32.h`, HWND retrieval via `SDL_PROP_WINDOW_WIN32_HWND_POINTER`, `VkSurfaceFullScreenExclusiveWin32InfoEXT` / `VK_EXT_full_screen_exclusive`.
- **Other Win32 includes:** `vk_mem.c`, `vk_prog.c` include `windows.h`.
- **SDL Vulkan deps:** uses `SDL_Vulkan_GetVkGetInstanceProcAddr` and SDL Vulkan surface creation path.
- **Shader compiler deps:** runtime glslang (PC loads `glslang.dll` beside exe; Android/Termux needs ARM64 strategy).
- **Android adaptation strategy (DOCUMENTED):** keep PC renderer unchanged; for Milestone 2 create Android-specific Vulkan bootstrap (copy/adapt `vk_core` or minimal `#ifdef RF_ANDROID` for Win32-only sections), use SDL-created surface, no Win32 fullscreen exclusive, handle surface lost/out-of-date via lifecycle.
- **No Vulkan code modified in this task.**

## 8) Blockers / risks

- **BLOCKED (APK):** No Android SDK/NDK/Java/Gradle/apksigner/zipalign.
- **BLOCKED (build now):** Android platform layer incomplete (94 missing plat symbols); CMake references missing files.
- **RISK:** PC Vulkan files contain Win32 assumptions; direct reuse on Android will fail without guarded/adapted bootstrap.
- **RISK:** glslang runtime on Android/Termux unresolved.
- **RISK:** SDL3 windowing/input behavior under Termux-X11 vs real Android APK differs.
- **UNKNOWN:** Actual device GPU Vulkan support for this app path; Termux `libvulkan_lvp.so` is swrast only.

## 9) Conclusion

Task 002 investigation/preparation is complete. The repo was backed up; PC/game/cmake sources remain unchanged. The existing Android scaffold is experimental and incomplete; it should be rebuilt/expanded carefully in Task 003 with a null-renderer Termux ARM64 first milestone.

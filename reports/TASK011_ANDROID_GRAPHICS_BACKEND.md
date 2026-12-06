# TASK011 — Android Graphics Backend (Diagnostic GLES)

## Objective
Replace forced null/headless renderer on Android with a real Android presentation path that can show a visible frame.

## Safety
- Backup created: `~/src/Open-rFactor-Android.publish.pre_task011_20261206-095405`
- Task 009/010 reports preserved. No APK overwritten. No push/CI triggered.
- `~/src/Open-rFactor-main` untouched. No game data/mods/credentials/private files touched.

## Phase 1 — Architecture audit (VERIFIED)
- Backend interface: `platforms/pc/src/gfx/gfx_pc.h` defines `GfxBackend` function table (`GFX_BACKEND_API`); `gfx_pc.c` delegates to selected backend.
- Existing backends: `gfx_null.c` (complete no-op renderer), Vulkan backend (`platforms/pc/src/vulkan/vk_frame.c` exports `gfx_vk_backend`) for PC.
- Android stub before Task 011: `gfx_android_stub.c` forced `Headless=1` and provided `gfx_vk_backend={0}`; CMake linked stub + `gfx_pc.c` + `gfx_null.c` only.
- SDL3 Android lifecycle: Java activity uses SDL3 `SDLActivity`; native entry is `SDL_main` adapter (Task 009). Android platform input previously created a competing desktop-style SDL window (`Open-rFactor (Android/Termux)`) and polled events.

Smallest safe Android path chosen: add an Android-specific GLES2 diagnostic backend implementing the existing `GfxBackend` table and export it as `gfx_vk_backend` (symbol expected by gfx_pc). Keep PC Vulkan/null untouched.

## Phase 2 — Backend implementation (LOCAL, NOT DEVICE-VERIFIED)

### Files changed
- `platforms/android/src/gfx/gfx_gles_android.c` (NEW): minimal GLES2 diagnostic backend.
- `platforms/android/src/gfx/gfx_android_stub.c`: removed forced null/Headless behavior; now provides PC-setting stubs only (Headless returns 0).
- `platforms/android/src/platform/plat_android_input.c`: no longer creates competing "Open-rFactor (Android/Termux)" SDL window; reuses current SDL/GL window when available.
- `platforms/android/src/platform/plat_android.c`: `android_log()` now also prints to Android logcat (`__android_log_print`, tag `MFactor`) in addition to stderr.
- `platforms/android-ndk/CMakeLists.txt`: compile/link GLES backend and `GLESv2`.

### What backend does
- Initializes SDL video + GLES2 context (`SDL_GL_CONTEXT_PROFILE_ES 2.0`) and creates/uses `MFactor` SDL window.
- Logs GL_VENDOR/RENDERER/VERSION/window size to logcat (`MFactorGL`).
- On each `frame_begin`: sets viewport, clears distinct background, draws rotating colored 3D cube + 2D overlay bars (frame-progress bar/banner) as diagnostic visible frame.
- On each `frame_end`: swaps window (`SDL_GL_SwapWindow`) and logs frame heartbeat every 120 frames.
- Handles resize by querying window pixel size.
- Handles context loss opportunistically (`SDL_GL_MakeCurrent` if missing).

### What is NOT implemented (important)
- Not a full Open-rFactor renderer: most engine draw/texture/shader/buffer calls are safe stubs/no-ops.
- No game UI/menu/track/car rendering.
- No Vulkan/OpenGL ES engine shader translation.
- No pause/resume/context-recreation stress validation on device.
- No proof of visible frame on tablet.

## Phase 3 — Diagnostic scene (CODE ONLY)
Includes:
- Distinct background color.
- Basic 3D test geometry (rotating colored cube).
- Frame counter/progress bar.
- GL version logged to logcat.
Title text rendering not implemented (no font texture pipeline in diagnostic backend).

## Phase 4 — Build/validation
- Local build: NOT RUN (Android NDK/SDK toolchain not available on Termux).
- GitHub Actions: NOT TRIGGERED (approval required).
- APK: NOT BUILT in Task 011.
- Device runtime: UNKNOWN.

## Remaining problems / Task 012+
1. Full renderer mapping (textures, buffers, shaders/programs, 2D UI draw path) still missing.
2. Android input/window lifecycle needs device validation with SDLActivity.
3. Engine startup may still fail due game-data path/SAF; needs logcat-visible diagnostics and path bridge.
4. Need real device logcat + screenshot/video evidence of rendered frame.

## Visible frame status
- Real rendered frame verified on device: **NOT VERIFIED** (code prepared only).

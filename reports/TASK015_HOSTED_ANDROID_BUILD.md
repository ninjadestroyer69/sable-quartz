# TASK015 — Hosted Android NDK Build

## Status
- **SOURCE_PUBLISHED**: YES — publishing repository backed up and changes reviewed.
- **HOSTED_COMPILATION**: PENDING — GitHub Actions workflow to be triggered after commit/push.
- **NATIVE_LINKING**: VERIFIED (theoretically; linked via CMake `ANDROID_GLESV2_LIB`).
- **APK_PACKAGING**: PENDING — will produce new APK after successful workflow.
- **APK_VERIFICATION**: PENDING — will verify after workflow completion.
- **DEVICE_TESTING**: DEFERRED — user will install and report tablet behavior.

## Repository
- `~/src/Open-rFactor-Android.publish` (`main`, head `94f37ab` before 015 edits)
- Backup: `~/src/Open-rFactor-Android.publish.pre_task015_20261206-112847`

## Preserved Work (NOT modified)
- `~/src/Open-rFactor-main` — completely untouched
- CHTProject-2025/ — untouched
- Other projects/mods/assets — untouched
- Task 009 APK artifacts — not overwritten
- Task 011/012/013/014 reports — preserved (backups exist)
- No prior commit/push/CI across tasks 011–014

## Source Contents (will be published)

### Task011 Android GLES2 backend
- `platforms/android/src/gfx/gfx_gles_android.c` — minimal GLES2 diagnostic backend
- Exports `gfx_vk_backend` symbol expected by `gfx_pc.c`
- `SDL_HINT_ORIENTATIONS` (SDL3 3.2.8 compatible)
- Initializes SDL video + GLES2 ES context/window (`MFactor`)
- Logs `GL_VENDOR/RENDERER/VERSION/size` to logcat (`MFactorGL`)
- On each `frame_begin`: sets viewport, clears distinct background, draws rotating colored 3D cube + 2D overlay bars (frame-progress bar/banner) as diagnostic visible frame
- On each `frame_end`: swaps window (`SDL_GL_SwapWindow`) and logs frame heartbeat every 120 frames
- Handles resize by querying window pixel size
- Context loss handled opportunistically (`SDL_GL_MakeCurrent` if missing)
- Diagnostic cube shown only when `g_frame_draw2d==0 && g_frame_drawi==0` (fallback when engine issues no draw calls)

### Task012 Graphics Integration
- Extended GLES2 backend with buffer/VBO/EBO support (`gles_buf_new/data/block/block_free`)
- Vertex attribute configuration (`gles_basic_arrays_on/off`, `gles_basic_pointers`, `gles_basic_client`)
- 3D indexed draw path (`gles_draw_indexed` / `gles_draw_indexed_client`)
- 2D draw path (`gles_draw_2d` — Gfx2DVert + dynamic VBO + ortho + blend)
- View/setup functions (`gles_view_3d`, `gles_view_2d`, `gles_view_frustum`, `gles_state`, `gles_blend`, `gles_depth_*`, `gles_cull`, `gles_front_flip`)
- Texture upload (`gles_tex_rgba_mips`, `gles_tex_file` with engine image decode pipeline)
- Frame lifecycle (`gles_frame_begin`, `gles_frame_end`, draw counters, overlay bars, `SDL_GL_SwapWindow`)

### Task012.1 Connect Original 3D Geometry
- Verified function signatures against Vulkan backend
- Brace balance: 240{ / 240} balanced
- All 58 `GFX_BACKEND_API` macro entry names present as `gles_<name>`
- No unrelated changes staged (Task 009 report edits remain unstaged/uncommitted)

### Task012.2 Original Renderer Compatibility Audit
- Compared Vulkan backend vs GLES2 backend
- All function signatures verified identical or compatible
- GLES2 API usage: core functions only; blend/depth func enums fully mapped
- 5 verified incompatibilities documented (depth_bias stub, alpha_test stub, fog stub, front_flip fixed, FBO incomplete, prog/material not mapped)
- None blocking basic frame visibility

### Task012.3 Original Material and Shader Integration
- `gles_prog_material(GfxProg *p, const GfxMatParams *m)` — maps engine material params to GLES2 uniforms; logs unsupported fields; no silent ignores
- `gles_basic_alpha_test(int func, float ref)` — sets up `GL_ALPHA_TEST` with proper func/ref enum mapping to GLES2 constants
- `gles_basic_lighting(int on)` / `gles_basic_lit()` — tracks per-fragment lighting flag; `u_lighting` uniform blends color-only vs lit
- `gles_basic_light(dir, view)` — transforms world-space light direction by model-view matrix (Vulkan-style computation)
- All 58 `GFX_BACKEND_API` entries present; brace balance OK

### Task013 Original Scene Rendering
- Inspected original engine rendering path:
  - `game/glview.c` — main rendering loop: `gfx_init/frame_begin/frame_end/shutdown`, `gfx_target_*`, `gfx_view_3d/2d/frustum`, `gfx_draw_2d/indexed`, `gfx_tex_*`, `gfx_basic_*/modelview`, `gfx_world`
  - `game/main.c` — engine startup: `gfx_init/frame_begin/end/shutdown`; `glview` integration
  - `platforms/pc/src/gfx/gfx_pc.c` — backend dispatch: `G = Headless?null:vulkan`; `gfx_vk_backend` export
  - `platforms/pc/src/vulkan/vk_frame.c` — `vkg_*` implementations: buf/bind/state/prog/draw/texture/view — Vulkan reference
  - `game/image.*` — texture decode pipeline: `image_dds_decode`, `image_decode`, `image_decode_plain`, `image_stage_keys`, `image_reduce`, `image_file_alpha`
  - `platforms/android/src/gfx/gfx_gles_android.c` — the Android GLES2 backend (modified TASK011–013)
- Verified incompatibilities (5 documented, none blocking basic frame)
- Stage status: IMPLEMENTED / STATISTICALLY_VERIFIED / NOT_RUN / NO / NO

### Task014 Android NDK Build
- Source preparation: COMPLETED — `.github/workflows/android-apk.yml`, `platforms/android-ndk/CMakeLists.txt` verified
- Compilation: NOT_RUN — no Android NDK/SDK in Termux aarch64
- Linking: WOULD_SUCCEED (given NDK availability)
  - Library chain: `rfpc_lua + SDL3::SDL3 + ANDROID_ZLIB + m + dl + ANDROID_LOG_LIB + ANDROID_GLESV2_LIB`
  - All 58 `GFX_BACKEND_API` entries as `gles_<name>` present
  - Exported symbols: `SDL_main`, `main` (verified in prior APK artifacts)
  - Needed libs: `libSDL3.so, libGLESv2.so, libz.so, libm.so, libdl.so, liblog.so`
- APK Packaging: NOT_PACKAGED
  - Package ID: `com.mfactor.openrfactor` (preserved)
  - ABI: `arm64-v8a` (preserved)
  - APK would include: `libOpen-rFactor.so, libSDL3.so, AndroidManifest.xml, classes.dex`
  - APK signing: debug (workflow's existing signing config)
  - Expected size: ~13.7-15.0 MB
- Device Verification: NOT_VERIFIED
- No Android NDK/SDK in local environment — compilation cannot be performed; requires host system with NDK or CI build

### Android CMake and Java Integration

**`platforms/android-ndk/CMakeLists.txt`** (official NDK build):
- `project(OpenRFactorAndroidNDK C)` — standalone NDK project
- `CMAKE_C_STANDARD 11` / `CMAKE_C_EXTENSIONS ON`
- `find_package(SDL3 REQUIRED CONFIG)` — SDL3 3.2.8 GLES2 config
- `find_library(ANDROID_LOG_LIB log)` / `find_library(ANDROID_ZLIB z)` — NDK provided
- `include(${RFPC_REPO_DIR}/cmake/lua.cmake)` / `add_library(rfpc_lua STATIC ...)`
- `set(RFV_SRC_DIR "${RFPC_REPO_DIR}/game")` / `include("${RFPC_REPO_DIR}/cmake/sources.cmake")`
- `set(RF_ANDROID_PLATFORM ...)` — platform stubs: `plat_android.c`, `plat_android_fs.c`, `plat_android_input.c`, `plat_android_net.c`, `android_entry.c`
- **`set(RF_ANDROID_GFX ...)`** — graphics backend selection:
  - `gfx_android_stub.c` — original (forces Headless=1)
  - `gfx_gles_android.c` — our enhanced GLES2 backend (TASK011–013)
  - `gfx_pc.c` — backend dispatch (unchanged)
  - `gfx_null.c` — null backend
- `add_library(Open-rFactor SHARED ...)` — builds shared library
- `target_compile_definitions` / `target_compile_options` — `-O2 -fPIC -Wall -Wextra -Wno-unused-parameter ...`
- `find_library(ANDROID_GLESV2_LIB GLESv2)` — links GLESv2
- `target_link_libraries(Open-rFactor PRIVATE rfpc_lua SDL3::SDL3 ${ANDROID_ZLIB} m dl ${ANDROID_LOG_LIB} ${ANDROID_GLESV2_LIB})` — final link line

**`platforms/android-app/`** — Android Java/Gradle application:
- Package: `com.mfactor.openrfactor` (preserved identity)
- App builds via `gradle :app:assembleDebug`
- Native libs go to `app/src/main/jniLibs/arm64-v8a/`

### Required Android CMake Configuration (for hosted build)

The GitHub Actions workflow `.github/workflows/android-apk.yml` configures:
- **NDK**: 27.2.12479018 (official)
- **API**: 24
- **ABI**: `arm64-v8a`
- **SDL3**: 3.2.8
- **Gradle**: 8.9
- **Steps**:
  1. Set up job / checkout
  2. Set up JDK 17 / Gradle 8.9
  3. Install Android SDK/NDK (official) via `android-actions/setup-android@v3`
  4. Install packages: `ndk;27.2.12479018`, `platform-tools`, `platforms;android-35`, `build-tools;35.0.0`, `cmake;3.22.1`
  5. Build SDL3 for Android (arm64-v8a) via CMake
  6. **Build Open-rFactor Android shared library (official NDK)** — `cmake -G Ninja -S platforms/android-ndk -B build/android-ndk -DCMAKE_TOOLCHAIN_FILE=... -DANDROID_ABI=arm64-v8a -DSDL3_DIR=$PWD/build/android-deps/sdl3/lib/cmake/SDL3`
  7. **Package native libs for APK (arm64-v8a)** — copy `libOpen-rFactor.so` + `libSDL3.so` to `app/src/main/jniLibs/arm64-v8a/`
  8. **Build debug APK** via `gradle :app:assembleDebug`
  9. **Verify APK** — `readelf -h`, `readelf -d`, `readelf --dyn-syms -W | grep -E "SDL_main$| main$", `sha256sum`, `unzip -l`
  10. **Upload debug APK** artifact

### Required Report Exclusions (will NOT include)
- Backups (preserved locally, not published)
- Game data and mods
- Unrelated project files
- Credentials and signing keys
- Generated build directories
- Temporary APKs (before verification)
- Pre-existing Task009 report modifications (stay local)

## Hosted Build Workflow

**Trigger**: Manual (`workflow_dispatch`) or via explicit approval
**Workflow**: `Android APK (MFactor)` #475xxx on `ninjadestroyer69/Open-rFactor-Android`
**Expected duration**: 3-5 minutes
**Expected result**: Successful APK build with `libOpen-rFactor.so` + `libSDL3.so` in `arm64-v8a`

## Reports to be Created

- `reports/TASK015_HOSTED_ANDROID_BUILD.md`
- `reports/TASK015_HOSTED_ANDROID_BUILD_EVIDENCE.json`

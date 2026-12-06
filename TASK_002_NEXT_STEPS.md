# TASK_002_NEXT_STEPS

## Status
Investigation complete. **Do not start Task 003 implementation without explicit approval.**

## Recommended Task 003 (first implementation milestone)
**Goal:** Native Termux ARM64 ELF boot smoke (null renderer), using existing rFactor data read-only.

### Exact next commands (to begin only after approval)
```bash
# 1) Confirm backup exists (do not proceed without it)
ls -ld ~/src/Open-rFactor-main.pre_task002_20261206-075836

# 2) Replace/complete android scaffold files (new/isolated under platforms/android only)
#    - platforms/android/CMakeLists.txt (minimal, null renderer, no FFmpeg)
#    - platforms/android/src/platform/plat_android.c
#    - platforms/android/src/platform/plat_android_fs.c
#    - platforms/android/src/platform/plat_android_input.c
#    - platforms/android/src/platform/plat_android_net.c
#    - platforms/android/src/gfx/gfx_android_null.c (or reuse platforms/pc/src/gfx/gfx_null.c via CMake)

# 3) Implement missing plat.h symbols (start with FS + input + surface + close flags + stubs for FFB/joy/net)
#    Use build/audit scripts to recheck symbol coverage.

# 4) Configure Termux native build
cmake -G Ninja -S ~/src/Open-rFactor-main/platforms/android -B ~/src/Open-rFactor-main/build/android-debug \
  -DCMAKE_BUILD_TYPE=Debug

# 5) Build
cmake --build ~/src/Open-rFactor-main/build/android-debug -j$(nproc)

# 6) Smoke run (read-only game data)
export RF_GAME_ROOT="$HOME/storage/downloads/CHTProject-2025"
export RF_RUN_DIR="$HOME/.openrfactor/run"
mkdir -p "$RF_RUN_DIR"
# run produced ELF and capture log
```

## Milestone order after Task 003
1. Null-renderer boot/log smoke (Termux ELF).
2. SDL3 window + Vulkan bootstrap (Termux-X11), isolate Win32-only vk_core code.
3. Touch/gamepad mapping and audio validation.
4. APK packaging (requires SDK/NDK/JDK/Gradle/apksigner) — separate task.

## Hard rules for Task 003
- No changes to `platforms/pc/*`, `game/*`, `cmake/*` unless minimal `#ifdef RF_ANDROID` is proven necessary and documented.
- Prefer new android files over modifying PC files.
- No game data writes.
- No fake build success claims.

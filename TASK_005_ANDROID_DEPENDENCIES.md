# TASK_005_ANDROID_DEPENDENCIES

## Current local dependency state (VERIFIED)

### Termux/local (built artifacts)
- SDL3 (Termux): `3.4.22` present (`pkg-config --modversion sdl3`)
- zlib (Termux): `1.4` present
- Task 004 `dist/android-lib/libOpen-rFactor.so` needed libs (`readelf -d`):
  - `libz.so.1`
  - `libm.so`
  - `libdl.so`
  - `liblog.so`
  - `libSDL3.so.0`
  - `libc.so`
- Assessment: **NOT Android-APK-safe**. It links Termux SDL3 (`libSDL3.so.0` from Termux environment) and was not produced by official NDK Gradle packaging. `liblog.so` exists on Android, but dependency provenance is mixed/Termux-targeted.

### Official Android NDK build deps (prepared, NOT BUILT)
- SDL3 for Android: workflow builds SDL3 `release-3.2.8` from official SDL source using official NDK toolchain (`android.toolchain.cmake`, `arm64-v8a`, API 24) and installs to `build/android-deps/sdl3`.
- zlib: use Android NDK-provided zlib (`find_library(ANDROID_ZLIB z)` in `platforms/android-ndk/CMakeLists.txt`).
- Android log: NDK `liblog`.

## Verification commands planned (CI/local official host)
```bash
readelf -h dist/android-ndk/libOpen-rFactor.so
readelf -d dist/android-ndk/libOpen-rFactor.so | grep NEEDED
readelf --dyn-syms -W dist/android-ndk/libOpen-rFactor.so | grep ' main\|SDL_main\|JNI_OnLoad'
```

## Result
- Android-compatible SDL3: **missing locally / build recipe prepared**
- Android-compatible zlib: **NDK-provided (recipe prepared)**
- Termux dependencies absent from Android build: **UNVERIFIED** (official NDK build not executed)

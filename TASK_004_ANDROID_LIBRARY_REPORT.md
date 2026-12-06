# TASK_004_ANDROID_LIBRARY_REPORT

## Objective
Build a real Android ARM64 shared library (`libOpen-rFactor.so`) from the Open-rFactor engine (highest-value verified milestone after APK toolchain block).

## Build config (VERIFIED)
- New isolated build project: `platforms/android-lib/CMakeLists.txt` (uses `platforms/android` source files; does not modify PC/game/cmake).
- Supporting file: `platforms/android/cmake/androidlib.toolchain.cmake` (created; not required by final configure used).
- Sources: `RFV_SOURCES_COMMON (201) + RFV_SOURCES_VIDEO_NONE + cartool/dedicated public stubs + platforms/android/src/platform/plat_android*.c + platforms/android/src/gfx/gfx_android_stub.c + platforms/pc/src/gfx/gfx_pc.c + platforms/pc/src/gfx/gfx_null.c`
- Renderer: null/headless path (no Win32 Vulkan). FFmpeg disabled.
- Target: ARM64 shared library. Compiler target: Termux clang `aarch64-linux-android24` (Termux NDK sysroot). **Not built with Google official NDK binaries** (official NDK not available on aarch64 Termux).

## Commands (actual)
```bash
cmake -G Ninja -S platforms/android-lib -B build/android-lib-arm64
cmake --build build/android-lib-arm64 -j4
```

## Build result
- Status: **BUILT** (link succeeded)
- Artifact: `dist/android-lib/libOpen-rFactor.so`
- Size: `23M` (23,661,792 bytes class; see `ls -lh`)
- SHA256: `d8e938bfa2aaabf773d0667a04f32442bd7f1194a7bb14f1451997a160bc9244`

## Verification (VERIFIED)
- `readelf -h`: ELF64, little endian, **DYN (Shared object file)**, **AArch64**, Entry 0x0
- `readelf -d` SONAME: `[libOpen-rFactor.so]`
- Exported symbols (readelf --dyn-syms): `main` exported (`0000000000489a20 38992 FUNC GLOBAL DEFAULT 12 main`). No `JNI_OnLoad`, no Java_* exports, no `SDL_main` export.
- Needed shared libs: `libz.so.1, libm.so, libdl.so, liblog.so, libSDL3.so.0, libc.so`

## Important limitations / risks
- **Not an installable APK** and no Android app packaging.
- Not built with official Google NDK/Gradle; uses Termux clang + NDK sysroot target.
- Depends on Termux-provided `libSDL3.so.0` path/runtime ABI (may be incompatible for standalone APK without bundling SDL3).
- No Android `NativeActivity`/`SDLActivity`/JNI entrypoint; exporting only C `main` is insufficient for normal Android app launch.
- Runtime initialization on Android not tested.
- Existing Termux ELF preserved (`dist/rfandroid-Debug/Open-rFactor`, 23M).

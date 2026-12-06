# TASK_008_DEPENDENCY_REPORT

## Status: PREPARED (official libs selected; APK packaging not built locally)

## Task 007 library (VERIFIED, preserved)
- File: `~/rf_task007_artifact/libOpen-rFactor.so`
- SHA256: `b11f7daa4a9c02c67e970621352a955c668d79bd404912b2de6a180d38720cbc` (re-verified)
- ELF: ELF64, AArch64, shared object (DYN)
- NEEDED: `libSDL3.so, libz.so, libm.so, libdl.so, liblog.so, libc.so`
- Export: `main`

## SDL3 Android library (VERIFIED)
- Source: official SDL3 3.2.8 Android release (`SDL3-3.2.8.aar`, prefab)
- Selected ABI: `android.arm64-v8a/libSDL3.so`
- ELF: AArch64 shared object (verified by readelf)

## Packaging plan (CI workflow)
- Workflow `.github/workflows/android-apk.yml` builds official SDL3 + Open-rFactor with same NDK/API/ABI and copies:
  - `dist/android-ndk/libOpen-rFactor.so` -> `app/src/main/jniLibs/arm64-v8a/`
  - `build/android-deps/sdl3/lib/libSDL3.so` -> `app/src/main/jniLibs/arm64-v8a/`
- jniLibs are gitignored (not committed). CI builds from source.

## Safety
- Old Termux-linked Task 004 local library (`dist/android-lib/libOpen-rFactor.so`) is **NOT** packaged.
- Task 003 Termux ELF is **NOT** packaged.

## Unresolved/runtime risks
- APK not built/executed here; no on-device linker verification.
- Device must support arm64-v8a and Android minSdk 24+.
- Additional runtime deps (graphics/audio/input/data) may fail despite linker success.

# TASK_004_NEXT_STEPS

## What is still blocking a genuine APK
1. Official/usable Android SDK + NDK + JDK + Gradle toolchain (official NDK host binaries not runnable on aarch64 Termux).
2. Android app project (Gradle + AndroidManifest + SDLActivity or NativeActivity Java/Kotlin glue).
3. Proper JNI/SDL Android entrypoint (current shared lib exports `main` only; no `JNI_OnLoad` / Java entrypoint).
4. Bundled Android-compatible dependencies (SDL3 .so for Android, etc.) and packaging.

## Precise next actions (on compatible build host / CI)
1. Use a host with official Android SDK+NDK+JDK17+Gradle (x86_64 Linux recommended).
2. Create Gradle project wrapping `platforms/android` sources; compile `arm64-v8a` with official NDK clang.
3. Add SDL3 Android integration (SDLActivity) or NativeActivity; expose correct entrypoint.
4. Package debug APK containing `lib/arm64-v8a/libOpen-rFactor.so` (+ SDL3 deps).
5. Sign/verify with apksigner/zipalign; install via adb; capture logcat.
6. Fix runtime init until log file/logcat shows engine startup, then load `CHTProject-2025` (read-only user-selected path), then graphics/track/car.

## On-device value completed now
- Toolchain discovery documented with evidence.
- ARM64 shared library built (`dist/android-lib/libOpen-rFactor.so`) and verified as ELF64 AArch64 shared object.
- PC/game/cmake/game-data untouched; existing Termux ELF preserved.

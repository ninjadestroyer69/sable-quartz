# TASK_005_NEXT_STEPS

## Exact blocker
A genuine APK requires an official Android SDK+NDK+JDK+Gradle build environment and Android app integration. This Termux aarch64 device lacks official SDK/NDK/Java/Gradle and cannot execute official NDK host binaries.

## Minimal approved path to continue (user action required)
1. Approve initializing git in this repo OR copying source to a separate git repo/CI workspace (no game data, no secrets).
2. Push to a private GitHub repo and run `.github/workflows/android-arm64.yml` (workflow_dispatch).
3. Download `Open-rFactor-android-arm64-so` artifact and verify with `readelf -h/-d/--dyn-syms`.

## After official .so is produced
1. Add SDL3 Android app project (Gradle + `org.libsdl.app.SDLActivity`) under `platforms/android-app/`.
2. Implement Android lifecycle + storage access for `CHTProject-2025` (user-selected path; no asset bundling).
3. Build debug APK (`./gradlew assembleDebug`) on official host/CI.
4. Verify APK contains `lib/arm64-v8a/libOpen-rFactor.so` and SDL3 libs; sign/verify.
5. Install and capture `adb logcat` for engine init.

## Local work still safe on tablet now
- Keep fixing platform stubs and runtime init using existing Termux ELF (null renderer) with real logs.
- Do not claim Android APK/runtime until official build+install evidence exists.

# TASK_008_NEXT_STEPS

## Immediate next safe step
1. Review the new `platforms/android-app/` source and `.github/workflows/android-apk.yml`.
2. Commit/push reviewed source changes to private repo (no game data, no jniLibs binaries, no secrets).
3. Run `Android APK (MFactor)` workflow on GitHub Actions and inspect real logs/artifacts.

## If APK builds
- Download APK artifact, record SHA256, inspect contents (`lib/arm64-v8a/libSDL3.so`, `lib/arm64-v8a/libOpen-rFactor.so`).
- Install on real Android device and capture logcat around SDL/SDLActivity/MFactor tags.

## Likely blockers after APK build
- `main(void)` vs SDL Android entrypoint signature/behavior mismatch.
- Null-renderer build path may not present usable Android display.
- Game-data SAF URI -> engine filesystem bridge missing.
- Android lifecycle/audio/input edge cases not validated.

## Safety
- Keep original Open-rFactor source and CHTProject-2025 untouched.
- Do not rename native engine symbols/libraries unnecessarily.
- Do not package Termux-linked libs.

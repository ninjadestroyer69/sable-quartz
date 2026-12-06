# TASK_009_NEXT_STEPS

## Review before approval
Review these source changes (no push performed):
- `platforms/android/src/platform/android_entry.c` (new SDL_main adapter)
- `platforms/android-ndk/CMakeLists.txt` (compile adapter)
- `platforms/android-app/app/src/main/java/com/mfactor/openrfactor/MFactorActivity.java` (return `SDL_main`)
- Task 008/009 docs/workflow files currently untracked in publish copy

## If approved
1. Commit only reviewed source/docs/workflow files (exclude jniLibs, build outputs, game data, secrets).
2. Push to private repo `ninjadestroyer69/Open-rFactor-Android`.
3. Trigger `Android APK (MFactor)` workflow.
4. Verify built APK (exists, package id, label, arm64 libs, signature, SHA256).
5. Install/test on device with logcat.

## Expected remaining blockers
- Entrypoint may compile but engine may still fail at runtime (null renderer/no data path).
- Game-data SAF bridge missing.
- Graphics backend not Android-real.

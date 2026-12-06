# MFactor Android App (Task 008)

**Display name:** MFactor  
**Package ID:** `com.mfactor.openrfactor` (established Task 008; do not rename without migration)  
**Engine:** Open-rFactor (native C engine, reused; no Godot/Unity)

## What this is
Minimal SDL3 Android app wrapper that launches the existing Open-rFactor native engine (`libOpen-rFactor.so`).

## Native entrypoint
- Engine currently exports `main()` (verified in Task 007 artifact).
- `MFactorActivity` extends `SDLActivity` and returns `main` from `getMainFunction()`.
- Libraries loaded in order: `SDL3`, `Open-rFactor`.

## Build (CI / official Android toolchain)
Workflow: `.github/workflows/android-apk.yml`
- Builds SDL3 (3.2.8) for Android arm64-v8a with NDK 27.2.12479018 (API 24)
- Builds `libOpen-rFactor.so` via `platforms/android-ndk`
- Copies both `.so` files into `app/src/main/jniLibs/arm64-v8a/`
- Runs `gradle :app:assembleDebug`

## Game data
- Original game data is NOT bundled.
- User must select/provide own rFactor data folder (CHTProject-2025) via Android storage access flow (future UI wiring).
- SAF picker stub exists in `MFactorActivity.requestGameDataFolder()`; engine-side URI/path bridge still required.

## Not yet proven
- APK install/launch on device
- SDL3 initialization on-device
- Engine init to menu/gameplay
- Track loading / car drivable

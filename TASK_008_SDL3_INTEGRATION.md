# TASK_008_SDL3_INTEGRATION

## Status: INCOMPLETE (source integration prepared; runtime not verified)

## SDL3 version / source basis (VERIFIED)
- SDL3 version used: **3.2.8** (matches Task 007 build)
- Java bridge source: copied from official SDL3 3.2.8 android-project (`org.libsdl.app` 11 classes).
- SDL3 Android README reviewed (official): Android apps use Java SDLActivity + JNI/native SDL; complex apps can use CMake/Gradle project.

## Integration approach
- `MFactorActivity extends org.libsdl.app.SDLActivity`.
- Overrides:
  - `getLibraries()` -> `{"SDL3", "Open-rFactor"}` (load order SDL3 first)
  - `getMainFunction()` -> `"main"`
  - `getArguments()` -> empty
- Rationale: Task 007 official CI artifact exports `main` symbol (verified by readelf) and no `SDL_main`/JNI_OnLoad export.

## Manifest / SDL requirements (prepared)
- `AndroidManifest.xml` uses `MFactorActivity` as exported MAIN/LAUNCHER activity.
- `android.app.lib_name` meta-data not set (SDL3 docs mention it for some cases; SDLActivity was subclassed with explicit library list - needs device validation).
- Hardware accelerated, fullscreen theme, configChanges include orientation/keyboard/screenSize etc.

## Risks / not verified
- SDLActivity.nativeRunMain expects a function signature compatible with SDL main conventions; engine exports `int main(void)` (no argc/argv). This may work but is **UNVERIFIED** on device.
- SDL3 Android bootstrap path may expect `SDL_main` in some configurations; current symbol is `main`. Must be validated by logcat.
- No on-device confirmation of SDL3 initialization/window/surface lifecycle.

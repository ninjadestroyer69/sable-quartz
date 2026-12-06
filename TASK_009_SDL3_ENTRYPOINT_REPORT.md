# TASK_009_SDL3_ENTRYPOINT_REPORT

## Status: REPAIRED IN SOURCE (not runtime-verified)

## Evidence
- SDL3 3.2.8 `nativeRunMain` signature/behavior (verified): loads `.so`, resolves named function, casts to `int (*SDL_main_func)(int argc, char *argv[])`, calls with argc/argv.
- SDL3 3.2.8 `SDLActivity` default main function name: `SDL_main`.
- Existing engine entrypoint: `game/main.c` -> `int main(void)` (no argc/argv).
- Task 007 official artifact export: `main` only.

## Change made (isolated)
1. Added adapter: `platforms/android/src/platform/android_entry.c`
   - exports `int SDL_main(int argc, char *argv[])`
   - logs via Android log (`MFactor` tag)
   - calls existing `main(void)` and returns its result
   - does not alter engine main
2. Wired adapter into official NDK build: `platforms/android-ndk/CMakeLists.txt` (`RF_ANDROID_PLATFORM` now includes `android_entry.c`).
3. Updated Java launcher: `MFactorActivity.getMainFunction()` now returns `"SDL_main"`.

## Why this is safer
- Matches SDL3 Android expected function name and signature.
- Avoids calling `main(void)` through wrong function pointer type.
- Keeps original engine source/desktop entrypoint unchanged.

## Remaining verification (not done)
- Compile in official NDK workflow (not run).
- Confirm exported symbols include `SDL_main` in rebuilt lib.
- Confirm runtime on device: SDLActivity loads libs and invokes `SDL_main` successfully.

# TASK_009_NATIVE_REPAIR_REPORT

## Status: SOURCE REPAIR PREPARED (build/runtime not verified)

## Files changed for repair
- `platforms/android/src/platform/android_entry.c` (new)
- `platforms/android-ndk/CMakeLists.txt` (add adapter source)
- `platforms/android-app/app/src/main/java/com/mfactor/openrfactor/MFactorActivity.java` (return `SDL_main`)

## Behavior
- Android/SDL3 calls `SDL_main(argc,argv)`.
- Adapter logs startup and delegates to existing `main(void)`.
- No double-call path introduced.
- No fake success return; engine return code is propagated.

## Preservation
- `game/main.c` unchanged.
- No engine symbol renames.
- No PC platform changes.
- Task 007 library unchanged.

## Risks
- Engine may still exit/fail early on Android (game data paths, graphics backend, storage permissions) — not fixed by entrypoint adapter.
- `main(void)` is a long-running app entry and may not follow SDL Android lifecycle expectations perfectly; pause/resume/shutdown behavior remains largely engine-defined.
- Rebuilt artifact must be checked for `SDL_main` export and Android deps.

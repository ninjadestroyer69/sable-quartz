# TASK_008_NATIVE_ENGINE_INTEGRATION

## Status: INCOMPLETE (wiring prepared, not runtime-validated)

## Engine entrypoint audit (VERIFIED)
- `game/main.c` defines: `int main(void)` (line ~8820 in inspected source).
- Task 007 official artifact exports: `main` (GLOBAL FUNC). No `SDL_main`, no `JNI_OnLoad`, no `Java_org_*`.
- Therefore Android startup cannot rely on JNI Java_* entrypoint; it must use SDLActivity/nativeRunMain-style invocation.

## Integration implemented
- `MFactorActivity` (Java) selects native library `Open-rFactor` and entry function `main`.
- No engine source symbol renames; no fake stubs added.

## Engine/platform behavior audit (static)
- Android platform layer exists (`platforms/android/src/platform/plat_android*.c`) and was used in Task 003/004/007 builds.
- Current build target in CI uses `platforms/android-ndk` CMake (null renderer/gfx stub path per prior tasks) — **not a full Android Vulkan/app lifecycle integration**.
- Lifecycle pause/resume/shutdown: handled at SDLActivity level; engine-side Android lifecycle handling not fully audited/implemented.

## Known gaps
- No verified on-device engine init/logcat.
- `main(void)` arg signature mismatch risk with SDL Android runner.
- Game-data path bridge (SAF URI -> engine filesystem path) not implemented.
- Fullscreen/window/surface/Vulkan presentation for real Android app not implemented (null renderer build path).
- No clean shutdown hook beyond SDL/Activity default behavior verified.

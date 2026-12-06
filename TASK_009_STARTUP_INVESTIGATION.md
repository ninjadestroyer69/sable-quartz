# TASK_009_STARTUP_INVESTIGATION

## Scope
Task 009 local investigation (no hosted build, no push). Verified SDL3 3.2.8 Android startup path and Task 008 integration.

## Repo / safety (VERIFIED)
- Repo: `/data/data/com.termux/files/home/src/Open-rFactor-Android.publish` (branch `main...origin/main`)
- Backups: `~/src/Open-rFactor-Android.publish.pre_task009_20261206-092131`, `~/src/Open-rFactor-main.pre_task009_20261206-092131`
- Task 007 official library SHA256 unchanged: `b11f7daa4a9c02c67e970621352a955c668d79bd404912b2de6a180d38720cbc` (`~/rf_task007_artifact/libOpen-rFactor.so`)

## Findings (VERIFIED from SDL3 3.2.8 source)

### SDLActivity (Java)
- `getMainSharedObject()` returns `nativeLibraryDir/lib<last library>.so` by default.
- `getLibraries()` default includes `SDL3` and `main`.
- `getMainFunction()` default returns `"SDL_main"`.
- `main()` calls `SDLActivity.nativeRunMain(library, function, arguments)`.
- `nativeRunMain` is a Java native method (JNI into SDL3 Android bootstrap).

### SDL3 Android JNI (`src/core/android/SDL_android.c`)
- `nativeRunMain(JNIEnv*, jclass, jstring library, jstring function, jobject array)`:
  - `dlopen()`s library (fallback by basename)
  - `dlsym()`s `function_name`
  - casts to `typedef int (*SDL_main_func)(int argc, char *argv[]);`
  - builds `argv` (`app_process` + passed args), calls `SDL_main(argc, argv)`
  - logs error if symbol missing

### SDL3 main header behavior (`SDL_main_impl.h`)
- For normal platforms it can rename `main` to `SDL_main` (`#define main SDL_main`) when SDL main magic is used.
- Android/SDL exported path is handled specially in SDL3; the Java side explicitly invokes named function via `nativeRunMain`.
- Engine source (`game/main.c`) does **not** include `SDL_main.h` and defines `int main(void)`; no SDL rename macro applied.

### Task 008 integration mismatch (confirmed)
- Task 008 set `getMainFunction()` to `"main"` and relied on exported `main(void)`.
- Actual exported symbol: `main` (ELF), signature in source `int main(void)`.
- SDL3 nativeRunMain calls as `int(*)(int,char**)` (argc/argv). Signature mismatch is **unsafe/undefined** (ABI/register mismatch risk), even if symbol exists.
- Default/expected SDL3 function name is `SDL_main`.

## Conclusion
A minimal Android-specific adapter is required: export `SDL_main(int argc, char** )` that calls existing engine `main(void)`. This preserves engine source and provides the expected SDL3 Android symbol/signature.

# TASK_006_ANDROID_APP_GAP_REPORT

## Current state
- Workflow `.github/workflows/android-arm64.yml` is prepared to build only an Android ARM64 **shared library** (`libOpen-rFactor.so`) using official NDK on CI.
- No Android application packaging exists in repo.

## Gaps blocking a genuine APK

### 1) Android application project (MISSING)
- No `platforms/android-app/` Gradle project.
- No `AndroidManifest.xml`.
- No `build.gradle(.kts)` / `settings.gradle` / Gradle wrapper.
- No launcher Activity.

### 2) Native entrypoint / app integration (MISSING)
- Current engine/library exports C `main()` (Task 004 evidence) but no JNI `JNI_OnLoad` / Java native method exports / SDL Android entrypoint.
- Need SDL3 Android integration (`org.libsdl.app.SDLActivity`) or NativeActivity + explicit JNI bridge.
- Must define how SDL3 initializes window/context on Android and how engine `main`/loop is invoked.

### 3) Android lifecycle handling (MISSING)
- No pause/resume/focus/surface-destroy handling for app lifecycle.
- Current code has minimal SDL window pump for Termux ELF; Android lifecycle mapping unverified.

### 4) Dependency packaging (MISSING/UNVERIFIED)
- SDL3 Android build is built in CI but not packaged into APK.
- Need Android-built `libSDL3.so` (and any transitive deps) placed in `lib/arm64-v8a/`.
- `readelf -d`/runtime must confirm no Termux-only deps.

### 5) Game data access (MISSING)
- No UI for selecting/importing user `CHTProject-2025` directory.
- Android scoped-storage/SAF permission flow not implemented.
- Current code assumes path env/Termux filesystem.

### 6) Build/sign/install validation (MISSING)
- No Gradle `assembleDebug` task.
- No APK packaging/signing (`apksigner`/debug keystore) pipeline.
- No `adb install`/logcat validation scripts.

## Minimum files/components needed for next APK milestone
- `platforms/android-app/app/src/main/AndroidManifest.xml`
- `platforms/android-app/build.gradle`, `settings.gradle`, `gradle.properties`, wrapper
- SDL3 Java sources / dependency (SDLActivity) or NativeActivity Java stub
- CMake/ndk-build integration that packages `libOpen-rFactor.so` for `arm64-v8a`
- JNI/startup glue matching SDL3 Android expected entrypoint
- Runtime logging (`__android_log_print`) and lifecycle hooks
- Storage picker/intent for game data folder

## Result
- Android app integration: **INCOMPLETE**
- APK build readiness: **BLOCKED** (after official .so build is proven)

# TASK_008_ANDROID_APP_ARCHITECTURE

## Status: CREATED (source project scaffold; not built on-device)

## Backups (VERIFIED)
- Publishing copy backup: `~/src/Open-rFactor-Android.publish.pre_task008_20261206-090335`
- Original source backup: `~/src/Open-rFactor-main.pre_task008_20261206-090335`
- Original source untouched: `/home/src/Open-rFactor-main`
- CHTProject-2025 untouched.

## App project (new, isolated)
Path: `platforms/android-app/`

Created files:
- `build.gradle` (AGP 8.7.3)
- `settings.gradle` (repo name MFactor)
- `gradle.properties`
- `app/build.gradle` (namespace/applicationId `com.mfactor.openrfactor`, minSdk 24, targetSdk 35, arm64-v8a only)
- `app/proguard-rules.pro`
- `app/src/main/AndroidManifest.xml`
- `app/src/main/java/com/mfactor/openrfactor/MFactorActivity.java`
- `app/src/main/java/org/libsdl/app/*` (11 SDL3 3.2.8 Java bridge classes copied from official SDL3 3.2.8 release source)
- `app/src/main/res/values/strings.xml` (`MFactor` branding)
- `app/src/main/res/drawable/ic_launcher_foreground.xml` (simple MFactor "M" vector; no official rFactor logos)
- `app/src/main/res/mipmap-anydpi-v26/*`
- `.gitignore` (excludes `.gradle/`, build outputs, local jniLibs)

## Branding (applied)
- App display/launcher label: `MFactor` (`@string/app_name`)
- Activity label: `MFactor`
- Strings include `MFactor` / "Powered by Open-rFactor engine"
- Package ID established: `com.mfactor.openrfactor` (do not rename without migration)
- No official rFactor logos/affiliation claims.

## Notes
- This is an Android app wrapper around the existing Open-rFactor native engine; no Godot/Unity rewrite.
- Native library names unchanged (`libOpen-rFactor.so`, `libSDL3.so`).

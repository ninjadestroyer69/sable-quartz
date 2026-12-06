# TASK_008_APK_BUILD_REPORT

## Status: NOT BUILT LOCALLY (CI workflow prepared)

## Local environment (VERIFIED)
- No Android SDK/Gradle/JDK/aapt2/apksigner/zipalign/adb on this Termux device.
- Therefore no genuine local APK build/sign/install performed.

## Prepared build path (GitHub Actions)
- New workflow: `.github/workflows/android-apk.yml`
- Builds: SDL3 3.2.8 (arm64-v8a, API 24, NDK 27.2.12479018) + Open-rFactor official NDK lib + debug APK (`gradle :app:assembleDebug`).
- Verification steps included in workflow: list jniLibs, readelf checks, APK existence, sha256sum, unzip listing for `lib/arm64-v8a/` and manifest.

## APK artifact (not produced here)
- Expected path (CI): `platforms/android-app/app/build/outputs/apk/debug/app-debug.apk`
- APK size: N/A
- APK SHA256: N/A
- Signature verification: not run
- Install/launch: not run

## Not claimed
- No APK build success claimed.
- No install/launch/runtime success claimed.

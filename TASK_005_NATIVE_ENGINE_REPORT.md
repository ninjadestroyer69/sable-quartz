# TASK_005_NATIVE_ENGINE_REPORT

## Existing artifacts (preserved)
- Task 003 Termux ELF: `dist/rfandroid-Debug/Open-rFactor` (23M, SHA256 `a8b01611a27ced309f221af126b5cf1cda99773d3b4099508e66c4295bb9600e`)
- Task 004 Termux-linked shared lib: `dist/android-lib/libOpen-rFactor.so` (23M, SHA256 `d8e938bfa2aaabf773d0667a04f32442bd7f1194a7bb14f1451997a160bc9244`)

## Official NDK build attempt
- Attempted on this device: **NOT RUN** (official Android NDK/SDK/JDK/Gradle not installed; official NDK host binaries not runnable on aarch64 Termux).
- Prepared reproducible official-NDK build config:
  - `platforms/android-ndk/CMakeLists.txt`
  - `.github/workflows/android-arm64.yml`

## Expected output (when run on official host/CI)
- `dist/android-ndk/libOpen-rFactor.so` (arm64-v8a, ELF64 shared object)

## Entrypoint assessment
- Current engine entrypoint is `main()` (exported in Task 004 lib). This is **not sufficient** for standard Android Java app lifecycle.
- SDL3 Android integration usually requires SDLActivity/SDL entry conventions; NativeActivity/JNI glue may be needed. **Not implemented.**

## Verification status
- Official NDK-built library: **NOT BUILT**
- Android dependencies verified: **NO**
- Android entrypoint verified: **NO**

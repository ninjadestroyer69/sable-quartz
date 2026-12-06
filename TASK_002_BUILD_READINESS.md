# TASK_002_BUILD_READINESS

## A. Native Termux ARM64 compilation (ELF)
**Status:** TOOLCHAIN READY / SOURCE NOT READY

| Component | Status | Evidence |
|---|---|---|
| ARM64 host | VERIFIED | `uname -m` => `aarch64` |
| Clang | VERIFIED | clang 21.1.8, target aarch64-unknown-linux-android24 |
| CMake | VERIFIED | 4.5.1 |
| Ninja | VERIFIED | 1.13.2 |
| pkg-config | VERIFIED | 0.29.2 |
| SDL3 dev | VERIFIED | pkg-config sdl3 3.4.22; libSDL3 present |
| zlib dev | VERIFIED | pkg-config zlib 1.4 |
| Vulkan headers/libs (Termux) | VERIFIED (present) | vulkan-headers 1.4.370, libvulkan.so.1.4.370, libvulkan_lvp.so |
| FFmpeg dev libs | MISSING | pkg-config libav* not found |
| Android plat layer completeness | BLOCKED | 94/124 plat.h functions missing in scaffold |
| Build executed | NOT RUN | Investigation only |

## B. Native Android APK compilation
**Status:** BLOCKED

| Component | Status | Evidence |
|---|---|---|
| Android SDK | MISSING | `~/android-sdk` absent |
| Android NDK (Google) | MISSING | no ndk-build/toolchain; only `ndk-sysroot` package present |
| Java/JDK | MISSING | `java/javac` missing |
| Gradle | MISSING | `gradle` missing |
| apksigner/zipalign/aapt2 | MISSING | commands missing |
| Android app glue (Manifest/Activity/JNI) | MISSING | no files in repo |

## Minimal native build configuration (proposed, not applied)
- **Target:** `Open-rFactor-android` (Termux ELF)
- **Platform:** android/termux ARM64, clang, CMake+Ninja
- **Sources:** `RFV_SOURCES_COMMON` + `RFV_SOURCES_VIDEO_NONE` + `RFV_SOURCES_CARTOOL_PUBLIC` + `RFV_SOURCES_DEDICATED_PUBLIC` (confirm) + android platform sources
- **Renderer:** null (`gfx_null.c`) first
- **No-Windows:** exclude DInput/XInput/Winsock/Win32 vidmode/Win32 vk_core
- **Libs:** SDL3 zlib pthread m dl
- **Data:** `RF_GAME_ROOT=/storage/emulated/0/Download/CHTProject-2025` (read-only)
- **Run dir:** `$HOME/.openrfactor/run`
